/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLI_linear_allocator.hh"

#include "BLT_translation.hh"

#include "BKE_animsys.hh"
#include "BKE_global.hh"
#include "BKE_lib_id.hh"
#include "BKE_node.hh"
#include "BKE_node_legacy_types.hh"

#include "IMB_colormanagement.hh"

#include "NOD_common.hh"

#include "RNA_enum_types.hh"
#include "RNA_path.hh"

#include "UI_interface_c.hh"

#include "rna_internal.hh"
#include "rna_nodetree_common.hh"

namespace blender {

static const EnumPropertyItem rna_enum_node_socket_in_out_items_data[] = {
    {SOCK_IN, "IN", 0, "Input", ""}, {SOCK_OUT, "OUT", 0, "Output", ""}};

const Span<EnumPropertyItem> rna_enum_node_socket_in_out_items =
    rna_enum_node_socket_in_out_items_data;

static const EnumPropertyItem rna_enum_node_socket_data_type_items_data[] = {
    {SOCK_FLOAT, "FLOAT", ICON_NODE_SOCKET_FLOAT, "Float", ""},
    {SOCK_INT, "INT", ICON_NODE_SOCKET_INT, "Integer", ""},
    {SOCK_BOOLEAN, "BOOLEAN", ICON_NODE_SOCKET_BOOLEAN, "Boolean", ""},
    {SOCK_VECTOR, "VECTOR", ICON_NODE_SOCKET_VECTOR, "Vector", ""},
    {SOCK_RGBA, "RGBA", ICON_NODE_SOCKET_RGBA, "Color", ""},
    {SOCK_ROTATION, "ROTATION", ICON_NODE_SOCKET_ROTATION, "Rotation", ""},
    {SOCK_MATRIX, "MATRIX", ICON_NODE_SOCKET_MATRIX, "Matrix", ""},
    {SOCK_STRING, "STRING", ICON_NODE_SOCKET_STRING, "String", ""},
    {SOCK_MENU, "MENU", ICON_NODE_SOCKET_MENU, "Menu", ""},
    {SOCK_SHADER, "SHADER", ICON_NODE_SOCKET_SHADER, "Shader", ""},
    {SOCK_OBJECT, "OBJECT", ICON_NODE_SOCKET_OBJECT, "Object", ""},
    {SOCK_IMAGE, "IMAGE", ICON_NODE_SOCKET_IMAGE, "Image", ""},
    {SOCK_GEOMETRY, "GEOMETRY", ICON_NODE_SOCKET_GEOMETRY, "Geometry", ""},
    {SOCK_COLLECTION, "COLLECTION", ICON_NODE_SOCKET_COLLECTION, "Collection", ""},
    {SOCK_TEXTURE, "TEXTURE", ICON_NODE_SOCKET_TEXTURE, "Texture", ""},
    {SOCK_MATERIAL, "MATERIAL", ICON_NODE_SOCKET_MATERIAL, "Material", ""},
    {SOCK_BUNDLE, "BUNDLE", ICON_NODE_SOCKET_BUNDLE, "Bundle", ""},
    {SOCK_CLOSURE, "CLOSURE", ICON_NODE_SOCKET_CLOSURE, "Closure", ""},
    {SOCK_FONT, "FONT", ICON_NODE_SOCKET_FONT, "Font", ""},
    {SOCK_SCENE, "SCENE", ICON_NODE_SOCKET_SCENE, "Scene", ""},
    {SOCK_TEXT_ID, "TEXT", ICON_NODE_SOCKET_TEXT, "Text", ""},
    {SOCK_MASK, "MASK", ICON_NODE_SOCKET_MASK, "Mask", ""},
    {SOCK_SOUND, "SOUND", ICON_NODE_SOCKET_SOUND, "Sound", ""},
    {SOCK_INT_VECTOR, "INT_VECTOR", ICON_NODE_SOCKET_INT_VECTOR, "Integer Vector", ""},
    {SOCK_DYNAMIC, "DYNAMIC", ICON_NODE_SOCKET_DYNAMIC, "Dynamic", ""},
};

const Span<EnumPropertyItem> rna_enum_node_socket_data_type_items =
    rna_enum_node_socket_data_type_items_data;

const EnumPropertyItem rna_enum_node_color_tag_items[] = {
    {int(bke::NodeColorTag::None),
     "NONE",
     0,
     "None",
     "Default color tag for new nodes and node groups"},
    {int(bke::NodeColorTag::Attribute), "ATTRIBUTE", 0, "Attribute", ""},
    {int(bke::NodeColorTag::Color), "COLOR", 0, "Color", ""},
    {int(bke::NodeColorTag::Converter), "CONVERTER", 0, "Converter", ""},
    {int(bke::NodeColorTag::Distort), "DISTORT", 0, "Distort", ""},
    {int(bke::NodeColorTag::Filter), "FILTER", 0, "Filter", ""},
    {int(bke::NodeColorTag::Geometry), "GEOMETRY", 0, "Geometry", ""},
    {int(bke::NodeColorTag::Input), "INPUT", 0, "Input", ""},
    {int(bke::NodeColorTag::Matte), "MATTE", 0, "Matte", ""},
    {int(bke::NodeColorTag::Output), "OUTPUT", 0, "Output", ""},
    {int(bke::NodeColorTag::Script), "SCRIPT", 0, "Script", ""},
    {int(bke::NodeColorTag::Shader), "SHADER", 0, "Shader", ""},
    {int(bke::NodeColorTag::Texture), "TEXTURE", 0, "Texture", ""},
    {int(bke::NodeColorTag::Vector), "VECTOR", 0, "Vector", ""},
    {int(bke::NodeColorTag::Pattern), "PATTERN", 0, "Pattern", ""},
    {int(bke::NodeColorTag::Interface), "INTERFACE", 0, "Interface", ""},
    {int(bke::NodeColorTag::Group), "GROUP", 0, "Group", ""},
};

static const EnumPropertyItem rna_enum_node_math_items_data[] = {
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Functions"), nullptr),
    {NODE_MATH_ADD, "ADD", 0, "Add", "A + B"},
    {NODE_MATH_SUBTRACT, "SUBTRACT", 0, "Subtract", "A - B"},
    {NODE_MATH_MULTIPLY, "MULTIPLY", 0, "Multiply", "A * B"},
    {NODE_MATH_DIVIDE, "DIVIDE", 0, "Divide", "A / B"},
    {NODE_MATH_MULTIPLY_ADD, "MULTIPLY_ADD", 0, "Multiply Add", "A * B + C"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_MATH_POWER, "POWER", 0, "Power", "A power B"},
    {NODE_MATH_LOGARITHM, "LOGARITHM", 0, "Logarithm", "Logarithm A base B"},
    {NODE_MATH_SQRT, "SQRT", 0, "Square Root", "Square root of A"},
    {NODE_MATH_INV_SQRT, "INVERSE_SQRT", 0, "Inverse Square Root", "1 / Square root of A"},
    {NODE_MATH_ABSOLUTE, "ABSOLUTE", 0, "Absolute", "Magnitude of A"},
    {NODE_MATH_EXPONENT, "EXPONENT", 0, "Exponent", "exp(A)"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Comparison"), nullptr),
    {NODE_MATH_MINIMUM, "MINIMUM", 0, "Minimum", "The minimum from A and B"},
    {NODE_MATH_MAXIMUM, "MAXIMUM", 0, "Maximum", "The maximum from A and B"},
    {NODE_MATH_LESS_THAN, "LESS_THAN", 0, "Less Than", "1 if A < B else 0"},
    {NODE_MATH_GREATER_THAN, "GREATER_THAN", 0, "Greater Than", "1 if A > B else 0"},
    {NODE_MATH_SIGN, "SIGN", 0, "Sign", "Returns the sign of A"},
    {NODE_MATH_COMPARE, "COMPARE", 0, "Compare", "1 if (A == B) within tolerance C else 0"},
    {NODE_MATH_SMOOTH_MIN,
     "SMOOTH_MIN",
     0,
     "Smooth Minimum",
     "The minimum from A and B with smoothing C"},
    {NODE_MATH_SMOOTH_MAX,
     "SMOOTH_MAX",
     0,
     "Smooth Maximum",
     "The maximum from A and B with smoothing C"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Rounding"), nullptr),
    {NODE_MATH_ROUND,
     "ROUND",
     0,
     "Round",
     "Round A to the nearest integer. Round upward if the fraction part is 0.5"},
    {NODE_MATH_FLOOR, "FLOOR", 0, "Floor", "The largest integer smaller than or equal A"},
    {NODE_MATH_CEIL, "CEIL", 0, "Ceil", "The smallest integer greater than or equal A"},
    {NODE_MATH_TRUNC, "TRUNC", 0, "Truncate", "The integer part of A, removing fractional digits"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_MATH_FRACTION, "FRACT", 0, "Fraction", "The fraction part of A"},
    {NODE_MATH_MODULO,
     "MODULO",
     0,
     "Truncated Modulo",
     "The remainder of truncated division using fmod(A,B)"},
    {NODE_MATH_FLOORED_MODULO,
     "FLOORED_MODULO",
     0,
     "Floored Modulo",
     "The remainder of floored division"},
    {NODE_MATH_WRAP, "WRAP", 0, "Wrap", "Wrap value to range, wrap(A,B)"},
    {NODE_MATH_SNAP, "SNAP", 0, "Snap", "Snap to increment, snap(A,B)"},
    {NODE_MATH_PINGPONG,
     "PINGPONG",
     0,
     "Ping-Pong",
     "Wraps a value and reverses every other cycle (A,B)"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Trigonometric"), nullptr),
    {NODE_MATH_SINE, "SINE", 0, "Sine", "sin(A)"},
    {NODE_MATH_COSINE, "COSINE", 0, "Cosine", "cos(A)"},
    {NODE_MATH_TANGENT, "TANGENT", 0, "Tangent", "tan(A)"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_MATH_ARCSINE, "ARCSINE", 0, "Arcsine", "arcsin(A)"},
    {NODE_MATH_ARCCOSINE, "ARCCOSINE", 0, "Arccosine", "arccos(A)"},
    {NODE_MATH_ARCTANGENT, "ARCTANGENT", 0, "Arctangent", "arctan(A)"},
    {NODE_MATH_ARCTAN2, "ARCTAN2", 0, "Arctan2", "The signed angle arctan(A / B)"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_MATH_SINH, "SINH", 0, "Hyperbolic Sine", "sinh(A)"},
    {NODE_MATH_COSH, "COSH", 0, "Hyperbolic Cosine", "cosh(A)"},
    {NODE_MATH_TANH, "TANH", 0, "Hyperbolic Tangent", "tanh(A)"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Conversion"), nullptr),
    {NODE_MATH_RADIANS, "RADIANS", 0, "To Radians", "Convert from degrees to radians"},
    {NODE_MATH_DEGREES, "DEGREES", 0, "To Degrees", "Convert from radians to degrees"},
};

const Span<EnumPropertyItem> rna_enum_node_math_items = rna_enum_node_math_items_data;

static const EnumPropertyItem rna_enum_node_boolean_math_items_data[] = {
    {NODE_BOOLEAN_MATH_AND, "AND", 0, "And", "True when both inputs are true"},
    {NODE_BOOLEAN_MATH_OR, "OR", 0, "Or", "True when at least one input is true"},
    {NODE_BOOLEAN_MATH_NOT, "NOT", 0, "Not", "Opposite of the input"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_BOOLEAN_MATH_NAND, "NAND", 0, "Not And", "True when at least one input is false"},
    {NODE_BOOLEAN_MATH_NOR, "NOR", 0, "Nor", "True when both inputs are false"},
    {NODE_BOOLEAN_MATH_XNOR,
     "XNOR",
     0,
     "Equal",
     "True when both inputs are equal (exclusive nor)"},
    {NODE_BOOLEAN_MATH_XOR,
     "XOR",
     0,
     "Not Equal",
     "True when both inputs are different (exclusive or)"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_BOOLEAN_MATH_IMPLY,
     "IMPLY",
     0,
     "Imply",
     "True unless the first input is true and the second is false"},
    {NODE_BOOLEAN_MATH_NIMPLY,
     "NIMPLY",
     0,
     "Subtract",
     "True when the first input is true and the second is false (not imply)"},
};

const Span<EnumPropertyItem> rna_enum_node_boolean_math_items =
    rna_enum_node_boolean_math_items_data;

static const EnumPropertyItem rna_enum_node_integer_math_items_data[] = {
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Functions"), nullptr),
    {NODE_INTEGER_MATH_ADD, "ADD", 0, "Add", "A + B"},
    {NODE_INTEGER_MATH_SUBTRACT, "SUBTRACT", 0, "Subtract", "A - B"},
    {NODE_INTEGER_MATH_MULTIPLY, "MULTIPLY", 0, "Multiply", "A * B"},
    {NODE_INTEGER_MATH_DIVIDE, "DIVIDE", 0, "Divide", "A / B"},
    {NODE_INTEGER_MATH_MULTIPLY_ADD, "MULTIPLY_ADD", 0, "Multiply Add", "A * B + C"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_INTEGER_MATH_ABSOLUTE, "ABSOLUTE", 0, "Absolute", "Non-negative value of A, abs(A)"},
    {NODE_INTEGER_MATH_NEGATE, "NEGATE", 0, "Negate", "-A"},
    {NODE_INTEGER_MATH_POWER, "POWER", 0, "Power", "A power B, pow(A,B)"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Comparison"), nullptr),
    {NODE_INTEGER_MATH_MINIMUM,
     "MINIMUM",
     0,
     "Minimum",
     "The minimum value from A and B, min(A,B)"},
    {NODE_INTEGER_MATH_MAXIMUM,
     "MAXIMUM",
     0,
     "Maximum",
     "The maximum value from A and B, max(A,B)"},
    {NODE_INTEGER_MATH_SIGN, "SIGN", 0, "Sign", "Return the sign of A, sign(A)"},
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_NODETREE, "Rounding"), nullptr),
    {NODE_INTEGER_MATH_DIVIDE_ROUND,
     "DIVIDE_ROUND",
     0,
     "Divide Round",
     "Divide and round result toward zero"},
    {NODE_INTEGER_MATH_DIVIDE_FLOOR,
     "DIVIDE_FLOOR",
     0,
     "Divide Floor",
     "Divide and floor to the largest integer smaller than or equal to the result"},
    {NODE_INTEGER_MATH_DIVIDE_CEIL,
     "DIVIDE_CEIL",
     0,
     "Divide Ceiling",
     "Divide and ceil to the smallest integer greater than or equal to the result"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_INTEGER_MATH_FLOORED_MODULO,
     "FLOORED_MODULO",
     0,
     "Floored Modulo",
     "Modulo that is periodic for both negative and positive operands"},
    {NODE_INTEGER_MATH_MODULO, "MODULO", 0, "Modulo", "Modulo which is the remainder of A / B"},
    RNA_ENUM_ITEM_SEPR,
    {NODE_INTEGER_MATH_GCD,
     "GCD",
     0,
     "Greatest Common Divisor",
     "The largest positive integer that divides into each of the values A and B, "
     "e.g. GCD(8,12) = 4"},
    {NODE_INTEGER_MATH_LCM,
     "LCM",
     0,
     "Least Common Multiple",
     "The smallest positive integer that is divisible by both A and B, e.g. LCM(6,10) = 30"},
};

const Span<EnumPropertyItem> rna_enum_node_integer_math_items =
    rna_enum_node_integer_math_items_data;

static const EnumPropertyItem rna_enum_node_compare_operation_items_data[] = {
    {NODE_COMPARE_LESS_THAN,
     "LESS_THAN",
     0,
     "Less Than",
     "True when the first input is smaller than second input"},
    {NODE_COMPARE_LESS_EQUAL,
     "LESS_EQUAL",
     0,
     "Less Than or Equal",
     "True when the first input is smaller than the second input or equal"},
    {NODE_COMPARE_GREATER_THAN,
     "GREATER_THAN",
     0,
     "Greater Than",
     "True when the first input is greater than the second input"},
    {NODE_COMPARE_GREATER_EQUAL,
     "GREATER_EQUAL",
     0,
     "Greater Than or Equal",
     "True when the first input is greater than the second input or equal"},
    {NODE_COMPARE_EQUAL, "EQUAL", 0, "Equal", "True when both inputs are approximately equal"},
    {NODE_COMPARE_NOT_EQUAL,
     "NOT_EQUAL",
     0,
     "Not Equal",
     "True when both inputs are not approximately equal"},
    {NODE_COMPARE_COLOR_BRIGHTER,
     "BRIGHTER",
     0,
     "Brighter",
     "True when the first input is brighter"},
    {NODE_COMPARE_COLOR_DARKER, "DARKER", 0, "Darker", "True when the first input is darker"},
};

const Span<EnumPropertyItem> rna_enum_node_compare_operation_items =
    rna_enum_node_compare_operation_items_data;

static const EnumPropertyItem rna_enum_node_combsep_color_items_data[] = {
    {NODE_COMBSEP_COLOR_RGB,
     "RGB",
     ICON_NONE,
     "RGB",
     "Use RGB (Red, Green, Blue) color processing"},
    {NODE_COMBSEP_COLOR_HSV,
     "HSV",
     ICON_NONE,
     "HSV",
     "Use HSV (Hue, Saturation, Value) color processing"},
    {NODE_COMBSEP_COLOR_HSL,
     "HSL",
     ICON_NONE,
     "HSL",
     "Use HSL (Hue, Saturation, Lightness) color processing"},
};

const Span<EnumPropertyItem> rna_enum_node_combsep_color_items =
    rna_enum_node_combsep_color_items_data;

static const EnumPropertyItem rna_enum_node_geometry_mesh_circle_fill_type_items_data[] = {
    {GEO_NODE_MESH_CIRCLE_FILL_NONE, "NONE", 0, "None", ""},
    {GEO_NODE_MESH_CIRCLE_FILL_NGON, "NGON", 0, "N-Gon", ""},
    {GEO_NODE_MESH_CIRCLE_FILL_TRIANGLE_FAN, "TRIANGLE_FAN", 0, "Triangles", ""},
};

const Span<EnumPropertyItem> rna_enum_node_geometry_mesh_circle_fill_type_items =
    rna_enum_node_geometry_mesh_circle_fill_type_items_data;

static const EnumPropertyItem rna_enum_geometry_nodes_gizmo_color_items_data[] = {
    {GEO_NODE_GIZMO_COLOR_PRIMARY, "PRIMARY", 0, "Primary", ""},
    {GEO_NODE_GIZMO_COLOR_SECONDARY, "SECONDARY", 0, "Secondary", ""},
    {GEO_NODE_GIZMO_COLOR_X, "X", 0, "X", ""},
    {GEO_NODE_GIZMO_COLOR_Y, "Y", 0, "Y", ""},
    {GEO_NODE_GIZMO_COLOR_Z, "Z", 0, "Z", ""},
};

const Span<EnumPropertyItem> rna_enum_geometry_nodes_gizmo_color_items =
    rna_enum_geometry_nodes_gizmo_color_items_data;

static const EnumPropertyItem rna_enum_geometry_nodes_linear_gizmo_draw_style_items_data[] = {
    {GEO_NODE_LINEAR_GIZMO_DRAW_STYLE_ARROW, "ARROW", 0, "Arrow", ""},
    {GEO_NODE_LINEAR_GIZMO_DRAW_STYLE_CROSS, "CROSS", 0, "Cross", ""},
    {GEO_NODE_LINEAR_GIZMO_DRAW_STYLE_BOX, "BOX", 0, "Box", ""},
};

const Span<EnumPropertyItem> rna_enum_geometry_nodes_linear_gizmo_draw_style_items =
    rna_enum_geometry_nodes_linear_gizmo_draw_style_items_data;

static const EnumPropertyItem rna_enum_node_compositor_extension_items_data[] = {
    {CMP_NODE_EXTENSION_MODE_CLIP,
     "CLIP",
     0,
     N_("Clip"),
     N_("Areas outside of the image are filled with zero")},
    {CMP_NODE_EXTENSION_MODE_EXTEND,
     "EXTEND",
     0,
     N_("Extend"),
     N_("Areas outside of the image are filled with the closest boundary pixel in the image")},
    {CMP_NODE_EXTENSION_MODE_REPEAT,
     "REPEAT",
     0,
     N_("Repeat"),
     N_("Areas outside of the image are filled with repetitions of the image")},
};

const Span<EnumPropertyItem> rna_enum_node_compositor_extension_items =
    rna_enum_node_compositor_extension_items_data;

static const EnumPropertyItem rna_enum_node_compositor_interpolation_items_data[] = {
    {CMP_NODE_INTERPOLATION_NEAREST, "NEAREST", 0, N_("Nearest"), N_("Use Nearest interpolation")},
    {CMP_NODE_INTERPOLATION_BILINEAR,
     "BILINEAR",
     0,
     N_("Bilinear"),
     N_("Use Bilinear interpolation")},
    {CMP_NODE_INTERPOLATION_BICUBIC,
     "BICUBIC",
     0,
     N_("Bicubic"),
     N_("Use Cubic B-Spline interpolation")},
    {CMP_NODE_INTERPOLATION_ANISOTROPIC,
     "ANISOTROPIC",
     0,
     N_("Anisotropic"),
     N_("Use Anisotropic interpolation")},
};

const Span<EnumPropertyItem> rna_enum_node_compositor_interpolation_items =
    rna_enum_node_compositor_interpolation_items_data;

#ifndef RNA_RUNTIME

static const EnumPropertyItem prop_shader_output_target_items_data[] = {
    {SHD_OUTPUT_ALL,
     "ALL",
     0,
     "All",
     "Use shaders for all renderers and viewports, unless there exists a more specific output"},
    {SHD_OUTPUT_EEVEE, "EEVEE", 0, "EEVEE", "Use shaders for EEVEE renderer"},
    {SHD_OUTPUT_CYCLES, "CYCLES", 0, "Cycles", "Use shaders for Cycles renderer"},
};

const Span<EnumPropertyItem> prop_shader_output_target_items =
    prop_shader_output_target_items_data;

#endif /* !RNA_RUNTIME */

#undef ITEM_ATTRIBUTE
#undef ITEM_FLOAT
#undef ITEM_VECTOR
#undef ITEM_COLOR
#undef ITEM_BOOLEAN

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLF_api.hh"

#  include "BKE_dynamic_override.hh"
#  include "BKE_scene.hh"

#  include "DEG_depsgraph_query.hh"

#  include "NOD_composite.hh"
#  include "NOD_geo_bundle.hh"
#  include "NOD_geo_closure.hh"
#  include "NOD_geometry.hh"
#  include "NOD_geometry_nodes_lazy_function.hh"
#  include "NOD_shader.h"
#  include "NOD_texture.h"

namespace blender {

using nodes::ClosureInputItemsAccessor;
using nodes::ClosureOutputItemsAccessor;
using nodes::CombineBundleItemsAccessor;
using nodes::EvaluateClosureInputItemsAccessor;
using nodes::EvaluateClosureOutputItemsAccessor;
using nodes::SeparateBundleItemsAccessor;

extern FunctionRNA *rna_NodeTree_poll_func;
extern FunctionRNA *rna_NodeTree_update_func;
extern FunctionRNA *rna_NodeTree_get_from_context_func;
extern FunctionRNA *rna_NodeTree_valid_socket_type_func;
extern FunctionRNA *rna_Node_poll_func;
extern FunctionRNA *rna_Node_poll_instance_func;
extern FunctionRNA *rna_Node_update_func;
extern FunctionRNA *rna_Node_insert_link_func;
extern FunctionRNA *rna_Node_init_func;
extern FunctionRNA *rna_Node_copy_func;
extern FunctionRNA *rna_Node_free_func;
extern FunctionRNA *rna_Node_draw_buttons_func;
extern FunctionRNA *rna_Node_draw_buttons_ext_func;
extern FunctionRNA *rna_Node_draw_label_func;

int rna_node_tree_idname_to_enum(const char *idname)
{
  Span<const bke::bNodeTreeType *> types = bke::node_tree_types_get();
  for (const int i : types.index_range()) {
    const bke::bNodeTreeType *nt = types[i];
    if (nt->idname == idname) {
      return i;
    }
  }
  return -1;
}

bke::bNodeTreeType *rna_node_tree_type_from_enum(int value)
{
  Span<bke::bNodeTreeType *> types = bke::node_tree_types_get();
  return types.index_range().contains(value) ? types[value] : nullptr;
}

Span<EnumPropertyItem> rna_node_tree_type_itemf(void *data,
                                                bool (*poll)(void *data, bke::bNodeTreeType *),
                                                Vector<EnumPropertyItem> &r_items)
{
  EnumPropertyItem tmp = {0};

  const Span<bke::bNodeTreeType *> types = bke::node_tree_types_get();
  for (const int i : types.index_range()) {
    bke::bNodeTreeType *nt = types[i];
    if (poll && !poll(data, nt)) {
      continue;
    }

    tmp.value = i;
    tmp.identifier = nt->idname.c_str();
    tmp.icon = nt->ui_icon;
    tmp.name = nt->ui_name.c_str();
    tmp.description = nt->ui_description.c_str();

    r_items.append(tmp);
  }

  return r_items;
}

int rna_node_socket_idname_to_enum(const char *idname)
{
  bke::bNodeSocketType *socket_type = bke::node_socket_type_find(idname);
  if (socket_type == nullptr) {
    /* May happen when reading newer files with undefined types. In this case the socket is
     * undefined and no enum item will be selected. */
    return -1;
  }

  /* Regular socket types use the base type as their enum value.
   * Custom sockets don't have a base type and are used directly as the enum entry. */
  if (socket_type->type == SOCK_CUSTOM) {
    return bke::node_socket_types_get().first_index(socket_type);
  }

  bke::bNodeSocketType *base_socket_type = bke::node_socket_type_find_static(socket_type->type,
                                                                             PROP_NONE);
  BLI_assert(base_socket_type != nullptr);
  return bke::node_socket_types_get().first_index(base_socket_type);
}

bke::bNodeSocketType *rna_node_socket_type_from_enum(int value)
{
  Span<bke::bNodeSocketType *> types = bke::node_socket_types_get();
  return types.index_range().contains(value) ? types[value] : nullptr;
}

Span<EnumPropertyItem> rna_node_socket_type_itemf(void *data,
                                                  bool (*poll)(void *data, bke::bNodeSocketType *),
                                                  Vector<EnumPropertyItem> &r_items)
{
  EnumPropertyItem tmp = {0};
  StructRNA *srna;

  const Span<bke::bNodeSocketType *> types = bke::node_socket_types_get();
  for (const int i : types.index_range()) {
    bke::bNodeSocketType *stype = types[i];
    if (poll && !poll(data, stype)) {
      continue;
    }

    srna = stype->ext_socket.srna;
    tmp.value = i;
    tmp.identifier = stype->idname.c_str();
    tmp.icon = RNA_struct_ui_icon(srna);
    tmp.name = bke::node_socket_type_label(*stype).c_str();
    tmp.description = RNA_struct_ui_description(srna);

    r_items.append(tmp);
  }

  return r_items;
}

static const char *get_legacy_node_type(const PointerRNA *ptr)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  if (ntype->type_legacy == NODE_CUSTOM) {
    return "CUSTOM";
  }
  if (ntype->type_legacy == NODE_CUSTOM_GROUP) {
    return "CUSTOM GROUP";
  }
  if (ntype->type_legacy == NODE_UNDEFINED) {
    return "UNDEFINED";
  }
  if (ntype->enum_name_legacy) {
    return ntype->enum_name_legacy;
  }
  return ntype->idname.c_str();
}

static int rna_node_type_length(PointerRNA *ptr)
{
  const char *legacy_type = get_legacy_node_type(ptr);
  BLI_assert(legacy_type);
  return strlen(legacy_type);
}

static void rna_node_type_get(PointerRNA *ptr, char *value)
{
  const char *legacy_type = get_legacy_node_type(ptr);
  BLI_assert(legacy_type);
  strcpy(value, legacy_type);
}

static void rna_Node_bl_idname_get(PointerRNA *ptr, char *value)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  ntype->idname.ref().copy_unsafe(value);
}

static int rna_Node_bl_idname_length(PointerRNA *ptr)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  return ntype->idname.size();
}

static void rna_Node_bl_idname_set(PointerRNA *ptr, const char *value)
{
  bNode *node = ptr->data_as<bNode>();
  bke::bNodeType *ntype = node->typeinfo;
  ntype->idname = UString(value);
}

static void rna_Node_bl_label_get(PointerRNA *ptr, char *value)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  StringRef(ntype->ui_name).copy_unsafe(value);
}

static int rna_Node_bl_label_length(PointerRNA *ptr)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  return ntype->ui_name.size();
}

static void rna_Node_bl_label_set(PointerRNA *ptr, const char *value)
{
  bNode *node = ptr->data_as<bNode>();
  bke::bNodeType *ntype = node->typeinfo;
  ntype->ui_name = value;
}

static void rna_Node_bl_description_get(PointerRNA *ptr, char *value)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  StringRef(ntype->ui_description).copy_unsafe(value);
}

static int rna_Node_bl_description_length(PointerRNA *ptr)
{
  const bNode *node = ptr->data_as<bNode>();
  const bke::bNodeType *ntype = node->typeinfo;
  return ntype->ui_description.size();
}

static void rna_Node_bl_description_set(PointerRNA *ptr, const char *value)
{
  bNode *node = ptr->data_as<bNode>();
  bke::bNodeType *ntype = node->typeinfo;
  ntype->ui_description = value;
}

static float2 node_parent_offset(const bNode &node)
{
  return node.parent ? float2(node.parent->location[0], node.parent->location[1]) : float2(0);
}

static void rna_Node_location_get(PointerRNA *ptr, float *value)
{
  const bNode *node = ptr->data_as<bNode>();
  copy_v2_v2(value, float2(node->location[0], node->location[1]) - node_parent_offset(*node));
}

static void move_child_nodes(bNode &node, const float2 &delta)
{
  for (bNode *child : node.direct_children_in_frame()) {
    child->location[0] += delta.x;
    child->location[1] += delta.y;
    if (child->is_frame()) {
      move_child_nodes(*child, delta);
    }
  }
}

static void rna_Node_location_set(PointerRNA *ptr, const float *value)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();

  ntree->ensure_topology_cache();
  const float2 new_location = float2(value) + node_parent_offset(*node);
  if (node->is_frame()) {
    move_child_nodes(*node, new_location - float2(node->location[0], node->location[1]));
  }
  node->location[0] = new_location.x;
  node->location[1] = new_location.y;
}

/* ******** Node Tree ******** */

static StructRNA *rna_NodeTree_refine(PointerRNA *ptr)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();

  if (ntree->typeinfo->rna_ext.srna) {
    return ntree->typeinfo->rna_ext.srna;
  }
  else {
    return RNA_NodeTree;
  }
}

static bool rna_NodeTree_poll(const bContext *C, bke::bNodeTreeType *ntreetype)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;
  bool visible;

  PointerRNA ptr = RNA_pointer_create_discrete(
      nullptr, ntreetype->rna_ext.srna, nullptr); /* dummy */
  func = rna_NodeTree_poll_func;                  /* RNA_struct_find_function(&ptr, "poll"); */

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  ntreetype->rna_ext.call(const_cast<bContext *>(C), &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "visible", &ret);
  visible = *static_cast<bool *>(ret);

  RNA_parameter_list_free(&list);

  return visible;
}

static void rna_NodeTree_update_reg(bNodeTree *ntree)
{
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_id_pointer_create(&ntree->id);
  func = rna_NodeTree_update_func; /* RNA_struct_find_function(&ptr, "update"); */

  RNA_parameter_list_create(&list, &ptr, func);
  ntree->typeinfo->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_NodeTree_get_from_context(
    const bContext *C, bke::bNodeTreeType *ntreetype, bNodeTree **r_ntree, ID **r_id, ID **r_from)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret1, *ret2, *ret3;

  PointerRNA ptr = RNA_pointer_create_discrete(
      nullptr, ntreetype->rna_ext.srna, nullptr); /* dummy */
  // RNA_struct_find_function(&ptr, "get_from_context");
  func = rna_NodeTree_get_from_context_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  ntreetype->rna_ext.call(const_cast<bContext *>(C), &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "result_1", &ret1);
  RNA_parameter_get_lookup(&list, "result_2", &ret2);
  RNA_parameter_get_lookup(&list, "result_3", &ret3);
  *r_ntree = *static_cast<bNodeTree **>(ret1);
  *r_id = *static_cast<ID **>(ret2);
  *r_from = *static_cast<ID **>(ret3);

  RNA_parameter_list_free(&list);
}

static bool rna_NodeTree_valid_socket_type(bke::bNodeTreeType *ntreetype,
                                           const bke::bNodeSocketType *socket_type)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;
  bool valid;

  PointerRNA ptr = RNA_pointer_create_discrete(
      nullptr, ntreetype->rna_ext.srna, nullptr); /* dummy */
  func = rna_NodeTree_valid_socket_type_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "idname", socket_type->idname.c_str());
  ntreetype->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "valid", &ret);
  valid = *static_cast<bool *>(ret);

  RNA_parameter_list_free(&list);

  return valid;
}

static bool rna_NodeTree_unregister(Main *bmain, StructRNA *type)
{
  bke::bNodeTreeType *nt = static_cast<bke::bNodeTreeType *>(RNA_struct_blender_type_get(type));

  if (!nt) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);

  /* Detach callbacks and unlink the tree type before releasing Python extension data so reentrant
   * callbacks see a consistent unregistered state. Keep both `bNodeTreeType` (deferred in
   * #node_tree_type_free_link) and its `StructRNA` alive until exit (#RNA_exit), because node tree
   * copies outside `bmain` and surviving Python wrappers may still reference them. */
  ExtensionRNA rna_ext = nt->rna_ext;
  nt->poll = nullptr;
  nt->update = nullptr;
  nt->get_from_context = nullptr;
  nt->valid_socket_type = nullptr;
  nt->rna_ext = {};
  RNA_struct_blender_type_set(type, nullptr);

  bke::node_tree_type_free_link(*nt);
  RNA_struct_free_extension(type, &rna_ext);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return true;
}

static StructRNA *rna_NodeTree_register(Main *bmain,
                                        ReportList *reports,
                                        void *data,
                                        const char *identifier,
                                        StructValidateFunc validate,
                                        StructCallbackFunc call,
                                        StructFreeFunc free)
{
  bke::bNodeTreeType *nt;
  bNodeTree dummy_ntree = {};
  bool have_function[4];

  /* setup dummy tree & tree type to store static properties in */
  bke::bNodeTreeType dummy_nt = {};
  dummy_ntree.typeinfo = &dummy_nt;
  PointerRNA dummy_ntree_ptr = RNA_pointer_create_discrete(nullptr, RNA_NodeTree, &dummy_ntree);

  /* validate the python class */
  if (validate(&dummy_ntree_ptr, data, have_function) != 0) {
    return nullptr;
  }

  if (strlen(identifier) >= sizeof(dummy_ntree.idname)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Registering node tree class: '%s' is too long, maximum length is %d",
                identifier,
                int(sizeof(dummy_ntree.idname)));
    return nullptr;
  }

  /* check if we have registered this tree type before, and remove it */
  nt = bke::node_tree_type_find(dummy_nt.idname.ref());
  if (nt) {
    BKE_reportf(reports,
                RPT_INFO,
                "Registering node tree class: '%s', bl_idname '%s' has been registered before, "
                "unregistering previous",
                identifier,
                dummy_nt.idname.c_str());

    /* NOTE: unlike most types `nt->rna_ext.srna` doesn't need to be checked for nullptr. */
    if (!rna_NodeTree_unregister(bmain, nt->rna_ext.srna)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Registering node tree class: '%s', bl_idname '%s' could not be unregistered",
                  identifier,
                  dummy_nt.idname.c_str());
      return nullptr;
    }
  }

  /* create a new node tree type */
  nt = MEM_new<bke::bNodeTreeType>(__func__, dummy_nt);

  nt->type = NTREE_CUSTOM;

  nt->rna_ext.srna = rna::add_struct(&RNA_blender_rna_get(), nt->idname, RNA_NodeTree);
  nt->rna_ext.data = data;
  nt->rna_ext.call = call;
  nt->rna_ext.free = free;
  RNA_struct_blender_type_set(nt->rna_ext.srna, nt);

  rna::StructBuilder(nt->rna_ext.srna)
      .label(nt->ui_name.c_str())
      .description(nt->ui_description.c_str())
      .icon(nt->ui_icon);

  nt->poll = (have_function[0]) ? rna_NodeTree_poll : nullptr;
  nt->update = (have_function[1]) ? rna_NodeTree_update_reg : nullptr;
  nt->get_from_context = (have_function[2]) ? rna_NodeTree_get_from_context : nullptr;
  nt->valid_socket_type = (have_function[3]) ? rna_NodeTree_valid_socket_type : nullptr;

  bke::node_tree_type_add(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return nt->rna_ext.srna;
}

static bool rna_NodeTree_check(bNodeTree *ntree, ReportList *reports)
{
  if (!bke::node_tree_is_registered(*ntree)) {
    if (reports) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Node tree '%s' has undefined type %s",
                  ntree->id.name + 2,
                  ntree->idname);
    }
    return false;
  }
  else {
    return true;
  }
}

static void rna_NodeTree_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);

  WM_main_add_notifier(NC_NODE | NA_EDITED, &ntree->id);
  WM_main_add_notifier(NC_SCENE | ND_NODES, &ntree->id);

  BKE_main_ensure_invariants(*bmain, ntree->id);
}

static void rna_NodeTree_update_asset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_NodeTree_update(bmain, scene, ptr);
  WM_main_add_notifier(NC_NODE | ND_NODE_ASSET_DATA, nullptr);
  bke::node_update_asset_metadata(*reinterpret_cast<bNodeTree *>(ptr->owner_id));
}

static Span<EnumPropertyItem> rna_NodeTree_color_tag_itemf(bContext * /*C*/,
                                                           PointerRNA *ptr,
                                                           PropertyRNA * /*prop*/,
                                                           Vector<EnumPropertyItem> &r_items)
{
  const bNodeTree &ntree = *reinterpret_cast<const bNodeTree *>(ptr->owner_id);

  for (const EnumPropertyItem &item : rna_enum_node_color_tag_items) {
    switch (bke::NodeColorTag(item.value)) {
      case bke::NodeColorTag::Attribute:
      case bke::NodeColorTag::Geometry: {
        if (ntree.type == NTREE_GEOMETRY) {
          r_items.append(item);
        }
        break;
      }
      case bke::NodeColorTag::Shader:
      case bke::NodeColorTag::Script: {
        if (ntree.type == NTREE_SHADER) {
          r_items.append(item);
        }
        break;
      }
      case bke::NodeColorTag::Distort:
      case bke::NodeColorTag::Filter:
      case bke::NodeColorTag::Matte: {
        if (ntree.type == NTREE_COMPOSIT) {
          r_items.append(item);
        }
        break;
      }
      case bke::NodeColorTag::Pattern:
      case bke::NodeColorTag::Interface:
      case bke::NodeColorTag::Group: {
        break;
      }
      default: {
        r_items.append(item);
        break;
      }
    }
  }

  return r_items;
}

static bNode *rna_NodeTree_node_new(bNodeTree *ntree,
                                    bContext *C,
                                    ReportList *reports,
                                    StringRefNull type)
{
  bke::bNodeType *ntype;
  bNode *node;

  if (!rna_NodeTree_check(ntree, reports)) {
    return nullptr;
  }

  /* If the given idname is an alias, translate it to the proper idname. */
  type = bke::node_type_find_alias(UString(type)).ref();

  ntype = bke::node_type_find(UString(type));
  if (!ntype) {
    BKE_reportf(reports, RPT_ERROR, "Node type %s undefined", type.c_str());
    return nullptr;
  }

  const char *disabled_hint = nullptr;
  if (ntype->poll && !ntype->poll(ntype, ntree, &disabled_hint)) {
    if (disabled_hint) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Cannot add node of type %s to node tree '%s'\n  %s",
                  type.c_str(),
                  ntree->id.name + 2,
                  disabled_hint);
      return nullptr;
    }
    else {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Cannot add node of type %s to node tree '%s'",
                  type.c_str(),
                  ntree->id.name + 2);
      return nullptr;
    }
  }

  node = bke::node_add_node(C, *ntree, UString(type));
  BLI_assert(node && node->typeinfo);

  if (ntree->type == NTREE_TEXTURE) {
    ntreeTexCheckCyclics(ntree);
  }

  Main *bmain = CTX_data_main(C);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return node;
}

static void rna_NodeTree_node_remove(bNodeTree *ntree,
                                     Main *bmain,
                                     ReportList *reports,
                                     PointerRNA *node_ptr)
{
  bNode *node = node_ptr->data_as<bNode>();

  if (!rna_NodeTree_check(ntree, reports)) {
    return;
  }

  if (BLI_findindex(&ntree->nodes, node) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Unable to locate node '%s' in node tree", node->name);
    return;
  }

  bke::node_remove_node(bmain, *ntree, *node, true);

  node_ptr->invalidate();

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_NodeTree_node_clear(bNodeTree *ntree, Main *bmain, ReportList *reports)
{
  bNode *node = ntree->nodes.first();

  if (!rna_NodeTree_check(ntree, reports)) {
    return;
  }

  while (node) {
    bNode *next_node = node->next;

    bke::node_remove_node(bmain, *ntree, *node, true);

    node = next_node;
  }

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static PointerRNA rna_NodeTree_active_node_get(PointerRNA *ptr)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  bNode *node = bke::node_get_active(*ntree);
  return RNA_pointer_create_with_parent(*ptr, RNA_Node, node);
}

static void rna_NodeTree_active_node_set(PointerRNA *ptr,
                                         const PointerRNA value,
                                         ReportList * /*reports*/)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  bNode *node = static_cast<bNode *>(value.data);

  if (node && BLI_findindex(&ntree->nodes, node) != -1) {
    bke::node_set_active(*ntree, *node);

    /* Handle NODE_DO_OUTPUT as well. */
    if (node->typeinfo->nclass == NODE_CLASS_OUTPUT && node->type_legacy != CMP_NODE_OUTPUT_FILE) {
      /* If this node becomes the active output, the others of the same type can't be the active
       * output anymore. */
      for (bNode *other_node : ntree->all_nodes()) {
        if (other_node->type_legacy == node->type_legacy) {
          other_node->flag &= ~NODE_DO_OUTPUT;
        }
      }
      node->flag |= NODE_DO_OUTPUT;
      bke::node_tree_set_output(*ntree);
      BKE_ntree_update_tag_active_output_changed(ntree);
    }
  }
  else {
    bke::node_clear_active(*ntree);
  }
}

static void node_viewer_set_shortcut_fn(bNode *node, bNodeTree &ntree, int value)
{
  /* Avoid having two nodes with the same shortcut. */
  for (bNode *other_node : ntree.all_nodes()) {
    if ((other_node->is_type("CompositorNodeViewer"_ustr) ||
         other_node->is_type("GeometryNodeViewer"_ustr)) &&
        other_node->custom1 == value)
    {
      other_node->custom1 = NODE_VIEWER_SHORTCUT_NONE;
    }
  }
  node->custom1 = value;
}

void rna_Node_Viewer_shortcut_node_set(PointerRNA *ptr, PropertyRNA * /*prop*/, int value)
{
  bNode *curr_node = ptr->data_as<bNode>();
  bNodeTree &ntree = curr_node->owner_tree();

  node_viewer_set_shortcut_fn(curr_node, ntree, value);
}

void rna_Node_Viewer_shortcut_node_set(PointerRNA *ptr, int value)
{
  bNode *curr_node = ptr->data_as<bNode>();
  bNodeTree &ntree = curr_node->owner_tree();

  node_viewer_set_shortcut_fn(curr_node, ntree, value);
}

static bNodeLink *rna_NodeTree_link_new(bNodeTree *ntree,
                                        Main *bmain,
                                        ReportList *reports,
                                        bNodeSocket *fromsock,
                                        bNodeSocket *tosock,
                                        bool verify_limits,
                                        bool handle_dynamic_sockets)
{
  if (!rna_NodeTree_check(ntree, reports)) {
    return nullptr;
  }

  bNode *fromnode = bke::node_find_node_try(*ntree, *fromsock);
  bNode *tonode = bke::node_find_node_try(*ntree, *tosock);
  /* check validity of the sockets:
   * if sockets from different trees are passed in this will fail!
   */
  if (!fromnode || !tonode) {
    return nullptr;
  }

  if (fromsock->in_out == tosock->in_out) {
    BKE_report(reports, RPT_ERROR, "Same input/output direction of sockets");
    return nullptr;
  }

  if (fromsock->in_out == SOCK_IN) {
    std::swap(fromsock, tosock);
    std::swap(fromnode, tonode);
  }

  if (handle_dynamic_sockets) {
    bNodeLink new_link{};
    new_link.fromnode = fromnode;
    new_link.fromsock = fromsock;
    new_link.tonode = tonode;
    new_link.tosock = tosock;

    if (fromnode->typeinfo->insert_link) {
      bke::NodeInsertLinkParams params{*ntree, *fromnode, new_link};
      if (!fromnode->typeinfo->insert_link(params)) {
        return nullptr;
      }
    }
    if (tonode->typeinfo->insert_link) {
      bke::NodeInsertLinkParams params{*ntree, *tonode, new_link};
      if (!tonode->typeinfo->insert_link(params)) {
        return nullptr;
      }
    }

    fromsock = new_link.fromsock;
    tosock = new_link.tosock;
  }

  if (verify_limits) {
    /* remove other socket links if limit is exceeded */
    if (bke::node_count_socket_links(*ntree, *fromsock) + 1 >
        bke::node_socket_link_limit(*fromsock))
    {
      bke::node_remove_socket_links(*ntree, *fromsock);
    }
    if (bke::node_count_socket_links(*ntree, *tosock) + 1 > bke::node_socket_link_limit(*tosock)) {
      bke::node_remove_socket_links(*ntree, *tosock);
    }
    if (tosock->flag & SOCK_MULTI_INPUT) {
      for (bNodeLink &link : ntree->links.items_mutable()) {
        if (link.fromsock == fromsock && link.tosock == tosock) {
          bke::node_remove_link(ntree, link);
        }
      }
    }
  }

  bNodeLink &ret = bke::node_add_link(*ntree, *fromnode, *fromsock, *tonode, *tosock);

  /* not an issue from the UI, clear hidden from API to keep valid state. */
  fromsock->flag &= ~SOCK_HIDDEN;
  tosock->flag &= ~SOCK_HIDDEN;

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);

  return &ret;
}

static void rna_NodeTree_link_remove(bNodeTree *ntree,
                                     Main *bmain,
                                     ReportList *reports,
                                     PointerRNA *link_ptr)
{
  bNodeLink *link = link_ptr->data_as<bNodeLink>();

  if (!rna_NodeTree_check(ntree, reports)) {
    return;
  }

  if (BLI_findindex(&ntree->links, link) == -1) {
    BKE_report(reports, RPT_ERROR, "Unable to locate link in node tree");
    return;
  }

  bke::node_remove_link(ntree, *link);
  link_ptr->invalidate();

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_NodeTree_link_clear(bNodeTree *ntree, Main *bmain, ReportList *reports)
{
  bNodeLink *link = ntree->links.first();

  if (!rna_NodeTree_check(ntree, reports)) {
    return;
  }

  while (link) {
    bNodeLink *next_link = link->next;

    bke::node_remove_link(ntree, *link);

    link = next_link;
  }
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static bool rna_NodeTree_contains_tree(bNodeTree *tree, bNodeTree *sub_tree)
{
  return bke::node_tree_contains_tree(*tree, *sub_tree);
}

static void rna_NodeTree_bl_idname_get(PointerRNA *ptr, char *value)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  ntype->idname.ref().copy_unsafe(value);
}

static int rna_NodeTree_bl_idname_length(PointerRNA *ptr)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  return ntype->idname.size();
}

static void rna_NodeTree_bl_idname_set(PointerRNA *ptr, const char *value)
{
  bNodeTree *node = ptr->data_as<bNodeTree>();
  bke::bNodeTreeType *ntype = node->typeinfo;
  ntype->idname = UString(value);
}

static void rna_NodeTree_bl_label_get(PointerRNA *ptr, char *value)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  StringRef(ntype->ui_name).copy_unsafe(value);
}

static int rna_NodeTree_bl_label_length(PointerRNA *ptr)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  return ntype->ui_name.size();
}

static void rna_NodeTree_bl_label_set(PointerRNA *ptr, const char *value)
{
  bNodeTree *node = ptr->data_as<bNodeTree>();
  bke::bNodeTreeType *ntype = node->typeinfo;
  ntype->ui_name = value;
}

static void rna_NodeTree_bl_description_get(PointerRNA *ptr, char *value)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  StringRef(ntype->ui_description).copy_unsafe(value);
}

static int rna_NodeTree_bl_description_length(PointerRNA *ptr)
{
  const bNodeTree *node = ptr->data_as<bNodeTree>();
  const bke::bNodeTreeType *ntype = node->typeinfo;
  return ntype->ui_description.size();
}

static void rna_NodeTree_bl_description_set(PointerRNA *ptr, const char *value)
{
  bNodeTree *node = ptr->data_as<bNodeTree>();
  bke::bNodeTreeType *ntype = node->typeinfo;
  ntype->ui_description = value;
}

static void rna_NodeTree_debug_lazy_function_graph(bNodeTree *tree,
                                                   bContext *C,
                                                   const char **r_str,
                                                   int *r_len)
{
  *r_len = 0;
  *r_str = nullptr;
  if (DEG_is_original(tree)) {
    /* The graph is only stored on the evaluated data. */
    Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
    tree = DEG_get_evaluated(depsgraph, tree);
  };
  if (tree->runtime->geometry_nodes_lazy_function_graph_info_mutex.is_dirty()) {
    return;
  }
  std::string dot_str = tree->runtime->geometry_nodes_lazy_function_graph_info->graph.to_dot();
  *r_str = BLI_strdup(dot_str.c_str());
  *r_len = dot_str.size();
}

static void rna_NodeTree_debug_zone_body_lazy_function_graph(
    ID *tree_id, bNode *node, bContext *C, const char **r_str, int *r_len)
{
  *r_len = 0;
  *r_str = nullptr;
  bNodeTree *tree = reinterpret_cast<bNodeTree *>(tree_id);
  if (DEG_is_original(tree)) {
    /* The graph is only stored on the evaluated data. */
    Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
    tree = DEG_get_evaluated(depsgraph, tree);
  }
  if (tree->runtime->geometry_nodes_lazy_function_graph_info_mutex.is_dirty()) {
    return;
  }
  const auto *graph = tree->runtime->geometry_nodes_lazy_function_graph_info
                          ->debug_zone_body_graphs.lookup_default(node->identifier, nullptr);
  if (!graph) {
    return;
  }
  std::string dot_str = graph->to_dot();
  *r_str = BLI_strdup(dot_str.c_str());
  *r_len = dot_str.size();
}

static void rna_NodeTree_debug_zone_lazy_function_graph(
    ID *tree_id, bNode *node, bContext *C, const char **r_str, int *r_len)
{
  *r_len = 0;
  *r_str = nullptr;
  Main *bmain = CTX_data_main(C);
  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
  bNodeTree *tree = reinterpret_cast<bNodeTree *>(tree_id);

  if (tree->type != NTREE_GEOMETRY) {
    return;
  }
  /* By creating this data we tell the evaluation that we want to log it. */
  tree->runtime->logged_zone_graphs = std::make_unique<bke::LoggedZoneGraphs>();
  BLI_SCOPED_DEFER([&]() { tree->runtime->logged_zone_graphs.reset(); })

  /* Make sure that dependencies of this tree will be evaluated. */
  DEG_id_tag_update_for_side_effect_request(depsgraph, &tree->id, ID_RECALC_NTREE_OUTPUT);
  /* Actually do evaluation. */
  BKE_scene_graph_evaluated_ensure(depsgraph, bmain);

  /* Get logged graph if it was evaluated. */
  std::optional<std::string> dot_str = tree->runtime->logged_zone_graphs->graph_by_zone_id.pop_try(
      node->identifier);
  if (!dot_str) {
    return;
  }
  *r_str = BLI_strdup(dot_str->c_str());
  *r_len = dot_str->size();
}

static void rna_NodeTree_interface_update(bNodeTree *ntree, bContext *C)
{
  Main *bmain = CTX_data_main(C);
  ntree->tree_interface.tag_items_changed_generic();
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

/* ******** NodeLink ******** */

static bool rna_NodeLink_is_hidden_get(PointerRNA *ptr)
{
  bNodeLink *link = static_cast<bNodeLink *>(ptr->data);
  return bke::node_link_is_hidden(*link);
}

static void rna_NodeLink_swap_multi_input_sort_id(
    ID *id, bNodeLink *self, Main *bmain, ReportList *reports, bNodeLink *other)
{
  if (self->tosock != other->tosock) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "The links must be siblings");
    return;
  }

  std::swap(self->multi_input_sort_id, other->multi_input_sort_id);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_link_changed(ntree);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

/* ******** Node ******** */

StructRNA *rna_Node_refine(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();

  if (node->typeinfo->rna_ext.srna) {
    return node->typeinfo->rna_ext.srna;
  }
  else {
    return ptr->type;
  }
}

std::optional<std::string> rna_Node_path(const PointerRNA *ptr)
{
  const bNode *node = ptr->data_as<bNode>();
  char name_esc[sizeof(node->name) * 2];

  BLI_str_escape(name_esc, node->name);
  return fmt::format("nodes[\"{}\"]", name_esc);
}

std::optional<std::string> rna_Node_ImageUser_path(const PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ELEM(ntree->type, NTREE_SHADER, NTREE_CUSTOM)) {
    return std::nullopt;
  }

  for (bNode *node = ntree->nodes.first(); node; node = node->next) {
    switch (node->type_legacy) {
      case SH_NODE_TEX_ENVIRONMENT: {
        NodeTexEnvironment *data = static_cast<NodeTexEnvironment *>(node->storage);
        if (&data->iuser != ptr->data) {
          continue;
        }
        break;
      }
      case SH_NODE_TEX_IMAGE: {
        NodeTexImage *data = static_cast<NodeTexImage *>(node->storage);
        if (&data->iuser != ptr->data) {
          continue;
        }
        break;
      }
      default:
        continue;
    }

    char name_esc[sizeof(node->name) * 2];
    BLI_str_escape(name_esc, node->name);
    return fmt::format("nodes[\"{}\"].image_user", name_esc);
  }

  return std::nullopt;
}

static bool rna_Node_poll(const bke::bNodeType *ntype,
                          const bNodeTree *ntree,
                          const char ** /*r_disabled_hint*/)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;
  bool visible;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, ntype->rna_ext.srna, nullptr); /* dummy */
  func = rna_Node_poll_func; /* RNA_struct_find_function(&ptr, "poll"); */

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "node_tree", &ntree);
  ntype->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "visible", &ret);
  visible = *static_cast<bool *>(ret);

  RNA_parameter_list_free(&list);

  return visible;
}

static bool rna_Node_poll_instance(const bNode *node,
                                   const bNodeTree *ntree,
                                   const char ** /*disabled_info*/)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;
  bool visible;

  PointerRNA ptr = RNA_pointer_create_discrete(
      nullptr, node->typeinfo->rna_ext.srna, const_cast<bNode *>(node)); /* dummy */
  func = rna_Node_poll_instance_func; /* RNA_struct_find_function(&ptr, "poll_instance"); */

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "node_tree", &ntree);
  node->typeinfo->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "visible", &ret);
  visible = *static_cast<bool *>(ret);

  RNA_parameter_list_free(&list);

  return visible;
}

static bool rna_Node_poll_instance_default(const bNode *node,
                                           const bNodeTree *ntree,
                                           const char **disabled_info)
{
  /* use the basic poll function */
  return rna_Node_poll(node->typeinfo, ntree, disabled_info);
}

static void rna_Node_update_reg(bNodeTree *ntree, bNode *node)
{
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(ntree), node->typeinfo->rna_ext.srna, node);
  func = rna_Node_update_func; /* RNA_struct_find_function(&ptr, "update"); */

  RNA_parameter_list_create(&list, &ptr, func);
  node->typeinfo->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static bool rna_Node_insert_link(bke::NodeInsertLinkParams &params)
{
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(&params.ntree), params.node.typeinfo->rna_ext.srna, &params.node);
  func = rna_Node_insert_link_func;

  RNA_parameter_list_create(&list, &ptr, func);
  bNodeLink *link = &params.link;
  RNA_parameter_set_lookup(&list, "link", &link);
  params.node.typeinfo->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
  return true;
}

static void rna_Node_init(const bContext *C, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  ParameterList list;
  FunctionRNA *func;

  func = rna_Node_init_func; /* RNA_struct_find_function(&ptr, "init"); */

  RNA_parameter_list_create(&list, ptr, func);
  node->typeinfo->rna_ext.call(const_cast<bContext *>(C), ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_Node_copy(PointerRNA *ptr, const bNode *copynode)
{
  bNode *node = ptr->data_as<bNode>();
  ParameterList list;
  FunctionRNA *func;

  func = rna_Node_copy_func; /* RNA_struct_find_function(&ptr, "copy"); */

  RNA_parameter_list_create(&list, ptr, func);
  RNA_parameter_set_lookup(&list, "node", &copynode);
  node->typeinfo->rna_ext.call(nullptr, ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_Node_free(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  ParameterList list;
  FunctionRNA *func;

  func = rna_Node_free_func; /* RNA_struct_find_function(&ptr, "free"); */

  RNA_parameter_list_create(&list, ptr, func);
  node->typeinfo->rna_ext.call(nullptr, ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_Node_draw_buttons(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  ParameterList list;
  FunctionRNA *func;

  func = rna_Node_draw_buttons_func; /* RNA_struct_find_function(&ptr, "draw_buttons"); */

  RNA_parameter_list_create(&list, ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  ui::Layout *layout_ptr = &layout;
  RNA_parameter_set_lookup(&list, "layout", &layout_ptr);
  node->typeinfo->rna_ext.call(C, ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_Node_draw_buttons_ext(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  ParameterList list;
  FunctionRNA *func;

  func = rna_Node_draw_buttons_ext_func; /* RNA_struct_find_function(&ptr, "draw_buttons_ext"); */

  RNA_parameter_list_create(&list, ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  ui::Layout *layout_ptr = &layout;
  RNA_parameter_set_lookup(&list, "layout", &layout_ptr);
  node->typeinfo->rna_ext.call(C, ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_Node_draw_label(const bNodeTree *ntree, const bNode *node, MutableCStr label)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;
  char *rlabel;

  func = rna_Node_draw_label_func; /* RNA_struct_find_function(&ptr, "draw_label"); */

  PointerRNA ptr = RNA_pointer_create_discrete(
      const_cast<ID *>(&ntree->id), RNA_Node, const_cast<bNode *>(node));
  RNA_parameter_list_create(&list, &ptr, func);
  node->typeinfo->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "label", &ret);
  rlabel = static_cast<char *>(ret);
  STRNCPY(label, rlabel != nullptr ? rlabel : "");

  RNA_parameter_list_free(&list);
}

bool rna_Node_is_registered_node_type(StructRNA *type)
{
  return (RNA_struct_blender_type_get(type) != nullptr);
}

static bool rna_Node_is_builtin(bke::bNodeType *nt)
{
  BLI_assert(nt);

  /* `nt->rna_ext.data` is the python object. If it's nullptr then it's a
   * builtin node. */
  return nt->rna_ext.data == nullptr;
}

static void rna_Node_is_registered_node_type_runtime(bContext * /*C*/,
                                                     ReportList * /*reports*/,
                                                     PointerRNA *ptr,
                                                     ParameterList *parms)
{
  int result = (RNA_struct_blender_type_get(ptr->type) != nullptr);
  RNA_parameter_set_lookup(parms, "result", &result);
}

bool rna_Node_unregister(Main *bmain, StructRNA *type)
{
  bke::bNodeType *nt = static_cast<bke::bNodeType *>(RNA_struct_blender_type_get(type));

  if (!nt || rna_Node_is_builtin(nt)) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);

  RNA_struct_free_extension(type, &nt->rna_ext);
  RNA_struct_free(&RNA_blender_rna_get(), type);

  /* this also frees the allocated nt pointer, no MEM_free call needed! */
  bke::node_unregister_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return true;
}

/* Generic internal registration function.
 * Can be used to implement callbacks for registerable RNA node sub-types.
 */
static bke::bNodeType *rna_Node_register_base(Main *bmain,
                                              ReportList *reports,
                                              StructRNA *basetype,
                                              void *data,
                                              const char *identifier,
                                              StructValidateFunc validate,
                                              StructCallbackFunc call,
                                              StructFreeFunc free)
{
  bke::bNodeType *nt;
  bNode dummy_node = {};
  bool have_function[10];

  /* setup dummy node & node type to store static properties in */
  bke::bNodeType dummy_nt = {};
  /* this does some additional initialization of default values */
  bke::node_type_base_custom(dummy_nt, identifier, "", "CUSTOM", 0);

  dummy_node.typeinfo = &dummy_nt;
  PointerRNA dummy_node_ptr = RNA_pointer_create_discrete(nullptr, basetype, &dummy_node);

  /* validate the python class */
  if (validate(&dummy_node_ptr, data, have_function) != 0) {
    return nullptr;
  }

  if (strlen(identifier) >= sizeof(dummy_node.idname)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Registering node class: '%s' is too long, maximum length is %d",
                identifier,
                int(sizeof(dummy_node.idname)));
    return nullptr;
  }

  /* check if we have registered this node type before, and remove it */
  nt = bke::node_type_find(dummy_nt.idname);
  if (nt) {
    /* If it's an internal node, we cannot proceed. */
    if (rna_Node_is_builtin(nt)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Registering node class: '%s', bl_idname '%s' is a builtin node",
                  identifier,
                  dummy_nt.idname.c_str());
      return nullptr;
    }

    BKE_reportf(reports,
                RPT_INFO,
                "Registering node class: '%s', bl_idname '%s' has been registered before, "
                "unregistering previous",
                identifier,
                dummy_nt.idname.c_str());

    /* NOTE: unlike most types `nt->rna_ext.srna` doesn't need to be checked for nullptr. */
    if (!rna_Node_unregister(bmain, nt->rna_ext.srna)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Registering node class: '%s', bl_idname '%s' could not be unregistered",
                  identifier,
                  dummy_nt.idname.c_str());
      return nullptr;
    }
  }

  /* create a new node type */
  nt = MEM_new<bke::bNodeType>(__func__, dummy_nt);
  nt->free_self = [](bke::bNodeType *type) { MEM_delete(type); };

  nt->rna_ext.srna = rna::add_struct(&RNA_blender_rna_get(), nt->idname, basetype);
  nt->rna_ext.data = data;
  nt->rna_ext.call = call;
  nt->rna_ext.free = free;
  RNA_struct_blender_type_set(nt->rna_ext.srna, nt);

  rna::StructBuilder(nt->rna_ext.srna)
      .label(nt->ui_name.c_str())
      .description(nt->ui_description.c_str())
      .icon(nt->ui_icon);

  rna::FunctionBuilder func = rna::StructBuilder(nt->rna_ext.srna)
                                  .add_function("is_registered_node_type",
                                                rna_Node_is_registered_node_type_runtime);
  func.description("True if a registered node type").use_self_type();
  func.add_bool("result").default_value(false).label("Result").description("").function_return();

  /* XXX bad level call! needed to initialize the basic draw functions ... */
  ED_init_custom_node_type(nt);

  nt->poll = (have_function[0]) ? rna_Node_poll : nullptr;
  nt->poll_instance = (have_function[1]) ? rna_Node_poll_instance : rna_Node_poll_instance_default;
  nt->updatefunc = (have_function[2]) ? rna_Node_update_reg : nullptr;
  nt->insert_link = (have_function[3]) ? rna_Node_insert_link : nullptr;
  nt->initfunc_api = (have_function[4]) ? rna_Node_init : nullptr;
  nt->copyfunc_api = (have_function[5]) ? rna_Node_copy : nullptr;
  nt->freefunc_api = (have_function[6]) ? rna_Node_free : nullptr;
  nt->draw_buttons = (have_function[7]) ? rna_Node_draw_buttons : nullptr;
  nt->draw_buttons_ex = (have_function[8]) ? rna_Node_draw_buttons_ext : nullptr;
  nt->labelfunc = (have_function[9]) ? rna_Node_draw_label : nullptr;

  /* sanitize size values in case not all have been registered */
  if (nt->maxwidth < nt->minwidth) {
    nt->maxwidth = nt->minwidth;
  }
  if (nt->maxheight < nt->minheight) {
    nt->maxheight = nt->minheight;
  }
  CLAMP(nt->default_width, nt->minwidth, nt->maxwidth);
  CLAMP(nt->height, nt->minheight, nt->maxheight);

  return nt;
}

static StructRNA *rna_Node_register(Main *bmain,
                                    ReportList *reports,
                                    void *data,
                                    const char *identifier,
                                    StructValidateFunc validate,
                                    StructCallbackFunc call,
                                    StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_Node, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return nt->rna_ext.srna;
}

static bool compositor_node_asset_trait_flag_get(PointerRNA *ptr,
                                                 const CompositorNodeAssetTraitFlag flag)
{
  const bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->compositor_node_asset_traits) {
    return false;
  }
  return ntree->compositor_node_asset_traits->flag & flag;
}
static bool rna_CompositorNodeTree_is_strip_modifier_get(PointerRNA *ptr)
{
  return compositor_node_asset_trait_flag_get(ptr, COMPOSIT_NODE_ASSET_STRIP_MODIFIER);
}
static void compositor_node_asset_trait_flag_set(PointerRNA *ptr,
                                                 const CompositorNodeAssetTraitFlag flag,
                                                 const bool value)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->compositor_node_asset_traits) {
    ntree->compositor_node_asset_traits = MEM_new<CompositorNodeAssetTraits>(__func__);
  }
  SET_FLAG_FROM_TEST(ntree->compositor_node_asset_traits->flag, value, flag);
}
static void rna_CompositorNodeTree_is_strip_modifier_set(PointerRNA *ptr, bool value)
{
  compositor_node_asset_trait_flag_set(ptr, COMPOSIT_NODE_ASSET_STRIP_MODIFIER, value);
}

static bool rna_CompositorNodeTree_allow_usage_in_scene_compositor_effect_get(PointerRNA *ptr)
{
  return compositor_node_asset_trait_flag_get(ptr, COMPOSIT_NODE_ASSET_SCENE_EFFECT);
}

static void rna_CompositorNodeTree_allow_usage_in_scene_compositor_effect_set(PointerRNA *ptr,
                                                                              bool value)
{
  compositor_node_asset_trait_flag_set(ptr, COMPOSIT_NODE_ASSET_SCENE_EFFECT, value);
}

Span<EnumPropertyItem> itemf_function_check(
    const Span<EnumPropertyItem> original_items,
    FunctionRef<bool(const EnumPropertyItem *item)> value_supported,
    Vector<EnumPropertyItem> &r_items)
{
  for (const EnumPropertyItem &item : original_items) {
    if (value_supported(&item)) {
      r_items.append(item);
    }
  }
  return r_items;
}

static bool geometry_node_asset_trait_flag_get(PointerRNA *ptr,
                                               const GeometryNodeAssetTraitFlag flag)
{
  const bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->geometry_node_asset_traits) {
    return false;
  }
  return ntree->geometry_node_asset_traits->flag & flag;
}

static void rna_GeometryNodeTree_node_tool_idname_get(PointerRNA *ptr, char *value)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->geometry_node_asset_traits) {
    value[0] = '\0';
    return;
  }
  const char *idname = ntree->geometry_node_asset_traits->node_tool_idname;
  strcpy(value, idname ? idname : "");
}

static int rna_GeometryNodeTree_node_tool_idname_length(PointerRNA *ptr)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->geometry_node_asset_traits) {
    return 0;
  }
  const char *idname = ntree->geometry_node_asset_traits->node_tool_idname;
  return idname ? strlen(idname) : 0;
}

static void rna_GeometryNodeTree_node_tool_idname_set(PointerRNA *ptr, const char *value)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->geometry_node_asset_traits) {
    ntree->geometry_node_asset_traits = MEM_new<GeometryNodeAssetTraits>(__func__);
  }
  if (ntree->geometry_node_asset_traits->node_tool_idname) {
    MEM_delete(ntree->geometry_node_asset_traits->node_tool_idname);
  }
  if (value && value[0]) {
    ntree->geometry_node_asset_traits->node_tool_idname = BLI_strdup(value);
  }
  else {
    ntree->geometry_node_asset_traits->node_tool_idname = nullptr;
  }
}

static void geometry_node_asset_trait_flag_set(PointerRNA *ptr,
                                               const GeometryNodeAssetTraitFlag flag,
                                               const bool value)
{
  bNodeTree *ntree = ptr->data_as<bNodeTree>();
  if (!ntree->geometry_node_asset_traits) {
    ntree->geometry_node_asset_traits = MEM_new<GeometryNodeAssetTraits>(__func__);
  }
  SET_FLAG_FROM_TEST(ntree->geometry_node_asset_traits->flag, value, flag);
}

static bool rna_GeometryNodeTree_is_tool_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_TOOL);
}
static void rna_GeometryNodeTree_is_tool_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_TOOL, value);
}

static bool rna_GeometryNodeTree_is_modifier_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_MODIFIER);
}
static void rna_GeometryNodeTree_is_modifier_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_MODIFIER, value);
}

static bool rna_GeometryNodeTree_is_mode_object_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_OBJECT);
}
static void rna_GeometryNodeTree_is_mode_object_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_OBJECT, value);
}

static bool rna_GeometryNodeTree_is_mode_edit_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_EDIT);
}
static void rna_GeometryNodeTree_is_mode_edit_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_EDIT, value);
}

static bool rna_GeometryNodeTree_is_mode_sculpt_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_SCULPT);
}
static void rna_GeometryNodeTree_is_mode_sculpt_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_SCULPT, value);
}

static bool rna_GeometryNodeTree_is_mode_paint_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_PAINT);
}
static void rna_GeometryNodeTree_is_mode_paint_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_PAINT, value);
}

static bool rna_GeometryNodeTree_is_type_mesh_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_MESH);
}
static void rna_GeometryNodeTree_is_type_mesh_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_MESH, value);
}

static bool rna_GeometryNodeTree_is_type_curve_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_CURVE);
}
static void rna_GeometryNodeTree_is_type_curve_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_CURVE, value);
}

static bool rna_GeometryNodeTree_is_type_pointcloud_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_POINTCLOUD);
}
static void rna_GeometryNodeTree_is_type_pointcloud_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_POINTCLOUD, value);
}

static bool rna_GeometryNodeTree_use_wait_for_click_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_WAIT_FOR_CURSOR);
}
static void rna_GeometryNodeTree_use_wait_for_click_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_WAIT_FOR_CURSOR, value);
}

static bool rna_GeometryNodeTree_is_type_grease_pencil_get(PointerRNA *ptr)
{
  return geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_GREASE_PENCIL);
}
static void rna_GeometryNodeTree_is_type_grease_pencil_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_GREASE_PENCIL, value);
}

static bool rna_GeometryNodeTree_modifier_manage_panel_get(PointerRNA *ptr)
{
  return !geometry_node_asset_trait_flag_get(ptr, GEO_NODE_ASSET_HIDE_MODIFIER_MANAGE_PANEL);
}
static void rna_GeometryNodeTree_modifier_manage_panel_set(PointerRNA *ptr, bool value)
{
  geometry_node_asset_trait_flag_set(ptr, GEO_NODE_ASSET_HIDE_MODIFIER_MANAGE_PANEL, !value);
}

StructRNA *rna_ShaderNode_register(Main *bmain,
                                   ReportList *reports,
                                   void *data,
                                   const char *identifier,
                                   StructValidateFunc validate,
                                   StructCallbackFunc call,
                                   StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_ShaderNode, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

StructRNA *rna_CompositorNode_register(Main *bmain,
                                       ReportList *reports,
                                       void *data,
                                       const char *identifier,
                                       StructValidateFunc validate,
                                       StructCallbackFunc call,
                                       StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_CompositorNode, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

StructRNA *rna_TextureNode_register(Main *bmain,
                                    ReportList *reports,
                                    void *data,
                                    const char *identifier,
                                    StructValidateFunc validate,
                                    StructCallbackFunc call,
                                    StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_TextureNode, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

StructRNA *rna_GeometryNode_register(Main *bmain,
                                     ReportList *reports,
                                     void *data,
                                     const char *identifier,
                                     StructValidateFunc validate,
                                     StructCallbackFunc call,
                                     StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_GeometryNode, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

StructRNA *rna_FunctionNode_register(Main *bmain,
                                     ReportList *reports,
                                     void *data,
                                     const char *identifier,
                                     StructValidateFunc validate,
                                     StructCallbackFunc call,
                                     StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_FunctionNode, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

IDProperty **rna_Node_idprops(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  return &node->prop;
}

IDProperty **rna_Node_system_idprops(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  return &node->system_properties;
}

static void rna_Node_parent_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  bNode *node = ptr->data_as<bNode>();
  bNode *parent = value.data_as<bNode>();
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeTree *parent_ntree = reinterpret_cast<bNodeTree *>(value.owner_id);

  if (!parent) {
    bke::node_detach_node(*ntree, *node);
    return;
  }

  /* XXX only Frame node allowed for now,
   * in the future should have a poll function or so to test possible attachment.
   */
  if (!parent->is_frame()) {
    return;
  }

  if (bke::node_is_parent_and_child(*node, *parent)) {
    return;
  }

  /* Only nodes from the same tree can be used as parents. */
  if (parent_ntree != ntree) {
    return;
  }

  bke::node_detach_node(*ntree, *node);
  bke::node_attach_node(*ntree, *node, *parent);
}

static void rna_Node_internal_links_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  rna_iterator_array_begin(iter,
                           ptr,
                           node->runtime->internal_links.data(),
                           sizeof(bNodeInternalLink),
                           node->runtime->internal_links.size(),
                           false,
                           nullptr);
}

static PointerRNA rna_NodeInternalLink_from_socket_get(PointerRNA *ptr)
{
  bNodeInternalLink *link = static_cast<bNodeInternalLink *>(ptr->data);
  return RNA_pointer_create_id_subdata(*ptr->owner_id, RNA_NodeSocket, link->in);
}

static PointerRNA rna_NodeInternalLink_to_socket_get(PointerRNA *ptr)
{
  bNodeInternalLink *link = static_cast<bNodeInternalLink *>(ptr->data);
  return RNA_pointer_create_id_subdata(*ptr->owner_id, RNA_NodeSocket, link->out);
}

/**
 * Forbid identifier lookup in nodes whose identifiers are likely to change soon because
 * dynamically typed sockets are joined into one.
 */
static bool allow_identifier_lookup(const bNode &node)
{
  switch (node.type_legacy) {
    case SH_NODE_MIX:
    case SH_NODE_MAP_RANGE:
      return false;
    default:
      return true;
  }
}

static bNodeSocket *find_socket_by_key(bNode &node,
                                       const eNodeSocketInOut in_out,
                                       const StringRef key)
{
  ListBaseT<bNodeSocket> *sockets = in_out == SOCK_IN ? &node.inputs : &node.outputs;
  if (allow_identifier_lookup(node)) {
    for (bNodeSocket &socket : *sockets) {
      if (socket.is_available()) {
        if (socket.identifier == key) {
          return &socket;
        }
      }
    }
  }
  for (bNodeSocket &socket : *sockets) {
    if (socket.is_available()) {
      if (socket.name == key) {
        return &socket;
      }
    }
  }
  return nullptr;
}

static bool rna_NodeInputs_lookup_string(PointerRNA *ptr, const char *key, PointerRNA *r_ptr)
{
  bNode *node = ptr->data_as<bNode>();
  if (bNodeSocket *socket = find_socket_by_key(*node, SOCK_IN, key)) {
    rna_pointer_create_with_ancestors(*ptr, RNA_NodeSocket, socket, *r_ptr);
    return true;
  }
  return false;
}

static bool rna_NodeOutputs_lookup_string(PointerRNA *ptr, const char *key, PointerRNA *r_ptr)
{
  bNode *node = ptr->data_as<bNode>();
  if (bNodeSocket *socket = find_socket_by_key(*node, SOCK_OUT, key)) {
    rna_pointer_create_with_ancestors(*ptr, RNA_NodeSocket, socket, *r_ptr);
    return true;
  }
  return false;
}

static bool rna_Node_parent_poll(PointerRNA *ptr, PointerRNA value)
{
  bNode *node = ptr->data_as<bNode>();
  bNode *parent = static_cast<bNode *>(value.data);

  /* XXX only Frame node allowed for now,
   * in the future should have a poll function or so to test possible attachment.
   */
  if (!parent->is_frame()) {
    return false;
  }

  if (node->is_frame() && bke::node_is_parent_and_child(*node, *parent)) {
    return false;
  }

  return true;
}

void rna_Node_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

void rna_Node_update_relations(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Node_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_Node_socket_value_update(ID *id, bNode * /*node*/, bContext *C)
{
  BKE_ntree_update_tag_all(reinterpret_cast<bNodeTree *>(id));
  BKE_main_ensure_invariants(*CTX_data_main(C), *id);
}

static void rna_Node_select_set(PointerRNA *ptr, bool value)
{
  bNode *node = ptr->data_as<bNode>();
  bke::node_set_selected(*node, value);
}

static void rna_Node_mute_set(PointerRNA *ptr, bool value)
{
  bNode *node = ptr->data_as<bNode>();
  if (!node->typeinfo->no_muting) {
    SET_FLAG_FROM_TEST(node->flag, value, NODE_MUTED);
  }
}

static void rna_Node_name_set(PointerRNA *ptr, const char *value)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();
  char oldname[sizeof(node->name)];

  /* make a copy of the old name first */
  STRNCPY(oldname, node->name);
  /* set new name */
  STRNCPY_UTF8(node->name, value);

  bke::node_unique_name(*ntree, *node);

  /* fix all the animation data and dynoverrides which may link to this */
  if (Main *bmain = ntree->id.owner_bmain_for_write()) {
    const std::string old_infix = RNA_path_name_to_infix(oldname);
    const std::string new_infix = RNA_path_name_to_infix(node->name);
    BKE_animdata_fix_paths(ntree->id,
                           "nodes",
                           old_infix,
                           new_infix,
                           /*verify_paths=*/true,
                           *bmain);
    bke::dynoverride::fix_rna_paths_rename(*bmain,
                                           ntree->id,
                                           "nodes",
                                           old_infix,
                                           new_infix,
                                           0,
                                           0,
                                           /*verify_paths=*/true,
                                           /*infix_is_name=*/false);
  }
}

static int rna_Node_color_tag_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  return int(bke::node_color_tag(*node));
}

static bool allow_adding_sockets(const bNode &node)
{
  return ELEM(node.type_legacy, NODE_CUSTOM, SH_NODE_SCRIPT);
}

static bool allow_changing_sockets(bNode *node)
{
  return ELEM(node->type_legacy, NODE_CUSTOM, SH_NODE_SCRIPT, CMP_NODE_OUTPUT_FILE);
}

static bNodeSocket *rna_Node_inputs_new(ID *id,
                                        bNode *node,
                                        Main *bmain,
                                        ReportList *reports,
                                        const char *type,
                                        const char *name,
                                        const char *identifier,
                                        const bool use_multi_input)
{
  if (!allow_adding_sockets(*node)) {
    BKE_report(reports, RPT_ERROR, "Cannot add socket to built-in node");
    return nullptr;
  }
  if (identifier == nullptr) {
    /* Use the name as default identifier if no separate identifier is provided. */
    identifier = name;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock = bke::node_add_socket(
      *ntree, *node, SOCK_IN, UString(type), identifier, name);

  if (sock == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to create socket");
  }
  else {
    if (use_multi_input) {
      sock->flag |= SOCK_MULTI_INPUT;
    }
    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }

  return sock;
}

static bNodeSocket *rna_Node_outputs_new(ID *id,
                                         bNode *node,
                                         Main *bmain,
                                         ReportList *reports,
                                         const char *type,
                                         const char *name,
                                         const char *identifier,
                                         const bool use_multi_input)
{
  if (!allow_adding_sockets(*node)) {
    BKE_report(reports, RPT_ERROR, "Cannot add socket to built-in node");
    return nullptr;
  }

  if (use_multi_input) {
    BKE_report(reports, RPT_ERROR, "Output sockets cannot be multi-input");
    return nullptr;
  }

  if (identifier == nullptr) {
    /* Use the name as default identifier if no separate identifier is provided. */
    identifier = name;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock = bke::node_add_socket(
      *ntree, *node, SOCK_OUT, UString(type), identifier, name);

  if (sock == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to create socket");
  }
  else {
    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }

  return sock;
}

static void rna_Node_socket_remove(
    ID *id, bNode *node, Main *bmain, ReportList *reports, bNodeSocket *sock)
{
  if (!allow_changing_sockets(node)) {
    BKE_report(reports, RPT_ERROR, "Unable to remove socket from built-in node");
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);

  if (BLI_findindex(&node->inputs, sock) == -1 && BLI_findindex(&node->outputs, sock) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Unable to locate socket '%s' in node", sock->identifier);
  }
  else {
    bke::node_remove_socket(*ntree, *node, *sock);

    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }
}

static void rna_Node_inputs_clear(ID *id, bNode *node, Main *bmain, ReportList *reports)
{
  if (!allow_changing_sockets(node)) {
    BKE_report(reports, RPT_ERROR, "Unable to remove sockets from built-in node");
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock, *nextsock;

  for (sock = node->inputs.first(); sock; sock = nextsock) {
    nextsock = sock->next;
    bke::node_remove_socket(*ntree, *node, *sock);
  }

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_Node_outputs_clear(ID *id, bNode *node, Main *bmain, ReportList *reports)
{
  if (!allow_changing_sockets(node)) {
    BKE_report(reports, RPT_ERROR, "Unable to remove socket from built-in node");
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock, *nextsock;

  for (sock = node->outputs.first(); sock; sock = nextsock) {
    nextsock = sock->next;
    bke::node_remove_socket(*ntree, *node, *sock);
  }

  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_Node_inputs_move(
    ID *id, bNode *node, Main *bmain, ReportList *reports, int from_index, int to_index)
{
  if (!allow_changing_sockets(node)) {
    BKE_report(reports, RPT_ERROR, "Unable to move sockets in built-in node");
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock;

  if (from_index == to_index) {
    return;
  }
  if (from_index < 0 || to_index < 0) {
    return;
  }

  sock = static_cast<bNodeSocket *>(BLI_findlink(&node->inputs, from_index));
  if (to_index < from_index) {
    bNodeSocket *nextsock = static_cast<bNodeSocket *>(BLI_findlink(&node->inputs, to_index));
    if (nextsock) {
      BLI_remlink(&node->inputs, sock);
      BLI_insertlinkbefore(&node->inputs, nextsock, sock);
    }
  }
  else {
    bNodeSocket *prevsock = static_cast<bNodeSocket *>(BLI_findlink(&node->inputs, to_index));
    if (prevsock) {
      BLI_remlink(&node->inputs, sock);
      BLI_insertlinkafter(&node->inputs, prevsock, sock);
    }
  }

  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_Node_outputs_move(
    ID *id, bNode *node, Main *bmain, ReportList *reports, int from_index, int to_index)
{
  if (!allow_changing_sockets(node)) {
    BKE_report(reports, RPT_ERROR, "Unable to move sockets in built-in node");
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bNodeSocket *sock;

  if (from_index == to_index) {
    return;
  }
  if (from_index < 0 || to_index < 0) {
    return;
  }

  sock = static_cast<bNodeSocket *>(BLI_findlink(&node->outputs, from_index));
  if (to_index < from_index) {
    bNodeSocket *nextsock = static_cast<bNodeSocket *>(BLI_findlink(&node->outputs, to_index));
    if (nextsock) {
      BLI_remlink(&node->outputs, sock);
      BLI_insertlinkbefore(&node->outputs, nextsock, sock);
    }
  }
  else {
    bNodeSocket *prevsock = static_cast<bNodeSocket *>(BLI_findlink(&node->outputs, to_index));
    if (prevsock) {
      BLI_remlink(&node->outputs, sock);
      BLI_insertlinkafter(&node->outputs, prevsock, sock);
    }
  }

  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_Node_width_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNode *node = ptr->data_as<bNode>();
  *min = *softmin = node->typeinfo->minwidth;
  *max = *softmax = node->typeinfo->maxwidth;
}

static void rna_Node_height_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNode *node = ptr->data_as<bNode>();
  *min = *softmin = node->typeinfo->minheight;
  *max = *softmax = node->typeinfo->maxheight;
}

static void rna_Node_dimensions_get(PointerRNA *ptr, float *value)
{
  bNode *node = ptr->data_as<bNode>();
  const float2 dimensions = bke::node_dimensions_get(*node);
  value[0] = dimensions[0];
  value[1] = dimensions[1];
}

/* ******** Node Types ******** */

static void rna_NodeInternalSocketTemplate_name_get(PointerRNA *ptr, char *value)
{
  bke::bNodeSocketTemplate *stemp = static_cast<bke::bNodeSocketTemplate *>(ptr->data);
  strcpy(value, stemp->name);
}

static int rna_NodeInternalSocketTemplate_name_length(PointerRNA *ptr)
{
  bke::bNodeSocketTemplate *stemp = static_cast<bke::bNodeSocketTemplate *>(ptr->data);
  return strlen(stemp->name);
}

static void rna_NodeInternalSocketTemplate_identifier_get(PointerRNA *ptr, char *value)
{
  bke::bNodeSocketTemplate *stemp = static_cast<bke::bNodeSocketTemplate *>(ptr->data);
  strcpy(value, stemp->identifier);
}

static int rna_NodeInternalSocketTemplate_identifier_length(PointerRNA *ptr)
{
  bke::bNodeSocketTemplate *stemp = static_cast<bke::bNodeSocketTemplate *>(ptr->data);
  return strlen(stemp->identifier);
}

static int rna_NodeInternalSocketTemplate_type_get(PointerRNA *ptr)
{
  bke::bNodeSocketTemplate *stemp = static_cast<bke::bNodeSocketTemplate *>(ptr->data);
  return stemp->type;
}

PointerRNA rna_NodeInternal_input_template(StructRNA *srna, int index)
{
  bke::bNodeType *ntype = static_cast<bke::bNodeType *>(RNA_struct_blender_type_get(srna));
  if (ntype && ntype->inputs) {
    bke::bNodeSocketTemplate *stemp = ntype->inputs;
    int i = 0;
    while (i < index && stemp->type >= 0) {
      i++;
      stemp++;
    }
    if (i == index && stemp->type >= 0) {
      PointerRNA ptr = RNA_pointer_create_discrete(nullptr, RNA_NodeInternalSocketTemplate, stemp);
      return ptr;
    }
  }
  return {};
}

PointerRNA rna_NodeInternal_output_template(StructRNA *srna, int index)
{
  bke::bNodeType *ntype = static_cast<bke::bNodeType *>(RNA_struct_blender_type_get(srna));
  if (ntype && ntype->outputs) {
    bke::bNodeSocketTemplate *stemp = ntype->outputs;
    int i = 0;
    while (i < index && stemp->type >= 0) {
      i++;
      stemp++;
    }
    if (i == index && stemp->type >= 0) {
      PointerRNA ptr = RNA_pointer_create_discrete(nullptr, RNA_NodeInternalSocketTemplate, stemp);
      return ptr;
    }
  }
  return {};
}

static bool rna_NodeInternal_poll(StructRNA *srna, bNodeTree *ntree)
{
  bke::bNodeType *ntype = static_cast<bke::bNodeType *>(RNA_struct_blender_type_get(srna));
  const char *disabled_hint;
  return ntype && (!ntype->poll || ntype->poll(ntype, ntree, &disabled_hint));
}

static bool rna_NodeInternal_poll_instance(bNode *node, bNodeTree *ntree)
{
  bke::bNodeType *ntype = node->typeinfo;
  const char *disabled_hint;
  if (ntype->poll_instance) {
    return ntype->poll_instance(node, ntree, &disabled_hint);
  }
  else {
    /* fall back to basic poll function */
    return !ntype->poll || ntype->poll(ntype, ntree, &disabled_hint);
  }
}

static void rna_NodeInternal_update(ID *id, bNode *node, Main *bmain)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

static void rna_NodeInternal_draw_buttons(ID *id, bNode *node, bContext *C, ui::Layout *layout)
{
  if (node->typeinfo->draw_buttons) {
    PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_Node, node);
    node->typeinfo->draw_buttons(*layout, C, &ptr);
  }
}

static void rna_NodeInternal_draw_buttons_ext(ID *id, bNode *node, bContext *C, ui::Layout *layout)
{
  if (node->typeinfo->draw_buttons_ex) {
    PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_Node, node);
    node->typeinfo->draw_buttons_ex(*layout, C, &ptr);
  }
  else if (node->typeinfo->draw_buttons) {
    PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_Node, node);
    node->typeinfo->draw_buttons(*layout, C, &ptr);
  }
}

static StructRNA *rna_NodeCustomGroup_register(Main *bmain,
                                               ReportList *reports,
                                               void *data,
                                               const char *identifier,
                                               StructValidateFunc validate,
                                               StructCallbackFunc call,
                                               StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_NodeCustomGroup, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  bke::node_register_type(*nt);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

static StructRNA *rna_GeometryNodeCustomGroup_register(Main *bmain,
                                                       ReportList *reports,
                                                       void *data,
                                                       const char *identifier,
                                                       StructValidateFunc validate,
                                                       StructCallbackFunc call,
                                                       StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_GeometryNodeCustomGroup, data, identifier, validate, call, free);

  if (!nt) {
    return nullptr;
  }

  nt->type_legacy = NODE_CUSTOM_GROUP;
  nt->ui_class = node_group_ui_class;

  register_node_type_geo_custom_group(nt);

  bke::node_register_type(*nt);

  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

void register_node_type_geo_custom_group(bke::bNodeType *ntype);

static StructRNA *rna_ShaderNodeCustomGroup_register(Main *bmain,
                                                     ReportList *reports,
                                                     void *data,
                                                     const char *identifier,
                                                     StructValidateFunc validate,
                                                     StructCallbackFunc call,
                                                     StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_ShaderNodeCustomGroup, data, identifier, validate, call, free);

  if (!nt) {
    return nullptr;
  }

  nt->type_legacy = NODE_CUSTOM_GROUP;
  nt->ui_class = node_group_ui_class;

  register_node_type_sh_custom_group(nt);

  bke::node_register_type(*nt);

  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

static StructRNA *rna_CompositorNodeCustomGroup_register(Main *bmain,
                                                         ReportList *reports,
                                                         void *data,
                                                         const char *identifier,
                                                         StructValidateFunc validate,
                                                         StructCallbackFunc call,
                                                         StructFreeFunc free)
{
  bke::bNodeType *nt = rna_Node_register_base(
      bmain, reports, RNA_CompositorNodeCustomGroup, data, identifier, validate, call, free);
  if (!nt) {
    return nullptr;
  }

  nt->type_legacy = NODE_CUSTOM_GROUP;
  nt->ui_class = node_group_ui_class;

  register_node_type_cmp_custom_group(nt);

  bke::node_register_type(*nt);

  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return nt->rna_ext.srna;
}

void rna_NodeGroup_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();

  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  DEG_relations_tag_update(bmain);
}

void rna_NodeGroup_node_tree_set(PointerRNA *ptr, const PointerRNA value, ReportList * /*reports*/)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();
  bNodeTree *ngroup = static_cast<bNodeTree *>(value.data);

  const char *disabled_hint = nullptr;
  if (bke::node_group_poll(ntree, ngroup, &disabled_hint)) {
    if (node->id) {
      id_us_min(node->id);
    }
    if (ngroup) {
      id_us_plus(&ngroup->id);
    }

    node->id = &ngroup->id;
  }
}

bool rna_NodeGroup_node_tree_poll(PointerRNA *ptr, const PointerRNA value)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeTree *ngroup = static_cast<bNodeTree *>(value.data);

  /* only allow node trees of the same type as the group node's tree */
  if (ngroup->type != ntree->type) {
    return false;
  }

  const char *disabled_hint = nullptr;
  return bke::node_group_poll(ntree, ngroup, &disabled_hint);
}

PointerRNA rna_Node_paired_output_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();
  const bke::bNodeZoneType &zone_type = *bke::zone_type_by_node_type(node->type_legacy);
  bNode *output_node = zone_type.get_corresponding_output(*ntree, *node);
  PointerRNA ptr_result = RNA_pointer_create_discrete(&ntree->id, RNA_Node, output_node);
  return ptr_result;
}

bool rna_Node_pair_with_output(
    ID *id, bNode *node, bContext *C, ReportList *reports, bNode *output_node)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  const bke::bNodeZoneType &zone_type = *bke::zone_type_by_node_type(node->type_legacy);
  if (output_node->type_legacy != zone_type.output_type) {
    BKE_reportf(
        reports,
        RPT_ERROR,
        "Cannot pair zone input node %s with %s because it does not have the same zone type",
        node->name,
        output_node->name);
    return false;
  }
  for (const bNode *other_input_node : ntree->nodes_by_type(zone_type.input_idname)) {
    if (other_input_node != node) {
      if (zone_type.get_corresponding_output(*ntree, *other_input_node) == output_node) {
        BKE_reportf(reports,
                    RPT_ERROR,
                    "The output node %s is already paired with %s",
                    output_node->name,
                    other_input_node->name);
        return false;
      }
    }
  }
  int &output_node_id = zone_type.get_corresponding_output_id(*node);
  output_node_id = output_node->identifier;

  BKE_ntree_update_tag_node_property(ntree, node);
  BKE_main_ensure_invariants(*CTX_data_main(C), ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  return true;
}

/* ******** Node Socket Types ******** */

static void rna_FrameNode_label_size_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BLF_cache_clear();
  rna_Node_update(bmain, scene, ptr);
}

void rna_ShaderNode_socket_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Node_update(bmain, scene, ptr);
}

void rna_Node_socket_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Node_update(bmain, scene, ptr);
}

static void rna_GroupOutput_is_active_output_set(PointerRNA *ptr, bool value)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode *node = ptr->data_as<bNode>();
  if (value) {
    /* Make sure that no other group output is active at the same time. */
    for (bNode *other_node : ntree->all_nodes()) {
      if (other_node->is_group_output()) {
        other_node->flag &= ~NODE_DO_OUTPUT;
      }
    }
    node->flag |= NODE_DO_OUTPUT;
  }
  else {
    node->flag &= ~NODE_DO_OUTPUT;
  }
}

static void rna_reroute_node_socket_type_set(PointerRNA *ptr, const char *value)
{
  const bNodeTree &ntree = *reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bke::bNodeTreeType *ntree_type = ntree.typeinfo;

  bNode &node = *ptr->data_as<bNode>();

  if (value == nullptr) {
    return;
  }
  bke::bNodeSocketType *socket_type = bke::node_socket_type_find(value);
  if (socket_type == nullptr) {
    return;
  }
  if (socket_type->subtype != PROP_NONE) {
    return;
  }
  if (ntree_type->valid_socket_type && !ntree_type->valid_socket_type(ntree_type, socket_type)) {
    return;
  }
  NodeReroute *storage = static_cast<NodeReroute *>(node.storage);
  STRNCPY(storage->type_idname, value);
}

static void rna_implicit_conversion_node_socket_type_set(PointerRNA *ptr, const char *value)
{
  const bNodeTree &ntree = *reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bke::bNodeTreeType *ntree_type = ntree.typeinfo;

  bNode &node = *ptr->data_as<bNode>();

  if (value == nullptr) {
    return;
  }
  bke::bNodeSocketType *socket_type = bke::node_socket_type_find(value);
  if (socket_type == nullptr) {
    return;
  }
  if (socket_type->subtype != PROP_NONE) {
    return;
  }
  if (ntree_type->valid_socket_type && !ntree_type->valid_socket_type(ntree_type, socket_type)) {
    return;
  }
  NodeImplicitConversion *storage = static_cast<NodeImplicitConversion *>(node.storage);
  STRNCPY(storage->type_idname, value);
}

static int rna_NodeImplicitConversion_data_type_get(PointerRNA *ptr)
{
  const bNode &node = *ptr->data_as<bNode>();
  const NodeImplicitConversion &data = *static_cast<NodeImplicitConversion *>(node.storage);
  const bke::bNodeSocketType *socket_type = bke::node_socket_type_find(data.type_idname);
  return socket_type ? socket_type->type : SOCK_CUSTOM;
}

static void rna_NodeImplicitConversion_data_type_set(PointerRNA *ptr, const int value)
{
  const bke::bNodeSocketType *socket_type = bke::node_socket_type_find_static(value);
  if (socket_type) {
    bNode &node = *ptr->data_as<bNode>();
    NodeImplicitConversion &data = *static_cast<NodeImplicitConversion *>(node.storage);
    STRNCPY(data.type_idname, socket_type->idname.c_str());
  }
}

static Span<EnumPropertyItem> rna_NodeImplicitConversion_data_type_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  bNodeTree &ntree = *id_cast<bNodeTree *>(ptr->owner_id);
  return itemf_function_check(
      rna_enum_node_socket_data_type_items,
      [&](const EnumPropertyItem *item) {
        bke::bNodeSocketType *socket_type = bke::node_socket_type_find_static(item->value);
        if (!socket_type) {
          return false;
        }
        if (ntree.typeinfo->valid_socket_type &&
            !ntree.typeinfo->valid_socket_type(ntree.typeinfo, socket_type))
        {
          return false;
        }
        return true;
      },
      r_items);
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem prop_image_extension_data[] = {
    {SHD_IMAGE_EXTENSION_REPEAT,
     "REPEAT",
     0,
     "Repeat",
     "Cause the image to repeat horizontally and vertically"},
    {SHD_IMAGE_EXTENSION_EXTEND,
     "EXTEND",
     0,
     "Extend",
     "Extend by repeating edge pixels of the image"},
    {SHD_IMAGE_EXTENSION_CLIP,
     "CLIP",
     0,
     "Clip",
     "Clip to image size and set exterior pixels as transparent"},
    {SHD_IMAGE_EXTENSION_MIRROR,
     "MIRROR",
     0,
     "Mirror",
     "Repeatedly flip the image horizontally and vertically"},
};

const Span<EnumPropertyItem> prop_image_extension = prop_image_extension_data;

void rna_def_node_item_array_socket_item_common(rna::StructBuilder srna,
                                                const char *accessor,
                                                const bool add_socket_type,
                                                const bool add_vector_socket_dimensions)
{
  static LinearAllocator<> allocator;

  char name_set_func[128];
  SNPRINTF(name_set_func, "rna_Node_ItemArray_item_name_set<%s>", accessor);

  char item_update_func[128];
  SNPRINTF(item_update_func, "rna_Node_ItemArray_item_update<%s>", accessor);
  const char *item_update_func_ptr = allocator.copy_string(item_update_func).c_str();

  char socket_type_itemf[128];
  SNPRINTF(socket_type_itemf, "rna_Node_ItemArray_socket_type_itemf<%s>", accessor);

  char color_get_func[128];
  SNPRINTF(color_get_func, "rna_Node_ItemArray_item_color_get<%s>", accessor);

  srna.add_string("name")
      .funcs(nullptr, nullptr, allocator.copy_string(name_set_func).c_str())
      .label("Name")
      .name_property()
      .update(NC_NODE | NA_EDITED, item_update_func_ptr);

  if (add_socket_type) {
    srna.add_enum("socket_type")
        .items(rna_enum_node_socket_data_type_items)
        .funcs(nullptr, nullptr, allocator.copy_string(socket_type_itemf).c_str())
        .label("Socket Type")
        .animatable(false)
        .update(NC_NODE | NA_EDITED, item_update_func_ptr);

    if (add_vector_socket_dimensions) {
      srna.add_int("vector_socket_dimensions")
          .sdna("vector_socket_dimensions")
          .range(2, 4)
          .animatable(false)
          .label("Dimensions")
          .description("Dimensions of the vector socket")
          .update(NC_NODE | NA_EDITED, item_update_func_ptr);
    }
  }

  srna.add_float_array("color", 4, PROP_COLOR_GAMMA)
      .funcs(allocator.copy_string(color_get_func).c_str())
      .editable(false)
      .label("Color")
      .description("Color of the corresponding socket type in the node editor");
}

void rna_def_node_item_array_common_functions(rna::StructBuilder srna,
                                              const char *item_name,
                                              const char *accessor_name)
{
  static LinearAllocator<> allocator;

  char remove_call[128];
  SNPRINTF(remove_call, "rna_Node_ItemArray_remove<%s>", accessor_name);
  char clear_call[128];
  SNPRINTF(clear_call, "rna_Node_ItemArray_clear<%s>", accessor_name);
  char move_call[128];
  SNPRINTF(move_call, "rna_Node_ItemArray_move<%s>", accessor_name);

  rna::FunctionBuilder func = srna.add_function("remove",
                                                allocator.copy_string(remove_call).c_str());
  func.description("Remove an item").use_self_id().use_main().use_reports();
  func.add_pointer("item")
      .struct_type(item_name)
      .label("Item")
      .description("The item to remove")
      .never_null()
      .required();

  func = srna.add_function("clear", allocator.copy_string(clear_call).c_str());
  func.description("Remove all items").use_self_id().use_main();

  func = srna.add_function("move", allocator.copy_string(move_call).c_str());
  func.description("Move an item to another position").use_self_id().use_main();
  func.add_int("from_index")
      .label("From Index")
      .description("Index of the item to move")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index for the item")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

void rna_def_node_item_array_new_with_socket_and_name(rna::StructBuilder srna,
                                                      const char *item_name,
                                                      const char *accessor_name)
{
  static LinearAllocator<> allocator;

  char name[128];
  SNPRINTF(name, "rna_Node_ItemArray_new_with_socket_and_name<%s>", accessor_name);

  rna::FunctionBuilder func = srna.add_function("new", allocator.copy_string(name).c_str());
  func.description("Add an item at the end").use_self_id().use_main().use_reports();
  func.add_enum("socket_type")
      .label("Socket Type")
      .description("Socket type of the item")
      .items(rna_enum_node_socket_data_type_items)
      .default_value(SOCK_GEOMETRY)
      .required();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  /* return value */
  func.add_pointer("item")
      .struct_type(item_name)
      .label("Item")
      .description("New item")
      .never_null()
      .function_return();
}

/* -- Common nodes ---------------------------------------------------------- */

static void def_group_input(BlenderRNA * /*brna*/, rna::StructBuilder /*srna*/) {}

static void def_group_output(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_bool("is_active_output")
      .sdna("flag", NODE_DO_OUTPUT)
      .label("Active Output")
      .description("True if this node is used as the active group output")
      .funcs(nullptr, "rna_GroupOutput_is_active_output_set")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void def_group(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("node_tree")
      .sdna("id")
      .struct_type("NodeTree")
      .funcs(nullptr, "rna_NodeGroup_node_tree_set", nullptr, "rna_NodeGroup_node_tree_poll")
      .editable()
      .overridable_library()
      .label("Node Tree")
      .update(NC_NODE | NA_EDITED, "rna_NodeGroup_update");
}

static void def_custom_group(BlenderRNA *brna,
                             const char *struct_name,
                             const char *base_name,
                             const char *ui_name,
                             const char *ui_desc,
                             const char *reg_func)
{
  rna::StructBuilder srna = rna::add_struct(brna, struct_name, base_name);
  srna.label(ui_name).description(ui_desc).sdna("bNode").register_funcs(
      reg_func, "rna_Node_unregister", nullptr);

  def_group(brna, srna);
}

static void def_frame(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("text")
      .sdna("id")
      .struct_type("Text")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Text")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.sdna_from("NodeFrame", "storage").translation_context(BLT_I18NCONTEXT_ID_NODETREE);

  srna.add_bool("shrink")
      .sdna("flag", NODE_FRAME_SHRINK)
      .default_value(true)
      .label("Shrink")
      .description("Shrink the frame to minimal bounding box")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_int("label_size")
      .sdna("label_size")
      .range(8, 64)
      .default_value(20)
      .label("Label Font Size")
      .description("Font size to use for displaying the label")
      .update(NC_NODE | ND_DISPLAY, "rna_FrameNode_label_size_update");
}

void def_math(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("operation")
      .sdna("custom1")
      .items(rna_enum_node_math_items)
      .label("Operation")
      .translation_context(BLT_I18NCONTEXT_ID_NODETREE)
      .update(NC_NODE | NA_EDITED, "rna_ShaderNode_socket_update")
      .animatable(false);

  srna.add_bool("use_clamp")
      .sdna("custom2", SHD_MATH_CLAMP)
      .label("Clamp")
      .description("Clamp result of the node to 0.0 to 1.0 range")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void def_time(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("curve")
      .sdna("storage")
      .struct_type("CurveMapping")
      .label("Curve")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void def_rgb_curve(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("mapping")
      .sdna("storage")
      .struct_type("CurveMapping")
      .label("Mapping")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void def_colorramp(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("color_ramp")
      .sdna("storage")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void def_mix_rgb(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("blend_type")
      .sdna("custom1")
      .items(rna_enum_ramp_blend_items)
      .label("Blending Mode")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("use_alpha")
      .sdna("custom2", SHD_MIXRGB_USE_ALPHA)
      .label("Alpha")
      .description("Include alpha of second input in this operation")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("use_clamp")
      .sdna("custom2", SHD_MIXRGB_CLAMP)
      .label("Clamp")
      .description("Clamp result of the node to 0.0 to 1.0 range")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

/* -- Compositor Nodes ------------------------------------------------------ */

static void def_cmp_cryptomatte_entry(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CryptomatteEntry");
  srna.sdna("CryptomatteEntry");

  srna.add_float("encoded_hash").editable(false).sdna("encoded_hash");

  srna.add_string("name").editable(false).label("Name").name_property();
}

/* -- Geometry Nodes --------------------------------------------------------- */

void def_common_zone_input(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("paired_output")
      .struct_type("Node")
      .editable(false)
      .funcs("rna_Node_paired_output_get")
      .label("Paired Output")
      .description("Zone output node that this input node is paired with");

  rna::FunctionBuilder func = srna.add_function("pair_with_output", "rna_Node_pair_with_output");
  func.description("Pair a zone input node with an output node.")
      .use_self_id()
      .use_reports()
      .use_context();
  func.add_pointer("output_node")
      .struct_type("NodeInternal")
      .label("Output Node")
      .description("Zone output node to pair with")
      .required();
  /* return value */
  func.add_bool("result")
      .label("Result")
      .description("True if pairing the node was successful")
      .function_return();
}

static void def_closure_input(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.sdna_from("NodeClosureInput", "storage");

  def_common_zone_input(brna, srna);
}

static void rna_def_closure_input_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeClosureInputItem");
  srna.label("Closure Input Item").sdna("NodeClosureInputItem");

  rna_def_node_item_array_socket_item_common(srna, "ClosureInputItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(
          nullptr, nullptr, "rna_Node_ItemArray_structure_type_itemf<ClosureInputItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<ClosureInputItemsAccessor>");
}

static void rna_def_closure_input_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeClosureInputItems");
  srna.label("Closure Input Items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeClosureInputItem", "ClosureInputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeClosureInputItem", "ClosureInputItemsAccessor");
}

static void rna_def_closure_output_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeClosureOutputItem");
  srna.label("Closure Output Item").sdna("NodeClosureOutputItem");

  rna_def_node_item_array_socket_item_common(srna, "ClosureOutputItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(
          nullptr, nullptr, "rna_Node_ItemArray_structure_type_itemf<ClosureOutputItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<ClosureOutputItemsAccessor>");
}

static void rna_def_closure_output_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeClosureOutputItems");
  srna.label("Closure Output Items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeClosureOutputItem", "ClosureOutputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeClosureOutputItem", "ClosureOutputItemsAccessor");
}

static void def_closure_output(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_closure_input_item(brna);
  rna_def_closure_input_items(brna);

  rna_def_closure_output_item(brna);
  rna_def_closure_output_items(brna);

  srna.sdna_from("NodeClosureOutput", "storage");

  srna.add_collection("input_items")
      .sdna("input_items.items", "input_items.items_num")
      .struct_type("NodeClosureInputItem")
      .srna("NodeClosureInputItems");

  srna.add_collection("output_items")
      .sdna("output_items.items", "output_items.items_num")
      .struct_type("NodeClosureOutputItem")
      .srna("NodeClosureOutputItems");

  srna.add_int("active_input_index", PROP_UNSIGNED)
      .sdna("input_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_int("active_output_index", PROP_UNSIGNED)
      .sdna("output_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_bool("define_signature")
      .sdna("flag", NODE_CLOSURE_FLAG_DEFINE_SIGNATURE)
      .label("Define Signature")
      .description("This zone defines a closure signature that should be used by other nodes")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_evaluate_closure_input_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeEvaluateClosureInputItem");
  srna.label("Input Item");

  rna_def_node_item_array_socket_item_common(srna, "EvaluateClosureInputItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(nullptr,
             nullptr,
             "rna_Node_ItemArray_structure_type_itemf<EvaluateClosureInputItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED,
              "rna_Node_ItemArray_item_update<EvaluateClosureInputItemsAccessor>");
}

static void rna_def_evaluate_closure_input_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeEvaluateClosureInputItems");
  srna.label("Input Items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeEvaluateClosureInputItem", "EvaluateClosureInputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeEvaluateClosureInputItem", "EvaluateClosureInputItemsAccessor");
}

static void rna_def_evaluate_closure_output_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeEvaluateClosureOutputItem");
  srna.label("Output Item");

  rna_def_node_item_array_socket_item_common(srna, "EvaluateClosureOutputItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(nullptr,
             nullptr,
             "rna_Node_ItemArray_structure_type_itemf<EvaluateClosureOutputItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED,
              "rna_Node_ItemArray_item_update<EvaluateClosureOutputItemsAccessor>");
}

static void rna_def_evaluate_closure_output_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeEvaluateClosureOutputItems");
  srna.label("Output Items").sdna("bNode");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeEvaluateClosureOutputItem", "EvaluateClosureOutputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeEvaluateClosureOutputItem", "EvaluateClosureOutputItemsAccessor");
}

static void def_evaluate_closure(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_evaluate_closure_input_item(brna);
  rna_def_evaluate_closure_input_items(brna);

  rna_def_evaluate_closure_output_item(brna);
  rna_def_evaluate_closure_output_items(brna);

  srna.sdna_from("NodeEvaluateClosure", "storage");

  srna.add_collection("input_items")
      .sdna("input_items.items", "input_items.items_num")
      .struct_type("NodeEvaluateClosureInputItem")
      .label("Input Items")
      .srna("NodeEvaluateClosureInputItems");

  srna.add_collection("output_items")
      .sdna("output_items.items", "output_items.items_num")
      .struct_type("NodeEvaluateClosureOutputItem")
      .label("Output Items")
      .srna("NodeEvaluateClosureOutputItems");

  srna.add_int("active_input_index", PROP_UNSIGNED)
      .sdna("input_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_int("active_output_index", PROP_UNSIGNED)
      .sdna("output_items.active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_bool("define_signature")
      .sdna("flag", NODE_EVALUATE_CLOSURE_FLAG_DEFINE_SIGNATURE)
      .label("Define Signature")
      .description("This node defines a closure signature that should be used by other nodes")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE, "rna_Node_update");

  srna.add_enum("closure_socket_type")
      .items(rna_enum_socket_closure_type_items)
      .label("Closure Socket Type")
      .description("Built-in closure to show on the closure input")
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_combine_bundle_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeCombineBundleItem");
  srna.label("Combine Bundle Item");

  rna_def_node_item_array_socket_item_common(srna, "CombineBundleItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(
          nullptr, nullptr, "rna_Node_ItemArray_structure_type_itemf<CombineBundleItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<CombineBundleItemsAccessor>");
}

static void rna_def_combine_bundle_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeCombineBundleItems");
  srna.sdna("bNode").label("Items").description("Collection of combine bundle items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeCombineBundleItem", "CombineBundleItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeCombineBundleItem", "CombineBundleItemsAccessor");
}

static void def_combine_bundle(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_combine_bundle_item(brna);
  rna_def_combine_bundle_items(brna);

  srna.sdna_from("NodeCombineBundle", "storage");

  srna.add_collection("bundle_items")
      .sdna("items", "items_num")
      .struct_type("NodeCombineBundleItem")
      .label("Items")
      .srna("NodeCombineBundleItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_bool("define_signature")
      .sdna("flag", NODE_COMBINE_BUNDLE_FLAG_DEFINE_SIGNATURE)
      .label("Define Signature")
      .description("This node defines a bundle signature that should be used by other nodes")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_separate_bundle_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeSeparateBundleItem");
  srna.label("Separate Bundle Item");

  rna_def_node_item_array_socket_item_common(srna, "SeparateBundleItemsAccessor", true);

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .funcs(
          nullptr, nullptr, "rna_Node_ItemArray_structure_type_itemf<SeparateBundleItemsAccessor>")
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_ItemArray_item_update<SeparateBundleItemsAccessor>");
}

static void rna_def_separate_bundle_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeSeparateBundleItems");
  srna.sdna("bNode").label("Items").description("Collection of separate bundle items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeSeparateBundleItem", "SeparateBundleItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeSeparateBundleItem", "SeparateBundleItemsAccessor");
}

static void def_separate_bundle(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_separate_bundle_item(brna);
  rna_def_separate_bundle_items(brna);

  srna.sdna_from("NodeSeparateBundle", "storage");

  srna.add_collection("bundle_items")
      .sdna("items", "items_num")
      .struct_type("NodeSeparateBundleItem")
      .label("Items")
      .srna("NodeSeparateBundleItems");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE);

  srna.add_bool("define_signature")
      .sdna("flag", NODE_SEPARATE_BUNDLE_FLAG_DEFINE_SIGNATURE)
      .label("Define Signature")
      .description("This node defines a bundle signature that should be used by other nodes")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE, "rna_Node_update");
}

static void rna_def_shader_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderNode", "NodeInternal");
  srna.label("Shader Node")
      .description("Material shader node")
      .sdna("bNode")
      .register_funcs("rna_ShaderNode_register", "rna_Node_unregister", nullptr);
}

static void rna_def_compositor_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CompositorNode", "NodeInternal");
  srna.label("Compositor Node")
      .sdna("bNode")
      .register_funcs("rna_CompositorNode_register", "rna_Node_unregister", nullptr);

  def_cmp_cryptomatte_entry(brna);
}

static void rna_def_texture_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextureNode", "NodeInternal");
  srna.label("Texture Node")
      .sdna("bNode")
      .register_funcs("rna_TextureNode_register", "rna_Node_unregister", nullptr);
}

static void rna_def_geometry_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNode", "NodeInternal");
  srna.label("Geometry Node")
      .sdna("bNode")
      .register_funcs("rna_GeometryNode_register", "rna_Node_unregister", nullptr);
}

static void rna_def_function_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FunctionNode", "NodeInternal");
  srna.label("Function Node")
      .sdna("bNode")
      .register_funcs("rna_FunctionNode_register", "rna_Node_unregister", nullptr);
}

/* -------------------------------------------------------------------------- */

static void def_reroute(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeReroute", "storage");

  srna.add_string("socket_idname")
      .sdna("type_idname")
      .funcs(nullptr, nullptr, "rna_reroute_node_socket_type_set")
      .label("Type of socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_implicit_conversion(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeImplicitConversion", "storage");

  srna.add_string("socket_idname")
      .sdna("type_idname")
      .funcs(nullptr, nullptr, "rna_implicit_conversion_node_socket_type_set")
      .label("Type of socket")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum("data_type")
      .items(rna_enum_node_socket_data_type_items)
      .funcs("rna_NodeImplicitConversion_data_type_get",
             "rna_NodeImplicitConversion_data_type_set",
             "rna_NodeImplicitConversion_data_type_itemf")
      .default_value(SOCK_RGBA)
      .label("Data Type")
      .animatable(false)
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_comment(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeComment", "storage");

  srna.add_string("text")
      .label("Text")
      .description("Text to show in the node")
      .textedit_update()
      .update(NC_NODE | NA_EDITED);
}

static void rna_def_internal_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeInternalSocketTemplate");
  srna.label("Socket Template").description("Type and default value of a node socket");

  srna.add_string("name")
      .funcs("rna_NodeInternalSocketTemplate_name_get",
             "rna_NodeInternalSocketTemplate_name_length")
      .label("Name")
      .description("Name of the socket")
      .editable(false);

  srna.add_string("identifier")
      .funcs("rna_NodeInternalSocketTemplate_identifier_get",
             "rna_NodeInternalSocketTemplate_identifier_length")
      .label("Identifier")
      .description("Identifier of the socket")
      .editable(false);

  srna.add_enum("type")
      .funcs("rna_NodeInternalSocketTemplate_type_get")
      .items(rna_enum_node_socket_type_items)
      .label("Type")
      .description("Data type of the socket")
      .editable(false);

  /* XXX Workaround: Registered functions are not exposed in python by bpy,
   * it expects them to be registered from python and use the native implementation.
   *
   * However, the standard node types are not registering these functions from python,
   * so in order to call them in py scripts we need to overload and
   * replace them with plain C callbacks.
   * This type provides a usable basis for node types defined in C.
   */

  srna = rna::add_struct(brna, "NodeInternal", "Node");
  srna.sdna("bNode");

  /* poll */
  rna::FunctionBuilder func = srna.add_function("poll", "rna_NodeInternal_poll");
  func.description("If non-null output is returned, the node type can be added to the tree")
      .use_self_type();
  func.add_bool("visible").label("").function_return();
  func.add_pointer("node_tree").struct_type("NodeTree").label("Node Tree").required();

  func = srna.add_function("poll_instance", "rna_NodeInternal_poll_instance");
  func.description("If non-null output is returned, the node can be added to the tree");
  func.add_bool("visible").label("").function_return();
  func.add_pointer("node_tree").struct_type("NodeTree").label("Node Tree").required();

  /* update */
  func = srna.add_function("update", "rna_NodeInternal_update");
  func.description("Update on node graph topology changes (adding or removing nodes and links)")
      .use_self_id()
      .use_main()
      .allow_write();

  /* draw buttons */
  func = srna.add_function("draw_buttons", "rna_NodeInternal_draw_buttons");
  func.description("Draw node buttons").use_self_id();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();

  /* draw buttons extended */
  func = srna.add_function("draw_buttons_ext", "rna_NodeInternal_draw_buttons_ext");
  func.description("Draw node buttons in the sidebar").use_self_id();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();
}

static void rna_def_node_sockets_api(BlenderRNA *brna,
                                     rna::CollectionPropertyBuilder cprop,
                                     int in_out)
{
  const char *structtype = (in_out == SOCK_IN ? "NodeInputs" : "NodeOutputs");
  const char *uiname = (in_out == SOCK_IN ? "Node Inputs" : "Node Outputs");
  const char *newfunc = (in_out == SOCK_IN ? "rna_Node_inputs_new" : "rna_Node_outputs_new");
  const char *clearfunc = (in_out == SOCK_IN ? "rna_Node_inputs_clear" : "rna_Node_outputs_clear");
  const char *movefunc = (in_out == SOCK_IN ? "rna_Node_inputs_move" : "rna_Node_outputs_move");

  cprop.srna(structtype);
  rna::StructBuilder srna = rna::add_struct(brna, structtype);
  srna.sdna("bNode").label(uiname).description("Collection of Node Sockets");

  rna::FunctionBuilder func = srna.add_function("new", newfunc);
  func.description("Add a socket to this node").use_self_id().use_main().use_reports();
  func.add_string("type").label("Type").description("Data type").maxlength(MAX_NAME).required();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_string("identifier")
      .label("Identifier")
      .description("Unique socket identifier")
      .maxlength(MAX_NAME);
  func.add_bool("use_multi_input")
      .label("")
      .description("Make the socket multi-input (valid for inputs only)");
  /* return value */
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("")
      .description("New socket")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Node_socket_remove");
  func.description("Remove a socket from this node").use_self_id().use_main().use_reports();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("")
      .description("The socket to remove")
      .required();

  func = srna.add_function("clear", clearfunc);
  func.description("Remove all sockets from this node").use_self_id().use_main().use_reports();

  func = srna.add_function("move", movefunc);
  func.description("Move a socket to another position").use_self_id().use_main().use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index of the socket to move")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index for the socket")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

static void rna_def_node_panel_state(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodePanelState");
  srna.sdna("bNodePanelState")
      .label("Node Panel State")
      .description("Expansion state of a panel in a node");

  srna.add_int("identifier")
      .sdna("identifier")
      .editable(false)
      .label("Identifier")
      .description("Unique identifier matching the panel's persistent_uid");

  srna.add_bool("is_collapsed")
      .sdna("flag", NODE_PANEL_COLLAPSED)
      .label("Is Collapsed")
      .description("Whether the panel is collapsed")
      .no_deg_update()
      .update(NC_NODE | ND_DISPLAY);
}

static void rna_def_node(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem warning_propagation_items[] = {
      {NODE_WARNING_PROPAGATION_ALL,
       "ALL",
       0,
       "All Messages",
       "Propagate every info, error, and warning message upstream"},
      {NODE_WARNING_PROPAGATION_ONLY_ERRORS_AND_WARNINGS,
       "ERRORS_AND_WARNINGS",
       0,
       "Errors and Warnings",
       "Propagate only error and warning messages upstream"},
      {NODE_WARNING_PROPAGATION_ONLY_ERRORS,
       "ERRORS",
       0,
       "Errors",
       "Propagate only error messages upstream"},
      {NODE_WARNING_PROPAGATION_NONE, "NONE", 0, "None", "Do not propagate any messages upstream"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Node");
  srna.label("Node")
      .description("Node in a node tree")
      .sdna("bNode")
      .icon(ICON_NODE)
      .refine_func("rna_Node_refine")
      .path_func("rna_Node_path")
      .register_funcs("rna_Node_register", "rna_Node_unregister", nullptr)
      .idprops_func("rna_Node_idprops")
      .system_idprops_func("rna_Node_system_idprops");

  srna.add_string("type")
      .funcs("rna_node_type_get", "rna_node_type_length")
      .editable(false)
      .label("Type")
      .description("Legacy unique node type identifier, redundant with bl_idname property");

  srna.add_float_array("location", 2, PROP_XYZ)
      .funcs("rna_Node_location_get", "rna_Node_location_set")
      .range(-1000000.0f, 1000000.0f)
      .label("Location")
      .description("Location of the node within its parent frame")
      .update(NC_NODE, "rna_Node_update");

  srna.add_float_array("location_absolute", 2, PROP_XYZ)
      .sdna("location")
      .range(-1000000.0f, 1000000.0f)
      .label("Absolute Location")
      .description("Location of the node in the entire canvas")
      .update(NC_NODE, "rna_Node_update");

  srna.add_float("width", PROP_XYZ)
      .sdna("width")
      .funcs(nullptr, nullptr, "rna_Node_width_range")
      .label("Width")
      .description("Width of the node")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_float("height", PROP_XYZ)
      .sdna("height")
      .funcs(nullptr, nullptr, "rna_Node_height_range")
      .label("Height")
      .description(
          "Height of the node. This property holds true data only under certain circumstances, "
          "e.g. for a Frame node after the node graph was displayed. For most types of nodes, "
          "the displayed height is based on the node's contents and not reflected in this "
          "property.")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_float_array("dimensions", 2, PROP_XYZ_LENGTH)
      .funcs("rna_Node_dimensions_get")
      .label("Dimensions")
      .description("Absolute bounding box dimensions of the node after it was displayed")
      .editable(false);

  srna.add_string("name")
      .label("Name")
      .description("Unique node identifier")
      .name_property()
      .funcs(nullptr, nullptr, "rna_Node_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_string("label")
      .sdna("label")
      .label("Label")
      .description("Optional custom node label")
      .update(NC_NODE | ND_DISPLAY);

  prop =
      srna.add_collection("inputs")
          .sdna("inputs")
          .funcs(
              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "rna_NodeInputs_lookup_string")
          .struct_type("NodeSocket")
          .overridable_library()
          .label("Inputs")
          .hide_from_ui_workaround();
  rna_def_node_sockets_api(brna, prop, SOCK_IN);

  prop = srna.add_collection("outputs")
             .sdna("outputs")
             .funcs(nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    "rna_NodeOutputs_lookup_string")
             .struct_type("NodeSocket")
             .overridable_library()
             .label("Outputs")
             .hide_from_ui_workaround();
  rna_def_node_sockets_api(brna, prop, SOCK_OUT);

  srna.add_collection("panel_states")
      .sdna("panel_states_array", "num_panel_states")
      .struct_type("NodePanelState")
      .editable(false)
      .label("Panel States")
      .description("Expansion state of each panel in the node");

  srna.add_collection("internal_links")
      .funcs("rna_Node_internal_links_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .struct_type("NodeInternalLink")
      .label("Internal Links")
      .description("Internal input-to-output connections for muting");

  srna.add_pointer("parent")
      .sdna("parent")
      .funcs(nullptr, "rna_Node_parent_set", nullptr, "rna_Node_parent_poll")
      .editable()
      .no_ownership()
      .override_no_comparison()
      .struct_type("Node")
      .label("Parent")
      .description("Parent this node is attached to, e.g. a Frame node");

  srna.add_enum("warning_propagation")
      .items(warning_propagation_items)
      .label("Warning Propagation")
      .description(
          "The kinds of messages that should be propagated from this node to the parent group "
          "node")
      .update("rna_Node_update");

  srna.add_bool("use_custom_color")
      .sdna("flag", NODE_CUSTOM_COLOR)
      .animatable(false)
      .label("Custom Color")
      .description("Use custom color for the node")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .range(0.0f, 1.0f)
      .label("Color")
      .description("Custom color of the node body")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_enum("color_tag")
      .items(rna_enum_node_color_tag_items)
      .funcs("rna_Node_color_tag_get")
      .label("Color Tag")
      .description("Node header color tag")
      .editable(false);

  srna.add_bool("select")
      .sdna("flag", SELECT)
      .funcs(nullptr, "rna_Node_select_set")
      .label("Select")
      .description("Node selection state")
      .update(NC_NODE | NA_SELECTED);

  srna.add_bool("show_options")
      .sdna("flag", NODE_OPTIONS)
      .label("Show Options")
      .description(
          "Whether the node options are visible, e.g. the selected data-block of a node group "
          "node")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("show_preview")
      .sdna("flag", NODE_PREVIEW)
      .label("Show Preview")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("hide")
      .sdna("flag", NODE_COLLAPSED)
      .label("Collapse")
      .description("Node collapsed state")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("mute")
      .sdna("flag", NODE_MUTED)
      .funcs(nullptr, "rna_Node_mute_set")
      .animatable(false)
      .label("Mute")
      .update("rna_Node_update");

  srna.add_bool("show_texture")
      .sdna("flag", NODE_ACTIVE_TEXTURE)
      .label("Show Texture")
      .description("Display node in viewport textured shading mode")
      .update("rna_Node_update");

  /* generic property update function */
  rna::FunctionBuilder func = srna.add_function("socket_value_update",
                                                "rna_Node_socket_value_update");
  func.description("Update after property changes").use_self_id();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();

  func = srna.add_function("is_registered_node_type", "rna_Node_is_registered_node_type");
  func.description("True if a registered node type").use_self_type();
  func.add_bool("result").label("Result").function_return();

  /* registration */
  srna.add_string("bl_idname")
      .funcs("rna_Node_bl_idname_get", "rna_Node_bl_idname_length", "rna_Node_bl_idname_set")
      .registerable()
      .label("ID Name");

  srna.add_string("bl_label")
      .funcs("rna_Node_bl_label_get", "rna_Node_bl_label_length", "rna_Node_bl_label_set")
      .registerable()
      .label("Label")
      .description("The node label");

  srna.add_string("bl_description", PROP_TRANSLATION)
      .funcs("rna_Node_bl_description_get",
             "rna_Node_bl_description_length",
             "rna_Node_bl_description_set")
      .registerable_optional();

  srna.add_enum("bl_icon")
      .sdna("typeinfo->ui_icon")
      .items(rna_enum_icon_items)
      .default_value(ICON_NODE)
      .registerable_optional()
      .label("Icon")
      .description("The node icon");

  srna.add_string("bl_static_type")
      .funcs("rna_node_type_get", "rna_node_type_length")
      .editable(false)
      .label("Static Type")
      .description("Legacy unique node type identifier, redundant with bl_idname property");

  /* type-based size properties */
  srna.add_float("bl_width_default", PROP_UNSIGNED)
      .sdna("typeinfo->default_width")
      .registerable_optional()
      .label("Default Width")
      .description("Default width of the node when it is created");

  srna.add_float("bl_width_min", PROP_UNSIGNED)
      .sdna("typeinfo->minwidth")
      .registerable_optional()
      .label("Minimum Width")
      .description("When changing the node's size, it has at least this width");

  srna.add_float("bl_width_max", PROP_UNSIGNED)
      .sdna("typeinfo->maxwidth")
      .registerable_optional()
      .label("Maximum Width")
      .description("When changing the node's size, it can have at most this width");

  srna.add_float("bl_height_default", PROP_UNSIGNED)
      .sdna("typeinfo->height")
      .registerable_optional()
      .label("Default Height")
      .description("Default height of the node when it is created (mostly unused, see Height)");

  srna.add_float("bl_height_min", PROP_UNSIGNED)
      .sdna("typeinfo->minheight")
      .registerable_optional()
      .label("Minimum Height")
      .description(
          "When changing the node's size, it has at least this height (mostly unused, see "
          "Height)");

  srna.add_float("bl_height_max", PROP_UNSIGNED)
      .sdna("typeinfo->maxheight")
      .registerable_optional()
      .label("Maximum Height")
      .description(
          "When changing the node's size, it can have at most this height "
          "(mostly unused, see Height)");

  /* poll */
  func = srna.add_function("poll");
  func.description("If non-null output is returned, the node type can be added to the tree")
      .no_self()
      .registerable();
  func.add_bool("visible").label("").function_return();
  func.add_pointer("node_tree").struct_type("NodeTree").label("Node Tree").required();

  func = srna.add_function("poll_instance");
  func.description("If non-null output is returned, the node can be added to the tree")
      .registerable_optional();
  func.add_bool("visible").label("").function_return();
  func.add_pointer("node_tree").struct_type("NodeTree").label("Node Tree").required();

  /* update */
  func = srna.add_function("update");
  func.description("Update on node graph topology changes (adding or removing nodes and links)")
      .use_self_id()
      .registerable_optional()
      .allow_write();

  /* insert_link */
  func = srna.add_function("insert_link");
  func.description("Handle creation of a link to or from the node")
      .use_self_id()
      .registerable_optional()
      .allow_write();
  func.add_pointer("link")
      .struct_type("NodeLink")
      .label("Link")
      .description("Node link that will be inserted")
      .never_null()
      .required();

  /* init */
  func = srna.add_function("init");
  func.description("Initialize a new instance of this node").registerable_optional().allow_write();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();

  /* copy */
  func = srna.add_function("copy");
  func.description("Initialize a new instance of this node from an existing node")
      .registerable_optional()
      .allow_write();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Existing node to copy")
      .never_null()
      .required();

  /* free */
  func = srna.add_function("free");
  func.description("Clean up node on removal").registerable_optional().allow_write();

  /* draw buttons */
  func = srna.add_function("draw_buttons");
  func.description("Draw node buttons").registerable_optional();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();

  /* draw buttons extended */
  func = srna.add_function("draw_buttons_ext");
  func.description("Draw node buttons in the sidebar").registerable_optional();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();

  /* dynamic label */
  func = srna.add_function("draw_label");
  func.description("Returns a dynamic label string").registerable_optional();
  func.add_string("label")
      .label("Label")
      .buffer(MAX_NAME) /* needed for string return value */
      .function_output();

  func = srna.add_function("debug_zone_body_lazy_function_graph",
                           "rna_NodeTree_debug_zone_body_lazy_function_graph");
  func.description("Get the internal lazy-function graph for the body of this zone")
      .use_self_id()
      .use_context();
  func.add_string("dot_graph")
      .label("Dot Graph")
      .description("Graph in dot format")
      .maxlength(INT32_MAX)
      .allocated()
      .never_null(false)
      .function_output();

  func = srna.add_function("debug_zone_lazy_function_graph",
                           "rna_NodeTree_debug_zone_lazy_function_graph");
  func.description("Get the internal lazy-function graph for this zone")
      .use_self_id()
      .use_context();
  func.add_string("dot_graph")
      .label("Dot Graph")
      .description("Graph in dot format")
      .maxlength(INT32_MAX)
      .allocated()
      .never_null(false)
      .function_output();
}

static void rna_def_node_internal_link(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeInternalLink");
  srna.label("Node Internal Link")
      .description("Internal link used by muted nodes to connect input to output sockets");

  srna.add_pointer("from_socket")
      .struct_type("NodeSocket")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .funcs("rna_NodeInternalLink_from_socket_get")
      .label("From Socket");

  srna.add_pointer("to_socket")
      .struct_type("NodeSocket")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .funcs("rna_NodeInternalLink_to_socket_get")
      .label("To Socket");
}

static void rna_def_node_link(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeLink");
  srna.label("NodeLink")
      .description("Link between nodes in a node tree")
      .sdna("bNodeLink")
      .icon(ICON_NODE);

  srna.add_bool("is_valid")
      .sdna("flag", NODE_LINK_VALID)
      .label("Valid")
      .description("Link is valid")
      .update(NC_NODE | NA_EDITED);

  srna.add_bool("is_muted")
      .sdna("flag", NODE_LINK_MUTED)
      .label("Muted")
      .description("Link is muted and can be ignored")
      .update(NC_NODE | NA_EDITED);

  srna.add_pointer("from_node")
      .sdna("fromnode")
      .struct_type("Node")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .label("From node");

  srna.add_pointer("to_node")
      .sdna("tonode")
      .struct_type("Node")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .label("To node");

  srna.add_pointer("from_socket")
      .sdna("fromsock")
      .struct_type("NodeSocket")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .label("From socket");

  srna.add_pointer("to_socket")
      .sdna("tosock")
      .struct_type("NodeSocket")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .label("To socket");

  srna.add_bool("is_hidden")
      .funcs("rna_NodeLink_is_hidden_get")
      .editable(false)
      .override_no_comparison()
      .label("Is Hidden")
      .description("Link is hidden due to invisible sockets");

  srna.add_int("multi_input_sort_id", PROP_UNSIGNED)
      .editable(false)
      .label("Multi Input Sort ID")
      .description(
          "Used to sort multiple links coming into the same input. The highest ID is at the top.");

  rna::FunctionBuilder func = srna.add_function("swap_multi_input_sort_id",
                                                "rna_NodeLink_swap_multi_input_sort_id");
  func.description("Swap the order of two links connected to the same multi-input socket")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_pointer("other")
      .struct_type("NodeLink")
      .label("Other")
      .description("The other link. Must link to the same multi-input socket.")
      .never_null()
      .required();
}

static void rna_def_nodetree_nodes_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("Nodes");
  rna::StructBuilder srna = rna::add_struct(brna, "Nodes");
  srna.sdna("bNodeTree").label("Nodes").description("Collection of Nodes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeTree_node_new");
  func.description("Add a node to this node tree").use_context().use_reports();
  /* XXX warning note should eventually be removed,
   * added this here to avoid frequent confusion with API changes from "type" to "bl_idname"
   */
  func.add_string("type")
      .label("Type")
      .description(
          "Type of node to add (Warning: should be same as node.bl_idname, not node.type!)")
      .maxlength(MAX_NAME)
      .required();
  /* return value */
  func.add_pointer("node")
      .struct_type("Node")
      .label("")
      .description("New node")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_NodeTree_node_remove");
  func.description("Remove a node from this node tree").use_main().use_reports();
  func.add_pointer("node")
      .struct_type("Node")
      .label("")
      .description("The node to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_NodeTree_node_clear");
  func.description("Remove all nodes from this node tree").use_main().use_reports();

  srna.add_pointer("active")
      .struct_type("Node")
      .funcs("rna_NodeTree_active_node_get", "rna_NodeTree_active_node_set")
      .editable()
      .never_unlink()
      .label("Active Node")
      .description("Active node in this tree")
      .update(NC_SCENE | ND_OB_ACTIVE, "rna_NodeTree_update");
}

static void rna_def_nodetree_link_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("NodeLinks");
  rna::StructBuilder srna = rna::add_struct(brna, "NodeLinks");
  srna.sdna("bNodeTree").label("Node Links").description("Collection of Node Links");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NodeTree_link_new");
  func.description("Add a node link to this node tree").use_main().use_reports();
  func.add_pointer("input")
      .struct_type("NodeSocket")
      .label("")
      .description("The input socket")
      .never_null()
      .required();
  func.add_pointer("output")
      .struct_type("NodeSocket")
      .label("")
      .description("The output socket")
      .never_null()
      .required();
  func.add_bool("verify_limits")
      .label("Verify Limits")
      .description("Remove existing links if connection limit is exceeded")
      .default_value(true);
  func.add_bool("handle_dynamic_sockets")
      .label("Handle Dynamic Sockets")
      .description("Handle node specific features like virtual sockets");
  /* return */
  func.add_pointer("link")
      .struct_type("NodeLink")
      .label("")
      .description("New node link")
      .function_return();

  func = srna.add_function("remove", "rna_NodeTree_link_remove");
  func.description("remove a node link from the node tree").use_main().use_reports();
  func.add_pointer("link")
      .struct_type("NodeLink")
      .label("")
      .description("The node link to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_NodeTree_link_clear");
  func.description("remove all node links from the node tree").use_main().use_reports();
}

static void rna_def_nodetree(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem static_type_items[] = {
      {NTREE_UNDEFINED,
       "UNDEFINED",
       ICON_QUESTION,
       "Undefined",
       "Undefined type of nodes (can happen e.g. when a linked node tree goes missing)"},
      {NTREE_CUSTOM, "CUSTOM", ICON_NONE, "Custom", "Custom nodes"},
      {NTREE_SHADER, "SHADER", ICON_MATERIAL, "Shader", "Shader nodes"},
      {NTREE_TEXTURE, "TEXTURE", ICON_TEXTURE, "Texture", "Texture nodes"},
      {NTREE_COMPOSIT, "COMPOSITING", ICON_RENDERLAYERS, "Compositing", "Compositing nodes"},
      {NTREE_GEOMETRY, "GEOMETRY", ICON_GEOMETRY_NODES, "Geometry", "Geometry nodes"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "NodeTree", "ID");
  srna.label("Node Tree")
      .description(
          "Node tree consisting of linked nodes used for shading, textures and compositing")
      .sdna("bNodeTree")
      .icon(ICON_NODETREE)
      .refine_func("rna_NodeTree_refine")
      .register_funcs("rna_NodeTree_register", "rna_NodeTree_unregister", nullptr);

  srna.add_enum("color_tag")
      .items(rna_enum_node_color_tag_items)
      .funcs(nullptr, nullptr, "rna_NodeTree_color_tag_itemf")
      .label("Color Tag")
      .description("Color tag of the node group which influences the header color")
      .update(NC_NODE);

  srna.add_int("default_group_node_width")
      .default_value(bke::NodeWidth::Default)
      .range(bke::NodeWidth::GroupMin, bke::NodeWidth::DefaultMax)
      .label("Default Group Node Width")
      .description("The width for newly created group nodes")
      .update(NC_NODE);

  srna.add_float_array("view_center", 2, PROP_XYZ)
      .sdna("view_center")
      .label("View Center")
      .description("The current location (offset) of the view for this Node Tree")
      .editable(false);

  srna.add_string("description")
      .label("Description")
      .description("Description of the node tree")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  /* AnimData */
  rna_def_animdata_common(srna);

  /* Nodes Collection */
  prop =
      srna.add_collection("nodes").sdna("nodes").struct_type("Node").overridable_library().label(
          "Nodes");
  rna_def_nodetree_nodes_api(brna, prop);

  /* NodeLinks Collection */
  prop = srna.add_collection("links").sdna("links").struct_type("NodeLink").label("Links");
  rna_def_nodetree_link_api(brna, prop);

  /* Annotation */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Annotation")
      .description("Annotation data")
      .update(NC_NODE);

  srna.add_enum("type")
      .editable(false)
      .items(static_type_items)
      .label("Type")
      .description(
          "Node Tree type (deprecated, bl_idname is the actual node tree type identifier)");

  srna.add_pointer("interface")
      .never_null()
      .sdna("tree_interface")
      .struct_type("NodeTreeInterface")
      .editable(false)
      .label("Interface")
      .description("Interface declaration for this node tree");
  /* exposed as a function for runtime interface type properties */
  rna::FunctionBuilder func = srna.add_function("interface_update",
                                                "rna_NodeTree_interface_update");
  func.description("Updated node group interface");
  func.add_pointer("context").struct_type("Context").label("").never_null().required();

  func = srna.add_function("contains_tree", "rna_NodeTree_contains_tree");
  func.description(
      "Check if the node tree contains another. Used to avoid creating recursive node groups.");
  func.add_pointer("sub_tree")
      .struct_type("NodeTree")
      .label("Node Tree")
      .description("Node tree for recursive check")
      .never_null()
      .required();
  func.add_bool("contained").function_return();

  /* registration */
  srna.add_string("bl_idname")
      .funcs("rna_NodeTree_bl_idname_get",
             "rna_NodeTree_bl_idname_length",
             "rna_NodeTree_bl_idname_set")
      .registerable()
      .label("ID Name");

  srna.add_string("bl_label")
      .funcs(
          "rna_NodeTree_bl_label_get", "rna_NodeTree_bl_label_length", "rna_NodeTree_bl_label_set")
      .registerable()
      .label("Label")
      .description("The node tree label");

  srna.add_string("bl_description", PROP_TRANSLATION)
      .funcs("rna_NodeTree_bl_description_get",
             "rna_NodeTree_bl_description_length",
             "rna_NodeTree_bl_description_set")
      .registerable_optional();

  srna.add_enum("bl_icon")
      .sdna("typeinfo->ui_icon")
      .items(rna_enum_icon_items)
      .default_value(ICON_NODETREE)
      .registerable()
      .label("Icon")
      .description("The node tree icon");

  srna.add_bool("bl_use_group_interface")
      .sdna_negative("typeinfo->no_group_interface", 1)
      .default_value(true)
      .registerable_optional()
      .label("Use Group Interface")
      .description("Determines the visibility of some UI elements related to node groups");

  /* poll */
  func = srna.add_function("poll");
  func.description("Check visibility in the editor").no_self().registerable_optional();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_bool("visible").label("").function_return();

  /* update */
  func = srna.add_function("update");
  func.description("Update on editor changes").registerable_optional().allow_write();

  /* get a node tree from context */
  func = srna.add_function("get_from_context");
  func.description("Get a node tree from the context").no_self().registerable_optional();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("result_1")
      .struct_type("NodeTree")
      .label("Node Tree")
      .description("Active node tree from context")
      .function_output();
  func.add_pointer("result_2")
      .struct_type("ID")
      .label("Owner ID")
      .description("ID data-block that owns the node tree")
      .function_output();
  func.add_pointer("result_3")
      .struct_type("ID")
      .label("From ID")
      .description("Original ID data-block selected from the context")
      .function_output();

  /* Check for support of a socket type with a type identifier. */
  func = srna.add_function("valid_socket_type");
  func.description("Check if the socket type is valid for the node tree")
      .no_self()
      .registerable_optional();
  func.add_string("idname")
      .label("Socket Type")
      .description("Identifier of the socket type")
      .buffer(MAX_NAME)
      .default_value("NodeSocket")
      .never_null()
      .required();
  func.add_bool("valid").label("").function_return();

  func = srna.add_function("debug_lazy_function_graph", "rna_NodeTree_debug_lazy_function_graph");
  func.description("Get the internal lazy-function graph for this node tree").use_context();
  func.add_string("dot_graph")
      .label("Dot Graph")
      .description("Graph in dot format")
      .maxlength(INT32_MAX)
      .allocated()
      .never_null(false)
      .function_output();
}

static void rna_def_composite_nodetree(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CompositorNodeTree", "NodeTree");
  srna.label("Compositor Node Tree")
      .description("Node tree consisting of linked nodes used for compositing")
      .sdna("bNodeTree")
      .icon(ICON_RENDERLAYERS);

  srna.add_bool("use_viewer_border")
      .sdna("flag", NTREE_VIEWER_BORDER)
      .label("Viewer Region")
      .description(
          "Unused but kept for compatibility reasons. Use boundaries for viewer "
          "nodes and composite backdrop")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update");

  srna.add_bool("is_strip_modifier")
      .animatable(false)
      .label("Strip Modifier")
      .description("The node group is used as a sequencer strip modifier")
      .funcs("rna_CompositorNodeTree_is_strip_modifier_get",
             "rna_CompositorNodeTree_is_strip_modifier_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("allow_usage_in_scene_compositor_effect")
      .animatable(false)
      .label("Scene Effect")
      .description("The node group can be used as a scene compositor effect")
      .funcs("rna_CompositorNodeTree_allow_usage_in_scene_compositor_effect_get",
             "rna_CompositorNodeTree_allow_usage_in_scene_compositor_effect_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");
}

static void rna_def_shader_nodetree(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderNodeTree", "NodeTree");
  srna.label("Shader Node Tree")
      .description(
          "Node tree consisting of linked nodes used for materials (and other shading "
          "data-blocks)")
      .sdna("bNodeTree")
      .icon(ICON_MATERIAL);

  rna::FunctionBuilder func = srna.add_function("get_output_node", "ntreeShaderOutputNode");
  func.description("Return active shader output node for the specified target");
  func.add_enum("target")
      .label("Target")
      .items(prop_shader_output_target_items)
      .default_value(SHD_OUTPUT_ALL)
      .required();
  func.add_pointer("node").struct_type("ShaderNode").label("Node").function_return();
}

static void rna_def_texture_nodetree(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextureNodeTree", "NodeTree");
  srna.label("Texture Node Tree")
      .description("Node tree consisting of linked nodes used for textures")
      .sdna("bNodeTree")
      .icon(ICON_TEXTURE);
}

static void rna_def_geometry_nodetree(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GeometryNodeTree", "NodeTree");
  srna.label("Geometry Node Tree")
      .description("Node tree consisting of linked nodes used for geometries")
      .sdna("bNodeTree")
      .icon(ICON_NODETREE);

  srna.add_bool("is_tool")
      .animatable(false)
      .label("Tool")
      .description("The node group is used as a tool")
      .funcs("rna_GeometryNodeTree_is_tool_get", "rna_GeometryNodeTree_is_tool_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_string("node_tool_idname")
      .animatable(false)
      .label("Node Tool Identifier")
      .description("Unique operator identifier for the node tool")
      .funcs("rna_GeometryNodeTree_node_tool_idname_get",
             "rna_GeometryNodeTree_node_tool_idname_length",
             "rna_GeometryNodeTree_node_tool_idname_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_modifier")
      .animatable(false)
      .label("Modifier")
      .description("The node group is used as a geometry modifier")
      .funcs("rna_GeometryNodeTree_is_modifier_get", "rna_GeometryNodeTree_is_modifier_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_mode_object")
      .animatable(false)
      .label("Edit")
      .description("The node group is used in object mode")
      .funcs("rna_GeometryNodeTree_is_mode_object_get", "rna_GeometryNodeTree_is_mode_object_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_mode_edit")
      .animatable(false)
      .label("Edit")
      .description("The node group is used in edit mode")
      .funcs("rna_GeometryNodeTree_is_mode_edit_get", "rna_GeometryNodeTree_is_mode_edit_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_mode_sculpt")
      .animatable(false)
      .label("Sculpt")
      .description("The node group is used in sculpt mode")
      .funcs("rna_GeometryNodeTree_is_mode_sculpt_get", "rna_GeometryNodeTree_is_mode_sculpt_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_mode_paint")
      .animatable(false)
      .label("Paint")
      .description("The node group is used in paint mode")
      .funcs("rna_GeometryNodeTree_is_mode_paint_get", "rna_GeometryNodeTree_is_mode_paint_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_type_mesh")
      .animatable(false)
      .label("Mesh")
      .description("The node group is used for meshes")
      .funcs("rna_GeometryNodeTree_is_type_mesh_get", "rna_GeometryNodeTree_is_type_mesh_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_type_curve")
      .animatable(false)
      .label("Curves")
      .description("The node group is used for curves")
      .funcs("rna_GeometryNodeTree_is_type_curve_get", "rna_GeometryNodeTree_is_type_curve_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_type_pointcloud")
      .animatable(false)
      .label("Point Cloud")
      .description("The node group is used for point clouds")
      .funcs("rna_GeometryNodeTree_is_type_pointcloud_get",
             "rna_GeometryNodeTree_is_type_pointcloud_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("use_wait_for_click")
      .animatable(false)
      .label("Wait for Click")
      .description("Wait for mouse click input before running the operator from a menu")
      .funcs("rna_GeometryNodeTree_use_wait_for_click_get",
             "rna_GeometryNodeTree_use_wait_for_click_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("is_type_grease_pencil")
      .animatable(false)
      .label("Grease Pencil")
      .description("The node group is used for Grease Pencil")
      .funcs("rna_GeometryNodeTree_is_type_grease_pencil_get",
             "rna_GeometryNodeTree_is_type_grease_pencil_set")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update_asset");

  srna.add_bool("show_modifier_manage_panel")
      .funcs("rna_GeometryNodeTree_modifier_manage_panel_get",
             "rna_GeometryNodeTree_modifier_manage_panel_set")
      .sdna_negative("flag")
      .animatable(false)
      .label("Show Manage Panel")
      .description("Turn on the option to display the manage panel when creating a modifier")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeTree_update");
}

StructRNA *define_specific_node(BlenderRNA *brna, const char *struct_name, const char *base_name)
{
  rna::StructBuilder srna = rna::add_struct(brna, struct_name, base_name);
  srna.sdna("bNode");

  rna::FunctionBuilder func = srna.add_function("is_registered_node_type",
                                                "rna_Node_is_registered_node_type");
  func.description("True if a registered node type").use_self_type();
  func.add_bool("result").label("Result").function_return();

  /* Exposes the socket template type lists in RNA for use in scripts
   * Only used in the C nodes and not exposed in the base class to
   * keep the namespace clean for py-nodes. */
  func = srna.add_function("input_template", "rna_NodeInternal_input_template");
  func.description("Input socket template").use_self_type();
  func.add_int("index", PROP_UNSIGNED).label("Index").required();
  func.add_pointer("result")
      .struct_type("NodeInternalSocketTemplate")
      .rna_pointer()
      .function_return();

  func = srna.add_function("output_template", "rna_NodeInternal_output_template");
  func.description("Output socket template").use_self_type();
  func.add_int("index", PROP_UNSIGNED).label("Index").required();
  func.add_pointer("result")
      .struct_type("NodeInternalSocketTemplate")
      .rna_pointer()
      .function_return();

  return srna;
}

static void rna_def_nodes(BlenderRNA *brna)
{
  const auto define = [&](const char *base_name,
                          const char *struct_name,
                          void (*func)(BlenderRNA *, rna::StructBuilder) = nullptr) {
    StructRNA *srna = define_specific_node(brna, struct_name, base_name);
    if (func) {
      func(brna, srna);
    }
  };

  /* Disabling clang-format because:
   * - It's more readable when the lines are aligned.
   * - It's easier to sort the lines alphabetically with automated tools. Keeping the lines sorted
   *   avoids merge conflicts in many cases when multiple people add nodes at the same time.
   */
  /* clang-format off */

  define("NodeInternal", "NodeFrame", def_frame);
  define("NodeInternal", "NodeGroup", def_group);
  define("NodeInternal", "NodeGroupInput", def_group_input);
  define("NodeInternal", "NodeGroupOutput", def_group_output);
  define("NodeInternal", "NodeReroute", def_reroute);
  define("NodeInternal", "NodeImplicitConversion", def_implicit_conversion);
  define ("NodeInternal", "NodeComment", def_comment);

  define("NodeInternal", "NodeClosureInput", def_closure_input);
  define("NodeInternal", "NodeClosureOutput", def_closure_output);
  define("NodeInternal", "NodeCombineBundle", def_combine_bundle);
  define("NodeInternal", "NodeEnableOutput");
  define("NodeInternal", "NodeEvaluateClosure", def_evaluate_closure);
  define("NodeInternal", "NodeGetBundleItem");
  define("NodeInternal", "NodeGetNestedBundlePaths");
  define("NodeInternal", "NodeJoinBundle");
  define("NodeInternal", "NodeSeparateBundle", def_separate_bundle);
  define("NodeInternal", "NodeStoreBundleItem");

  /* Node group types are currently defined for each tree type individually. */

  /* clang-format on */
}

void RNA_def_nodetree(BlenderRNA *brna)
{
  rna_def_node_panel_state(brna);
  rna_def_node(brna);
  rna_def_node_internal_link(brna);
  rna_def_node_link(brna);

  rna_def_internal_node(brna);
  rna_def_shader_node(brna);
  rna_def_compositor_node(brna);
  rna_def_texture_node(brna);
  rna_def_geometry_node(brna);
  rna_def_function_node(brna);

  rna_def_nodetree(brna);

  rna_def_composite_nodetree(brna);
  rna_def_shader_nodetree(brna);
  rna_def_texture_nodetree(brna);
  rna_def_geometry_nodetree(brna);

  rna_def_nodes(brna);

  def_custom_group(brna,
                   "ShaderNodeCustomGroup",
                   "ShaderNode",
                   "Shader Custom Group",
                   "Custom Shader Group Node for Python nodes",
                   "rna_ShaderNodeCustomGroup_register");
  def_custom_group(brna,
                   "CompositorNodeCustomGroup",
                   "CompositorNode",
                   "Compositor Custom Group",
                   "Custom Compositor Group Node for Python nodes",
                   "rna_CompositorNodeCustomGroup_register");
  def_custom_group(brna,
                   "NodeCustomGroup",
                   "Node",
                   "Custom Group",
                   "Base node type for custom registered node group types",
                   "rna_NodeCustomGroup_register");
  def_custom_group(brna,
                   "GeometryNodeCustomGroup",
                   "GeometryNode",
                   "Geometry Custom Group",
                   "Custom Geometry Group Node for Python nodes",
                   "rna_GeometryNodeCustomGroup_register");
}

/* clean up macro definition */
#  undef NODE_DEFINE_SUBTYPES

}  // namespace blender

#endif
