/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "DNA_node_types.h"
#include "node_shader_util.hh"
#include "node_util.hh"

#include "BKE_context.hh"
#include "BKE_node_runtime.hh"
#include "BKE_scene.hh"

#include "DEG_depsgraph_query.hh"

#include "ED_node.hh"

#include "RNA_access.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

namespace nodes::node_shader_normal_map_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Float>("Strength"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(10.0f)
      .description("Strength of the normal mapping effect")
      .translation_context(BLT_I18NCONTEXT_AMOUNT);
  b.add_input<decl::Color>("Color"_ustr)
      .default_value({0.5f, 0.5f, 1.0f, 1.0f})
      .description("Color that encodes the normal map in the specified space");
  b.add_output<decl::Vector>("Normal"_ustr);
}

static void node_shader_buts_normal_map(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  layout.prop(ptr, "space", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
  layout.prop(ptr, "convention", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);

  if (RNA_enum_get(ptr, "space") == SHD_SPACE_TANGENT) {
    layout.prop(ptr, "base", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);

    Object *object = ed::space_node::get_space_editor_object(C);

    if (object && object->type == OB_MESH) {
      Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);

      if (depsgraph) {
        Object *object_eval = DEG_get_evaluated(depsgraph, object);
        PointerRNA dataptr = RNA_id_pointer_create(object_eval->data);
        layout.prop_search(ptr, "uv_map", &dataptr, "uv_layers", "", ICON_GROUP_UVS);
        return;
      }
    }

    layout.prop(ptr, "uv_map", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
  }
}

static void node_shader_init_normal_map(bNodeTree * /*ntree*/, bNode *node)
{
  NodeShaderNormalMap *attr = MEM_new<NodeShaderNormalMap>("NodeShaderNormalMap");
  node->storage = attr;
}

static int gpu_shader_normal_map(GPUMaterial *mat,
                                 bNode *node,
                                 bNodeExecData * /*execdata*/,
                                 GPUNodeStack *in,
                                 GPUNodeStack *out)
{
  NodeShaderNormalMap *nm = static_cast<NodeShaderNormalMap *>(node->storage);

  GPUNodeLink *strength;
  if (in[0].link) {
    strength = in[0].link;
  }
  else {
    strength = GPU_uniform(in[0]);
  }

  GPUNodeLink *newnormal;
  if (in[1].link) {
    newnormal = in[1].link;
  }
  else {
    newnormal = GPU_uniform(std::get<float4>(in[1].value).xyz());
  }

  const char *color_to_normal_fnc_name = "color_to_normal_new_shading";
  if (ELEM(nm->space, SHD_SPACE_BLENDER_OBJECT, SHD_SPACE_BLENDER_WORLD)) {
    color_to_normal_fnc_name = "color_to_blender_normal_new_shading";
  }

  GPU_node_graph_link(
      GPU_material_node_graph(*mat), color_to_normal_fnc_name, {newnormal}, {&newnormal});

  if (nm->convention == SHD_NORMAL_MAP_CONVENTION_DIRECTX) {
    GPU_node_graph_link(
        GPU_material_node_graph(*mat), "color_invert_green_channel", {newnormal}, {&newnormal});
  }

  const char *input_fn_name = (nm->base == SHD_NORMAL_MAP_BASE_DISPLACED) ?
                                  "input_normal_displaced" :
                                  "input_normal_original";

  GPUNodeLink *input_normal;
  GPU_node_graph_link(
      GPU_material_node_graph(*mat), input_fn_name, {GPU_shading_data()}, {&input_normal});

  switch (nm->space) {
    case SHD_SPACE_TANGENT:
      GPU_material_flag_set(mat, GPU_MATFLAG_OBJECT_INFO);
      /* We return directly from the node_normal_map as strength
       * has already been applied for the tangent case */
      GPU_node_graph_link(GPU_material_node_graph(*mat),
                          "node_normal_map",
                          {GPU_attribute(mat, CD_TANGENT, nm->uv_map),
                           strength,
                           newnormal,
                           input_normal,
                           GPU_kernel_globals(),
                           GPU_shading_data()},
                          {&out[0].link});
      return true;
    case SHD_SPACE_OBJECT:
    case SHD_SPACE_BLENDER_OBJECT:
      GPU_node_graph_link(GPU_material_node_graph(*mat),
                          "normal_transform_object_to_world",
                          {newnormal, GPU_kernel_globals(), GPU_shading_data()},
                          {&newnormal});
      break;
    case SHD_SPACE_WORLD:
    case SHD_SPACE_BLENDER_WORLD:
      /* Nothing to do. */
      break;
  }

  /* Final step - mix and apply strength for all other than tangent space. */
  GPU_node_graph_link(GPU_material_node_graph(*mat),
                      "node_normal_map_mix",
                      {strength, newnormal, GPU_shading_data()},
                      {&out[0].link});

  return true;
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  NodeShaderNormalMap *normal_map_node = static_cast<NodeShaderNormalMap *>(node_->storage);
  NodeItem color = get_input_value("Color", NodeItem::Type::Vector3);
  NodeItem strength = get_input_value("Strength", NodeItem::Type::Float);

  if (normal_map_node->convention == SHD_NORMAL_MAP_CONVENTION_DIRECTX) {
    NodeItem green_mask = val(MaterialX::Vector3(1.0f, -1.0f, 1.0f));
    color = color * green_mask;
  }

#  if MATERIALX_MAJOR_VERSION <= 1 && MATERIALX_MINOR_VERSION <= 38
  std::string space;
  switch (normal_map_node->space) {
    case SHD_SPACE_TANGENT:
      space = "tangent";
      break;
    case SHD_SPACE_OBJECT:
    case SHD_SPACE_BLENDER_OBJECT:
      space = "object";
      break;
    case SHD_SPACE_WORLD:
    case SHD_SPACE_BLENDER_WORLD:
      /* World isn't supported, tangent space will be used */
      space = "tangent";
      break;
    default:
      BLI_assert_unreachable();
  }

  return create_node("normalmap",
                     NodeItem::Type::Vector3,
                     {{"in", color}, {"scale", strength}, {"space", val(space)}});
#  else
  if (normal_map_node->space == SHD_SPACE_TANGENT) {
    return create_node("normalmap", NodeItem::Type::Vector3, {{"in", color}, {"scale", strength}});
  }

  /* Object space not supported yet. Despite the 1.38 implementation accepting
   * object space argument, that seems to work either. */
  NodeItem tangent = val(MaterialX::Vector3(1.0f, 0.0f, 0.0f));
  NodeItem bitangent = val(MaterialX::Vector3(0.0f, 1.0f, 0.0f));
  NodeItem normal = val(MaterialX::Vector3(0.0f, 0.0f, 1.0f));

  return create_node("normalmap",
                     NodeItem::Type::Vector3,
                     {{"in", color},
                      {"scale", strength},
                      {"tangent", tangent},
                      {"bitangent", bitangent},
                      {"normal", normal}});
#  endif
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_normal_map_cc

/* node type definition */
void register_node_type_sh_normal_map()
{
  namespace file_ns = nodes::node_shader_normal_map_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeNormalMap"_ustr, SH_NODE_NORMAL_MAP);
  ntype.ui_name = "Normal Map";
  ntype.ui_description =
      "Generate a perturbed normal from an RGB normal map image. Typically used for faking highly "
      "detailed surfaces";
  ntype.enum_name_legacy = "NORMAL_MAP";
  ntype.nclass = NODE_CLASS_OP_VECTOR;
  ntype.declare = file_ns::node_declare;
  ntype.draw_buttons = file_ns::node_shader_buts_normal_map;
  ntype.default_width = bke::NodeWidth::_160;
  ntype.initfunc = file_ns::node_shader_init_normal_map;
  bke::node_type_storage(ntype,
                         "NodeShaderNormalMap",
                         node_free_standard_storage<NodeShaderNormalMap>,
                         node_copy_standard_storage<NodeShaderNormalMap>);
  ntype.gpu_fn = file_ns::gpu_shader_normal_map;
  ntype.materialx_fn = file_ns::node_shader_materialx;

  bke::node_register_type(ntype);
}

}  // namespace blender
