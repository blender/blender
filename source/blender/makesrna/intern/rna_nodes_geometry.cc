/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLT_translation.hh"

#include "BKE_attribute.hh"
#include "BKE_node.hh"

#include "RNA_enum_types.hh"

#include "UI_interface_c.hh"

#include "rna_internal.hh"
#include "rna_nodetree_common.hh"

namespace blender {

static const EnumPropertyItem rna_node_geometry_curve_handle_type_items[] = {
    {GEO_NODE_CURVE_HANDLE_FREE,
     "FREE",
     ICON_HANDLE_FREE,
     "Free",
     "The handle can be moved anywhere, and does not influence the point's other handle"},
    {GEO_NODE_CURVE_HANDLE_AUTO,
     "AUTO",
     ICON_HANDLE_AUTO,
     "Auto",
     "The location is automatically calculated to be smooth"},
    {GEO_NODE_CURVE_HANDLE_VECTOR,
     "VECTOR",
     ICON_HANDLE_VECTOR,
     "Vector",
     "The location is calculated to point to the next/previous control point"},
    {GEO_NODE_CURVE_HANDLE_ALIGN,
     "ALIGN",
     ICON_HANDLE_ALIGNED,
     "Align",
     "The location is constrained to point in the opposite direction as the other handle"},
    {0, nullptr, 0, nullptr, nullptr}};

const EnumPropertyItem rna_enum_node_geometry_curve_handle_side_items[] = {
    {GEO_NODE_CURVE_HANDLE_LEFT, "LEFT", ICON_NONE, "Left", "Use the left handles"},
    {GEO_NODE_CURVE_HANDLE_RIGHT, "RIGHT", ICON_NONE, "Right", "Use the right handles"},
    {0, nullptr, 0, nullptr, nullptr}};

const EnumPropertyItem rna_enum_node_grease_pencil_merge_mode_items[] = {
    {GEO_NODE_MERGE_LAYERS_BY_NAME,
     "MERGE_BY_NAME",
     0,
     "By Name",
     "Combine all layers which have the same name"},
    {GEO_NODE_MERGE_LAYERS_BY_ID,
     "MERGE_BY_ID",
     0,
     "By Group ID",
     "Provide a custom group ID for each layer and all layers with the same ID will be merged "
     "into one"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_node_grease_pencil_stroke_type_items[] = {
    {GEO_NODE_GREASE_PENCIL_STROKE,
     "STROKE",
     ICON_GP_DRAW_STROKE,
     "Stroke",
     "Set the color and opacity for the points of the stroke"},
    {GEO_NODE_GREASE_PENCIL_FILL,
     "FILL",
     ICON_GP_DRAW_FILL,
     "Fill",
     "Set the color and opacity for the stroke fills"},
    {GEO_NODE_GREASE_PENCIL_BOTH,
     "BOTH",
     ICON_GP_DRAW_BOTH,
     "Both",
     "Set the color and opacity for stroke points and fills together"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "NOD_geo_bake.hh"
#  include "NOD_geo_capture_attribute.hh"
#  include "NOD_geo_closure_to_list.hh"
#  include "NOD_geo_combine_list.hh"
#  include "NOD_geo_field_to_grid.hh"
#  include "NOD_geo_field_to_list.hh"
#  include "NOD_geo_foreach_geometry_element.hh"
#  include "NOD_geo_index_switch.hh"
#  include "NOD_geo_menu_switch.hh"
#  include "NOD_geo_rasterize_points.hh"
#  include "NOD_geo_repeat.hh"
#  include "NOD_geo_viewer.hh"

namespace blender {

using nodes::BakeItemsAccessor;
using nodes::CaptureAttributeItemsAccessor;
using nodes::ClosureToListItemsAccessor;
using nodes::CombineListItemsAccessor;
using nodes::FieldToGridItemsAccessor;
using nodes::FieldToListItemsAccessor;
using nodes::ForeachGeometryElementGenerationItemsAccessor;
using nodes::ForeachGeometryElementInputItemsAccessor;
using nodes::ForeachGeometryElementMainItemsAccessor;
using nodes::GeoViewerItemsAccessor;
using nodes::IndexSwitchItemsAccessor;
using nodes::MenuSwitchItemsAccessor;
using nodes::RasterizePointsItemsAccessor;
using nodes::RepeatItemsAccessor;
using nodes::SimulationItemsAccessor;

static bool generic_attribute_type_supported(const EnumPropertyItem *item)
{
  return ELEM(item->value,
              CD_PROP_FLOAT,
              CD_PROP_FLOAT2,
              CD_PROP_FLOAT3,
              CD_PROP_COLOR,
              CD_PROP_BOOL,
              CD_PROP_INT32,
              CD_PROP_BYTE_COLOR,
              CD_PROP_QUATERNION,
              CD_PROP_FLOAT4X4);
}

static bool generic_attribute_type_supported_with_socket(const EnumPropertyItem *item)
{
  return generic_attribute_type_supported(item) &&
         !ELEM(item->value, CD_PROP_BYTE_COLOR, CD_PROP_FLOAT2);
}

static const EnumPropertyItem *rna_GeometryNodeAttributeType_type_with_socket_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  *r_free = true;
  return itemf_function_check(rna_enum_attribute_type_items,
                              generic_attribute_type_supported_with_socket);
}

static const EnumPropertyItem *rna_GeometryNodeAttributeDomain_attribute_domain_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *item_array = nullptr;
  int items_len = 0;

  for (const EnumPropertyItem *item = rna_enum_attribute_domain_items; item->identifier != nullptr;
       item++)
  {
    RNA_enum_item_add(&item_array, &items_len, item);
  }
  RNA_enum_item_end(&item_array, &items_len);

  *r_free = true;
  return item_array;
}

/** Similar to #rna_NodeSocket_structure_type_item_filter. */
static const EnumPropertyItem *rna_GeometryNodeClosureToListItem_structure_type_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, bool *r_free)
{
  const bNodeTree *ntree = reinterpret_cast<const bNodeTree *>(ptr->owner_id);
  const auto &item = *static_cast<const GeometryNodeClosureToListItem *>(ptr->data);
  const auto socket_type = eNodeSocketDatatype(item.socket_type);

  if (!ntree) {
    return rna_enum_dummy_NULL_items;
  }
  const bool is_geometry_nodes = ntree->type == NTREE_GEOMETRY;
  const bool supports_fields = is_geometry_nodes &&
                               nodes::socket_type_supports_fields(socket_type);
  const bool supports_grids = is_geometry_nodes && nodes::socket_type_supports_grids(socket_type);
  /* Lists of lists are sort of arbitrarily not supported yet. */
  const bool supports_lists = false;

  *r_free = true;
  EnumPropertyItem *items = nullptr;
  int items_count = 0;

  for (const EnumPropertyItem *item = rna_enum_node_socket_structure_type_items; item->identifier;
       item++)
  {
    switch (NodeSocketInterfaceStructureType(item->value)) {
      case NodeSocketInterfaceStructureType::Single: {
        RNA_enum_item_add(&items, &items_count, item);
        break;
      }
      case NodeSocketInterfaceStructureType::Auto: {
        break;
      }
      case NodeSocketInterfaceStructureType::Dynamic: {
        if (supports_fields || supports_grids) {
          RNA_enum_item_add(&items, &items_count, item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::Field: {
        if (supports_fields) {
          RNA_enum_item_add(&items, &items_count, item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::Grid: {
        if (supports_grids) {
          RNA_enum_item_add(&items, &items_count, item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::List: {
        if (supports_lists) {
          RNA_enum_item_add(&items, &items_count, item);
        }
        break;
      }
    }
  }
  RNA_enum_item_end(&items, &items_count);
  return items;
}

static IndexSwitchItem *rna_NodeIndexSwitchItems_new(ID *id, bNode *node, Main *bmain)
{
  IndexSwitchItem *new_item = nodes::socket_items::add_item<IndexSwitchItemsAccessor>(*node);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return new_item;
}

static NodeGeometryRasterizePointsItem *rna_NodeGeometryRasterizePointsItems_new(ID *id,
                                                                                 bNode *node,
                                                                                 Main *bmain,
                                                                                 const char *name)
{
  NodeGeometryRasterizePointsItem *new_item =
      nodes::socket_items::add_item_with_name<RasterizePointsItemsAccessor>(*node, name);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return new_item;
}

static CombineListItem *rna_NodeCombineListItems_new(ID *id, bNode *node, Main *bmain)
{
  CombineListItem *new_item = nodes::socket_items::add_item<CombineListItemsAccessor>(*node);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return new_item;
}

/* The same as #grid_socket_type_items_filter_fn. */
static const EnumPropertyItem *rna_NodeFieldToGridItem_data_type_itemf(bContext * /*C*/,
                                                                       PointerRNA * /*ptr*/,
                                                                       PropertyRNA * /*prop*/,
                                                                       bool *r_free)
{
  *r_free = true;
  return itemf_function_check(
      rna_enum_node_socket_data_type_items, [](const EnumPropertyItem *item) {
        return nodes::socket_type_supports_grids(eNodeSocketDatatype(item->value));
      });
}

static const EnumPropertyItem *rna_NodeGeometryCaptureAttributeItem_data_type_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  *r_free = true;
  /* See #attribute_type_type_with_socket_fn. */
  return itemf_function_check(rna_enum_attribute_type_items, [](const EnumPropertyItem *item) {
    return ELEM(item->value,
                CD_PROP_FLOAT,
                CD_PROP_FLOAT3,
                CD_PROP_COLOR,
                CD_PROP_BOOL,
                CD_PROP_INT32,
                CD_PROP_QUATERNION,
                CD_PROP_FLOAT4X4);
  });
}

static NodeEnumItem *rna_NodeMenuSwitchItems_new(ID *id,
                                                 bNode *node,
                                                 Main *bmain,
                                                 const char *name)
{
  NodeEnumItem *new_item = nodes::socket_items::add_item_with_name<MenuSwitchItemsAccessor>(*node,
                                                                                            name);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return new_item;
}

static PointerRNA rna_NodeMenuSwitch_enum_definition_get(PointerRNA *ptr)
{
  /* Return node itself. The data is now directly available on the node and does not have to be
   * accessed through "enum_definition". */
  return *ptr;
}

static int rna_MergeLayers_mode_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  const bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Mode"_ustr);
  return socket->default_value_typed<bNodeSocketValueMenu>()->value;
}

static void rna_MergeLayers_mode_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Mode"_ustr);
  socket->default_value_typed<bNodeSocketValueMenu>()->value = value;
}

static int rna_SetGreasePencilColor_mode_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  const bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Mode"_ustr);
  return socket->default_value_typed<bNodeSocketValueMenu>()->value;
}

static void rna_SetGreasePencilColor_mode_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Mode"_ustr);
  socket->default_value_typed<bNodeSocketValueMenu>()->value = value;
}

static int rna_SetGreasePencilDepth_depth_order_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  const bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Depth Order"_ustr);
  return socket->default_value_typed<bNodeSocketValueMenu>()->value;
}

static void rna_SetGreasePencilDepth_depth_order_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *socket = bke::node_find_socket(*node, SOCK_IN, "Depth Order"_ustr);
  socket->default_value_typed<bNodeSocketValueMenu>()->value = value;
}

}  // namespace blender

#else

namespace blender {

static void def_geo_image_texture(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem fn_tex_prop_interpolation_items[] = {
      {SHD_INTERP_LINEAR, "Linear", 0, "Linear", "Linear interpolation"},
      {SHD_INTERP_CLOSEST, "Closest", 0, "Closest", "No interpolation (sample closest texel)"},
      {SHD_INTERP_CUBIC, "Cubic", 0, "Cubic", "Cubic interpolation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.sdna_from("NodeGeometryImageTexture", "storage");

  srna.add_enum("interpolation")
      .items(fn_tex_prop_interpolation_items)
      .label("Interpolation")
      .description("Method for smoothing values between pixels")
      .update("rna_Node_update");

  srna.add_enum("extension")
      .items(prop_image_extension)
      .label("Extension")
      .description("How the image is extrapolated past its original bounds")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update("rna_Node_update");
}

static void rna_def_geo_gizmo_transform(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometryTransformGizmo", "storage");

  srna.add_bool("use_translation_x")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_TRANSLATION_X)
      .default_value(true)
      .label("Use Translation X")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_translation_y")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_TRANSLATION_Y)
      .default_value(true)
      .label("Use Translation Y")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_translation_z")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_TRANSLATION_Z)
      .default_value(true)
      .label("Use Translation Z")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_rotation_x")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_ROTATION_X)
      .default_value(true)
      .label("Use Rotation X")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_rotation_y")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_ROTATION_Y)
      .default_value(true)
      .label("Use Rotation Y")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_rotation_z")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_ROTATION_Z)
      .default_value(true)
      .label("Use Rotation Z")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_scale_x")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_SCALE_X)
      .default_value(true)
      .label("Use Scale X")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_scale_y")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_SCALE_Y)
      .default_value(true)
      .label("Use Scale Y")
      .description(nullptr)
      .update("rna_Node_update");

  srna.add_bool("use_scale_z")
      .sdna("flag", GEO_NODE_TRANSFORM_GIZMO_USE_SCALE_Z)
      .default_value(true)
      .label("Use Scale Z")
      .description(nullptr)
      .update("rna_Node_update");
}

static void def_geo_curve_sample(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static EnumPropertyItem mode_items[] = {
      {GEO_NODE_CURVE_SAMPLE_FACTOR,
       "FACTOR",
       0,
       "Factor",
       "Find sample positions on the curve using a factor of its total length"},
      {GEO_NODE_CURVE_SAMPLE_LENGTH,
       "LENGTH",
       0,
       "Length",
       "Find sample positions on the curve using a distance from its beginning"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.sdna_from("NodeGeometryCurveSample", "storage");

  srna.add_enum("mode")
      .items(mode_items)
      .label("Mode")
      .description("Method for sampling input")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_bool("use_all_curves")
      .label("All Curves")
      .description(
          "Sample lengths based on the total length of all curves, rather than "
          "using a length inside each selected curve")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum("data_type")
      .items(rna_enum_attribute_type_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeType_type_with_socket_itemf")
      .default_value(CD_PROP_FLOAT)
      .label("Data Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_geo_distribute_points_on_faces(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem rna_node_geometry_distribute_points_on_faces_mode_items[] = {
      {GEO_NODE_POINT_DISTRIBUTE_POINTS_ON_FACES_RANDOM,
       "RANDOM",
       0,
       "Random",
       "Distribute points randomly on the surface"},
      {GEO_NODE_POINT_DISTRIBUTE_POINTS_ON_FACES_POISSON,
       "POISSON",
       0,
       "Poisson Disk",
       "Distribute the points randomly on the surface while taking a minimum distance between "
       "points into account"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("distribute_method")
      .sdna("custom1")
      .items(rna_node_geometry_distribute_points_on_faces_mode_items)
      .default_value(GEO_NODE_POINT_DISTRIBUTE_POINTS_ON_FACES_RANDOM)
      .label("Distribution Method")
      .description("Method to use for scattering points")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_bool("use_legacy_normal")
      .sdna("custom2", 1)
      .label("Legacy Normal")
      .description(
          "Output the normal and rotation values that have been output "
          "before the node started taking smooth normals into account")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_geo_curve_set_handle_type(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometryCurveSetHandles", "storage");

  srna.add_enum("handle_type")
      .sdna("handle_type")
      .label("Handle Type")
      .items(rna_node_geometry_curve_handle_type_items)
      .default_value(GEO_NODE_CURVE_HANDLE_AUTO)
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum_flag("mode")
      .animatable(false)
      .items(rna_enum_node_geometry_curve_handle_side_items)
      .default_value(GEO_NODE_CURVE_HANDLE_LEFT | GEO_NODE_CURVE_HANDLE_RIGHT)
      .label("Mode")
      .description("Whether to update left and right handles")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_geo_simulation_input(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometrySimulationInput", "storage");

  def_common_zone_input(brna, srna);
}

static void def_geo_repeat_input(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometryRepeatInput", "storage");

  def_common_zone_input(brna, srna);
}

static void def_geo_foreach_geometry_element_input(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometryForeachGeometryElementInput", "storage");

  def_common_zone_input(brna, srna);
}

static void rna_def_geo_simulation_state_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SimulationStateItem");
  srna.label("Simulation Item").sdna("NodeSimulationItem");

  rna_def_node_item_array_socket_item_common(srna, "SimulationItemsAccessor", true);

  srna.add_enum("attribute_domain")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeDomain_attribute_domain_itemf")
      .label("Attribute Domain")
      .description("Domain where the field is captured if it is not already an attribute-field")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<SimulationItemsAccessor>");
}

static void rna_def_geo_simulation_state_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometrySimulationOutputItems");
  srna.sdna("bNode").label("Items").description("Collection of simulation items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "SimulationStateItem", "SimulationItemsAccessor");
  rna_def_node_item_array_common_functions(srna, "SimulationStateItem", "SimulationItemsAccessor");
}

static void def_geo_simulation_output(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_simulation_state_item(brna);
  rna_def_geo_simulation_state_items(brna);

  srna.sdna_from("NodeGeometrySimulationOutput", "storage");

  srna.add_collection("state_items")
      .sdna("items", "items_num")
      .struct_type("SimulationStateItem")
      .label("Items")
      .srna("NodeGeometrySimulationOutputItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .no_deg_update()
      .animatable(false)
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("SimulationStateItem")
      .funcs("rna_Node_ItemArray_active_get<SimulationItemsAccessor>",
             "rna_Node_ItemArray_active_set<SimulationItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);
}

static void def_geo_merge_layers(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("mode")
      .items(rna_enum_node_grease_pencil_merge_mode_items)
      .label("Mode")
      .description("Determines how to choose which layers are merged")
      .funcs("rna_MergeLayers_mode_get", "rna_MergeLayers_mode_set")
      .update(NC_NODE | NA_EDITED, "rna_Node_update")
      .deprecated("Replaced by '.inputs[\"Mode\"]'.", 503, 600);
}

static void def_geo_set_grease_pencil_color(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("mode")
      .items(rna_enum_node_grease_pencil_stroke_type_items)
      .label("Mode")
      .description("Set the color and opacity for strokes or fills")
      .funcs("rna_SetGreasePencilColor_mode_get", "rna_SetGreasePencilColor_mode_set")
      .update(NC_NODE | NA_EDITED, "rna_Node_update")
      .deprecated("Replaced by '.inputs[\"Mode\"]'.", 503, 600);
}

static void def_geo_set_grease_pencil_depth(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("depth_order")
      .items(rna_enum_stroke_depth_order_items)
      .label("Depth Order")
      .funcs("rna_SetGreasePencilDepth_depth_order_get",
             "rna_SetGreasePencilDepth_depth_order_set")
      .update(NC_NODE | NA_EDITED, "rna_Node_update")
      .deprecated("Replaced by '.inputs[\"Depth Order\"]'.", 503, 600);
}

static void rna_def_geo_repeat_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RepeatItem");
  srna.label("Repeat Item").sdna("NodeRepeatItem");

  rna_def_node_item_array_socket_item_common(srna, "RepeatItemsAccessor", true);
}

static void rna_def_geo_repeat_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryRepeatOutputItems");
  srna.sdna("bNode").label("Items").description("Collection of repeat items");

  rna_def_node_item_array_new_with_socket_and_name(srna, "RepeatItem", "RepeatItemsAccessor");
  rna_def_node_item_array_common_functions(srna, "RepeatItem", "RepeatItemsAccessor");
}

static void def_geo_repeat_output(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_repeat_item(brna);
  rna_def_geo_repeat_items(brna);

  srna.sdna_from("NodeGeometryRepeatOutput", "storage");

  srna.add_collection("repeat_items")
      .sdna("items", "items_num")
      .struct_type("RepeatItem")
      .label("Items")
      .srna("NodeGeometryRepeatOutputItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("RepeatItem")
      .funcs("rna_Node_ItemArray_active_get<RepeatItemsAccessor>",
             "rna_Node_ItemArray_active_set<RepeatItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);

  srna.add_int("inspection_index")
      .soft_range(0, INT32_MAX)
      .label("Inspection Index")
      .description(
          "Iteration index that is used by inspection features like the viewer "
          "node or socket inspection")
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_geo_viewer_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryViewerItem");
  srna.label("Viewer Item").sdna("NodeGeometryViewerItem");

  rna_def_node_item_array_socket_item_common(srna, "GeoViewerItemsAccessor", true);

  srna.add_bool("auto_remove")
      .sdna("flag", NODE_GEO_VIEWER_ITEM_FLAG_AUTO_REMOVE)
      .no_deg_update()
      .animatable(false)
      .label("Auto Remove")
      .description("Remove the item automatically when it is unlinked")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<GeoViewerItemsAccessor>");
}

static void rna_def_geo_viewer_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryViewerItems");
  srna.sdna("bNode").label("Items").description("Collection of viewer items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeGeometryViewerItem", "GeoViewerItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeGeometryViewerItem", "GeoViewerItemsAccessor");
}

static void rna_def_geo_viewer(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_viewer_item(brna);
  rna_def_geo_viewer_items(brna);

  srna.add_int("ui_shortcut")
      .sdna("custom1")
      .funcs(nullptr, "rna_Node_Viewer_shortcut_node_set")
      .animatable(false)
      .override_ignore()
      .default_value(NODE_VIEWER_SHORTCUT_NONE)
      .update(NC_NODE | ND_DISPLAY);

  srna.sdna_from("NodeGeometryViewer", "storage");

  srna.add_collection("viewer_items")
      .sdna("items", "items_num")
      .struct_type("NodeGeometryViewerItem")
      .label("Viewer Items")
      .srna("NodeGeometryViewerItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("NodeGeometryViewerItem")
      .label("Active Item")
      .editable()
      .no_deg_update()
      .funcs("rna_Node_ItemArray_active_get<GeoViewerItemsAccessor>",
             "rna_Node_ItemArray_active_set<GeoViewerItemsAccessor>");

  srna.add_enum("domain")
      .items(rna_enum_attribute_domain_with_auto_items)
      .default_value(int(bke::AttrDomainSelection::Auto))
      .animatable(false)
      .label("Domain")
      .description("Domain to evaluate fields on")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void rna_def_geo_foreach_geometry_element_input_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ForeachGeometryElementInputItem");
  srna.label("For Each Geometry Element Item").sdna("NodeForeachGeometryElementInputItem");

  rna_def_node_item_array_socket_item_common(
      srna, "ForeachGeometryElementInputItemsAccessor", true);
}

static void rna_def_geo_foreach_geometry_element_input_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryForeachGeometryElementInputItems");
  srna.sdna("bNode").label("Input Items").description("Collection of input items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "ForeachGeometryElementInputItem", "ForeachGeometryElementInputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "ForeachGeometryElementInputItem", "ForeachGeometryElementInputItemsAccessor");
}

static void rna_def_geo_foreach_geometry_element_main_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ForeachGeometryElementMainItem");
  srna.label("For Each Geometry Element Item").sdna("NodeForeachGeometryElementMainItem");

  rna_def_node_item_array_socket_item_common(
      srna, "ForeachGeometryElementMainItemsAccessor", true);
}

static void rna_def_geo_foreach_geometry_element_main_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryForeachGeometryElementMainItems");
  srna.sdna("bNode").label("Main Items").description("Collection of main items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "ForeachGeometryElementMainItem", "ForeachGeometryElementMainItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "ForeachGeometryElementMainItem", "ForeachGeometryElementMainItemsAccessor");
}

static void rna_def_geo_foreach_geometry_element_generation_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ForeachGeometryElementGenerationItem");
  srna.label("For Each Geometry Element Item").sdna("NodeForeachGeometryElementGenerationItem");

  rna_def_node_item_array_socket_item_common(
      srna, "ForeachGeometryElementGenerationItemsAccessor", true);

  srna.add_enum("domain")
      .label("Domain")
      .description("Domain that the field is evaluated on")
      .items(rna_enum_attribute_domain_items)
      .update(NC_NODE | NA_EDITED,
              "rna_Node_ItemArray_item_update<ForeachGeometryElementGenerationItemsAccessor>");
}

static void rna_def_geo_foreach_geometry_element_generation_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna,
                                            "NodeGeometryForeachGeometryElementGenerationItems");
  srna.sdna("bNode").label("Generation Items").description("Collection of generation items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna,
      "ForeachGeometryElementGenerationItem",
      "ForeachGeometryElementGenerationItemsAccessor");
  rna_def_node_item_array_common_functions(srna,
                                           "ForeachGeometryElementGenerationItem",
                                           "ForeachGeometryElementGenerationItemsAccessor");
}

static void def_geo_foreach_geometry_element_output(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_foreach_geometry_element_input_item(brna);
  rna_def_geo_foreach_geometry_element_input_items(brna);

  rna_def_geo_foreach_geometry_element_main_item(brna);
  rna_def_geo_foreach_geometry_element_main_items(brna);

  rna_def_geo_foreach_geometry_element_generation_items(brna);
  rna_def_geo_foreach_geometry_element_generation_item(brna);

  srna.sdna_from("NodeGeometryForeachGeometryElementOutput", "storage");

  srna.add_collection("input_items")
      .sdna("input_items.items", "input_items.items_num")
      .struct_type("ForeachGeometryElementInputItem")
      .srna("NodeGeometryForeachGeometryElementInputItems");

  srna.add_collection("main_items")
      .sdna("main_items.items", "main_items.items_num")
      .struct_type("ForeachGeometryElementMainItem")
      .srna("NodeGeometryForeachGeometryElementMainItems");

  srna.add_collection("generation_items")
      .sdna("generation_items.items", "generation_items.items_num")
      .struct_type("ForeachGeometryElementGenerationItem")
      .srna("NodeGeometryForeachGeometryElementGenerationItems");

  srna.add_int("active_input_index", PROP_UNSIGNED)
      .sdna("input_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_int("active_generation_index", PROP_UNSIGNED)
      .sdna("generation_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_int("active_main_index", PROP_UNSIGNED)
      .sdna("main_items.active_index")
      .label("Active Main Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_enum("domain")
      .label("Domain")
      .description("Geometry domain that is iterated over")
      .items(rna_enum_attribute_domain_items)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("inspection_index")
      .soft_range(0, INT32_MAX)
      .label("Inspection Index")
      .description(
          "Iteration index that is used by inspection features like the viewer "
          "node or socket inspection")
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_geo_capture_attribute_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryCaptureAttributeItem");
  srna.label("Capture Attribute Item").sdna("NodeGeometryAttributeCaptureItem");

  rna_def_node_item_array_socket_item_common(srna, "CaptureAttributeItemsAccessor", false);
  srna.add_enum("data_type")
      .items(rna_enum_attribute_type_items)
      .funcs(nullptr, nullptr, "rna_NodeGeometryCaptureAttributeItem_data_type_itemf")
      .label("Data Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED,
              "rna_Node_ItemArray_item_update<CaptureAttributeItemsAccessor>");
}

static void rna_def_geo_capture_attribute_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryCaptureAttributeItems");
  srna.label("Items").description("Collection of capture attribute items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeGeometryCaptureAttributeItem", "CaptureAttributeItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeGeometryCaptureAttributeItem", "CaptureAttributeItemsAccessor");
}

static void rna_def_geo_capture_attribute(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_capture_attribute_item(brna);
  rna_def_geo_capture_attribute_items(brna);

  srna.sdna_from("NodeGeometryAttributeCapture", "storage");

  srna.add_collection("capture_items")
      .sdna("capture_items", "capture_items_num")
      .struct_type("NodeGeometryCaptureAttributeItem")
      .label("Items")
      .srna("NodeGeometryCaptureAttributeItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("NodeGeometryCaptureAttributeItem")
      .funcs("rna_Node_ItemArray_active_get<CaptureAttributeItemsAccessor>",
             "rna_Node_ItemArray_active_set<CaptureAttributeItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);

  srna.add_enum("domain")
      .label("Domain")
      .description("Which domain to store the data in")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeDomain_attribute_domain_itemf")
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_geo_bake_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryBakeItem");
  srna.label("Bake Item");

  rna_def_node_item_array_socket_item_common(srna, "BakeItemsAccessor", true);

  srna.add_enum("attribute_domain")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeDomain_attribute_domain_itemf")
      .label("Attribute Domain")
      .description("Domain where the field is captured if it is not already an attribute-field")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<BakeItemsAccessor>");

  srna.add_bool("is_attribute")
      .sdna("flag", GEO_NODE_BAKE_ITEM_IS_ATTRIBUTE)
      .label("Is Attribute")
      .description("Bake item is an attribute stored on a geometry")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<BakeItemsAccessor>");
}

static void rna_def_geo_bake_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryBakeItems");
  srna.sdna("bNode").label("Items").description("Collection of bake items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeGeometryBakeItem", "BakeItemsAccessor");
  rna_def_node_item_array_common_functions(srna, "NodeGeometryBakeItem", "BakeItemsAccessor");
}

static void rna_def_geo_bake(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_bake_item(brna);
  rna_def_geo_bake_items(brna);

  srna.sdna_from("NodeGeometryBake", "storage");

  srna.add_collection("bake_items")
      .sdna("items", "items_num")
      .struct_type("NodeGeometryBakeItem")
      .label("Items")
      .srna("NodeGeometryBakeItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("NodeGeometryBakeItem")
      .funcs("rna_Node_ItemArray_active_get<BakeItemsAccessor>",
             "rna_Node_ItemArray_active_set<BakeItemsAccessor>")
      .editable()
      .no_deg_update()
      .animatable(false)
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);
}

static void rna_def_rasterize_points_item(BlenderRNA *brna)
{
  static const EnumPropertyItem type_items[] = {
      {GEO_NODE_RASTERIZE_POINTS_ITEM_TYPE_SCALAR,
       "SCALAR",
       0,
       "Scalar",
       "Rasterize a scalar attribute"},
      {GEO_NODE_RASTERIZE_POINTS_ITEM_TYPE_VECTOR,
       "VECTOR",
       0,
       "Vector",
       "Rasterize a vector attribute"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryRasterizePointsItem");
  srna.label("Rasterize Points Item").sdna("NodeGeometryRasterizePointsItem");

  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_Node_ItemArray_item_name_set<RasterizePointsItemsAccessor>")
      .label("Name")
      .name_property()
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<RasterizePointsItemsAccessor>");

  srna.add_enum("type")
      .items(type_items)
      .label("Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<RasterizePointsItemsAccessor>");
}

static void rna_def_geo_rasterize_points_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeGeometryRasterizePointsItems");
  srna.sdna("bNode").label("Items").description("Collection of grid items");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeGeometryRasterizePointsItems_new");
  func.description("Add an a new point attribute item").use_self_id().use_main();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  /* return value */
  func.add_pointer("item")
      .struct_type("NodeGeometryRasterizePointsItem")
      .label("Item")
      .description("New item")
      .never_null()
      .function_return();

  rna_def_node_item_array_common_functions(
      srna, "NodeGeometryRasterizePointsItem", "RasterizePointsItemsAccessor");
}

static void def_geo_rasterize_points(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_rasterize_points_item(brna);
  rna_def_geo_rasterize_points_items(brna);

  srna.sdna_from("NodeGeometryRasterizePoints", "storage");

  srna.add_collection("rasterize_items")
      .sdna("items", "items_num")
      .struct_type("NodeGeometryRasterizePointsItem")
      .label("Items")
      .srna("NodeGeometryRasterizePointsItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("NodeGeometryRasterizePointsItem")
      .funcs("rna_Node_ItemArray_active_get<RasterizePointsItemsAccessor>",
             "rna_Node_ItemArray_active_set<RasterizePointsItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);
}

static void rna_def_index_switch_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "IndexSwitchItem");
  srna.label("Index Switch Item").sdna("IndexSwitchItem");

  srna.add_int("identifier")
      .soft_range(0, INT32_MAX)
      .label("Identifier")
      .description("Consistent identifier used for the item")
      .editable(false)
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_geo_index_switch_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeIndexSwitchItems");
  srna.sdna("bNode").label("Items").description("Collection of index_switch items");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeIndexSwitchItems_new");
  func.description("Add an item at the end").use_self_id().use_main();
  /* Return value. */
  func.add_pointer("item")
      .struct_type("IndexSwitchItem")
      .label("Item")
      .description("New item")
      .never_null()
      .function_return();

  rna_def_node_item_array_common_functions(srna, "IndexSwitchItem", "IndexSwitchItemsAccessor");
}

static void def_geo_index_switch(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_index_switch_item(brna);
  rna_def_geo_index_switch_items(brna);

  srna.sdna_from("NodeIndexSwitch", "storage");

  srna.add_collection("index_switch_items")
      .sdna("items", "items_num")
      .struct_type("IndexSwitchItem")
      .label("Items")
      .srna("NodeIndexSwitchItems");
}

static void rna_def_combine_list_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CombineListItem");
  srna.label("Combine List Item").sdna("CombineListItem");

  srna.add_int("identifier")
      .soft_range(0, INT32_MAX)
      .label("Identifier")
      .description("Consistent identifier used for the item")
      .editable(false)
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_geo_combine_list_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeCombineListItems");
  srna.sdna("bNode").label("Items").description("Collection of combine list items");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeCombineListItems_new");
  func.description("Add an item at the end").use_self_id().use_main();

  func.add_pointer("item")
      .struct_type("CombineListItem")
      .label("Item")
      .description("New item")
      .function_return();

  rna_def_node_item_array_common_functions(srna, "CombineListItem", "CombineListItemsAccessor");
}

static void def_geo_combine_list(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_combine_list_item(brna);
  rna_def_geo_combine_list_items(brna);

  srna.sdna_from("NodeCombineList", "storage");

  srna.add_collection("combine_list_items")
      .sdna("items", "items_num")
      .struct_type("CombineListItem")
      .label("Items")
      .srna("NodeCombineListItems");
}

static void rna_def_geo_field_to_grid_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeFieldToGridItem");
  srna.label("Field to Grid Item").sdna("GeometryNodeFieldToGridItem");

  rna_def_node_item_array_socket_item_common(srna, "FieldToGridItemsAccessor", false);
  srna.add_enum("data_type")
      .items(rna_enum_node_socket_data_type_items)
      .funcs(nullptr, nullptr, "rna_NodeFieldToGridItem_data_type_itemf")
      .label("Data Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<FieldToGridItemsAccessor>");

  srna.add_int("identifier").editable(false);
}

static void rna_def_geo_field_to_grid_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeFieldToGridItems");
  srna.label("Items").description("Collection of field to grid items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "GeometryNodeFieldToGridItem", "FieldToGridItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "GeometryNodeFieldToGridItem", "FieldToGridItemsAccessor");
}

static void rna_def_geo_closure_to_list_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeClosureToListItem");
  srna.label("Closure to List Item").sdna("GeometryNodeClosureToListItem");

  rna_def_node_item_array_socket_item_common(srna, "ClosureToListItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeClosureToListItem_structure_type_itemf");

  srna.add_int("identifier").editable(false);
}

static void rna_def_geo_closure_to_list_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeClosureToListItems");
  srna.label("Items").description("Collection of closure to list items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "GeometryNodeClosureToListItem", "ClosureToListItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "GeometryNodeClosureToListItem", "ClosureToListItemsAccessor");
}

static void def_geo_closure_to_list(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_closure_to_list_item(brna);
  rna_def_geo_closure_to_list_items(brna);

  srna.sdna_from("GeometryNodeClosureToList", "storage");

  srna.add_collection("list_items")
      .sdna("items", "items_num")
      .struct_type("GeometryNodeClosureToListItem")
      .label("Items")
      .srna("GeometryNodeClosureToListItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("GeometryNodeClosureToListItem")
      .funcs("rna_Node_ItemArray_active_get<ClosureToListItemsAccessor>",
             "rna_Node_ItemArray_active_set<ClosureToListItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);
}

static void def_geo_field_to_grid(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_field_to_grid_item(brna);
  rna_def_geo_field_to_grid_items(brna);

  srna.sdna_from("GeometryNodeFieldToGrid", "storage");

  srna.add_collection("grid_items")
      .sdna("items", "items_num")
      .struct_type("GeometryNodeFieldToGridItem")
      .label("Items")
      .srna("GeometryNodeFieldToGridItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("GeometryNodeFieldToGridItem")
      .funcs("rna_Node_ItemArray_active_get<FieldToGridItemsAccessor>",
             "rna_Node_ItemArray_active_set<FieldToGridItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);

  srna.add_enum("data_type")
      .items(rna_enum_node_socket_data_type_items)
      .funcs(nullptr, nullptr, "rna_NodeFieldToGridItem_data_type_itemf")
      .label("Data Type")
      .description("Data type for topology grid")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void rna_def_geo_field_to_list_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeFieldToListItem");
  srna.label("Field to List Item").sdna("GeometryNodeFieldToListItem");

  rna_def_node_item_array_socket_item_common(srna, "FieldToListItemsAccessor", true);

  srna.add_int("identifier").editable(false);
}

static void rna_def_geo_field_to_list_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeFieldToListItems");
  srna.label("Items").description("Collection of field to list items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "GeometryNodeFieldToListItem", "FieldToListItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "GeometryNodeFieldToListItem", "FieldToListItemsAccessor");
}

static void def_geo_field_to_list(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_field_to_list_item(brna);
  rna_def_geo_field_to_list_items(brna);

  srna.sdna_from("GeometryNodeFieldToList", "storage");

  srna.add_collection("list_items")
      .sdna("items", "items_num")
      .struct_type("GeometryNodeFieldToListItem")
      .label("Items")
      .srna("GeometryNodeFieldToListItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("GeometryNodeFieldToListItem")
      .funcs("rna_Node_ItemArray_active_get<FieldToListItemsAccessor>",
             "rna_Node_ItemArray_active_set<FieldToListItemsAccessor>")
      .editable()
      .no_deg_update()
      .label("Active Item Index")
      .description("Index of the active item")
      .update(NC_NODE);
}

static void def_geo_curve_handle_type_selection(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometryCurveSelectHandles", "storage");

  srna.add_enum("handle_type")
      .sdna("handle_type")
      .label("Handle Type")
      .items(rna_node_geometry_curve_handle_type_items)
      .default_value(GEO_NODE_CURVE_HANDLE_AUTO)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum_flag("mode")
      .items(rna_enum_node_geometry_curve_handle_side_items)
      .default_value(GEO_NODE_CURVE_HANDLE_LEFT | GEO_NODE_CURVE_HANDLE_RIGHT)
      .label("Mode")
      .description("Whether to check the type of left and right handles")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_geo_sample_index(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeGeometrySampleIndex", "storage");

  srna.add_enum("data_type")
      .items(rna_enum_attribute_type_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeType_type_with_socket_itemf")
      .default_value(CD_PROP_FLOAT)
      .label("Data Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum("domain")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_GeometryNodeAttributeDomain_attribute_domain_itemf")
      .default_value(int(bke::AttrDomain::Point))
      .label("Domain")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("clamp")
      .label("Clamp")
      .description(
          "Clamp the indices to the size of the attribute domain instead of "
          "outputting a default value for invalid indices")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_material(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("material")
      .sdna("id")
      .struct_type("Material")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Material")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_collection(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("collection")
      .sdna("id")
      .struct_type("Collection")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Collection")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_font(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("font")
      .sdna("id")
      .struct_type("VectorFont")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Font")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_normal(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_bool("legacy_corner_normals")
      .sdna("custom1", 1)
      .label("Flat Corner Normals")
      .description(
          "Always use face normals for the face corner domain, matching old behavior of the node")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_object(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("object")
      .sdna("id")
      .struct_type("Object")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Object")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_input_sound(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("sound")
      .sdna("id")
      .struct_type("Sound")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Sound")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_geo_image(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("image")
      .sdna("id")
      .struct_type("Image")
      .editable()
      .id_refcount()
      .label("Image")
      .update(NC_NODE | NA_EDITED, "rna_Node_update")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");
}

static void rna_def_geo_menu_switch_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeEnumItem");
  srna.label("Enum Item");

  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_Node_ItemArray_item_name_set<MenuSwitchItemsAccessor>")
      .label("Name")
      .name_property()
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<MenuSwitchItemsAccessor>");

  srna.add_string("description")
      .sdna("description")
      .label("Description")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<MenuSwitchItemsAccessor>");
}

static void rna_def_geo_menu_switch_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeMenuSwitchItems");
  srna.sdna("bNode")
      .label("Enum Definition Items")
      .description("Collection of items that make up an enum");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeMenuSwitchItems_new");
  func.description("Add an a new enum item").use_self_id().use_main();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  /* return value */
  func.add_pointer("item")
      .struct_type("NodeEnumItem")
      .label("Item")
      .description("New item")
      .never_null()
      .function_return();

  rna_def_node_item_array_common_functions(srna, "NodeEnumItem", "MenuSwitchItemsAccessor");
}

static void def_geo_menu_switch(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_geo_menu_switch_item(brna);
  rna_def_geo_menu_switch_items(brna);

  srna.sdna_from("NodeMenuSwitch", "storage");

  srna.add_collection("enum_items")
      .sdna("enum_definition.items_array", "enum_definition.items_num")
      .struct_type("NodeEnumItem")
      .label("Items")
      .srna("NodeMenuSwitchItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("enum_definition.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .update(NC_NODE);

  srna.add_pointer("active_item")
      .struct_type("NodeEnumItem")
      .funcs("rna_Node_ItemArray_active_get<MenuSwitchItemsAccessor>",
             "rna_Node_ItemArray_active_set<MenuSwitchItemsAccessor>")
      .editable()
      .label("Active Item")
      .description("Active item")
      .update(NC_NODE);

  /* This exists only for backward compatibility. */
  srna.add_pointer("enum_definition")
      .struct_type("Node")
      .funcs("rna_NodeMenuSwitch_enum_definition_get")
      .override_no_comparison()
      .label("Enum Definition (deprecated)")
      .description(
          "The enum definition can now be accessed directly on the node. This "
          "exists for backward compatibility.");
}

void RNA_def_nodes_geometry(BlenderRNA *brna)
{
  const auto define = [&](const char *base_name,
                          const char *struct_name,
                          void (*func)(BlenderRNA *, rna::StructBuilder) = nullptr) {
    StructRNA *srna = define_specific_node(brna, struct_name, base_name);
    if (func) {
      func(brna, srna);
    }
  };

  /* clang-format off */

  define("GeometryNode", "GeometryNodeAccumulateField");
  define("GeometryNode", "GeometryNodeAttributeDomainSize");
  define("GeometryNode", "GeometryNodeAttributeStatistic");
  define("GeometryNode", "GeometryNodeBake", rna_def_geo_bake);
  define("GeometryNode", "GeometryNodeBlurAttribute");
  define("GeometryNode", "GeometryNodeBoneInfo");
  define("GeometryNode", "GeometryNodeBoundBox");
  define("GeometryNode", "GeometryNodeCameraInfo");
  define("GeometryNode", "GeometryNodeCaptureAttribute", rna_def_geo_capture_attribute);
  define("GeometryNode", "GeometryNodeClosureToList", def_geo_closure_to_list);
  define("GeometryNode", "GeometryNodeClusterByConnected");
  define("GeometryNode", "GeometryNodeClusterByDistance");
  define("GeometryNode", "GeometryNodeCollectionChildren");
  define("GeometryNode", "GeometryNodeCollectionInfo");
  define("GeometryNode", "GeometryNodeConstructCurves");
  define("GeometryNode", "GeometryNodeConvexHull");
  define("GeometryNode", "GeometryNodeCornersOfEdge");
  define("GeometryNode", "GeometryNodeCornersOfFace");
  define("GeometryNode", "GeometryNodeCornersOfVertex");
  define("GeometryNode", "GeometryNodeCubeGridTopology");
  define("GeometryNode", "GeometryNodeCurveArc");
  define("GeometryNode", "GeometryNodeCurveEndpointSelection");
  define("GeometryNode", "GeometryNodeCurveHandleTypeSelection", def_geo_curve_handle_type_selection);
  define("GeometryNode", "GeometryNodeCurveLength");
  define("GeometryNode", "GeometryNodeCurveOfPoint");
  define("GeometryNode", "GeometryNodeCurvePrimitiveBezierSegment");
  define("GeometryNode", "GeometryNodeCurvePrimitiveCircle");
  define("GeometryNode", "GeometryNodeCurvePrimitiveLine");
  define("GeometryNode", "GeometryNodeCurvePrimitiveQuadrilateral");
  define("GeometryNode", "GeometryNodeCurveQuadraticBezier");
  define("GeometryNode", "GeometryNodeCurveSetHandles", def_geo_curve_set_handle_type);
  define("GeometryNode", "GeometryNodeCurveSpiral");
  define("GeometryNode", "GeometryNodeCurveSplineType");
  define("GeometryNode", "GeometryNodeCurveStar");
  define("GeometryNode", "GeometryNodeCurvesToGreasePencil");
  define("GeometryNode", "GeometryNodeCurveToMesh");
  define("GeometryNode", "GeometryNodeCurveToPoints");
  define("GeometryNode", "GeometryNodeDeformCurvesOnSurface");
  define("GeometryNode", "GeometryNodeDelaunayTriangulation");
  define("GeometryNode", "GeometryNodeDeleteGeometry");
  define("GeometryNode", "GeometryNodeDistributePointsInGrid");
  define("GeometryNode", "GeometryNodeDistributePointsInVolume");
  define("GeometryNode", "GeometryNodeDistributePointsOnFaces", def_geo_distribute_points_on_faces);
  define("GeometryNode", "GeometryNodeDualMesh");
  define("GeometryNode", "GeometryNodeDuplicateElements");
  define("GeometryNode", "GeometryNodeEdgePathsToCurves");
  define("GeometryNode", "GeometryNodeEdgePathsToSelection");
  define("GeometryNode", "GeometryNodeEdgesOfCorner");
  define("GeometryNode", "GeometryNodeEdgesOfVertex");
  define("GeometryNode", "GeometryNodeEdgesToFaceGroups");
  define("GeometryNode", "GeometryNodeExtrudeMesh");
  define("GeometryNode", "GeometryNodeFaceOfCorner");
  define("GeometryNode", "GeometryNodeFieldAtIndex");
  define("GeometryNode", "GeometryNodeFieldAverage");
  define("GeometryNode", "GeometryNodeFieldMinAndMax");
  define("GeometryNode", "GeometryNodeFieldOnDomain");
  define("GeometryNode", "GeometryNodeFieldToGrid", def_geo_field_to_grid);
  define("GeometryNode", "GeometryNodeFieldToList", def_geo_field_to_list);
  define("GeometryNode", "GeometryNodeFieldVariance");
  define("GeometryNode", "GeometryNodeFillCurve");
  define("GeometryNode", "GeometryNodeFilletCurve");
  define("GeometryNode", "GeometryNodeFilterList");
  define("GeometryNode", "GeometryNodeFlipFaces");
  define("GeometryNode", "GeometryNodeForeachGeometryElementInput", def_geo_foreach_geometry_element_input);
  define("GeometryNode", "GeometryNodeForeachGeometryElementOutput", def_geo_foreach_geometry_element_output);
  define("GeometryNode", "GeometryNodeGeometryToInstance");
  define("GeometryNode", "GeometryNodeGetAttributeNames");
  define("GeometryNode", "GeometryNodeGetBoneNames");
  define("GeometryNode", "GeometryNodeGetGeometryBundle");
  define("GeometryNode", "GeometryNodeGetGeometryComponent");
  define("GeometryNode", "GeometryNodeGetGridNames");
  define("GeometryNode", "GeometryNodeGetNamedGrid");
  define("GeometryNode", "GeometryNodeGizmoDial");
  define("GeometryNode", "GeometryNodeGizmoLinear");
  define("GeometryNode", "GeometryNodeGizmoTransform", rna_def_geo_gizmo_transform);
  define("GeometryNode", "GeometryNodeGreasePencilColor");
  define("GeometryNode", "GeometryNodeGreasePencilDrawTime");
  define("GeometryNode", "GeometryNodeGreasePencilFillID");
  define("GeometryNode", "GeometryNodeGreasePencilOpacity");
  define("GeometryNode", "GeometryNodeGreasePencilMaterialInfo");
  define("GeometryNode", "GeometryNodeGreasePencilStrokeSoftness");
  define("GeometryNode", "GeometryNodeGreasePencilStrokeVisibility");
  define("GeometryNode", "GeometryNodeGreasePencilToCurves");
  define("GeometryNode", "GeometryNodeGridAdvect");
  define("GeometryNode", "GeometryNodeGridCurl");
  define("GeometryNode", "GeometryNodeGridDeactivateVoxels");
  define("GeometryNode", "GeometryNodeGridDilateAndErode");
  define("GeometryNode", "GeometryNodeGridDivergence");
  define("GeometryNode", "GeometryNodeGridGradient");
  define("GeometryNode", "GeometryNodeGridInfo");
  define("GeometryNode", "GeometryNodeGridLaplacian");
  define("GeometryNode", "GeometryNodeGridMean");
  define("GeometryNode", "GeometryNodeGridMedian");
  define("GeometryNode", "GeometryNodeGridPrune");
  define("GeometryNode", "GeometryNodeGridClip");
  define("GeometryNode", "GeometryNodeGridSolvePoisson");
  define("GeometryNode", "GeometryNodeGridToMesh");
  define("GeometryNode", "GeometryNodeGridToPoints");
  define("GeometryNode", "GeometryNodeGridTopologyBoolean");
  define("GeometryNode", "GeometryNodeGridVoxelize");
  define("GeometryNode", "GeometryNodeImageInfo");
  define("GeometryNode", "GeometryNodeImageTexture", def_geo_image_texture);
  define("GeometryNode", "GeometryNodeImportCSV");
  define("GeometryNode", "GeometryNodeImportOBJ");
  define("GeometryNode", "GeometryNodeImportPLY");
  define("GeometryNode", "GeometryNodeImportSPZ");
  define("GeometryNode", "GeometryNodeImportSTL");
  define("GeometryNode", "GeometryNodeImportText");
  define("GeometryNode", "GeometryNodeImportVDB");
  define("GeometryNode", "GeometryNodeIndexOfNearest");
  define("GeometryNode", "GeometryNodeCombineList", def_geo_combine_list);
  define("GeometryNode", "GeometryNodeIndexSwitch", def_geo_index_switch);
  define("GeometryNode", "GeometryNodeInputActiveCamera");
  define("GeometryNode", "GeometryNodeInputCollection", def_geo_input_collection);
  define("GeometryNode", "GeometryNodeInputCurveHandlePositions");
  define("GeometryNode", "GeometryNodeInputCurveTilt");
  define("GeometryNode", "GeometryNodeInputEdgeSmooth");
  define("GeometryNode", "GeometryNodeInputFont", def_geo_input_font);
  define("GeometryNode", "GeometryNodeInputID");
  define("GeometryNode", "GeometryNodeInputImage", def_geo_image);
  define("GeometryNode", "GeometryNodeInputIndex");
  define("GeometryNode", "GeometryNodeInputInstanceBounds");
  define("GeometryNode", "GeometryNodeInputInstanceReference");
  define("GeometryNode", "GeometryNodeInputInstanceRotation");
  define("GeometryNode", "GeometryNodeInputInstanceScale");
  define("GeometryNode", "GeometryNodeInputMaterial", def_geo_input_material);
  define("GeometryNode", "GeometryNodeInputMaterialIndex");
  define("GeometryNode", "GeometryNodeInputMeshEdgeAngle");
  define("GeometryNode", "GeometryNodeInputMeshEdgeNeighbors");
  define("GeometryNode", "GeometryNodeInputMeshEdgeVertices");
  define("GeometryNode", "GeometryNodeInputMeshFaceArea");
  define("GeometryNode", "GeometryNodeInputMeshFaceIsPlanar");
  define("GeometryNode", "GeometryNodeInputMeshFaceNeighbors");
  define("GeometryNode", "GeometryNodeInputMeshIsland");
  define("GeometryNode", "GeometryNodeInputMeshVertexNeighbors");
  define("GeometryNode", "GeometryNodeInputNamedAttribute");
  define("GeometryNode", "GeometryNodeInputNamedLayerSelection");
  define("GeometryNode", "GeometryNodeInputNormal", def_geo_input_normal);
  define("GeometryNode", "GeometryNodeInputObject", def_geo_input_object);
  define("GeometryNode", "GeometryNodeInputPosition");
  define("GeometryNode", "GeometryNodeInputRadius");
  define("GeometryNode", "GeometryNodeInputSceneTime");
  define("GeometryNode", "GeometryNodeInputShadeSmooth");
  define("GeometryNode", "GeometryNodeInputShortestEdgePaths");
  define("GeometryNode", "GeometryNodeInputSound", def_geo_input_sound);
  define("GeometryNode", "GeometryNodeInputSplineCyclic");
  define("GeometryNode", "GeometryNodeInputSplineResolution");
  define("GeometryNode", "GeometryNodeInputTangent");
  define("GeometryNode", "GeometryNodeInputVoxelIndex");
  define("GeometryNode", "GeometryNodeInstanceOnPoints");
  define("GeometryNode", "GeometryNodeInstancesToPoints");
  define("GeometryNode", "GeometryNodeInstanceTransform");
  define("GeometryNode", "GeometryNodeInterpolateCurves");
  define("GeometryNode", "GeometryNodeIsViewport");
  define("GeometryNode", "GeometryNodeJoinGeometry");
  define("GeometryNode", "GeometryNodeListGetItem");
  define("GeometryNode", "GeometryNodeListLength");
  define("GeometryNode", "GeometryNodeGeometryMaterials");
  define("GeometryNode", "GeometryNodeMaterialSelection");
  define("GeometryNode", "GeometryNodeMenuSwitch", def_geo_menu_switch);
  define("GeometryNode", "GeometryNodeMergeByDistance");
  define("GeometryNode", "GeometryNodeMergeLayers", def_geo_merge_layers);
  define("GeometryNode", "GeometryNodeMergePoints");
  define("GeometryNode", "GeometryNodeMeshBevel");
  define("GeometryNode", "GeometryNodeMeshBoolean");
  define("GeometryNode", "GeometryNodeMeshCircle");
  define("GeometryNode", "GeometryNodeMeshCone");
  define("GeometryNode", "GeometryNodeMeshCube");
  define("GeometryNode", "GeometryNodeMeshCylinder");
  define("GeometryNode", "GeometryNodeMeshFaceSetBoundaries");
  define("GeometryNode", "GeometryNodeMeshGrid");
  define("GeometryNode", "GeometryNodeMeshIcoSphere");
  define("GeometryNode", "GeometryNodeMeshLine");
  define("GeometryNode", "GeometryNodeMeshToCurve");
  define("GeometryNode", "GeometryNodeMeshToDensityGrid");
  define("GeometryNode", "GeometryNodeMeshToPoints");
  define("GeometryNode", "GeometryNodeMeshToSDFGrid");
  define("GeometryNode", "GeometryNodeMeshToVolume");
  define("GeometryNode", "GeometryNodeMeshUVSphere");
  define("GeometryNode", "GeometryNodeNURBSOrder");
  define("GeometryNode", "GeometryNodeNURBSWeight");
  define("GeometryNode", "GeometryNodeObjectInfo");
  define("GeometryNode", "GeometryNodeOffsetCornerInFace");
  define("GeometryNode", "GeometryNodeOffsetPointInCurve");
  define("GeometryNode", "GeometryNodePoints");
  define("GeometryNode", "GeometryNodePointsOfCurve");
  define("GeometryNode", "GeometryNodePointsSetType");
  define("GeometryNode", "GeometryNodePointsToCurves");
  define("GeometryNode", "GeometryNodePointsToSDFGrid");
  define("GeometryNode", "GeometryNodePointsToVertices");
  define("GeometryNode", "GeometryNodePointsToVolume");
  define("GeometryNode", "GeometryNodeProximity");
  define("GeometryNode", "GeometryNodeRasterizePoints", def_geo_rasterize_points);
  define("GeometryNode", "GeometryNodeRaycast");
  define("GeometryNode", "GeometryNodeRealizeInstances");
  define("GeometryNode", "GeometryNodeRemoveAttribute");
  define("GeometryNode", "GeometryNodeRenameAttribute");
  define("GeometryNode", "GeometryNodeRepeatInput", def_geo_repeat_input);
  define("GeometryNode", "GeometryNodeRepeatOutput", def_geo_repeat_output);
  define("GeometryNode", "GeometryNodeReplaceMaterial");
  define("GeometryNode", "GeometryNodeResampleCurve");
  define("GeometryNode", "GeometryNodeReverseCurve");
  define("GeometryNode", "GeometryNodeRotateInstances");
  define("GeometryNode", "GeometryNodeSampleCurve", def_geo_curve_sample);
  define("GeometryNode", "GeometryNodeSampleGrid");
  define("GeometryNode", "GeometryNodeSampleGridIndex");
  define("GeometryNode", "GeometryNodeSampleIndex", def_geo_sample_index);
  define("GeometryNode", "GeometryNodeSampleNearest");
  define("GeometryNode", "GeometryNodeSampleNearestSurface");
  define("GeometryNode", "GeometryNodeSampleSoundFrequencies");
  define("GeometryNode", "GeometryNodeSampleUVSurface");
  define("GeometryNode", "GeometryNodeScaleElements");
  define("GeometryNode", "GeometryNodeScaleInstances");
  define("GeometryNode", "GeometryNodeSDFGridBoolean");
  define("GeometryNode", "GeometryNodeSDFGridFillet");
  define("GeometryNode", "GeometryNodeSDFGridLaplacian");
  define("GeometryNode", "GeometryNodeSDFGridMean");
  define("GeometryNode", "GeometryNodeSDFGridMeanCurvature");
  define("GeometryNode", "GeometryNodeSDFGridMedian");
  define("GeometryNode", "GeometryNodeSDFGridOffset");
  define("GeometryNode", "GeometryNodeSelfObject");
  define("GeometryNode", "GeometryNodeSeparateComponents");
  define("GeometryNode", "GeometryNodeSeparateGeometry");
  define("GeometryNode", "GeometryNodeSetCurveHandlePositions");
  define("GeometryNode", "GeometryNodeSetCurveNormal");
  define("GeometryNode", "GeometryNodeSetCurveRadius");
  define("GeometryNode", "GeometryNodeSetCurveTilt");
  define("GeometryNode", "GeometryNodeSetGeometryBundle");
  define("GeometryNode", "GeometryNodeSetGeometryName");
  define("GeometryNode", "GeometryNodeSetGreasePencilColor", def_geo_set_grease_pencil_color);
  define("GeometryNode", "GeometryNodeSetGreasePencilDepth", def_geo_set_grease_pencil_depth);
  define("GeometryNode", "GeometryNodeSetGreasePencilSoftness");
  define("GeometryNode", "GeometryNodeSetGridBackground");
  define("GeometryNode", "GeometryNodeSetGridTransform");
  define("GeometryNode", "GeometryNodeSetID");
  define("GeometryNode", "GeometryNodeSetInstanceTransform");
  define("GeometryNode", "GeometryNodeSetMaterial");
  define("GeometryNode", "GeometryNodeSetMaterialIndex");
  define("GeometryNode", "GeometryNodeSetMeshNormal");
  define("GeometryNode", "GeometryNodeSetNURBSOrder");
  define("GeometryNode", "GeometryNodeSetNURBSWeight");
  define("GeometryNode", "GeometryNodeSetPointRadius");
  define("GeometryNode", "GeometryNodeSetPosition");
  define("GeometryNode", "GeometryNodeSetShadeSmooth");
  define("GeometryNode", "GeometryNodeSetSplineCyclic");
  define("GeometryNode", "GeometryNodeSetSplineResolution");
  define("GeometryNode", "GeometryNodeSimulationInput", def_geo_simulation_input);
  define("GeometryNode", "GeometryNodeSimulationOutput", def_geo_simulation_output);
  define("GeometryNode", "GeometryNodeSortElements");
  define("GeometryNode", "GeometryNodeSortList");
  define("GeometryNode", "GeometryNodeSoundInfo");
  define("GeometryNode", "GeometryNodeSplineLength");
  define("GeometryNode", "GeometryNodeSplineParameter");
  define("GeometryNode", "GeometryNodeSplitEdges");
  define("GeometryNode", "GeometryNodeSplitToInstances");
  define("GeometryNode", "GeometryNodeStoreNamedAttribute");
  define("GeometryNode", "GeometryNodeStoreNamedGrid");
  define("GeometryNode", "GeometryNodeStringJoin");
  define("GeometryNode", "GeometryNodeStringToCurves");
  define("GeometryNode", "GeometryNodeSubdivideCurve");
  define("GeometryNode", "GeometryNodeSubdivideMesh");
  define("GeometryNode", "GeometryNodeSubdivisionSurface");
  define("GeometryNode", "GeometryNodeSwitch");
  define("GeometryNode", "GeometryNodeTagFilter");
  define("GeometryNode", "GeometryNodeTool3DCursor");
  define("GeometryNode", "GeometryNodeToolActiveElement");
  define("GeometryNode", "GeometryNodeToolFaceSet");
  define("GeometryNode", "GeometryNodeToolMousePosition");
  define("GeometryNode", "GeometryNodeToolSelection");
  define("GeometryNode", "GeometryNodeToolSetFaceSet");
  define("GeometryNode", "GeometryNodeToolSetSelection");
  define("GeometryNode", "GeometryNodeTransform");
  define("GeometryNode", "GeometryNodeTranslateInstances");
  define("GeometryNode", "GeometryNodeTransferAttributes");
  define("GeometryNode", "GeometryNodeTriangulate");
  define("GeometryNode", "GeometryNodeTrimCurve");
  define("GeometryNode", "GeometryNodeUVPackIslands");
  define("GeometryNode", "GeometryNodeUVTangent");
  define("GeometryNode", "GeometryNodeUVUnwrap");
  define("GeometryNode", "GeometryNodeVertexOfCorner");
  define("GeometryNode", "GeometryNodeViewer", rna_def_geo_viewer);
  define("GeometryNode", "GeometryNodeViewportTransform");
  define("GeometryNode", "GeometryNodeVolumeCube");
  define("GeometryNode", "GeometryNodeVolumeToMesh");
  define("GeometryNode", "GeometryNodeWarning");
  define("GeometryNode", "GeometryNodeXPBDSolver");
  define("GeometryNode", "GeometryNodeGroup", def_group);

  /* clang-format on */
}

}  // namespace blender

#endif
