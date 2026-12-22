/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * Intermediate node graph for generating GLSL shaders.
 */

#include <cstdio>
#include <type_traits>
#include <variant>

#include "MEM_guardedalloc.h"

#include "DNA_node_types.h"

#include "BLI_assert.hh"
#include "BLI_ghash.hh"
#include "BLI_listbase.hh"
#include "BLI_memory_utils.hh"
#include "BLI_set.hh"
#include "BLI_stack.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "BKE_image.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "GPU_texture.hh"
#include "GPU_vertex_format.hh"

#include "gpu_material_library.hh"
#include "gpu_node_graph.hh"

namespace blender {

/* Node Link Functions */

#ifndef NDEBUG
static bool gpu_constant_data_matches_type(const GPUInputConstantData &data, const GPUType type)
{
  switch (type) {
    case GPU_FLOAT:
      return std::holds_alternative<float>(data);
    case GPU_VEC2:
      return std::holds_alternative<float2>(data);
    case GPU_VEC3:
      return std::holds_alternative<float3>(data);
    case GPU_VEC4:
      return std::holds_alternative<float4>(data);
    case GPU_MAT3:
      return std::holds_alternative<float3x3>(data);
    case GPU_MAT4:
      return std::holds_alternative<float4x4>(data);
    case GPU_INT:
      return std::holds_alternative<int>(data);
    case GPU_INT2:
      return std::holds_alternative<int2>(data);
    case GPU_INT3:
      return std::holds_alternative<int3>(data);
    case GPU_INT4:
      return std::holds_alternative<int4>(data);
    case GPU_BOOL:
      return std::holds_alternative<bool>(data);
    default:
      return false;
  }
}

static bool gpu_node_link_matches_param_type(const GPUNodeLink &link, const GPUType type)
{
  if (!ELEM(link.link_type, GPU_NODE_LINK_CONSTANT, GPU_NODE_LINK_UNIFORM)) {
    return true;
  }
  if (type == GPU_CLOSURE) {
    return link.link_type == GPU_NODE_LINK_CONSTANT;
  }
  return gpu_constant_data_matches_type(link.data, type);
}
#endif

static bool gpu_node_link_is_consumable(const GPUNodeLink *link)
{
  return link != nullptr && link->link_type != GPU_NODE_LINK_OUTPUT && link->socket == nullptr;
}

static void gpu_node_link_free_unconsumed(GPUNodeLink *link)
{
  switch (link->link_type) {
    case GPU_NODE_LINK_ATTR:
      if (link->attr != nullptr) {
        link->attr->users--;
      }
      break;
    case GPU_NODE_LINK_UNIFORM_ATTR:
      if (link->uniform_attr != nullptr) {
        link->uniform_attr->users--;
      }
      break;
    case GPU_NODE_LINK_LAYER_ATTR:
      if (link->layer_attr != nullptr) {
        link->layer_attr->users--;
      }
      break;
    case GPU_NODE_LINK_IMAGE:
    case GPU_NODE_LINK_IMAGE_TILED:
    case GPU_NODE_LINK_COLORBAND:
    case GPU_NODE_LINK_IMAGE_SKY:
      if (link->texture != nullptr) {
        link->texture->users--;
      }
      break;
    case GPU_NODE_LINK_IMAGE_TILED_MAPPING:
      /* Already handled by GPU_NODE_LINK_IMAGE_TILED. */
      break;
    default:
      break;
  }
  MEM_delete(link);
}

static void gpu_node_links_free_unconsumed(const Span<GPUNodeLink *> links)
{
  for (GPUNodeLink *link : links) {
    if (gpu_node_link_is_consumable(link)) {
      gpu_node_link_free_unconsumed(link);
    }
  }
}

static void gpu_node_outputs_clear(const Span<GPUNodeLink **> outputs)
{
  for (GPUNodeLink **output : outputs) {
    if (output != nullptr) {
      *output = nullptr;
    }
  }
}

Span<float> gpu_constant_to_float_span(const GPUInputConstantData &data, const GPUType type)
{
  switch (type) {
    case GPU_FLOAT:
      return Span<float>(&std::get<float>(data), 1);
    case GPU_VEC2: {
      const float2 &value = std::get<float2>(data);
      return Span<float>(&value.x, 2);
    }
    case GPU_VEC3: {
      const float3 &value = std::get<float3>(data);
      return Span<float>(&value.x, 3);
    }
    case GPU_VEC4: {
      const float4 &value = std::get<float4>(data);
      return Span<float>(&value.x, 4);
    }
    case GPU_MAT3:
      return Span<float>(std::get<float3x3>(data).base_ptr(), 9);
    case GPU_MAT4:
      return Span<float>(std::get<float4x4>(data).base_ptr(), 16);
    default:
      break;
  }

  BLI_assert_unreachable();
  return {};
}

Span<int> gpu_constant_to_int_span(const GPUInputConstantData &data, const GPUType type)
{
  switch (type) {
    case GPU_INT:
      return Span<int>(&std::get<int>(data), 1);
    case GPU_INT2: {
      const int2 &value = std::get<int2>(data);
      return Span<int>(&value.x, 2);
    }
    case GPU_INT3: {
      const int3 &value = std::get<int3>(data);
      return Span<int>(&value.x, 3);
    }
    case GPU_INT4: {
      const int4 &value = std::get<int4>(data);
      return Span<int>(&value.x, 4);
    }
    default:
      break;
  }

  BLI_assert_unreachable();
  return {};
}

bool gpu_constant_to_bool(const GPUInputConstantData &data)
{
  return std::get<bool>(data);
}

static GPUNodeLink *gpu_node_link_create()
{
  GPUNodeLink *link = MEM_new<GPUNodeLink>("GPUNodeLink");
  link->users++;

  return link;
}

static void gpu_node_link_free(GPUNodeLink *link)
{
  link->users--;

  if (link->users < 0) {
    fprintf(stderr, "gpu_node_link_free: negative refcount\n");
  }

  if (link->users == 0) {
    if (link->output) {
      link->output->link = nullptr;
    }
    MEM_delete(link);
  }
}

/* Node Functions */

static GPUNode *gpu_node_create(const char *name)
{
  GPUNode *node = MEM_new_zeroed<GPUNode>("GPUNode");

  node->name = name;
  node->zone_index = -1;
  node->is_zone_end = false;

  return node;
}

static void gpu_node_input_link(GPUNode *node, GPUNodeLink *link, const GPUType type)
{
  GPUInput *input;
  GPUNode *outnode;
  const char *name;

  if (link->link_type == GPU_NODE_LINK_OUTPUT) {
    outnode = link->output->node;
    name = outnode->name;
    input = outnode->inputs.first();

    if (STR_ELEM(name, "set_value", "set_vec2", "set_rgb", "set_rgba") && (input->type == type)) {
      input = MEM_dupalloc(outnode->inputs.first());

      switch (input->source) {
        case GPU_SOURCE_ATTR:
          input->attr->users++;
          break;
        case GPU_SOURCE_UNIFORM_ATTR:
          input->uniform_attr->users++;
          break;
        case GPU_SOURCE_LAYER_ATTR:
          input->layer_attr->users++;
          break;
        case GPU_SOURCE_TEX:
          input->texture->users++;
          break;
        case GPU_SOURCE_TEX_TILED_MAPPING:
          /* Already handled by GPU_SOURCE_TEX. */
        default:
          break;
      }

      if (input->link) {
        input->link->users++;
      }

      BLI_addtail(&node->inputs, input);
      return;
    }
  }

  input = MEM_new<GPUInput>("GPUInput");
  input->node = node;
  input->type = type;

  switch (link->link_type) {
    case GPU_NODE_LINK_OUTPUT:
      input->source = GPU_SOURCE_OUTPUT;
      input->link = link;
      link->users++;
      break;
    case GPU_NODE_LINK_IMAGE:
    case GPU_NODE_LINK_IMAGE_TILED:
    case GPU_NODE_LINK_IMAGE_SKY:
    case GPU_NODE_LINK_COLORBAND:
      input->source = GPU_SOURCE_TEX;
      input->texture = link->texture;
      break;
    case GPU_NODE_LINK_IMAGE_TILED_MAPPING:
      input->source = GPU_SOURCE_TEX_TILED_MAPPING;
      input->texture = link->texture;
      break;
    case GPU_NODE_LINK_ATTR:
      input->source = GPU_SOURCE_ATTR;
      input->attr = link->attr;
      /* Fail-safe handling if the same attribute is used with different data-types for
       * some reason (only really makes sense with float/vec2/vec3/vec4 though). This
       * can happen if mixing the generic Attribute node with specialized ones. */
      if (input->attr->gputype == GPU_NONE ||
          gpu_type_element_count(input->attr->gputype) < gpu_type_element_count(type))
      {
        input->attr->gputype = type;
      }
      break;
    case GPU_NODE_LINK_UNIFORM_ATTR:
      input->source = GPU_SOURCE_UNIFORM_ATTR;
      input->uniform_attr = link->uniform_attr;
      break;
    case GPU_NODE_LINK_LAYER_ATTR:
      input->source = GPU_SOURCE_LAYER_ATTR;
      input->layer_attr = link->layer_attr;
      break;
    case GPU_NODE_LINK_KERNEL_GLOBALS:
      input->source = GPU_SOURCE_KERNEL_GLOBALS;
      break;
    case GPU_NODE_LINK_SHADING_DATA:
      input->source = GPU_SOURCE_SHADING_DATA;
      break;
    case GPU_NODE_LINK_CONSTANT:
      input->source = (type == GPU_CLOSURE) ? GPU_SOURCE_STRUCT : GPU_SOURCE_CONSTANT;
      break;
    case GPU_NODE_LINK_UNIFORM:
      input->source = GPU_SOURCE_UNIFORM;
      break;
    case GPU_NODE_LINK_DIFFERENTIATE_FLOAT_FN:
      input->source = GPU_SOURCE_FUNCTION_CALL;
      /* NOTE(@fclem): End of function call is the return variable set during codegen. */
      SNPRINTF(input->function_call,
               "dF_branch_incomplete(%s(kg, sd), %g, ",
               link->differentiate_float.function_name,
               link->differentiate_float.filter_width);
      break;
    default:
      break;
  }

  if (ELEM(input->source, GPU_SOURCE_CONSTANT, GPU_SOURCE_UNIFORM)) {
    BLI_assert(type == GPU_CLOSURE || gpu_constant_data_matches_type(link->data, type));
    input->constant_data = link->data;
  }

  if (link->link_type != GPU_NODE_LINK_OUTPUT) {
    MEM_delete(link);
  }
  BLI_addtail(&node->inputs, input);
}

GPUNodeLink *GPU_shading_data()
{
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_SHADING_DATA;
  return link;
}

GPUNodeLink *GPU_kernel_globals()
{
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_KERNEL_GLOBALS;
  return link;
}

static GPUNodeLink *gpu_node_link_create_value(const GPUNodeLinkType link_type,
                                               GPUInputConstantData value)
{
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = link_type;
  link->data = std::move(value);
  return link;
}

static GPUNodeLink *gpu_node_link_from_stack(const GPUNodeLinkType link_type,
                                             const GPUNodeStack &stack)
{
  auto create_from_variant = [&](const auto &value) -> GPUNodeLink * {
    using T = std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T, std::monostate>) {
      /* Fallback for sockets with no constant representation (e.g., #GPU_CLOSURE). */
      return gpu_node_link_create_value(link_type, float4(0.0f));
    }
    else {
      return gpu_node_link_create_value(link_type, value);
    }
  };
  if (std::holds_alternative<std::monostate>(stack.value)) {
    return std::visit(create_from_variant, GPU_node_stack_default_value(stack.type));
  }
  return std::visit(create_from_variant, stack.value);
}

GPUNodeLink *GPU_constant(const GPUInputConstantData &value)
{
  return gpu_node_link_create_value(GPU_NODE_LINK_CONSTANT, value);
}

GPUNodeLink *GPU_uniform(const GPUInputConstantData &value)
{
  return gpu_node_link_create_value(GPU_NODE_LINK_UNIFORM, value);
}

GPUNodeLink *GPU_constant(const GPUNodeStack &stack)
{
  return gpu_node_link_from_stack(GPU_NODE_LINK_CONSTANT, stack);
}

GPUNodeLink *GPU_uniform(const GPUNodeStack &stack)
{
  return gpu_node_link_from_stack(GPU_NODE_LINK_UNIFORM, stack);
}

static const char *gpu_uniform_set_function_from_type(GPUType type)
{
  switch (type) {
    case GPU_FLOAT:
      return "set_value";
    case GPU_INT:
      return "set_int";
    case GPU_BOOL:
      return "set_bool";
    case GPU_VEC2:
      return "set_vec2";
    case GPU_VEC3:
      return "set_rgb";
    case GPU_VEC4:
      return "set_rgba";
    default:
      break;
  }

  BLI_assert_msg(0, "No gpu function for non-supported GPUType");
  return nullptr;
}

/**
 * Link stack uniform buffer.
 * This is called for the input/output sockets that are not connected.
 */
static GPUNodeLink *gpu_uniformbuffer_link(GPUNodeGraph *graph,
                                           const bNode *node,
                                           GPUNodeStack *stack,
                                           const int index,
                                           const eNodeSocketInOut in_out)
{
  bNodeSocket *socket;

  if (in_out == SOCK_IN) {
    socket = static_cast<bNodeSocket *>(BLI_findlink(&node->inputs, index));
  }
  else {
    socket = static_cast<bNodeSocket *>(BLI_findlink(&node->outputs, index));
  }

  BLI_assert(socket != nullptr);
  BLI_assert(socket->in_out == in_out);

  if (socket->flag & SOCK_HIDE_VALUE) {
    return nullptr;
  }

  if (!ELEM(socket->type, SOCK_BOOLEAN, SOCK_INT, SOCK_FLOAT, SOCK_VECTOR, SOCK_RGBA)) {
    return nullptr;
  }

  GPUNodeLink *link = GPU_uniform(*stack);

  if (in_out == SOCK_IN) {
    if (!GPU_node_graph_link(
            *graph, gpu_uniform_set_function_from_type(stack->type), {link}, {&stack->link}))
    {
      return nullptr;
    }
    return stack->link;
  }

  return link;
}

static void gpu_node_input_socket(
    GPUNodeGraph *graph, const bNode *bnode, GPUNode *node, GPUNodeStack *sock, const int index)
{
  if (sock->link) {
    gpu_node_input_link(node, sock->link, sock->type);
  }
  else if ((graph != nullptr) && (bnode != nullptr) &&
           (gpu_uniformbuffer_link(graph, bnode, sock, index, SOCK_IN) != nullptr))
  {
    gpu_node_input_link(node, sock->link, sock->type);
  }
  else {
    gpu_node_input_link(node, GPU_constant(*sock), sock->type);
  }
}

static void gpu_node_output(GPUNode *node, const GPUType type, GPUNodeLink **link)
{
  GPUOutput *output = MEM_new_zeroed<GPUOutput>("GPUOutput");

  output->type = type;
  output->node = node;

  if (link) {
    *link = output->link = gpu_node_link_create();
    output->link->link_type = GPU_NODE_LINK_OUTPUT;
    output->link->output = output;

    /* NOTE: the caller owns the reference to the link, GPUOutput
     * merely points to it, and if the node is destroyed it will
     * set that pointer to nullptr */
  }

  BLI_addtail(&node->outputs, output);
}

/* Uniform Attribute Functions */

static int uniform_attr_sort_cmp(const void *a, const void *b)
{
  const GPUUniformAttr *attr_a = static_cast<const GPUUniformAttr *>(a),
                       *attr_b = static_cast<const GPUUniformAttr *>(b);

  int cmps = strcmp(attr_a->name, attr_b->name);
  if (cmps != 0) {
    return cmps > 0 ? 1 : 0;
  }

  return (attr_a->use_dupli && !attr_b->use_dupli);
}

static uint uniform_attr_list_hash(const void *key)
{
  const GPUUniformAttrList *attrs = static_cast<const GPUUniformAttrList *>(key);
  return attrs->hash_code;
}

static bool uniform_attr_list_cmp(const void *a, const void *b)
{
  const GPUUniformAttrList *set_a = static_cast<const GPUUniformAttrList *>(a),
                           *set_b = static_cast<const GPUUniformAttrList *>(b);

  if (set_a->hash_code != set_b->hash_code || set_a->count != set_b->count) {
    return true;
  }

  GPUUniformAttr *attr_a = set_a->list.first(), *attr_b = set_b->list.first();

  for (; attr_a && attr_b; attr_a = attr_a->next, attr_b = attr_b->next) {
    if (!STREQ(attr_a->name, attr_b->name) || attr_a->use_dupli != attr_b->use_dupli) {
      return true;
    }
  }

  return attr_a || attr_b;
}

GHash *GPU_uniform_attr_list_hash_new(const char *info)
{
  return BLI_ghash_new(uniform_attr_list_hash, uniform_attr_list_cmp, info);
}

void GPU_uniform_attr_list_copy(GPUUniformAttrList *dest, const GPUUniformAttrList *src)
{
  dest->count = src->count;
  dest->hash_code = src->hash_code;
  BLI_duplicatelist(&dest->list, &src->list);
}

void GPU_uniform_attr_list_free(GPUUniformAttrList *set)
{
  set->count = 0;
  set->hash_code = 0;
  set->list.free_no_destruct();
}

void gpu_node_graph_finalize_uniform_attrs(GPUNodeGraph *graph)
{
  GPUUniformAttrList *attrs = &graph->uniform_attrs;
  BLI_assert(attrs->count == attrs->list.count());

  /* Sort the attributes by name to ensure a stable order. */
  BLI_listbase_sort(&attrs->list, uniform_attr_sort_cmp);

  /* Compute the indices and the hash code. */
  int next_id = 0;
  attrs->hash_code = 0;

  for (GPUUniformAttr &attr : attrs->list) {
    attr.id = next_id++;
    attrs->hash_code ^= BLI_ghashutil_uinthash(attr.hash_code + (1 << (attr.id + 1)));
  }
}

/* Attributes and Textures */

static char attr_prefix_get(const GPUMaterialAttribute *attr)
{
  if (attr->is_default_color) {
    return 'c';
  }
  if (attr->is_hair_length) {
    return 'l';
  }
  if (attr->is_hair_intercept) {
    return 'i';
  }
  switch (attr->type) {
    case CD_TANGENT:
      return 't';
    case CD_AUTO_FROM_NAME:
      return 'a';
    default:
      BLI_assert_msg(0, "GPUVertAttr Prefix type not found : This should not happen!");
      return '\0';
  }
}

static void attr_input_name(GPUMaterialAttribute *attr)
{
  /* NOTE: Replicate changes to mesh_render_data_create() in draw_cache_impl_mesh.cc */
  if (attr->type == CD_ORCO) {
    /* OPTI: orco is computed from local positions, but only if no modifier is present. */
    STRNCPY(attr->input_name, "orco");
  }
  else {
    attr->input_name[0] = attr_prefix_get(attr);
    attr->input_name[1] = '\0';
    if (attr->name[0] != '\0') {
      /* XXX FIXME: see notes in mesh_render_data_create() */
      GPU_vertformat_safe_attr_name(attr->name,
                                    MutableCStr(&attr->input_name[1], GPU_MAX_SAFE_ATTR_NAME));
    }
  }
}

/** Add a new varying attribute of given type and name. Returns nullptr if out of slots. */
static GPUMaterialAttribute *gpu_node_graph_add_attribute(GPUNodeGraph *graph,
                                                          eCustomDataType type,
                                                          const char *name,
                                                          const bool is_default_color,
                                                          const bool is_hair_length,
                                                          const bool is_hair_intercept)
{
  /* Find existing attribute. */
  int num_attributes = 0;
  GPUMaterialAttribute *attr = graph->attributes.first();
  for (; attr; attr = attr->next) {
    if (attr->type == type && STREQ(attr->name, name) &&
        attr->is_default_color == is_default_color && attr->is_hair_length == is_hair_length &&
        attr->is_hair_intercept == is_hair_intercept)
    {
      break;
    }
    num_attributes++;
  }

  /* Add new requested attribute if it's within GPU limits. */
  if (attr == nullptr && num_attributes < GPU_MAX_ATTR) {
    attr = MEM_new_zeroed<GPUMaterialAttribute>(__func__);
    attr->is_default_color = is_default_color;
    attr->is_hair_length = is_hair_length;
    attr->is_hair_intercept = is_hair_intercept;
    attr->type = type;
    STRNCPY(attr->name, name);
    attr_input_name(attr);
    attr->id = num_attributes;
    BLI_addtail(&graph->attributes, attr);
  }

  if (attr != nullptr) {
    attr->users++;
  }

  return attr;
}

/** Add a new uniform attribute of given type and name. Returns nullptr if out of slots. */
static GPUUniformAttr *gpu_node_graph_add_uniform_attribute(GPUNodeGraph *graph,
                                                            const char *name,
                                                            bool use_dupli)
{
  /* Find existing attribute. */
  GPUUniformAttrList *attrs = &graph->uniform_attrs;
  GPUUniformAttr *attr = attrs->list.first();

  for (; attr; attr = attr->next) {
    if (STREQ(attr->name, name) && attr->use_dupli == use_dupli) {
      break;
    }
  }

  if (attr == nullptr) {
    attr = MEM_new_zeroed<GPUUniformAttr>(__func__);
    STRNCPY(attr->name, name);
    attr->use_dupli = use_dupli;
    attr->hash_code = BLI_ghashutil_strhash_p(attr->name) << 1 | (attr->use_dupli ? 0 : 1);
    attr->id = -1;
    BLI_addtail(&attrs->list, attr);
    attrs->count++;
  }

  if (attr != nullptr) {
    attr->users++;
  }

  return attr;
}

/** Add a new uniform attribute of given type and name. Returns nullptr if out of slots. */
static GPULayerAttr *gpu_node_graph_add_layer_attribute(GPUNodeGraph *graph, const char *name)
{
  /* Find existing attribute. */
  ListBaseT<GPULayerAttr> *attrs = &graph->layer_attrs;
  GPULayerAttr *attr = attrs->first();

  for (; attr; attr = attr->next) {
    if (STREQ(attr->name, name)) {
      break;
    }
  }

  /* Add new requested attribute to the list. */
  if (attr == nullptr) {
    attr = MEM_new_zeroed<GPULayerAttr>(__func__);
    STRNCPY(attr->name, name);
    attr->hash_code = BLI_ghashutil_strhash_p(attr->name);
    BLI_addtail(attrs, attr);
  }

  if (attr != nullptr) {
    attr->users++;
  }

  return attr;
}

static bool gpu_image_user_match(const GPUMaterialTexture *tex, const ImageUser *iuser)
{
  const bool iuser_available = iuser != nullptr;
  if (tex->iuser_available != iuser_available) {
    return false;
  }

  return (tex->iuser_available) ? BKE_image_user_match(tex->iuser, *iuser) : true;
}

static GPUMaterialTexture *gpu_node_graph_add_texture(GPUNodeGraph *graph,
                                                      Image *ima,
                                                      ImageUser *iuser,
                                                      gpu::Texture **colorband,
                                                      gpu::Texture **sky,
                                                      bool is_tiled,
                                                      GPUSamplerState sampler_state)
{
  /* Find existing texture. */
  int num_textures = 0;
  GPUMaterialTexture *tex = graph->textures.first();
  for (; tex; tex = tex->next) {
    if (tex->ima == ima && tex->colorband == colorband && tex->sky == sky &&
        tex->sampler_state == sampler_state && gpu_image_user_match(tex, iuser))
    {
      break;
    }
    num_textures++;
  }

  /* Add new requested texture. */
  if (tex == nullptr) {
    tex = MEM_new<GPUMaterialTexture>(__func__);
    tex->ima = ima;
    if (iuser != nullptr) {
      tex->iuser = *iuser;
      tex->iuser_available = true;
    }
    tex->colorband = colorband;
    tex->sky = sky;
    tex->sampler_state = sampler_state;
    SNPRINTF(tex->sampler_name, "samp%d", num_textures);
    if (is_tiled) {
      SNPRINTF(tex->tiled_mapping_name, "tsamp%d", num_textures);
    }
    BLI_addtail(&graph->textures, tex);
  }

  tex->users++;

  return tex;
}

/* Creating Inputs */

GPUNodeLink *GPU_node_graph_attribute(GPUNodeGraph &graph,
                                      const eCustomDataType type,
                                      const char *name)
{
  GPUMaterialAttribute *attr = gpu_node_graph_add_attribute(
      &graph, type, name, false, false, false);

  /* Dummy fallback if out of slots. */
  if (attr == nullptr) {
    return (type == CD_ORCO) ? GPU_constant(float3(0.0f)) : GPU_constant(float4(0.0f));
  }

  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_ATTR;
  link->attr = attr;
  return link;
}

void GPU_node_graph_add_output_composite(GPUNodeGraph &graph, GPUNodeLink *link)
{
  GPUNodeGraphOutputLink *compositor_link = MEM_new_zeroed<GPUNodeGraphOutputLink>(__func__);
  compositor_link->outlink = link;
  BLI_addtail(&graph.outlink_compositor, compositor_link);
}

GPUNodeLink *GPU_attribute(GPUMaterial *mat, const eCustomDataType type, const char *name)
{
  if (type == CD_ORCO) {
    /* OPTI: orco might be computed from local positions and needs object information. */
    GPU_material_flag_set(mat, GPU_MATFLAG_OBJECT_INFO);
  }

  return GPU_node_graph_attribute(*gpu_material_node_graph(mat), type, name);
}

GPUNodeLink *GPU_attribute_default_color(GPUMaterial *mat)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUMaterialAttribute *attr = gpu_node_graph_add_attribute(
      graph, CD_AUTO_FROM_NAME, "", true, false, false);
  if (attr == nullptr) {
    return GPU_constant(float4(0.0f));
  }
  attr->is_default_color = true;
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_ATTR;
  link->attr = attr;
  return link;
}

GPUNodeLink *GPU_attribute_hair_length(GPUMaterial *mat)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUMaterialAttribute *attr = gpu_node_graph_add_attribute(
      graph, CD_AUTO_FROM_NAME, "", false, true, false);
  if (attr == nullptr) {
    return GPU_constant(0.0f);
  }
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_ATTR;
  link->attr = attr;
  return link;
}

GPUNodeLink *GPU_attribute_hair_intercept(GPUMaterial *mat)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUMaterialAttribute *attr = gpu_node_graph_add_attribute(
      graph, CD_AUTO_FROM_NAME, "", false, false, true);
  if (attr == nullptr) {
    return GPU_constant(0.0f);
  }
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_ATTR;
  link->attr = attr;
  return link;
}

GPUNodeLink *GPU_attribute_with_default(GPUMaterial *mat,
                                        const eCustomDataType type,
                                        const char *name,
                                        GPUDefaultValue default_value)
{
  GPUNodeLink *link = GPU_attribute(mat, type, name);
  if (link->link_type == GPU_NODE_LINK_ATTR) {
    link->attr->default_value = default_value;
  }
  return link;
}

GPUNodeLink *GPU_uniform_attribute(GPUMaterial *mat,
                                   const char *name,
                                   bool use_dupli,
                                   uint32_t *r_hash)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUUniformAttr *attr = gpu_node_graph_add_uniform_attribute(graph, name, use_dupli);

  /* Dummy fallback if out of slots. */
  if (attr == nullptr) {
    *r_hash = 0;
    return GPU_constant(float4(0.0f));
  }
  *r_hash = attr->hash_code;

  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_UNIFORM_ATTR;
  link->uniform_attr = attr;
  return link;
}

GPUNodeLink *GPU_layer_attribute(GPUMaterial *mat, const char *name)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPULayerAttr *attr = gpu_node_graph_add_layer_attribute(graph, name);

  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_LAYER_ATTR;
  link->layer_attr = attr;
  return link;
}

GPUNodeLink *GPU_differentiate_float_function(const char *function_name, const float filter_width)
{
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_DIFFERENTIATE_FLOAT_FN;
  link->differentiate_float.function_name = function_name;
  link->differentiate_float.filter_width = filter_width;
  return link;
}

GPUNodeLink *GPU_image(GPUMaterial *mat,
                       Image *ima,
                       ImageUser *iuser,
                       GPUSamplerState sampler_state)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_IMAGE;
  link->texture = gpu_node_graph_add_texture(
      graph, ima, iuser, nullptr, nullptr, false, sampler_state);
  return link;
}

GPUNodeLink *GPU_image_sky(GPUMaterial *mat,
                           int width,
                           int height,
                           const float *pixels,
                           float *layer,
                           GPUSamplerState sampler_state)
{
  gpu::Texture **sky = gpu_material_sky_texture_layer_set(mat, width, height, pixels, layer);

  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_IMAGE_SKY;
  link->texture = gpu_node_graph_add_texture(
      graph, nullptr, nullptr, nullptr, sky, false, sampler_state);
  return link;
}

void GPU_image_tiled(GPUMaterial *mat,
                     Image *ima,
                     ImageUser *iuser,
                     GPUSamplerState sampler_state,
                     GPUNodeLink **r_image_tiled_link,
                     GPUNodeLink **r_image_tiled_mapping_link)
{
  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUMaterialTexture *texture = gpu_node_graph_add_texture(
      graph, ima, iuser, nullptr, nullptr, true, sampler_state);

  (*r_image_tiled_link) = gpu_node_link_create();
  (*r_image_tiled_link)->link_type = GPU_NODE_LINK_IMAGE_TILED;
  (*r_image_tiled_link)->texture = texture;

  (*r_image_tiled_mapping_link) = gpu_node_link_create();
  (*r_image_tiled_mapping_link)->link_type = GPU_NODE_LINK_IMAGE_TILED_MAPPING;
  (*r_image_tiled_mapping_link)->texture = texture;
}

GPUNodeLink *GPU_color_band(GPUMaterial *mat, int size, float *pixels, float *r_row)
{
  gpu::Texture **colorband = gpu_material_ramp_texture_row_set(mat, size, pixels, r_row);
  MEM_delete(pixels);

  GPUNodeGraph *graph = gpu_material_node_graph(mat);
  GPUNodeLink *link = gpu_node_link_create();
  link->link_type = GPU_NODE_LINK_COLORBAND;
  link->texture = gpu_node_graph_add_texture(
      graph, nullptr, nullptr, colorband, nullptr, false, GPUSamplerState::internal_sampler());
  return link;
}

/* Creating Nodes */

#ifndef NDEBUG
static void gpu_function_count_params(const GPUFunction &function,
                                      int &r_input_count,
                                      int &r_output_count)
{
  r_input_count = 0;
  r_output_count = 0;
  for (int i = 0; i < function.totparam; i++) {
    if (function.paramqual[i] == FUNCTION_QUAL_OUT) {
      r_output_count++;
    }
    else {
      r_input_count++;
    }
  }
}

static bool gpu_node_graph_link_validate(const GPUFunction &function,
                                         const Span<GPUNodeLink *> inputs,
                                         const Span<GPUNodeLink **> outputs)
{
  int expected_inputs = 0;
  int expected_outputs = 0;
  gpu_function_count_params(function, expected_inputs, expected_outputs);
  if (inputs.size() != expected_inputs || outputs.size() != expected_outputs) {
    BLI_assert_msg(false, "GPU_node_graph_link: parameter count mismatch");
    return false;
  }

  Set<const GPUNodeLink *> seen_consumable_links;
  seen_consumable_links.reserve(inputs.size());
  for (const GPUNodeLink *link : inputs) {
    if (gpu_node_link_is_consumable(link) && !seen_consumable_links.add(link)) {
      BLI_assert_msg(false, "GPU_node_graph_link: duplicate consumable input link");
      return false;
    }
  }

  int64_t input_index = 0;
  for (int i = 0; i < function.totparam; i++) {
    if (function.paramqual[i] == FUNCTION_QUAL_OUT) {
      continue;
    }
    const GPUNodeLink *link = inputs[input_index++];
    if (link == nullptr) {
      BLI_assert_msg(false, "GPU_node_graph_link: null input link");
      return false;
    }
    if (!gpu_node_link_matches_param_type(*link, function.paramtype[i])) {
      BLI_assert_msg(false, "GPU_node_graph_link: input constant/uniform type mismatch");
      return false;
    }
  }

  return true;
}

static bool gpu_node_graph_stack_link_validate(const GPUFunction &function,
                                               const GPUNodeStack *in,
                                               const GPUNodeStack *out,
                                               const Span<GPUNodeLink *> extra_inputs,
                                               const Span<GPUNodeLink **> extra_outputs)
{
  Set<const GPUNodeLink *> seen_consumable_links;
  int stack_in_count = 0;
  if (in) {
    for (int i = 0; !in[i].end; i++) {
      if (in[i].type == GPU_NONE) {
        continue;
      }
      stack_in_count++;
      const GPUNodeLink *link = in[i].link;
      if (link == nullptr) {
        continue;
      }
      if (gpu_node_link_is_consumable(link) && !seen_consumable_links.add(link)) {
        BLI_assert_msg(false, "GPU_node_graph_stack_link: duplicate consumable input link");
        return false;
      }
      if (link->socket == nullptr && !gpu_node_link_matches_param_type(*link, in[i].type)) {
        BLI_assert_msg(false,
                       "GPU_node_graph_stack_link: stack input constant/uniform type mismatch");
        return false;
      }
    }
  }

  for (const GPUNodeLink *link : extra_inputs) {
    if (gpu_node_link_is_consumable(link) && !seen_consumable_links.add(link)) {
      BLI_assert_msg(false, "GPU_node_graph_stack_link: duplicate consumable input link");
      return false;
    }
  }

  int stack_out_count = 0;
  if (out) {
    for (int i = 0; !out[i].end; i++) {
      if (out[i].type != GPU_NONE) {
        stack_out_count++;
      }
    }
  }

  int expected_inputs = 0;
  int expected_outputs = 0;
  gpu_function_count_params(function, expected_inputs, expected_outputs);
  const int64_t needed_extra_inputs = std::max(0, expected_inputs - stack_in_count);
  const int64_t needed_extra_outputs = std::max(0, expected_outputs - stack_out_count);
  if (extra_inputs.size() != needed_extra_inputs || extra_outputs.size() != needed_extra_outputs) {
    BLI_assert_msg(false, "GPU_node_graph_stack_link: extra parameter count mismatch");
    return false;
  }

  int remaining_stack_inputs = stack_in_count;
  int64_t extra_in_index = 0;
  for (int i = 0; i < function.totparam; i++) {
    if (function.paramqual[i] == FUNCTION_QUAL_OUT) {
      continue;
    }
    if (remaining_stack_inputs > 0) {
      remaining_stack_inputs--;
      continue;
    }
    const GPUNodeLink *link = extra_inputs[extra_in_index++];
    if (link == nullptr) {
      BLI_assert_msg(false, "GPU_node_graph_stack_link: null extra input link");
      return false;
    }
    if (link->socket == nullptr && !gpu_node_link_matches_param_type(*link, function.paramtype[i]))
    {
      BLI_assert_msg(false,
                     "GPU_node_graph_stack_link: extra input constant/uniform type mismatch");
      return false;
    }
  }

  return true;
}
#endif

static void gpu_node_stack_cleanup_on_failure(GPUNodeStack *in,
                                              GPUNodeStack *out,
                                              const Span<GPUNodeLink *> extra_inputs,
                                              const Span<GPUNodeLink **> extra_outputs)
{
  if (in) {
    for (int i = 0; !in[i].end; i++) {
      if (in[i].type != GPU_NONE && gpu_node_link_is_consumable(in[i].link)) {
        gpu_node_link_free_unconsumed(in[i].link);
        in[i].link = nullptr;
      }
    }
  }
  gpu_node_links_free_unconsumed(extra_inputs);

  if (out) {
    for (int i = 0; !out[i].end; i++) {
      if (out[i].type != GPU_NONE) {
        out[i].link = nullptr;
      }
    }
  }
  gpu_node_outputs_clear(extra_outputs);
}

bool GPU_node_graph_link(GPUNodeGraph &graph,
                         const char *name,
                         const Span<GPUNodeLink *> inputs,
                         const Span<GPUNodeLink **> outputs)
{
  GPUFunction *function = gpu_material_library_get_function(name);
  if (!function) {
    fprintf(stderr, "GPU failed to find function %s\n", name);
    gpu_node_links_free_unconsumed(inputs);
    gpu_node_outputs_clear(outputs);
    return false;
  }

  BLI_assert(gpu_node_graph_link_validate(*function, inputs, outputs));

  GPUNode *node = gpu_node_create(name);
  int64_t input_index = 0;
  int64_t output_index = 0;

  for (int i = 0; i < function->totparam; i++) {
    if (function->paramqual[i] == FUNCTION_QUAL_OUT) {
      gpu_node_output(node, function->paramtype[i], outputs[output_index++]);
    }
    else {
      gpu_node_input_link(node, inputs[input_index++], function->paramtype[i]);
    }
  }

  BLI_addtail(&graph.nodes, node);
  return true;
}

bool GPU_node_graph_stack_link(GPUNodeGraph &graph,
                               const bNode *bnode,
                               const char *name,
                               GPUNodeStack *in,
                               GPUNodeStack *out,
                               const Span<GPUNodeLink *> extra_inputs,
                               const Span<GPUNodeLink **> extra_outputs)
{
  GPUFunction *function = gpu_material_library_get_function(name);
  if (!function) {
    fprintf(stderr, "GPU failed to find function %s\n", name);
    gpu_node_stack_cleanup_on_failure(in, out, extra_inputs, extra_outputs);
    return false;
  }

  BLI_assert(gpu_node_graph_stack_link_validate(*function, in, out, extra_inputs, extra_outputs));

  GPUNode *node = gpu_node_create(name);
  int totin = 0;
  int totout = 0;

  if (in) {
    for (int i = 0; !in[i].end; i++) {
      if (in[i].type != GPU_NONE) {
        gpu_node_input_socket(&graph, bnode, node, &in[i], i);
        totin++;
      }
    }
  }

  if (out) {
    for (int i = 0; !out[i].end; i++) {
      if (out[i].type != GPU_NONE) {
        gpu_node_output(node, out[i].type, &out[i].link);
        totout++;
      }
    }
  }

  int64_t extra_in_index = 0;
  int64_t extra_out_index = 0;

  for (int i = 0; i < function->totparam; i++) {
    if (function->paramqual[i] == FUNCTION_QUAL_OUT) {
      if (totout == 0) {
        gpu_node_output(node, function->paramtype[i], extra_outputs[extra_out_index++]);
      }
      else {
        totout--;
      }
    }
    else {
      if (totin == 0) {
        GPUNodeLink *link = extra_inputs[extra_in_index++];
        if (link->socket) {
          gpu_node_input_socket(nullptr, nullptr, node, link->socket, -1);
        }
        else {
          gpu_node_input_link(node, link, function->paramtype[i]);
        }
      }
      else {
        totin--;
      }
    }
  }

  BLI_addtail(&graph.nodes, node);
  return true;
}

bool GPU_stack_link_zone(GPUMaterial *material,
                         const bNode *bnode,
                         const char *name,
                         GPUNodeStack *in,
                         GPUNodeStack *out,
                         int zone_index,
                         bool is_zone_end,
                         int in_argument_count,
                         int out_argument_count)
{
  GPUNodeGraph *graph = gpu_material_node_graph(material);
  GPUNode *node;

  node = gpu_node_create(name);
  node->zone_index = zone_index;
  node->is_zone_end = is_zone_end;

  if (in) {
    for (int i = 0; !in[i].end; i++) {
      if (in[i].type != GPU_NONE) {
        gpu_node_input_socket(graph, bnode, node, &in[i], i);
      }
    }
  }

  if (out) {
    for (int i = 0; !out[i].end; i++) {
      if (out[i].type != GPU_NONE) {
        gpu_node_output(node, out[i].type, &out[i].link);
      }
    }
  }

  for (const auto [i, input] : node->inputs.enumerate()) {
    input.is_zone_io = i >= in_argument_count;
    input.is_duplicate = input.is_zone_io && is_zone_end;
  }
  for (const auto [i, output] : node->outputs.enumerate()) {
    output.is_zone_io = i >= out_argument_count;
    output.is_duplicate = output.is_zone_io;
  }

  BLI_addtail(&graph->nodes, node);

  return true;
}

/* Node Graph */

static void gpu_inputs_free(ListBaseT<GPUInput> *inputs)
{
  for (GPUInput &input : *inputs) {
    switch (input.source) {
      case GPU_SOURCE_ATTR:
        input.attr->users--;
        break;
      case GPU_SOURCE_UNIFORM_ATTR:
        input.uniform_attr->users--;
        break;
      case GPU_SOURCE_LAYER_ATTR:
        input.layer_attr->users--;
        break;
      case GPU_SOURCE_TEX:
        input.texture->users--;
        break;
      case GPU_SOURCE_TEX_TILED_MAPPING:
        /* Already handled by GPU_SOURCE_TEX. */
      default:
        break;
    }

    if (input.link) {
      gpu_node_link_free(input.link);
    }
  }

  inputs->free_no_destruct();
}

static void gpu_node_free(GPUNode *node)
{
  gpu_inputs_free(&node->inputs);

  for (GPUOutput &output : node->outputs) {
    if (output.link) {
      output.link->output = nullptr;
      gpu_node_link_free(output.link);
    }
  }

  node->outputs.free_no_destruct();
  MEM_delete(node);
}

void gpu_node_graph_free_nodes(GPUNodeGraph *graph)
{
  while (GPUNode *node = BLI_pophead(&graph->nodes)) {
    gpu_node_free(node);
  }

  graph->outlink_surface = nullptr;
  graph->outlink_volume = nullptr;
  graph->outlink_displacement = nullptr;
  graph->outlink_thickness = nullptr;
}

void gpu_node_graph_free(GPUNodeGraph *graph)
{
  graph->outlink_aovs.free_no_destruct();
  graph->material_functions.free_no_destruct();
  graph->outlink_compositor.free_no_destruct();
  gpu_node_graph_free_nodes(graph);

  graph->textures.free_no_destruct();
  graph->attributes.free_no_destruct();
  GPU_uniform_attr_list_free(&graph->uniform_attrs);
  graph->layer_attrs.free_no_destruct();
}

/* Prune Unused Nodes */

void gpu_nodes_tag(GPUNodeGraph *graph, GPUNodeLink *link_start, GPUNodeTag tag)
{
  if (!link_start || !link_start->output) {
    return;
  }

  Stack<GPUNode *> stack;
  Stack<GPUNode *> zone_stack;
  stack.push(link_start->output->node);

  while (!stack.is_empty() || !zone_stack.is_empty()) {
    GPUNode *node = !stack.is_empty() ? stack.pop() : zone_stack.pop();

    if (node->tag & tag) {
      continue;
    }

    node->tag |= tag;
    for (GPUInput &input : node->inputs) {
      if (input.link && input.link->output) {
        stack.push(input.link->output->node);
      }
    }

    /* Zone input nodes are implicitly linked to their corresponding zone output nodes,
     * even if there is no GPUNodeLink between them. */
    if (node->is_zone_end) {
      for (GPUNode &node2 : graph->nodes) {
        if (node2.zone_index == node->zone_index && !node2.is_zone_end && !(node2.tag & tag)) {
          node2.tag |= tag;
          for (GPUInput &input : node2.inputs) {
            if (input.link && input.link->output) {
              zone_stack.push(input.link->output->node);
            }
          }
        }
      }
    }
  }
}

void gpu_node_graph_prune_unused(GPUNodeGraph *graph)
{
  for (GPUNode &node : graph->nodes) {
    node.tag = GPU_NODE_TAG_NONE;
  }

  gpu_nodes_tag(graph, graph->outlink_surface, GPU_NODE_TAG_SURFACE);
  gpu_nodes_tag(graph, graph->outlink_volume, GPU_NODE_TAG_VOLUME);
  gpu_nodes_tag(graph, graph->outlink_displacement, GPU_NODE_TAG_DISPLACEMENT);
  gpu_nodes_tag(graph, graph->outlink_thickness, GPU_NODE_TAG_THICKNESS);

  for (GPUNodeGraphOutputLink &aovlink : graph->outlink_aovs) {
    gpu_nodes_tag(graph, aovlink.outlink, GPU_NODE_TAG_AOV);
  }
  for (GPUNodeGraphFunctionLink &funclink : graph->material_functions) {
    gpu_nodes_tag(graph, funclink.outlink, GPU_NODE_TAG_FUNCTION);
  }
  for (GPUNodeGraphOutputLink &compositor_link : graph->outlink_compositor) {
    gpu_nodes_tag(graph, compositor_link.outlink, GPU_NODE_TAG_COMPOSITOR);
  }

  for (GPUNode *node = graph->nodes.first(), *next = nullptr; node; node = next) {
    next = node->next;

    if (node->tag == GPU_NODE_TAG_NONE) {
      BLI_remlink(&graph->nodes, node);
      gpu_node_free(node);
    }
  }

  for (GPUMaterialAttribute *attr = graph->attributes.first(), *next = nullptr; attr; attr = next)
  {
    next = attr->next;
    if (attr->users == 0) {
      BLI_freelinkN(&graph->attributes, attr);
    }
  }

  for (GPUMaterialTexture *tex = graph->textures.first(), *next = nullptr; tex; tex = next) {
    next = tex->next;
    if (tex->users == 0) {
      BLI_freelinkN(&graph->textures, tex);
    }
  }

  GPUUniformAttrList *uattrs = &graph->uniform_attrs;

  for (GPUUniformAttr &attr : uattrs->list.items_mutable()) {
    if (attr.users == 0) {
      BLI_freelinkN(&uattrs->list, &attr);
      uattrs->count--;
    }
  }

  for (GPULayerAttr &attr : graph->layer_attrs.items_mutable()) {
    if (attr.users == 0) {
      BLI_freelinkN(&graph->layer_attrs, &attr);
    }
  }
}

void gpu_node_graph_optimize(GPUNodeGraph *graph)
{
  /* Replace all uniform node links with constant. */
  for (GPUNode &node : graph->nodes) {
    for (GPUInput &input : node.inputs) {
      if (input.link) {
        if (input.link->link_type == GPU_NODE_LINK_UNIFORM) {
          input.link->link_type = GPU_NODE_LINK_CONSTANT;
        }
      }
      if (input.source == GPU_SOURCE_UNIFORM) {
        input.source = (input.type == GPU_CLOSURE) ? GPU_SOURCE_STRUCT : GPU_SOURCE_CONSTANT;
      }
    }
  }

  /* TODO: Consider performing other node graph optimizations here. */
}

GPUNodeStack &GPU_node_get_input(const bNode &node,
                                 GPUNodeStack inputs[],
                                 const StringRef identifier)
{
  const bNodeSocket *input = node.input_by_identifier(UString(identifier));
  BLI_assert(input);
  return inputs[input->index()];
}

GPUNodeStack &GPU_node_get_output(const bNode &node,
                                  GPUNodeStack outputs[],
                                  const StringRef identifier)
{
  const bNodeSocket *output = node.output_by_identifier(UString(identifier));
  BLI_assert(output);
  return outputs[output->index()];
}

GPUNodeLink *GPU_node_get_input_link(const bNode &node,
                                     GPUNodeStack inputs[],
                                     const StringRef identifier)
{
  GPUNodeStack &input = GPU_node_get_input(node, inputs, identifier);
  if (input.link) {
    return input.link;
  }
  return GPU_uniform(input);
}

}  // namespace blender
