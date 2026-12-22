/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edsculpt
 */

/* Paint a color made from hash of node pointer. */
// #define DEBUG_PIXEL_NODES

#include "DNA_brush_types.h"
#include "DNA_image_types.h"
#include "DNA_object_types.h"
#include "DNA_screen_types.h"
#include "DNA_userdef_types.h"

#include "ED_paint.hh"
#include "ED_view3d.hh"

#include "BLI_bit_vector.hh"
#include "BLI_bounds.hh"
#include "BLI_colorspace.hh"
#include "BLI_enumerable_thread_specific.hh"
#include "BLI_kdtree_new.hh"
#include "BLI_listbase.hh"
#include "BLI_math_color_blend.hh"
#include "BLI_math_color_c.hh"
#include "BLI_math_geom_c.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_math_vector.hh"
#include "BLI_task.hh"
#include "BLI_task_c.hh"
#include "BLI_vector_set.hh"
#ifdef DEBUG_PIXEL_NODES
#  include "BLI_hash_c.hh"
#endif

#include "DNA_mesh_types.h"

#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_interp.hh"

#include "BKE_attribute.hh"
#include "BKE_brush.hh"
#include "BKE_bvh.hh"
#include "BKE_image.hh"
#include "BKE_image_tiles.hh"
#include "BKE_image_wrappers.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_sample.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"
#include "BKE_paint.hh"
#include "BKE_paint_bvh.hh"
#include "BKE_paint_bvh_pixels.hh"

#include "DEG_depsgraph_query.hh"

#include "image_paint_intern.hh"
#include "mesh_brush_common.hh"
#include "sculpt_automask.hh"
#include "sculpt_intern.hh"

#include <atomic>

namespace blender {

namespace ed::sculpt_paint::image {

using namespace blender::bke::pbvh::pixels;
using namespace blender::bke::image;

ImageData::~ImageData()
{
  if (!image) {
    return;
  }

  int non_null_buffers = 0;
  for (ImBuf *buffer : image_buffers.values()) {
    if (buffer) {
      non_null_buffers++;
    }
    BKE_image_release_ibuf(image, buffer, nullptr);
  }
  BLI_assert(non_null_buffers <= image->tiles.count());
  UNUSED_VARS_NDEBUG(non_null_buffers);
  image_buffers.clear();
}
std::unique_ptr<ImageData> ImageData::init_active_image(Object &ob, ImagePaintSettings &settings)
{
  std::optional<CanvasImageData> canvas_image_data = BKE_paint_canvas_image_get(settings, ob);
  if (!canvas_image_data) {
    return nullptr;
  }

  std::unique_ptr<ImageData> image_data = std::make_unique<ImageData>();
  image_data->image = canvas_image_data->image;
  image_data->image_user = canvas_image_data->image_user;
  image_data->interp = canvas_image_data->interp;

  BLI_assert(image_data->image);

  return image_data;
}
std::unique_ptr<ImageData> ImageData::init_mask_image(ImagePaintSettings &settings)
{
  if (!settings.stencil) {
    return nullptr;
  }

  std::unique_ptr<ImageData> image_data = std::make_unique<ImageData>();
  image_data->image = settings.stencil;
  image_data->image_user = ImageUser{};
  image_data->is_data_colorspace = true;

  BLI_assert(image_data->image);

  return image_data;
}

void ImageData::reset_after_restore()
{
  /* Restoring invalidates all undo tiles. Clear the mask so the next dab pushes the tiles it
   * touches again, which validates them. Tiles only touched by earlier dabs stay invalid and are
   * left out of the undo step, as their pixels are unchanged. */
  for (MutableSpan<uint32_t> tile_pushed : this->undo_tile_pushed.values()) {
    tile_pushed.fill(0);
  }

  /* Reset all the colors painted by earlier dabs. But keep the original scene-linear colors. */
  for (StrokeTiles &tiles : this->stroke_tiles.values()) {
    for (Vector<float4> &colors : tiles.colors) {
      colors.fill(float4(0.0f));
    }
  }
}

static void fetch_image_buffers(ImageData &image_data,
                                ImageData *mask_data,
                                bke::pbvh::Node & /*node*/,
                                PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);
  for (const UDIMTilePixels &tile : pixel_node.tiles) {
    ImBuf *buffer = image_data.image_buffers.lookup_or_add_cb(tile.tile_number, [&]() {
      ImageUser tile_user = image_data.image_user_get();
      tile_user.tile = tile.tile_number;

      ImBuf *ibuf = BKE_image_acquire_ibuf(image_data.image, &tile_user, nullptr);
      return ibuf;
    });

    if (buffer) {
      image_data.undo_tile_pushed.lookup_or_add_cb(tile.tile_number, [&]() {
        const int64_t tiles_x = (buffer->x + ED_IMAGE_UNDO_TILE_SIZE - 1) >>
                                ED_IMAGE_UNDO_TILE_BITS;
        const int64_t tiles_y = (buffer->y + ED_IMAGE_UNDO_TILE_SIZE - 1) >>
                                ED_IMAGE_UNDO_TILE_BITS;
        return Array<uint32_t>(tiles_x * tiles_y, 0);
      });
      image_data.stroke_tiles.lookup_or_add_cb(tile.tile_number, [&]() {
        const int64_t tiles_x = (buffer->x + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;
        const int64_t tiles_y = (buffer->y + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;
        return StrokeTiles(tiles_x * tiles_y);
      });
      image_data.seam_tile_modified.lookup_or_add_cb(tile.tile_number, [&]() {
        const int tiles_x = (buffer->x + SEAM_TILE_SIZE - 1) >> SEAM_TILE_BITS;
        const int tiles_y = (buffer->y + SEAM_TILE_SIZE - 1) >> SEAM_TILE_BITS;
        return Array<bool>(int64_t(tiles_x) * tiles_y, 0);
      });
      image_data.processors.lookup_or_add_cb(tile.tile_number, [&]() {
        const ColorSpace &buffer_colorspace = buffer->float_data() ? buffer->float_colorspace() :
                                                                     buffer->byte_colorspace();

        TileColorspaceProcessor processor;
        if (image_data.is_data_colorspace) {
          return processor;
        }

        /* Fast path for sRGB byte, to avoid overhead of calling into OpenColorIO. */
        if (!buffer->float_data() && buffer->byte_data() &&
            IMB_colormanagement_space_is_srgb(&buffer_colorspace))
        {
          processor.is_srgb_byte = true;
          processor.is_noop = false;
          return processor;
        }

        ColormanageProcessor buffer_to_linear =
            ColormanageProcessor::colorspace_processor_to_scene_linear_new(buffer_colorspace);
        if (buffer_to_linear.is_noop()) {
          return processor;
        }

        processor.buffer_to_linear_processor = std::move(buffer_to_linear);
        processor.linear_to_buffer_processor =
            ColormanageProcessor::colorspace_processor_from_scene_linear_new(buffer_colorspace);
        processor.is_noop = false;

        return processor;
      });
      if (buffer->float_data()) {
        BLI_assert(ELEM(buffer->channels, 0, 4));
        image_data.data_buffers.add_overwrite(
            tile.tile_number,
            MutableSpan(reinterpret_cast<float4 *>(buffer->float_data_for_write()),
                        IMB_get_pixel_count(buffer)));
      }
      else {
        image_data.data_buffers.add_overwrite(
            tile.tile_number,
            MutableSpan(reinterpret_cast<uchar4 *>(buffer->byte_data_for_write()),
                        IMB_get_pixel_count(buffer)));
      }
    }

    if (mask_data) {
      ImBuf *mask_buffer = mask_data->image_buffers.lookup_or_add_cb(tile.tile_number, [&]() {
        ImageUser tile_user = mask_data->image_user_get();
        tile_user.tile = tile.tile_number;

        ImBuf *ibuf = BKE_image_acquire_ibuf(mask_data->image, &tile_user, nullptr);
        return ibuf;
      });
      if (mask_buffer) {
        if (mask_buffer->float_data()) {
          BLI_assert(ELEM(mask_buffer->channels, 0, 4));
          mask_data->mask_buffers.add_overwrite(
              tile.tile_number,
              Span(reinterpret_cast<const float4 *>(mask_buffer->float_data()),
                   IMB_get_pixel_count(mask_buffer)));
        }
        else {
          mask_data->mask_buffers.add_overwrite(
              tile.tile_number,
              Span(reinterpret_cast<const uchar4 *>(mask_buffer->byte_data()),
                   IMB_get_pixel_count(mask_buffer)));
        }
      }
    }
  }
}

static void calc_pixel_row_positions(const float3 P_start,
                                     const float3 P_delta,
                                     const MutableSpan<float3> positions,
                                     IndexRange range)
{
  PRF_scope(ProfileCategory::Editor);
  BLI_assert(range.size() == positions.size());

  const float3 start = P_start + P_delta * range.start();
  for (const int i : positions.index_range()) {
    positions[i] = start + P_delta * i;
  }
}

namespace {

/* TODO: Replace with #Bounds.intersects once it handles the edge case where the intersection of
 * the two bounds loses a dimension (`is_empty` returns false when `intersects` should return
 * true). */
static bool isect_aabb_aabb_v2(const Bounds<float2> &a, const Bounds<float2> &b)
{
  return a.min.x < b.max.x && a.min.y < b.max.y && b.min.x < a.max.x && b.min.y < a.max.y;
}

/**
 * The bounds of the brush depend on the falloff shape (Sphere / Projected). This helper class
 * abstracts away the intersection checks with the brush bounds.
 */
class BrushBounds {
  /* The falloff shape is either Sphere or Projected (PAINT_FALLOFF_SHAPE_SPHERE /
   * PAINT_FALLOFF_SHAPE_TUBE). */
  eBrushFalloffShape falloff_shape_;

  /** Used for #PAINT_FALLOFF_SHAPE_SPHERE. */
  Bounds<float3> sphere_bounds_;

  /** Used for #PAINT_FALLOFF_SHAPE_TUBE. */
  float3 location_;
  float3 plane_x_;
  float3 plane_y_;
  Bounds<float2> view_bounds_;

 public:
  BrushBounds(const eBrushFalloffShape shape,
              const float3 &center,
              const float radius,
              const float3 &view_normal)
      : falloff_shape_(shape),
        sphere_bounds_(center - radius, center + radius),
        location_(center),
        view_bounds_(float2(-radius), float2(radius))
  {
    if (shape == PAINT_FALLOFF_SHAPE_TUBE) {
      /* The x and y axis of the plane we're projecting onto. */
      plane_x_ = math::normalize(math::orthogonal(view_normal));
      plane_y_ = math::cross(view_normal, plane_x_);
    }
  }

  bool intersects_triangle(const float3 &p0, const float3 &p1, const float3 &p2) const
  {
    switch (falloff_shape_) {
      case PAINT_FALLOFF_SHAPE_SPHERE: {
        Bounds<float3> tri_bounds(p0);
        math::min_max(p1, tri_bounds.min, tri_bounds.max);
        math::min_max(p2, tri_bounds.min, tri_bounds.max);
        /* TODO: Use #Bounds.intersects. */
        return isect_aabb_aabb_v3(
            sphere_bounds_.min, sphere_bounds_.max, tri_bounds.min, tri_bounds.max);
      }
      case PAINT_FALLOFF_SHAPE_TUBE: {
        Bounds<float2> tri_bounds(project_2d(p0));
        math::min_max(project_2d(p1), tri_bounds.min, tri_bounds.max);
        math::min_max(project_2d(p2), tri_bounds.min, tri_bounds.max);
        /* TODO: Use #Bounds.intersects. */
        return isect_aabb_aabb_v2(view_bounds_, tri_bounds);
      }
    }
    BLI_assert_unreachable();
    return true;
  }

  bool intersects_segment(const float3 &start, const float3 &end) const
  {
    switch (falloff_shape_) {
      case PAINT_FALLOFF_SHAPE_SPHERE:
        return sphere_bounds_.intersects_segment(start, end);
      case PAINT_FALLOFF_SHAPE_TUBE:
        return view_bounds_.intersects_segment(project_2d(start), project_2d(end));
    }
    BLI_assert_unreachable();
    return true;
  }

  bool intersects_bounds(const Bounds<float3> &bounds) const
  {
    switch (falloff_shape_) {
      case PAINT_FALLOFF_SHAPE_SPHERE:
        /* TODO: Use #Bounds.intersects. */
        return isect_aabb_aabb_v3(sphere_bounds_.min, sphere_bounds_.max, bounds.min, bounds.max);
      case PAINT_FALLOFF_SHAPE_TUBE: {
        /* Project the corners of the 3D bounds to create 2D bounds. */
        const std::array corners = bounds::corners(bounds);
        Bounds<float2> projected_bounds(project_2d(corners[0]));
        for (const float3 &corner : Span(corners).drop_front(1)) {
          math::min_max(project_2d(corner), projected_bounds.min, projected_bounds.max);
        }
        /* TODO: Use #Bounds.intersects. */
        return isect_aabb_aabb_v2(view_bounds_, projected_bounds);
      }
    }
    BLI_assert_unreachable();
    return true;
  }

 private:
  /**
   * Projects the 3D position onto the 3D plane defined by the view normal and center position.
   */
  float2 project_2d(const float3 &position) const
  {
    const float3 offset = position - location_;
    return float2(math::dot(offset, plane_x_), math::dot(offset, plane_y_));
  }
};

}  // namespace

static BitVector<> init_uv_primitives_brush_test(const BrushBounds &brush_bounds,
                                                 const Span<int> corner_verts,
                                                 const Span<int3> corner_tris,
                                                 const Span<int> tri_indices,
                                                 const Span<float3> positions)
{
  PRF_scope(ProfileCategory::Editor);
  BitVector<> brush_test(tri_indices.size());
  for (const int i : tri_indices.index_range()) {
    const int3 &tri = corner_tris[tri_indices[i]];
    const float3 &p0 = positions[corner_verts[tri[0]]];
    const float3 &p1 = positions[corner_verts[tri[1]]];
    const float3 &p2 = positions[corner_verts[tri[2]]];
    brush_test[i].set(brush_bounds.intersects_triangle(p0, p1, p2));
  }
  return brush_test;
}

static void apply_selection_filter(const Span<int> corner_tri_faces,
                                   const Span<int> tri_indices,
                                   const Span<bool> select_poly,
                                   BitVector<> &brush_test)
{
  BLI_assert(tri_indices.size() == brush_test.size());

  for (const int i : tri_indices.index_range()) {
    const bool current = brush_test[i];
    brush_test[i].set(current && select_poly[corner_tri_faces[tri_indices[i]]]);
  }
}

namespace {

/** Cached settings for faster paint blending. */
struct PaintBlendSettings {
  explicit PaintBlendSettings(const Brush &brush)
      : brush_alpha(brush.alpha),
        blend_mode(IMB_BlendMode(brush.blend)),
        lock_alpha((brush.flag & BRUSH_LOCK_ALPHA) &&
                   !ELEM(blend_mode, IMB_BLEND_ERASE_ALPHA, IMB_BLEND_ADD_ALPHA))
  {
  }

  float brush_alpha;
  IMB_BlendMode blend_mode;
  bool lock_alpha;
};

}  // namespace

/** Blend one pixel with the brush. */
BLI_INLINE float4 paint_blend_pixel(const float4 &brush_color,
                                    const float brush_alpha,
                                    const bool is_mix,
                                    const IMB_BlendMode blend_mode,
                                    const bool lock_alpha,
                                    const float factor,
                                    const float4 color)
{
  const float4 paint_color = brush_color * (factor * brush_alpha);
  /* Many blend modes don't write alpha to the result, so copy it. */
  float4 result = color;
  /* TODO: try making IMB_blend_color_float inline instead. */
  if (is_mix) {
    blend_color_mix_float(result, color, paint_color);
  }
  else {
    IMB_blend_color_float(result, color, paint_color, blend_mode);
  }
  if (lock_alpha) {
    result.w = color.w;
  }
  return result;
}

#ifdef DEBUG_PIXEL_NODES
static float4 paint_debug_color(float4 scene, const int img_y)
{
  if ((img_y >> 3) & 1) {
    scene.x *= 0.5f;
    scene.y *= 0.5f;
    scene.z *= 0.5f;
  }
  return scene;
}
#endif

/**
 * Slower paint pixels blending with OpenColorIO conversion.
 */
template<typename PixelT, typename ColorsT>
BLI_NOINLINE static void paint_blend_pixels_color_managed(
    const PaintBlendSettings &settings,
    const ColorsT colors,
    const Span<float> factors,
    const MutableSpan<PixelT> image_pixels,
    [[maybe_unused]] const int img_y,
    const TileColorspaceProcessor &processors,
    Vector<float4> &paint_pixels)
{
  constexpr bool is_float = std::is_same_v<typename PixelT::base_type, float>;
  PRF_scope(ProfileCategory::Editor);

  const int size = factors.size();
  MutableSpan<float4> scene_linear_pixels;

  /* Convert from image colorspace to scene linear. */
  if constexpr (is_float) {
    scene_linear_pixels = image_pixels;
  }
  else {
    paint_pixels.resize(size);
    for (int i = 0; i < size; i++) {
      rgba_uchar_to_float(paint_pixels[i], image_pixels[i]);
    }
    scene_linear_pixels = paint_pixels;
  }

  if (!processors.is_noop) {
    processors.buffer_to_linear_processor.apply(
        reinterpret_cast<float *>(scene_linear_pixels.data()), size, 1, 4, false);
  }

  /* Blend. */
  const bool is_mix = settings.blend_mode == IMB_BLEND_MIX;
  for (int i = 0; i < size; i++) {
    float4 scene = scene_linear_pixels[i];
#ifdef DEBUG_PIXEL_NODES
    scene = paint_debug_color(scene, img_y);
#endif
    scene_linear_pixels[i] = paint_blend_pixel(colors[i],
                                               settings.brush_alpha,
                                               is_mix,
                                               settings.blend_mode,
                                               settings.lock_alpha,
                                               factors[i],
                                               scene);
  }

  /* Convert from scene linear to image colorspace. */
  if (!processors.is_noop) {
    processors.linear_to_buffer_processor.apply(
        reinterpret_cast<float *>(scene_linear_pixels.data()), size, 1, 4, false);
  }

  /* Write out byte, float was already modified in place. */
  if constexpr (!is_float) {
    for (int i = 0; i < size; i++) {
      rgba_float_to_uchar(image_pixels[i], scene_linear_pixels[i]);
    }
  }
}

inline static float4 scene_linear_pixel_get(
    const Map<image::TileNumber, TileColorspaceProcessor> &tile_processors,
    const Map<image::TileNumber, BufferType> &tile_buffers,
    const image::TileNumber tile_number,
    const int img_index)
{
  const BufferType type = tile_buffers.lookup(tile_number);
  const TileColorspaceProcessor &processor = *tile_processors.lookup_ptr(tile_number);

  if (std::holds_alternative<MutableSpan<float4>>(type)) {
    const Span<float4> image_pixels = std::get<MutableSpan<float4>>(type);
    if (processor.is_noop) {
      return image_pixels[img_index];
    }
    float4 scene = image_pixels[img_index];
    processor.buffer_to_linear_processor.apply_v4(scene);
    return scene;
  }
  if (std::holds_alternative<MutableSpan<uchar4>>(type)) {
    const Span<uchar4> image_pixels = std::get<MutableSpan<uchar4>>(type);
    if (processor.is_srgb_byte) {
      float4 scene;
      srgb_to_linearrgb_uchar4(scene, image_pixels[img_index]);
      IMB_colormanagement_rec709_to_scene_linear(scene, scene);
      return scene;
    }

    float4 scene;
    rgba_uchar_to_float(scene, image_pixels[img_index]);
    processor.buffer_to_linear_processor.apply_v4(scene);
    return scene;
  }

  BLI_assert_unreachable();
  return float4(0.0f);
}

namespace {

/** Paint color sources for #ColorsT in #paint_blend_pixels. */
struct SinglePaintColor {
  float4 color;

  const float4 &operator[](const int /*i*/) const
  {
    return color;
  }
};

struct ArrayPaintColor {
  Span<float4> colors;

  float4 operator[](const int i) const
  {
    /* TODO: Should this read the alpha of the source pixel or just use the color? */
    return float4(colors[i].xyz(), 1.0f);
  }
};

/** Premultiplied colors, where the alpha acts as an additional mask. */
struct TexturePaintColor {
  Span<float4> colors;

  const float4 &operator[](const int i) const
  {
    return colors[i];
  }
};

};  // namespace

/**
 * Perform paint pixel blending with computed factors.
 * Templated and specialized for common color spaces since this is a hot-spot.
 */
template<typename PixelT, typename ColorsT>
static void paint_blend_pixels(const PaintBlendSettings &settings,
                               const ColorsT colors,
                               const Span<float> factors,
                               const MutableSpan<PixelT> image_pixels,
                               const int img_y,
                               const TileColorspaceProcessor &processors,
                               Vector<float4> &paint_pixels)
{
  constexpr bool is_float = std::is_same_v<typename PixelT::base_type, float>;
  const bool fast_colorspace = is_float ? processors.is_noop : processors.is_srgb_byte;
  if (!fast_colorspace) {
    /* Slow path with OpenColorIO. */
    paint_blend_pixels_color_managed<PixelT>(
        settings, colors, factors, image_pixels, img_y, processors, paint_pixels);
    return;
  }

  PRF_scope(ProfileCategory::Editor);

  /* Keep variables in registers during the loop. */
  const int size = factors.size();
  const float brush_alpha = settings.brush_alpha;
  const bool is_mix = settings.blend_mode == IMB_BLEND_MIX;
  const IMB_BlendMode blend_mode = settings.blend_mode;
  const bool lock_alpha = settings.lock_alpha;

  if constexpr (is_float) {
    /* Scene linear float. */
    for (int i = 0; i < size; i++) {
      float4 scene = image_pixels[i];
#ifdef DEBUG_PIXEL_NODES
      scene = paint_debug_color(scene, img_y);
#endif
      image_pixels[i] = paint_blend_pixel(
          colors[i], brush_alpha, is_mix, blend_mode, lock_alpha, factors[i], scene);
    }
  }
  else {
    /* sRGB byte. */
    paint_pixels.resize(size);
    for (int i = 0; i < size; i++) {
      float4 scene;
      srgb_to_linearrgb_uchar4(scene, image_pixels[i]);
      IMB_colormanagement_rec709_to_scene_linear(scene, scene);
#ifdef DEBUG_PIXEL_NODES
      scene = paint_debug_color(scene, img_y);
#endif
      paint_pixels[i] = paint_blend_pixel(
          colors[i], brush_alpha, is_mix, blend_mode, lock_alpha, factors[i], scene);
    }

    /* SIMD optimized write. */
    const float (*matrix)[3] = blender::colorspace::scene_linear_is_rec709 ?
                                   nullptr :
                                   reinterpret_cast<const float (*)[3]>(
                                       blender::colorspace::scene_linear_to_rec709.ptr());
    linearrgb_to_srgb_uchar4_n(reinterpret_cast<uchar(*)[4]>(image_pixels.data()),
                               reinterpret_cast<const float (*)[4]>(paint_pixels.data()),
                               size,
                               matrix);
  }
}

template<typename ColorsT>
static void paint_blend_pixels(const PaintBlendSettings &settings,
                               const ColorsT colors,
                               const Span<float> factors,
                               const BufferType &buffer,
                               const int img_index,
                               const int img_y,
                               const TileColorspaceProcessor &processors,
                               Vector<float4> &paint_pixels)
{
  if (std::holds_alternative<MutableSpan<float4>>(buffer)) {
    paint_blend_pixels<float4>(
        settings,
        colors,
        factors,
        std::get<MutableSpan<float4>>(buffer).slice(img_index, factors.size()),
        img_y,
        processors,
        paint_pixels);
    return;
  }
  paint_blend_pixels<uchar4>(
      settings,
      colors,
      factors,
      std::get<MutableSpan<uchar4>>(buffer).slice(img_index, factors.size()),
      img_y,
      processors,
      paint_pixels);
}

namespace {

struct PaintLocalData {
  Vector<float3> pixel_positions;
  Vector<float> distances;
  Vector<float> factors;
  /** Stroke opacity of pixels, separate from the flow factors.
   * For brushes that don't accumulate. */
  Vector<float> opacities;
  Vector<float> texture_alpha_values;

  Vector<float4> paint_blend_pixels;
  Vector<float4> texture_colors;

  /** Spans that were painted on by the thread. */
  struct ModifiedSpan {
    int x, y, size;
  };
  Vector<ModifiedSpan> modified_spans;
};

}  // namespace

static Bounds<int2> negative_bounds()
{
  return {int2(std::numeric_limits<int>::max()), int2(std::numeric_limits<int>::lowest())};
}

static void orig_pixels_to_scene_linear(const ImBuf &orig_buffer,
                                        const TileColorspaceProcessor &processors,
                                        const int2 size,
                                        const MutableSpan<float4> r_pixels)
{
  PRF_scope(ProfileCategory::Editor);
  if (const float *buffer = orig_buffer.float_data()) {
    const Span<float4> orig_pixels = Span<float4>(reinterpret_cast<const float4 *>(buffer),
                                                  SCRATCH_TILE_AREA);
    for (const int y : IndexRange(size.y)) {
      const int row_start = y * SCRATCH_TILE_SIZE;
      const MutableSpan<float4> row = r_pixels.slice(row_start, size.x);
      row.copy_from(orig_pixels.slice(row_start, size.x));
    }
  }
  else if (const uint8_t *buffer = orig_buffer.byte_data()) {
    const Span<uchar4> orig_pixels = Span<uchar4>(reinterpret_cast<const uchar4 *>(buffer),
                                                  SCRATCH_TILE_AREA);
    if (processors.is_srgb_byte) {
      for (const int y : IndexRange(size.y)) {
        const int row_start = y * SCRATCH_TILE_SIZE;
        const MutableSpan<float4> row = r_pixels.slice(row_start, size.x);
        const Span<uchar4> src = orig_pixels.slice(row_start, size.x);

        for (const int i : row.index_range()) {
          srgb_to_linearrgb_uchar4(row[i], src[i]);
          IMB_colormanagement_rec709_to_scene_linear(row[i], row[i]);
        }
      }
    }
    else {
      for (const int y : IndexRange(size.y)) {
        const int row_start = y * SCRATCH_TILE_SIZE;
        const MutableSpan<float4> row = r_pixels.slice(row_start, size.x);
        const Span<uchar4> src = orig_pixels.slice(row_start, size.x);
        for (const int i : row.index_range()) {
          rgba_uchar_to_float(row[i], src[i]);
        }
      }
    }
  }
  if (!processors.is_noop && !processors.is_srgb_byte) {
    processors.buffer_to_linear_processor.apply(
        reinterpret_cast<float *>(r_pixels.data()), SCRATCH_TILE_SIZE, size.y, 4, false);
  }
}

static void stroke_tile_ensure(ImageData &image_data,
                               StrokeTiles &stroke_tiles,
                               const int tile_index,
                               const ImBuf &orig_buffer,
                               const TileColorspaceProcessor &processor,
                               const int2 size)
{
  std::atomic_ref<uint32_t> allocated(stroke_tiles.allocated[tile_index]);
  /* This atomic load is free on x86_64, and cheap on arm64. */
  if (allocated.load(std::memory_order_acquire)) {
    return;
  }

  /* TODO: Unfortunately, this means we're basically running this whole function single-threaded.
   * Make sure this doesn't have a big performance impact. */
  std::scoped_lock allocate_lock(image_data.stroke_tiles_mutex);
  if (allocated.load(std::memory_order_relaxed)) {
    return;
  }
  stroke_tiles.orig_pixels[tile_index].resize(SCRATCH_TILE_AREA, float4(0.0f));
  stroke_tiles.colors[tile_index].resize(SCRATCH_TILE_AREA, float4(0.0f));
  orig_pixels_to_scene_linear(orig_buffer, processor, size, stroke_tiles.orig_pixels[tile_index]);

  allocated.store(1, std::memory_order_release);
}

/**
 * Save the pre-stroke pixels of an undo tile for a pixel row, just-in-time
 * before painting. Uses a mask to quickly skip already pushed tiles.
 */
static void push_undo_tiles(ImageData &image_data,
                            const image::TileNumber tile_number,
                            ImBuf &image_buffer,
                            MutableSpan<uint32_t> tile_pushed,
                            StrokeTiles &stroke_tiles,
                            const int img_x_start,
                            const int img_x_end,
                            const int img_y)
{
  PRF_scope(ProfileCategory::Editor);
  const int tile_y = img_y >> ED_IMAGE_UNDO_TILE_BITS;
  const int tile_x_start = img_x_start >> ED_IMAGE_UNDO_TILE_BITS;
  const int tile_x_end = img_x_end >> ED_IMAGE_UNDO_TILE_BITS;
  const int undo_tiles_x = (image_buffer.x + ED_IMAGE_UNDO_TILE_SIZE - 1) >>
                           ED_IMAGE_UNDO_TILE_BITS;

  for (int tile_x = tile_x_start; tile_x <= tile_x_end; tile_x++) {
    const int tile_index = tile_y * undo_tiles_x + tile_x;
    std::atomic_ref<uint32_t> pushed(tile_pushed[tile_index]);
    /* This atomic load is free on x86_64, and cheap on arm64. */
    if (pushed.load(std::memory_order_acquire)) {
      continue;
    }
    ImageUser tile_user = image_data.image_user_get();
    tile_user.tile = tile_number;
    PaintTileMap *undo_tiles = ED_image_paint_tile_map_get();
    const ImBuf *orig_buffer = ED_image_paint_tile_push(
        undo_tiles, image_data.image, &image_buffer, &tile_user, tile_x, tile_y, nullptr, nullptr);
    const int2 tile_start = int2(tile_x, tile_y) << SCRATCH_TILE_BITS;
    const int2 size = math::min(int2(SCRATCH_TILE_SIZE),
                                int2(image_buffer.x, image_buffer.y) - tile_start);
    stroke_tile_ensure(image_data,
                       stroke_tiles,
                       tile_index,
                       *orig_buffer,
                       image_data.processors.lookup(tile_number),
                       size);
    pushed.store(1, std::memory_order_release);
  }
}

static IndexRange scratch_tiles_range(const int img_width,
                                      const int img_x_start,
                                      const int img_x_end,
                                      const int img_y)
{
  const int tile_y = img_y >> SCRATCH_TILE_BITS;
  const int tile_x_start = img_x_start >> SCRATCH_TILE_BITS;
  const int tile_x_end = img_x_end >> SCRATCH_TILE_BITS;
  const int scratch_tile_width = (img_width + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;

  const int tile_start = tile_y * scratch_tile_width + tile_x_start;
  const int tile_end = tile_y * scratch_tile_width + tile_x_end;

  return IndexRange::from_begin_end_inclusive(tile_start, tile_end);
}

/** Allocate the scratch tiles covering a pixel row if needed, and tag them as modified. */
static void activate_scratch_tiles(ImageData &image_data,
                                   SmearScratchTiles &scratch,
                                   const int img_width,
                                   const int img_x_start,
                                   const int img_x_end,
                                   const int img_y)
{
  PRF_scope(ProfileCategory::Editor);
  for (const int tile_index : scratch_tiles_range(img_width, img_x_start, img_x_end, img_y)) {
    /* Atomic because threads can share a scratch tile. */
    std::atomic_ref<bool>(scratch.modified[tile_index]).store(true, std::memory_order_relaxed);

    std::atomic_ref<uint32_t> allocated(scratch.allocated[tile_index]);
    /* This atomic load is free on x86_64, and cheap on arm64. */
    if (allocated.load(std::memory_order_acquire)) {
      continue;
    }

    {
      std::scoped_lock allocate_lock(image_data.scratch_mutex);

      if (allocated.load(std::memory_order_relaxed)) {
        continue;
      }

      scratch.colors[tile_index].reinitialize(SCRATCH_TILE_AREA);
      scratch.factors[tile_index].resize(SCRATCH_TILE_AREA, 0);
      scratch.positions[tile_index].reinitialize(SCRATCH_TILE_AREA);
      allocated.store(1, std::memory_order_release);
    }
  }
}

/**
 * Mark the seam tiles covering the given pixel row as modified. Dilated by one tile so a
 * seam whose second source sits one pixel across a tile boundary is still handled.
 */
static void mark_seam_tiles_modified(MutableSpan<bool> mask,
                                     const int tiles_x,
                                     const int tiles_y,
                                     const int x_start,
                                     const int x_end,
                                     const int y)
{
  PRF_scope(ProfileCategory::Editor);
  const int tile_y = y >> SEAM_TILE_BITS;
  const int tile_y_min = (tile_y > 0) ? tile_y - 1 : 0;
  const int tile_y_max = (tile_y + 1 < tiles_y) ? tile_y + 1 : tiles_y - 1;

  const int tile_x_start = x_start >> SEAM_TILE_BITS;
  const int tile_x_end = x_end >> SEAM_TILE_BITS;
  const int tile_x_min = (tile_x_start > 0) ? tile_x_start - 1 : 0;
  const int tile_x_max = (tile_x_end + 1 < tiles_x) ? tile_x_end + 1 : tiles_x - 1;

  for (int dty = tile_y_min; dty <= tile_y_max; dty++) {
    for (int dtx = tile_x_min; dtx <= tile_x_max; dtx++) {
      mask[int64_t(dty) * tiles_x + dtx] = true;
    }
  }
}

template<typename PixelT>
static void calc_stencil_mask_factors(const Span<PixelT> mask_buffer,
                                      const bool is_mask_inverted,
                                      const int2 mask_size,
                                      const int2 image_size,
                                      const MutableSpan<float> tri_factors,
                                      const int tri_row_size,
                                      const int tri_row_x,
                                      const int run_y)
{
  constexpr bool is_float = std::is_same_v<typename PixelT::base_type, float>;
  const float inv_w = 1.0f / image_size[0];
  const float inv_h = 1.0f / image_size[1];
  const float mask_scale_x = mask_size[0] * inv_w;
  const float mask_scale_y = mask_size[1] * inv_h;
  const int mask_run_y = std::clamp(int(run_y * mask_scale_y), 0, mask_size[1]);

  for (int i = 0; i < tri_row_size; i++) {
    if (tri_factors[i] == 0.0f) {
      continue;
    }
    int mask_tri_row_x = std::clamp(int((tri_row_x + i) * mask_scale_x), 0, mask_size[0]);
    int mask_pixel_index = (mask_run_y * mask_size[0]) + mask_tri_row_x;
    float mask_value;

    if constexpr (is_float) {
      const float4 rgba_f = mask_buffer[mask_pixel_index];
      mask_value = ((rgba_f[0] + rgba_f[1] + rgba_f[2]) * (1.0f / 3.0f)) * rgba_f[3];
    }
    else {
      const uchar4 rgba_ub = mask_buffer[mask_pixel_index];
      mask_value = ((rgba_ub[0] + rgba_ub[1] + rgba_ub[2]) * (1.0f / (255.0f * 3.0f))) *
                   (rgba_ub[3] * (1.0f / 255.0f));
    }
    float mask = is_mask_inverted ? mask_value : 1 - mask_value;
    tri_factors[i] *= mask;
  }
}

namespace {

/** The data of a paint step shared between brush types. */
struct PaintStepContext : NonCopyable, NonMovable {
  const Depsgraph &depsgraph;
  const Object &object;
  const Brush &brush;
  const SculptSession &ss;
  const StrokeCache &cache;
  Span<float3> positions_eval;
  Span<int> corner_verts;
  Span<int3> corner_tris;

  /** Only set when painting is restricted to selected faces. */
  Span<int> corner_tri_faces;
  VArraySpan<bool> select_poly;

  const ImageData *mask_data;
  bool is_mask_inverted;

  /** Limit the opacity painted over the whole stroke, see #paint_blend_stroke_pixels. */
  bool limit_stroke_opacity;

  const auto_mask::Cache *automasking;

  PaintStepContext(const Depsgraph &depsgraph,
                   const ImagePaintSettings &paint_settings,
                   const Brush &brush,
                   const Object &ob,
                   const ImageData *mask_data,
                   const bool limit_stroke_opacity)
      : depsgraph(depsgraph),
        object(ob),
        brush(brush),
        ss(*ob.runtime->sculpt_session),
        cache(*ss.cache),
        positions_eval(bke::pbvh::vert_positions_eval(depsgraph, ob)),
        mask_data(mask_data),
        is_mask_inverted((paint_settings.flag & IMAGEPAINT_PROJECT_LAYER_STENCIL_INV) != 0),
        limit_stroke_opacity(limit_stroke_opacity),
        automasking(cache.automasking.get())
  {
    const Mesh &mesh = *id_cast<const Mesh *>(ob.data);
    corner_verts = mesh.corner_verts();
    corner_tris = mesh.corner_tris();
    if ((mesh.editflag & ME_EDIT_PAINT_FACE_SEL) != 0) {
      const bke::AttributeAccessor attributes = mesh.attributes();
      select_poly = *attributes.lookup<bool>(".select_poly", bke::AttrDomain::Face);
      corner_tri_faces = mesh.corner_tri_faces();
    }
  }
};

/** Painting UDIM tile context shared between all its runs. */
struct PaintTileData : NonCopyable, NonMovable {
  PaintTileData(const UDIMTilePixels &pixels,
                ImBuf &image_buffer,
                BufferType buffer,
                const TileColorspaceProcessor &processors,
                StrokeTiles &stroke_tiles)
      : pixels(pixels),
        image_buffer(image_buffer),
        buffer(buffer),
        processors(processors),
        stroke_tiles(stroke_tiles)
  {
  }

  const UDIMTilePixels &pixels;
  ImBuf &image_buffer;
  BufferType buffer;
  const TileColorspaceProcessor &processors;
  StrokeTiles &stroke_tiles;
};

/** Run of pixels affect by a brush. Note some factors can be zero. */
struct PixelRun {
  int x;
  int y;
  int size;
  /** For brushes that don't accumulate, this is only the flow, without the opacity factors. */
  Span<float> factors;
  Span<float3> positions;
  /** Only used by brushes that don't accumulate. */
  Span<float> opacities;
};

}  // namespace

static Array<float3> calc_tri_automask_factors(const Depsgraph &depsgraph,
                                               const Object &object,
                                               const auto_mask::Cache &automasking,
                                               const bke::pbvh::MeshNode &node,
                                               const Span<int> corner_verts,
                                               const Span<int3> corner_tris,
                                               const Span<int> tri_indices,
                                               BitVector<> &brush_test)
{
  PRF_scope(ProfileCategory::Editor);
  IndexMaskMemory memory;
  const IndexMask tested_tris = IndexMask::from_predicate(
      tri_indices.index_range(), memory, [&](const int64_t i) { return brush_test[i]; });

  VectorSet<int> verts;
  Array<int3> tri_vert_indices(tested_tris.size());
  tested_tris.foreach_index([&](const int64_t i, const int64_t pos) {
    const int3 &tri = corner_tris[tri_indices[i]];
    for (const int j : IndexRange(3)) {
      tri_vert_indices[pos][j] = verts.index_of_or_add(corner_verts[tri[j]]);
    }
  });

  Array<float> vert_factors(verts.size(), 1.0f);
  auto_mask::calc_vert_factors(
      depsgraph, object, automasking, node, verts.as_span(), vert_factors);

  Array<float3> tri_factors(tri_indices.size(), float3(0.0f));
  tested_tris.foreach_index(
      [&](const int64_t i, const int64_t pos) {
        const int3 tri = tri_vert_indices[pos];
        const float3 factors(vert_factors[tri[0]], vert_factors[tri[1]], vert_factors[tri[2]]);
        tri_factors[i] = factors;
      },
      exec_mode::grain_size(512));
  /* Update #brush_test for triangles that have been completely masked. */
  tested_tris.foreach_index([&](const int64_t i) {
    if (math::is_zero(tri_factors[i])) {
      brush_test[i].reset();
    }
  });
  return tri_factors;
}

static void apply_automask_factors(const float3 &tri_automask_factors,
                                   const float3 &tri_v0,
                                   const float3 &tri_v1,
                                   const float3 &tri_v2,
                                   const Span<float3> row_positions,
                                   const MutableSpan<float> factors)
{
  /* Compute the barycentric weights only for the first and last position in the row. Since the
   * factors for a row will be a linear function, we can just compute the ends and then interpolate
   * linearly. */
  float3 weights_start;
  float3 weights_end;
  interp_weights_tri_v3(weights_start, tri_v0, tri_v1, tri_v2, row_positions.first());
  interp_weights_tri_v3(weights_end, tri_v0, tri_v1, tri_v2, row_positions.last());
  const float start = math::dot(weights_start, tri_automask_factors);
  const float end = math::dot(weights_end, tri_automask_factors);
  const float delta = factors.size() > 1 ? (end - start) / (factors.size() - 1) : end;
  for (const int i : factors.index_range()) {
    factors[i] *= std::clamp(start + delta * i, 0.0f, 1.0f);
  }
}

template<typename Fn>
static void foreach_pixel_tri_row(const UDIMTilePixels &tile_data,
                                  Span<float3x3> pixel_to_position_mats,
                                  const int run_x,
                                  const int run_y,
                                  const int run_begin,
                                  const int run_end,
                                  Fn &&fn)
{
  int tri_row_offset = 0;
  for (int k = run_begin; k < run_end; k++) {
    const PackedPixelRow &tri_row = tile_data.pixel_rows[k];
    const int tri_row_size = int(tri_row.num_pixels);

    /* Use pixel to position mapping to compute 3D position. */
    const int tri_row_x = run_x + tri_row_offset;
    const int uv_prim_index = tri_row.uv_primitive_index;
    const float3x3 &pixel_to_position = pixel_to_position_mats[uv_prim_index];
    const float3 P_delta = pixel_to_position[0];
    const float3 P_start = P_delta * tri_row_x + pixel_to_position[1] * run_y +
                           pixel_to_position[2];

    fn(uv_prim_index, tri_row_offset, tri_row_size, tri_row_x, P_start, P_delta);
    tri_row_offset += tri_row_size;
  }
}

/**
 * Call \a fn for each run of pixels affected by the brush to process pixels,
 * with parallelization. This computes factors, pushes undo tiles and tags
 * modified pixels.
 */
template<typename Fn>
static void foreach_run(const PaintStepContext &ctx,
                        ImageData &image_data,
                        const bke::pbvh::MeshNode &node,
                        PixelNode &pixel_node,
                        Fn &&fn)
{
  const Brush &brush = ctx.brush;
  const SculptSession &ss = ctx.ss;
  const StrokeCache &cache = ctx.cache;
  const ImageData *mask_data = ctx.mask_data;
  const bool is_mask_inverted = ctx.is_mask_inverted;
  const MTex &mask_tex = BKE_brush_mask_texture_get(brush, PaintMode::Texture3D);
  const bool use_mask_texture = mask_tex.tex != nullptr;

  const eBrushFalloffShape falloff_shape = eBrushFalloffShape(brush.falloff_shape);
  const BrushBounds brush_bounds(
      falloff_shape, cache.location_symm, cache.radius, cache.view_normal_symm);
  BitVector<> brush_test = init_uv_primitives_brush_test(brush_bounds,
                                                         ctx.corner_verts,
                                                         ctx.corner_tris,
                                                         pixel_node.uv_primitives.tri_indices,
                                                         ctx.positions_eval);

  if (!ctx.select_poly.is_empty()) {
    BLI_assert(!ctx.corner_tri_faces.is_empty());
    apply_selection_filter(
        ctx.corner_tri_faces, pixel_node.uv_primitives.tri_indices, ctx.select_poly, brush_test);
  }

  Array<float3> tri_automask_factors;
  if (ctx.automasking) {
    /* This updates brush_test if a triangle is completely masked by auto masking. */
    tri_automask_factors = calc_tri_automask_factors(ctx.depsgraph,
                                                     ctx.object,
                                                     *ctx.automasking,
                                                     node,
                                                     ctx.corner_verts,
                                                     ctx.corner_tris,
                                                     pixel_node.uv_primitives.tri_indices,
                                                     brush_test);
  }

  bool pixels_updated = false;

  for (UDIMTilePixels &tile_data : pixel_node.tiles) {
    ImBuf *image_buffer = image_data.image_buffers.lookup_default(tile_data.tile_number, nullptr);
    if (image_buffer == nullptr) {
      continue;
    }

    BufferType mutable_buffer = image_data.data_buffers.lookup_default(tile_data.tile_number,
                                                                       BufferType{});
    if (std::holds_alternative<std::monostate>(mutable_buffer)) {
      BLI_assert_unreachable();
      continue;
    }

    const ImBuf *mask_image_buffer = mask_data ? mask_data->image_buffers.lookup_default(
                                                     tile_data.tile_number, nullptr) :
                                                 nullptr;
    const MaskBufferType mask_buffer = mask_image_buffer ?
                                           mask_data->mask_buffers.lookup_default(
                                               tile_data.tile_number, MaskBufferType{}) :
                                           MaskBufferType{};

    const TileColorspaceProcessor *processors = image_data.processors.lookup_ptr(
        tile_data.tile_number);

    const MutableSpan<uint32_t> undo_tile_pushed = image_data.undo_tile_pushed.lookup(
        tile_data.tile_number);
    StrokeTiles &stroke_tiles = image_data.stroke_tiles.lookup(tile_data.tile_number);

    const PaintTileData tile(tile_data, *image_buffer, mutable_buffer, *processors, stroke_tiles);

    threading::EnumerableThreadSpecific<PaintLocalData> all_factor_tls;

    /* Parallelize over contiguous runs containing one or more per-triangle pixel rows. */
    const int num_runs = tile_data.pixel_row_run_starts.size() - 1;
    threading::parallel_for(IndexRange(num_runs), 32, [&](const IndexRange task_range) {
      PaintLocalData &tls = all_factor_tls.local();
      for (const int run_i : task_range) {
        const int run_begin = tile_data.pixel_row_run_starts[run_i];
        const int run_end = tile_data.pixel_row_run_starts[run_i + 1];

        /* Compute run position and size. */
        const int run_x = int(tile_data.pixel_row_run_start_coords[run_i].x);
        const int run_y = int(tile_data.pixel_row_run_start_coords[run_i].y);
        int run_size = 0;
        for (int k = run_begin; k < run_end; k++) {
          run_size += int(tile_data.pixel_rows[k].num_pixels);
        }

        /* Resize temporary data to match run size. */
        tls.factors.resize(run_size);
        tls.pixel_positions.resize(run_size);
        tls.distances.resize(run_size);
        tls.opacities.resize(run_size);
        tls.texture_alpha_values.resize(run_size);
        const MutableSpan<float> factors = tls.factors;
        const MutableSpan<float3> positions = tls.pixel_positions;
        const MutableSpan<float> distances = tls.distances;
        const MutableSpan<float> texture_alpha_values = tls.texture_alpha_values;
        const MutableSpan<float> opacities = tls.opacities;

        /* Tracking for active subset of run with nonzero factors. */
        int run_active_begin = -1;
        int run_active_end = -1;
        int tri_skip_start = -1;

        /* For each triangle pixel row in the run. */
        foreach_pixel_tri_row(
            tile_data,
            pixel_node.uv_primitives.pixel_to_position,
            run_x,
            run_y,
            run_begin,
            run_end,
            [&](const int uv_prim_index,
                const int tri_row_offset,
                const int tri_row_size,
                const int tri_row_x,
                const float3 P_start,
                const float3 P_delta) {
              /* Quick bounds check. */
              if (brush_test[uv_prim_index] &&
                  brush_bounds.intersects_segment(P_start, P_start + P_delta * tri_row_size))
              {
                /* Compute brush factors per triangle. */
                const MutableSpan<float> tri_factors = factors.slice(tri_row_offset, tri_row_size);
                const MutableSpan<float3> tri_positions = positions.slice(tri_row_offset,
                                                                          tri_row_size);
                const MutableSpan<float> tri_distances = distances.slice(tri_row_offset,
                                                                         tri_row_size);
                const MutableSpan<float> tri_texture_alpha_values = texture_alpha_values.slice(
                    tri_row_offset, tri_row_size);

                tri_factors.fill(1.0f);
                calc_pixel_row_positions(
                    P_start, P_delta, tri_positions, IndexRange(tri_row_size));
                calc_brush_distances(ss, tri_positions, falloff_shape, tri_distances);
                filter_distances_with_radius(cache.radius, tri_distances, tri_factors);
                apply_hardness_to_distances(cache, tri_distances);
                calc_brush_strength_factors(cache, brush, tri_distances, tri_factors);
                if (use_mask_texture) {
                  calc_brush_texture_factors(PaintMode::Texture3D,
                                             ss,
                                             brush,
                                             tri_positions,
                                             tri_factors,
                                             tri_texture_alpha_values);
                  apply_texture_pressure_mask(
                      brush.mask_pressure, cache.pressure, tri_texture_alpha_values);
                  scale_factors(tri_factors, tri_texture_alpha_values);
                }
                scale_factors(tri_factors, cache.bstrength);

                MutableSpan<float> tri_opacities = opacities.slice(tri_row_offset, tri_row_size);
                tri_opacities.fill(1.0f);
                if (std::holds_alternative<Span<float4>>(mask_buffer)) {
                  calc_stencil_mask_factors<float4>(
                      std::get<Span<float4>>(mask_buffer),
                      is_mask_inverted,
                      int2(mask_image_buffer->x, mask_image_buffer->y),
                      int2(image_buffer->x, image_buffer->y),
                      tri_opacities,
                      tri_row_size,
                      tri_row_x,
                      run_y);
                }
                else if (std::holds_alternative<Span<uchar4>>(mask_buffer)) {
                  calc_stencil_mask_factors<uchar4>(
                      std::get<Span<uchar4>>(mask_buffer),
                      is_mask_inverted,
                      int2(mask_image_buffer->x, mask_image_buffer->y),
                      int2(image_buffer->x, image_buffer->y),
                      tri_opacities,
                      tri_row_size,
                      tri_row_x,
                      run_y);
                }
                if (ctx.automasking) {
                  const int3 &tri =
                      ctx.corner_tris[pixel_node.uv_primitives.tri_indices[uv_prim_index]];
                  const float3 &tri_v0 = ctx.positions_eval[ctx.corner_verts[tri[0]]];
                  const float3 &tri_v1 = ctx.positions_eval[ctx.corner_verts[tri[1]]];
                  const float3 &tri_v2 = ctx.positions_eval[ctx.corner_verts[tri[2]]];
                  apply_automask_factors(tri_automask_factors[uv_prim_index],
                                         tri_v0,
                                         tri_v1,
                                         tri_v2,
                                         tri_positions,
                                         tri_opacities);
                }

                for (const int i : tri_factors.index_range()) {
                  if (tri_opacities[i] == 0.0f) {
                    tri_factors[i] = 0.0f;
                  }
                }

                /* Track which subset of the run has non-zero factors. */
                int tri_active_begin = -1;
                int tri_active_end = -1;
                for (int i = 0; i < tri_row_size; i++) {
                  if (tri_factors[i] != 0.0f) {
                    if (tri_active_begin < 0) {
                      tri_active_begin = i;
                    }
                    tri_active_end = i;
                  }
                }

                if (tri_active_begin >= 0) {
                  if (run_active_begin < 0) {
                    run_active_begin = tri_row_offset + tri_active_begin;
                  }
                  else if (tri_skip_start >= 0) {
                    factors.slice(tri_skip_start, tri_row_offset - tri_skip_start).fill(0.0f);
                    tri_skip_start = -1;
                  }
                  run_active_end = tri_row_offset + tri_active_end;
                }
              }
              else {
                /* No intersection, skip this triangle row. */
                if (run_active_begin >= 0 && tri_skip_start < 0) {
                  tri_skip_start = tri_row_offset;
                }
              }
            });

        if (run_active_begin < 0) {
          continue;
        }

        /* Record modified spans. */
        const int run_active_size = run_active_end - run_active_begin + 1;
        const int run_active_x = run_x + run_active_begin;
        tls.modified_spans.append({.x = run_active_x, .y = run_y, .size = run_active_size});

        /* Push undo tiles before we edit the pixels. */
        push_undo_tiles(image_data,
                        tile_data.tile_number,
                        *image_buffer,
                        undo_tile_pushed,
                        stroke_tiles,
                        run_active_x,
                        run_active_x + run_active_size - 1,
                        run_y);

        fn(tile,
           PixelRun{
               run_active_x,
               run_y,
               run_active_size,
               factors.slice(run_active_begin, run_active_size),
               positions.slice(run_active_begin, run_active_size),
               opacities.slice(run_active_begin, run_active_size),
           },
           tls);
      }
    });

    /* Mark the seam tiles modified and update dirty bounds. */
    const MutableSpan<bool> seam_tile_modified = image_data.seam_tile_modified.lookup(
        tile_data.tile_number);
    const int seam_tiles_x = (image_buffer->x + SEAM_TILE_SIZE - 1) >> SEAM_TILE_BITS;
    const int seam_tiles_y = (image_buffer->y + SEAM_TILE_SIZE - 1) >> SEAM_TILE_BITS;
    Bounds<int2> dirty_bounds = negative_bounds();
    for (PaintLocalData &tls : all_factor_tls) {
      for (const PaintLocalData::ModifiedSpan span : tls.modified_spans) {
        mark_seam_tiles_modified(seam_tile_modified,
                                 seam_tiles_x,
                                 seam_tiles_y,
                                 span.x,
                                 span.x + span.size - 1,
                                 span.y);
        const int2 start(span.x, span.y);
        const int2 end = start + int2(span.size, 1);
        dirty_bounds = bounds::merge(dirty_bounds, Bounds<int2>(start, end));
      }
    }
    if (!dirty_bounds.is_empty()) {
      tile_data.mark_dirty(dirty_bounds);
    }

    if (tile_data.flags.dirty) {
      IMB_mark_dirty(image_buffer);
    }
    pixels_updated |= tile_data.flags.dirty;
  }

  pixel_node.flags.dirty |= pixels_updated;
}

template<typename Fn> static void foreach_non_zero_span(const Span<float> factors, Fn &&fn)
{
  int start = 0;
  while (start < factors.size()) {
    if (factors[start] == 0.0f) {
      start++;
      continue;
    }
    int end = start + 1;
    while (end < factors.size() && factors[end] != 0.0f) {
      end++;
    }
    fn(start, end - start);
    start = end;
  }
}

/** Write scene linear pixels to the image, converting them in place if needed. */
template<typename PixelT>
static void scene_linear_to_buffer(const TileColorspaceProcessor &processors,
                                   const MutableSpan<float4> scene_linear_pixels,
                                   const MutableSpan<PixelT> image_pixels)
{
  constexpr bool is_float = std::is_same_v<typename PixelT::base_type, float>;
  const int size = scene_linear_pixels.size();

  if constexpr (!is_float) {
    if (processors.is_srgb_byte) {
      const float (*matrix)[3] = blender::colorspace::scene_linear_is_rec709 ?
                                     nullptr :
                                     reinterpret_cast<const float (*)[3]>(
                                         blender::colorspace::scene_linear_to_rec709.ptr());
      linearrgb_to_srgb_uchar4_n(reinterpret_cast<uchar(*)[4]>(image_pixels.data()),
                                 reinterpret_cast<const float (*)[4]>(scene_linear_pixels.data()),
                                 size,
                                 matrix);
      return;
    }
  }

  if (!processors.is_noop) {
    processors.linear_to_buffer_processor.apply(
        reinterpret_cast<float *>(scene_linear_pixels.data()), size, 1, 4, false);
  }

  if constexpr (is_float) {
    image_pixels.copy_from(scene_linear_pixels);
  }
  else {
    for (const int i : IndexRange(size)) {
      rgba_float_to_uchar(image_pixels[i], scene_linear_pixels[i]);
    }
  }
}

template<typename PixelT, typename ColorsT>
static void paint_blend_stroke_pixels(const PaintBlendSettings &settings,
                                      const ColorsT colors,
                                      const PaintTileData &tile,
                                      const PixelRun &run,
                                      const bool limit_stroke_opacity,
                                      const MutableSpan<PixelT> image_pixels,
                                      Vector<float4> &paint_pixels)
{
  PRF_scope(ProfileCategory::Editor);
  BLI_assert(run.opacities.size() == run.size);

  StrokeTiles &stroke_tiles = tile.stroke_tiles;

  const bool is_mix = settings.blend_mode == IMB_BLEND_MIX;
  const bool blend_per_dab = !limit_stroke_opacity;
  const IMB_BlendMode blend_mode = settings.blend_mode;
  const bool lock_alpha = settings.lock_alpha;

  const int img_x_start = run.x;
  const int img_x_end = run.x + run.size - 1;
  const int img_y = run.y;

  const int tile_img_x_start = run.x % SCRATCH_TILE_SIZE;
  const int tile_img_y = run.y % SCRATCH_TILE_SIZE;

  int tile_x_offset = tile_img_x_start;
  int remaining_pixels = run.size;
  int run_offset = 0;

  int slice_size = math::min(remaining_pixels, SCRATCH_TILE_SIZE - tile_x_offset);
  for (const int scratch_tile_i :
       scratch_tiles_range(tile.image_buffer.x, img_x_start, img_x_end, img_y))
  {
    const int tile_start = tile_x_offset + tile_img_y * SCRATCH_TILE_SIZE;

    const IndexRange run_range(run_offset, slice_size);

    /* The stroke tile must have been created by #push_undo_tiles before. */
    BLI_assert(stroke_tiles.allocated[scratch_tile_i]);
    const Span<float4> orig_pixels =
        Span<float4>(stroke_tiles.orig_pixels[scratch_tile_i]).slice(tile_start, slice_size);
    const MutableSpan<float4> stroke_colors =
        MutableSpan<float4>(stroke_tiles.colors[scratch_tile_i]).slice(tile_start, slice_size);
    const Span<float> flows = run.factors.slice(run_range);
    const Span<float> opacities = run.opacities.slice(run_range);

    const MutableSpan<PixelT> range_pixels = image_pixels.slice(run_range);
    foreach_non_zero_span(flows, [&](const int start, const int span_size) {
      paint_pixels.resize(span_size);
      if (blend_per_dab) {
        for (const int i : IndexRange(span_size)) {
          const int index = start + i;
          const float4 current_color = orig_pixels[index] + stroke_colors[index];
          paint_pixels[i] = paint_blend_pixel(colors[run_range.start() + index],
                                              settings.brush_alpha,
                                              is_mix,
                                              blend_mode,
                                              lock_alpha,
                                              flows[index] * opacities[index],
                                              current_color);
          stroke_colors[index] = paint_pixels[i] - orig_pixels[index];
        }
      }
      else {
        for (const int i : IndexRange(span_size)) {
          const int index = start + i;
          /* Mix the dab into the stroke color. Its alpha approaches 1.0f. */
          const float4 dab_color = colors[run_range.start() + index] * flows[index];
          blend_color_mix_float(stroke_colors[index], stroke_colors[index], dab_color);

          /* The brush strength limits the opacity of the whole stroke. */
          paint_pixels[i] = paint_blend_pixel(stroke_colors[index],
                                              settings.brush_alpha,
                                              is_mix,
                                              blend_mode,
                                              lock_alpha,
                                              opacities[index],
                                              orig_pixels[index]);
        }
      }
      scene_linear_to_buffer<PixelT>(
          tile.processors, paint_pixels.as_mutable_span(), range_pixels.slice(start, span_size));
    });

    run_offset += slice_size;
    remaining_pixels -= slice_size;
    slice_size = math::min(remaining_pixels, SCRATCH_TILE_SIZE);
    tile_x_offset = 0;
  }
}

template<typename ColorsT>
static void paint_blend_stroke_pixels(const PaintBlendSettings &settings,
                                      const ColorsT colors,
                                      const PaintTileData &tile,
                                      const PixelRun &run,
                                      const bool limit_stroke_opacity,
                                      Vector<float4> &paint_pixels)
{
  const int img_index = run.y * tile.image_buffer.x + run.x;
  if (std::holds_alternative<MutableSpan<float4>>(tile.buffer)) {
    paint_blend_stroke_pixels<float4>(
        settings,
        colors,
        tile,
        run,
        limit_stroke_opacity,
        std::get<MutableSpan<float4>>(tile.buffer).slice(img_index, run.size),
        paint_pixels);
  }
  else {
    paint_blend_stroke_pixels<uchar4>(
        settings,
        colors,
        tile,
        run,
        limit_stroke_opacity,
        std::get<MutableSpan<uchar4>>(tile.buffer).slice(img_index, run.size),
        paint_pixels);
  }
}

static void calc_brush_texture_colors(const SculptSession &ss,
                                      const Brush &brush,
                                      const MTex &mtex,
                                      const float4 &brush_color,
                                      const Span<float3> positions,
                                      const Span<float> factors,
                                      const MutableSpan<float4> r_colors)
{
  PRF_scope(ProfileCategory::Editor);
  BLI_assert(positions.size() == r_colors.size());

  const int thread_id = BLI_task_parallel_thread_id(nullptr);
  for (const int i : positions.index_range()) {
    if (factors[i] == 0.0f) {
      r_colors[i] = float4(0.0f);
      continue;
    }
    /* NOTE: This is not a thread-safe call. */
    const TextureSampleResult result = apply_brush_texture(
        ss, brush, mtex, positions[i], thread_id);
    /* NOTE: Use the same logic as in vertex paint. The RGB channels are the brush
     * color multiplied by the texture color and pre-multiplied with the texture alpha channel. */
    r_colors[i] = float4(brush_color.xyz() * result.rgba.xyz() * result.rgba.w, result.rgba.w);
  }
}

static void do_paint_pixels_from_source_texture(const PaintStepContext &ctx,
                                                const PaintBlendSettings &blend_settings,
                                                const float4 &brush_color,
                                                const MTex &color_mtex,
                                                ImageData &image_data,
                                                bke::pbvh::MeshNode &node,
                                                PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);

  foreach_run(ctx,
              image_data,
              node,
              pixel_node,
              [&](const PaintTileData &tile, const PixelRun &run, PaintLocalData &tls) {
                tls.texture_colors.resize(run.size);
                calc_brush_texture_colors(ctx.ss,
                                          ctx.brush,
                                          color_mtex,
                                          brush_color,
                                          run.positions,
                                          run.factors,
                                          tls.texture_colors);
                paint_blend_stroke_pixels(blend_settings,
                                          TexturePaintColor{tls.texture_colors},
                                          tile,
                                          run,
                                          ctx.limit_stroke_opacity,
                                          tls.paint_blend_pixels);
              });
}

static void do_paint_pixels(const PaintStepContext &ctx,
                            const PaintBlendSettings &blend_settings,
                            const float4 &brush_color,
                            ImageData &image_data,
                            const bke::pbvh::MeshNode &node,
                            PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);

  foreach_run(ctx,
              image_data,
              node,
              pixel_node,
              [&](const PaintTileData &tile, const PixelRun &run, PaintLocalData &tls) {
                paint_blend_stroke_pixels(blend_settings,
                                          SinglePaintColor{brush_color},
                                          tile,
                                          run,
                                          ctx.limit_stroke_opacity,
                                          tls.paint_blend_pixels);
              });
}

/* -------------------------------------------------------------------- */
/** \name Smear brush helpers
 * \{ */

/** Ensure every image tile has scratch tiles, cleared from the previous brush step. */
static void prepare_scratch_tiles(ImageData &image_data)
{
  for (const auto item : image_data.image_buffers.items()) {
    const ImBuf *image_buffer = item.value;
    if (image_buffer == nullptr) {
      continue;
    }
    SmearScratchTiles &scratch = image_data.scratch_tiles.lookup_or_add_cb(item.key, [&]() {
      const int64_t tiles_x = (image_buffer->x + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;
      const int64_t tiles_y = (image_buffer->y + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;
      return SmearScratchTiles(tiles_x * tiles_y);
    });

    /* Only tiles modified by the previous step can have non-zero factors. */
    for (const int i : scratch.modified.index_range()) {
      if (scratch.modified[i]) {
        scratch.factors[i].fill(0.0f);
        scratch.modified[i] = false;
      }
    }
  }
}

static void calc_pixel_factors(const PaintStepContext &ctx,
                               ImageData &image_data,
                               const bke::pbvh::MeshNode &node,
                               PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);

#ifdef DEBUG_PIXEL_NODES
  float4 debug_color;
  uint hash = BLI_hash_int(POINTER_AS_UINT(&node));

  debug_color[0] = float(hash & 255) / 255.0f;
  debug_color[1] = float((hash >> 8) & 255) / 255.0f;
  debug_color[2] = float((hash >> 16) & 255) / 255.0f;
  debug_color[3] = 1.0f;
#endif

  foreach_run(
      ctx,
      image_data,
      node,
      pixel_node,
      [&](const PaintTileData &tile, const PixelRun &run, PaintLocalData & /*tls*/) {
        PRF_scope_with_name("calc_pixel_factors_run", ProfileCategory::Editor);
        const int img_x_start = run.x;
        const int img_x_end = run.x + run.size - 1;
        const int img_y = run.y;

        SmearScratchTiles &scratch = image_data.scratch_tiles.lookup(tile.pixels.tile_number);

        activate_scratch_tiles(
            image_data, scratch, tile.image_buffer.x, img_x_start, img_x_end, img_y);

        /* Write to the allocated tile buffer */
        const int tile_img_x_start = run.x % SCRATCH_TILE_SIZE;
        const int tile_img_y = run.y % SCRATCH_TILE_SIZE;

        int tile_x_offset = tile_img_x_start;
        int remaining_pixels = run.size;
        int run_offset = 0;

        int slice_size = math::min(remaining_pixels, SCRATCH_TILE_SIZE - tile_x_offset);
        for (const int scratch_tile_i :
             scratch_tiles_range(tile.image_buffer.x, img_x_start, img_x_end, img_y))
        {
          const int tile_start = tile_x_offset + tile_img_y * SCRATCH_TILE_SIZE;

          const Span<float> factor_src = run.factors.slice(run_offset, slice_size);
          const MutableSpan<float> factor_dst =
              scratch.factors[scratch_tile_i].as_mutable_span().slice(tile_start, slice_size);
          array_utils::copy(factor_src, factor_dst);

          const Span<float3> position_src = run.positions.slice(run_offset, slice_size);
          const MutableSpan<float3> position_dst =
              scratch.positions[scratch_tile_i].as_mutable_span().slice(tile_start, slice_size);
          array_utils::copy(position_src, position_dst);

          run_offset += slice_size;
          remaining_pixels -= slice_size;
          slice_size = math::min(remaining_pixels, SCRATCH_TILE_SIZE);
          tile_x_offset = 0;
        }
      });
}

static std::unique_ptr<SearchData> build_node_search_data(const ImageData &image_data,
                                                          const PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);
  struct RunRef {
    const UDIMTilePixels *tile_data;
    int tile_width;
    int run_i;
  };

  /* Pixels only covered by border extension triangles aren't sampled, since their colors are only
   * extrapolated from the original ones. Count the rest per run to fill them in parallel. */
  Vector<RunRef> run_refs;
  Vector<int> offset_data;
  for (const UDIMTilePixels &tile_data : pixel_node.tiles) {
    const ImBuf *image_buffer = image_data.image_buffers.lookup_default(tile_data.tile_number,
                                                                        nullptr);
    if (image_buffer == nullptr) {
      continue;
    }
    const int num_runs = tile_data.pixel_row_run_starts.size() - 1;
    for (const int run_i : IndexRange(num_runs)) {
      const int run_begin = tile_data.pixel_row_run_starts[run_i];
      const int run_end = tile_data.pixel_row_run_starts[run_i + 1];

      int run_size = 0;
      for (int k = run_begin; k < run_end; k++) {
        const PackedPixelRow &tri_row = tile_data.pixel_rows[k];
        if (pixel_node.uv_primitives.original_tris[tri_row.uv_primitive_index]) {
          run_size += int(tri_row.num_pixels);
        }
      }
      run_refs.append({&tile_data, image_buffer->x, run_i});
      offset_data.append(run_size);
    }
  }
  BLI_assert(run_refs.size() == offset_data.size());
  offset_data.append(0);
  const OffsetIndices offsets = offset_indices::accumulate_counts_to_offsets(offset_data);

  Array<float3, 0> positions(offsets.total_size());
  Array<PixelSource, 0> sources(offsets.total_size());
  threading::parallel_for(run_refs.index_range(), 256, [&](const IndexRange range) {
    for (const int run_ref_i : range) {
      const RunRef &run_ref = run_refs[run_ref_i];

      const UDIMTilePixels &tile_data = *run_ref.tile_data;
      const int run_i = run_ref.run_i;

      const int run_begin = tile_data.pixel_row_run_starts[run_i];
      const int run_end = tile_data.pixel_row_run_starts[run_i + 1];

      const int run_x = int(tile_data.pixel_row_run_start_coords[run_i].x);
      const int run_y = int(tile_data.pixel_row_run_start_coords[run_i].y);

      int dst = offsets[run_ref_i].start();
      foreach_pixel_tri_row(tile_data,
                            pixel_node.uv_primitives.pixel_to_position,
                            run_x,
                            run_y,
                            run_begin,
                            run_end,
                            [&](const int uv_prim_index,
                                const int /* tri_row_offset */,
                                const int tri_row_size,
                                const int tri_row_x,
                                const float3 P_start,
                                const float3 P_delta) {
                              if (pixel_node.uv_primitives.original_tris[uv_prim_index]) {
                                const int img_start = run_y * run_ref.tile_width + tri_row_x;
                                for (const int pixel_i : IndexRange(tri_row_size)) {
                                  positions[dst] = P_start + P_delta * pixel_i;
                                  sources[dst] = {tile_data.tile_number, img_start + pixel_i};
                                  dst++;
                                }
                              }
                            });
    }
  });
  return std::make_unique<SearchData>(std::move(positions), std::move(sources));
}

static IndexMask calculate_search_nodes(const ImageData &image_data,
                                        bke::pbvh::Tree &pbvh,
                                        MutableSpan<PixelNode> pixel_nodes,
                                        IndexMaskMemory &memory,
                                        const BrushBounds &brush_bounds)
{
  const IndexMask search_nodes = bke::pbvh::search_nodes(
      pbvh, memory, [&](const bke::pbvh::Node &node) {
        return brush_bounds.intersects_bounds(node.bounds());
      });
  const IndexMask nodes_to_build = IndexMask::from_predicate(
      search_nodes, memory, [&](const int i) { return !pixel_nodes[i].search_data; });
  nodes_to_build.foreach_index(
      [&](const int i) {
        pixel_nodes[i].search_data = build_node_search_data(image_data, pixel_nodes[i]);
      },
      exec_mode::grain_size(1));
  return search_nodes;
}

static ushort2 scratch_tile_index_to_xy(const int scratch_tile_index, const int img_width)
{
  const int scratch_tile_width = (img_width + SCRATCH_TILE_SIZE - 1) >> SCRATCH_TILE_BITS;
  return ushort2(scratch_tile_index % scratch_tile_width, scratch_tile_index / scratch_tile_width);
}

static float distance_sq_to_bounds(const float3 &position, const Bounds<float3> &bounds)
{
  return math::distance_squared(position, math::clamp(position, bounds.min, bounds.max));
}

static void find_nearest_colors(ImageData &image_data,
                                float3 delta,
                                const Span<PixelNode> pixel_nodes,
                                const IndexMask &search_nodes,
                                const image::TileNumber tile_number)
{
  PRF_scope(ProfileCategory::Editor);

  ImBuf *image_buffer = image_data.image_buffers.lookup_default(tile_number, nullptr);
  if (image_buffer == nullptr) {
    return;
  }
  const int img_width = image_buffer->x;

  BufferType mutable_buffer = image_data.data_buffers.lookup_default(tile_number, BufferType{});
  if (std::holds_alternative<std::monostate>(mutable_buffer)) {
    BLI_assert_unreachable();
    return;
  }

  SmearScratchTiles &scratch = image_data.scratch_tiles.lookup(tile_number);

  const float delta_sq = math::length_squared(delta);
  const float delta_length = math::sqrt(delta_sq);

  IndexMaskMemory memory;
  const IndexMask modified_tiles = IndexMask::from_predicate(
      scratch.modified.index_range(), memory, [&](const int scratch_tile_i) {
        return scratch.modified[scratch_tile_i];
      });

  modified_tiles.foreach_index(
      [&](const int scratch_tile_i) {
        PRF_scope_with_name("find_nearest_color_tile", ProfileCategory::Editor);
        const ushort2 scratch_tile_pos = scratch_tile_index_to_xy(scratch_tile_i, image_buffer->x);
        const int2 img_start = int2(scratch_tile_pos) * SCRATCH_TILE_SIZE;

        MutableSpan<float4> scratch_tile_colors = scratch.colors[scratch_tile_i];
        Span<float> scratch_tile_factors = scratch.factors[scratch_tile_i];
        Span<float3> scratch_tile_positions = scratch.positions[scratch_tile_i];

        IndexMaskMemory tile_memory;
        const IndexMask pixels_to_fill = IndexMask::from_predicate(
            scratch_tile_factors.index_range(), tile_memory, [&](const int tile_pixel_i) {
              return scratch_tile_factors[tile_pixel_i] != 0.0f;
            });

        if (pixels_to_fill.is_empty()) {
          return;
        }

        /* Only the nodes close enough to this tile's sample positions can contain a pixel closer
         * than a sampling pixel's own position. */
        Bounds<float3> sample_bounds(scratch_tile_positions[pixels_to_fill.first()] + delta);
        pixels_to_fill.foreach_index([&](const int tile_pixel_i) {
          math::min_max(
              scratch_tile_positions[tile_pixel_i] + delta, sample_bounds.min, sample_bounds.max);
        });
        sample_bounds.pad(delta_length);

        Vector<const SearchData *, 16> nearby_data;
        search_nodes.foreach_index([&](const int node_i) {
          const SearchData &search_data = *pixel_nodes[node_i].search_data;
          if (!search_data.tree.is_empty() && search_data.bounds.intersects(sample_bounds)) {
            nearby_data.append(&search_data);
          }
        });

        pixels_to_fill.foreach_index(
            [&](const int tile_pixel_i) {
              const float3 sample_position = scratch_tile_positions[tile_pixel_i] + delta;

              /* Search the closest nodes first so the others are more likely to be skipped. */
              Vector<std::pair<float, const SearchData *>, 16> candidates;
              for (const SearchData *search_data : nearby_data) {
                const float distance_sq = distance_sq_to_bounds(sample_position,
                                                                search_data->bounds);
                if (distance_sq < delta_sq) {
                  candidates.append({distance_sq, search_data});
                }
              }
              std::ranges::sort(candidates,
                                [](const auto &a, const auto &b) { return a.first < b.first; });

              const SearchData *nearest_data = nullptr;
              int nearest_index = -1;
              float nearest_distance_sq = delta_sq;
              for (const auto &[bounds_distance_sq, search_data] : candidates) {
                if (bounds_distance_sq >= nearest_distance_sq) {
                  break;
                }
                float point_distance_sq;
                const int index = search_data->tree.find_nearest(
                    sample_position, delta_sq, &point_distance_sq);
                if (index != -1 && point_distance_sq < nearest_distance_sq) {
                  nearest_data = search_data;
                  nearest_index = index;
                  nearest_distance_sq = point_distance_sq;
                }
              }
              if (nearest_data) {
                const PixelSource &source = nearest_data->sources[nearest_index];
                scratch_tile_colors[tile_pixel_i] = scene_linear_pixel_get(image_data.processors,
                                                                           image_data.data_buffers,
                                                                           source.tile_number,
                                                                           source.img_index);
                return;
              }

              /* Fallback to the current pixel if nothing else can be found */
              const int scratch_tile_x = tile_pixel_i % SCRATCH_TILE_SIZE;
              const int scratch_tile_y = tile_pixel_i / SCRATCH_TILE_SIZE;

              const int img_i = (img_start.y + scratch_tile_y) * img_width + img_start.x +
                                scratch_tile_x;

              scratch_tile_colors[tile_pixel_i] = scene_linear_pixel_get(
                  image_data.processors, image_data.data_buffers, tile_number, img_i);
            },
            exec_mode::grain_size(128));
      },
      exec_mode::grain_size(1));
}

static void do_apply_tile(const PaintBlendSettings &blend_settings,
                          ImageData &image_data,
                          const image::TileNumber tile_number)
{
  PRF_scope(ProfileCategory::Editor);
  ImBuf *image_buffer = image_data.image_buffers.lookup_default(tile_number, nullptr);
  if (image_buffer == nullptr) {
    return;
  }
  const int img_width = image_buffer->x;

  BufferType mutable_buffer = image_data.data_buffers.lookup_default(tile_number, BufferType{});
  if (std::holds_alternative<std::monostate>(mutable_buffer)) {
    BLI_assert_unreachable();
    return;
  }

  const TileColorspaceProcessor *processors = image_data.processors.lookup_ptr(tile_number);

  const SmearScratchTiles &scratch = image_data.scratch_tiles.lookup(tile_number);

  IndexMaskMemory memory;
  const IndexMask modified_tiles = IndexMask::from_predicate(
      scratch.modified.index_range(), memory, [&](const int scratch_tile_i) {
        return scratch.modified[scratch_tile_i];
      });

  threading::EnumerableThreadSpecific<Vector<float4>> all_paint_pixels;
  modified_tiles.foreach_index(
      [&](const int scratch_tile_i) {
        PRF_scope_with_name("do_apply_tile_blend", ProfileCategory::Editor);
        Vector<float4> &paint_pixels = all_paint_pixels.local();

        const ushort2 scratch_tile_pos = scratch_tile_index_to_xy(scratch_tile_i, image_buffer->x);
        const int2 img_start = int2(scratch_tile_pos) * SCRATCH_TILE_SIZE;

        const Span<float4> scratch_tile_colors = scratch.colors[scratch_tile_i];
        const Span<float> scratch_tile_factors = scratch.factors[scratch_tile_i];

        for (const int scratch_tile_y : IndexRange(SCRATCH_TILE_SIZE)) {
          const int row_start = scratch_tile_y * SCRATCH_TILE_SIZE;
          const int img_y = img_start.y + scratch_tile_y;

          /* Pixels past the image edge always have a zero factor, so aren't part of any span. */
          foreach_non_zero_span(scratch_tile_factors.slice(row_start, SCRATCH_TILE_SIZE),
                                [&](const int scratch_tile_x, const int size) {
                                  const int span_start = row_start + scratch_tile_x;
                                  paint_blend_pixels(
                                      blend_settings,
                                      ArrayPaintColor{scratch_tile_colors.slice(span_start, size)},
                                      scratch_tile_factors.slice(span_start, size),
                                      mutable_buffer,
                                      img_y * img_width + img_start.x + scratch_tile_x,
                                      img_y,
                                      *processors,
                                      paint_pixels);
                                });
        }
      },
      exec_mode::grain_size(1));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Fix non-manifold edge bleeding.
 * \{ */

static Vector<image::TileNumber> collect_dirty_tiles(MutableSpan<PixelNode> nodes,
                                                     const IndexMask &node_mask)
{
  Vector<image::TileNumber> dirty_tiles;
  node_mask.foreach_index(
      [&](const int i) { bke::pbvh::pixels::collect_dirty_tiles(nodes[i], dirty_tiles); });
  return dirty_tiles;
}
static void fix_non_manifold_seam_bleeding(bke::pbvh::Tree &pbvh,
                                           ImageData &image_data,
                                           Span<TileNumber> tile_numbers_to_fix)
{
  PRF_scope(ProfileCategory::Editor);
  for (image::TileNumber tile_number : tile_numbers_to_fix) {
    ImBuf *image_buffer = image_data.image_buffers.lookup_default(tile_number, nullptr);
    if (image_buffer == nullptr) {
      continue;
    }
    const MutableSpan<uint32_t> undo_tile_pushed = image_data.undo_tile_pushed.lookup(tile_number);
    StrokeTiles &stroke_tiles = image_data.stroke_tiles.lookup(tile_number);
    const MutableSpan<bool> seam_tile_modified = image_data.seam_tile_modified.lookup(tile_number);

    bke::pbvh::pixels::copy_pixels(pbvh,
                                   image_data.image_buffers,
                                   tile_number,
                                   seam_tile_modified,
                                   [&](const int x_start, const int x_end, const int y) {
                                     push_undo_tiles(image_data,
                                                     tile_number,
                                                     *image_buffer,
                                                     undo_tile_pushed,
                                                     stroke_tiles,
                                                     x_start,
                                                     x_end,
                                                     y);
                                   });

    seam_tile_modified.fill(0);
  }
}

/** \} */

static void finish_paint_step(Object &ob,
                              ImageData &image_data,
                              MutableSpan<bke::pbvh::MeshNode> nodes,
                              MutableSpan<PixelNode> pixel_nodes,
                              const IndexMask &node_mask)
{
  fix_non_manifold_seam_bleeding(
      *bke::object::pbvh_get(ob), image_data, collect_dirty_tiles(pixel_nodes, node_mask));

  node_mask.foreach_index([&](const int i) {
    bke::pbvh::pixels::mark_image_dirty(nodes[i], pixel_nodes[i], image_data.image_buffers);
  });
}

static void paint_source_texture_color(const Depsgraph &depsgraph,
                                       const ImagePaintSettings &paint_settings,
                                       const Brush &brush,
                                       Object &ob,
                                       ImageData &image_data,
                                       ImageData *mask_data,
                                       const float4 &brush_color,
                                       const MTex &color_mtex,
                                       const bool limit_stroke_opacity,
                                       const IndexMask &node_mask)
{
  PRF_scope(ProfileCategory::Editor);

  bke::pbvh::Tree &pbvh = *bke::object::pbvh_get(ob);
  MutableSpan<bke::pbvh::MeshNode> nodes = pbvh.nodes<bke::pbvh::MeshNode>();
  PixelData &pixel_data = *pbvh.pixels_;
  MutableSpan<PixelNode> pixel_nodes = pixel_data.nodes;

  const PaintBlendSettings blend_settings(brush);

  node_mask.foreach_index(
      [&](const int i) { fetch_image_buffers(image_data, mask_data, nodes[i], pixel_nodes[i]); });

  const PaintStepContext ctx(
      depsgraph, paint_settings, brush, ob, mask_data, limit_stroke_opacity);

  node_mask.foreach_index(
      [&](const int i) {
        do_paint_pixels_from_source_texture(
            ctx, blend_settings, brush_color, color_mtex, image_data, nodes[i], pixel_nodes[i]);
      },
      exec_mode::grain_size(1));

  finish_paint_step(ob, image_data, nodes, pixel_nodes, node_mask);
}

static void paint_constant_color(const Depsgraph &depsgraph,
                                 const ImagePaintSettings &paint_settings,
                                 const Brush &brush,
                                 Object &ob,
                                 ImageData &image_data,
                                 ImageData *mask_data,
                                 const float4 &brush_color,
                                 const bool limit_stroke_opacity,
                                 const IndexMask &node_mask)
{
  PRF_scope(ProfileCategory::Editor);

  bke::pbvh::Tree &pbvh = *bke::object::pbvh_get(ob);
  MutableSpan<bke::pbvh::MeshNode> nodes = pbvh.nodes<bke::pbvh::MeshNode>();
  PixelData &pixel_data = *pbvh.pixels_;
  MutableSpan<PixelNode> pixel_nodes = pixel_data.nodes;

  const PaintBlendSettings blend_settings(brush);

  node_mask.foreach_index(
      [&](const int i) { fetch_image_buffers(image_data, mask_data, nodes[i], pixel_nodes[i]); });

  const PaintStepContext ctx(
      depsgraph, paint_settings, brush, ob, mask_data, limit_stroke_opacity);

  node_mask.foreach_index(
      [&](const int i) {
        do_paint_pixels(ctx, blend_settings, brush_color, image_data, nodes[i], pixel_nodes[i]);
      },
      exec_mode::grain_size(1));

  finish_paint_step(ob, image_data, nodes, pixel_nodes, node_mask);
}

/* -------------------------------------------------------------------- */
/** \name Clone brush helpers
 * \{ */

float4 SourceTexture::sample(const float2 &uv) const
{
  const float2 source_position = texture_bounds_.min +
                                 uv * (texture_bounds_.max - texture_bounds_.min);
  const int2 src = int2(math::floor(source_position));
  const float2 frac = source_position - float2(src);
  const auto texel = [&](const int x, const int y) -> float4 {
    if (x < 0 || y < 0 || x >= size_.x || y >= size_.y) {
      return float4(0.0f);
    }
    return colors_[y * size_.x + x];
  };
  const float4 a = math::interpolate(texel(src.x, src.y), texel(src.x + 1, src.y), frac.x);
  const float4 b = math::interpolate(texel(src.x, src.y + 1), texel(src.x + 1, src.y + 1), frac.x);
  return math::interpolate(a, b, frac.y);
}

/**
 * Sample the canvas image at a UV coordinate with the interpolation it is displayed with.
 * \return Premultiplied scene linear color, or nothing when there is no image buffer at the UV.
 */
static float4 sample_canvas_image(const ImageData &image_data, const float2 &uv)
{
  TileNumber tile_number = 1001;
  float2 tile_uv = uv;
  if (image_data.image->source == IMA_SRC_TILED) {
    tile_number = BKE_image_tile_from_uv(image_data.image, uv, tile_uv, nullptr);
    if (tile_number == 0) {
      return float4(0.0f);
    }
  }

  ImBuf *const *image_buffer = image_data.image_buffers.lookup_ptr(tile_number);
  const TileColorspaceProcessor *processor = image_data.processors.lookup_ptr(tile_number);
  if (image_buffer == nullptr || *image_buffer == nullptr || processor == nullptr) {
    return float4(0.0f);
  }
  const ImBuf *ibuf = *image_buffer;

  const bool use_nearest = image_data.interp == IMAGEPAINT_INTERP_CLOSEST;
  float u = tile_uv.x * ibuf->x;
  float v = tile_uv.y * ibuf->y;
  if (!use_nearest) {
    u -= 0.5f;
    v -= 0.5f;
  }

  if (ibuf->float_data()) {
    float4 color = use_nearest ? imbuf::interpolate_nearest_wrap_fl(ibuf, u, v) :
                                 imbuf::interpolate_bilinear_wrap_fl(ibuf, u, v);
    if (!processor->is_noop) {
      processor->buffer_to_linear_processor.apply_v4(color);
    }
    return color;
  }

  const uchar4 rgba = use_nearest ? imbuf::interpolate_nearest_wrap_byte(ibuf, u, v) :
                                    imbuf::interpolate_bilinear_wrap_byte(ibuf, u, v);
  float4 color;
  if (processor->is_srgb_byte) {
    srgb_to_linearrgb_uchar4(color, rgba);
    IMB_colormanagement_rec709_to_scene_linear(color, color);
  }
  else {
    rgba_uchar_to_float(color, rgba);
    processor->buffer_to_linear_processor.apply_v4(color);
  }
  /* Byte buffers store straight alpha. */
  return float4(color.xyz() * color.w, color.w);
}

/**
 * Sample the canvas image as seen from the view into a temporary texture, by ray casting the
 * evaluated mesh below every region pixel within the bounds.
 */
static std::optional<SourceTexture> sample_clone_source_texture(
    const Depsgraph &depsgraph,
    Object &ob,
    const ImageData &image_data,
    const Bounds<float2> &source_bounds)
{
  PRF_scope(ProfileCategory::Editor);

  const Bounds<int2> region_bounds = Bounds<int2>(int2(math::floor(source_bounds.min) - 1),
                                                  int2(math::ceil(source_bounds.max) + 1));

  const ViewContext &vc = *ob.runtime->sculpt_session->cache->vc;
  const ARegion &region = *vc.region;

  const int2 min = math::max(region_bounds.min, int2(0));
  const int2 max = math::min(region_bounds.max, int2(region.winx, region.winy) - 1);
  if (min.x > max.x || min.y > max.y) {
    return std::nullopt;
  }
  const int2 offset = min;
  const int2 size = max - min + 1;

  const Object &ob_eval = *DEG_get_evaluated(&depsgraph, &ob);
  const Mesh *mesh_eval = BKE_object_get_evaluated_mesh(&ob_eval);
  if (mesh_eval == nullptr || mesh_eval->faces_num == 0) {
    return std::nullopt;
  }
  const StringRef active_uv_name = mesh_eval->active_uv_map_name();
  const bke::AttributeAccessor attributes = mesh_eval->attributes();
  const VArraySpan uv_map = *attributes.lookup<float2>(active_uv_name, bke::AttrDomain::Corner);
  if (uv_map.is_empty()) {
    return std::nullopt;
  }
  const Span<int3> corner_tris = mesh_eval->corner_tris();
  const bke::bvh::Tree &bvh = mesh_eval->bvh_tris();
  const float4x4 &world_to_object = ob_eval.world_to_object();

  Array<float4, 0> colors(int64_t(size.x) * int64_t(size.y));
  threading::parallel_for(IndexRange(size.y), 1, [&](const IndexRange rows) {
    for (const int y : rows) {
      threading::parallel_for(IndexRange(size.x), 256, [&](const IndexRange columns) {
        for (const int x : columns) {
          const float2 position(offset + int2(x, y));
          const int index = y * size.x + x;
          float3 start;
          float3 end;
          if (!ED_view3d_win_to_segment_clipped(
                  vc.depsgraph, vc.region, vc.v3d, position, start, end, true))
          {
            colors[index] = float4(0.0f);
            continue;
          }
          start = math::transform_point(world_to_object, start);
          end = math::transform_point(world_to_object, end);

          const std::optional<bke::bvh::RayHit> hit = bvh.ray_intersect(
              bke::bvh::Ray(start, end - start, 1.0f));
          if (!hit) {
            colors[index] = float4(0.0f);
            continue;
          }
          const float2 uv = bke::mesh_surface_sample::sample_corner_attribute_with_bary_coords(
              hit->bary_coord, corner_tris[hit->index], uv_map);
          const float4 color = sample_canvas_image(image_data, uv);
          colors[index] = color;
        }
      });
    }
  });

  const Bounds<float2> uv_bounds(source_bounds.min - float2(offset),
                                 source_bounds.max - float2(offset));
  return SourceTexture(uv_bounds, size, std::move(colors));
}

static std::optional<float2> project_to_region(const ARegion &region,
                                               const float4x4 &projection_mat,
                                               const float3 &position)
{
  float2 region_coord;
  if (ED_view3d_project_float_ex(&region,
                                 const_cast<float (*)[4]>(projection_mat.ptr()),
                                 true,
                                 position,
                                 region_coord,
                                 eV3DProjTest(V3D_PROJ_RET_CLIP_NEAR | V3D_PROJ_RET_CLIP_ZERO)) ==
      V3D_PROJ_RET_OK)
  {
    return region_coord;
  }
  return std::nullopt;
}

/**
 * Projection of positions painted by the current symmetry pass to where the original,
 * non-symmetrical stroke is in region space. Symmetrical passes paint a mirrored copy of the
 * original stroke, so they sample the clone source where the original stroke does.
 */
static float4x4 calc_clone_source_projection(const StrokeCache &cache)
{
  const ePaintSymmetryFlags symm = cache.mirror_symmetry_pass;
  const float3 mirror_sign((symm & PAINT_SYMM_X) ? -1.0f : 1.0f,
                           (symm & PAINT_SYMM_Y) ? -1.0f : 1.0f,
                           (symm & PAINT_SYMM_Z) ? -1.0f : 1.0f);
  /* Inverse of #cache_calc_brushdata_symm and the tiling offset. */
  const float4x4 pass_to_original = math::from_scale<float4x4>(mirror_sign) *
                                    cache.symm_rot_mat_inv *
                                    math::from_location<float4x4>(-float3(cache.plane_offset));
  return cache.projection_mat * pass_to_original;
}

/**
 * Region space bounds of every pixel the brush step can paint, mapped back to the original
 * stroke: the square around the projected brush center with the brush radius in pixels. Returns
 * nothing when the center is behind the view.
 */
static std::optional<Bounds<float2>> calc_clone_target_bounds(const StrokeCache &cache,
                                                              const Object &ob)
{
  const std::optional<float2> center = project_to_region(
      *cache.vc->region, cache.projection_mat, cache.location);
  if (!center) {
    return std::nullopt;
  }

  /* Inverse of #paint_calc_object_space_radius. The brush radius is constant in object space
   * during the stroke, so its size in pixels depends on the depth of the location. */
  const float3 center_world = math::transform_point(ob.object_to_world(), cache.location);
  const float scale = math::abs(mat4_to_scale(ob.object_to_world().ptr()));
  const float pixel_size = ED_view3d_pixel_size_no_ui_scale(cache.vc->rv3d, center_world);
  const float pixel_radius = cache.radius * (scale == 0.0f ? 1.0f : scale) / pixel_size;
  return Bounds<float2>(*center - pixel_radius, *center + pixel_radius);
}

/**
 * Convert the region coordinate to the texture UV coordinate.
 *
 * Assumes that both the \a region_position and \a target_bounds describes the original
 * (non-symmetric) locations.
 */
static float2 region_to_uv(const float2 &region_position, const Bounds<float2> &target_bounds)
{
  return (region_position - target_bounds.min) / (target_bounds.max - target_bounds.min);
}

static void do_paint_pixels_from_clone_source(const PaintStepContext &ctx,
                                              const PaintBlendSettings &blend_settings,
                                              const SourceTexture &source,
                                              const float4x4 &source_projection_mat,
                                              const Bounds<float2> &target_bounds,
                                              ImageData &image_data,
                                              bke::pbvh::MeshNode &node,
                                              PixelNode &pixel_node)
{
  PRF_scope(ProfileCategory::Editor);

  const ARegion &region = *ctx.cache.vc->region;

  foreach_run(ctx,
              image_data,
              node,
              pixel_node,
              [&](const PaintTileData &tile, const PixelRun &run, PaintLocalData &tls) {
                tls.texture_colors.resize(run.size, float4(0.0f));
                for (const int i : IndexRange(run.size)) {
                  if (run.factors[i] == 0.0f) {
                    continue;
                  }
                  if (const std::optional<float2> target = project_to_region(
                          region, source_projection_mat, run.positions[i]))
                  {
                    tls.texture_colors[i] = source.sample(region_to_uv(*target, target_bounds));
                  }
                }
                paint_blend_pixels(blend_settings,
                                   TexturePaintColor{tls.texture_colors},
                                   run.factors,
                                   tile.buffer,
                                   run.y * tile.image_buffer.x + run.x,
                                   run.y,
                                   tile.processors,
                                   tls.paint_blend_pixels);
              });
}

/** \} */

static float4 brush_paint_color_get(const Paint &paint,
                                    const Brush &brush,
                                    const StrokeCache &cache)
{
  const float3 color = cache.toggle_settings.invert ?
                           BKE_brush_secondary_color_get(&paint, &brush) :
                           BKE_brush_color_get(&paint, &brush);
  const std::optional<BrushColorJitterSettings> color_jitter_settings =
      BKE_brush_color_jitter_get_settings(&paint, &brush);
  if (!color_jitter_settings) {
    return float4(color, 1.0f);
  }
  return float4(BKE_paint_randomize_color(*color_jitter_settings,
                                          *cache.initial_hsv_jitter,
                                          cache.stroke_distance,
                                          cache.pressure,
                                          color),
                1.0f);
}

void do_3d_image_paint_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint_settings,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             const bool limit_stroke_opacity,
                             ImageData *mask_data,
                             const IndexMask &node_mask)
{
  const float4 brush_color = brush_paint_color_get(
      paint_settings.paint, brush, *ob.runtime->sculpt_session->cache);
  const MTex &color_mtex = BKE_brush_color_texture_get(brush, PaintMode::Texture3D);
  if (color_mtex.tex) {
    paint_source_texture_color(depsgraph,
                               paint_settings,
                               brush,
                               ob,
                               image_data,
                               mask_data,
                               brush_color,
                               color_mtex,
                               limit_stroke_opacity,
                               node_mask);
  }
  else {
    paint_constant_color(depsgraph,
                         paint_settings,
                         brush,
                         ob,
                         image_data,
                         mask_data,
                         brush_color,
                         limit_stroke_opacity,
                         node_mask);
  }
}

void do_3d_image_mask_brush(const Depsgraph &depsgraph,
                            const ImagePaintSettings &paint_settings,
                            const Brush &brush,
                            Object &ob,
                            ImageData &mask_image,
                            const bool limit_stroke_opacity,
                            const IndexMask &node_mask)
{
  const bool is_inverted = ob.runtime->sculpt_session->cache->toggle_settings.invert;
  const float4 brush_color(is_inverted ? float3(1.0f - brush.weight) : float3(brush.weight), 1.0f);
  paint_constant_color(depsgraph,
                       paint_settings,
                       brush,
                       ob,
                       mask_image,
                       nullptr,
                       brush_color,
                       limit_stroke_opacity,
                       node_mask);
}

void do_3d_image_smear_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint_settings,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             ImageData *mask_data,
                             const IndexMask &node_mask)
{
  PRF_scope(ProfileCategory::Editor);

  const SculptSession &ss = *ob.runtime->sculpt_session;
  bke::pbvh::Tree &pbvh = *bke::object::pbvh_get(ob);
  MutableSpan<bke::pbvh::MeshNode> nodes = pbvh.nodes<bke::pbvh::MeshNode>();
  PixelData &pixel_data = *pbvh.pixels_;

  if (stroke_is_first_brush_step_of_symmetry_pass(*ss.cache)) {
    /* We need a directional component to calculate the effect of this brush */
    return;
  }

  MutableSpan<PixelNode> pixel_nodes = pixel_data.nodes;

  /* We need to retrieve all image buffers as the nearest neighbor of a pixel may be in a different
   * tile.*/
  for (const int i : pixel_nodes.index_range()) {
    fetch_image_buffers(image_data, mask_data, nodes[i], pixel_nodes[i]);
  }
  prepare_scratch_tiles(image_data);

  for (Array<bool> &modified : image_data.seam_tile_modified.values()) {
    modified.as_mutable_span().fill(0);
  }

  const PaintStepContext ctx(depsgraph, paint_settings, brush, ob, mask_data, false);

  node_mask.foreach_index(
      [&](const int i) { calc_pixel_factors(ctx, image_data, nodes[i], pixel_nodes[i]); },
      exec_mode::grain_size(1));

  /* TODO: does this need to be projected in some way? Based on the normals of the specific vertex
   * maybe, or the view plane? */
  const float3 brush_delta = ss.cache->last_location_symm - ss.cache->location_symm;

  /* Every affected pixel is inside the brush bounds, and nothing further from its sample position
   * than its own position is used, so these bounds contain every pixel that can be sampled. */
  const float3 location = ss.cache->location_symm + brush_delta;
  const float radius = ss.cache->radius + math::length(brush_delta);
  const BrushBounds brush_bounds(
      eBrushFalloffShape(brush.falloff_shape), location, radius, ss.cache->view_normal_symm);

  IndexMaskMemory memory;
  IndexMask search_nodes = calculate_search_nodes(
      image_data, pbvh, pixel_nodes, memory, brush_bounds);
  BLI_assert(search_nodes.size() >= node_mask.size());

  const Vector<image::TileNumber> dirty_tiles = collect_dirty_tiles(pixel_nodes, node_mask);

  threading::parallel_for(dirty_tiles.index_range(), 1, [&](IndexRange range) {
    for (const int udim_tile_i : range) {
      find_nearest_colors(
          image_data, brush_delta, pixel_nodes, search_nodes, dirty_tiles[udim_tile_i]);
    }
  });

  const PaintBlendSettings blend_settings(brush);
  threading::parallel_for(dirty_tiles.index_range(), 1, [&](IndexRange range) {
    for (const int udim_tile_i : range) {
      do_apply_tile(blend_settings, image_data, dirty_tiles[udim_tile_i]);
    }
  });

  finish_paint_step(ob, image_data, nodes, pixel_nodes, node_mask);
}

std::optional<SourceTexture> sample_clone_source(const Depsgraph &depsgraph,
                                                 Object &ob,
                                                 ImageData &image_data)
{
  PRF_scope(ProfileCategory::Editor);

  const SculptSession &ss = *ob.runtime->sculpt_session;
  const StrokeCache &cache = *ss.cache;
  BLI_assert(ss.texture_paint.paint_clone_source_offset);
  const float2 source_offset = *ss.texture_paint.paint_clone_source_offset;

  bke::pbvh::Tree &pbvh = *bke::object::pbvh_get(ob);
  MutableSpan<bke::pbvh::MeshNode> nodes = pbvh.nodes<bke::pbvh::MeshNode>();
  MutableSpan<PixelNode> pixel_nodes = pbvh.pixels_->nodes;

  /* The clone source can be anywhere on the mesh, so the buffers of all tiles are needed. */
  for (const int i : pixel_nodes.index_range()) {
    fetch_image_buffers(image_data, nullptr, nodes[i], pixel_nodes[i]);
  }

  const std::optional<Bounds<float2>> target_bounds = calc_clone_target_bounds(cache, ob);
  if (!target_bounds) {
    return std::nullopt;
  }
  const Bounds<float2> source_bounds = Bounds<float2>(target_bounds->min + source_offset,
                                                      target_bounds->max + source_offset);
  return sample_clone_source_texture(depsgraph, ob, image_data, source_bounds);
}

void do_3d_image_clone_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint_settings,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             const bool limit_stroke_opacity,
                             ImageData *mask_data,
                             const SourceTexture &source,
                             const IndexMask &node_mask)
{
  PRF_scope(ProfileCategory::Editor);

  const SculptSession &ss = *ob.runtime->sculpt_session;
  const StrokeCache &cache = *ss.cache;

  bke::pbvh::Tree &pbvh = *bke::object::pbvh_get(ob);
  MutableSpan<bke::pbvh::MeshNode> nodes = pbvh.nodes<bke::pbvh::MeshNode>();
  MutableSpan<PixelNode> pixel_nodes = pbvh.pixels_->nodes;

  node_mask.foreach_index(
      [&](const int i) { fetch_image_buffers(image_data, mask_data, nodes[i], pixel_nodes[i]); });

  const float4x4 source_projection_mat = calc_clone_source_projection(cache);
  const std::optional<Bounds<float2>> orig_target_bounds = calc_clone_target_bounds(cache, ob);
  if (!orig_target_bounds) {
    BLI_assert(0);
    return;
  }

  const PaintBlendSettings blend_settings(brush);
  const PaintStepContext ctx(
      depsgraph, paint_settings, brush, ob, mask_data, limit_stroke_opacity);

  node_mask.foreach_index(
      [&](const int i) {
        do_paint_pixels_from_clone_source(ctx,
                                          blend_settings,
                                          source,
                                          source_projection_mat,
                                          *orig_target_bounds,
                                          image_data,
                                          nodes[i],
                                          pixel_nodes[i]);
      },
      exec_mode::grain_size(1));

  finish_paint_step(ob, image_data, nodes, pixel_nodes, node_mask);
}
}  // namespace ed::sculpt_paint::image
}  // namespace blender
