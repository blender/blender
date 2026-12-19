/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>

#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_image_generated_type_items_data[] = {
    {IMA_GENTYPE_BLANK, "BLANK", 0, "Blank", "Generate a blank image"},
    {IMA_GENTYPE_GRID, "UV_GRID", 0, "UV Grid", "Generated grid to test UV mappings"},
    {IMA_GENTYPE_GRID_COLOR,
     "COLOR_GRID",
     0,
     "Color Grid",
     "Generated improved UV grid to test UV mappings"},
};

const Span<EnumPropertyItem> rna_enum_image_generated_type_items =
    rna_enum_image_generated_type_items_data;

static const EnumPropertyItem image_source_items[] = {
    {IMA_SRC_FILE, "FILE", 0, "Single Image", "Single image file"},
    {IMA_SRC_SEQUENCE, "SEQUENCE", 0, "Image Sequence", "Multiple image files, as a sequence"},
    {IMA_SRC_MOVIE, "MOVIE", 0, "Movie", "Movie file"},
    {IMA_SRC_GENERATED, "GENERATED", 0, "Generated", "Generated image"},
    {IMA_SRC_VIEWER, "VIEWER", 0, "Viewer", "Compositing node viewer"},
    {IMA_SRC_TILED, "TILED", 0, "UDIM Tiles", "Tiled UDIM image texture"},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_global.hh"
#  include "BKE_image.hh"
#  include "BKE_image_format.hh"
#  include "BKE_image_gpu.hh"
#  include "BKE_image_pack.hh"
#  include "BKE_image_render.hh"
#  include "BKE_image_tiles.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_node_tree_update.hh"
#  include "BKE_render_slots.hh"
#  include "BKE_scene_runtime.hh"
#  include "BKE_screen.hh"

#  include "GPU_texture.hh"

#  include "IMB_imbuf.hh"
#  include "IMB_imbuf_types.hh"
#  include "IMB_partial_update.hh"

#  include "MOV_read.hh"

#  include "ED_image.hh"
#  include "ED_node.hh"

#  include "DNA_space_types.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

bool rna_Image_no_renderresult_or_viewer_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  Image *image = id_cast<Image *>(value.owner_id);
  return image->type != IMA_TYPE_R_RESULT && image->type != IMA_TYPE_COMPOSITE;
}

static bool rna_Image_is_stereo_3d_get(PointerRNA *ptr)
{
  return BKE_image_is_stereo(static_cast<Image *>(ptr->data));
}

static bool rna_Image_is_multiview_get(PointerRNA *ptr)
{
  return BKE_image_is_multiview(static_cast<Image *>(ptr->data));
}

static bool rna_Image_dirty_get(PointerRNA *ptr)
{
  return BKE_image_is_dirty(static_cast<Image *>(ptr->data));
}

static void rna_Image_source_set(PointerRNA *ptr, int value)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);

  if (value != ima->source) {
    ima->source = eImageSource(value);
    Main *bmain = ima->id.owner_bmain_for_write();
    BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_SRC_CHANGE);
    if (ima->source == IMA_SRC_TILED) {
      BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_RELOAD);
    }

    DEG_id_tag_update(&ima->id, 0);
    DEG_id_tag_update(&ima->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
    DEG_relations_tag_update(bmain);
  }
}

static void rna_Image_reload_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_RELOAD);
  WM_main_add_notifier(NC_IMAGE | NA_EDITED, &ima->id);
  DEG_id_tag_update(&ima->id, 0);
  DEG_id_tag_update(&ima->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
}

static int rna_Image_generated_type_get(PointerRNA *ptr)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  return base_tile->gen_type;
}

static void rna_Image_generated_type_set(PointerRNA *ptr, int value)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  base_tile->gen_type = eImageGenType(value);
}

static int rna_Image_generated_width_get(PointerRNA *ptr)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  return base_tile->gen_x;
}

static void rna_Image_generated_width_set(PointerRNA *ptr, int value)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  base_tile->gen_x = std::clamp(value, 1, 65536);
}

static int rna_Image_generated_height_get(PointerRNA *ptr)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  return base_tile->gen_y;
}

static void rna_Image_generated_height_set(PointerRNA *ptr, int value)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  base_tile->gen_y = std::clamp(value, 1, 65536);
}

static bool rna_Image_generated_float_get(PointerRNA *ptr)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  return (base_tile->gen_flag & IMA_GEN_FLOAT) != 0;
}

static void rna_Image_generated_float_set(PointerRNA *ptr, bool value)
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  if (value) {
    base_tile->gen_flag |= IMA_GEN_FLOAT;
  }
  else {
    base_tile->gen_flag &= ~IMA_GEN_FLOAT;
  }
}

void rna_Image_generated_color_get(PointerRNA *ptr, float values[4])
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  copy_v4_v4(values, base_tile->gen_color);
}

void rna_Image_generated_color_set(PointerRNA *ptr, const float values[4])
{
  Image *ima = static_cast<Image *>(ptr->data);
  ImageTile *base_tile = BKE_image_tile_get(ima, 0);
  for (uint i = 0; i < 4; i++) {
    base_tile->gen_color[i] = std::clamp(values[i], 0.0f, FLT_MAX);
  }
}

static void rna_Image_generated_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_FREE);
  DEG_id_tag_update(&ima->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
}

static void rna_Image_colormanage_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_COLORMANAGE);
  DEG_id_tag_update(&ima->id, 0);
  DEG_id_tag_update(&ima->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
  WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, &ima->id);
  WM_main_add_notifier(NC_IMAGE | NA_EDITED, &ima->id);
}

static void rna_Image_alpha_mode_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  /* When operating on a generated image, avoid re-generating when changing the alpha-mode
   * as it doesn't impact generated images, causing them to reload pixel data, see #82785. */
  if (ima->source == IMA_SRC_GENERATED) {
    return;
  }
  rna_Image_colormanage_update(bmain, scene, ptr);
}

static void rna_Image_views_format_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  ImBuf *ibuf;
  void *lock;

  BKE_image_views_init_from_scene(ima, scene);

  ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);

  if (ibuf) {
    BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_FREE);
  }

  BKE_image_release_ibuf(ima, ibuf, lock);
  DEG_id_tag_update(&ima->id, ID_RECALC_EDITORS | ID_RECALC_SOURCE);
}

static void rna_ImageUser_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ImageUser *iuser = static_cast<ImageUser *>(ptr->data);
  ID *id = ptr->owner_id;

  /* Without Auto Refresh the stored frame must be kept, nothing recomputes it afterwards. */
  if (scene != nullptr && (iuser->flag & IMA_ANIM_ALWAYS)) {
    BKE_image_user_frame_calc(nullptr, iuser, scene->r.cfra);
  }

  if (id) {
    if (GS(id->name) == ID_NT) {
      /* Special update for node-trees. */
      BKE_ntree_update_tag_image_user_changed(id_cast<bNodeTree *>(id), iuser);
      BKE_main_ensure_invariants(*bmain);
    }
    else {
      /* Update material or texture for render preview. */
      DEG_id_tag_update(id, 0);
      DEG_id_tag_update(id, ID_RECALC_EDITORS);
    }
  }
}

static void rna_ImageUser_relations_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_ImageUser_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static std::optional<std::string> rna_ImageUser_path(const PointerRNA *ptr)
{
  if (ptr->owner_id) {
    switch (GS(ptr->owner_id->name)) {
      case ID_OB:
      case ID_TE:
        return "image_user";
      case ID_NT:
        return rna_Node_ImageUser_path(ptr);
      case ID_CA:
        return rna_CameraBackgroundImage_image_or_movieclip_user_path(ptr);
      case ID_MA: {
        const Material *material = reinterpret_cast<Material *>(ptr->owner_id);
        const ImageUser *iuser = static_cast<ImageUser *>(ptr->data);

        if (!material->gp_style) {
          break;
        }

        if (material->gp_style->stroke_iuser == iuser) {
          return "grease_pencil.stroke_image_user";
        }
        if (material->gp_style->fill_iuser == iuser) {
          return "grease_pencil.fill_image_user";
        }
        break;
      }
      case ID_SCR: {
        const bScreen *screen = reinterpret_cast<bScreen *>(ptr->owner_id);
        const ImageUser *iuser = static_cast<ImageUser *>(ptr->data);

        for (const auto [area_index, area] : screen->areabase.enumerate()) {
          for (const auto [space_index, sl] : area.spacedata.enumerate()) {
            if (sl.spacetype == SPACE_IMAGE) {
              const SpaceImage *sima = reinterpret_cast<const SpaceImage *>(&sl);
              if (&sima->iuser == iuser) {
                return fmt::format("areas[{}].spaces[{}].image_user", area_index, space_index);
              }
            }
          }
        }
        return " ... image_user";
      }
      default:
        break;
    }
  }

  return "";
}

static void rna_Image_gpu_texture_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);

  BKE_image_free_gpu_texture_caches(ima);

  WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, &ima->id);
}

static Span<EnumPropertyItem> rna_Image_source_itemf(bContext * /*C*/,
                                                     PointerRNA *ptr,
                                                     PropertyRNA * /*prop*/,
                                                     Vector<EnumPropertyItem> &r_items)
{
  Image *ima = static_cast<Image *>(ptr->data);

  if (ima->source == IMA_SRC_VIEWER) {
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_VIEWER);
  }
  else {
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_FILE);
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_SEQUENCE);
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_MOVIE);
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_GENERATED);
    RNA_enum_items_add_value(r_items, image_source_items, IMA_SRC_TILED);
  }

  return r_items;
}

static int rna_Image_file_format_get(PointerRNA *ptr)
{
  Image *image = static_cast<Image *>(ptr->data);
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, nullptr, nullptr);
  int imtype = BKE_ftype_to_imtype(ibuf ? ibuf->ftype : IMB_FTYPE_NONE,
                                   ibuf ? &ibuf->foptions : nullptr);
  if (image->type == IMA_TYPE_MULTILAYER && imtype == R_IMF_IMTYPE_OPENEXR) {
    imtype = R_IMF_IMTYPE_MULTILAYER;
  }

  BKE_image_release_ibuf(image, ibuf, nullptr);

  return imtype;
}

static void rna_Image_file_format_set(PointerRNA *ptr, int value)
{
  Image *image = static_cast<Image *>(ptr->data);
  if (BKE_imtype_is_movie(value) == 0) { /* should be able to throw an error here */
    ImbFormatOptions options;
    eImbFileType ftype = BKE_imtype_to_ftype(value, &options);
    BKE_image_file_format_set(image, ftype, &options);
  }
}

static void rna_UDIMTile_size_get(PointerRNA *ptr, int *values)
{
  ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  Image *image = id_cast<Image *>(ptr->owner_id);

  ImageUser image_user;
  BKE_image_user_default(&image_user);
  image_user.tile = tile->tile_number;

  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, &image_user, &lock);
  if (ibuf) {
    values[0] = ibuf->x;
    values[1] = ibuf->y;
  }
  else {
    values[0] = 0;
    values[1] = 0;
  }

  BKE_image_release_ibuf(image, ibuf, lock);
}

static int rna_UDIMTile_channels_get(PointerRNA *ptr)
{
  ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  Image *image = id_cast<Image *>(ptr->owner_id);

  ImageUser image_user;
  BKE_image_user_default(&image_user);
  image_user.tile = tile->tile_number;

  int channels = 0;

  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, &image_user, &lock);
  if (ibuf) {
    channels = ibuf->channels;
  }

  BKE_image_release_ibuf(image, ibuf, lock);

  return channels;
}

static void rna_UDIMTile_label_get(PointerRNA *ptr, char *value)
{
  const ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  const Image *image = id_cast<Image *>(ptr->owner_id);

  /* Pass in a fixed size buffer as the value may be allocated based on the callbacks length. */
  char value_buf[sizeof(tile->label)];
  int len = BKE_image_tile_label(image, tile, value_buf);
  memcpy(value, value_buf, len + 1);
}

static int rna_UDIMTile_label_length(PointerRNA *ptr)
{
  const ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  const Image *image = id_cast<Image *>(ptr->owner_id);

  char label[sizeof(tile->label)];
  return BKE_image_tile_label(image, tile, label);
}

static void rna_UDIMTile_tile_number_set(PointerRNA *ptr, int value)
{
  ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  Image *image = id_cast<Image *>(ptr->owner_id);

  /* Check that no other tile already has that number. */
  ImageTile *cur_tile = BKE_image_tile_get(image, value);
  if (cur_tile == nullptr) {
    BKE_image_tile_reassign(image, tile, value);
  }
}

static void rna_UDIMTile_generated_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  ImageTile *tile = static_cast<ImageTile *>(ptr->data);

  /* If the tile is still marked as generated, then update the tile as requested. */
  if ((tile->gen_flag & IMA_GEN_TILE) != 0) {
    BKE_image_tile_fill(ima, tile);
  }
}

static int rna_Image_active_tile_index_get(PointerRNA *ptr)
{
  Image *image = static_cast<Image *>(ptr->data);
  return image->active_tile_index;
}

static void rna_Image_active_tile_index_set(PointerRNA *ptr, int value)
{
  Image *image = static_cast<Image *>(ptr->data);
  int num_tiles = image->tiles.count();

  image->active_tile_index = min_ii(value, num_tiles - 1);
}

static void rna_Image_active_tile_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Image *image = static_cast<Image *>(ptr->data);
  int num_tiles = image->tiles.count();

  *min = 0;
  *max = max_ii(0, num_tiles - 1);
}

static PointerRNA rna_Image_active_tile_get(PointerRNA *ptr)
{
  Image *image = static_cast<Image *>(ptr->data);
  ImageTile *tile = static_cast<ImageTile *>(
      BLI_findlink(&image->tiles, image->active_tile_index));

  return RNA_pointer_create_with_parent(*ptr, RNA_UDIMTile, tile);
}

static void rna_Image_active_tile_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Image *image = static_cast<Image *>(ptr->data);
  ImageTile *tile = static_cast<ImageTile *>(value.data);
  const int index = BLI_findindex(&image->tiles, tile);
  if (index != -1) {
    image->active_tile_index = index;
  }
}

static void rna_Image_layers_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Image *image = static_cast<Image *>(ptr->data);
  rna_iterator_listbase_begin(
      iter,
      ptr,
      const_cast<ListBaseT<ImageLayer> *>(&BKE_image_ensure_layers(image, nullptr)),
      nullptr);
}

static bool rna_Image_has_data_get(PointerRNA *ptr)
{
  Image *image = static_cast<Image *>(ptr->data);

  return BKE_image_has_loaded_ibuf(image);
}

static void rna_Image_size_get(PointerRNA *ptr, int *values)
{
  Image *im = static_cast<Image *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);
  if (ibuf) {
    values[0] = ibuf->x;
    values[1] = ibuf->y;
  }
  else {
    values[0] = 0;
    values[1] = 0;
  }

  BKE_image_release_ibuf(im, ibuf, lock);
}

static void rna_Image_resolution_get(PointerRNA *ptr, float *values)
{
  Image *im = static_cast<Image *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);
  if (ibuf) {
    values[0] = ibuf->meta.ppm[0];
    values[1] = ibuf->meta.ppm[1];
  }
  else {
    values[0] = 0;
    values[1] = 0;
  }

  BKE_image_release_ibuf(im, ibuf, lock);
}

static void rna_Image_resolution_set(PointerRNA *ptr, const float *values)
{
  Image *im = static_cast<Image *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);
  if (ibuf) {
    ibuf->meta.ppm[0] = values[0];
    ibuf->meta.ppm[1] = values[1];
  }

  BKE_image_release_ibuf(im, ibuf, lock);
}

static int rna_Image_depth_get(PointerRNA *ptr)
{
  Image *im = static_cast<Image *>(ptr->data);
  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);

  int depth = 0;
  if (!ibuf) {
    depth = 0;
  }
  else if (ibuf->float_data()) {
    depth = ibuf->color_mode_channels_get() * 8 * 4;
  }
  else {
    depth = ibuf->color_mode_channels_get() * 8;
  }

  BKE_image_release_ibuf(im, ibuf, lock);

  return depth;
}

static int rna_Image_frame_duration_get(PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  int duration = 1;

  if (!BKE_image_has_anim(ima)) {
    /* Ensure image has been loaded into memory and frame duration is known. */
    void *lock;
    ImBuf *ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);
    BKE_image_release_ibuf(ima, ibuf, lock);
  }

  if (BKE_image_has_anim(ima)) {
    MovieReader *anim = (ima->anims.first())->anim;
    if (anim) {
      duration = MOV_get_duration_frames(anim);
    }
  }

  return duration;
}

static int rna_Image_pixels_get_length(const PointerRNA *ptr, int length[RNA_MAX_ARRAY_DIMENSION])
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);

  if (ibuf) {
    length[0] = IMB_get_pixel_count(ibuf) * size_t(ibuf->channels);
  }
  else {
    length[0] = 0;
  }

  BKE_image_release_ibuf(ima, ibuf, lock);

  return length[0];
}

static void rna_Image_pixels_get(PointerRNA *ptr, float *values)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);

  if (ibuf) {
    const size_t size = IMB_get_pixel_count(ibuf) * size_t(ibuf->channels);

    if (ibuf->float_data()) {
      memcpy(values, ibuf->float_data(), sizeof(float) * size);
    }
    else {
      const uchar *byte_data = ibuf->byte_data();
      for (size_t i = 0; i < size; i++) {
        values[i] = byte_data[i] * (1.0f / 255.0f);
      }
    }
  }

  BKE_image_release_ibuf(ima, ibuf, lock);
}

static void rna_Image_pixels_set(PointerRNA *ptr, const float *values)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);
  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);

  if (ibuf) {
    const size_t size = IMB_get_pixel_count(ibuf) * size_t(ibuf->channels);

    if (float *float_data = ibuf->float_data_for_write()) {
      memcpy(float_data, values, sizeof(float) * size);
    }
    else {
      uchar *byte_data = ibuf->byte_data_for_write();
      for (size_t i = 0; i < size; i++) {
        byte_data[i] = unit_float_to_uchar_clamp(values[i]);
      }
    }

    /* NOTE: Do update from the set() because typically pixels.foreach_set() is used to update
     * the values, and it does not invoke the update(). */

    IMB_partial_update_mark_full(ibuf);
    IMB_mark_dirty(ibuf);
    WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, &ima->id);
  }

  BKE_image_release_ibuf(ima, ibuf, lock);
}

static int rna_Image_channels_get(PointerRNA *ptr)
{
  Image *im = static_cast<Image *>(ptr->data);
  ImBuf *ibuf;
  void *lock;
  int channels = 0;

  ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);
  if (ibuf) {
    channels = ibuf->channels;
  }

  BKE_image_release_ibuf(im, ibuf, lock);

  return channels;
}

static bool rna_Image_is_float_get(PointerRNA *ptr)
{
  Image *im = static_cast<Image *>(ptr->data);
  ImBuf *ibuf;
  void *lock;
  bool is_float = false;

  ibuf = BKE_image_acquire_ibuf(im, nullptr, &lock);
  if (ibuf) {
    is_float = ibuf->float_data() != nullptr;
  }

  BKE_image_release_ibuf(im, ibuf, lock);

  return is_float;
}

static PointerRNA rna_Image_packed_file_get(PointerRNA *ptr)
{
  Image *ima = id_cast<Image *>(ptr->owner_id);

  if (BKE_image_has_packedfile(ima)) {
    ImagePackedFile *imapf = ima->packedfiles.first();
    return RNA_pointer_create_with_parent(*ptr, RNA_PackedFile, imapf->packedfile);
  }
  return {};
}

/* Render slots are stored in the scene that owns the render result image. */
static ListBaseT<RenderSlot> *rna_Image_render_slots_list(PointerRNA *ptr)
{
  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  return scene ? &scene->runtime->render_slots.list : nullptr;
}

static void rna_Image_render_slots_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  ListBaseT<RenderSlot> *slots = rna_Image_render_slots_list(ptr);
  rna_iterator_listbase_begin(iter, ptr, reinterpret_cast<ListBase *>(slots), nullptr);
}

static void rna_RenderSlot_clear(ID *id, RenderSlot *slot, ImageUser * /*iuser*/)
{
  Image *image = id_cast<Image *>(id);
  Scene *scene = BKE_image_owner_scene(image);
  if (scene == nullptr) {
    return;
  }

  BKE_render_slot_clear(scene, BLI_findindex(&scene->runtime->render_slots.list, slot));

  WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, image);
}

static void rna_RenderSlot_name_set(PointerRNA *ptr, const char *value)
{
  RenderSlot *slot = ptr->data_as<RenderSlot>();
  STRNCPY_UTF8(slot->name, value);

  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  if (scene) {
    BKE_render_slot_unique_name(scene, slot);
  }
}

static bool rna_RenderSlot_has_result_get(PointerRNA *ptr)
{
  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  if (scene == nullptr) {
    return false;
  }
  return BKE_render_slot_has_result(scene,
                                    BLI_findindex(&scene->runtime->render_slots.list, ptr->data));
}

/* Only snapshots are named by the user. */
static int rna_RenderSlot_name_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  return (ptr->data_as<RenderSlot>()->flag & RENDER_SLOT_SNAPSHOT) ? PROP_EDITABLE : 0;
}

static RenderSlot *rna_RenderSlots_new(Image *image, ReportList *reports, const char *name)
{
  Scene *scene = BKE_image_owner_scene(image);
  if (scene == nullptr) {
    BKE_report(reports, RPT_ERROR, "Image does not have render slots");
    return nullptr;
  }
  RenderSlot *slot = BKE_render_slot_new_snapshot(scene, name);
  WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, image);
  return slot;
}

static PointerRNA rna_render_slots_active_get(PointerRNA *ptr)
{
  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  if (scene == nullptr) {
    return {};
  }
  RenderSlot *render_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));

  return RNA_pointer_create_with_parent(*ptr, RNA_RenderSlot, render_slot);
}

static void rna_render_slots_active_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  if (scene == nullptr || value.owner_id != ptr->owner_id) {
    return;
  }

  RenderSlot *slot = static_cast<RenderSlot *>(value.data);
  const int index = BLI_findindex(&scene->runtime->render_slots.list, slot);
  if (index != -1) {
    BKE_render_slot_set_active(scene, index);
  }
}

static int rna_render_slots_active_index_get(PointerRNA *ptr)
{
  const Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  return scene ? BKE_render_slot_active_index(scene) : 0;
}

static void rna_render_slots_active_index_set(PointerRNA *ptr, int value)
{
  Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  if (scene == nullptr) {
    return;
  }

  const int num_slots = BKE_render_slots_num(scene);
  BKE_render_slot_set_active(scene, std::clamp(value, 0, std::max(num_slots - 1, 0)));
}

static void rna_render_slots_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  const Scene *scene = BKE_image_owner_scene(id_cast<Image *>(ptr->owner_id));
  *min = 0;
  *max = scene ? max_ii(0, BKE_render_slots_num(scene) - 1) : 0;
}

static ImageTile *rna_UDIMTile_new(Image *image, int tile_number, const char *label)
{
  ImageTile *tile = BKE_image_tile_add(image, tile_number, label);

  WM_main_add_notifier(NC_IMAGE | ND_DRAW, nullptr);

  return tile;
}

static void rna_UDIMTile_remove(Image *image, PointerRNA *ptr)
{
  ImageTile *tile = static_cast<ImageTile *>(ptr->data);
  BKE_image_tile_remove(image, tile);

  WM_main_add_notifier(NC_IMAGE | ND_DRAW, nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_imageuser(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ImageUser");
  srna.label("Image User")
      .description("Parameters defining how an Image data-block is used by another data-block")
      .path_func("rna_ImageUser_path");

  RNA_define_lib_overridable(true);

  srna.add_bool("use_auto_refresh")
      .sdna("flag", IMA_ANIM_ALWAYS)
      .label("Auto Refresh")
      .description("Always refresh image on frame changes")
      .update("rna_ImageUser_relations_update")
      .animatable(false);

  srna.add_int("frame_current", PROP_TIME)
      .sdna("framenr")
      .range(MINAFRAME, MAXFRAME)
      .label("Current Frame")
      .description("Current frame number in image sequence or movie");

  /* animation */
  srna.add_bool("use_cyclic")
      .sdna("cycl")
      .label("Cyclic")
      .description("Cycle the images in the movie")
      .update("rna_ImageUser_update")
      .animatable(false);

  srna.add_int("frame_duration")
      .sdna("frames")
      .range(0, MAXFRAMEF)
      .label("Frames")
      .description("Number of images of a movie to use")
      .update("rna_ImageUser_update")
      .animatable(false);

  srna.add_int("frame_offset")
      .sdna("offset")
      .label("Offset")
      .description("Offset the number of the frame to use in the animation")
      .update("rna_ImageUser_update");

  srna.add_int("frame_start", PROP_TIME)
      .sdna("sfra")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Start Frame")
      .description("Global starting frame of the movie/sequence, assuming first picture has a #1")
      .update("rna_ImageUser_update")
      .animatable(false);

  srna.add_int("multilayer_layer", PROP_UNSIGNED)
      .sdna("layer")
      .editable(false) /* image_multi_cb */
      .label("Layer")
      .description("Layer in multilayer image")
      .deprecated("Use layer_name instead, this is no longer updated", 504, 600);

  srna.add_int("multilayer_pass", PROP_UNSIGNED)
      .sdna("pass")
      .editable(false) /* image_multi_cb */
      .label("Pass")
      .description("Pass in multilayer image")
      .deprecated("Use pass_name instead, this index is no longer updated", 504, 600);

  srna.add_int("multilayer_view", PROP_UNSIGNED)
      .sdna("view")
      .editable(false) /* image_multi_cb */
      .label("View")
      .description("View in multilayer image");

  srna.add_string("layer_name")
      .sdna("layer_name")
      .label("Layer Name")
      .description("Name of the selected layer in a multilayer image, the first layer if empty")
      .update("rna_ImageUser_update");

  srna.add_string("pass_name")
      .sdna("pass_name")
      .label("Pass Name")
      .description("Name of the selected pass in a multilayer image, the default pass if empty")
      .update("rna_ImageUser_update");

  srna.add_int("tile", PROP_UNSIGNED)
      .sdna("tile")
      .animatable(false)
      .label("Tile")
      .description("Tile in tiled image");

  RNA_define_lib_overridable(false);
}

/* image.packed_files */
static void rna_def_image_packed_files(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ImagePackedFile");
  srna.sdna("ImagePackedFile");

  srna.add_pointer("packed_file").sdna("packedfile").label("Packed File").editable(false);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .path_supports_blend_relative()
      .name_property();

  srna.add_int("view").sdna("view").label("View Index").editable(false);

  srna.add_int("tile_number").sdna("tile_number").label("Tile Number").editable(false);

  RNA_api_image_packed_file(srna);
}

static void rna_def_render_slot(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RenderSlot");
  srna.label("Render Slot").description("Parameters defining the render slot");

  srna.add_string("name")
      .sdna("name")
      .funcs(nullptr, nullptr, "rna_RenderSlot_name_set")
      .editable_func("rna_RenderSlot_name_editable")
      .label("Name")
      .description("Render slot name, editable for snapshots")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_bool("is_snapshot")
      .sdna("flag", RENDER_SLOT_SNAPSHOT)
      .editable(false)
      .label("Snapshot")
      .description("Render kept regardless of the number of previous renders to keep");

  srna.add_bool("is_animation")
      .sdna("flag", RENDER_SLOT_ANIMATION)
      .editable(false)
      .label("Animation")
      .description("Show animation rendering output");

  srna.add_bool("has_result")
      .funcs("rna_RenderSlot_has_result_get")
      .editable(false)
      .label("Has Result")
      .description(
          "The slot has a render result, or for the animation slot, output files to look up");

  rna::FunctionBuilder func = srna.add_function("clear", "rna_RenderSlot_clear");
  func.use_self_id().description("Clear the render slot");
  func.add_pointer("iuser").struct_type("ImageUser").label("ImageUser").required();
}

static void rna_def_render_slots(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("RenderSlots");
  rna::StructBuilder srna = rna::add_struct(brna, "RenderSlots");
  srna.sdna("Image").label("Render Layers").description("Collection of render layers");

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_render_slots_active_index_get",
             "rna_render_slots_active_index_set",
             "rna_render_slots_active_index_range")
      .label("Active")
      .description("Active render slot of the image")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_pointer("active")
      .struct_type("RenderSlot")
      .funcs("rna_render_slots_active_get", "rna_render_slots_active_set")
      .editable()
      .label("Active")
      .description("Active render slot of the image")
      .update(NC_IMAGE | ND_DISPLAY);

  rna::FunctionBuilder func = srna.add_function("new", "rna_RenderSlots_new");
  func.use_reports().description(
      "Add an empty snapshot render slot. Rendering while it is active renders into it");
  func.add_string("name").label("Name").description("New name for the render slot");
  func.add_pointer("result")
      .struct_type("RenderSlot")
      .label("")
      .description("Newly created render slot")
      .never_null()
      .function_return();
}

static void rna_def_udim_tile(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UDIMTile");
  srna.sdna("ImageTile").label("UDIM Tile").description("Properties of the UDIM tile");

  srna.add_string("label")
      .sdna("label")
      .label("Label")
      .description("Tile label")
      .funcs("rna_UDIMTile_label_get", "rna_UDIMTile_label_length")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_int("number")
      .sdna("tile_number")
      .label("Number")
      .description("Number of the position that this tile covers")
      .funcs(nullptr, "rna_UDIMTile_tile_number_set")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_int_array("size", 2, PROP_XYZ)
      .label("Size")
      .description(
          "Width and height of the tile buffer in pixels, zero when image data cannot be loaded")
      .soft_range(0, 0)
      .subtype(PROP_PIXEL)
      .funcs("rna_UDIMTile_size_get")
      .editable(false);

  srna.add_int("channels", PROP_UNSIGNED)
      .funcs("rna_UDIMTile_channels_get")
      .label("Channels")
      .description("Number of channels in the tile pixels buffer")
      .editable(false);

  /* Generated tile information. */
  srna.add_enum("generated_type")
      .sdna("gen_type")
      .items(rna_enum_image_generated_type_items)
      .label("Generated Type")
      .description("Generated image type")
      .update(NC_IMAGE | ND_DISPLAY, "rna_UDIMTile_generated_update")
      .animatable(false);

  srna.add_int("generated_width", PROP_PIXEL)
      .sdna("gen_x")
      .proportional()
      .range(1, 65536)
      .label("Generated Width")
      .description("Generated image width")
      .update(NC_IMAGE | ND_DISPLAY, "rna_UDIMTile_generated_update")
      .animatable(false);

  srna.add_int("generated_height", PROP_PIXEL)
      .sdna("gen_y")
      .proportional()
      .range(1, 65536)
      .label("Generated Height")
      .description("Generated image height")
      .update(NC_IMAGE | ND_DISPLAY, "rna_UDIMTile_generated_update")
      .animatable(false);

  srna.add_bool("use_generated_float")
      .sdna("gen_flag", IMA_GEN_FLOAT)
      .label("Float Buffer")
      .description("Generate floating-point buffer")
      .update(NC_IMAGE | ND_DISPLAY, "rna_UDIMTile_generated_update")
      .animatable(false);

  srna.add_bool("is_generated_tile")
      .sdna("gen_flag", IMA_GEN_TILE)
      .label("Is Generated Tile")
      .description("Is this image tile generated")
      .editable(false);

  srna.add_float_array("generated_color", 4, PROP_COLOR_GAMMA)
      .sdna("gen_color")
      .label("Color")
      .description("Fill color for the generated image")
      .update(NC_IMAGE | ND_DISPLAY, "rna_UDIMTile_generated_update")
      .animatable(false);
}

static void rna_def_udim_tiles(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("UDIMTiles");
  rna::StructBuilder srna = rna::add_struct(brna, "UDIMTiles");
  srna.sdna("Image").label("UDIM Tiles").description("Collection of UDIM tiles");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_tile_index")
      .funcs("rna_Image_active_tile_index_get",
             "rna_Image_active_tile_index_set",
             "rna_Image_active_tile_index_range")
      .label("Active Tile Index")
      .description("Active index in tiles array");

  srna.add_pointer("active")
      .struct_type("UDIMTile")
      .funcs("rna_Image_active_tile_get", "rna_Image_active_tile_set")
      .editable()
      .never_null()
      .label("Active Image Tile")
      .description("Active Image Tile");

  rna::FunctionBuilder func = srna.add_function("new", "rna_UDIMTile_new");
  func.description("Add a tile to the image");
  func.add_int("tile_number")
      .label("")
      .description("Number of the newly created tile")
      .default_value(1)
      .range(1, INT_MAX)
      .soft_range(1, 100)
      .required();
  func.add_string("label").label("").description("Optional label for the tile");
  func.add_pointer("result")
      .struct_type("UDIMTile")
      .label("")
      .description("Newly created image tile")
      .function_return();

  func = srna.add_function("get", "BKE_image_tile_get");
  func.description("Get a tile based on its tile number");
  func.add_int("tile_number")
      .label("")
      .description("Number of the tile")
      .range(0, INT_MAX)
      .soft_range(0, 100)
      .required();
  func.add_pointer("result")
      .struct_type("UDIMTile")
      .label("")
      .description("The tile")
      .function_return();

  func = srna.add_function("remove", "rna_UDIMTile_remove");
  func.description("Remove an image tile");
  func.add_pointer("tile")
      .struct_type("UDIMTile")
      .label("")
      .description("Image tile to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_image_pass(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ImagePass");
  srna.sdna("ImagePass").label("Image Pass").description("Single pass within an image layer");

  srna.add_string("name")
      .sdna("name")
      .editable(false)
      .label("Name")
      .description("Name of the pass")
      .name_property();

  srna.add_int("channels", PROP_UNSIGNED)
      .sdna("channels_num")
      .editable(false)
      .label("Channels")
      .description("Number of channels in the pass");

  srna.add_string("channel_ids")
      .sdna("chan_id")
      .editable(false)
      .label("Channel IDs")
      .description("Per-channel identifiers of the pass");
}

static void rna_def_image_layer(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ImageLayer");
  srna.sdna("ImageLayer")
      .label("Image Layer")
      .description("Layer of an image, containing one or more passes");

  srna.add_string("name")
      .sdna("name")
      .editable(false)
      .label("Name")
      .description("Name of the layer")
      .name_property();

  srna.add_collection("passes")
      .sdna("passes")
      .struct_type("ImagePass")
      .label("Passes")
      .description("Passes of the layer");
}

static void rna_def_image(BlenderRNA *brna)
{
  PropertyRNA *prop;
  static const EnumPropertyItem prop_type_items[] = {
      {IMA_TYPE_IMAGE, "IMAGE", 0, "Image", ""},
      {IMA_TYPE_MULTILAYER, "MULTILAYER", 0, "Multilayer", ""},
      {IMA_TYPE_UV_TEST, "UV_TEST", 0, "UV Test", ""},
      {IMA_TYPE_R_RESULT, "RENDER_RESULT", 0, "Render Result", ""},
      {IMA_TYPE_COMPOSITE, "COMPOSITING", 0, "Compositing", ""},
  };
  static const EnumPropertyItem alpha_mode_items[] = {
      {IMA_ALPHA_STRAIGHT,
       "STRAIGHT",
       0,
       "Straight",
       "Store RGB and alpha channels separately with alpha acting as a mask, also known as "
       "unassociated alpha. Commonly used by image editing applications and file formats like "
       "PNG."},
      {IMA_ALPHA_PREMUL,
       "PREMUL",
       0,
       "Premultiplied",
       "Store RGB channels with alpha multiplied in, also known as associated alpha. The natural "
       "format for renders and used by file formats like OpenEXR."},
      {IMA_ALPHA_CHANNEL_PACKED,
       "CHANNEL_PACKED",
       0,
       "Channel Packed",
       "Different images are packed in the RGB and alpha channels, and they should not "
       "affect each other. Channel packing is commonly used by game engines to save memory."},
      {IMA_ALPHA_IGNORE,
       "NONE",
       0,
       "None",
       "Ignore alpha channel from the file and make image fully opaque"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Image", "ID");
  srna.label("Image")
      .description("Image data-block referencing an external or packed image")
      .icon(ICON_IMAGE_DATA);

  srna.add_string("filepath", PROP_FILEPATH)
      .overridable_library()
      .sdna("filepath")
      .path_supports_blend_relative()
      .label("File Name")
      .description("Image/Movie file name")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_reload_update");

  /* eek. this is horrible but needed so we can save to a new name without blanking the data :( */
  srna.add_string("filepath_raw", PROP_FILEPATH)
      .sdna("filepath")
      .path_supports_blend_relative()
      .label("File Name")
      .description("Image/Movie file name (without data refreshing)");

  srna.add_enum("file_format")
      .items(rna_enum_image_type_all_items)
      .funcs("rna_Image_file_format_get", "rna_Image_file_format_set")
      .label("File Format")
      .description("Format used for re-saving this file");

  srna.add_enum("source")
      .items(image_source_items)
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .funcs(nullptr, "rna_Image_source_set", "rna_Image_source_itemf")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Source")
      .description("Where the image comes from")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_enum("type")
      .items(prop_type_items)
      .editable(false)
      .label("Type")
      .description("How to generate the image")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_pointer("packed_file")
      .struct_type("PackedFile")
      .sdna("packedfile")
      .funcs("rna_Image_packed_file_get")
      .label("Packed File")
      .description("First packed file of the image");

  srna.add_collection("packed_files")
      .sdna("packedfiles")
      .struct_type("ImagePackedFile")
      .editable(false)
      .label("Packed Files")
      .description("Collection of packed images");

  srna.add_bool("use_view_as_render")
      .overridable_library()
      .sdna("flag", IMA_VIEW_AS_RENDER)
      .label("View as Render")
      .description(
          "Apply render part of display transformation when displaying this image on the screen")
      .update(NC_IMAGE | ND_DISPLAY);

  srna.add_bool("use_deinterlace")
      .overridable_library()
      .sdna("flag", IMA_DEINTERLACE)
      .label("Deinterlace")
      .description("Deinterlace movie file on load")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_reload_update");

  srna.add_bool("use_multiview")
      .overridable_library()
      .sdna("flag", IMA_USE_VIEWS)
      .label("Use Multi-View")
      .description("Use Multiple Views (when available)")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_views_format_update");

  srna.add_bool("is_stereo_3d")
      .overridable_library()
      .funcs("rna_Image_is_stereo_3d_get")
      .label("Stereo 3D")
      .description("Image has left and right views")
      .editable(false);

  srna.add_bool("is_multiview")
      .overridable_library()
      .funcs("rna_Image_is_multiview_get")
      .label("Multiple Views")
      .description("Image has more than one view")
      .editable(false);

  srna.add_bool("is_dirty")
      .overridable_library()
      .funcs("rna_Image_dirty_get")
      .editable(false)
      .label("Dirty")
      .description("Image has changed and is not saved");

  /* generated image (image_generated_change_cb) */
  srna.add_enum("generated_type")
      .sdna("gen_type")
      .items(rna_enum_image_generated_type_items)
      .label("Generated Type")
      .description("Generated image type")
      .funcs("rna_Image_generated_type_get", "rna_Image_generated_type_set")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_generated_update")
      .animatable(false);

  srna.add_int("generated_width", PROP_PIXEL)
      .sdna("gen_x")
      .proportional()
      .range(1, 65536)
      .label("Generated Width")
      .description("Generated image width")
      .funcs("rna_Image_generated_width_get", "rna_Image_generated_width_set")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_generated_update")
      .animatable(false);

  srna.add_int("generated_height", PROP_PIXEL)
      .sdna("gen_y")
      .proportional()
      .range(1, 65536)
      .label("Generated Height")
      .description("Generated image height")
      .funcs("rna_Image_generated_height_get", "rna_Image_generated_height_set")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_generated_update")
      .animatable(false);

  srna.add_bool("use_generated_float")
      .sdna("gen_flag", IMA_GEN_FLOAT)
      .label("Float Buffer")
      .description("Generate floating-point buffer")
      .funcs("rna_Image_generated_float_get", "rna_Image_generated_float_set")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_generated_update")
      .animatable(false);

  srna.add_float_array("generated_color", 4, PROP_COLOR_GAMMA)
      .sdna("gen_color")
      .label("Color")
      .description("Fill color for the generated image")
      .funcs("rna_Image_generated_color_get", "rna_Image_generated_color_set")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_generated_update")
      .animatable(false);

  srna.add_float_array("display_aspect", 2, PROP_XYZ)
      .overridable_library()
      .sdna("aspx")
      .range(0.1f, FLT_MAX)
      .soft_range(0.1f, 5000.0f)
      .step(1)
      .precision(2)
      .label("Display Aspect")
      .description("Display Aspect for this image, does not affect rendering")
      .update(NC_IMAGE | ND_DISPLAY);

  prop = srna.add_collection("render_slots")
             .struct_type("RenderSlot")
             .funcs("rna_Image_render_slots_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .label("Render Slots")
             .description("Render slots of the image");
  rna_def_render_slots(brna, prop);

  prop = srna.add_collection("tiles")
             .struct_type("UDIMTile")
             .sdna("tiles")
             .label("Image Tiles")
             .description("Tiles of the image");
  rna_def_udim_tiles(brna, prop);

  srna.add_collection("layers")
      .struct_type("ImageLayer")
      .funcs("rna_Image_layers_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .label("Layers")
      .description("Layers and passes of the image");

  srna.add_bool("has_data")
      .funcs("rna_Image_has_data_get")
      .editable(false)
      .label("Has Data")
      .description("True if the image data is loaded into memory");

  srna.add_int("depth", PROP_UNSIGNED)
      .funcs("rna_Image_depth_get")
      .label("Depth")
      .description("Image bit depth")
      .editable(false);

  srna.add_int_array("size", 2, PROP_XYZ)
      .label("Size")
      .description(
          "Width and height of the image buffer in pixels, zero when image data cannot be loaded")
      .soft_range(0, 0)
      .subtype(PROP_PIXEL)
      .funcs("rna_Image_size_get")
      .editable(false);

  srna.add_float_array("resolution", 2, PROP_XYZ)
      .label("Resolution")
      .description("X/Y pixels per meter, for the image buffer")
      .soft_range(0, 0)
      .step(1)
      .overridable_library()
      .funcs("rna_Image_resolution_get", "rna_Image_resolution_set");

  srna.add_int("frame_duration", PROP_UNSIGNED)
      .funcs("rna_Image_frame_duration_get")
      .label("Duration")
      .description("Duration (in frames) of the image (1 when not a video/sequence)")
      .editable(false);

  /* NOTE: About pixels/channels/is_float:
   * These properties describe how the image is stored internally (inside of ImBuf),
   * not how it was saved to disk or how it'll be saved on disk.
   */
  srna.add_float_array("pixels", 0)
      .label("Pixels")
      .description("Image buffer pixels in floating-point values")
      .dynamic("rna_Image_pixels_get_length")
      .funcs("rna_Image_pixels_get", "rna_Image_pixels_set");

  srna.add_int("channels", PROP_UNSIGNED)
      .funcs("rna_Image_channels_get")
      .label("Channels")
      .description("Number of channels in pixels buffer")
      .editable(false);

  srna.add_bool("is_float")
      .funcs("rna_Image_is_float_get")
      .editable(false)
      .label("Is Float")
      .description("True if this image is stored in floating-point buffer");

  srna.add_pointer("colorspace_settings")
      .never_null()
      .sdna("colorspace_settings")
      .struct_type("ColorManagedInputColorspaceSettings")
      .label("Color Space Settings")
      .description("Input color space settings");

  srna.add_enum("alpha_mode")
      .overridable_library()
      .items(alpha_mode_items)
      .label("Alpha Mode")
      .description(
          "Representation of alpha in the image file, to convert to and from "
          "when saving and loading the image")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_alpha_mode_update");

  srna.add_bool("use_half_precision")
      .sdna_negative("flag", IMA_HIGH_BITDEPTH)
      .label("Half Float Precision")
      .description(
          "Use 16 bits per channel to lower the memory usage during rendering."
          "\nNote: Not supported by Cycles")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_gpu_texture_update");

  srna.add_int("seam_margin")
      .label("Seam Margin")
      .description(
          "Margin to take into account when fixing UV seams during painting. Higher "
          "number would improve seam-fixes for mipmaps, but decreases performance.")
      .soft_range(1, 100);

  /* multiview */
  srna.add_enum("views_format")
      .overridable_library()
      .sdna("views_format")
      .items(rna_enum_views_format_items)
      .label("Views Format")
      .description("Mode to load image views")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Image_views_format_update");

  srna.add_pointer("stereo_3d_format")
      .sdna("stereo3d_format")
      .never_null()
      .struct_type("Stereo3dFormat")
      .label("Stereo 3D Format")
      .description("Settings for stereo 3d");

  RNA_api_image(srna);
}

void RNA_def_image(BlenderRNA *brna)
{
  rna_def_render_slot(brna);
  rna_def_udim_tile(brna);
  rna_def_image_pass(brna);
  rna_def_image_layer(brna);
  rna_def_image(brna);
  rna_def_imageuser(brna);
  rna_def_image_packed_files(brna);
}

}  // namespace blender

#endif
