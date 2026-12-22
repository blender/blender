/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edsculpt
 */

#pragma once

#include "BKE_image_wrappers.hh"
#include "BKE_paint.hh"

#include "BLI_bounds_types.hh"

#include "IMB_colormanagement.hh"

namespace blender::ed::sculpt_paint::image {
/* -------------------------------------------------------------------- */
/** \name 3D Texture Paint (Experimental)
 * \{ */

struct TileColorspaceProcessor : NonCopyable {
  ColormanageProcessor buffer_to_linear_processor = {};
  ColormanageProcessor linear_to_buffer_processor = {};
  bool is_noop = true;
  bool is_srgb_byte = false;
};

using BufferType = std::variant<std::monostate, MutableSpan<float4>, MutableSpan<uchar4>>;
using MaskBufferType = std::variant<std::monostate, Span<float4>, Span<uchar4>>;

constexpr int SCRATCH_TILE_BITS = 6;
constexpr int SCRATCH_TILE_SIZE = (1 << SCRATCH_TILE_BITS);
constexpr int SCRATCH_TILE_AREA = SCRATCH_TILE_SIZE * SCRATCH_TILE_SIZE;

/** Per image tile buffers, created in parallel while painting. */
struct ScratchTiles {
  /** Non-zero once the tile buffers are allocated. Accessed atomically. */
  Array<uint32_t> allocated;

  explicit ScratchTiles(const int64_t tiles_num) : allocated(tiles_num, 0) {}
};

/**
 * The per image tile buffers of brushes that read other pixels, which have to finish reading
 * before anything is written.
 */
struct SmearScratchTiles : ScratchTiles {
  /**
   * Intermediate tracking for tiles that have been modified to perform final blending without
   * needing to refer to the BVH nodes being processed.
   */
  Array<bool> modified;

  /**
   * Intermediate storage of color / factor data when it cannot be blended with the image as the
   * pixel is processed.
   *
   * Stored as 64x64 contiguous tiles.
   */
  Vector<Vector<float4>, 0> colors;
  Vector<Vector<float>, 0> factors;

  /**
   * Position of every pixel with a non-zero factor in #factors.
   *
   * Needed because border extension pixels cannot easily map to their original location.
   */
  Vector<Vector<float3>, 0> positions;

  explicit SmearScratchTiles(const int64_t tiles_num)
      : ScratchTiles(tiles_num),
        modified(tiles_num, false),
        colors(tiles_num),
        factors(tiles_num),
        positions(tiles_num)
  {
  }
};

/**
 * Pre-stroke pixels and temporary stroke-level color buffer.
 *
 * TODO: We may be able to share this data better with the undo system to avoid duplicate memory.
 */
struct StrokeTiles : ScratchTiles {
  /** Pre-stroke pixels in scene linear space, zero outside the image. */
  Vector<Vector<float4>, 0> orig_pixels;

  /**
   * For non-accumulative brushes, this is the premultiplied color painted by the stroke so far.
   *
   * For accumulative brushes, this is the current color delta from the pre-stroke pixel. This is
   * needed to avoid banding issues that can occur due to float -> byte conversion.
   *
   * See #paint_blend_stroke_pixels.
   */
  Vector<Vector<float4>, 0> colors;

  explicit StrokeTiles(const int64_t tiles_num)
      : ScratchTiles(tiles_num), orig_pixels(tiles_num), colors(tiles_num)
  {
  }
};
/* The #StrokeTiles get the original pixels from #ED_image_paint_tile_push so make sure these match
 * at compile time. */
static_assert(SCRATCH_TILE_BITS == ED_IMAGE_UNDO_TILE_BITS);

struct ImageData : NonCopyable {
  Image *image = nullptr;
  CanvasImageUser image_user;
  eImagePaint_Interpolation interp = IMAGEPAINT_INTERP_LINEAR;
  bool is_data_colorspace = false;

  Map<bke::image::TileNumber, ImBuf *> image_buffers = {};
  Map<bke::image::TileNumber, BufferType> data_buffers = {};
  Map<bke::image::TileNumber, MaskBufferType> mask_buffers = {};
  Map<bke::image::TileNumber, TileColorspaceProcessor> processors = {};

  /** Per undo tile, to quickly check if it was already pushed. */
  Map<bke::image::TileNumber, Array<uint32_t>> undo_tile_pushed = {};
  /** Per undo tile, set when it is pushed. Used when #limit_stroke_opacity is true. */
  Map<bke::image::TileNumber, StrokeTiles> stroke_tiles = {};
  Mutex stroke_tiles_mutex;

  /** Per seam tile modified state, to only do seam bleeding where needed. */
  Map<bke::image::TileNumber, Array<bool>> seam_tile_modified = {};

  /** Intermediate storage helper to allow creating scratch tiles in parallel. */
  Mutex scratch_mutex;
  Map<bke::image::TileNumber, SmearScratchTiles> scratch_tiles = {};

  ~ImageData();

  static std::unique_ptr<ImageData> init_active_image(Object &ob, ImagePaintSettings &settings);
  static std::unique_ptr<ImageData> init_mask_image(ImagePaintSettings &settings);
  const ImageUser &image_user_get() const
  {
    if (std::holds_alternative<ImageUser *>(image_user)) {
      return *std::get<ImageUser *>(image_user);
    }

    return std::get<ImageUser>(image_user);
  }

  /**
   * Reset per-stroke state after the image was restored to its pre-stroke pixels. Used by stroke
   * types that only apply a single dab (e.g. 'Anchored' and 'Drag Dots').
   */
  void reset_after_restore();
};

/** Canvas image colors as seen from the view, used as the source of the clone brush. */
class SourceTexture {
 private:
  /** Texture-space positions that (0, 0) and (1, 1) map to. May be negative. */
  Bounds<float2> texture_bounds_;
  int2 size_ = int2(0);
  /** Premultiplied scene linear colors, transparent where no visible surface was hit. */
  Array<float4, 0> colors_ = {};

 public:
  SourceTexture(const Bounds<float2> &texture_bounds, const int2 &size, Array<float4, 0> colors)
      : texture_bounds_(texture_bounds), size_(size), colors_(std::move(colors))
  {
  }

  /** Bilinear sample at a uv coordinate, transparent outside of the texture. */
  float4 sample(const float2 &uv) const;
};

void do_3d_image_paint_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint_settings,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             bool limit_stroke_opacity,
                             ImageData *mask_data,
                             const IndexMask &node_mask);

void do_3d_image_mask_brush(const Depsgraph &depsgraph,
                            const ImagePaintSettings &paint_settings,
                            const Brush &brush,
                            Object &ob,
                            ImageData &mask_image,
                            bool limit_stroke_opacity,
                            const IndexMask &node_mask);

void do_3d_image_smear_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             ImageData *mask_data,
                             const IndexMask &node_mask);

std::optional<SourceTexture> sample_clone_source(const Depsgraph &depsgraph,
                                                 Object &ob,
                                                 ImageData &image_data);

void do_3d_image_clone_brush(const Depsgraph &depsgraph,
                             const ImagePaintSettings &paint_settings,
                             const Brush &brush,
                             Object &ob,
                             ImageData &image_data,
                             bool limit_stroke_opacity,
                             ImageData *mask_data,
                             const SourceTexture &source,
                             const IndexMask &node_mask);
/** \} */
}  // namespace blender::ed::sculpt_paint::image
