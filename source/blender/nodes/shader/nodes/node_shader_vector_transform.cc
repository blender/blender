/* SPDX-FileCopyrightText: 2013 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"
#include "node_util.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

namespace nodes::node_shader_vector_transform_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  b.add_input<decl::Vector>("Vector"_ustr)
      .default_value({0.5f, 0.5f, 0.5f})
      .min(-10000.0f)
      .max(10000.0f)
      .description("Vector, point, or normal which will be used for conversion between spaces");

  b.add_input<decl::Int>("LightIndex"_ustr).available(is_gpu_internal);

  b.add_output<decl::Vector>("Vector"_ustr);
}

static void node_shader_buts_vect_transform(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr,
              "vector_type",
              ui::ITEM_R_SPLIT_EMPTY_NAME | ui::ITEM_R_EXPAND,
              std::nullopt,
              ICON_NONE);
  layout.prop(ptr, "convert_from", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
  layout.prop(ptr, "convert_to", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
}

static void node_shader_init_vect_transform(bNodeTree * /*ntree*/, bNode *node)
{
  NodeShaderVectTransform *vect = MEM_new<NodeShaderVectTransform>("NodeShaderVectTransform");

  /* Convert World into Object Space per default. */
  vect->convert_to = SHD_VECT_TRANSFORM_SPACE_OBJECT;

  node->storage = vect;
}

static const char *get_gpufn_name_from_to(short from, short to, short vector_type)
{
  if (from == to) {
    return nullptr;
  }

#define SWITCH_VECTOR_TYPE(FROM, TO) \
  switch (vector_type) { \
    case SHD_VECT_TRANSFORM_TYPE_NORMAL: \
      return "normal_transform_" FROM "_to_" TO; \
    case SHD_VECT_TRANSFORM_TYPE_VECTOR: \
      return "direction_transform_" FROM "_to_" TO; \
    case SHD_VECT_TRANSFORM_TYPE_POINT: \
      return "point_transform_" FROM "_to_" TO; \
  } \
  break;

#define SWITCH_SPACE_TYPE(FROM) \
  switch (to) { \
    case SHD_VECT_TRANSFORM_SPACE_WORLD: \
      SWITCH_VECTOR_TYPE(FROM, "world"); \
    case SHD_VECT_TRANSFORM_SPACE_OBJECT: \
      SWITCH_VECTOR_TYPE(FROM, "object"); \
    case SHD_VECT_TRANSFORM_SPACE_CAMERA: \
      SWITCH_VECTOR_TYPE(FROM, "view"); \
    case SHD_VECT_TRANSFORM_SPACE_LIGHT: \
      SWITCH_VECTOR_TYPE(FROM, "light"); \
  } \
  break;

  switch (from) {
    case SHD_VECT_TRANSFORM_SPACE_WORLD:
      SWITCH_SPACE_TYPE("world");
    case SHD_VECT_TRANSFORM_SPACE_OBJECT:
      SWITCH_SPACE_TYPE("object");
    case SHD_VECT_TRANSFORM_SPACE_CAMERA:
      SWITCH_SPACE_TYPE("view");
    case SHD_VECT_TRANSFORM_SPACE_LIGHT:
      SWITCH_SPACE_TYPE("light");
  }

  BLI_assert_unreachable();
  return nullptr;

#undef SWITCH_VECTOR_SPACE
#undef SWITCH_VECTOR_TYPE
}

static int gpu_shader_vect_transform(GPUMaterial *mat,
                                     bNode *node,
                                     bNodeExecData * /*execdata*/,
                                     GPUNodeStack *in,
                                     GPUNodeStack *out)
{
  GPUNodeLink *inputlink;

  NodeShaderVectTransform *nodeprop = static_cast<NodeShaderVectTransform *>(node->storage);

  const bool has_light_space = ELEM(
      SHD_VECT_TRANSFORM_SPACE_LIGHT, nodeprop->convert_from, nodeprop->convert_to);

  if (has_light_space && !in[1].link) {
    /* Error: not linked to a light accumulation zone. */
    BLI_assert_unreachable();
    return false;
  }

  if (in[0].hasinput) {
    inputlink = in[0].link;
  }
  else {
    inputlink = GPU_uniform(in[0]);
  }

  const char *func_name = get_gpufn_name_from_to(
      nodeprop->convert_from, nodeprop->convert_to, nodeprop->type);

  if (func_name) {
    /* For cycles we have inverted Z */
    /* TODO: pass here the correct matrices */
    if (nodeprop->convert_from == SHD_VECT_TRANSFORM_SPACE_CAMERA &&
        nodeprop->convert_to != SHD_VECT_TRANSFORM_SPACE_CAMERA)
    {
      GPU_node_graph_link(GPU_material_node_graph(*mat), "invert_z", {inputlink}, {&inputlink});
    }

    if (has_light_space) {
      GPU_node_graph_link(GPU_material_node_graph(*mat),
                          func_name,
                          {in[1].link, inputlink, GPU_kernel_globals(), GPU_shading_data()},
                          {&out[0].link});
    }
    else {
      GPU_node_graph_link(GPU_material_node_graph(*mat),
                          func_name,
                          {inputlink, GPU_kernel_globals(), GPU_shading_data()},
                          {&out[0].link});
    }

    if (nodeprop->convert_to == SHD_VECT_TRANSFORM_SPACE_CAMERA &&
        nodeprop->convert_from != SHD_VECT_TRANSFORM_SPACE_CAMERA)
    {
      GPU_node_graph_link(
          GPU_material_node_graph(*mat), "invert_z", {out[0].link}, {&out[0].link});
    }
  }
  else {
    GPU_node_graph_link(GPU_material_node_graph(*mat), "set_rgb", {inputlink}, {&out[0].link});
  }

  if (nodeprop->type == SHD_VECT_TRANSFORM_TYPE_NORMAL) {
    GPU_node_graph_link(
        GPU_material_node_graph(*mat), "vector_normalize", {out[0].link}, {&out[0].link});
  }

  return true;
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  NodeItem res = empty();
  NodeShaderVectTransform *nodeprop = (NodeShaderVectTransform *)node_->storage;
  std::string fromspace;
  std::string tospace;
  std::string category;
  NodeItem vector = get_input_value("Vector", NodeItem::Type::Vector3);

  switch (nodeprop->convert_from) {
    case SHD_VECT_TRANSFORM_SPACE_WORLD:
      fromspace = "world";
      break;
    case SHD_VECT_TRANSFORM_SPACE_OBJECT:
      fromspace = "object";
      break;
    default:
      /* NOTE: SHD_VECT_TRANSFORM_SPACE_CAMERA/LIGHT don't have an implementation in MaterialX. */
      BLI_assert_unreachable();
      return vector;
  }

  switch (nodeprop->convert_to) {
    case SHD_VECT_TRANSFORM_SPACE_WORLD:
      tospace = "world";
      break;
    case SHD_VECT_TRANSFORM_SPACE_OBJECT:
      tospace = "object";
      break;
    default:
      /* NOTE: SHD_VECT_TRANSFORM_SPACE_CAMERA/LIGHT don't have an implementation in MaterialX. */
      BLI_assert_unreachable();
      return vector;
  }

  if (fromspace == tospace) {
    return vector;
  }

  switch (nodeprop->type) {
    case SHD_VECT_TRANSFORM_TYPE_POINT:
      category = "transformpoint";
      break;
    case SHD_VECT_TRANSFORM_TYPE_NORMAL:
      category = "transformnormal";
      break;
    case SHD_VECT_TRANSFORM_TYPE_VECTOR:
      category = "transformvector";
      break;
    default:
      BLI_assert_unreachable();
      return vector;
  }

  return create_node(category,
                     NodeItem::Type::Vector3,
                     {{"in", vector}, {"fromspace", val(fromspace)}, {"tospace", val(tospace)}});
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_vector_transform_cc

void register_node_type_sh_vect_transform()
{
  namespace file_ns = nodes::node_shader_vector_transform_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeVectorTransform"_ustr, SH_NODE_VECT_TRANSFORM);
  ntype.ui_name = "Vector Transform";
  ntype.ui_description =
      "Convert a vector, point, or normal between world, camera, and object coordinate space";
  ntype.enum_name_legacy = "VECT_TRANSFORM";
  ntype.nclass = NODE_CLASS_OP_VECTOR;
  ntype.declare = file_ns::node_declare;
  ntype.draw_buttons = file_ns::node_shader_buts_vect_transform;
  ntype.initfunc = file_ns::node_shader_init_vect_transform;
  bke::node_type_storage(ntype,
                         "NodeShaderVectTransform",
                         node_free_standard_storage<NodeShaderVectTransform>,
                         node_copy_standard_storage<NodeShaderVectTransform>);
  ntype.gather_link_search_ops = search_link_ops_for_shader_material_lighting_node;
  ntype.gpu_fn = file_ns::gpu_shader_vect_transform;
  ntype.materialx_fn = file_ns::node_shader_materialx;

  bke::node_register_type(ntype);
}

}  // namespace blender
