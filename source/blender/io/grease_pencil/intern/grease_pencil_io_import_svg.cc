/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "MEM_guardedalloc.h"

#include "BKE_attribute.hh"
#include "BKE_main.hh"
#include "BLI_assert.hh"
#include "BLI_bounds.hh"
#include "BLI_color_types.hh"
#include "BLI_fileops.hh"
#include "BLI_map.hh"
#include "BLI_math_color_c.hh"
#include "BLI_math_euler_types.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_math_vector.hh"
#include "BLI_offset_indices.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_ref.hh"
#include "BLI_utildefines.hh"
#include "BLI_vector.hh"

#include "BKE_curves.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_report.hh"

#include "DNA_grease_pencil_types.h"
#include "DNA_space_types.h"
#include "DNA_windowmanager_types.h"

#include "ED_grease_pencil.hh"

#include "grease_pencil_io_intern.hh"

#include <thorvg.h>

#include <fmt/core.h>
#include <fmt/format.h>

namespace blender {

/** \file
 * \ingroup bgrease_pencil
 */

using bke::greasepencil::Drawing;
using bke::greasepencil::Layer;
using bke::greasepencil::TreeNode;

namespace io::grease_pencil {

class SVGImporter : public GreasePencilImporter {
 public:
  using GreasePencilImporter::GreasePencilImporter;

  bool read(StringRefNull filepath);
};

struct CurvePoint {
  float2 position;
  float2 handle_left;
  float2 handle_right;
  int8_t handle_type_left;
  int8_t handle_type_right;
};

struct SubPath {
  Vector<CurvePoint> points;
  bool cyclic = false;
};

/**
 * Everything needed from a single ThorVG shape, flattened into the SVG coordinate system.
 */
struct SVGShape {
  Vector<SubPath> paths;
  ColorGeometry4f fill_color;
  ColorGeometry4f stroke_color;
  float stroke_width;
  bool use_fill;
  bool use_stroke;
  bool has_gradient;
  std::string layer_name;
};

/**
 * ThorVG only keeps a hash of each SVG element's `id` attribute (see #tvg::Accessor::id), not the
 * string itself. Layers are named after the outermost group containing a shape, so the names are
 * recovered by hashing every `id` in the source and looking the hashes up again.
 */
using SVGNameMap = Map<uint32_t, std::string>;

/**
 * Collect every `id="..."` attribute value in the SVG source, keyed by the hash ThorVG stores on
 * the corresponding paint. Scanning the raw text rather than parsing XML is enough: at worst an
 * entry will be unused.
 */
static SVGNameMap svg_name_map_from_source(const StringRef source)
{
  SVGNameMap names;

  int64_t offset = 0;
  while (true) {
    const int64_t found = source.find("id=", offset);
    if (found == StringRef::not_found) {
      break;
    }
    offset = found + 3;

    /* Require a delimiter before the attribute name so that `gradientTransform-id=` and others
     * are not picked up. */
    if (found > 0 && !ELEM(source[found - 1], ' ', '\t', '\n', '\r')) {
      continue;
    }
    if (offset >= source.size()) {
      break;
    }
    const char quote = source[offset];
    if (!ELEM(quote, '"', '\'')) {
      continue;
    }
    const int64_t value_start = offset + 1;
    const int64_t value_end = source.find(quote, value_start);
    if (value_end == StringRef::not_found) {
      break;
    }
    offset = value_end + 1;

    const StringRef value = source.substr(value_start, value_end - value_start);
    if (value.is_empty()) {
      continue;
    }
    std::string name = value;
    names.add(tvg::Accessor::id(name.c_str()), std::move(name));
  }

  return names;
}

/**
 * Name of the layer a shape belongs to: the outermost named group that contains it. Shapes outside
 * of any group fall back to their own name. Returns an empty string when nothing is named.
 */
static std::string layer_name_for_shape(const tvg::Paint &shape, const SVGNameMap &names)
{
  const std::string *outermost = nullptr;
  for (const tvg::Paint *node = shape.parent(); node; node = node->parent()) {
    if (node->type() != tvg::Type::Scene) {
      continue;
    }
    if (const std::string *name = names.lookup_ptr(node->id)) {
      outermost = name;
    }
  }
  if (outermost != nullptr) {
    return *outermost;
  }
  if (const std::string *name = names.lookup_ptr(shape.id)) {
    return *name;
  }
  return "";
}

static float2 convert_point(const tvg::Point &point)
{
  return float2(point.x, point.y);
}

static float3x3 convert_matrix(const tvg::Matrix &matrix)
{
  return float3x3(float3(matrix.e11, matrix.e21, matrix.e31),
                  float3(matrix.e12, matrix.e22, matrix.e32),
                  float3(matrix.e13, matrix.e23, matrix.e33));
}

static float transform_scale(const float3x3 &matrix)
{
  return math::average(math::to_scale(float2x2(matrix.view<2, 2>())));
}

static float3x3 accumulated_transform(const tvg::Paint &paint)
{
  Vector<const tvg::Paint *, 16> chain;
  for (const tvg::Paint *node = &paint; node; node = node->parent()) {
    chain.append(node);
  }

  float3x3 matrix = float3x3::identity();
  for (int64_t i = chain.size() - 1; i >= 0; i--) {
    /* #tvg::Paint::transform has no const variant, although it only reads here. */
    matrix = matrix * convert_matrix(const_cast<tvg::Paint *>(chain[i])->transform());
  }

  return matrix;
}

static float accumulated_opacity(const tvg::Paint &paint)
{
  float opacity = 1.0f;
  for (const tvg::Paint *node = &paint; node; node = node->parent()) {
    opacity *= float(node->opacity()) / 255.0f;
  }
  return opacity;
}

static ColorGeometry4f convert_svg_color(
    const uint8_t r, const uint8_t g, const uint8_t b, const uint8_t a, const float opacity)
{
  const float4 rgba_f = {
      float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f, float(a) / 255.0f * opacity};
  ColorGeometry4f color;
  srgb_to_linearrgb_v4(color, rgba_f);
  return color;
}

/**
 * Simple approximation of a gradient by a single color.
 *
 * TODO: Gradients are not properly supported. This is because gradients for fill materials in
 * particular can only be defined by materials. Since each path can have a unique gradient it
 * potentially requires a material per curve. Stroke gradients could be baked into vertex colors.
 */
static ColorGeometry4f average_gradient_color(const tvg::Fill &gradient, const float opacity)
{
  const tvg::Fill::ColorStop *stops = nullptr;
  const uint32_t stops_num = gradient.colorStops(&stops);
  if (stops_num == 0) {
    return ColorGeometry4f(0, 0, 0, 0);
  }

  float4 avg_color = float4(0, 0, 0, 0);
  for (const int i : IndexRange(stops_num)) {
    avg_color += float4(
        convert_svg_color(stops[i].r, stops[i].g, stops[i].b, stops[i].a, opacity));
  }
  avg_color /= float(stops_num);

  return ColorGeometry4f(avg_color);
}

static Vector<SubPath> convert_shape_paths(const tvg::Shape &shape, const float3x3 &transform)
{
  const tvg::PathCommand *commands = nullptr;
  const tvg::Point *points = nullptr;
  uint32_t commands_num = 0;
  uint32_t points_num = 0;
  if (shape.path(&commands, &commands_num, &points, &points_num) != tvg::Result::Success) {
    return {};
  }

  Vector<SubPath> paths;
  uint32_t point_index = 0;

  auto current_points = [&]() -> Vector<CurvePoint> & { return paths.last().points; };

  for (const uint32_t command_index : IndexRange(commands_num)) {
    switch (commands[command_index]) {
      case tvg::PathCommand::MoveTo: {
        const float2 position = math::transform_point(transform,
                                                      convert_point(points[point_index++]));
        paths.append(SubPath());
        current_points().append(
            {position, position, position, BEZIER_HANDLE_VECTOR, BEZIER_HANDLE_VECTOR});
        break;
      }
      case tvg::PathCommand::LineTo: {
        const float2 position = math::transform_point(transform,
                                                      convert_point(points[point_index++]));
        if (paths.is_empty()) {
          /* A path that starts without a move, which should not happen. */
          break;
        }
        CurvePoint &previous = current_points().last();
        previous.handle_right = math::interpolate(previous.position, position, 1.0f / 3.0f);
        previous.handle_type_right = BEZIER_HANDLE_VECTOR;
        const float2 handle_left = math::interpolate(previous.position, position, 2.0f / 3.0f);
        current_points().append(
            {position, handle_left, position, BEZIER_HANDLE_VECTOR, BEZIER_HANDLE_VECTOR});
        break;
      }
      case tvg::PathCommand::CubicTo: {
        const float2 handle_right = math::transform_point(transform,
                                                          convert_point(points[point_index++]));
        const float2 handle_left = math::transform_point(transform,
                                                         convert_point(points[point_index++]));
        const float2 position = math::transform_point(transform,
                                                      convert_point(points[point_index++]));
        if (paths.is_empty()) {
          break;
        }
        CurvePoint &previous = current_points().last();
        previous.handle_right = handle_right;
        previous.handle_type_right = BEZIER_HANDLE_FREE;
        current_points().append(
            {position, handle_left, position, BEZIER_HANDLE_FREE, BEZIER_HANDLE_VECTOR});
        break;
      }
      case tvg::PathCommand::Close: {
        if (paths.is_empty()) {
          break;
        }
        paths.last().cyclic = true;
        Vector<CurvePoint> &curve_points = current_points();
        /* Some paths end on their start point before closing. Merge the duplicate so that the
         * closing segment is not degenerate. */
        if (curve_points.size() > 1 && math::almost_equal_relative(curve_points.first().position,
                                                                   curve_points.last().position,
                                                                   1e-6f))
        {
          curve_points.first().handle_left = curve_points.last().handle_left;
          curve_points.first().handle_type_left = curve_points.last().handle_type_left;
          curve_points.remove_last();
        }
        break;
      }
    }
  }

  /* Remove sub-paths which cannot become usable curves. */
  paths.remove_if([](const SubPath &path) { return path.points.size() < 2; });

  return paths;
}

static std::optional<SVGShape> convert_shape(const tvg::Shape &shape, const SVGNameMap &names)
{
  if (!shape.visible()) {
    return std::nullopt;
  }

  const float3x3 transform = accumulated_transform(shape);
  Vector<SubPath> paths = convert_shape_paths(shape, transform);
  if (paths.is_empty()) {
    return std::nullopt;
  }

  const float opacity = accumulated_opacity(shape);

  SVGShape result;
  result.paths = std::move(paths);
  result.has_gradient = false;

  /* Fill may be a solid color or a gradient. */
  if (const tvg::Fill *gradient = shape.fill()) {
    result.fill_color = average_gradient_color(*gradient, opacity);
    result.use_fill = true;
    result.has_gradient = true;
  }
  else {
    uint8_t r, g, b, a;
    shape.fill(&r, &g, &b, &a);
    result.fill_color = convert_svg_color(r, g, b, a, opacity);
    result.use_fill = a > 0;
  }

  const float stroke_width = shape.strokeWidth();
  if (const tvg::Fill *gradient = shape.strokeFill()) {
    result.stroke_color = average_gradient_color(*gradient, opacity);
    result.use_stroke = stroke_width > 0.0f;
    result.has_gradient = true;
  }
  else {
    uint8_t r, g, b, a;
    shape.strokeFill(&r, &g, &b, &a);
    result.stroke_color = convert_svg_color(r, g, b, a, opacity);
    result.use_stroke = stroke_width > 0.0f && a > 0;
  }

  /* Stroke widths are in the shape's local space, the geometry is not. */
  result.stroke_width = stroke_width * transform_scale(transform);
  result.layer_name = layer_name_for_shape(shape, names);

  return result;
}

/** Collect the shapes of a loaded SVG document in drawing order. */
static Vector<SVGShape> collect_shapes(tvg::Picture &picture, const SVGNameMap &names)
{
  struct VisitContext {
    Vector<SVGShape> shapes;
    const SVGNameMap &names;
  };
  VisitContext context{{}, names};

  tvg::Accessor *accessor = tvg::Accessor::gen();
  accessor->set(
      &picture,
      [](const tvg::Paint *paint, void *user_data) -> bool {
        VisitContext &context = *static_cast<VisitContext *>(user_data);
        if (paint->type() == tvg::Type::Shape) {
          if (std::optional<SVGShape> shape = convert_shape(
                  *static_cast<const tvg::Shape *>(paint), context.names))
          {
            context.shapes.append(std::move(*shape));
          }
        }
        return true;
      },
      &context);
  delete accessor;

  return std::move(context.shapes);
}

/* Make room for curves and points from the SVG shape.
 * Returns the index range of newly added curves. */
static IndexRange extend_curves_geometry(bke::CurvesGeometry &curves, const SVGShape &shape)
{
  const int old_curves_num = curves.curves_num();
  const int old_points_num = curves.points_num();
  const Span<int> old_offsets = curves.offsets();

  Vector<int> new_curve_offsets;
  for (const SubPath &path : shape.paths) {
    new_curve_offsets.append(path.points.size());
  }
  if (new_curve_offsets.is_empty()) {
    return {};
  }
  new_curve_offsets.append(0);
  const OffsetIndices new_points_by_curve = offset_indices::accumulate_counts_to_offsets(
      new_curve_offsets, old_points_num);

  const IndexRange new_curves_range = {old_curves_num, new_points_by_curve.size()};
  const int curves_num = new_curves_range.one_after_last();
  const int points_num = new_points_by_curve.total_size() + old_points_num;

  Array<int> new_offsets(curves_num + 1);
  if (old_curves_num > 0) {
    new_offsets.as_mutable_span().slice(0, old_curves_num).copy_from(old_offsets.drop_back(1));
  }
  new_offsets.as_mutable_span()
      .slice(old_curves_num, new_curve_offsets.size())
      .copy_from(new_curve_offsets);

  curves.resize(points_num, curves_num);
  curves.offsets_for_write().copy_from(new_offsets);

  curves.tag_topology_changed();

  return new_curves_range;
}

static void shape_attributes_to_curves(bke::CurvesGeometry &curves,
                                       const SVGShape &shape,
                                       const IndexRange curves_range,
                                       const float4x4 &transform,
                                       const int shape_index,
                                       const int material_index)
{
  /* Path width is twice the radius. */
  const float path_width_scale = 0.5f * math::average(math::to_scale(transform));
  const OffsetIndices points_by_curve = curves.points_by_curve();

  curves.curve_types_for_write().slice(curves_range).fill(CURVE_TYPE_BEZIER);
  curves.update_curve_types();

  bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
  bke::SpanAttributeWriter<int> materials = attributes.ensure_for_write_span<int>(
      "material_index", bke::AttrDomain::Curve);
  MutableSpan<bool> cyclic = curves.cyclic_for_write();

  bke::SpanAttributeWriter fill_colors = attributes.ensure_for_write_span<ColorGeometry4f>(
      "fill_color", bke::AttrDomain::Curve);
  bke::SpanAttributeWriter<float> fill_opacities = attributes.ensure_for_write_span<float>(
      "fill_opacity", bke::AttrDomain::Curve);

  MutableSpan<float3> positions = curves.positions_for_write();
  MutableSpan<float3> handle_positions_left = curves.handle_positions_left_for_write();
  MutableSpan<float3> handle_positions_right = curves.handle_positions_right_for_write();
  MutableSpan<int8_t> handle_types_left = curves.handle_types_left_for_write();
  MutableSpan<int8_t> handle_types_right = curves.handle_types_right_for_write();
  bke::SpanAttributeWriter<float> radii = attributes.ensure_for_write_span<float>(
      "radius", bke::AttrDomain::Point);
  bke::SpanAttributeWriter<ColorGeometry4f> vertex_colors =
      attributes.ensure_for_write_span<ColorGeometry4f>("vertex_color", bke::AttrDomain::Point);
  bke::SpanAttributeWriter<float> point_opacities = attributes.ensure_for_write_span<float>(
      "opacity", bke::AttrDomain::Point);

  materials.span.slice(curves_range).fill(material_index);
  fill_colors.span.slice(curves_range).fill(shape.fill_color);
  fill_opacities.span.slice(curves_range).fill(shape.fill_color.a);

  /* Ensure stroke/fill attributes exist if non-zero values need to be written. */
  if (!shape.use_stroke) {
    bke::SpanAttributeWriter<bool> hide_stroke = attributes.ensure_for_write_span<bool>(
        "hide_stroke", bke::AttrDomain::Curve);
    hide_stroke.span.slice(curves_range).fill(!shape.use_stroke);
    hide_stroke.finish();
  }
  if (shape.use_fill) {
    bke::SpanAttributeWriter<int> fill_ids = attributes.ensure_for_write_span<int>(
        "fill_id", bke::AttrDomain::Curve);
    fill_ids.span.slice(curves_range).fill(shape.use_fill ? shape_index + 1 : 0);
    fill_ids.finish();
  }

  const float radius = shape.stroke_width * path_width_scale;

  for (const int shape_i : shape.paths.index_range()) {
    const SubPath &path = shape.paths[shape_i];
    const int curve_index = curves_range[shape_i];
    const IndexRange points = points_by_curve[curve_index];
    BLI_assert(points.size() == path.points.size());

    cyclic[curve_index] = path.cyclic;

    for (const int i : path.points.index_range()) {
      const CurvePoint &point = path.points[i];
      const int point_i = points[i];

      positions[point_i] = math::transform_point(transform, float3(point.position, 0.0f));
      handle_positions_left[point_i] = math::transform_point(transform,
                                                             float3(point.handle_left, 0.0f));
      handle_positions_right[point_i] = math::transform_point(transform,
                                                              float3(point.handle_right, 0.0f));
      handle_types_left[point_i] = point.handle_type_left;
      handle_types_right[point_i] = point.handle_type_right;

      radii.span[point_i] = radius;

      vertex_colors.span[point_i] = shape.stroke_color;
      point_opacities.span[point_i] = shape.stroke_color.a;
    }
  }

  materials.finish();
  fill_colors.finish();
  fill_opacities.finish();
  radii.finish();
  vertex_colors.finish();
  point_opacities.finish();
  curves.tag_positions_changed();
  curves.tag_radii_changed();
}

static void shift_to_bounds_center(GreasePencil &grease_pencil)
{
  const std::optional<Bounds<float3>> bounds = [&]() {
    std::optional<Bounds<float3>> bounds;
    for (GreasePencilDrawingBase *drawing_base : grease_pencil.drawings()) {
      if (drawing_base->type != GP_DRAWING) {
        continue;
      }
      Drawing &drawing = reinterpret_cast<GreasePencilDrawing *>(drawing_base)->wrap();
      bounds = bounds::merge(bounds, drawing.strokes().bounds_min_max());
    }
    return bounds;
  }();
  if (!bounds) {
    return;
  }
  const float3 offset = -bounds->center();

  for (GreasePencilDrawingBase *drawing_base : grease_pencil.drawings()) {
    if (drawing_base->type != GP_DRAWING) {
      continue;
    }
    Drawing &drawing = reinterpret_cast<GreasePencilDrawing *>(drawing_base)->wrap();
    drawing.strokes_for_write().translate(offset);
    drawing.tag_positions_changed();
  }
}

bool SVGImporter::read(StringRefNull filepath)
{
  char abs_filepath[FILE_MAX];
  STRNCPY(abs_filepath, filepath.c_str());
  BLI_path_abs(abs_filepath, BKE_main_blendfile_path_from_global());

  size_t source_size = 0;
  char *source = BLI_file_read_text_as_mem(abs_filepath, 0, &source_size);
  BLI_SCOPED_DEFER([&]() { MEM_delete(source); });
  if (source == nullptr) {
    BKE_report(context_.reports, RPT_ERROR, "Could not open SVG");
    return false;
  }
  const StringRef source_ref(source, int64_t(source_size));

  tvg::Picture *picture = tvg::Picture::gen();
  if (picture == nullptr ||
      picture->load(source, uint32_t(source_size), "svg", nullptr, true) != tvg::Result::Success)
  {
    tvg::Paint::rel(picture);
    BKE_report(context_.reports, RPT_ERROR, "Could not open SVG");
    return false;
  }

  const SVGNameMap names = svg_name_map_from_source(source_ref);
  const Vector<SVGShape> shapes = collect_shapes(*picture, names);
  tvg::Paint::rel(picture);

  /* Create grease pencil object. */
  char filename[FILE_MAX];
  BLI_path_split_file_part(abs_filepath, filename);
  object_ = create_object(filename);
  if (object_ == nullptr) {
    BKE_report(context_.reports, RPT_ERROR, "Unable to create new object");
    return false;
  }
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object_->data);

  /* The three possible materials that might be created. */
  std::optional<int> mat_index_stroke;
  std::optional<int> mat_index_fill;
  std::optional<int> mat_index_both;

  const float scene_unit_scale = (context_.scene->unit.system != USER_UNIT_NONE &&
                                  params_.use_scene_unit) ?
                                     context_.scene->unit.scale_length :
                                     1.0f;
  /* ThorVG parses SVG at a fixed 96 DPI and reports coordinates in pixels. */
  constexpr float px_to_mm = 25.4f / 96.0f;
  /* Overall scale for SVG coordinates in millimeters. */
  const float svg_scale = 0.001f * px_to_mm / scene_unit_scale * params_.scale;
  /* Grease pencil is rotated 90 degrees in X axis by default. */
  const float4x4 transform = math::scale(
      math::from_rotation<float4x4>(math::EulerXYZ(DEG2RAD(-90), 0, 0)), float3(svg_scale));

  /* True if any shape has a color gradient, which are not fully supported. */
  bool has_color_gradient = false;

  std::string prv_id = "*";
  int suffix = 0;
  int shape_index = 0;
  for (const SVGShape &shape : shapes) {
    std::string layer_id = shape.layer_name.empty() ? fmt::format("Layer_{:03d}", suffix) :
                                                      shape.layer_name;
    if (prv_id != layer_id) {
      suffix++;
      layer_id = shape.layer_name.empty() ? fmt::format("Layer_{:03d}", suffix) : shape.layer_name;
      prv_id = layer_id;
    }

    /* Check if the layer exist and create if needed. */
    Layer &layer = [&]() -> Layer & {
      TreeNode *layer_node = grease_pencil.find_node_by_name(layer_id);
      if (layer_node && layer_node->is_layer()) {
        return layer_node->as_layer();
      }

      Layer &layer = grease_pencil.add_layer(layer_id);
      layer.as_node().flag |= GP_LAYER_TREE_NODE_USE_LIGHTS;
      return layer;
    }();

    /* Check frame. */
    Drawing *drawing = grease_pencil.get_drawing_at(layer, params_.frame_number);
    if (drawing == nullptr) {
      drawing = grease_pencil.insert_frame(layer, params_.frame_number);
      if (!drawing) {
        continue;
      }
    }

    /* Find or create materials. */
    const bool is_fill = shape.use_fill;
    const bool is_stroke = shape.use_stroke || !is_fill;
    int material_index;
    if (is_stroke && is_fill) {
      if (!mat_index_both) {
        mat_index_both = create_material("Both");
      }

      material_index = *mat_index_both;
    }
    else if (is_stroke) {
      if (!mat_index_stroke) {
        mat_index_stroke = create_material("Stroke");
      }

      material_index = *mat_index_stroke;
    }
    else {
      if (!mat_index_fill) {
        mat_index_fill = create_material("Fill");
      }

      material_index = *mat_index_fill;
    }

    has_color_gradient |= shape.has_gradient;

    bke::CurvesGeometry &curves = drawing->strokes_for_write();
    const IndexRange new_curves_range = extend_curves_geometry(curves, shape);
    if (new_curves_range.is_empty()) {
      continue;
    }

    shape_attributes_to_curves(
        curves, shape, new_curves_range, transform, shape_index, material_index);
    drawing->strokes_for_write() = std::move(curves);

    shape_index++;
  }

  /* Calculate bounding box and move all points to new origin center. */
  if (params_.recenter_bounds) {
    shift_to_bounds_center(grease_pencil);
  }

  if (has_color_gradient) {
    BKE_report(context_.reports,
               RPT_WARNING,
               "SVG has gradients, Grease Pencil color will be approximated");
  }

  return true;
}

bool import_svg(const IOContext &context, const ImportParams &params, StringRefNull filepath)
{
  SVGImporter importer(context, params);
  return importer.read(filepath);
}

}  // namespace io::grease_pencil

}  // namespace blender
