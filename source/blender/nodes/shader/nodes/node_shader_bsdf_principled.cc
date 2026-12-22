/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include <map>

#include "node_shader_util.hh"

#include "BLI_math_base_c.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "BKE_node_runtime.hh"

#include "NOD_socket_usage_inference.hh"

namespace blender {

namespace nodes::node_shader_bsdf_principled_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  /**
   * Define static socket numbers to avoid string based lookups for GPU material creation as these
   * could run on animated materials.
   */

  b.use_custom_socket_order();

  b.add_output<decl::Shader>("BSDF"_ustr);

  b.add_input<decl::Color>("Base Color"_ustr)
      .default_value({0.8f, 0.8f, 0.8f, 1.0f})
      .description(
          "Color of the material used for diffuse, subsurface, metallic and transmission");
#define SOCK_BASE_COLOR_ID 0
  b.add_input<decl::Float>("Metallic"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Blends between a dielectric and metallic material model. "
          "At 0.0 the material consists of a diffuse or transmissive base layer, "
          "with a specular reflection layer on top. A value of 1.0 gives a fully specular "
          "reflection tinted with the base color, without diffuse reflection or transmission");
#define SOCK_METALLIC_ID 1
  b.add_input<decl::Float>("Roughness"_ustr)
      .default_value(0.5f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Specifies microfacet roughness of the surface for specular reflection and transmission"
          " (0.0 is a perfect mirror reflection, 1.0 is completely rough)");
#define SOCK_ROUGHNESS_ID 2
  b.add_input<decl::Float>("IOR"_ustr)
      .default_value(1.5f)
      .min(1.0f)
      .max(1000.0f)
      .description(
          "Index of Refraction (IOR) for specular reflection and transmission. "
          "For most materials, the IOR is between 1.0 (vacuum and air) and 4.0 (germanium). "
          "The default value of 1.5 is a good approximation for glass");
#define SOCK_IOR_ID 3
  b.add_input<decl::Float>("Alpha"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Controls the transparency of the surface, with 1.0 fully opaque");
#define SOCK_ALPHA_ID 4
  b.add_input<decl::Bool>("Thin Wall"_ustr)
      .default_value(false)
      .description(
          "A thin structure with the same material on both sides, useful for modeling thin "
          "objects such as window, papers and leaves");
#define SOCK_THIN_WALL_ID 5
  b.add_input<decl::Vector>("Normal"_ustr).default_input_type(NODE_DEFAULT_INPUT_NORMAL_FIELD);
#define SOCK_NORMAL_ID 6
  b.add_input<decl::Float>("Weight"_ustr).available(is_gpu_internal);
#define SOCK_WEIGHT_ID 7

  /* Panel for Diffuse settings. */
  PanelDeclarationBuilder &diffuse = b.add_panel("Diffuse"_ustr).default_closed(true);
  diffuse.add_input<decl::Float>("Diffuse Roughness"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Specifies microfacet roughness of the diffuse base"
          " (0.0 is perfect lambertian reflection, 1.0 is completely rough)");
#define SOCK_DIFFUSE_ROUGHNESS_ID 8

  /* Panel for Subsurface scattering settings. */
  PanelDeclarationBuilder &sss = b.add_panel("Subsurface"_ustr).default_closed(true);
  sss.add_layout([](ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr) {
    layout.prop(ptr, "subsurface_method", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
    /* Not used by Thin Wall. Infer the value from Subsurface Radius. */
    const bNode &node = *ptr->data_as<bNode>();
    const bNodeSocket &radius_socket = *bke::node_find_socket(
        node, SOCK_IN, "Subsurface Radius"_ustr);
    if (radius_socket.is_inactive()) {
      layout.active_set(false);
    }
  });
  sss.add_input<decl::Float>("Subsurface Weight"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Weight"_ustr)
      .description(
          "Blend between diffuse surface and subsurface scattering. "
          "Typically should be zero or one (either fully diffuse or subsurface)");
#define SOCK_SUBSURFACE_WEIGHT_ID 9
  sss.add_input<decl::Vector>("Subsurface Radius"_ustr)
      .default_value({1.0f, 0.2f, 0.1f})
      .min(0.0f)
      .max(100.0f)
      .short_label("Radius"_ustr)
      .description("Scattering radius per color channel (RGB), multiplied with Scale")
      .usage_by_bool("Thin Wall"_ustr, false);
#define SOCK_SUBSURFACE_RADIUS_ID 10
  sss.add_input<decl::Float>("Subsurface Scale"_ustr)
      .default_value(0.005f)
      .min(0.0f)
      .max(10.0f)
      .subtype(PROP_DISTANCE)
      .short_label("Scale"_ustr)
      .description("Scale factor of the subsurface scattering radius")
      .usage_by_bool("Thin Wall"_ustr, false);
#define SOCK_SUBSURFACE_SCALE_ID 11
  sss.add_input<decl::Float>("Subsurface IOR"_ustr)
      .default_value(1.4f)
      .min(1.01f)
      .max(3.8f)
      .subtype(PROP_FACTOR)
      .short_label("IOR"_ustr)
      .description("Index of Refraction (IOR) used for rays that enter the subsurface component")
      .make_available([](bNode &node) { node.custom2 = SHD_SUBSURFACE_RANDOM_WALK_SKIN; });
#define SOCK_SUBSURFACE_IOR_ID 12
  sss.add_input<decl::Float>("Subsurface Anisotropy"_ustr)
      .default_value(0.0f)
      .min(-1.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Anisotropy"_ustr)
      .description(
          "Directionality of volume scattering within the subsurface medium. "
          "Zero scatters uniformly in all directions, positive values scatter more in the forward "
          "direction, and negative values scatter more backwards. "
          "For example, skin has been measured to have an anisotropy of 0.8")
      .make_available([](bNode &node) { node.custom2 = SHD_SUBSURFACE_RANDOM_WALK; })
      .usage_inference(
          [](const socket_usage_inference::SocketUsageParams &params) -> std::optional<bool> {
            return params.bool_input_may_be("Thin Wall"_ustr, true) ||
                   params.node.custom2 != SHD_SUBSURFACE_BURLEY;
          });
#define SOCK_SUBSURFACE_ANISOTROPY_ID 13

  /* Panel for Specular settings. */
  PanelDeclarationBuilder &spec = b.add_panel("Specular"_ustr).default_closed(true);
  spec.add_layout([](ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr) {
    layout.prop(ptr, "distribution", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
  });
  spec.add_input<decl::Float>("Specular IOR Level"_ustr)
      .default_value(0.5f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("IOR Level"_ustr)
      .description(
          "Adjustment to the Index of Refraction (IOR) to increase or decrease specular intensity "
          "(0.5 means no adjustment, 0 removes all reflections, 1 doubles them at normal "
          "incidence)");
#define SOCK_SPECULAR_ID 14
  spec.add_input<decl::Color>("Specular Tint"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .short_label("Tint"_ustr)
      .description(
          "Tint dielectric reflection at normal incidence for artistic control, and metallic "
          "reflection at near-grazing incidence to simulate complex index of refraction")
      .translation_context(BLT_I18NCONTEXT_ID_NODETREE);
#define SOCK_SPECULAR_TINT_ID 15
  spec.add_input<decl::Float>("Anisotropic"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Anisotropy"_ustr)
      .description(
          "Amount of anisotropy for specular reflection. "
          "Higher values give elongated highlights along the tangent direction");
#define SOCK_ANISOTROPIC_ID 16
  spec.add_input<decl::Float>("Anisotropic Rotation"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Rotates the direction of anisotropy, with 1.0 going full circle");
#define SOCK_ANISOTROPIC_ROTATION_ID 17
  spec.add_input<decl::Vector>("Tangent"_ustr)
      .default_input_type(NODE_DEFAULT_INPUT_TANGENT)
      .description("Controls the tangent direction for anisotropy");
#define SOCK_TANGENT_ID 18

  /* Panel for Transmission settings. */
  PanelDeclarationBuilder &transmission = b.add_panel("Transmission"_ustr).default_closed(true);
  transmission.add_input<decl::Float>("Transmission Weight"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Weight"_ustr)
      .description("Blend between transmission and other base layer components");
#define SOCK_TRANSMISSION_WEIGHT_ID 19
  transmission.add_input<decl::Float>("Transmission Dispersion Scale"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Linearly scales the amount of dispersion");
#define SOCK_TRANSMISSION_DISPERSION_SCALE_ID 20
  transmission.add_input<decl::Float>("Transmission Dispersion Abbe Number"_ustr)
      .default_value(20.0f)
      .min(9.0f)
      .max(91.0f)
      .description(
          "Abbe number of the base dielectric medium. Smaller number gives stronger dispersion");
#define SOCK_TRANSMISSION_DISPERSION_ABBE_NUMBER_ID 21

  /* Panel for Coat settings. */
  PanelDeclarationBuilder &coat = b.add_panel("Coat"_ustr).default_closed(true);
  coat.add_input<decl::Float>("Coat Weight"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Weight"_ustr)
      .description(
          "Controls the intensity of the coat layer, both the reflection and the tinting. "
          "Typically should be zero or one for physically-based materials");
#define SOCK_COAT_WEIGHT_ID 22
  coat.add_input<decl::Float>("Coat Roughness"_ustr)
      .default_value(0.03f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Roughness"_ustr)
      .description("The roughness of the coat layer");
#define SOCK_COAT_ROUGHNESS_ID 23
  coat.add_input<decl::Float>("Coat IOR"_ustr)
      .default_value(1.5f)
      .min(1.0f)
      .max(4.0f)
      .short_label("IOR"_ustr)
      .description(
          "The Index of Refraction (IOR) of the coat layer "
          "(affects its reflectivity as well as the falloff of coat tinting)");
#define SOCK_COAT_IOR_ID 24
  coat.add_input<decl::Color>("Coat Tint"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .short_label("Tint"_ustr)
      .description(
          "Adds a colored tint to the coat layer by modeling absorption in the layer. "
          "Saturation increases at shallower angles, as the light travels farther "
          "through the medium (depending on the Coat IOR)")
      .translation_context(BLT_I18NCONTEXT_ID_NODETREE);
#define SOCK_COAT_TINT_ID 25
  coat.add_input<decl::Vector>("Coat Normal"_ustr)
      .short_label("Normal"_ustr)
      .default_input_type(NODE_DEFAULT_INPUT_NORMAL_FIELD);
#define SOCK_COAT_NORMAL_ID 26

  /* Panel for Sheen settings. */
  PanelDeclarationBuilder &sheen = b.add_panel("Sheen"_ustr).default_closed(true);
  sheen.add_input<decl::Float>("Sheen Weight"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Weight"_ustr)
      .description(
          "Intensity of the sheen layer, which simulates very small fibers on the surface");
#define SOCK_SHEEN_WEIGHT_ID 27
  sheen.add_input<decl::Float>("Sheen Roughness"_ustr)
      .default_value(0.5f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .short_label("Roughness"_ustr)
      .description(
          "Roughness of the sheen layer. Low and high roughness values produce fuzzy or dusty "
          "appearance, respectively");
#define SOCK_SHEEN_ROUGHNESS_ID 28
  sheen.add_input<decl::Color>("Sheen Tint"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .translation_context(BLT_I18NCONTEXT_ID_NODETREE)
      .short_label("Tint"_ustr)
      .description("Color of the sheen reflection");
#define SOCK_SHEEN_TINT_ID 29

  /* Panel for Emission settings. */
  PanelDeclarationBuilder &emis = b.add_panel("Emission"_ustr).default_closed(true);
  emis.add_input<decl::Color>("Emission Color"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .short_label("Color"_ustr)
      .description("Color of light emission from the surface");
#define SOCK_EMISSION_ID 30
  emis.add_input<decl::Float>("Emission Strength"_ustr)
      .default_value(0.0)
      .min(0.0f)
      .max(1000000.0f)
      .short_label("Strength"_ustr)
      .description(
          "Strength of the emitted light. A value of 1.0 ensures "
          "that the object in the image has the exact same color as the Emission Color")
      .translation_context(BLT_I18NCONTEXT_AMOUNT);
#define SOCK_EMISSION_STRENGTH_ID 31

  /* Panel for Thin Film settings. */
  PanelDeclarationBuilder &film = b.add_panel("Thin Film"_ustr).default_closed(true);
  film.add_input<decl::Float>("Thin Film Thickness"_ustr)
      .default_value(0.0)
      .min(0.0f)
      .max(100000.0f)
      .subtype(PROP_WAVELENGTH)
      .description("Thickness of the film in nanometers");
#define SOCK_THIN_FILM_THICKNESS_ID 32
  film.add_input<decl::Float>("Thin Film IOR"_ustr)
      .default_value(1.33f)
      .min(1.0f)
      .max(1000.0f)
      .description("Index of refraction (IOR) of the thin film");
#define SOCK_THIN_FILM_IOR_ID 33
}

static void node_shader_init_principled(bNodeTree * /*ntree*/, bNode *node)
{
  node->custom1 = SHD_GLOSSY_MULTI_GGX;
  node->custom2 = SHD_SUBSURFACE_RANDOM_WALK;
}

static bool might_have_tinted_specular(const GPUNodeStack &base_color,
                                       const GPUNodeStack &metallic,
                                       const GPUNodeStack &specular_tint)
{
  if (metallic.socket_not_zero()) {
    /* Metals might have colored specular. */
    return base_color.might_be_tinted() || specular_tint.might_be_tinted();
  }
  /* Dielectrics get colored if tint is used. */
  return specular_tint.might_be_tinted();
}

static int node_shader_gpu_bsdf_principled(GPUMaterial *mat,
                                           bNode *node,
                                           bNodeExecData * /*execdata*/,
                                           GPUNodeStack *in,
                                           GPUNodeStack *out)
{
  /* Normals */
  if (!in[SOCK_NORMAL_ID].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "world_normals_get",
                        {GPU_shading_data()},
                        {&in[SOCK_NORMAL_ID].link});
  }

  /* Coat Normals */
  if (!in[SOCK_COAT_NORMAL_ID].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "world_normals_get",
                        {GPU_shading_data()},
                        {&in[SOCK_COAT_NORMAL_ID].link});
  }

#if 0 /* Not used at the moment. */
  /* Tangents */
  if (!in[SOCK_TANGENT_ID].link) {
    GPUNodeLink *orco = GPU_attribute(CD_ORCO, "");
    GPU_node_graph_link(GPU_material_node_graph(*mat), "tangent_orco_z", {orco}, {&in[SOCK_TANGENT_ID].link});
    GPU_node_graph_link(GPU_material_node_graph(*mat), "node_tangent", {in[SOCK_TANGENT_ID].link, GPU_kernel_globals(), GPU_shading_data()}, {&in[SOCK_TANGENT_ID].link});
  }
#endif

  bool use_sheen = in[SOCK_SHEEN_WEIGHT_ID].socket_not_zero();
  bool use_diffuse = use_sheen || (in[SOCK_METALLIC_ID].socket_not_one() &&
                                   in[SOCK_TRANSMISSION_WEIGHT_ID].socket_not_one());
  bool use_subsurf = in[SOCK_SUBSURFACE_WEIGHT_ID].socket_not_zero() && use_diffuse;
  bool use_refract = in[SOCK_METALLIC_ID].socket_not_one() &&
                     in[SOCK_TRANSMISSION_WEIGHT_ID].socket_not_zero();
  bool use_transparency = in[SOCK_ALPHA_ID].socket_not_one();
  bool use_coat = in[SOCK_COAT_WEIGHT_ID].socket_not_zero();
  bool use_translucent = use_subsurf && in[SOCK_THIN_WALL_ID].socket_not_zero();

  /* EEVEE's subsurface closure still uses the legacy approximation where the radius is scaled by
   * 1/(4pi) (e.g., SHD_SUBSURFACE_RANDOM_WALK_LEGACY) */
  GPUNodeLink *subsurface_random_walk_radius_scale = nullptr;
  float random_walk_scale = 1.0f;
  if (node->custom2 == SHD_SUBSURFACE_RANDOM_WALK) {
    random_walk_scale = 4.0f * M_PI;
  }
  subsurface_random_walk_radius_scale = GPU_constant(random_walk_scale);

  eGPUMaterialFlag flag = GPU_MATFLAG_GLOSSY;
  if (use_diffuse) {
    flag |= GPU_MATFLAG_DIFFUSE;
    if (in[SOCK_DIFFUSE_ROUGHNESS_ID].socket_not_zero() || use_sheen) {
      flag |= GPU_MATFLAG_DIFFUSE_ROUGHNESS;
    }
  }
  if (use_refract) {
    flag |= GPU_MATFLAG_REFRACT;
  }
  if (use_subsurf && in[SOCK_THIN_WALL_ID].socket_not_one()) {
    flag |= GPU_MATFLAG_SUBSURFACE;
  }
  if (use_transparency) {
    flag |= GPU_MATFLAG_TRANSPARENT;
  }
  if (use_coat) {
    flag |= GPU_MATFLAG_COAT;
  }
  if (use_translucent) {
    flag |= GPU_MATFLAG_TRANSLUCENT;
  }

  /* Coat tints lower layers. */
  const bool coat_might_be_tinted = use_coat && in[SOCK_COAT_TINT_ID].might_be_tinted();

  const bool refraction_might_be_tinted = use_refract &&
                                          (in[SOCK_BASE_COLOR_ID].might_be_tinted() ||
                                           coat_might_be_tinted);

  bool specular_might_be_tinted = might_have_tinted_specular(
      in[SOCK_BASE_COLOR_ID], in[SOCK_METALLIC_ID], in[SOCK_SPECULAR_TINT_ID]);
  specular_might_be_tinted |= coat_might_be_tinted;
  /* Multiscatter GGX can tint the reflection lobe. See `bsdf_lut`. */
  specular_might_be_tinted |= (refraction_might_be_tinted &&
                               node->custom1 == SHD_GLOSSY_MULTI_GGX);

  if (specular_might_be_tinted) {
    /* Specular reflection. */
    flag |= GPU_MATFLAG_REFLECTION_MAYBE_COLORED;
  }
  if (refraction_might_be_tinted) {
    /* Specular refraction. */
    flag |= GPU_MATFLAG_REFRACTION_MAYBE_COLORED;
  }

  GPU_material_flag_set(mat, flag);

  /* Make constant link for the cases we optimize. This allows the driver to constant fold.
   * Note that doing so specialize the final tree topology, and thus the shader becomes less
   * reusable. So to be used with care.
   * Also note that we do note override existing links. This is because it would leak the current
   * nodes otherwise. */
  if (!use_coat && in[SOCK_COAT_WEIGHT_ID].link == nullptr) {
    in[SOCK_COAT_WEIGHT_ID].link = GPU_constant(0.0f);
  }
  if (!use_subsurf && in[SOCK_SUBSURFACE_WEIGHT_ID].link == nullptr) {
    in[SOCK_SUBSURFACE_WEIGHT_ID].link = GPU_constant(0.0f);
  }
  if (!use_refract && in[SOCK_TRANSMISSION_WEIGHT_ID].link == nullptr) {
    in[SOCK_TRANSMISSION_WEIGHT_ID].link = GPU_constant(0.0f);
  }
  if ((flag & GPU_MATFLAG_DIFFUSE_ROUGHNESS) != GPU_MATFLAG_DIFFUSE_ROUGHNESS) {
    in[SOCK_DIFFUSE_ROUGHNESS_ID].link = GPU_constant(0.0f);
  }

  float use_multi_scatter = (node->custom1 == SHD_GLOSSY_MULTI_GGX) ? 1.0f : 0.0f;

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_bsdf_principled",
                                   in,
                                   out,
                                   {GPU_constant(use_multi_scatter),
                                    subsurface_random_walk_radius_scale,
                                    GPU_kernel_globals(),
                                    GPU_shading_data()});
}

static void node_shader_update_principled(bNodeTree *ntree, bNode *node)
{
  const int sss_method = node->custom2;

  bke::node_set_socket_availability(*ntree,
                                    *bke::node_find_socket(*node, SOCK_IN, "Subsurface IOR"_ustr),
                                    sss_method == SHD_SUBSURFACE_RANDOM_WALK_SKIN);
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  using InputsType = std::map<std::string, NodeItem>;

  /* NOTE: commented inputs aren't used for node creation. */
  auto bsdf_inputs = [&]() -> InputsType {
    return {
        {"base_color", get_input_value("Base Color", NodeItem::Type::Color3)},
        {"diffuse_roughness", get_input_value("Diffuse Roughness", NodeItem::Type::Float)},
        {"subsurface", get_input_value("Subsurface Weight", NodeItem::Type::Float)},
        {"subsurface_scale", get_input_value("Subsurface Scale", NodeItem::Type::Float)},
#  if MATERIALX_MAJOR_VERSION <= 1 && MATERIALX_MINOR_VERSION <= 38
        {"subsurface_radius", get_input_value("Subsurface Radius", NodeItem::Type::Vector3)},
#  else
        {"subsurface_radius", get_input_value("Subsurface Radius", NodeItem::Type::Color3)},
#  endif
        //{"subsurface_ior", get_input_value("Subsurface IOR", NodeItem::Type::Vector3)},
        {"subsurface_anisotropy", get_input_value("Subsurface Anisotropy", NodeItem::Type::Float)},
        {"metallic", get_input_value("Metallic", NodeItem::Type::Float)},
        {"specular", get_input_value("Specular IOR Level", NodeItem::Type::Float)},
        {"specular_tint", get_input_value("Specular Tint", NodeItem::Type::Color3)},
        {"roughness", get_input_value("Roughness", NodeItem::Type::Float)},
        {"anisotropic", get_input_value("Anisotropic", NodeItem::Type::Float)},
        {"anisotropic_rotation", get_input_value("Anisotropic Rotation", NodeItem::Type::Float)},
        {"sheen", get_input_value("Sheen Weight", NodeItem::Type::Float)},
        {"sheen_roughness", get_input_value("Sheen Roughness", NodeItem::Type::Float)},
        {"sheen_tint", get_input_value("Sheen Tint", NodeItem::Type::Color3)},
        {"coat", get_input_value("Coat Weight", NodeItem::Type::Float)},
        {"coat_roughness", get_input_value("Coat Roughness", NodeItem::Type::Float)},
        {"coat_ior", get_input_value("Coat IOR", NodeItem::Type::Float)},
        {"coat_tint", get_input_value("Coat Tint", NodeItem::Type::Color3)},
        {"ior", get_input_value("IOR", NodeItem::Type::Float)},
        {"transmission", get_input_value("Transmission Weight", NodeItem::Type::Float)},
        {"thin_film_thickness", get_input_value("Thin Film Thickness", NodeItem::Type::Float)},
        {"thin_film_IOR", get_input_value("Thin Film IOR", NodeItem::Type::Float)},
        {"alpha", get_input_value("Alpha", NodeItem::Type::Float)},
        {"normal", get_input_link("Normal", NodeItem::Type::Vector3)},
        {"coat_normal", get_input_link("Coat Normal", NodeItem::Type::Vector3)},
        {"tangent", get_input_link("Tangent", NodeItem::Type::Vector3)},
        {"geometry_thin_walled", get_input_value("Thin Wall", NodeItem::Type::Boolean)},
    };
  };

  auto edf_inputs = [&]() -> InputsType {
    return {
        {"emission", get_input_value("Emission Strength", NodeItem::Type::Float)},
        {"emission_color", get_input_value("Emission Color", NodeItem::Type::Color3)},
    };
  };

  NodeItem res = empty();

  switch (to_type_) {
    case NodeItem::Type::BSDF: {
      auto in = bsdf_inputs();

      NodeItem roughness = in["roughness"];
      NodeItem diffuse_roughness = in["diffuse_roughness"];
      NodeItem anisotropy = in["anisotropic"];
      NodeItem rotation = in["anisotropic_rotation"] * val(360.0f);
      NodeItem base_color = in["base_color"];
      NodeItem specular = in["specular"];
      NodeItem coat = in["coat"];
      NodeItem ior = in["ior"];
      NodeItem normal = in["normal"];
      NodeItem tangent = in["tangent"];
      NodeItem coat_normal = in["coat_normal"];

      NodeItem n_main_tangent = empty();
      if (tangent && normal) {
        NodeItem n_tangent_rotate_normalize = tangent.rotate(rotation, normal).normalize();
        n_main_tangent = anisotropy.if_else(
            NodeItem::CompareOp::Greater, val(0.0f), n_tangent_rotate_normalize, tangent);
      }

      NodeItem n_coat_roughness_vector = create_node(
          "roughness_anisotropy",
          NodeItem::Type::Vector2,
          {{"roughness", in["coat_roughness"]}, {"anisotropy", anisotropy}});

      NodeItem n_coat_bsdf = create_node("dielectric_bsdf",
                                         NodeItem::Type::BSDF,
                                         {{"weight", coat},
                                          {"tint", in["coat_tint"]},
                                          {"ior", in["coat_ior"]},
                                          {"scatter_mode", val(std::string("R"))},
                                          {"roughness", n_coat_roughness_vector},
                                          {"normal", coat_normal}});

      if (tangent && coat_normal) {
        NodeItem n_coat_tangent_rotate_normalize =
            tangent.rotate(rotation, coat_normal).normalize();
        NodeItem n_coat_tangent = anisotropy.if_else(
            NodeItem::CompareOp::Greater, val(0.0f), n_coat_tangent_rotate_normalize, tangent);

        n_coat_bsdf.set_input("tangent", n_coat_tangent);
      }

      NodeItem thin_film_thickness = in["thin_film_thickness"];
      NodeItem thin_film_ior = in["thin_film_IOR"];
      NodeItem n_thin_film_bsdf = create_node(
          "thin_film_bsdf",
          NodeItem::Type::BSDF,
          {{"thickness", thin_film_thickness}, {"ior", thin_film_ior}});

      NodeItem n_artistic_ior = create_node(
          "artistic_ior",
          NodeItem::Type::Multioutput,
          {{"reflectivity", base_color * val(1.0f)}, {"edge_color", base_color * specular}});

      NodeItem n_ior_out = n_artistic_ior.add_output("ior", NodeItem::Type::Color3);
      NodeItem n_extinction_out = n_artistic_ior.add_output("extinction", NodeItem::Type::Color3);

      NodeItem n_coat_affect_roughness_multiply2 = coat * val(0.0f) * in["coat_roughness"];
      NodeItem n_coat_affected_roughness = n_coat_affect_roughness_multiply2.mix(roughness,
                                                                                 val(1.0f));

      NodeItem n_main_roughness = create_node(
          "roughness_anisotropy",
          NodeItem::Type::Vector2,
          {{"roughness", n_coat_affected_roughness}, {"anisotropy", anisotropy}});

      NodeItem n_metal_bsdf = create_node("conductor_bsdf",
                                          NodeItem::Type::BSDF,
                                          {{"ior", n_ior_out},
                                           {"extinction", n_extinction_out},
                                           {"roughness", n_main_roughness},
                                           {"normal", normal},
                                           {"tangent", n_main_tangent}});

      NodeItem n_specular_bsdf = create_node("dielectric_bsdf",
                                             NodeItem::Type::BSDF,
                                             {{"weight", specular},
                                              {"tint", in["specular_tint"]},
                                              {"ior", ior},
                                              {"scatter_mode", val(std::string("R"))},
                                              {"roughness", n_main_roughness},
                                              {"normal", normal},
                                              {"tangent", n_main_tangent}});

      NodeItem n_coat_affected_transmission_roughness = n_coat_affect_roughness_multiply2.mix(
          (roughness + roughness).clamp(), val(1.0f));

      NodeItem n_transmission_roughness = create_node(
          "roughness_anisotropy",
          NodeItem::Type::Vector2,
          {{"roughness", n_coat_affected_transmission_roughness}, {"anisotropy", anisotropy}});

      NodeItem n_transmission_bsdf = create_node("dielectric_bsdf",
                                                 NodeItem::Type::BSDF,
                                                 {{"tint", base_color},
                                                  {"ior", ior},
                                                  {"roughness", n_transmission_roughness},
                                                  {"normal", normal},
                                                  {"tangent", n_main_tangent}});

      NodeItem n_coat_gamma = coat.clamp(0.0f, 1.0f) * val(0.0f) + val(1.0f);
      NodeItem n_coat_affected_subsurface_color = base_color.max(val(0.0f)) ^ n_coat_gamma;

      /* Subsurface (non-thin-walled) */
      NodeItem n_subsurface_bsdf = create_node(
          "subsurface_bsdf",
          NodeItem::Type::BSDF,
          {{"color", n_coat_affected_subsurface_color},
           {"radius", in["subsurface_radius"] * in["subsurface_scale"]},
           {"anisotropy", in["subsurface_anisotropy"]},
           {"normal", normal}});

      /* Subsurface (thin-walled) - a 50/50 mix between reflection and transmission sub-graphs */
      NodeItem n_subsurface_thin_walled_reflection_bsdf = create_node(
          "oren_nayar_diffuse_bsdf",
          NodeItem::Type::BSDF,
          {{"color", n_coat_affected_subsurface_color},
           {"roughness", diffuse_roughness},
           {"weight", val(1.0f)},
           {"normal", normal}});
      NodeItem n_subsurface_thin_walled_transmission_bsdf = create_node(
          "translucent_bsdf",
          NodeItem::Type::BSDF,
          {{"color", n_coat_affected_subsurface_color}, {"normal", normal}});

      NodeItem n_subsurface_thin_walled_brdf_factor = val(1.0f) - in["subsurface_anisotropy"];
      NodeItem n_one_plus_subsurface_scatter_anisotropy = val(1.0f) + in["subsurface_anisotropy"];

      NodeItem n_subsurface_thin_walled_reflection = n_subsurface_thin_walled_reflection_bsdf *
                                                     n_subsurface_thin_walled_brdf_factor;
      NodeItem n_subsurface_thin_walled_transmission = n_subsurface_thin_walled_transmission_bsdf *
                                                       n_one_plus_subsurface_scatter_anisotropy;
      NodeItem n_subsurface_thin_walled_mix = val(0.5f).mix(n_subsurface_thin_walled_reflection,
                                                            n_subsurface_thin_walled_transmission);

      /* Select the correct subsurface graph based on the thin-walled option. */
      NodeItem n_subsurface_selector_mix = in["geometry_thin_walled"]
                                               .convert(NodeItem::Type::Float)
                                               .mix(n_subsurface_bsdf,
                                                    n_subsurface_thin_walled_mix);

      NodeItem n_sheen_bsdf = create_node("sheen_bsdf",
                                          NodeItem::Type::BSDF,
                                          {{"weight", in["sheen"]},
                                           {"color", in["sheen_tint"]},
                                           {"roughness", in["sheen_roughness"]},
                                           {"normal", normal}});

      NodeItem n_diffuse_bsdf = create_node("oren_nayar_diffuse_bsdf",
                                            NodeItem::Type::BSDF,
                                            {{"color", base_color.max(val(0.0f)) ^ n_coat_gamma},
                                             {"roughness", diffuse_roughness},
                                             {"weight", val(1.0f)},
                                             {"normal", normal}});

      NodeItem n_subsurface_mix = in["subsurface"].mix(n_diffuse_bsdf, n_subsurface_selector_mix);

      NodeItem n_sheen_layer = create_node(
          "layer", NodeItem::Type::BSDF, {{"top", n_sheen_bsdf}, {"base", n_subsurface_mix}});

      NodeItem n_transmission_mix = in["transmission"].mix(n_sheen_layer, n_transmission_bsdf);

      NodeItem n_specular_layer = create_node(
          "layer", NodeItem::Type::BSDF, {{"top", n_specular_bsdf}, {"base", n_transmission_mix}});

      NodeItem n_metalness_mix = in["metallic"].mix(n_specular_layer, n_metal_bsdf);

      NodeItem n_thin_film_layer = create_node(
          "layer", NodeItem::Type::BSDF, {{"top", n_thin_film_bsdf}, {"base", n_metalness_mix}});

      NodeItem n_coat_attenuation = coat.mix(val(MaterialX::Color3(1.0f, 1.0f, 1.0f)),
                                             in["coat_tint"]);

      res = create_node("layer",
                        NodeItem::Type::BSDF,
                        {{"top", n_coat_bsdf}, {"base", n_thin_film_layer * n_coat_attenuation}});
      break;
    }

    case NodeItem::Type::EDF: {
      auto in = edf_inputs();
      res = create_node(
          "uniform_edf", NodeItem::Type::EDF, {{"color", in["emission_color"] * in["emission"]}});
      break;
    }

    case NodeItem::Type::SurfaceShader: {
      auto in = bsdf_inputs();
      auto e_in = edf_inputs();
      in.insert(e_in.begin(), e_in.end());

      NodeItem base_color = in["base_color"];

      NodeItem anisotropy = in["anisotropic"];
      NodeItem tangent = in["tangent"];
      if (anisotropy) {
        /* Anisotropy scaled down to approximately match the principled BSDF. */
        anisotropy = anisotropy * val(0.7f);

        /* Rotation is offset by 90 degrees and inverted to approximately align visually with
         * principled BSDF direction. */
        NodeItem rotation = -((in["anisotropic_rotation"] * val(360.0f)) + val(90.0f));

        /* Only create a normal node locally if we need to use it to rotate the tangent vector.
         * we don't actually pass this to the exported material. */
        NodeItem normal = in["normal"];
        if (!normal) {
          const std::string world = "world";
          normal =
              create_node("normal", NodeItem::Type::Vector3, {{"space", val(world)}}).normalize();
        }

        if (!tangent) {
          const std::string world = "world";
          tangent =
              create_node("tangent", NodeItem::Type::Vector3, {{"space", val(world)}}).normalize();
        }

        NodeItem n_tangent_rotate_normalize = tangent.rotate(rotation, normal).normalize();
        tangent = anisotropy.if_else(
            NodeItem::CompareOp::Greater, val(0.0f), n_tangent_rotate_normalize, tangent);
      }

      /* Enable OpenPBR thin film only if thickness > 0. */
      NodeItem thin_film_thickness = in["thin_film_thickness"] * val(0.001f);
      NodeItem thin_film_weight = thin_film_thickness.if_else(
          NodeItem::CompareOp::Greater, val(0.0f), val(1.0f), val(0.0f));

      /* "specular" here is "Specular IOR Level" in principled BSDF
       * 0 = no specular
       * 0.5 = full weight specular
       * 1 = double specular weight */
      NodeItem specular_weight = in["specular"] * val(2.0f);

      res = create_node("open_pbr_surface",
                        NodeItem::Type::SurfaceShader,
                        {{"base_weight", val(1.0f)},
                         {"base_color", base_color},
                         {"base_diffuse_roughness", in["diffuse_roughness"]},
                         {"base_metalness", in["metallic"]},
                         {"specular_weight", specular_weight},
                         {"specular_color", in["specular_tint"]},
                         {"specular_roughness", in["roughness"]},
                         {"specular_ior", in["ior"]},
                         {"specular_roughness_anisotropy", anisotropy},
                         {"transmission_weight", in["transmission"]},
                         {"transmission_color", base_color},
                         {"subsurface_weight", in["subsurface"]},
                         {"subsurface_color", base_color},
                         {"subsurface_radius_scale", in["subsurface_radius"]},
                         {"subsurface_radius", in["subsurface_scale"]},
                         {"subsurface_scatter_anisotropy", in["subsurface_anisotropy"]},
                         {"fuzz_weight", in["sheen"]},
                         {"fuzz_color", in["sheen_tint"]},
                         {"fuzz_roughness", in["sheen_roughness"]},
                         {"coat_weight", in["coat"]},
                         {"coat_color", in["coat_tint"]},
                         {"coat_roughness", in["coat_roughness"]},
                         {"coat_ior", in["coat_ior"]},
                         /* Principled BSDF does not support anisotropy for the coat
                          *  {"coat_roughness_anisotropy", anisotropic},
                          *  {"geometry_coat_tangent", tangent}, */
                         {"emission_luminance", in["emission"]},
                         {"emission_color", in["emission_color"]},
                         {"thin_film_weight", thin_film_weight},
                         {"thin_film_thickness", thin_film_thickness},
                         {"thin_film_ior", in["thin_film_IOR"]},
                         {"geometry_normal", in["normal"]},
                         {"geometry_coat_normal", in["coat_normal"]},
                         {"geometry_tangent", tangent},
                         {"geometry_opacity", in["alpha"]},
                         {"geometry_thin_walled", in["geometry_thin_walled"]}});
      break;
    }

    case NodeItem::Type::SurfaceOpacity: {
      res = get_input_value("Alpha", NodeItem::Type::Float);
      break;
    }

    default:
      BLI_assert_unreachable();
  }
  return res;
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_bsdf_principled_cc

/* node type definition */
void register_node_type_sh_bsdf_principled()
{
  namespace file_ns = nodes::node_shader_bsdf_principled_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeBsdfPrincipled"_ustr, SH_NODE_BSDF_PRINCIPLED);
  ntype.ui_name = "Principled BSDF";
  ntype.ui_description =
      "Physically-based, easy-to-use shader for rendering surface materials, based on the OpenPBR "
      "model";
  ntype.enum_name_legacy = "BSDF_PRINCIPLED";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.gather_link_search_ops = search_link_ops_for_shader_bsdf_node;
  ntype.add_ui_poll = object_shader_nodes_poll;
  ntype.default_width = bke::NodeWidth::_240;
  ntype.initfunc = file_ns::node_shader_init_principled;
  ntype.gpu_fn = file_ns::node_shader_gpu_bsdf_principled;
  ntype.updatefunc = file_ns::node_shader_update_principled;
  ntype.materialx_fn = file_ns::node_shader_materialx;

  bke::node_register_type(ntype);
}

}  // namespace blender
