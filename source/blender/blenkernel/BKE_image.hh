/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/** \file
 * \ingroup bke
 */

#include "DNA_listBase.h"

#include "BLI_compiler_attrs.hh"
#include "BLI_function_ref.hh"
#include "BLI_mutex.hh"
#include "BLI_span.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector.hh"

#include "IMB_imbuf_enums.h"

#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

namespace blender {

struct Depsgraph;
struct ID;
struct ImBuf;
struct ImBufCache;
struct Image;
struct ImageLayer;
struct ImagePass;
struct ImagePool;
struct ImageUser;
struct ImageView;
struct ImbFormatOptions;
struct Library;
struct Main;
struct RenderData;
struct Scene;
enum eImageAlphaMode : char;
enum eImbFileType : int8_t;

#define IMA_MAX_SPACE 64

/* -------------------------------------------------------------------- */
/** \name Runtime
 * \{ */

namespace bke {

/** Runtime state of #Image.layers and #Image.views. */
struct ImageLayersRuntime {
  /** #RenderResult::layers_version of the render result layers, zero if none. */
  std::atomic<uint64_t> render_result_layers_version = 0;

  /** Replaced older layers and views, kept as other threads may still use them. */
  Vector<ListBaseT<ImageLayer>> old_layers;
  Vector<ListBaseT<ImageView>> old_views;

  /**
   * Absolute #Image.filepath the layers were read from, in case it changed and
   * we still need to load passes on demand from this file.
   */
  std::string filepath;

  /** The file header was read and has no layers, don't read it again until reload. */
  bool file_has_no_layers = false;
};

struct ImageRuntime {
  /* Mutex used to guarantee thread-safe access to the cached ImBuf of the corresponding image ID.
   */
  Mutex cache_mutex;

  ImBufCache *cache = nullptr;

  /* The image's current update count. See deg::set_id_update_count for more information. */
  uint64_t update_count = 0;

  /* Log GPU load errors once per image. */
  bool gpu_load_error_logged = false;

  float view_offset[2] = {};
  float view_zoom = 1.0f;

  /* Scene owning a runtime scene image like the render result, see #BKE_image_owner_scene. */
  Scene *owner_scene = nullptr;

  ImageLayersRuntime layers;
};

}  // namespace bke

/** \} */

/* -------------------------------------------------------------------- */
/** \name Create
 * \{ */

/**
 * Returns a new image or NULL if it can't load.
 *
 * \param check_open: Whether to check if the file can be opened. If false, the function will
 * not attempt to open the file specified by the filepath.
 *
 * \note: The `_in_lib` version allows to add a new image in a given library. It also affects the
 * root path used for relative filepaths. See also #BKE_id_new and #BKE_id_new_in_lib
 * documentation for more details.
 */
Image *BKE_image_load(Main *bmain, const char *filepath, bool check_open = true);
Image *BKE_image_load_in_lib(Main *bmain,
                             std::optional<Library *> owner_library,
                             const char *filepath,
                             bool check_open = true);
/**
 * Returns existing Image when filename/type is same.
 *
 * Checks if image was already loaded, then returns same image otherwise creates new
 * (does not load ibuf itself).
 *
 * \param check_open: Whether to check if the file can be opened. If false, the function will
 * not attempt to open the file specified by the filepath.
 * \param r_exists: Optional output parameter that will be set to true if an image data-block
 * already exists for this filepath.
 *
 * \note: The `_in_lib` version allows to find an existing (or add a new) image in a given library.
 * It also affects the root path used for relative filepaths. See also #BKE_id_new and
 * #BKE_id_new_in_lib documentation for more details.
 */
Image *BKE_image_load_exists(Main *bmain,
                             const char *filepath,
                             bool check_open = true,
                             bool *r_exists = nullptr);
Image *BKE_image_load_exists_in_lib(Main *bmain,
                                    std::optional<Library *> owner_library,
                                    const char *filepath,
                                    bool check_open = true,
                                    bool *r_exists = nullptr);
/**
 * Adds new image block, creates ImBuf and initializes color.
 */
Image *BKE_image_add_generated(Main *bmain,
                               unsigned int width,
                               unsigned int height,
                               const char *name,
                               int depth,
                               int floatbuf,
                               short gen_type,
                               const float color[4],
                               bool stereo3d,
                               bool is_data,
                               bool tiled);
/**
 * Create an image from ibuf. The reference-count of ibuf is increased,
 * caller should take care to drop its reference by calling #IMB_freeImBuf if needed.
 */
Image *BKE_image_add_from_imbuf(Main *bmain, ImBuf *ibuf, const char *name);
/**
 * For a non-viewer single-buffer image (single frame file, or generated image) replace its image
 * buffer with the given one.
 * If an unsupported image type (multi-layer, image sequence, ...) the function will assert in the
 * debug mode and will have an undefined behavior in the release mode.
 */
void BKE_image_replace_imbuf(Image *image, ImBuf *ibuf);
/**
 * Set an alpha mode based on file extension.
 */
eImageAlphaMode BKE_image_alpha_mode_from_extension_ex(const char *filepath);
void BKE_image_alpha_mode_from_extension(Image *image);
/**
 * Call \a fn for all images in \a bmain, including runtime scene images like the render result.
 */
void BKE_image_foreach(Main &bmain, FunctionRef<void(Image &ima)> fn);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Free
 * \{ */

/**
 * Free (or release) any data used by this image (does not free the image itself).
 * \note Call from library.
 */
void BKE_image_free_data(Image *image);
void BKE_image_free_views(Image *image);
void BKE_image_free_buffers(Image *image);
/**
 * Simply free the image data from memory,
 * on display the image can load again (except for render buffers).
 */
void BKE_image_free_buffers_ex(Image *image, bool do_lock);
/**
 * Time-based garbage collection for CPU and GPU image caches.
 */
void BKE_image_free_old_buffers(Main *bmain);
/**
 * Free cached frame buffers of all images with type MOVIE or SEQUENCE.
 * \param except_frame: This is weak, only works for sequences without offset.
 */
void BKE_image_all_free_anim_ibufs(Main *bmain, int except_frame);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Signals
 * \{ */

enum eImageSignal {
  /** Free buffers, they are loaded again when used. */
  IMA_SIGNAL_RELOAD = 0,
  IMA_SIGNAL_FREE = 1,
  /** The source changed, for example from image to sequence or movie. */
  IMA_SIGNAL_SRC_CHANGE = 5,
  /** The image user gets a new image, check its settings. */
  IMA_SIGNAL_USER_NEW_IMAGE = 6,
  IMA_SIGNAL_COLORMANAGE = 7,
};

void BKE_image_signal(Main *bmain, Image *ima, ImageUser *iuser, eImageSignal signal);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Buffers
 * \{ */

/**
 * Checks whether there's an image buffer for given image and user.
 */
bool BKE_image_has_ibuf(Image *ima, ImageUser *iuser);
bool BKE_image_has_loaded_ibuf(Image *image);
/**
 * Return image buffer for given image and user:
 * - will lock render result if image type is render result and lock is not NULL
 * - will return NULL if image is NULL or image type is render or composite result and lock is NULL
 *
 * References the result, #BKE_image_release_ibuf should be used to de-reference.
 */
ImBuf *BKE_image_acquire_ibuf(Image *ima, ImageUser *iuser, void **r_lock);
/**
 * Identical to BKE_image_acquire_ibuf but assumes the caller will use the GPU data of the image
 * buffer if it exists without the need to make it available on the host. This essentially skips
 * GPU data reading to the host and is thus more performant.
 *
 * If #r_load_failed is provided, it is set to true when the image is known to have failed
 * loading when the #ImBuf is null, as opposed to not having been loaded yet.
 *
 * If #cached_only is true, image buffers are not loaded from files.
 */
ImBuf *BKE_image_acquire_ibuf_gpu(Image *ima,
                                  ImageUser *iuser,
                                  void **r_lock,
                                  bool *r_load_failed = nullptr,
                                  bool cached_only = false);
void BKE_image_release_ibuf(Image *ima, ImBuf *ibuf, void *lock);
/**
 * Return image buffer of preview for given image
 * r_width & r_height are optional and return the _original size_ of the image.
 */
ImBuf *BKE_image_preview(Image *ima, short max_size, short *r_width, short *r_height);
ImagePool *BKE_image_pool_new();
void BKE_image_pool_free(ImagePool *pool);
ImBuf *BKE_image_pool_acquire_ibuf(Image *ima, ImageUser *iuser, ImagePool *pool);
void BKE_image_pool_release_ibuf(Image *ima, ImBuf *ibuf, ImagePool *pool);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Users
 * \{ */

/** Default settings for a new image user. */
void BKE_image_user_default(ImageUser *iuser);
/** Initialize the layer and pass of \a iuser for \a ima, after assigning a new image. */
void BKE_image_user_init(Image *ima, ImageUser *iuser);
/**
 * Test if two image users resolve to the same image buffer.
 */
bool BKE_image_user_match(const ImageUser &a, const ImageUser &b);
/**
 * Called on frame change or before render.
 */
void BKE_image_user_frame_calc(Image *ima, ImageUser *iuser, int cfra);
int BKE_image_user_frame_get(const ImageUser *iuser, int cfra, bool *r_is_in_range);
void BKE_image_user_file_path(const ImageUser *iuser, const Image *ima, char *filepath);
void BKE_image_user_file_path_ex(const Main *bmain,
                                 const ImageUser *iuser,
                                 const Image *ima,
                                 char *filepath,
                                 const bool resolve_udim,
                                 const bool resolve_multiview);
void BKE_image_walk_all_users(
    const Main *mainp,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata));
void BKE_image_editors_update_frame(const Main *bmain, int cfra);
/**
 * Dependency graph update for image user users.
 */
bool BKE_image_user_id_has_animation(ID *id);
void BKE_image_user_id_eval_animation(Depsgraph *depsgraph, ID *id);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Layers and Views
 * \{ */

/**
 * Return true if this is a multilayer image.
 */
bool BKE_image_has_layers(const Image *ima);
/**
 * For multi-layer images as well as for render-viewer
 * and because rendered results use fake layer/passes, don't correct for wrong indices here.
 */
bool BKE_image_is_multilayer(const Image *ima);
/**
 * Layers of a multilayer image, empty if it has none. Use this instead of reading
 * #Image.layers directly, as other threads may still be building them, and render result
 * layers are synced to the render result here.
 *
 * Don't call while holding the render result or an image buffer of a render result image, as
 * syncing acquires the render result.
 *
 * Layers of image files remain valid until the image is freed, also after reloading. Replaced
 * render result layers remain valid until rendering ends.
 */
const ListBaseT<ImageLayer> &BKE_image_layers(const Image *ima);
/**
 * #BKE_image_layers, first reading them from the file header if the image is not loaded yet.
 * \param iuser: Selects the file of an image sequence or UDIM tile to read, may be null.
 */
const ListBaseT<ImageLayer> &BKE_image_ensure_layers(Image *ima, const ImageUser *iuser);
/**
 * Return true if #Image.layers has meaningful layer names to show in the UI,
 * e.g. it's not a single unnamed layer.
 */
bool BKE_image_layers_have_name(const Image *ima);
/**
 * The #ImageLayer selected by \a iuser, or the first layer if not found.
 */
ImageLayer *BKE_image_user_layer(const Image *ima, const ImageUser *iuser);
/**
 * The #ImagePass selected by \a iuser, in the layer from #BKE_image_user_layer.
 */
ImagePass *BKE_image_user_pass(const Image *ima, const ImageUser *iuser);
/**
 * Select a layer by name, keeping the selected pass if the layer has a pass with the same name.
 */
void BKE_image_user_layer_set(const Image *ima, ImageUser *iuser, StringRefNull layer_name);
/**
 * Select a pass by name, in the layer from #BKE_image_user_layer.
 */
void BKE_image_user_pass_set(const Image *ima, ImageUser *iuser, StringRefNull pass_name);
/**
 * Name of the multi-part EXR part with the layer and pass selected by \a iuser, e.g.
 * "ViewLayer.Combined". Multi-view files add a view suffix to this. Empty if the
 * image is not a multi-layer file.
 */
std::string BKE_image_user_exr_part_name(Image *ima, const ImageUser *iuser);
bool BKE_image_is_multiview(const Image *ima);
bool BKE_image_is_stereo(const Image *ima);
/**
 * The #ImageView selected by \a iuser.
 */
ImageView *BKE_image_user_view(const Image *ima, const ImageUser *iuser);
/**
 * Set up the views of an image based on the scene views.
 */
void BKE_image_views_init_from_scene(Image *ima, const Scene *scene);
/**
 * Ensures the view node cache is compatible with the scene views.
 * Reset the image cache and views when the Viewer Nodes views don't match the scene views.
 */
void BKE_image_ensure_viewer_views(const RenderData *rd, Image *ima, ImageUser *iuser);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Properties
 * \{ */

void BKE_image_get_size(Image *image, ImageUser *iuser, int *r_width, int *r_height);
void BKE_image_get_size_fl(Image *image, ImageUser *iuser, float r_size[2]);
void BKE_image_get_aspect(Image *image, float *r_aspx, float *r_aspy);
/**
 * Check if image might contain alpha.
 */
bool BKE_image_has_alpha(Image *image);
/**
 * Check if image float buffers are initialized.
 */
bool BKE_image_is_float(Image *image);
bool BKE_image_has_filepath(const Image *ima);
/**
 * Checks if the image is loaded from a file, on disk or packed.
 */
bool BKE_image_source_is_file(const Image *ima);
bool BKE_image_has_anim(Image *image);
/**
 * Checks the image buffer changes with time (not keyframed values).
 */
bool BKE_image_is_animated(Image *image);
/**
 * Guess offset for the first frame in the sequence.
 */
int BKE_image_sequence_guess_offset(Image *image);
bool BKE_image_is_dirty(Image *image);
bool BKE_image_is_dirty_writable(Image *image, bool *r_is_writable);
bool BKE_image_buffer_format_writable(ImBuf *ibuf);
void BKE_image_file_format_set(Image *image, eImbFileType ftype, const ImbFormatOptions *options);
/**
 * Scale the image.
 */
bool BKE_image_scale(Image *image, int width, int height, ImageUser *iuser);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Generated Images
 * \{ */

void BKE_image_buf_fill_color(
    unsigned char *rect, float *rect_float, int width, int height, const float color[4]);
void BKE_image_buf_fill_checker(unsigned char *rect, float *rect_float, int width, int height);
void BKE_image_buf_fill_checker_color(unsigned char *rect,
                                      float *rect_float,
                                      int width,
                                      int height);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Texture Cache Files
 * \{ */

/**
 * Iterate over Cycles texture cache associated with #source_filepath_abs, in
 * texture cache directory #cache_dir.
 */
void BKE_image_texture_cache_filepaths_foreach(
    const char *source_filepath_abs,
    const char *cache_dir,
    blender::FunctionRef<void(blender::StringRef cache_filepath)> callback);

/** \} */

}  // namespace blender
