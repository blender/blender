/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * Descriptor type used to define shader structure, resources and interfaces.
 */

#include "BLI_map.hh"
#include "BLI_set.hh"
#include "BLI_string_ref.hh"

#include "BKE_global.hh"

#include "GPU_capabilities.hh"
#include "GPU_context.hh"
#include "GPU_platform.hh"
#include "GPU_shader.hh"

#include "gpu_shader_create_info.hh"
#include "gpu_shader_create_info_private.hh"
#include "gpu_shader_dependency_private.hh"

#undef GPU_SHADER_NAMED_INTERFACE_INFO
#undef GPU_SHADER_INTERFACE_INFO
#undef GPU_SHADER_CREATE_INFO
#undef GPU_SHADER_NAMED_INTERFACE_END
#undef GPU_SHADER_INTERFACE_END
#undef GPU_SHADER_CREATE_END

namespace blender {

namespace gpu::shader {

using CreateInfoDictionary = Map<StringRef, ShaderCreateInfo *>;
using InterfaceDictionary = Map<StringRef, StageInterfaceInfo *>;

static CreateInfoDictionary *g_create_infos = nullptr;
static InterfaceDictionary *g_interfaces = nullptr;

/* -------------------------------------------------------------------- */
/** \name Check Backend Support
 *
 * \{ */

static bool is_vulkan_compatible_interface(const StageInterfaceInfo &iface)
{
  if (iface.instance_name.is_empty()) {
    return true;
  }

  bool use_flat = false;
  bool use_smooth = false;
  bool use_noperspective = false;
  for (const StageInterfaceInfo::InOut &attr : iface.inouts) {
    switch (attr.interp) {
      case Interpolation::FLAT:
        use_flat = true;
        break;
      case Interpolation::SMOOTH:
        use_smooth = true;
        break;
      case Interpolation::NO_PERSPECTIVE:
        use_noperspective = true;
        break;
    }
  }
  int num_used_interpolation_types = (use_flat ? 1 : 0) + (use_smooth ? 1 : 0) +
                                     (use_noperspective ? 1 : 0);

#if 0
  if (num_used_interpolation_types > 1) {
    std::cout << "'" << iface.name << "' uses multiple interpolation types\n";
  }
#endif

  return num_used_interpolation_types <= 1;
}

bool ShaderCreateInfo::is_vulkan_compatible() const
{
  /* Vulkan doesn't support setting an interpolation mode per attribute in a struct. */
  for (const StageInterfaceInfo *iface : vertex_out_interfaces_) {
    if (!is_vulkan_compatible_interface(*iface)) {
      return false;
    }
  }
  for (const StageInterfaceInfo *iface : geometry_out_interfaces_) {
    if (!is_vulkan_compatible_interface(*iface)) {
      return false;
    }
  }

  return true;
}

/** \} */

ShaderCreateInfo::ShaderCreateInfo(const char *name) : name_(name)
{
  bool last_char_is_underscore = false;
  /* Escape the shader name to be able to use it inside an identifier. */
  for (char &c : name_) {
    if (!std::isalnum(c)) {
      c = '_';
    }
    if (c == '_' && last_char_is_underscore) {
      /* Avoid GLSL warning about double underscore being reserved. */
      c = 'w';
    }
    last_char_is_underscore = c == '_';
  }
}

std::string ShaderCreateInfo::resource_guard_defines(Span<CompilationConstant> constants) const
{
  std::string defines;
  defines += "#define CREATE_INFO_" + name_ + "\n";
  for (const auto &additional_info : additional_infos_) {
    const ShaderCreateInfo &info = *reinterpret_cast<const ShaderCreateInfo *>(
        gpu_shader_create_info_get(additional_info.name.c_str()));

    if (additional_info.conditions.evaluate(constants)) {
      defines += info.resource_guard_defines(constants);
    }
  }
  return defines;
}

std::string ShaderCreateInfo::iface_guard_defines() const
{
  std::string defines;
  for (const StageInterfaceInfo *interface : this->vertex_out_interfaces_) {
    defines += "#define IFACE_INFO_" + interface->name + "\n";
  }
  return defines;
}

void ShaderCreateInfo::finalize(const bool recursive)
{
  if (finalized_) {
    return;
  }
  finalized_ = true;

  auto deps_merged = std::make_unique<Set<StringRefNull>>();

  validate_vertex_attributes();

  for (const auto &additional_info : additional_infos_) {

    /* Fetch create info. */
    const ShaderCreateInfo &info = *reinterpret_cast<const ShaderCreateInfo *>(
        gpu_shader_create_info_get(additional_info.name.c_str()));

    if (recursive) {
      const_cast<ShaderCreateInfo &>(info).finalize(recursive);
    }
    else {
      BLI_assert(info.finalized_);
    }

    interface_names_size_ += info.interface_names_size_;

    /* NOTE: EEVEE Materials can result in nested includes. To avoid duplicate
     * shader resources, we need to avoid inserting duplicates.
     * TODO: Optimize create info preparation to include each individual "additional_info"
     * only a single time. */
    vertex_out_interfaces_.extend_non_duplicates(info.vertex_out_interfaces_);
    specialization_constants_.extend_non_duplicates(info.specialization_constants_);
    compilation_constants_.extend_non_duplicates(info.compilation_constants_);

    shared_variables_.extend(info.shared_variables_);

    /* Insert with duplicate check. */
    defines_.extend_non_duplicates(info.defines_);
    typedef_sources_.extend_non_duplicates(info.typedef_sources_);

    for (const auto &res : info.push_constants_) {
      extend_predicate(push_constants_, res, additional_info.conditions);
    }
    for (const auto &res : info.pass_resources_) {
      extend_predicate(pass_resources_, res, additional_info.conditions);
    }
    for (const auto &res : info.batch_resources_) {
      extend_predicate(batch_resources_, res, additional_info.conditions);
    }
    for (const auto &res : info.geometry_resources_) {
      extend_predicate(geometry_resources_, res, additional_info.conditions);
    }
    for (const auto &res : info.vertex_inputs_) {
      extend_predicate(vertex_inputs_, res, additional_info.conditions);
    }
    for (const auto &res : info.fragment_outputs_) {
      extend_predicate(fragment_outputs_, res, additional_info.conditions);
    }
    for (const auto &res : info.subpass_inputs_) {
      extend_predicate(subpass_inputs_, res, additional_info.conditions);
    }
    for (const auto &res : info.geometry_out_interfaces_) {
      extend_predicate(geometry_out_interfaces_, res, additional_info.conditions);
    }

    validate_vertex_attributes(&info);

    /* API-specific parameters.
     * We will only copy API-specific parameters if they are otherwise unassigned. */
#ifdef WITH_METAL_BACKEND
    if (mtl_max_threads_per_threadgroup_ == 0) {
      mtl_max_threads_per_threadgroup_ = info.mtl_max_threads_per_threadgroup_;
    }
#endif
    with_fast_math_ &= info.with_fast_math_;

    if (info.early_fragment_test_) {
      early_fragment_test_ = true;
      depth_write_ = DepthWrite::UNCHANGED;
    }
    /* Modify depth write if has been changed from default.
     * `UNCHANGED` implies gl_FragDepth is not used at all. */
    if (info.depth_write_ != DepthWrite::UNCHANGED) {
      depth_write_ = info.depth_write_;
    }

    /* Inherit builtin bits from additional info. */
    builtins_.extend(info.builtins_);

    /* TODO(fclem): We need to reintroduce this check before compiling.
     * The issue is that the new SRT paradigm allows for conflicting resources if they are not
     * defined at the same time (using compilation constants). */
    // validate_merge(info);

    if (!deps_merged->add(info.name_)) {
      assert_no_overlap(info, false, "additional info already merged via another info");
    }

    if (info.compute_layout_.local_size_x != -1) {
      assert_no_overlap(
          info, compute_layout_.local_size_x == -1, "Compute layout already defined");
      compute_layout_ = info.compute_layout_;
    }

    if (!info.vertex_source_.is_empty()) {
      assert_no_overlap(info, vertex_source_.is_empty(), "Vertex source already existing");
      vertex_source_ = info.vertex_source_;
    }
    if (!info.geometry_source_.is_empty()) {
      assert_no_overlap(info, geometry_source_.is_empty(), "Geometry source already existing");
      geometry_source_ = info.geometry_source_;
      geometry_layout_ = info.geometry_layout_;
    }
    if (!info.fragment_source_.is_empty()) {
      assert_no_overlap(info, fragment_source_.is_empty(), "Fragment source already existing");
      fragment_source_ = info.fragment_source_;
    }
    if (!info.compute_source_.is_empty()) {
      assert_no_overlap(info, compute_source_.is_empty(), "Compute source already existing");
      compute_source_ = info.compute_source_;
    }

    if (info.vertex_entry_fn_ != "main") {
      assert_no_overlap(info, vertex_entry_fn_ == "main", "Vertex function already existing");
      vertex_entry_fn_ = info.vertex_entry_fn_;
    }
    if (info.geometry_entry_fn_ != "main") {
      assert_no_overlap(info, geometry_entry_fn_ == "main", "Geometry function already existing");
      geometry_entry_fn_ = info.geometry_entry_fn_;
    }
    if (info.fragment_entry_fn_ != "main") {
      assert_no_overlap(info, fragment_entry_fn_ == "main", "Fragment function already existing");
      fragment_entry_fn_ = info.fragment_entry_fn_;
    }
    if (info.compute_entry_fn_ != "main") {
      assert_no_overlap(info, compute_entry_fn_ == "main", "Compute function already existing");
      compute_entry_fn_ = info.compute_entry_fn_;
    }
  }

  if (!geometry_source_.is_empty() && flag_is_set(this->builtins_combined(), BuiltinBits::LAYER)) {
    std::cout << name_
              << ": Validation failed. BuiltinBits::LAYER shouldn't be used with geometry shaders."
              << std::endl;
    BLI_assert(0);
  }
}

void ShaderCreateInfo::assert_no_overlap(const ShaderCreateInfo &info,
                                         const bool test,
                                         const StringRefNull error) const
{
  if (!test) {
    std::cout << name_ << ": Validation failed while merging " << info.name_ << " : ";
    std::cout << error << std::endl;
    BLI_assert(0);
  }
}

void ShaderCreateInfo::set_resource_slot(Resource &res,
                                         int &images,
                                         int &samplers,
                                         int &ubos,
                                         int &ssbos,
                                         int &acceleration_structures,
                                         int &buffer_binding_arrays) const
{
  switch (res.bind_type) {
    case Resource::BindType::UNIFORM_BUFFER:
      res.slot = ubos++;
      break;
    case Resource::BindType::STORAGE_BUFFER:
      res.slot = ssbos++;
      break;
    case Resource::BindType::SAMPLER:
      res.slot = samplers++;
      break;
    case Resource::BindType::IMAGE:
      res.slot = images++;
      break;
    case Resource::BindType::ACCELERATION_STRUCTURE:
      res.slot = acceleration_structures++;
      break;
    case Resource::BindType::BUFFER_BINDING_ARRAY:
      res.slot = buffer_binding_arrays++;
      break;
  }
}

std::string ShaderCreateInfo::check_error() const
{
  std::string error;

  /* At least a vertex shader and a fragment shader are required, or only a compute shader. */
  if (this->compute_source_.is_empty()) {
    if (this->vertex_source_.is_empty()) {
      error += "Missing vertex shader in " + this->name_ + ".\n";
    }
    if (this->fragment_source_.is_empty()) {
      error += "Missing fragment shader in " + this->name_ + ".\n";
    }
  }
  else {
    if (!this->vertex_source_.is_empty()) {
      error += "Compute shader has vertex_source_ shader attached in " + this->name_ + ".\n";
    }
    if (!this->geometry_source_.is_empty()) {
      error += "Compute shader has geometry_source_ shader attached in " + this->name_ + ".\n";
    }
    if (!this->fragment_source_.is_empty()) {
      error += "Compute shader has fragment_source_ shader attached in " + this->name_ + ".\n";
    }
  }

  if (!this->geometry_source_.is_empty()) {
    if (flag_is_set(this->builtins_combined(), BuiltinBits::BARYCENTRIC_COORD)) {
      error += "Shader " + this->name_ +
               " has geometry stage and uses barycentric coordinates. This is not allowed as "
               "fallback injects a geometry stage.\n";
    }
    if (flag_is_set(this->builtins_combined(), BuiltinBits::VIEWPORT_INDEX)) {
      error += "Shader " + this->name_ +
               " has geometry stage and uses multi-viewport. This is not allowed as "
               "fallback injects a geometry stage.\n";
    }
    if (flag_is_set(this->builtins_combined(), BuiltinBits::LAYER)) {
      error += "Shader " + this->name_ +
               " has geometry stage and uses layer output. This is not allowed as "
               "fallback injects a geometry stage.\n";
    }
  }

  if ((G.debug & G_DEBUG_GPU) == 0) {
    return error;
  }

#if 0 /* TODO(fclem): See if this is still needed without any named interface. */
  if (flag_is_set(this->builtins_combined(),
                  BuiltinBits::BARYCENTRIC_COORD | BuiltinBits::VIEWPORT_INDEX |
                      BuiltinBits::LAYER))
  {
    for (const StageInterfaceInfo *interface : this->vertex_out_interfaces_) {
      if (interface->instance_name.is_empty()) {
        error += "Shader " + this->name_ + " uses interface " + interface->name +
                 " that doesn't contain an instance name, but is required for the fallback "
                 "geometry shader.\n";
      }
    }
  }
#endif

  for (const StageInterfaceInfo *interface : this->vertex_out_interfaces_) {
    for (const StageInterfaceInfo::InOut &inout : interface->inouts) {
      if (inout.name.is_array()) {
        error += "Shader " + this->name_ + " : \"" + interface->name + "." + inout.name + "\":";
        error += " Array types are not allowed in shader stage interfaces.\n";
      }
      if (ELEM(inout.type, Type::float3x3_t, Type::float4x4_t)) {
        error += "Shader " + this->name_ + " : \"" + interface->name + "." + inout.name + "\":";
        error += " Matrix types are not allowed in shader stage interfaces.\n";
      }
    }
  }

  if (!this->is_vulkan_compatible()) {
    error += this->name_ +
             " contains a stage interface using an instance name and mixed interpolation modes. "
             "This is not compatible with Vulkan and need to be adjusted.\n";
  }

  /* Validate specialization constants. */
  for (int i = 0; i < specialization_constants_.size(); i++) {
    for (int j = i + 1; j < specialization_constants_.size(); j++) {
      if (specialization_constants_[i].name == specialization_constants_[j].name) {
        error += this->name_ + " contains two specialization constants with the name: " +
                 std::string(specialization_constants_[i].name);
      }
    }
  }

  /* Validate compilation constants. */
  for (int i = 0; i < compilation_constants_.size(); i++) {
    for (int j = i + 1; j < compilation_constants_.size(); j++) {
      if (compilation_constants_[i].name == compilation_constants_[j].name) {
        error += this->name_ + " contains two compilation constants with the name: " +
                 std::string(compilation_constants_[i].name);
      }
    }
  }

  /* Validate shared variables. */
  for (int i = 0; i < shared_variables_.size(); i++) {
    for (int j = i + 1; j < shared_variables_.size(); j++) {
      if (shared_variables_[i].name == shared_variables_[j].name) {
        error += this->name_ + " contains two specialization constants with the name: " +
                 std::string(shared_variables_[i].name);
      }
    }
  }

  /* Check same bind-points usage. */
  Set<int> images, samplers, ubos, ssbos, acceleration_structures, buffer_binding_arrays;

  auto register_resource = [&](const Resource &res) -> bool {
    switch (res.bind_type) {
      case Resource::BindType::UNIFORM_BUFFER:
        return ubos.add(res.slot);
      case Resource::BindType::STORAGE_BUFFER:
        return ssbos.add(res.slot);
      case Resource::BindType::SAMPLER:
        return samplers.add(res.slot);
      case Resource::BindType::IMAGE:
        return images.add(res.slot);
      case Resource::BindType::ACCELERATION_STRUCTURE:
        return acceleration_structures.add(res.slot);
      case Resource::BindType::BUFFER_BINDING_ARRAY:
        return buffer_binding_arrays.add(res.slot);
      default:
        return false;
    }
  };

  auto print_error_msg = [&](const Resource &res, const Vector<Resource> &resources) {
    auto print_resource_name = [&](const Resource &res) {
      switch (res.bind_type) {
        case Resource::BindType::UNIFORM_BUFFER:
          error += "Uniform Buffer " + res.uniformbuf.name;
          break;
        case Resource::BindType::STORAGE_BUFFER:
          error += "Storage Buffer " + res.storagebuf.name;
          break;
        case Resource::BindType::SAMPLER:
          error += "Sampler " + res.sampler.name;
          break;
        case Resource::BindType::IMAGE:
          error += "Image " + res.image.name;
          break;
        case Resource::BindType::ACCELERATION_STRUCTURE:
          error += "Acceleration Structure " + res.acceleration_structure.name;
          break;
        case Resource::BindType::BUFFER_BINDING_ARRAY:
          error += "Buffer Binding Array " + res.buffer_binding_array.name;
          break;
        default:
          error += "Unknown Type";
          break;
      }
    };

    for (const Resource &_res : resources) {
      if (&res != &_res && res.bind_type == _res.bind_type && res.slot == _res.slot) {
        error += name_ + ": Validation failed : Overlapping ";
        print_resource_name(res);
        error += " and ";
        print_resource_name(_res);
        error += " at binding location " + std::to_string(res.slot) + "\n";
      }
    }
  };

  for (const auto &res : batch_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }

  for (const auto &res : pass_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }

  for (const auto &res : geometry_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }

  return error;
}

void ShaderCreateInfo::validate_merge(const ShaderCreateInfo &other_info)
{
  /* Check same bind-points usage in OGL. */
  Set<int> images, samplers, ubos, ssbos, acceleration_structures, buffer_binding_arrays;

  auto register_resource = [&](const Resource &res) -> bool {
    switch (res.bind_type) {
      case Resource::BindType::UNIFORM_BUFFER:
        return images.add(res.slot);
      case Resource::BindType::STORAGE_BUFFER:
        return samplers.add(res.slot);
      case Resource::BindType::SAMPLER:
        return ubos.add(res.slot);
      case Resource::BindType::IMAGE:
        return ssbos.add(res.slot);
      case Resource::BindType::ACCELERATION_STRUCTURE:
        return acceleration_structures.add(res.slot);
      case Resource::BindType::BUFFER_BINDING_ARRAY:
        return buffer_binding_arrays.add(res.slot);
      default:
        return false;
    }
  };

  auto print_error_msg = [&](const Resource &res, const Vector<Resource> &resources) {
    auto print_resource_name = [&](const Resource &res) {
      switch (res.bind_type) {
        case Resource::BindType::UNIFORM_BUFFER:
          std::cout << "Uniform Buffer " << res.uniformbuf.name;
          break;
        case Resource::BindType::STORAGE_BUFFER:
          std::cout << "Storage Buffer " << res.storagebuf.name;
          break;
        case Resource::BindType::SAMPLER:
          std::cout << "Sampler " << res.sampler.name;
          break;
        case Resource::BindType::IMAGE:
          std::cout << "Image " << res.image.name;
          break;
        case Resource::BindType::ACCELERATION_STRUCTURE:
          std::cout << "Acceleration Structure " << res.acceleration_structure.name;
          break;
        case Resource::BindType::BUFFER_BINDING_ARRAY:
          std::cout << "Buffer Binding Array " << res.buffer_binding_array.name;
          break;
        default:
          std::cout << "Unknown Type";
          break;
      }
    };

    for (const Resource &_res : resources) {
      if (&res != &_res && res.bind_type == _res.bind_type && res.slot == _res.slot) {
        std::cout << name_ << ": Validation failed : Overlapping ";
        print_resource_name(res);
        std::cout << " and ";
        print_resource_name(_res);
        std::cout << " at (" << res.slot << ") while merging " << other_info.name_ << std::endl;
      }
    }
  };

  for (auto &res : batch_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }

  for (auto &res : pass_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }

  for (auto &res : geometry_resources_) {
    if (register_resource(res) == false) {
      print_error_msg(res, resources_get_all_());
    }
  }
}

void ShaderCreateInfo::validate_vertex_attributes(const ShaderCreateInfo *other_info)
{
  uint32_t attr_bits = 0;
  for (const int attr_index : vertex_inputs_.index_range()) {
    const VertIn &attr = vertex_inputs_[attr_index];
    if (attr.type == Type::float3x3_t) {
      std::cout << name_ << ": \"" << attr.name << "\" : float3x3 unsupported as vertex attribute."
                << std::endl;
      BLI_assert(0);
    }
    if (attr.type == Type::float4x4_t) {
      std::cout << name_ << ": \"" << attr.name << "\" : float4x4 unsupported as vertex attribute."
                << std::endl;
      BLI_assert(0);
    }
    if (attr.name.is_array()) {
      std::cout << name_ << ": \"" << attr.name
                << "\" : arrays are unsupported as vertex attribute." << std::endl;
      BLI_assert(0);
    }
    if (attr.index >= 16 || attr.index < 0) {
      std::cout << name_ << ": Invalid index for attribute \"" << attr.name << "\"" << std::endl;
      BLI_assert(0);
    }

    /* The same attribute reached through multiple additional infos is kept until conditions are
     * evaluated when compiling. */
    if (vertex_inputs_.as_span().take_front(attr_index).contains(attr)) {
      continue;
    }

    uint32_t attr_new = 0;
    if (attr.type == Type::float4x4_t) {
      for (int i = 0; i < 4; i++) {
        attr_new |= 1 << (attr.index + i);
      }
    }
    else {
      attr_new |= 1 << attr.index;
    }

    if ((attr_bits & attr_new) != 0) {
      std::cout << name_ << ": Attribute \"" << attr.name
                << "\" overlap one or more index from another attribute."
                   " Note that mat4 takes up 4 indices.";
      if (other_info) {
        std::cout << " While merging " << other_info->name_ << std::endl;
      }
      std::cout << std::endl;
      BLI_assert(0);
    }
    attr_bits |= attr_new;
  }
}

}  // namespace gpu::shader

using namespace blender::gpu::shader;

#define GPU_SHADER_NAMED_INTERFACE_INFO(_interface, _inst_name) \
  StageInterfaceInfo *ptr_##_interface = new StageInterfaceInfo(#_interface, #_inst_name); \
  StageInterfaceInfo &_interface = *ptr_##_interface; \
  g_interfaces->add_new(#_interface, ptr_##_interface); \
  _interface

#define GPU_SHADER_INTERFACE_INFO(_interface) \
  StageInterfaceInfo *ptr_##_interface = new StageInterfaceInfo(#_interface); \
  StageInterfaceInfo &_interface = *ptr_##_interface; \
  g_interfaces->add_new(#_interface, ptr_##_interface); \
  _interface

#define GPU_SHADER_CREATE_INFO(_info) \
  ShaderCreateInfo *ptr_##_info = new ShaderCreateInfo(#_info); \
  ShaderCreateInfo &_info = *ptr_##_info; \
  g_create_infos->add_new(#_info, ptr_##_info); \
  _info

#define GPU_SHADER_NAMED_INTERFACE_END(_inst_name) ;
#define GPU_SHADER_INTERFACE_END() ;
#define GPU_SHADER_CREATE_END() ;

/* WORKAROUND(@fclem): Undefine constants defined by system headers to fix warnings.
 * This is caused by the macros copy system made for compatibility of the Create info system before
 * BSL 5.3. Can be phased out after BSL 5.3 is default everywhere. */
#undef M_PI
#undef M_TAU
#undef M_PI_2
#undef M_PI_4
#undef M_SQRT2
#undef M_SQRT1_2
#undef M_SQRT3
#undef M_SQRT1_3
#undef M_1_PI
#undef M_E
#undef M_LOG2E
#undef M_LOG10E
#undef M_LN2
#undef M_LN10
#undef NAN_FLT
#undef UNPACK2
#undef UNPACK3
#undef UNPACK4
#undef SHRT_MAX
#undef INT_MAX
#undef USHRT_MAX
#undef UINT_MAX
#undef FLT_MAX
#undef FLT_MIN
#undef FLT_EPSILON

#ifdef _MSC_VER
/* Disable optimization for this function with MSVC. It does not like the fact
 * shaders info are declared in the same function (same basic block or not does
 * not change anything).
 * Since it is just a function called to register shaders (once),
 * the fact it's optimized or not does not matter, it's not on any hot
 * code path. */
#  pragma optimize("", off)
#endif

/* Split functions to avoid stack overflow on windows. */
static void init_compositor_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_compositor_infos_list.hh"
}

static void init_draw_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_draw_infos_list.hh"
}

static void init_eevee_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_eevee_infos_list.hh"

  if (GPU_stencil_classify_buffer_workaround()) {
    /* WORKAROUND: Adding a dummy buffer that isn't used fixes a bug inside the Qualcomm driver. */
    eevee_deferred_tile_classify.storage_buf(
        12, Qualifier::read_write, "uint", "dummy_workaround_buf[]");
  }
}

static void init_overlay_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_select_id_infos_list.hh"
/* Requires select id infos. */
#include "glsl_overlay_infos_list.hh"
}

static void init_image_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_image_infos_list.hh"
}

static void init_gpencil_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_gpencil_infos_list.hh"
}

static void init_workbench_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_workbench_infos_list.hh"
}

static void init_gpu_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_gpu_infos_list.hh"
}

static void init_ocio_infos()
{
/* Declare, register and construct the infos. */
#include "glsl_ocio_infos_list.hh"
}

static void init_osd_infos()
{
/* Declare, register and construct the infos. */
#ifdef WITH_OPENSUBDIV
#  include "glsl_osd_infos_list.hh"
#endif
}

void gpu_shader_create_info_init()
{
  g_create_infos = new CreateInfoDictionary();
  g_interfaces = new InterfaceDictionary();

  init_compositor_infos();
  init_draw_infos();
  init_eevee_infos();
  init_overlay_infos();
  init_image_infos();
  init_gpencil_infos();
  init_workbench_infos();
  init_gpu_infos();
  init_ocio_infos();
  init_osd_infos();

  for (ShaderCreateInfo *info : g_create_infos->values()) {
    info->is_generated_ = false;

    gpu::shader::BuiltinBits builtins = gpu::shader::BuiltinBits::NONE;
    builtins = builtins | gpu_shader_dependency_get_builtins(info->vertex_source_);
    builtins = builtins | gpu_shader_dependency_get_builtins(info->fragment_source_);
    builtins = builtins | gpu_shader_dependency_get_builtins(info->geometry_source_);
    builtins = builtins | gpu_shader_dependency_get_builtins(info->compute_source_);

    info->builtins(builtins);

    if (!info->compute_source_.is_empty()) {
      info->shared_variables_.extend(
          gpu_shader_dependency_get_shared_variables(info->compute_source_));
    }

#if GPU_SHADER_PRINTF_ENABLE
    const bool is_material_shader = StringRefNull(info->name_).startswith("eevee_surf_");
    if (flag_is_set(info->builtins_combined(), BuiltinBits::USE_PRINTF) ||
        (gpu_shader_dependency_force_gpu_print_injection() && is_material_shader))
    {
      info->additional_info("gpu_print");
    }
#endif

#ifndef NDEBUG
    /* Automatically amend the create info for ease of use of the debug feature. */
    if (flag_is_set(info->builtins_combined(), BuiltinBits::USE_DEBUG_DRAW)) {
      info->additional_info("DebugDraw");
    }
#endif
  }

  for (ShaderCreateInfo *info : g_create_infos->values()) {
    info->finalize(true);
  }

  /* TEST */
  // gpu_shader_create_info_compile(nullptr);
}
#ifdef _MSC_VER
#  pragma optimize("", on)
#endif

void gpu_shader_create_info_exit()
{
  for (auto *value : g_create_infos->values()) {
    delete value;
  }
  delete g_create_infos;

  for (auto *value : g_interfaces->values()) {
    delete value;
  }
  delete g_interfaces;
}

bool gpu_shader_create_info_compile_all(const char *name_starts_with_filter)
{
  using namespace blender::gpu;
  int success = 0;
  int skipped_filter = 0;
  int skipped = 0;
  int total = 0;

  Vector<AsyncCompilationHandle> handles;

  for (ShaderCreateInfo *info : g_create_infos->values()) {
    info->finalize();
    if (info->do_static_compilation_) {
      if (name_starts_with_filter &&
          !StringRefNull(info->name_).startswith(StringRefNull(name_starts_with_filter)))
      {
        skipped_filter++;
        continue;
      }
      if ((info->metal_backend_only_ && GPU_backend_get_type() != GPU_BACKEND_METAL) ||
          (GPU_geometry_shader_support() == false && info->geometry_source_ != nullptr))
      {
        skipped++;
        continue;
      }
      if (flag_is_set(info->builtins_combined(), BuiltinBits::RAY_QUERY) &&
          !GPU_ray_query_support())
      {
        skipped++;
        continue;
      }
      total++;

      handles.append(
          GPU_shader_async_compilation(reinterpret_cast<const GPUShaderCreateInfo *>(info)));
    }
  }

  GPU_shader_compiler_wait_for_all();

  for (AsyncCompilationHandle handle : handles) {
    if (gpu::Shader *result = GPU_shader_async_compilation_finalize(handle)) {
      success++;
#if 0 /* TODO(fclem): This is too verbose for now. Make it a cmake option. */
        /* Test if any resource is optimized out and print a warning if that's the case. */
        /* TODO(fclem): Limit this to OpenGL backend. */
        const ShaderInterface *interface = shader->interface;

        Vector<ShaderCreateInfo::Resource> all_resources = info->resources_get_all_();

        for (ShaderCreateInfo::Resource &res : all_resources) {
          StringRefNull name = "";
          const ShaderInput *input = nullptr;

          switch (res.bind_type) {
            case ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER:
              input = interface->ubo_get(res.slot);
              name = res.uniformbuf.name;
              break;
            case ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER:
              input = interface->ssbo_get(res.slot);
              name = res.storagebuf.name;
              break;
            case ShaderCreateInfo::Resource::BindType::SAMPLER:
              input = interface->texture_get(res.slot);
              name = res.sampler.name;
              break;
            case ShaderCreateInfo::Resource::BindType::IMAGE:
              input = interface->texture_get(res.slot);
              name = res.image.name;
              break;
            case ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE:
              input = interface->acceleration_structure_get(res.slot);
              name = res.acceleration_structure.name;
              break;
            case ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY:
              input = interface->buffer_binding_array_get(res.slot);
              name = res.buffer_binding_array.name;
              break;
          }

          if (input == nullptr) {
            std::cerr << "Error: " << info->name_;
            std::cerr << ": Resource « " << name << " » not found in the shader interface\n";
          }
          else if (input->location == -1) {
            std::cerr << "Warning: " << info->name_;
            std::cerr << ": Resource « " << name << " » is optimized out\n";
          }
        }
#endif
      GPU_shader_free(result);
    }
  }

  printf("Shader Test compilation result: %d / %d passed", success, total);
  if (skipped_filter > 0) {
    printf(" (skipped %d when filtering)", skipped_filter);
  }
  if (skipped > 0) {
    printf(" (skipped %d for compatibility reasons)", skipped);
  }
  printf("\n");
  return success == total;
}

const GPUShaderCreateInfo *gpu_shader_create_info_get(const char *info_name)
{
  if (g_create_infos->contains(info_name) == false) {
    printf("Error: Cannot find shader create info named \"%s\"\n", info_name);
    return nullptr;
  }
  ShaderCreateInfo *info = g_create_infos->lookup(info_name);
  return reinterpret_cast<const GPUShaderCreateInfo *>(info);
}

}  // namespace blender
