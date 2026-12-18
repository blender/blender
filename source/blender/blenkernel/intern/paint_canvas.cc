/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include "BLI_listbase.hh"
#include "BLI_string.hh"

#include "DNA_brush_types.h"
#include "DNA_material_types.h"
#include "DNA_mesh_types.h"
#include "DNA_scene_types.h"

#include "BKE_attribute.hh"
#include "BKE_image.hh"
#include "BKE_material.hh"
#include "BKE_mesh.hh"
#include "BKE_paint.hh"

#include "IMB_imbuf_types.hh"

#include <sstream>

namespace blender {

namespace bke::paint::canvas {
static TexPaintSlot *get_active_slot(Object *ob)
{
  Material *mat = BKE_object_material_get(ob, ob->actcol);
  if (mat == nullptr) {
    return nullptr;
  }
  if (mat->texpaintslot == nullptr) {
    return nullptr;
  }
  if (mat->paint_active_slot >= mat->tot_slots) {
    return nullptr;
  }

  TexPaintSlot *slot = &mat->texpaintslot[mat->paint_active_slot];
  return slot;
}

}  // namespace bke::paint::canvas

using namespace blender::bke::paint::canvas;

std::optional<CanvasImageData> BKE_paint_canvas_image_get(const ImagePaintSettings &settings,
                                                          Object &object)
{
  if (settings.mode == PAINT_CANVAS_SOURCE_MATERIAL) {
    TexPaintSlot *slot = get_active_slot(&object);
    if (slot == nullptr || slot->ima == nullptr) {
      return std::nullopt;
    }
    return std::make_optional<CanvasImageData>(
        CanvasImageData{slot->ima, slot->image_user, eImagePaint_Interpolation(slot->interp)});
  }
  if (settings.mode == PAINT_CANVAS_SOURCE_IMAGE) {
    if (settings.canvas == nullptr) {
      return std::nullopt;
    }
    return std::make_optional<CanvasImageData>(
        CanvasImageData{settings.canvas, ImageUser{}, settings.interp});
  }
  return std::nullopt;
}

static bool has_uv_map_attribute(const Mesh &mesh, const StringRef name)
{
  return bke::mesh::is_uv_map(mesh.attributes().lookup_meta_data(name));
}

std::optional<StringRef> BKE_paint_canvas_uvmap_name_get(const ImagePaintSettings &settings,
                                                         Object *ob)
{
  switch (settings.mode) {
    case PAINT_CANVAS_SOURCE_IMAGE: {
      /* Use active uv map of the object. */
      if (ob->type != OB_MESH) {
        return std::nullopt;
      }

      const Mesh *mesh = id_cast<Mesh *>(ob->data);
      if (!has_uv_map_attribute(*mesh, mesh->active_uv_map_name())) {
        return std::nullopt;
      }
      return mesh->active_uv_map_name();
    }
    case PAINT_CANVAS_SOURCE_MATERIAL: {
      /* Use uv map of the canvas. */
      TexPaintSlot *slot = get_active_slot(ob);
      if (slot == nullptr) {
        break;
      }

      if (ob->type != OB_MESH) {
        return std::nullopt;
      }

      if (slot->uvname == nullptr) {
        return std::nullopt;
      }

      const Mesh *mesh = id_cast<Mesh *>(ob->data);
      if (!has_uv_map_attribute(*mesh, slot->uvname)) {
        return std::nullopt;
      }
      return slot->uvname;
    }
  }
  return std::nullopt;
}

std::string BKE_paint_canvas_key_get(ImagePaintSettings &settings, Object *ob)
{
  std::stringstream ss;
  ss << "UV_MAP:" << BKE_paint_canvas_uvmap_name_get(settings, ob).value_or("");
  const Brush *brush = settings.paint.brush;
  const bool is_mask_brush = brush && brush->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_MASK;

  Image *image = nullptr;
  ImageUser tile_user;

  if (is_mask_brush) {
    image = settings.stencil;
    tile_user = ImageUser{};
  }
  else if (std::optional<CanvasImageData> canvas_image_data = BKE_paint_canvas_image_get(settings,
                                                                                         *ob))
  {
    image = canvas_image_data->image;

    if (std::holds_alternative<ImageUser *>(canvas_image_data->image_user)) {
      tile_user = *std::get<ImageUser *>(canvas_image_data->image_user);
    }
    else {
      tile_user = std::get<ImageUser>(canvas_image_data->image_user);
    }
  }

  if (image) {
    ss << ",SEAM_MARGIN:" << image->seam_margin;
    for (ImageTile &image_tile : image->tiles) {
      tile_user.tile = image_tile.tile_number;
      ImBuf *image_buffer = BKE_image_acquire_ibuf(image, &tile_user, nullptr);
      if (!image_buffer) {
        continue;
      }
      ss << ",TILE_" << image_tile.tile_number;
      ss << "(" << image_buffer->x << "," << image_buffer->y << ")";
      BKE_image_release_ibuf(image, image_buffer, nullptr);
    }
  }

  return ss.str();
}

}  // namespace blender
