/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLT_translation.hh"

#include "BKE_node.hh"

#include "RNA_builder.hh"
#include "RNA_enum_types.hh"

#include "UI_interface_c.hh"

#include "rna_internal.hh"
#include "rna_nodetree_common.hh"

namespace blender {

const EnumPropertyItem rna_enum_node_float_to_int_items[] = {
    {FN_NODE_FLOAT_TO_INT_ROUND,
     "ROUND",
     0,
     "Round",
     "Round the float up or down to the nearest integer"},
    {FN_NODE_FLOAT_TO_INT_FLOOR,
     "FLOOR",
     0,
     "Floor",
     "Round the float down to the next smallest integer"},
    {FN_NODE_FLOAT_TO_INT_CEIL,
     "CEILING",
     0,
     "Ceiling",
     "Round the float up to the next largest integer"},
    {FN_NODE_FLOAT_TO_INT_TRUNCATE,
     "TRUNCATE",
     0,
     "Truncate",
     "Round the float to the closest integer in the direction of zero (floor if positive; ceiling "
     "if negative)"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "NOD_fn_format_string.hh"

namespace blender {

using nodes::FormatStringItemsAccessor;

static bool random_value_type_supported(const EnumPropertyItem *item)
{
  return ELEM(item->value, CD_PROP_FLOAT, CD_PROP_FLOAT3, CD_PROP_BOOL, CD_PROP_INT32);
}

static const EnumPropertyItem *rna_FunctionNodeRandomValue_type_itemf(bContext * /*C*/,
                                                                      PointerRNA * /*ptr*/,
                                                                      PropertyRNA * /*prop*/,
                                                                      bool *r_free)
{
  *r_free = true;
  return itemf_function_check(rna_enum_attribute_type_items, random_value_type_supported);
}

static void rna_NodeInputVector_vector_get(PointerRNA *ptr, float *values)
{
  const bNode &node = *ptr->data_as<bNode>();
  const auto &storage = *static_cast<NodeInputVector *>(node.storage);
  memcpy(values, storage.vector, sizeof(float) * storage.dimensions);
}

static void rna_NodeInputVector_vector_set(PointerRNA *ptr, const float *values)
{
  bNode &node = *ptr->data_as<bNode>();
  auto &storage = *static_cast<NodeInputVector *>(node.storage);
  memcpy(storage.vector, values, sizeof(float) * storage.dimensions);
}

static int rna_NodeInputVector_vector_get_array_length(const PointerRNA *ptr,
                                                       int length[RNA_MAX_ARRAY_DIMENSION])
{
  const bNode &node = *ptr->data_as<bNode>();
  const auto &storage = *static_cast<NodeInputVector *>(node.storage);
  length[0] = storage.dimensions;
  return storage.dimensions;
}

static void rna_NodeInputIntVector_vector_get(PointerRNA *ptr, int *values)
{
  const bNode &node = *ptr->data_as<bNode>();
  const auto &storage = *static_cast<NodeInputIntVector *>(node.storage);
  memcpy(values, storage.vector, sizeof(int) * storage.dimensions);
}

static void rna_NodeInputIntVector_vector_set(PointerRNA *ptr, const int *values)
{
  bNode &node = *ptr->data_as<bNode>();
  auto &storage = *static_cast<NodeInputIntVector *>(node.storage);
  memcpy(storage.vector, values, sizeof(int) * storage.dimensions);
}

static int rna_NodeInputIntVector_vector_get_array_length(const PointerRNA *ptr,
                                                          int length[RNA_MAX_ARRAY_DIMENSION])
{
  const bNode &node = *ptr->data_as<bNode>();
  const auto &storage = *static_cast<NodeInputIntVector *>(node.storage);
  length[0] = storage.dimensions;
  return storage.dimensions;
}

const EnumPropertyItem *rna_NodeInputMenu_menu_itemf(bContext * /*C*/,
                                                     PointerRNA *ptr,
                                                     PropertyRNA *prop,
                                                     bool *r_free)
{
  const bNode *node = static_cast<bNode *>(ptr->data);
  const bNodeSocket *socket = node->outputs.first();
  if (!socket) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }
  const bNodeSocketValueMenu *data = static_cast<bNodeSocketValueMenu *>(socket->default_value);
  if (!data->enum_items) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }
  const char *socket_translation_context = bke::node_socket_translation_context(*socket);
  rna::PropertyBuilder(prop).translation_context(socket_translation_context);
  return RNA_node_enum_definition_itemf(*data->enum_items, r_free);
}

}  // namespace blender

#else

namespace blender {

static void def_float_to_int(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("rounding_mode")
      .sdna("custom1")
      .items(rna_enum_node_float_to_int_items)
      .label("Rounding Mode")
      .description("Method used to convert the float to an integer")
      .translation_context(BLT_I18NCONTEXT_ID_NODETREE)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_color(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputColor", "storage");

  srna.add_float_array("value", 4, PROP_COLOR)
      .sdna("color")
      .label("Color")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_bool(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputBool", "storage");

  srna.add_bool("boolean")
      .sdna("boolean", 1)
      .label("Boolean")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_int(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputInt", "storage");

  srna.add_int("integer")
      .sdna("integer")
      .label("Integer")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_menu(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputMenu", "storage");

  srna.add_enum("value")
      .items(rna_enum_dummy_NULL_items)
      .funcs(nullptr, nullptr, "rna_NodeInputMenu_menu_itemf")
      .label("Menu")
      .description("Value of the output socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update")
      .animatable(false);
}

static void def_fn_input_rotation(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputRotation", "storage");

  srna.add_float_array("rotation_euler", 3, PROP_EULER)
      .sdna("rotation_euler")
      .label("Rotation")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_vector(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputVector", "storage");

  srna.add_float_array("vector", 4, PROP_XYZ)
      /* Note: Must be called before function definitions below, so that `arraydimension` is set.
       */
      .funcs("rna_NodeInputVector_vector_get", "rna_NodeInputVector_vector_set")
      .dynamic("rna_NodeInputVector_vector_get_array_length")
      .label("Vector")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("vector_dimensions")
      .sdna("dimensions")
      .range(2, 4)
      .animatable(false)
      .label("Dimensions")
      .description("Dimensions of the vector socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_int_vector(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputIntVector", "storage");

  srna.add_int_array("vector", 3)
      /* Note: Must be called before function definitions below, so that `arraydimension` is set.
       */
      .funcs("rna_NodeInputIntVector_vector_get", "rna_NodeInputIntVector_vector_set")
      .dynamic("rna_NodeInputIntVector_vector_get_array_length")
      .label("Vector")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("vector_dimensions")
      .sdna("dimensions")
      .range(2, 3)
      .animatable(false)
      .label("Dimensions")
      .description("Dimensions of the vector socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_fn_input_string(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeInputString", "storage");

  srna.add_string("string").label("String").textedit_update().update(NC_NODE | NA_EDITED,
                                                                     "rna_Node_update");

  srna.add_pointer("textbox_state").never_null().struct_type("TextboxState").sdna("textbox_state");
}

static void def_fn_random_value(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeRandomValue", "storage");

  srna.add_enum("data_type")
      .sdna("data_type")
      .items(rna_enum_attribute_type_items)
      .funcs(nullptr, nullptr, "rna_FunctionNodeRandomValue_type_itemf")
      .default_value(CD_PROP_FLOAT)
      .label("Data Type")
      .description("Type of data stored in attribute")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void rna_def_fn_format_string_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeFunctionFormatStringItem");
  srna.label("Format String Item");

  rna_def_node_item_array_socket_item_common(srna, "FormatStringItemsAccessor", true);
}

static void rna_def_fn_format_string_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeFunctionFormatStringItems");
  srna.sdna("bNode").label("Items").description("Collection of format string items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeFunctionFormatStringItem", "FormatStringItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeFunctionFormatStringItem", "FormatStringItemsAccessor");
}

static void def_fn_format_string(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_fn_format_string_item(brna);
  rna_def_fn_format_string_items(brna);

  srna.sdna_from("NodeFunctionFormatString", "storage");

  srna.add_collection("format_items")
      .sdna("items", "items_num")
      .struct_type("NodeFunctionFormatStringItem")
      .label("Items")
      .srna("NodeFunctionFormatStringItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);
}

static void def_fn_rotate_euler(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem type_items[] = {
      {FN_NODE_ROTATE_EULER_TYPE_AXIS_ANGLE,
       "AXIS_ANGLE",
       ICON_NONE,
       "Axis Angle",
       "Rotate around an axis by an angle"},
      {FN_NODE_ROTATE_EULER_TYPE_EULER,
       "EULER",
       ICON_NONE,
       "Euler",
       "Rotate around the X, Y, and Z axes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem space_items[] = {
      {FN_NODE_ROTATE_EULER_SPACE_OBJECT,
       "OBJECT",
       ICON_NONE,
       "Object",
       "Rotate the input rotation in the local space of the object"},
      {FN_NODE_ROTATE_EULER_SPACE_LOCAL,
       "LOCAL",
       ICON_NONE,
       "Local",
       "Rotate the input rotation in its local space"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("rotation_type")
      .sdna("custom1")
      .items(type_items)
      .label("Type")
      .description("Method used to describe the rotation")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum("space")
      .sdna("custom2")
      .items(space_items)
      .label("Space")
      .description("Base orientation for rotation")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void RNA_def_nodes_function(BlenderRNA *brna)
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

  define("FunctionNode", "FunctionNodeAlignEulerToVector");
  define("FunctionNode", "FunctionNodeAlignRotationToVector");
  define("FunctionNode", "FunctionNodeAxesToRotation");
  define("FunctionNode", "FunctionNodeAxisAngleToRotation");
  define("FunctionNode", "FunctionNodeBitMath");
  define("FunctionNode", "FunctionNodeBooleanMath");
  define("FunctionNode", "FunctionNodeCombineColor");
  define("FunctionNode", "FunctionNodeCombineMatrix");
  define("FunctionNode", "FunctionNodeCombineTransform");
  define("FunctionNode", "FunctionNodeCompare");
  define("FunctionNode", "FunctionNodeEulerToRotation");
  define("FunctionNode", "FunctionNodeFindInString");
  define("FunctionNode", "FunctionNodeFloatToInt", def_float_to_int);
  define("FunctionNode", "FunctionNodeFormatString", def_fn_format_string);
  define("FunctionNode", "FunctionNodeGetVectorComponent");
  define("FunctionNode", "FunctionNodeHashValue");
  define("FunctionNode", "FunctionNodeInputBool", def_fn_input_bool);
  define("FunctionNode", "FunctionNodeInputColor", def_fn_input_color);
  define("FunctionNode", "FunctionNodeInputInt", def_fn_input_int);
  define("FunctionNode", "FunctionNodeInputIntVector", def_fn_input_int_vector);
  define("FunctionNode", "FunctionNodeInputMenu", def_fn_input_menu);
  define("FunctionNode", "FunctionNodeInputRotation", def_fn_input_rotation);
  define("FunctionNode", "FunctionNodeInputSpecialCharacters");
  define("FunctionNode", "FunctionNodeInputString", def_fn_input_string);
  define("FunctionNode", "FunctionNodeInputVector", def_fn_input_vector);
  define("FunctionNode", "FunctionNodeIntegerMath");
  define("FunctionNode", "FunctionNodeInvertMatrix");
  define("FunctionNode", "FunctionNodeInvertRotation");
  define("FunctionNode", "FunctionNodeMatchString");
  define("FunctionNode", "FunctionNodeMatrixDeterminant");
  define("FunctionNode", "FunctionNodeMatrixMultiply");
  define("FunctionNode", "FunctionNodeMatrixSVD");
  define("FunctionNode", "FunctionNodeProjectPoint");
  define("FunctionNode", "FunctionNodeQuaternionToRotation");
  define("FunctionNode", "FunctionNodeRandomValue", def_fn_random_value);
  define("FunctionNode", "FunctionNodeReplaceString");
  define("FunctionNode", "FunctionNodeReverseString");
  define("FunctionNode", "FunctionNodeRotateEuler", def_fn_rotate_euler);
  define("FunctionNode", "FunctionNodeRotateRotation");
  define("FunctionNode", "FunctionNodeRotateVector");
  define("FunctionNode", "FunctionNodeRotationToAxisAngle");
  define("FunctionNode", "FunctionNodeRotationToEuler");
  define("FunctionNode", "FunctionNodeRotationToQuaternion");
  define("FunctionNode", "FunctionNodeSeparateColor");
  define("FunctionNode", "FunctionNodeSeparateMatrix");
  define("FunctionNode", "FunctionNodeSeparateTransform");
  define("FunctionNode", "FunctionNodeSetStringCase");
  define("FunctionNode", "FunctionNodeSliceString");
  define("FunctionNode", "FunctionNodeSplitString");
  define("FunctionNode", "FunctionNodeStringLength");
  define("FunctionNode", "FunctionNodeStringToValue");
  define("FunctionNode", "FunctionNodeTransformDirection");
  define("FunctionNode", "FunctionNodeTransformPoint");
  define("FunctionNode", "FunctionNodeTransposeMatrix");
  define("FunctionNode", "FunctionNodeTrimString");
  define("FunctionNode", "FunctionNodeValueToString");

  /* clang-format on */
}

}  // namespace blender

#endif
