/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <memory>
#include <sstream>
#include <string>

#include <fmt/format.h>

#include "BLI_assert.hh"
#include "BLI_compute_context.hh"
#include "BLI_listbase.hh"
#include "BLI_map.hh"
#include "BLI_math_euler.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string_ref.hh"
#include "BLI_ustring.hh"
#include "BLI_vector_set.hh"

#include "GPU_debug.hh"
#include "GPU_material.hh"
#include "GPU_shader.hh"
#include "GPU_texture.hh"
#include "GPU_uniform_buffer.hh"

#include "gpu_shader_create_info.hh"

#include "DNA_customdata_types.h"
#include "DNA_node_types.h"

#include "IMB_colormanagement.hh"

#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_type_conversions.hh"

#include "COM_context.hh"
#include "COM_node_tree_evaluator.hh"
#include "COM_pixel_operation.hh"
#include "COM_result.hh"
#include "COM_scheduler.hh"
#include "COM_shader_node.hh"
#include "COM_shader_operation.hh"
#include "COM_utilities.hh"

namespace blender::compositor {

ShaderOperation::ShaderOperation(Context &context,
                                 NodeTreeEvaluator &node_tree_evaluator,
                                 const ComputeContext &compute_context)
    : PixelOperation(context, node_tree_evaluator, compute_context, false)
{
  const int64_t uuid = this->context().get_precision() == ResultPrecision::Full ? 0 : 1;
  material_ = GPU_material_from_callbacks(
      GPU_MAT_COMPOSITOR, &construct_material, &generate_code, this, uuid);
}

ShaderOperation::~ShaderOperation()
{
  GPU_material_free_single(material_);
}

void ShaderOperation::execute()
{
  GPU_debug_group_begin("ShaderOperation");
  const Domain domain = compute_domain();
  for (StringRef identifier : output_sockets_to_output_identifiers_map_.values()) {
    Result &result = this->get_result(identifier);
    const bNodeSocket *output_socket = output_identifiers_to_output_sockets_map_.lookup(
        identifier);
    result.allocate_texture(node_domains_.lookup(&output_socket->owner_node()));
  }

  gpu::Shader *shader = GPU_material_get_shader(material_);
  GPU_shader_bind(shader);

  bind_material_resources(shader);
  bind_inputs(shader);
  bind_outputs(shader);

  compute_dispatch_threads_at_least(shader, domain.data_size);

  GPU_texture_unbind_all();
  GPU_texture_image_unbind_all();
  GPU_uniformbuf_debug_unbind_all();
  GPU_shader_unbind();
  GPU_debug_group_end();
}

void ShaderOperation::bind_material_resources(gpu::Shader *shader)
{
  /* Bind the uniform buffer of the material if it exists. It may not exist if the GPU material has
   * no uniforms. */
  gpu::UniformBuf *ubo = GPU_material_uniform_buffer_get(material_);
  if (ubo) {
    GPU_uniformbuf_bind(ubo, GPU_shader_get_ubo_binding(shader, GPU_UBO_BLOCK_NAME));
  }

  /* Bind color band textures needed by curve and ramp nodes. */
  ListBaseT<GPUMaterialTexture> textures = GPU_material_textures(material_);
  for (GPUMaterialTexture &texture : textures) {
    if (texture.colorband) {
      const int texture_image_unit = GPU_shader_get_sampler_binding(shader, texture.sampler_name);
      GPU_texture_bind(*texture.colorband, texture_image_unit);
    }
  }
}

void ShaderOperation::bind_inputs(gpu::Shader *shader)
{
  /* Attributes represents the inputs of the operation and their names match those of the inputs of
   * the operation as well as the corresponding texture samples in the shader. */
  ListBaseT<GPUMaterialAttribute> attributes = GPU_material_attributes(material_);
  for (GPUMaterialAttribute &attribute : attributes) {
    get_input(attribute.name).bind_as_texture(shader, attribute.name);
  }
}

void ShaderOperation::bind_outputs(gpu::Shader *shader)
{
  for (StringRefNull output_identifier : output_sockets_to_output_identifiers_map_.values()) {
    get_result(output_identifier).bind_as_image(shader, output_identifier.c_str());
  }
}

void ShaderOperation::construct_material(void *thunk, GPUMaterial *material)
{
  ShaderOperation *operation = static_cast<ShaderOperation *>(thunk);
  operation->material_ = material;
  for (const bNode *node : operation->node_tree_evaluator_.pixel_compile_unit()) {
    operation->shader_nodes_.add_new(node, std::make_unique<ShaderNode>(*node));

    operation->link_node_inputs(*node);

    operation->shader_nodes_.lookup(node)->compile(material);

    operation->populate_results_for_node(*node);

    operation->compute_node_domain(*node);
  }
}

void ShaderOperation::link_node_inputs(const bNode &node)
{
  for (const bNodeSocket *input : node.input_sockets()) {
    /* The input is unavailable and unused, but it still needs to be linked as this is what the GPU
     * material compiler expects. */
    if (!is_socket_available(input)) {
      this->link_node_input_unavailable(*input);
      continue;
    }

    if (node_tree_evaluator_.schedule().unneeded_inputs.contains(input)) {
      this->link_node_input_unavailable(*input);
      continue;
    }

    const bNodeSocket *output = get_output_linked_to_input(*input);
    if (!output) {
      const InputDescriptor input_descriptor = input_descriptor_from_input_socket(input);
      if (!input_descriptor.implicit_input.has_value()) {
        /* No implicit input, so link a constant setter node for it that holds the input value. */
        this->link_node_input_constant(*input);
      }
      else {
        this->link_node_input_implicit(*input);
      }
      continue;
    }

    /* If the source node is part of the shader operation, then the link is internal to the GPU
     * material graph and is linked appropriately. */
    if (node_tree_evaluator_.pixel_compile_unit().contains(&output->owner_node())) {
      this->link_node_input_internal(*input, *output);
    }
    else {
      /* Otherwise, the source node is not part of the shader operation, then the link is
       * external to the GPU material graph and an input to the shader operation must be declared
       * and linked to the node input. */
      this->link_node_input_external(*input, *output);
    }

    /* Implicitly convert the input link type to the expected input type if needed. */
    this->convert_input_link_type(*input, *output);
  }
}

static const char *get_set_function_name(const ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "set_float";
    case ResultType::Float2:
      return "set_float2";
    case ResultType::Float3:
      return "set_float3";
    case ResultType::Float4:
      return "set_float4";
    case ResultType::Color:
      return "set_color";
    case ResultType::Int:
      return "set_int";
    case ResultType::Int2:
      return "set_int2";
    case ResultType::Int3:
      return "set_int3";
    case ResultType::Int4:
      return "set_int4";
    case ResultType::Bool:
      return "set_bool";
    case ResultType::Float4x4:
      return "set_float4x4";
    case ResultType::Menu:
      return "set_int";
    case ResultType::Quaternion:
      return "set_quaternion";
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

void ShaderOperation::link_node_input_unavailable(const bNodeSocket &input)
{
  ShaderNode &node = *shader_nodes_.lookup(&input.owner_node());
  GPUNodeStack &stack = node.get_input(input.identifier);

  /* Create a constant link with some zero value. The value is arbitrary and ignored. See the
   * method description. */
  stack.value = GPU_node_stack_default_value(stack.type);
  GPUNodeLink *link = GPU_constant(stack);

  const ResultType type = get_node_socket_result_type(&input);
  GPU_link(material_, get_set_function_name(type), link, &stack.link);
}

/* Initializes the given GPU node stack from the default value of the given input socket
 * and creates a constant or uniform link that references the typed stack storage. */
static GPUNodeLink *get_input_value_link(const bNodeSocket &input, GPUNodeStack &stack)
{
  /* Use a constant for socket types that rarely change like booleans and menus, and use a
   * uniform for socket types that might change a lot to avoid excessive shader recompilation. */
  switch (input.type) {
    case SOCK_INT: {
      stack.value = input.default_value_typed<bNodeSocketValueInt>()->value;
      return GPU_uniform(stack);
    }
    case SOCK_MENU: {
      stack.value = input.default_value_typed<bNodeSocketValueMenu>()->value;
      return GPU_constant(stack);
    }
    case SOCK_INT_VECTOR: {
      const bNodeSocketValueIntVector *storage =
          input.default_value_typed<bNodeSocketValueIntVector>();
      switch (storage->dimensions) {
        case 2:
          stack.value = int2(storage->value);
          return GPU_uniform(stack);
        case 3:
          stack.value = int3(storage->value);
          return GPU_uniform(stack);
        default:
          break;
      }
      break;
    }
    case SOCK_BOOLEAN: {
      stack.value = bool(input.default_value_typed<bNodeSocketValueBoolean>()->value);
      return GPU_constant(stack);
    }
    case SOCK_FLOAT: {
      stack.value = input.default_value_typed<bNodeSocketValueFloat>()->value;
      return GPU_uniform(stack);
    }
    case SOCK_VECTOR: {
      const bNodeSocketValueVector *storage = input.default_value_typed<bNodeSocketValueVector>();
      switch (storage->dimensions) {
        case 2:
          stack.value = float2(storage->value);
          return GPU_uniform(stack);
        case 3:
          stack.value = float3(storage->value);
          return GPU_uniform(stack);
        case 4:
          stack.value = float4(storage->value);
          return GPU_uniform(stack);
        default:
          break;
      }
      break;
    }
    case SOCK_RGBA: {
      stack.value = float4(Color(input.default_value_typed<bNodeSocketValueRGBA>()->value));
      return GPU_uniform(stack);
    }
    case SOCK_ROTATION: {
      const bNodeSocketValueRotation *rotation =
          input.default_value_typed<bNodeSocketValueRotation>();
      const math::EulerXYZ euler(float3(rotation->value_euler));
      stack.value = float4(math::to_quaternion(euler));
      return GPU_uniform(stack);
    }
    case SOCK_MATRIX:
      /* Matrix sockets do not have default values. */
      break;
    case SOCK_STRING:
    case SOCK_OBJECT:
    case SOCK_IMAGE:
    case SOCK_FONT:
    case SOCK_SCENE:
    case SOCK_TEXT_ID:
    case SOCK_MASK:
    case SOCK_BUNDLE:
    case SOCK_DYNAMIC:
    case SOCK_CLOSURE:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(get_node_socket_result_type(&input)));
      break;
    default:
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

void ShaderOperation::link_node_input_constant(const bNodeSocket &input)
{
  ShaderNode &node = *shader_nodes_.lookup(&input.owner_node());
  GPUNodeStack &stack = node.get_input(input.identifier);

  /* Matrix sockets have no socket default values, so we default initialize them. */
  if (input.type == SOCK_MATRIX) {
    GPU_link(material_, "set_float4x4_default", &stack.link);
    return;
  }

  GPUNodeLink *link = get_input_value_link(input, stack);

  const ResultType type = get_node_socket_result_type(&input);
  const char *function_name = get_set_function_name(type);
  GPU_link(material_, function_name, link, &stack.link);
}

void ShaderOperation::link_node_input_implicit(const bNodeSocket &input)
{
  ShaderNode &node = *shader_nodes_.lookup(&input.owner_node());
  GPUNodeStack &stack = node.get_input(input.identifier);

  const InputDescriptor input_descriptor = input_descriptor_from_input_socket(&input);
  const ImplicitInputType implicit_input = input_descriptor.implicit_input.value();

  /* An input was already declared for that implicit input, so no need to declare it again and we
   * just link it. */
  if (implicit_input_to_material_attribute_map_.contains(implicit_input)) {
    /* But first we update the domain priority of the input descriptor to be the higher priority of
     * the existing descriptor and the descriptor of the new input socket. That's because the same
     * implicit input might be used in inputs inside the shader operation which have different
     * priorities. */
    InputDescriptor &existing_input_descriptor = this->get_input_descriptor(
        implicit_inputs_to_input_identifiers_map_.lookup(implicit_input));
    existing_input_descriptor.domain_priority = math::min(
        existing_input_descriptor.domain_priority, input_descriptor.domain_priority);

    /* Link the attribute representing the shader operation input corresponding to the implicit
     * input. */
    stack.link = implicit_input_to_material_attribute_map_.lookup(implicit_input);
    return;
  }

  const int implicit_input_index = implicit_inputs_to_input_identifiers_map_.size();
  const std::string input_identifier = "implicit_input" + std::to_string(implicit_input_index);
  declare_input_descriptor(input_identifier, input_descriptor);

  /* Map the implicit input to the identifier of the operation input that was declared for it. */
  implicit_inputs_to_input_identifiers_map_.add_new(implicit_input, input_identifier);

  /* Add a new GPU attribute representing an input to the GPU material. Instead of using the
   * attribute directly, we link it to an appropriate set function and use its output link instead.
   * This is needed because the `gputype` member of the attribute is only initialized if it is
   * linked to a GPU node. */
  GPUNodeLink *attribute_link;
  GPU_link(material_,
           get_set_function_name(input_descriptor.type),
           GPU_attribute(material_, CD_AUTO_FROM_NAME, input_identifier.c_str()),
           &attribute_link);

  /* Map the implicit input to the attribute that was created for it. */
  implicit_input_to_material_attribute_map_.add(implicit_input, attribute_link);

  /* Link the attribute representing the shader operation input corresponding to the implicit
   * input. */
  stack.link = attribute_link;
}

void ShaderOperation::link_node_input_internal(const bNodeSocket &input_socket,
                                               const bNodeSocket &output_socket)
{
  ShaderNode &output_node = *shader_nodes_.lookup(&output_socket.owner_node());
  GPUNodeStack &output_stack = output_node.get_output(output_socket.identifier);

  ShaderNode &input_node = *shader_nodes_.lookup(&input_socket.owner_node());
  GPUNodeStack &input_stack = input_node.get_input(input_socket.identifier);

  input_stack.link = output_stack.link;
}

/* Creates a constant or a uniform link that references the single value of the given result. */
static GPUNodeLink *get_result_single_value_link(const Result &result)
{
  /* Use a constant for types that rarely change like booleans and menus, and use a uniform for
   * socket types that might change a lot to avoid excessive shader recompilation. */
  switch (result.type()) {
    case ResultType::Float:
      return GPU_uniform(&result.get_single_value<float>());
    case ResultType::Float2:
      return GPU_uniform(result.get_single_value<float2>());
    case ResultType::Float3:
      return GPU_uniform(result.get_single_value<float3>());
    case ResultType::Float4:
      return GPU_uniform(result.get_single_value<float4>());
    case ResultType::Color:
      return GPU_uniform(result.get_single_value<Color>());
    case ResultType::Int:
      return GPU_uniform(&result.get_single_value<int32_t>());
    case ResultType::Int2:
      return GPU_uniform(result.get_single_value<int2>());
    case ResultType::Int3:
      return GPU_uniform(result.get_single_value<int3>());
    case ResultType::Int4:
      return GPU_uniform(result.get_single_value<int4>());
    case ResultType::Bool:
      return GPU_constant(&result.get_single_value<bool>());
    case ResultType::Float4x4:
      return GPU_uniform(result.get_single_value<float4x4>().base_ptr());
    case ResultType::Menu:
      return GPU_constant(&result.get_single_value<nodes::MenuValue>().value);
    case ResultType::Quaternion:
      return GPU_uniform(result.get_single_value<math::Quaternion>());
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(result.type()));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

void ShaderOperation::link_node_input_external(const bNodeSocket &input_socket,
                                               const bNodeSocket &output_socket)
{
  ShaderNode &node = *shader_nodes_.lookup(&input_socket.owner_node());
  GPUNodeStack &stack = node.get_input(input_socket.identifier);

  /* The output is a single value, so create an internal constant link instead of declaring an
   * input for it, it follows that the result needs to be released since it will no longer be
   * referenced by the operation. */
  Result &result = node_tree_evaluator_.get_result_from_output_socket(output_socket);
  if (result.is_single_value()) {
    /* Single only types do not support GPU code path. */
    if (Result::is_single_value_only_type(result.type())) {
      this->link_node_input_unavailable(input_socket);
      result.release();
      return;
    }

    GPUNodeLink *link = get_result_single_value_link(result);
    const char *function_name = get_set_function_name(result.type());
    GPU_link(material_, function_name, link, &stack.link);
    result.release();
    return;
  }

  if (!output_to_material_attribute_map_.contains(&output_socket)) {
    /* No input was declared for that output yet, so declare it. */
    declare_operation_input(input_socket, output_socket);
  }
  else {
    /* An input was already declared for that same output socket, so no need to declare it again.
     * But we update the domain priority of the input descriptor to be the higher priority of the
     * existing descriptor and the descriptor of the new input socket. That's because the same
     * output might be connected to multiple inputs inside the shader operation which have
     * different priorities. */
    const std::string input_identifier = outputs_to_declared_inputs_map_.lookup(&output_socket);
    InputDescriptor &input_descriptor = this->get_input_descriptor(input_identifier);
    input_descriptor.domain_priority = math::min(
        input_descriptor.domain_priority,
        input_descriptor_from_input_socket(&input_socket).domain_priority);

    /* Increment the input's reference count. */
    inputs_to_reference_counts_map_.lookup(input_identifier)++;
  }

  /* Link the attribute representing the shader operation input corresponding to the given output
   * socket. */
  stack.link = output_to_material_attribute_map_.lookup(&output_socket);
}

ResultType ShaderOperation::get_source_output_type(const bNodeSocket &input,
                                                   const bNodeSocket &output)
{
  /* Output is inside the pixel operation, get its type from socket directly. */
  if (node_tree_evaluator_.pixel_compile_unit().contains(&output.owner_node())) {
    return get_node_socket_result_type(&output);
  }

  /* Otherwise, it is an external input and we know its result, so get the type from the result
   * directly. An exception is when the output is a single value only type, which is not supported
   * on GPU, so we assume the input type. */
  Result &result = node_tree_evaluator_.get_result_from_output_socket(output);
  if (Result::is_single_value_only_type(result.type())) {
    return get_node_socket_result_type(&input);
  }
  return result.type();
}

void ShaderOperation::declare_operation_input(const bNodeSocket &input_socket,
                                              const bNodeSocket &output_socket)
{
  const int input_index = output_to_material_attribute_map_.size();
  std::string input_identifier = "input" + std::to_string(input_index);

  /* Declare the input descriptor for this input and prefer to declare its type to be the same as
   * the type of the output because doing type conversion in the shader is much cheaper.  */
  InputDescriptor input_descriptor = input_descriptor_from_input_socket(&input_socket);
  input_descriptor.type = this->get_source_output_type(input_socket, output_socket);

  declare_input_descriptor(input_identifier, input_descriptor);

  /* Add a new GPU attribute representing an input to the GPU material. Instead of using the
   * attribute directly, we link it to an appropriate set function and use its output link instead.
   * This is needed because the `gputype` member of the attribute is only initialized if it is
   * linked to a GPU node. */
  GPUNodeLink *attribute_link;
  GPU_link(material_,
           get_set_function_name(input_descriptor.type),
           GPU_attribute(material_, CD_AUTO_FROM_NAME, input_identifier.c_str()),
           &attribute_link);

  /* Map the output socket to the attribute that was created for it. */
  output_to_material_attribute_map_.add(&output_socket, attribute_link);

  /* Map the identifier of the operation input to the output socket it is linked to. */
  inputs_to_linked_outputs_map_.add_new(input_identifier, &output_socket);

  /* Map the output socket to the identifier of the operation input that was declared for it. */
  outputs_to_declared_inputs_map_.add_new(&output_socket, input_identifier);

  /* Map the identifier of the operation input to a reference count of 1, this will later be
   * incremented if that same output was referenced again. */
  inputs_to_reference_counts_map_.add_new(input_identifier, 1);
}

void ShaderOperation::populate_results_for_node(const bNode &node)
{
  /* Only compute previews if they are needed and the node group is active. */
  const bool node_needs_preview = is_node_preview_needed(node);
  const bool needs_node_previews = flag_is_set(this->context().needed_side_effect_output_types(),
                                               SideEffectOutputTypes::NodePreviews);
  const bNodeSocket *preview_output = nullptr;
  if (node_needs_preview && needs_node_previews) {
    preview_output = find_preview_output_socket(node);
  }

  for (const bNodeSocket *output : node.output_sockets()) {
    if (!is_socket_available(output)) {
      continue;
    }

    /* If the output is referenced by the schedule outside of the pixel compile unit, then an
     * output result needs to be populated for it. */
    const bool is_operation_output = compute_output_reference_count(
                                         *output,
                                         node_tree_evaluator_.schedule(),
                                         &node_tree_evaluator_.pixel_compile_unit()) != 0;

    /* If the output is used as the node preview, then an output result needs to be populated for
     * it, and we additionally keep track of that output to later compute the previews from. */
    const bool is_preview_output = output == preview_output;
    if (is_preview_output) {
      preview_outputs_.add(output);
    }

    if (is_operation_output || is_preview_output) {
      populate_operation_result(*output);
    }
  }
}

static const char *get_store_function_name(ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "node_compositor_store_output_float";
    case ResultType::Float2:
      return "node_compositor_store_output_float2";
    case ResultType::Float3:
      return "node_compositor_store_output_float3";
    case ResultType::Float4:
      return "node_compositor_store_output_float4";
    case ResultType::Color:
      return "node_compositor_store_output_color";
    case ResultType::Int:
      return "node_compositor_store_output_int";
    case ResultType::Int2:
      return "node_compositor_store_output_int2";
    case ResultType::Int3:
      return "node_compositor_store_output_int3";
    case ResultType::Int4:
      return "node_compositor_store_output_int4";
    case ResultType::Bool:
      return "node_compositor_store_output_bool";
    case ResultType::Float4x4:
      return "node_compositor_store_output_float4x4";
    case ResultType::Menu:
      return "node_compositor_store_output_menu";
    case ResultType::Quaternion:
      return "node_compositor_store_output_quaternion";
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

void ShaderOperation::populate_operation_result(const bNodeSocket &output_socket)
{
  const uint output_id = output_sockets_to_output_identifiers_map_.size();
  std::string output_identifier = "output" + std::to_string(output_id);

  const ResultType result_type = get_node_socket_result_type(&output_socket);
  populate_result(output_identifier, result_type);

  /* Map the output socket to the identifier of the newly populated result. */
  output_sockets_to_output_identifiers_map_.add_new(&output_socket, output_identifier);
  output_identifiers_to_output_sockets_map_.add_new(output_identifier, &output_socket);

  ShaderNode &node = *shader_nodes_.lookup(&output_socket.owner_node());
  GPUNodeLink *output_link = node.get_output(output_socket.identifier).link;

  /* Link the output node stack to an output storer storing in the appropriate result. The result
   * is identified by its index in the operation and the index is encoded as a float to be passed
   * to the GPU function. Additionally, create an output link from the storer node to declare as an
   * output to the GPU material. This storer output link is a dummy link in the sense that its
   * value is ignored since it is already written in the output, but it is used to track nodes that
   * contribute to the output of the compositor node tree. */
  GPUNodeLink *storer_output_link;
  GPUNodeLink *id_link = GPU_constant(reinterpret_cast<float *>(const_cast<uint *>(&output_id)));
  const char *store_function_name = get_store_function_name(result_type);
  GPU_link(material_, store_function_name, id_link, output_link, &storer_output_link);

  /* Declare the output link of the storer node as an output of the GPU material to help the GPU
   * code generator to track the nodes that contribute to the output of the shader. */
  GPU_material_add_output_link_composite(material_, storer_output_link);
}

static GPUNodeLink *get_default_input_value_link(const ResultType type)
{
  const void *value = Result::cpp_type(type).default_value();
  switch (type) {
    case ResultType::Float:
    case ResultType::Float2:
    case ResultType::Float3:
    case ResultType::Float4:
    case ResultType::Color:
    case ResultType::Float4x4:
    case ResultType::Quaternion:
      return GPU_constant(static_cast<const float *>(value));
    case ResultType::Int:
    case ResultType::Int2:
    case ResultType::Int3:
    case ResultType::Int4:
    case ResultType::Menu:
      return GPU_constant(static_cast<const int *>(value));
    case ResultType::Bool:
      return GPU_constant(static_cast<const bool *>(value));
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

void ShaderOperation::convert_input_link_type(const bNodeSocket &input, const bNodeSocket &output)
{
  const ResultType source_type = this->get_source_output_type(input, output);
  const ResultType target_type = get_node_socket_result_type(&input);
  if (target_type == source_type) {
    return;
  }

  ShaderNode &input_node = *shader_nodes_.lookup(&input.owner_node());
  GPUNodeStack &input_stack = input_node.get_input(input.identifier);

  /* Conversion is not possible, link a zero constant instead. */
  const bke::DataTypeConversions &conversions = bke::get_implicit_type_conversions();
  if (!conversions.is_convertible(Result::cpp_type(source_type), Result::cpp_type(target_type))) {
    GPU_link(material_,
             get_set_function_name(target_type),
             get_default_input_value_link(target_type),
             &input_stack.link);
    return;
  }

  const UString function_name = UString(
      fmt::format("{}_to_{}", Result::type_name(source_type), Result::type_name(target_type)));

  if (source_type == ResultType::Color &&
      ELEM(target_type, ResultType::Float, ResultType::Int, ResultType::Bool))
  {
    float luminance_coefficients[3];
    IMB_colormanagement_get_luminance_coefficients(luminance_coefficients);
    GPU_link(material_,
             function_name.c_str(),
             input_stack.link,
             GPU_constant(luminance_coefficients),
             &input_stack.link);
  }
  else {
    GPU_link(material_, function_name.c_str(), input_stack.link, &input_stack.link);
  }
}

using namespace gpu::shader;

void ShaderOperation::generate_code(void *thunk,
                                    GPUMaterial *material,
                                    GPUCodegenOutput *code_generator_output)
{
  ShaderOperation *operation = static_cast<ShaderOperation *>(thunk);
  ShaderCreateInfo &shader_create_info = *reinterpret_cast<ShaderCreateInfo *>(
      code_generator_output->create_info);

  shader_create_info.local_group_size(16, 16);

  /* Add implementation for the functions inserted by the code generator.. */
  shader_create_info.typedef_source("gpu_shader_compositor_code_generation.glsl");

  /* The source shader is a compute shader with a main function that calls the dynamically
   * generated evaluate function. The evaluate function includes the serialized GPU material graph
   * preceded by code that initialized the inputs of the operation. Additionally, the storer
   * functions that writes the outputs are defined outside the evaluate function. */
  shader_create_info.compute_source("gpu_shader_compositor_main.glsl");

  std::string generated_resource_header = shader_create_info.typedef_source_generated;
  /* Insert resource declaration after types declaration. */
  generated_resource_header += "#ifdef CREATE_INFO_RES_PASS_compositor_nodetrees\n";
  generated_resource_header += "CREATE_INFO_RES_PASS_compositor_nodetrees\n";
  generated_resource_header += "#endif\n";
  generated_resource_header += "#ifdef CREATE_INFO_RES_BATCH_compositor_nodetrees\n";
  generated_resource_header += "CREATE_INFO_RES_BATCH_compositor_nodetrees\n";
  generated_resource_header += "#endif\n";
  generated_resource_header += "#ifdef CREATE_INFO_RES_GEOMETRY_compositor_nodetrees\n";
  generated_resource_header += "CREATE_INFO_RES_GEOMETRY_compositor_nodetrees\n";
  generated_resource_header += "#endif\n";
  generated_resource_header += "\n";

  shader_create_info.generated_sources.append(
      {"gpu_shader_compositor_nodetree_type.glsl", {}, generated_resource_header});

  std::string store_code = operation->generate_code_for_outputs(shader_create_info);
  shader_create_info.generated_sources.append(
      {"gpu_shader_compositor_store.glsl", {}, store_code});

  std::string eval_code;
  eval_code += "void evaluate()\n{\n";

  eval_code += operation->generate_code_for_inputs(material, shader_create_info);

  eval_code += code_generator_output->composite.serialized;

  eval_code += "}\n";

  /* Bit of a workaround. Make sure that the nodetree UBO is part of the compositor_nodetrees
   * interface and not the interface with the shader name. */
  for (auto &res : shader_create_info.batch_resources_) {
    res.info_name = "compositor_nodetrees";
  }
  for (auto &res : shader_create_info.pass_resources_) {
    res.info_name = "compositor_nodetrees";
  }
  for (auto &res : shader_create_info.geometry_resources_) {
    res.info_name = "compositor_nodetrees";
  }

  Vector<StringRefNull> dependencies = code_generator_output->composite.dependencies;
  dependencies.prepend("compositor_node_tree_infos.hh");
  dependencies.prepend("gpu_shader_compositor_texture_utilities.glsl");
  dependencies.prepend("gpu_shader_compositor_code_generation.glsl");

  shader_create_info.generated_sources.append(
      {"gpu_shader_compositor_eval.glsl", dependencies, eval_code});
}

/* Texture storers in the shader always take a [i]vec4 as an argument, so encode each type in an
 * [i]vec4 appropriately. */
static const char *glsl_store_expression_from_result_type(ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "vec4(value)";
    case ResultType::Float2:
      return "vec4(value, 0.0f, 0.0f)";
    case ResultType::Float3:
      return "vec4(value, 0.0f)";
    case ResultType::Float4:
      return "value";
    case ResultType::Color:
      return "value";
    case ResultType::Int:
      return "ivec4(value)";
    case ResultType::Int2:
      return "ivec4(value, 0, 0)";
    case ResultType::Int3:
      return "ivec4(value, 0)";
    case ResultType::Int4:
      return "ivec4(value)";
    case ResultType::Bool:
      return "ivec4(int(value))";
    case ResultType::Float4x4:
      return "value";
    case ResultType::Menu:
      return "ivec4(value)";
    case ResultType::Quaternion:
      return "value";
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

static ImageType gpu_image_type_from_result_type(const ResultType type)
{
  switch (type) {
    case ResultType::Float:
    case ResultType::Float2:
    case ResultType::Float3:
    case ResultType::Color:
    case ResultType::Float4:
    case ResultType::Quaternion:
      return ImageType::Float2D;
    case ResultType::Int:
    case ResultType::Int2:
    case ResultType::Int3:
    case ResultType::Int4:
    case ResultType::Bool:
    case ResultType::Menu:
      return ImageType::Int2D;
    case ResultType::Float4x4:
      return ImageType::Float2DArray;
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return ImageType::Float2D;
}

std::string ShaderOperation::generate_code_for_outputs(ShaderCreateInfo &shader_create_info)
{
  const std::string store_float_function_header = "void store_float(const uint id, float value)";
  const std::string store_float2_function_header = "void store_float2(const uint id, vec2 value)";
  const std::string store_float3_function_header = "void store_float3(const uint id, vec3 value)";
  const std::string store_float4_function_header = "void store_float4(const uint id, vec4 value)";
  const std::string store_color_function_header = "void store_color(const uint id, vec4 value)";
  const std::string store_int_function_header = "void store_int(const uint id, int value)";
  const std::string store_int2_function_header = "void store_int2(const uint id, ivec2 value)";
  const std::string store_int3_function_header = "void store_int3(const uint id, ivec3 value)";
  const std::string store_int4_function_header = "void store_int4(const uint id, ivec4 value)";
  const std::string store_bool_function_header = "void store_bool(const uint id, bool value)";
  const std::string store_float4x4_function_header =
      "void store_float4x4(const uint id, float4x4 value)";
  const std::string store_menu_function_header = "void store_menu(const uint id, int value)";
  const std::string store_quaternion_function_header =
      "void store_quaternion(const uint id, vec4 value)";

  /* Each of the store functions is essentially a single switch case on the given ID, so start by
   * opening the function with a curly bracket followed by opening a switch statement in each of
   * the functions. */
  std::stringstream store_float_function;
  std::stringstream store_float2_function;
  std::stringstream store_float3_function;
  std::stringstream store_float4_function;
  std::stringstream store_color_function;
  std::stringstream store_int_function;
  std::stringstream store_int2_function;
  std::stringstream store_int3_function;
  std::stringstream store_int4_function;
  std::stringstream store_bool_function;
  std::stringstream store_float4x4_function;
  std::stringstream store_menu_function;
  std::stringstream store_quaternion_function;
  const std::string store_function_start = "\n{\n  switch (id) {\n";
  store_float_function << store_float_function_header << store_function_start;
  store_float2_function << store_float2_function_header << store_function_start;
  store_float3_function << store_float3_function_header << store_function_start;
  store_float4_function << store_float4_function_header << store_function_start;
  store_color_function << store_color_function_header << store_function_start;
  store_int_function << store_int_function_header << store_function_start;
  store_int2_function << store_int2_function_header << store_function_start;
  store_int3_function << store_int3_function_header << store_function_start;
  store_int4_function << store_int4_function_header << store_function_start;
  store_bool_function << store_bool_function_header << store_function_start;
  store_float4x4_function << store_float4x4_function_header << store_function_start;
  store_menu_function << store_menu_function_header << store_function_start;
  store_quaternion_function << store_quaternion_function_header << store_function_start;

  shader_create_info.builtins(BuiltinBits::GLOBAL_INVOCATION_ID);

  int output_index = 0;
  for (StringRefNull output_identifier : output_sockets_to_output_identifiers_map_.values()) {
    const Result &result = get_result(output_identifier);

    /* Add a write-only image for this output where its values will be written. */
    shader_create_info.image(output_index,
                             result.get_gpu_texture_format(),
                             Qualifier::write,
                             ImageReadWriteType(gpu_image_type_from_result_type(result.type())),
                             output_identifier,
                             Frequency::PASS);
    output_index++;

    const std::string case_identifier = StringRef(output_identifier).drop_known_prefix("output");
    const std::string case_line = "    case " + case_identifier + ":\n";
    const std::string break_line = "      break;\n";

    const std::string store_expression = glsl_store_expression_from_result_type(result.type());

    /* Add a case for the index of this output followed by a break statement. */
    std::stringstream common_case_code;
    common_case_code << case_line;
    common_case_code << "      imageStore(" << output_identifier
                     << ", ivec2(gl_GlobalInvocationID.xy), " << store_expression << ");\n";
    common_case_code << break_line;

    /* Only add the case to the function with the matching type. */
    switch (result.type()) {
      case ResultType::Float:
        store_float_function << common_case_code.str();
        break;
      case ResultType::Float2:
        store_float2_function << common_case_code.str();
        break;
      case ResultType::Float3:
        store_float3_function << common_case_code.str();
        break;
      case ResultType::Float4:
        store_float4_function << common_case_code.str();
        break;
      case ResultType::Color:
        store_color_function << common_case_code.str();
        break;
      case ResultType::Int:
        store_int_function << common_case_code.str();
        break;
      case ResultType::Int2:
        store_int2_function << common_case_code.str();
        break;
      case ResultType::Int3:
        store_int3_function << common_case_code.str();
        break;
      case ResultType::Int4:
        store_int4_function << common_case_code.str();
        break;
      case ResultType::Bool:
        store_bool_function << common_case_code.str();
        break;
      case ResultType::Float4x4:
        /* Each column of the matrix is stored in one layer of the texture. */
        store_float4x4_function << case_line;
        store_float4x4_function << "      for (int i = 0; i < 4; i++) {\n";
        store_float4x4_function << "        imageStore(" << output_identifier
                                << ", ivec3(gl_GlobalInvocationID.xy, i), value[i]);\n";
        store_float4x4_function << "      }\n";
        store_float4x4_function << break_line;
        break;
      case ResultType::Menu:
        store_menu_function << common_case_code.str();
        break;
      case ResultType::Quaternion:
        store_quaternion_function << common_case_code.str();
        break;
      case ResultType::String:
      case ResultType::Object:
      case ResultType::Image:
      case ResultType::Font:
      case ResultType::Scene:
      case ResultType::Text:
      case ResultType::Mask:
      case ResultType::Bundle:
      case ResultType::Closure:
        /* Single only types do not support GPU code path. */
        BLI_assert(Result::is_single_value_only_type(result.type()));
        BLI_assert_unreachable();
        break;
    }
  }

  /* Close the previously opened switch statement as well as the function itself. */
  const std::string store_function_end = "  }\n}\n\n";
  store_float_function << store_function_end;
  store_float2_function << store_function_end;
  store_float3_function << store_function_end;
  store_float4_function << store_function_end;
  store_color_function << store_function_end;
  store_int_function << store_function_end;
  store_int2_function << store_function_end;
  store_int3_function << store_function_end;
  store_int4_function << store_function_end;
  store_bool_function << store_function_end;
  store_float4x4_function << store_function_end;
  store_menu_function << store_function_end;
  store_quaternion_function << store_function_end;

  return store_float_function.str() + store_float2_function.str() + store_float3_function.str() +
         store_float4_function.str() + store_color_function.str() + store_int_function.str() +
         store_int2_function.str() + store_int3_function.str() + store_int4_function.str() +
         store_bool_function.str() + store_float4x4_function.str() + store_menu_function.str() +
         store_quaternion_function.str();
}

static const char *glsl_type_from_result_type(ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "float";
    case ResultType::Float2:
      return "vec2";
    case ResultType::Float3:
      return "vec3";
    case ResultType::Float4:
      return "vec4";
    case ResultType::Color:
      return "vec4";
    case ResultType::Int:
      return "int";
    case ResultType::Int2:
      return "ivec2";
    case ResultType::Int3:
      return "ivec3";
    case ResultType::Int4:
      return "ivec4";
    case ResultType::Bool:
      return "bool";
    case ResultType::Float4x4:
      return "float4x4";
    case ResultType::Menu:
      return "int";
    case ResultType::Quaternion:
      return "vec4";
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

/* Texture loaders in the shader always return an [i]vec4, so a swizzle is needed to retrieve the
 * actual value for each type. */
static const char *glsl_swizzle_from_result_type(ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "x";
    case ResultType::Float2:
      return "xy";
    case ResultType::Float3:
      return "xyz";
    case ResultType::Float4:
      return "xyzw";
    case ResultType::Color:
      return "rgba";
    case ResultType::Int:
      return "x";
    case ResultType::Int2:
      return "xy";
    case ResultType::Int3:
      return "xyz";
    case ResultType::Int4:
      return "xyzw";
    case ResultType::Bool:
      return "x";
    case ResultType::Float4x4:
      return "xyzw";
    case ResultType::Menu:
      return "x";
    case ResultType::Quaternion:
      return "xyzw";
    case ResultType::String:
    case ResultType::Object:
    case ResultType::Image:
    case ResultType::Font:
    case ResultType::Scene:
    case ResultType::Text:
    case ResultType::Mask:
    case ResultType::Bundle:
    case ResultType::Closure:
      /* Single only types do not support GPU code path. */
      BLI_assert(Result::is_single_value_only_type(type));
      BLI_assert_unreachable();
      break;
  }

  BLI_assert_unreachable();
  return nullptr;
}

std::string ShaderOperation::generate_code_for_inputs(GPUMaterial *material,
                                                      ShaderCreateInfo &shader_create_info)
{
  /* The attributes of the GPU material represents the inputs of the operation. */
  ListBaseT<GPUMaterialAttribute> attributes = GPU_material_attributes(material);

  if (attributes.is_empty()) {
    return "";
  }

  std::string code;

  /* Add a texture sampler for each of the inputs with the same name as the attribute, we start
   * counting the sampler slot location from the number of textures in the material, since some
   * sampler slots may be reserved for things like color band textures. */
  const ListBaseT<GPUMaterialTexture> textures = GPU_material_textures(material);
  int input_slot_location = textures.count();
  for (GPUMaterialAttribute &attribute : attributes) {
    const InputDescriptor &input_descriptor = get_input_descriptor(attribute.name);
    shader_create_info.sampler(input_slot_location,
                               gpu_image_type_from_result_type(input_descriptor.type),
                               attribute.name,
                               Frequency::PASS);
    input_slot_location++;
  }

  /* Declare a struct called var_attrs that includes an appropriately typed member for each of the
   * inputs. The names of the members should be the letter v followed by the ID of the attribute
   * corresponding to the input. Such names are expected by the code generator. */
  std::stringstream declare_attributes;
  declare_attributes << "struct {\n";
  for (GPUMaterialAttribute &attribute : attributes) {
    const InputDescriptor &input_descriptor = get_input_descriptor(attribute.name);
    const std::string type = glsl_type_from_result_type(input_descriptor.type);
    declare_attributes << "  " << type << " v" << attribute.id << ";\n";
  }
  declare_attributes << "} var_attrs;\n\n";

  code += declare_attributes.str();

  /* The texture loader utilities are needed to sample the input textures and initialize the
   * attributes. */
  shader_create_info.typedef_source("gpu_shader_compositor_texture_utilities.glsl");

  /* Initialize each member of the previously declared struct by loading its corresponding texture
   * with an appropriate swizzle and cast for its type. */
  std::stringstream initialize_attributes;
  for (GPUMaterialAttribute &attribute : attributes) {
    const InputDescriptor &input_descriptor = get_input_descriptor(attribute.name);
    initialize_attributes << "var_attrs.v" << attribute.id << " = ";
    if (input_descriptor.type == ResultType::Float4x4) {
      initialize_attributes << "texture_load_float4x4(" << attribute.name
                            << ", ivec2(gl_GlobalInvocationID.xy));\n";
    }
    else {
      const std::string swizzle = glsl_swizzle_from_result_type(input_descriptor.type);
      const std::string type = glsl_type_from_result_type(input_descriptor.type);
      initialize_attributes << type << "(texture_load(" << attribute.name;
      initialize_attributes << ", ivec2(gl_GlobalInvocationID.xy))." << swizzle << ");\n";
    }
  }
  initialize_attributes << "\n";

  code += initialize_attributes.str();

  return code;
}

}  // namespace blender::compositor
