/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"
#include "node_util.hh"

#include "BKE_context.hh"

#include "DEG_depsgraph_query.hh"

#include "ED_node.hh"

#include "RNA_access.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

namespace nodes::node_shader_tangent_cc {

NODE_STORAGE_FUNCS(NodeShaderTangent)

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Vector>("Tangent"_ustr);
}

static void node_shader_buts_tangent(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  layout.prop(ptr, "direction_type", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);

  if (RNA_enum_get(ptr, "direction_type") == SHD_TANGENT_UVMAP) {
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

    layout.prop(ptr, "uv_map", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_GROUP_UVS);
  }
  else {
    layout.prop(
        ptr, "axis", ui::ITEM_R_SPLIT_EMPTY_NAME | ui::ITEM_R_EXPAND, std::nullopt, ICON_NONE);
  }
}

static void node_shader_init_tangent(bNodeTree * /*ntree*/, bNode *node)
{
  NodeShaderTangent *attr = MEM_new<NodeShaderTangent>("NodeShaderTangent");
  attr->axis = SHD_TANGENT_AXIS_Z;
  node->storage = attr;
}

static int node_shader_gpu_tangent(GPUMaterial *mat,
                                   bNode *node,
                                   bNodeExecData * /*execdata*/,
                                   GPUNodeStack *in,
                                   GPUNodeStack *out)
{
  NodeShaderTangent *attr = static_cast<NodeShaderTangent *>(node->storage);

  if (attr->direction_type == SHD_TANGENT_UVMAP) {
    return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                     node,
                                     "node_tangentmap",
                                     in,
                                     out,
                                     {GPU_attribute(mat, CD_TANGENT, attr->uv_map)});
  }

  GPUNodeLink *orco = GPU_attribute(mat, CD_ORCO, "");

  if (attr->axis == SHD_TANGENT_AXIS_X) {
    GPU_node_graph_link(GPU_material_node_graph(*mat), "tangent_orco_x", {orco}, {&orco});
  }
  else if (attr->axis == SHD_TANGENT_AXIS_Y) {
    GPU_node_graph_link(GPU_material_node_graph(*mat), "tangent_orco_y", {orco}, {&orco});
  }
  else {
    GPU_node_graph_link(GPU_material_node_graph(*mat), "tangent_orco_z", {orco}, {&orco});
  }

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_tangent",
                                   in,
                                   out,
                                   {orco, GPU_kernel_globals(), GPU_shading_data()});
}

static bool node_deduplicate_equal(const bNode &node_a, const bNode &node_b)
{
  if (!bke::node_equal_no_storage(node_a, node_b)) {
    return false;
  }
  const NodeShaderTangent &storage_a = node_storage(node_a);
  const NodeShaderTangent &storage_b = node_storage(node_b);
  return storage_a.direction_type == storage_b.direction_type &&
         storage_a.axis == storage_b.axis && STREQ(storage_a.uv_map, storage_b.uv_map);
}

static uint64_t node_deduplicate_hash(const bNode &node)
{
  const NodeShaderTangent &storage = node_storage(node);
  return get_default_hash(bke::node_hash_no_storage(node),
                          storage.direction_type,
                          storage.axis,
                          StringRef(storage.uv_map));
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  /* TODO: implement other features */
  return create_node("tangent", NodeItem::Type::Vector3, {{"space", val(std::string("world"))}});
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_tangent_cc

/* node type definition */
void register_node_type_sh_tangent()
{
  namespace file_ns = nodes::node_shader_tangent_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeTangent"_ustr, SH_NODE_TANGENT);
  ntype.ui_name = "Tangent";
  ntype.ui_description = "Generate a tangent direction for the Anisotropic BSDF";
  ntype.enum_name_legacy = "TANGENT";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = file_ns::node_declare;
  ntype.draw_buttons = file_ns::node_shader_buts_tangent;
  ntype.default_width = bke::NodeWidth::_160;
  ntype.initfunc = file_ns::node_shader_init_tangent;
  ntype.gpu_fn = file_ns::node_shader_gpu_tangent;
  bke::node_type_storage(ntype,
                         "NodeShaderTangent",
                         node_free_standard_storage<NodeShaderTangent>,
                         node_copy_standard_storage<NodeShaderTangent>);
  ntype.materialx_fn = file_ns::node_shader_materialx;
  ntype.deduplicate_equal = file_ns::node_deduplicate_equal;
  ntype.deduplicate_hash = file_ns::node_deduplicate_hash;

  bke::node_register_type(ntype);
}

}  // namespace blender
