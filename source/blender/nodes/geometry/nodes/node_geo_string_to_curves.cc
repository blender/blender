/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_curve_types.h"

#include "BKE_curve.hh"
#include "BKE_curve_legacy_convert.hh"
#include "BKE_curves.hh"
#include "BKE_instances.hh"
#include "BKE_vfont.hh"

#include "DNA_vfont_types.h"

#include "BLI_bounds.hh"
#include "BLI_math_matrix.hh"
#include "BLI_string_utf8.hh"
#include "BLI_task.hh"

#include "BLT_translation.hh"

#include "MEM_guardedalloc.h"
#include "UI_interface.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "GEO_randomize.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_string_to_curves_cc {

NODE_STORAGE_FUNCS(NodeGeometryStringToCurves)

static const EnumPropertyItem rna_node_geometry_string_to_curves_overflow_items[] = {
    {GEO_NODE_STRING_TO_CURVES_MODE_OVERFLOW,
     "OVERFLOW",
     ICON_NONE,
     N_("Overflow"),
     N_("Let the text use more space than the specified height")},
    {GEO_NODE_STRING_TO_CURVES_MODE_SCALE_TO_FIT,
     "SCALE_TO_FIT",
     ICON_NONE,
     N_("Scale To Fit"),
     N_("Scale the text size to fit inside the width and height")},
    {GEO_NODE_STRING_TO_CURVES_MODE_TRUNCATE,
     "TRUNCATE",
     ICON_NONE,
     N_("Truncate"),
     N_("Only output curves that fit within the width and height. Output the remainder to the "
        "\"Remainder\" output.")},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_node_geometry_string_to_curves_align_x_items[] = {
    {GEO_NODE_STRING_TO_CURVES_ALIGN_X_LEFT,
     "LEFT",
     ICON_ALIGN_LEFT,
     N_("Left"),
     N_("Align text to the left")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_X_CENTER,
     "CENTER",
     ICON_ALIGN_CENTER,
     N_("Center"),
     N_("Align text to the center")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_X_RIGHT,
     "RIGHT",
     ICON_ALIGN_RIGHT,
     N_("Right"),
     N_("Align text to the right")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_X_JUSTIFY,
     "JUSTIFY",
     ICON_ALIGN_JUSTIFY,
     N_("Justify"),
     N_("Align text to the left and the right")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_X_FLUSH,
     "FLUSH",
     ICON_ALIGN_FLUSH,
     N_("Flush"),
     N_("Align text to the left and the right, with equal character spacing")},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_node_geometry_string_to_curves_align_y_items[] = {
    {GEO_NODE_STRING_TO_CURVES_ALIGN_Y_TOP,
     "TOP",
     ICON_ALIGN_TOP,
     N_("Top"),
     N_("Align text to the top")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_Y_TOP_BASELINE,
     "TOP_BASELINE",
     ICON_ALIGN_TOP,
     N_("Top Baseline"),
     N_("Align text to the top line's baseline")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_Y_MIDDLE,
     "MIDDLE",
     ICON_ALIGN_MIDDLE,
     N_("Middle"),
     N_("Align text to the middle")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_Y_BOTTOM_BASELINE,
     "BOTTOM_BASELINE",
     ICON_ALIGN_BOTTOM,
     N_("Bottom Baseline"),
     N_("Align text to the bottom line's baseline")},
    {GEO_NODE_STRING_TO_CURVES_ALIGN_Y_BOTTOM,
     "BOTTOM",
     ICON_ALIGN_BOTTOM,
     N_("Bottom"),
     N_("Align text to the bottom")},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_node_geometry_string_to_curves_pivot_mode[] = {
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_MIDPOINT,
     "MIDPOINT",
     0,
     N_("Midpoint"),
     N_("Set the pivot point for each character at its midpoint")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_LEFT,
     "TOP_LEFT",
     0,
     N_("Top Left"),
     N_("Set the pivot point for each character at its top left")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_CENTER,
     "TOP_CENTER",
     0,
     N_("Top Center"),
     N_("Set the pivot point for each character at its top center")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_RIGHT,
     "TOP_RIGHT",
     0,
     N_("Top Right"),
     N_("Set the pivot point for each character at its top right")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_LEFT,
     "BOTTOM_LEFT",
     0,
     N_("Bottom Left"),
     N_("Set the pivot point for each character at its bottom left")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_CENTER,
     "BOTTOM_CENTER",
     0,
     N_("Bottom Center"),
     N_("Set the pivot point for each character at its bottom center")},
    {GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_RIGHT,
     "BOTTOM_RIGHT",
     0,
     N_("Bottom Right"),
     N_("Set the pivot point for each character at its bottom right")},
    {0, nullptr, 0, nullptr, nullptr},
};

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();

  b.add_output<decl::Geometry>("Curve Instances"_ustr);
  b.add_output<decl::String>("Remainder"_ustr)
      .usage_by_menu("Overflow"_ustr, GEO_NODE_STRING_TO_CURVES_MODE_TRUNCATE);
  b.add_output<decl::Int>("Line"_ustr)
      .anonymous_attribute_output()
      .translation_context(BLT_I18NCONTEXT_ID_TEXT);
  b.add_output<decl::Int>("Word"_ustr)
      .anonymous_attribute_output()
      .translation_context(BLT_I18NCONTEXT_ID_TEXT);
  b.add_output<decl::Vector>("Pivot Point"_ustr).anonymous_attribute_output();

  b.add_input<decl::String>("String"_ustr).optional_label();
  b.add_input<decl::Float>("Size"_ustr).default_value(1.0f).min(0.0f).subtype(PROP_DISTANCE);
  b.add_input<decl::Font>("Font"_ustr)
      .default_value_fn(
          [](const bNode & /*node*/) { return id_cast<ID *>(BKE_vfont_builtin_ensure()); })
      .optional_label();
  {
    auto &p = b.add_panel("Alignment"_ustr).default_closed(true);
    p.add_input<decl::Menu>("Align X"_ustr)
        .static_items(rna_node_geometry_string_to_curves_align_x_items)
        .optional_label();
    p.add_input<decl::Menu>("Align Y"_ustr)
        .static_items(rna_node_geometry_string_to_curves_align_y_items)
        .optional_label();
    p.add_input<decl::Menu>("Pivot Point"_ustr)
        .static_items(rna_node_geometry_string_to_curves_pivot_mode)
        .description("Point around which to rotate each character instance");
  }
  {
    auto &p = b.add_panel("Spacing"_ustr).default_closed(true);
    p.add_input<decl::Float>("Character Spacing"_ustr).default_value(1.0f).min(0.0f);
    p.add_input<decl::Float>("Word Spacing"_ustr).default_value(1.0f).min(0.0f);
    p.add_input<decl::Float>("Line Spacing"_ustr).default_value(1.0f).min(0.0f);
  }
  {
    auto &p = b.add_panel("Text Box"_ustr).default_closed(true);
    p.add_input<decl::Menu>("Overflow"_ustr)
        .static_items(rna_node_geometry_string_to_curves_overflow_items)
        .optional_label();
    p.add_input<decl::Float>("Text Box Width"_ustr)
        .default_value(0.0f)
        .min(0.0f)
        .subtype(PROP_DISTANCE);
    p.add_input<decl::Float>("Text Box Height"_ustr)
        .default_value(0.0f)
        .min(0.0f)
        .subtype(PROP_DISTANCE)
        .usage_by_menu("Overflow"_ustr,
                       {GEO_NODE_STRING_TO_CURVES_MODE_SCALE_TO_FIT,
                        GEO_NODE_STRING_TO_CURVES_MODE_TRUNCATE});
  }
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  /* Still used for forward compatibility. */
  NodeGeometryStringToCurves *data = MEM_new<NodeGeometryStringToCurves>(__func__);
  node->storage = data;
}

static float3 get_pivot_point(GeoNodeExecParams &params, bke::CurvesGeometry &curves)
{
  const GeometryNodeStringToCurvesPivotMode pivot_mode =
      params.get_input<GeometryNodeStringToCurvesPivotMode>("Pivot Point"_ustr);

  const std::optional<Bounds<float3>> bounds = bounds::min_max(curves.positions());

  /* Check if curve is empty. */
  if (!bounds.has_value()) {
    return {0.0f, 0.0f, 0.0f};
  }
  const float3 min = bounds->min;
  const float3 max = bounds->max;

  switch (pivot_mode) {
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_MIDPOINT:
      return (min + max) / 2;
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_LEFT:
      return float3(min.x, min.y, 0.0f);
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_CENTER:
      return float3((min.x + max.x) / 2, min.y, 0.0f);
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_BOTTOM_RIGHT:
      return float3(max.x, min.y, 0.0f);
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_LEFT:
      return float3(min.x, max.y, 0.0f);
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_CENTER:
      return float3((min.x + max.x) / 2, max.y, 0.0f);
    case GEO_NODE_STRING_TO_CURVES_PIVOT_MODE_TOP_RIGHT:
      return float3(max.x, max.y, 0.0f);
  }
  return {0.0f, 0.0f, 0.0f};
}

struct TextLayout {
  /* Position of each character. */
  Vector<float2> positions;

  /* Line number of each character. */
  Array<int> line_numbers;

  /* Word number of each character. */
  Array<int> word_numbers;

  /* Map of Pivot point for each character code. */
  Map<int, float3> pivot_points;

  /* UTF32 Character codes. */
  Vector<char32_t> char_codes;

  /* The text that fit into the text box, with newline character sequences replaced. */
  std::string text;

  /* The text that didn't fit into the text box in "Truncate" mode. May be empty. */
  std::string truncated_text;

  /* Font size could be modified if in "Scale to fit"-mode. */
  float final_font_size;
};

static std::optional<TextLayout> get_text_layout(GeoNodeExecParams &params)
{
  VFont *vfont = params.get_input<VFont *>("Font"_ustr);
  if (!vfont) {
    params.error_message_add(NodeWarningType::Error, TIP_("Font not specified"));
    return std::nullopt;
  }

  TextLayout layout;
  layout.text = params.extract_input<std::string>("String"_ustr);
  if (layout.text.empty()) {
    return std::nullopt;
  }

  const auto overflow = params.get_input<GeometryNodeStringToCurvesOverflowMode>("Overflow"_ustr);
  const auto align_x = params.get_input<GeometryNodeStringToCurvesAlignXMode>("Align X"_ustr);
  const auto align_y = params.get_input<GeometryNodeStringToCurvesAlignYMode>("Align Y"_ustr);

  const float font_size = std::max(params.extract_input<float>("Size"_ustr), 0.0f);
  const float char_spacing = params.extract_input<float>("Character Spacing"_ustr);
  const float word_spacing = params.extract_input<float>("Word Spacing"_ustr);
  const float line_spacing = params.extract_input<float>("Line Spacing"_ustr);
  const float textbox_w = params.extract_input<float>("Text Box Width"_ustr);
  const float textbox_h = overflow == GEO_NODE_STRING_TO_CURVES_MODE_OVERFLOW ?
                              0.0f :
                              params.extract_input<float>("Text Box Height"_ustr);

  Curve cu = dna::shallow_zero_initialize();
  cu.ob_type = OB_FONT;
  /* Set defaults */
  cu.resolu = 12;
  cu.smallcaps_scale = 0.75f;
  cu.wordspace = 1.0f;
  /* Set values from inputs */
  cu.spacemode = eCurveSpaceMode(align_x);
  cu.align_y = eCurveAlignY(align_y);
  cu.fsize = font_size;
  cu.spacing = char_spacing;
  cu.wordspace = word_spacing;
  cu.linedist = line_spacing;
  cu.vfont = vfont;
  cu.overflow = eCurveOverflow(overflow);
  cu.tb = MEM_new_array<TextBox>(MAXTEXTBOX, __func__);
  cu.tb->w = textbox_w;
  cu.tb->h = textbox_h;
  cu.totbox = 1;
  size_t len_bytes;
  size_t len_chars = BLI_strlen_utf8_ex(layout.text.c_str(), &len_bytes);
  cu.len_char32 = len_chars;
  cu.len = len_bytes;
  cu.pos = len_chars;
  /* The reason for the additional character here is unknown, but reflects other code elsewhere. */
  cu.str = MEM_new_array_uninitialized<char>(len_bytes + sizeof(char32_t), __func__);
  memcpy(cu.str, layout.text.c_str(), len_bytes + 1);
  cu.strinfo = MEM_new_array<CharInfo>(len_chars + 1, __func__);

  CharTrans *chartransdata = nullptr;
  int text_len;
  bool text_free;
  const char32_t *r_text = nullptr;
  float final_font_size = 0.0f;
  /* Mode FO_DUPLI used because it doesn't create curve splines. */
  BKE_vfont_to_curve_ex(nullptr,
                        cu,
                        FO_DUPLI,
                        nullptr,
                        &r_text,
                        &text_len,
                        &text_free,
                        &chartransdata,
                        &final_font_size);

  if (text_free) {
    MEM_delete(r_text);
  }

  Span<CharInfo> info{cu.strinfo, text_len};
  layout.final_font_size = final_font_size;
  layout.positions.reserve(text_len);

  for (const int i : IndexRange(text_len)) {
    CharTrans &ct = chartransdata[i];
    layout.positions.append(ct.offset * layout.final_font_size);

    if (ct.is_overflow && (cu.overflow == CU_OVERFLOW_TRUNCATE)) {
      const int offset = BLI_str_utf8_offset_from_index(
          layout.text.c_str(), layout.text.size(), i + 1);
      layout.truncated_text = layout.text.substr(offset);
      layout.text = layout.text.substr(0, offset);
      break;
    }
  }

  if (params.anonymous_attribute_output_is_required("Line"_ustr)) {
    layout.line_numbers.reinitialize(layout.positions.size());
    for (const int i : layout.positions.index_range()) {
      CharTrans &ct = chartransdata[i];
      layout.line_numbers[i] = ct.linenr;
    }
  }

  if (params.anonymous_attribute_output_is_required("Word"_ustr)) {
    layout.word_numbers.reinitialize(layout.positions.size());
    for (const int i : layout.positions.index_range()) {
      CharTrans &ct = chartransdata[i];
      layout.word_numbers[i] = ct.wordnr;
    }
  }

  /* Convert UTF8 encoded string to UTF32. */
  len_chars = BLI_strlen_utf8_ex(layout.text.c_str(), &len_bytes);
  layout.char_codes.resize(len_chars + 1);
  BLI_str_utf8_as_utf32(layout.char_codes.data(), layout.text.c_str(), layout.char_codes.size());
  layout.char_codes.remove_last();

  MEM_SAFE_DELETE(chartransdata);
  MEM_SAFE_DELETE(cu.str);
  MEM_SAFE_DELETE(cu.strinfo);
  MEM_SAFE_DELETE(cu.tb);

  return layout;
}

/** Returns a mapping of UTF32 character code to instance handle. */
static Map<int, int> create_curve_instances(GeoNodeExecParams &params,
                                            TextLayout &layout,
                                            bke::Instances &instances)
{
  VFont *vfont = params.get_input<VFont *>("Font"_ustr);
  Map<int, int> handles;
  bool pivot_required = params.anonymous_attribute_output_is_required("Pivot Point"_ustr);

  for (int i : layout.char_codes.index_range()) {
    if (handles.contains(layout.char_codes[i])) {
      continue;
    }
    Curve cu = dna::shallow_zero_initialize();
    cu.ob_type = OB_FONT;
    cu.resolu = 12;
    cu.vfont = vfont;
    CharInfo charinfo = {0};
    charinfo.mat_nr = 1;

    const float2 char_offset = {0, 0};
    BKE_vfont_char_build(
        cu, &cu.nurb, layout.char_codes[i], &charinfo, false, char_offset, 0, i, 1);
    Curves *curves_id = bke::curve_legacy_to_curves(cu);
    if (curves_id == nullptr) {
      if (pivot_required) {
        layout.pivot_points.add_new(layout.char_codes[i], float3(0));
      }
      handles.add_new(layout.char_codes[i], instances.add_reference({}));
      continue;
    }

    bke::CurvesGeometry &curves = curves_id->geometry.wrap();
    BKE_nurbList_free(&cu.nurb);

    geometry::debug_randomize_curve_order(&curves);

    float4x4 size_matrix = math::from_scale<float4x4>(float3(layout.final_font_size));
    curves.transform(size_matrix);

    if (pivot_required) {
      float3 pivot_point = get_pivot_point(params, curves);
      layout.pivot_points.add_new(layout.char_codes[i], pivot_point);
    }

    GeometrySet geometry_set = GeometrySet::from_curves(curves_id);

    {
      const char32_t char_code[2] = {layout.char_codes[i], 0};
      char inserted_utf8[8] = {0};
      const size_t len = BLI_str_utf32_as_utf8(inserted_utf8, char_code);
      geometry_set.set_name(std::string(inserted_utf8, len));
    }

    handles.add_new(layout.char_codes[i], instances.add_reference(std::move(geometry_set)));
  }
  return handles;
}

static void add_instances_from_handles(bke::Instances &instances,
                                       const Map<int, int> &char_handles,
                                       const TextLayout &layout)
{
  instances.resize(layout.positions.size());
  MutableSpan<int> handles = instances.reference_handles_for_write();
  MutableSpan<float4x4> transforms = instances.transforms_for_write();

  threading::parallel_for(IndexRange(layout.positions.size()), 256, [&](IndexRange range) {
    for (const int i : range) {
      handles[i] = char_handles.lookup(layout.char_codes[i]);
      transforms[i] = math::from_location<float4x4>(
          {layout.positions[i].x, layout.positions[i].y, 0});
    }
  });
}

static void create_attributes(GeoNodeExecParams &params,
                              const TextLayout &layout,
                              bke::Instances &instances)
{
  MutableAttributeAccessor attributes = instances.attributes_for_write();

  if (std::optional<std::string> line_id = params.get_output_anonymous_attribute_id_if_needed(
          "Line"_ustr))
  {
    if (SpanAttributeWriter<int> line_attribute =
            attributes.lookup_or_add_for_write_only_span<int>(*line_id, AttrDomain::Instance))
    {
      line_attribute.span.copy_from(layout.line_numbers);
      line_attribute.finish();
    }
  }
  if (std::optional<std::string> line_id = params.get_output_anonymous_attribute_id_if_needed(
          "Word"_ustr))
  {
    if (SpanAttributeWriter<int> word_attribute =
            attributes.lookup_or_add_for_write_only_span<int>(*line_id, AttrDomain::Instance))
    {
      word_attribute.span.copy_from(layout.word_numbers);
      word_attribute.finish();
    }
  }

  if (std::optional<std::string> pivot_id = params.get_output_anonymous_attribute_id_if_needed(
          "Pivot Point"_ustr))
  {
    if (SpanAttributeWriter<float3> pivot_attribute =
            attributes.lookup_or_add_for_write_only_span<float3>(*pivot_id, AttrDomain::Instance))
    {

      for (const int i : layout.char_codes.index_range()) {
        pivot_attribute.span[i] = layout.pivot_points.lookup(layout.char_codes[i]);
      }

      pivot_attribute.finish();
    }
  }
}

static void node_geo_exec(GeoNodeExecParams params)
{
  std::optional<TextLayout> layout = get_text_layout(params);
  if (!layout) {
    params.set_default_remaining_outputs();
    return;
  }

  const auto overflow = params.get_input<GeometryNodeStringToCurvesOverflowMode>("Overflow"_ustr);
  if (overflow == GEO_NODE_STRING_TO_CURVES_MODE_TRUNCATE) {
    params.set_output("Remainder"_ustr, std::move(layout->truncated_text));
  }

  if (layout->positions.is_empty()) {
    params.set_output("Curve Instances"_ustr, GeometrySet());
    params.set_default_remaining_outputs();
    return;
  }

  /* Create and add instances. */
  auto instances = std::make_unique<bke::Instances>();
  Map<int, int> char_handles = create_curve_instances(params, *layout, *instances);
  add_instances_from_handles(*instances, char_handles, *layout);
  create_attributes(params, *layout, *instances);

  params.set_output("Curve Instances"_ustr, GeometrySet::from_instances(std::move(instances)));
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeStringToCurves"_ustr, GEO_NODE_STRING_TO_CURVES);
  ntype.ui_name = "String to Curves";
  ntype.ui_description =
      "Generate a paragraph of text with a specific font, using a curve instance to store each "
      "character";
  ntype.enum_name_legacy = "STRING_TO_CURVES";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.initfunc = node_init;
  ntype.default_width = bke::NodeWidth::_200;
  bke::node_type_storage(ntype,
                         "NodeGeometryStringToCurves",
                         node_free_standard_storage<NodeGeometryStringToCurves>,
                         node_copy_standard_storage<NodeGeometryStringToCurves>);
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_string_to_curves_cc
