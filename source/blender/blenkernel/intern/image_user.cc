/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Image users: the frame, layer, pass and file path they use, and walking all of them.
 */

#include <mutex>

#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"

#include "DNA_camera_types.h"
#include "DNA_image_types.h"
#include "DNA_light_types.h"
#include "DNA_material_types.h"
#include "DNA_node_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"
#include "DNA_screen_types.h"
#include "DNA_space_types.h"
#include "DNA_texture_types.h"
#include "DNA_windowmanager_types.h"
#include "DNA_world_types.h"

#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_image_render.hh"
#include "BKE_image_tiles.hh"
#include "BKE_main.hh"
#include "BKE_node.hh"
#include "BKE_node_legacy_types.hh"
#include "BKE_node_runtime.hh"
#include "BKE_wm_runtime.hh"
#include "BKE_workspace.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

#include "GPU_material.hh"

#include "image_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Walk Users
 * \{ */

static void image_walk_ntree_all_users(
    bNodeTree *ntree,
    ID *id,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  switch (ntree->type) {
    case NTREE_SHADER:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id) {
          if (node->type_legacy == SH_NODE_TEX_IMAGE) {
            NodeTexImage *tex = static_cast<NodeTexImage *>(node->storage);
            Image *ima = id_cast<Image *>(node->id);
            callback(ima, id, &tex->iuser, customdata);
          }
          if (node->type_legacy == SH_NODE_TEX_ENVIRONMENT) {
            NodeTexImage *tex = static_cast<NodeTexImage *>(node->storage);
            Image *ima = id_cast<Image *>(node->id);
            callback(ima, id, &tex->iuser, customdata);
          }
        }
      }
      break;
    case NTREE_TEXTURE:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id && node->type_legacy == TEX_NODE_IMAGE) {
          Image *ima = id_cast<Image *>(node->id);
          ImageUser *iuser = static_cast<ImageUser *>(node->storage);
          callback(ima, id, iuser, customdata);
        }
      }
      break;
    case NTREE_COMPOSIT:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id && node->type_legacy == CMP_NODE_IMAGE) {
          Image *ima = id_cast<Image *>(node->id);
          ImageUser *iuser = static_cast<ImageUser *>(node->storage);
          callback(ima, id, iuser, customdata);
        }
        if (node->type_legacy == CMP_NODE_CRYPTOMATTE) {
          CMPNodeCryptomatteSource source = static_cast<CMPNodeCryptomatteSource>(node->custom1);
          if (source == CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE) {
            Image *image = id_cast<Image *>(node->id);
            ImageUser *image_user = &static_cast<NodeCryptomatte *>(node->storage)->iuser;
            callback(image, id, image_user, customdata);
          }
        }
      }
      break;
    case NTREE_GEOMETRY:
    case NTREE_CUSTOM:
    case NTREE_UNDEFINED:
      break;
  }
}

static void image_walk_gpu_materials(
    ID *id,
    ListBaseT<LinkData> *gpu_materials,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  for (LinkData &link : *gpu_materials) {
    GPUMaterial *gpu_material = static_cast<GPUMaterial *>(link.data);
    ListBaseT<GPUMaterialTexture> textures = GPU_material_textures(gpu_material);
    for (GPUMaterialTexture &gpu_material_texture : textures) {
      if (gpu_material_texture.iuser_available) {
        callback(gpu_material_texture.ima, id, &gpu_material_texture.iuser, customdata);
      }
    }
  }
}

static void image_walk_id_all_users(
    ID *id,
    bool skip_nested_nodes,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  switch (GS(id->name)) {
    case ID_OB: {
      Object *ob = id_cast<Object *>(id);
      if (ob->empty_drawtype == OB_EMPTY_IMAGE && ob->data) {
        callback(id_cast<Image *>(ob->data), &ob->id, ob->iuser, customdata);
      }
      break;
    }
    case ID_MA: {
      Material *ma = id_cast<Material *>(id);
      if (ma->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(ma->nodetree, &ma->id, customdata, callback);
      }
      image_walk_gpu_materials(id, &ma->gpumaterial, customdata, callback);
      break;
    }
    case ID_LA: {
      Light *light = id_cast<Light *>(id);
      if (light->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(light->nodetree, &light->id, customdata, callback);
      }
      break;
    }
    case ID_WO: {
      World *world = id_cast<World *>(id);
      if (world->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(world->nodetree, &world->id, customdata, callback);
      }
      image_walk_gpu_materials(id, &world->gpumaterial, customdata, callback);
      break;
    }
    case ID_TE: {
      Tex *tex = id_cast<Tex *>(id);
      if (tex->type == TEX_IMAGE && tex->ima) {
        callback(tex->ima, &tex->id, &tex->iuser, customdata);
      }
      if (tex->nodetree && tex->use_nodes && !skip_nested_nodes) {
        image_walk_ntree_all_users(tex->nodetree, &tex->id, customdata, callback);
      }
      break;
    }
    case ID_NT: {
      bNodeTree *ntree = id_cast<bNodeTree *>(id);
      image_walk_ntree_all_users(ntree, &ntree->id, customdata, callback);
      break;
    }
    case ID_CA: {
      Camera *cam = id_cast<Camera *>(id);
      for (CameraBGImage &bgpic : cam->bg_images) {
        callback(bgpic.ima, &cam->id, &bgpic.iuser, customdata);
      }
      break;
    }
    case ID_WM: {
      wmWindowManager *wm = id_cast<wmWindowManager *>(id);
      for (wmWindow &win : wm->windows) {
        const bScreen *screen = BKE_workspace_active_screen_get(win.workspace_hook);

        for (ScrArea &area : screen->areabase) {
          if (area.spacetype == SPACE_IMAGE) {
            SpaceImage *sima = area.spacedata.first_as<SpaceImage>();
            callback(BKE_image_space_image_get(sima), nullptr, &sima->iuser, customdata);
          }
        }
      }
      break;
    }
    default:
      break;
  }
}

void BKE_image_walk_all_users(
    const Main *mainp,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  for (Scene *scene = mainp->scenes.first(); scene; scene = static_cast<Scene *>(scene->id.next)) {
    image_walk_id_all_users(&scene->id, false, customdata, callback);
  }

  for (Object *ob = mainp->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    image_walk_id_all_users(&ob->id, false, customdata, callback);
  }

  for (bNodeTree *ntree = mainp->nodetrees.first(); ntree;
       ntree = static_cast<bNodeTree *>(ntree->id.next))
  {
    image_walk_id_all_users(&ntree->id, false, customdata, callback);
  }

  for (Material *ma = mainp->materials.first(); ma; ma = static_cast<Material *>(ma->id.next)) {
    image_walk_id_all_users(&ma->id, false, customdata, callback);
  }

  for (Light *light = mainp->lights.first(); light; light = static_cast<Light *>(light->id.next)) {
    image_walk_id_all_users(&light->id, false, customdata, callback);
  }

  for (World *world = mainp->worlds.first(); world; world = static_cast<World *>(world->id.next)) {
    image_walk_id_all_users(&world->id, false, customdata, callback);
  }

  for (Tex *tex = mainp->textures.first(); tex; tex = static_cast<Tex *>(tex->id.next)) {
    image_walk_id_all_users(&tex->id, false, customdata, callback);
  }

  for (Camera *cam = mainp->cameras.first(); cam; cam = static_cast<Camera *>(cam->id.next)) {
    image_walk_id_all_users(&cam->id, false, customdata, callback);
  }
  /* Only ever 1 `wm`. */
  for (wmWindowManager *wm = mainp->wm.first(); wm;
       wm = static_cast<wmWindowManager *>(wm->id.next))
  {
    image_walk_id_all_users(&wm->id, false, customdata, callback);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Users
 * \{ */

void BKE_imageuser_default(ImageUser *iuser)
{
  *iuser = ImageUser{};
  iuser->frames = 100;
  iuser->sfra = 1;
}

void image_user_init(Image *ima, ImageUser *iuser)
{
  /* Legacy indices are for the previously assigned image, while names can match. */
  iuser->layer = iuser->pass = 0;

  image_ensure_layers_from_header(ima, iuser);

  /* Fix the layer and pass names when the layers are known, keeping the current names if the
   * image has them. Otherwise the names select a layer and pass when used. */
  const ImageLayer *layer = image_has_layers(ima) ? image_user_find_layer(ima, iuser) : nullptr;
  if (layer == nullptr) {
    return;
  }
  const ImagePass *pass = image_user_find_pass(ima, layer, iuser);
  STRNCPY(iuser->layer_name, layer->name);
  STRNCPY(iuser->pass_name, pass ? pass->name : "");
  iuser->layer = iuser->pass = 0;
}

void BKE_image_init_imageuser(Image *ima, ImageUser *iuser)
{
  std::scoped_lock lock(ima->runtime->cache_mutex);
  image_user_init(ima, iuser);
}

bool BKE_image_user_match(const ImageUser &a, const ImageUser &b)
{
  return a.frames == b.frames && a.offset == b.offset && a.sfra == b.sfra && a.cycl == b.cycl &&
         a.view == b.view && a.multiview_eye == b.multiview_eye &&
         (a.flag & IMA_SHOW_STEREO) == (b.flag & IMA_SHOW_STEREO) && a.layer == b.layer &&
         a.pass == b.pass && STREQ(a.layer_name, b.layer_name) &&
         STREQ(a.pass_name, b.pass_name) && a.tile == b.tile;
}

int BKE_image_user_frame_get(const ImageUser *iuser, int cfra, bool *r_is_in_range)
{
  const int len = iuser->frames;

  if (r_is_in_range) {
    *r_is_in_range = false;
  }

  if (len == 0) {
    return 0;
  }

  int framenr;
  cfra = cfra - iuser->sfra + 1;

  /* cyclic */
  if (iuser->cycl) {
    cfra = ((cfra) % len);
    if (cfra < 0) {
      cfra += len;
    }
    if (cfra == 0) {
      cfra = len;
    }

    if (r_is_in_range) {
      *r_is_in_range = true;
    }
  }

  if (cfra < 0) {
    cfra = 0;
  }
  else if (cfra > len) {
    cfra = len;
  }
  else {
    if (r_is_in_range) {
      *r_is_in_range = true;
    }
  }

  /* transform to images space */
  framenr = cfra;
  framenr = std::min(framenr, iuser->frames);

  if (iuser->cycl) {
    framenr = ((framenr) % len);
    while (framenr < 0) {
      framenr += len;
    }
    if (framenr == 0) {
      framenr = len;
    }
  }

  /* important to apply after else we can't loop on frames 100 - 110 for eg. */
  framenr += iuser->offset;

  return framenr;
}

void BKE_image_user_frame_calc(Image *ima, ImageUser *iuser, int cfra)
{
  if (iuser) {
    if (ima && BKE_image_is_animated(ima)) {
      /* Compute current frame for animated image. */
      bool is_in_range;
      const int framenr = BKE_image_user_frame_get(iuser, cfra, &is_in_range);

      if (is_in_range) {
        iuser->flag |= IMA_USER_FRAME_IN_RANGE;
      }
      else {
        iuser->flag &= ~IMA_USER_FRAME_IN_RANGE;
      }

      iuser->framenr = framenr;
    }
    else {
      /* Set fixed frame number for still image. */
      iuser->framenr = 0;
      iuser->flag |= IMA_USER_FRAME_IN_RANGE;
    }

    iuser->flag &= ~IMA_NEED_FRAME_RECALC;
  }
}

/* goes over all ImageUsers, and sets frame numbers if auto-refresh is set */
static void image_editors_update_frame(Image *ima,
                                       ID * /*iuser_id*/,
                                       ImageUser *iuser,
                                       void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    if ((iuser->flag & IMA_ANIM_ALWAYS) || (iuser->flag & IMA_NEED_FRAME_RECALC)) {
      int cfra = *static_cast<int *>(customdata);

      BKE_image_user_frame_calc(ima, iuser, cfra);
    }
  }
}

void BKE_image_editors_update_frame(const Main *bmain, int cfra)
{
  /* This only updates images used by the user interface. For others the
   * dependency graph will call BKE_image_user_id_eval_animation. */
  wmWindowManager *wm = bmain->wm.first();
  image_walk_id_all_users(&wm->id, false, &cfra, image_editors_update_frame);
}

static void image_user_id_has_animation(Image *ima,
                                        ID * /*iuser_id*/,
                                        ImageUser * /*iuser*/,
                                        void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    *static_cast<bool *>(customdata) = true;
  }
}

bool BKE_image_user_id_has_animation(ID *id)
{
  /* For the dependency graph, this does not consider nested node
   * trees as these are handled as their own data-block. */
  bool has_animation = false;
  bool skip_nested_nodes = true;
  image_walk_id_all_users(id, skip_nested_nodes, &has_animation, image_user_id_has_animation);
  return has_animation;
}

static void image_user_id_eval_animation(Image *ima,
                                         ID * /*iduser_id*/,
                                         ImageUser *iuser,
                                         void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    Depsgraph *depsgraph = static_cast<Depsgraph *>(customdata);

    if ((iuser->flag & IMA_ANIM_ALWAYS) || (iuser->flag & IMA_NEED_FRAME_RECALC) ||
        (DEG_get_mode(depsgraph) == DAG_EVAL_RENDER))
    {
      float cfra = DEG_get_ctime(depsgraph);

      BKE_image_user_frame_calc(ima, iuser, cfra);
    }
  }
}

void BKE_image_user_id_eval_animation(Depsgraph *depsgraph, ID *id)
{
  /* This is called from the dependency graph to update the image
   * users in data-blocks. It computes the current frame number
   * and tags the image to be refreshed.
   * This does not consider nested node trees as these are handled
   * as their own data-block. */
  bool skip_nested_nodes = true;
  image_walk_id_all_users(id, skip_nested_nodes, depsgraph, image_user_id_eval_animation);
}

void BKE_image_user_file_path(const ImageUser *iuser, const Image *ima, char *filepath)
{
  BKE_image_user_file_path_ex(G_MAIN, iuser, ima, filepath, true, true);
}

void image_user_file_path(const Main *bmain,
                          const ImageUser *iuser,
                          const Image *ima,
                          const char *base_filepath,
                          char *filepath,
                          const bool resolve_udim,
                          const bool resolve_multiview)
{
  if (resolve_multiview && BKE_image_is_multiview(ima) && iuser) {
    ImageView *iv = static_cast<ImageView *>(BLI_findlink(&ima->views, iuser->view));
    if (iv && iv->filepath[0]) {
      BLI_strncpy(filepath, iv->filepath, FILE_MAX);
    }
    else {
      BLI_strncpy(filepath, base_filepath, FILE_MAX);
    }
  }
  else {
    BLI_strncpy(filepath, base_filepath, FILE_MAX);
  }

  if (ELEM(ima->source, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
    char head[FILE_MAX], tail[FILE_MAX];
    ushort numlen;

    int index;
    if (ima->source == IMA_SRC_SEQUENCE) {
      index = iuser ? iuser->framenr : ima->lastframe;
      BLI_path_sequence_decode(filepath, head, tail, &numlen);
      BLI_path_sequence_encode(MutableCStr(filepath, FILE_MAX), head, tail, numlen, index);
    }
    else if (resolve_udim) {
      index = image_get_tile_number_from_iuser(ima, iuser);

      eUDIM_TILE_FORMAT tile_format;
      char *udim_pattern = BKE_image_get_tile_strformat(filepath, &tile_format);
      BKE_image_set_filepath_from_tile_number(filepath, udim_pattern, tile_format, index);
      MEM_SAFE_DELETE(udim_pattern);
    }
  }

  BLI_path_abs(filepath, ID_BLEND_PATH(bmain, &ima->id));
}

void BKE_image_user_file_path_ex(const Main *bmain,
                                 const ImageUser *iuser,
                                 const Image *ima,
                                 char *filepath,
                                 const bool resolve_udim,
                                 const bool resolve_multiview)
{
  image_user_file_path(
      bmain, iuser, ima, ima->filepath, filepath, resolve_udim, resolve_multiview);
}

/** \} */

}  // namespace blender
