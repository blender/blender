/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>

#include "BLI_path_utils.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "BKE_image_render.hh"
#include "BKE_packedFile.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_string.hh"

#  include "BKE_context.hh"
#  include "BKE_image.hh"
#  include "BKE_image_format.hh"
#  include "BKE_image_gpu.hh"
#  include "BKE_image_pack.hh"
#  include "BKE_image_save.hh"
#  include "BKE_library.hh"
#  include "BKE_main.hh"

#  include "BKE_report.hh"
#  include "BKE_scene.hh"
#  include "GPU_texture.hh"

#  include "IMB_imbuf.hh"
#  include "IMB_partial_update.hh"

#  include "DNA_image_types.h"
#  include "DNA_scene_types.h"

#  include "MEM_guardedalloc.h"

#  include "WM_api.hh"

namespace blender {

static void rna_ImagePackedFile_save(ImagePackedFile *imapf, Main *bmain, ReportList *reports)
{
  if (BKE_packedfile_write_to_file(
          reports, BKE_main_blendfile_path(bmain), imapf->filepath, imapf->packedfile) != RET_OK)
  {
    BKE_reportf(reports, RPT_ERROR, "Could not save packed file to disk as '%s'", imapf->filepath);
  }
}

static void rna_Image_save_render(Image *image,
                                  bContext *C,
                                  ReportList *reports,
                                  const char *path,
                                  Scene *scene,
                                  const int quality)
{
  Main *bmain = CTX_data_main(C);

  /* Default to the scene owning a render result or viewer image. */
  if (scene == nullptr) {
    scene = BKE_image_owner_scene(image);
  }
  if (scene == nullptr) {
    scene = CTX_data_scene(C);
  }

  /* Save the render result of the given scene, not of the scene owning the image.
   * This argument only exists for backwards compatibility. */
  if (image->type == IMA_TYPE_R_RESULT) {
    image = BKE_image_scene_render_get(scene);
    if (image == nullptr) {
      BKE_reportf(reports, RPT_ERROR, "Scene '%s' has no render result", scene->id.name + 2);
      return;
    }
  }

  ImageSaveOptions opts;

  if (BKE_image_save_options_init(&opts, bmain, scene, image, nullptr, false, true)) {
    opts.save_copy = true;
    STRNCPY(opts.filepath, path);
    if (quality != 0) {
      opts.im_format.quality = clamp_i(quality, 0, 100);
    }

    if (!BKE_image_save(reports, bmain, image, nullptr, &opts)) {
      BKE_reportf(
          reports, RPT_ERROR, "Image '%s' could not be saved to '%s'", image->id.name + 2, path);
    }
  }
  else {
    BKE_reportf(reports, RPT_ERROR, "Image '%s' does not have any image data", image->id.name + 2);
  }

  BKE_image_save_options_free(&opts);

  WM_event_add_notifier(C, NC_IMAGE | NA_EDITED, image);
}

static void rna_Image_save(Image *image,
                           Main *bmain,
                           bContext *C,
                           ReportList *reports,
                           const char *path,
                           const int quality,
                           const bool save_copy)
{
  Scene *scene = CTX_data_scene(C);
  ImageSaveOptions opts;

  if (BKE_image_save_options_init(&opts, bmain, scene, image, nullptr, false, false)) {
    if (path && path[0]) {
      STRNCPY(opts.filepath, path);
    }
    if (quality != 0) {
      opts.im_format.quality = clamp_i(quality, 0, 100);
    }
    opts.save_copy = save_copy;
    if (!BKE_image_save(reports, bmain, image, nullptr, &opts)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Image '%s' could not be saved to '%s'",
                  image->id.name + 2,
                  image->filepath);
    }
  }
  else {
    BKE_reportf(reports, RPT_ERROR, "Image '%s' does not have any image data", image->id.name + 2);
  }

  BKE_image_save_options_free(&opts);

  WM_event_add_notifier(C, NC_IMAGE | NA_EDITED, image);
}

static void rna_Image_pack(
    Image *image, Main *bmain, bContext *C, ReportList *reports, const char *data, int data_len)
{
  BKE_image_packfile_ensure(bmain, image, reports, data, data_len);
  WM_event_add_notifier(C, NC_IMAGE | NA_EDITED, image);
}

static void rna_Image_unpack(Image *image, Main *bmain, ReportList *reports, int method)
{
  if (!BKE_image_has_packedfile(image)) {
    BKE_report(reports, RPT_ERROR, "Image not packed");
    return;
  }

  if (!ID_IS_EDITABLE(&image->id)) {
    BKE_report(reports, RPT_ERROR, "Image is not editable");
    return;
  }

  if (ELEM(image->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE)) {
    BKE_report(reports, RPT_ERROR, "Unpacking movies or image sequences not supported");
    return;
  }

  /* reports its own error on failure */
  BKE_packedfile_unpack_image(bmain, reports, image, ePF_FileStatus(method));
}

static void rna_Image_reload(Image *image, Main *bmain)
{
  BKE_image_signal(bmain, image, nullptr, IMA_SIGNAL_RELOAD);
  DEG_id_tag_update(&image->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
  WM_main_add_notifier(NC_IMAGE | NA_EDITED, image);
}

static void rna_Image_update(Image *image, ReportList *reports)
{
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, nullptr, nullptr);

  if (ibuf == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Image '%s' does not have any image data", image->id.name + 2);
    return;
  }

  if (ibuf->byte_data()) {
    IMB_byte_from_float(ibuf);
  }

  IMB_partial_update_mark_full(ibuf);

  BKE_image_release_ibuf(image, ibuf, nullptr);
}

static void rna_Image_scale(
    Image *image, ReportList *reports, int width, int height, int frame, int tile_index)
{
  ImageUser iuser{};
  BKE_image_user_default(&iuser);
  iuser.framenr = frame;
  if (image->source == IMA_SRC_TILED) {
    const ImageTile *tile = static_cast<ImageTile *>(BLI_findlink(&image->tiles, tile_index));
    if (tile != nullptr) {
      iuser.tile = tile->tile_number;
    }
  }

  if (!BKE_image_scale(image, width, height, &iuser)) {
    BKE_reportf(reports, RPT_ERROR, "Image '%s' failed to load image buffer", image->id.name + 2);
    return;
  }
  WM_main_add_notifier(NC_IMAGE | NA_EDITED, image);
}

static int rna_Image_gl_load(
    Image *image, ReportList *reports, int frame, int layer_index, int pass_index)
{
  ImageUser iuser;
  BKE_image_user_default(&iuser);
  iuser.framenr = frame;
  /* Legacy indices, with a pass index for each view. Zero selects the default pass. */
  iuser.layer = layer_index;
  iuser.pass = pass_index;

  gpu::Texture *tex = BKE_image_acquire_gpu_texture(image, &iuser);

  if (tex == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Failed to load image texture '%s'", image->id.name + 2);
    /* TODO(fclem): this error code makes no sense for vulkan. */
    return 0x0502; /* GL_INVALID_OPERATION */
  }

  GPU_texture_free(tex);

  return 0; /* GL_NO_ERROR */
}

static int rna_Image_gl_touch(
    Image *image, ReportList *reports, int frame, int layer_index, int pass_index)
{
  /* Load tags as well, so this is the same and effectively was already since the
   * initial implementation. */
  return rna_Image_gl_load(image, reports, frame, layer_index, pass_index);
}

static void rna_Image_gl_free(Image *image)
{
  BKE_image_free_gpu_texture_caches(image);

  /* Remove the no-collect flag, image is available for garbage collection again. */
  image->flag &= ~IMA_NOCOLLECT;
}

static void rna_Image_filepath_from_user(Image *image, ImageUser *image_user, char *filepath)
{
  BKE_image_user_file_path(image_user, image, filepath);
}

static void rna_Image_buffers_free(Image *image)
{
  BKE_image_free_buffers_ex(image, true);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_image_packed_file(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("save", "rna_ImagePackedFile_save");
  func.description("Save the packed file to its filepath").use_main().use_reports();
}

void RNA_api_image(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("save_render", "rna_Image_save_render");
  func.description("Save image to a specific path using a scenes render settings")
      .use_context()
      .use_reports();
  func.add_string("filepath", PROP_FILEPATH).label("").description("Output path").required();
  func.add_pointer("scene").struct_type("Scene").label("").description(
      "Scene to take image parameters from");
  func.add_int("quality")
      .label("Quality")
      .description(
          "Quality for image formats that support lossy compression, uses default quality if "
          "not specified")
      .range(0, 100);

  func = srna.add_function("save", "rna_Image_save");
  func.description("Save image").use_main().use_context().use_reports();
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("Output path, uses image data-block filepath if not specified");
  func.add_int("quality")
      .label("Quality")
      .description(
          "Quality for image formats that support lossy compression, uses default quality if "
          "not specified")
      .range(0, 100);
  func.add_bool("save_copy")
      .label("Save Copy")
      .description("Save the image as a copy, without updating current image's filepath");

  func = srna.add_function("pack", "rna_Image_pack");
  func.description("Pack an image as embedded data into the .blend file")
      .use_main()
      .use_context()
      .use_reports();
  func.add_string("data", PROP_BYTESTRING)
      .label("data")
      .description("Raw data (bytes, exact content of the embedded file)");
  func.add_int("data_len")
      .label("data_len")
      .description("length of given data (mandatory if data is provided)")
      .range(0, INT_MAX);

  func = srna.add_function("unpack", "rna_Image_unpack");
  func.description("Save an image packed in the .blend file to disk").use_main().use_reports();
  func.add_enum("method")
      .label("method")
      .description("How to unpack")
      .items(rna_enum_unpack_method_items)
      .default_value(PF_USE_LOCAL);

  func = srna.add_function("reload", "rna_Image_reload");
  func.use_main().description("Reload the image from its source path");

  func = srna.add_function("update", "rna_Image_update");
  func.description("Update the display image from the floating-point buffer").use_reports();

  func = srna.add_function("scale", "rna_Image_scale");
  func.description("Scale the buffer of the image, in pixels").use_reports();
  func.add_int("width")
      .label("")
      .description("Width")
      .default_value(1)
      .range(1, INT_MAX)
      .required();
  func.add_int("height")
      .label("")
      .description("Height")
      .default_value(1)
      .range(1, INT_MAX)
      .required();
  func.add_int("frame")
      .label("Frame")
      .description("Frame (for image sequences)")
      .range(0, INT_MAX);
  func.add_int("tile_index")
      .label("Tile")
      .description("Tile index (for tiled images)")
      .range(0, INT_MAX);

  func = srna.add_function("gl_touch", "rna_Image_gl_touch");
  func.description("Delay the image from being cleaned from the cache due inactivity")
      .use_reports();
  func.add_int("frame")
      .label("Frame")
      .description("Frame of image sequence or movie")
      .range(0, INT_MAX);
  func.add_int("layer_index")
      .label("Layer")
      .description("Index of layer that should be loaded")
      .range(0, INT_MAX);
  func.add_int("pass_index")
      .label("Pass")
      .description("Index of pass that should be loaded")
      .range(0, INT_MAX);
  /* return value */
  func.add_int("error")
      .label("Error")
      .description("OpenGL error value")
      .range(INT_MIN, INT_MAX)
      .function_return();

  func = srna.add_function("gl_load", "rna_Image_gl_load");
  func.description(
          "Load the image into an OpenGL texture. On success, image.bindcode will contain the "
          "OpenGL texture bindcode. Colors read from the texture will be in scene linear color "
          "space "
          "and have premultiplied or straight alpha matching the image alpha mode.")
      .use_reports();
  func.add_int("frame")
      .label("Frame")
      .description("Frame of image sequence or movie")
      .range(0, INT_MAX);
  func.add_int("layer_index")
      .label("Layer")
      .description("Index of layer that should be loaded")
      .range(0, INT_MAX);
  func.add_int("pass_index")
      .label("Pass")
      .description("Index of pass that should be loaded")
      .range(0, INT_MAX);
  /* return value */
  func.add_int("error")
      .label("Error")
      .description("OpenGL error value")
      .range(INT_MIN, INT_MAX)
      .function_return();

  func = srna.add_function("gl_free", "rna_Image_gl_free");
  func.description("Free the image from OpenGL graphics memory");

  /* path to an frame specified by image user */
  func = srna.add_function("filepath_from_user", "rna_Image_filepath_from_user");
  func.description(
      "Return the absolute path to the filepath of an image frame specified by the image user");
  func.add_pointer("image_user")
      .struct_type("ImageUser")
      .label("")
      .description("Image user of the image to get filepath for");
  func.add_string("filepath", PROP_FILEPATH)
      .label("File Path")
      .description("The resulting filepath from the image and its user")
      .buffer(FILE_MAX) /* needed for string return value */
      .function_output();

  func = srna.add_function("buffers_free", "rna_Image_buffers_free");
  func.description("Free the image buffers from memory");

  /* TODO: pack/unpack, maybe should be generic functions? */
}

}  // namespace blender

#endif
