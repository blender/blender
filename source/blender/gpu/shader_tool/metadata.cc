/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shader_tool
 */

#include "metadata.hh"

namespace blender::gpu::shader::metadata {

std::string ParsedResource::serialize() const
{
  std::string res_condition_lambda;

  if (!res_condition.empty()) {
    res_condition_lambda = ", [](blender::Span<CompilationConstant> constants) { ";
    res_condition_lambda += res_condition;
    res_condition_lambda += "}";
  }

  std::stringstream ss;
  if (res_type == "legacy_info") {
    ss << "ADDITIONAL_INFO(" << var_name << ")";
  }
  else if (res_type == "legacy_iface") {
    ss << "VERTEX_OUT(" << var_type << "_t)";
  }
  else if (res_type == "resource_table") {
    if (!res_condition.empty()) {
      ss << ".additional_info_with_condition(\"" << var_type << "\"" << res_condition_lambda
         << ")";
    }
    else {
      ss << ".additional_info(\"" << var_type << "\")";
    }
  }
  else if (res_type == "sampler") {
    ss << ".sampler(" << res_slot;
    ss << ", ImageType::" << var_type;
    ss << ", \"" << var_name << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "image") {
    ss << ".image(" << res_slot;
    ss << ", blender::gpu::TextureFormat::" << res_format;
    ss << ", Qualifier::" << res_qualifier;
    ss << ", ImageReadWriteType::" << var_type;
    ss << ", \"" << var_name << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "uniform") {
    ss << ".uniform_buf(" << res_slot;
    ss << ", \"" << var_type << "\"";
    ss << ", \"" << var_name << var_array << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "storage" && contains_pointer) {
    /* Array of BDA pointers. Has to be bound using a buffer binding array. */
    ss << ".buffer_binding_array(" << res_slot;
    ss << ", Qualifier::" << res_qualifier;
    ss << ", \"" << var_type << "\"";
    ss << ", \"" << var_name << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "storage") {
    ss << ".storage_buf(" << res_slot;
    ss << ", Qualifier::" << res_qualifier;
    ss << ", \"" << var_type << "\"";
    ss << ", \"" << var_name << var_array << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "acceleration_structure") {
    ss << ".acceleration_structure(" << res_slot;
    ss << ", \"" << var_name << "\"";
    ss << ", Frequency::" << res_frequency;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "shared") {
    ss << "GROUP_SHARED(" << var_type << ", " << var_name << var_array << ")";
  }
  else if (res_type == "push_constant") {
    const std::string array_size = var_array.empty() ? "0" :
                                                       var_array.substr(1, var_array.size() - 2);
    ss << ".push_constant(Type::" << var_type << "_t";
    ss << ", \"" << var_name << "\"";
    ss << ", " << array_size;
    ss << res_condition_lambda << ")";
  }
  else if (res_type == "compilation_constant") {
    /* Needs to be defined on the shader declaration. */
    /* TODO(fclem): Add check that shader sets an existing compilation constant. */
    // ss << "COMPILATION_CONSTANT(" << var_type << ", " << var_name << ", " << res_value << ")";
    /* WORKAROUND: Avoid unused expression warning.  */
    ss << ".noop()\n";
  }
  else if (res_type == "specialization_constant") {
    ss << "SPECIALIZATION_CONSTANT(" << var_type << ", " << var_name << ", " << res_value << ")";
  }
  return ss.str();
}

std::string ParsedAttribute::serialize() const
{
  std::stringstream ss;
  if (interpolation_mode == "flat") {
    ss << "FLAT(" << var_type << ", " << var_name << ")";
  }
  else if (interpolation_mode == "smooth") {
    ss << "SMOOTH(" << var_type << ", " << var_name << ")";
  }
  else if (interpolation_mode == "no_perspective") {
    ss << "NO_PERSPECTIVE(" << var_type << ", " << var_name << ")";
  }
  return ss.str();
}

std::string StageInterface::serialize() const
{
  std::stringstream ss;
  ss << "GPU_SHADER_INTERFACE_INFO(" << name << "_t)\n";

  for (const auto &res : *this) {
    ss << res.serialize() << "\n";
  }

  ss << "GPU_SHADER_INTERFACE_END()\n";
  return ss.str();
}

std::string ParsedFragOuput::serialize() const
{
  std::stringstream ss;
  if (!dual_source.empty()) {
    ss << "FRAGMENT_OUT_DUAL(" << slot << ", " << var_type << ", " << var_name << ", "
       << "SRC_" << dual_source << ")";
  }
  else if (!raster_order_group.empty()) {
    ss << "FRAGMENT_OUT_ROG(" << slot << ", " << var_type << ", " << var_name << ", "
       << raster_order_group << ")";
  }
  else {
    ss << "FRAGMENT_OUT(" << slot << ", " << var_type << ", " << var_name << ")";
  }
  return ss.str();
}

std::string ParsedFragInput::serialize() const
{
  std::stringstream ss;
  ss << "SUBPASS_IN(" << slot << ", " << var_type << ", " << image_type << ", " << var_name << ", "
     << (raster_order_group.empty() ? "-1" : raster_order_group) << ")";
  return ss.str();
}

std::string FragmentOutputs::serialize() const
{
  std::stringstream ss;
  ss << "GPU_SHADER_CREATE_INFO(" << name << ")\n";

  for (const auto &res : *this) {
    ss << res.serialize() << "\n";
  }

  ss << "GPU_SHADER_CREATE_END()\n";
  return ss.str();
}

std::string FragmentInputs::serialize() const
{
  std::stringstream ss;
  ss << "GPU_SHADER_CREATE_INFO(" << name << ")\n";

  for (const auto &res : *this) {
    ss << res.serialize() << "\n";
  }

  ss << "GPU_SHADER_CREATE_END()\n";
  return ss.str();
}

std::string ParsedVertInput::serialize() const
{
  std::string res_condition_lambda;

  if (!res_condition.empty()) {
    res_condition_lambda = ", [](blender::Span<CompilationConstant> constants) { ";
    res_condition_lambda += res_condition;
    res_condition_lambda += "}";
  }

  std::stringstream ss;
  ss << ".vertex_in(" << slot << ", Type::" << var_type << "_t, \"" << var_name << "\""
     << res_condition_lambda << ")";
  return ss.str();
}

std::string VertexInputs::serialize() const
{
  std::stringstream ss;
  ss << "GPU_SHADER_CREATE_INFO(" << name << ")\n";

  for (const auto &res : *this) {
    ss << res.serialize() << "\n";
  }

  ss << "GPU_SHADER_CREATE_END()\n";
  return ss.str();
}

static std::string enum_to_string(metadata::Qualifier qualifier)
{
  switch (qualifier) {
    case metadata::Qualifier::in:
      return "in";
    case metadata::Qualifier::out:
      return "out";
    case metadata::Qualifier::inout:
      return "inout";
  }
  return "";
}

static std::string enum_to_string(metadata::Type type_enum)
{
  switch (type_enum) {
    case metadata::Type::float1:
      return "float1";
    case metadata::Type::float2:
      return "float2";
    case metadata::Type::float3:
      return "float3";
    case metadata::Type::float4:
      return "float4";
    case metadata::Type::float3x3:
      return "float3x3";
    case metadata::Type::float4x4:
      return "float4x4";
    case metadata::Type::int1:
      return "int1";
    case metadata::Type::int2:
      return "int2";
    case metadata::Type::int3:
      return "int3";
    case metadata::Type::int4:
      return "int4";
    case metadata::Type::bool1:
      return "bool1";
    case metadata::Type::sampler1DArray:
      return "sampler1DArray";
    case metadata::Type::sampler2DArray:
      return "sampler2DArray";
    case metadata::Type::sampler2D:
      return "sampler2D";
    case metadata::Type::sampler3D:
      return "sampler3D";
    case metadata::Type::Closure:
      return "Closure";
    case metadata::Type::KernelGlobals:
      return "KernelGlobals";
    case metadata::Type::ShadingData:
      return "ShadingData";
  }
  return "";
}

std::string Source::serialize(const std::string &function_name) const
{
  std::stringstream ss;
  ss << "static void " << function_name
     << "(GPUSource &source, GPUFunctionDictionary *g_functions, GPUPrintFormatMap *g_formats) "
        "{\n";
  for (auto function : functions) {
    ss << "  {\n";
    ss << "    Vector<metadata::ArgumentFormat> args = {\n";
    for (auto arg : function.arguments) {
      ss << "      "
         << "metadata::ArgumentFormat{"
         << "metadata::Qualifier::" << enum_to_string(arg.qualifier) << ", "
         << "metadata::Type::" << enum_to_string(arg.type) << ""
         << "},\n";
    }
    ss << "    };\n";
    ss << "    source.add_function(\"" << function.name << "\", args, g_functions);\n";
    ss << "  }\n";
  }
  for (auto builtin : builtins) {
    ss << "  source.add_builtin(metadata::Builtin(" << std::to_string(builtin) << "LLU));\n";
  }
  for (auto dependency : dependencies) {
    ss << "  source.add_dependency(\"" << dependency << "\");\n";
  }
  for (auto var : shared_variables) {
    ss << "  source.add_shared_variable(Type::" << var.type << "_t, \"" << var.name << "\");\n";
  }
  for (auto format : printf_formats) {
    ss << "  source.add_printf_format(uint32_t(" << std::to_string(format.hash) << "), "
       << format.format << ", g_formats);\n";
  }
  /* Avoid warnings. */
  ss << "  UNUSED_VARS(source, g_functions, g_formats);\n";
  ss << "}\n";
  return ss.str();
}

std::string Source::serialize_infos() const
{
  std::stringstream ss;
  ss << "#pragma once\n";
  ss << "\n";
  for (auto dependency : create_infos_dependencies) {
    ss << "#include \"" << dependency << "\"\n";
  }

  for (auto builtin : builtins) {
    if (builtin == Builtin::runtime_generated) {
      /* Do not serialize create infos for runtime generated files. */
      return ss.str();
    }
  }

  ss << "\n";
  for (auto define : create_infos_defines) {
    ss << define;
  }
  ss << "\n";
  for (auto vert_inputs : vertex_inputs) {
    ss << vert_inputs.serialize() << "\n";
  }
  ss << "\n";
  for (auto frag_outputs : fragment_outputs) {
    ss << frag_outputs.serialize() << "\n";
  }
  for (auto frag_inputs : fragment_inputs) {
    ss << frag_inputs.serialize() << "\n";
  }
  ss << "\n";
  for (auto iface : stage_interfaces) {
    ss << iface.serialize() << "\n";
  }
  ss << "\n";
  for (auto res_table : resource_tables) {
    ss << "GPU_SHADER_CREATE_INFO(" << res_table.name << ")\n";

    if (res_table.empty()) {
      /* Add unused define to avoid warning about unused expression. */
      ss << "DEFINE(\"EMPTY_CREATE_INFO\")\n";
    }
    for (const auto &res : res_table) {
      ss << res.serialize() << "\n";
    }
    ss << "GPU_SHADER_CREATE_END()\n";
  }
  ss << "\n";
  for (auto declaration : create_infos_declarations) {
    ss << declaration << "\n";
  }
  return ss.str();
}
}  // namespace blender::gpu::shader::metadata
