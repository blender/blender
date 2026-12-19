/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Internal interface between image code in blenkernel.
 */

#pragma once

#include <optional>
#include <string>

#include "BLI_span.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector.hh"

#include "DNA_image_types.h"
#include "DNA_listBase.h"

#include "IMB_imbuf_enums.h"

namespace blender {

struct ExrPassInfo;
struct ExrReadHandle;
struct Image;
struct ImageLayer;
struct ImagePackedFile;
struct ImagePass;
struct ImageTile;
struct ImageUser;
struct Library;
struct Main;
struct ImBuf;
struct RenderResult;
struct Scene;

enum class ImageUDIMTexture {
  /** Not a UDIM aggregate. */
  None = 0,
  /** All tiles packed into a single 2D array texture. */
  Atlas,
  /** 1D-array lookup texture mapping tile number to atlas layer + UV offset/scale. */
  TileMapping,
};

#define IMA_NO_VIEW 0x7FEFEFEF

struct ImageCacheKey {
  /** UDIM buffer type. */
  ImageUDIMTexture udim_type = ImageUDIMTexture::None;
  /** Image layer/pass. */
  const ImagePass *pass = nullptr;
  /* UDIM tile number. */
  int tile_number = 0;
  /** Image sequence frame. */
  int frame = 0;
  /** Multiview. */
  int view = IMA_NO_VIEW;

  friend bool operator==(const ImageCacheKey &a, const ImageCacheKey &b) = default;
};

/* Image cache, see `image_cache.cc`. */

/** Insert image buffer into image cache. */
void image_cache_put(Image *image, ImageCacheKey key, ImBuf *ibuf);
/** Remove an image buffer from the image cache. */
void image_cache_remove(Image *image, ImageCacheKey key);
/**
 * Get an image buffer from the image cache, with a user to free.
 * \a r_is_cached_empty returns whether a failed load was cached.
 */
ImBuf *image_cache_get(Image *image, ImageCacheKey key, bool *r_is_cached_empty);
/** Get an image buffer from the image cache without changing its last used time. */
ImBuf *image_cache_peek(Image *image, ImageCacheKey key);
/** Free all buffers in the image cache. */
void image_cache_free(Image *image);
/** Free the movie readers of the image. */
void image_free_anims(Image *ima);

/* Data-block, see `image.cc`. */

/** Initialize a newly allocated image. */
void image_init(Image *ima, eImageSource source, eImageType type);
/** Allocate and initialize a new image in \a bmain. */
Image *image_alloc(Main *bmain,
                   std::optional<Library *> owner_library,
                   const char *name,
                   eImageSource source,
                   eImageType type);

/* Image users, see `image_user.cc`. */

/** #BKE_image_user_init, with the cache mutex held. */
void image_user_init(Image *ima, ImageUser *iuser);
/** File path of the image for the image user, see #BKE_image_user_file_path_ex. */
void image_user_file_path(const Main *bmain,
                          const ImageUser *iuser,
                          const Image *ima,
                          const char *base_filepath,
                          char *filepath,
                          bool resolve_udim,
                          bool resolve_multiview);

/* Generated images, see `image_gen.cc`. */

/** Create the image buffer of a tile of a generated image. */
ImBuf *image_generated_ibuf_create(Image *ima, ImageTile *tile);

/* Loading, see `image_load.cc`. */

/** Flags for loading the image's files with its alpha mode. */
ImBufFlags image_load_alpha_flags(Image *ima);
/**
 * Load one file of the image, for a view and tile. With \a layers_only, only the header of a
 * multi-layer file is read to create the layers.
 */
ImBuf *image_load_single(Image *ima,
                         ImageUser *iuser,
                         int cfra,
                         const ImageCacheKey &key,
                         int view_id,
                         bool has_packed,
                         bool is_sequence,
                         bool layers_only,
                         bool *r_cache_ibuf);

/* Layers and passes, see `image_layers.cc`. */

bool image_has_layers(const Image *ima);
void image_layers_free(ListBaseT<ImageLayer> *layers);
void image_layers_free_old(Image *ima);
/** Replace #Image.layers, keeping old layers for other threads still reading them. */
void image_layers_replace(Image *ima, ListBaseT<ImageLayer> &&new_layers);
bool image_layers_equal(const ListBaseT<ImageLayer> &a, const ListBaseT<ImageLayer> &b);
/** Read the layers from the file header if not known yet, to select layers and passes. */
void image_layers_ensure_from_header(Image *ima, const ImageUser *iuser);
/** Build #Image.layers and #Image.views from the header of a multi-layer EXR file. */
void image_layers_create(Image *ima, ExrReadHandle *handle, Span<ExrPassInfo> passes);
/**
 * Create layers if needed and put the passes of a loaded multi-layer EXR file in the cache.
 * For views in individual files, \a file_view_id is the view index of the file.
 */
void image_layers_load(Image *ima,
                       ImBuf *ibuf,
                       ExrReadHandle *handle,
                       ImageCacheKey key,
                       ImageUser *iuser,
                       int file_view_id);
const ImageLayer *image_user_find_layer(const Image *ima, const ImageUser *iuser);
const ImagePass *image_user_find_pass(const Image *ima,
                                      const ImageLayer *layer,
                                      const ImageUser *iuser);
const ImagePass *image_user_find_pass(const Image *ima, const ImageUser *iuser);

/* Views, see `image_views.cc`. */

/** Number of files the views of the image are read from. */
int image_views_num_files(Image *ima);
/** Views are read from individual files, e.g. `render_L.exr` and `render_R.exr`. */
bool image_views_in_individual_files(const Image *ima);
/** Update #Image.views_format after adding views. */
void image_views_update_format(Image *ima);
/** View names of a multi-layer EXR file, with stereo views first. */
Vector<StringRefNull> image_views_exr_names(ExrReadHandle *handle);
/** Set #Image.views from view names, keeping old views for other threads still reading them. */
void image_views_init_multilayer(Image *ima, Span<StringRefNull> view_names);
/** Set #Image.views from the views of a render result. */
void image_views_init_multilayer(Image *ima, const RenderResult *rr);
void image_view_add(Image *ima, const char *viewname, const char *filepath);
/** View for cache keys, #IMA_NO_VIEW for images without views. */
int image_view_effective(Image *ima, const ImageUser *iuser);
/** View index of the image user, falling back to the first view. */
int image_user_view_index(const Image *ima, const ImageUser *iuser);

/* UDIM tiles, see `image_tiles.cc`. */

ImageTile *image_tile_alloc(int tile_number);
/** Free the cached buffers and GPU textures of a tile. */
void image_tile_free(Image *ima, ImageTile *tile);
int image_tile_number_from_iuser(const Image *ima, const ImageUser *iuser);
/** Remove all tiles but one. */
void image_tiles_remove_all(Image *ima);

/* Packed files, see `image_pack.cc`. */

void image_packedfiles_copy(ListBaseT<ImagePackedFile> *lb_dst,
                            const ListBaseT<ImagePackedFile> *lb_src);
void image_packedfiles_autosave_free(Image *ima);
/** Test if there is a packed file for every view file and tile. */
bool image_packedfiles_complete(const Image *ima, int tot_viewfiles);

/* Render images, see `image_render.cc`. */

/**
 * Image buffer of a render result image, from the render slot or render output file shown.
 * \a r_lock is set when the renderer must be released with the buffer.
 */
ImBuf *image_render_get_ibuf(Image *ima, ImageUser *iuser, void **r_lock, bool &r_is_output_frame);
/** Sync #Image.layers with the layers of the render result of a render result image. */
void image_render_sync_layers(Image *ima);
/** Image and user to read a render output file back. */
Image *image_render_output_image_user(Image *ima, const ImageUser *iuser, ImageUser &r_iuser);

/* Render output files of the animation render slot, see `render_slots.cc`. */

/** Render output file of a frame of an animation render. */
struct RenderOutputFile {
  /** Resolved file of the frame. */
  std::string filepath;
  int frame = 0;
  /* Unresolved filepath and frame to use for the image datablock. */
  std::string image_filepath;
  int image_frame = 0;
  bool is_movie = false;
  /* Scene linear need a view transform, or display referred. */
  bool is_scene_linear = false;
  /* Multi-layer EXR with all render layers and passes. */
  bool is_multilayer = false;
};

/** Animation output file info, at a given frame and view. */
std::optional<RenderOutputFile> render_slots_output_file(Scene *scene, int frame, int view);
/* Names of the views of animation output files. */
Vector<StringRefNull> render_slots_output_view_names(Scene *scene);
/* Runtime image datablock to read animation output files through. */
Image *render_slots_output_image_get(const Scene *scene);
/* Replace the runtime image datablock and free the old one. */
void render_slots_output_image_set(Scene *scene, Image *image);

}  // namespace blender
