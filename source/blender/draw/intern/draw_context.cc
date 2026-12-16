/* SPDX-FileCopyrightText: 2016 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include <cstdio>
#include <optional>

#include "CLG_log.h"

#include "BLI_enum_flags.hh"
#include "BLI_function_ref.hh"
#include "BLI_listbase.hh"
#include "BLI_map.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_rect.hh"
#include "BLI_set.hh"
#include "BLI_string.hh"
#include "BLI_sys_types.hh"
#include "BLI_task_c.hh"
#include "BLI_threads.hh"

#include "BLF_api.hh"

#include "BLT_translation.hh"

#include "BKE_camera.h"
#include "BKE_compositor.hh"
#include "BKE_context.hh"
#include "BKE_curve.hh"
#include "BKE_curves.h"
#include "BKE_duplilist.hh"
#include "BKE_editmesh.hh"
#include "BKE_global.hh"
#include "BKE_grease_pencil.h"
#include "BKE_idprop.hh"
#include "BKE_lattice.hh"
#include "BKE_layer.hh"
#include "BKE_main.hh"
#include "BKE_mball.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_wrapper.hh"
#include "BKE_modifier.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"
#include "BKE_paint.hh"
#include "BKE_particle.h"
#include "BKE_pointcache.h"
#include "BKE_pointcloud.hh"
#include "BKE_scene.hh"
#include "BKE_screen.hh"
#include "BKE_subdiv_modifier.hh"
#include "BKE_view3d_runtime.hh"
#include "BKE_volume.hh"

#include "DNA_camera_types.h"
#include "DNA_mesh_types.h"
#include "DNA_userdef_types.h"
#include "DNA_view3d_types.h"
#include "DNA_world_types.h"

#include "ED_gpencil_legacy.hh"
#include "ED_screen.hh"
#include "ED_space_api.hh"
#include "ED_view3d.hh"

#include "GPU_capabilities.hh"
#include "GPU_framebuffer.hh"
#include "GPU_immediate.hh"
#include "GPU_matrix.hh"
#include "GPU_platform.hh"
#include "GPU_shader_shared.hh"
#include "GPU_state.hh"
#include "GPU_uniform_buffer.hh"
#include "GPU_viewport.hh"

#include "UI_resources.hh"
#include "UI_view2d.hh"

#include "WM_api.hh"
#include "WM_toolsystem.hh"

#include "DRW_render.hh"
#include "draw_cache.hh"
#include "draw_color_management.hh"
#include "draw_common_c.hh"
#include "draw_context_private.hh"
#include "draw_handle.hh"
#include "draw_manager_text.hh"
#include "draw_shader.hh"
#include "draw_subdivision.hh"
#include "draw_view_c.hh"
#include "draw_view_data.hh"

/* only for callbacks */
#include "draw_cache_impl.hh"

#include "engines/compositor/compositor_engine.h"
#include "engines/eevee/eevee_engine.h"
#include "engines/external/external_engine.h"
#include "engines/gpencil/gpencil_engine.hh"
#include "engines/image/image_engine.h"
#include "engines/overlay/overlay_engine.h"
#include "engines/select/select_engine.hh"
#include "engines/workbench/workbench_engine.h"

#include "GPU_context.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

#include "BLI_time.hh"

#include "DRW_select_buffer.hh"

namespace blender {

thread_local DRWContext *DRWContext::g_context = nullptr;

DRWContext::DRWContext(Mode mode_,
                       Depsgraph *depsgraph,
                       const int2 size,
                       const bContext *C,
                       ARegion *region,
                       View3D *v3d)
    : mode(mode_)
{
  BLI_assert(size.x > 0 && size.y > 0);

  this->size = float2(size);
  this->inv_size = 1.0f / this->size;

  this->depsgraph = depsgraph;
  this->scene = DEG_get_evaluated_scene(depsgraph);
  this->view_layer = DEG_get_evaluated_view_layer(depsgraph);

  this->evil_C = C;

  this->region = (region) ? region : ((C) ? CTX_wm_region(C) : nullptr);
  this->space_data = (C) ? CTX_wm_space_data(C) : nullptr;
  this->v3d = (v3d) ? v3d : ((C) ? CTX_wm_view3d(C) : nullptr);
  if (this->v3d != nullptr && this->region != nullptr) {
    this->rv3d = static_cast<RegionView3D *>(this->region->regiondata);
  }
  /* Active object. Set to nullptr for render (when region is nullptr). */
  this->obact = (this->region) ? BKE_view_layer_active_object_get(this->view_layer) : nullptr;
  /* Object mode. */
  this->object_mode = (this->obact) ? this->obact->mode : OB_MODE_OBJECT;
  /* Edit object. */
  this->object_edit = (this->object_mode & OB_MODE_EDIT) ? this->obact : nullptr;
  /* Pose object. */
  if (this->object_mode & OB_MODE_POSE) {
    this->object_pose = this->obact;
  }
  else if (this->object_mode & OB_MODE_ALL_WEIGHT_PAINT) {
    this->object_pose = BKE_object_pose_armature_get(this->obact);
  }
  else {
    this->object_pose = nullptr;
  }

  if (C != nullptr) {
    this->active_tool = WM_toolsystem_ref_from_context(C);
  }

  /* View layer can be lazily synced. */
  BKE_view_layer_synced_ensure(*DEG_get_bmain(depsgraph), this->scene, this->view_layer);

  /* fclem: Is this still needed ? */
  if (this->object_edit && rv3d) {
    ED_view3d_init_mats_rv3d(this->object_edit, rv3d);
  }

  BLI_assert(g_context == nullptr);
  g_context = this;
}

DRWContext::DRWContext(Mode mode_,
                       Depsgraph *depsgraph,
                       GPUViewport *viewport,
                       const bContext *C,
                       ARegion *region,
                       View3D *v3d)
    : DRWContext(mode_,
                 depsgraph,
                 int2(GPU_texture_width(GPU_viewport_color_texture(viewport, 0)),
                      GPU_texture_height(GPU_viewport_color_texture(viewport, 0))),
                 C,
                 region,
                 v3d)
{
  this->viewport = viewport;

  draw::color_management::viewport_color_management_set(*viewport, *this);
}

DRWContext::~DRWContext()
{
  BLI_assert(g_context == this);
  g_context = nullptr;
}

gpu::FrameBuffer *DRWContext::default_framebuffer()
{
  return view_data_active->dfbl.default_fb;
}

DefaultFramebufferList *DRWContext::viewport_framebuffer_list_get() const
{
  return const_cast<DefaultFramebufferList *>(&view_data_active->dfbl);
}

DefaultTextureList *DRWContext::viewport_texture_list_get() const
{
  return const_cast<DefaultTextureList *>(&view_data_active->dtxl);
}

static bool draw_show_annotation()
{
  DRWContext &draw_ctx = drw_get();
  SpaceLink *space_data = draw_ctx.space_data;
  View3D *v3d = draw_ctx.v3d;

  if (space_data != nullptr) {
    switch (space_data->spacetype) {
      case SPACE_IMAGE: {
        SpaceImage *sima = reinterpret_cast<SpaceImage *>(space_data);
        return (sima->flag & SI_SHOW_GPENCIL) != 0;
      }
      case SPACE_NODE:
        /* Don't draw the annotation for the node editor. Annotations are handled by space_image as
         * the draw manager is only used to draw the background. */
        return false;
      default:
        break;
    }
  }
  return (v3d && ((v3d->flag2 & V3D_SHOW_ANNOTATION) != 0) &&
          ((v3d->flag2 & V3D_HIDE_OVERLAYS) == 0));
}

/* -------------------------------------------------------------------- */
/** \name Threaded Extraction
 * \{ */

struct ExtractionGraph {
 public:
  TaskGraph *graph = BLI_task_graph_create();

  ~ExtractionGraph()
  {
    BLI_assert_msg(graph == nullptr, "Missing call to work_and_wait");
  }

  void work_and_wait()
  {
    BLI_assert_msg(graph, "Trying to submit more than once");

    BLI_task_graph_work_and_wait(graph);
    BLI_task_graph_free(graph);
    graph = nullptr;
  }
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings
 * \{ */

bool DRW_object_is_renderable(const Object *ob)
{
  BLI_assert((ob->base_flag & BASE_ENABLED_AND_MAYBE_VISIBLE_IN_VIEWPORT) != 0);

  if (ob->type == OB_MESH) {
    DRWContext &draw_ctx = drw_get();
    /* The evaluated object might be a mesh even though the original object has a different type.
     * Also make sure the original object is a mesh (see #140762). */
    if (draw_ctx.object_edit && draw_ctx.object_edit->type != OB_MESH) {
      /* Noop. */
    }
    else if ((ob == draw_ctx.object_edit) || ob->mode == OB_MODE_EDIT) {
      View3D *v3d = draw_ctx.v3d;
      if (v3d && ((v3d->flag2 & V3D_HIDE_OVERLAYS) == 0) && RETOPOLOGY_ENABLED(v3d)) {
        return false;
      }
    }
  }

  return true;
}

bool DRW_object_is_in_edit_mode(const Object *ob)
{
  if (BKE_object_is_in_editmode(ob)) {
    if (ELEM(ob->type, OB_MESH, OB_CURVES)) {
      if ((ob->mode & OB_MODE_EDIT) == 0) {
        return false;
      }
    }
    return true;
  }
  return false;
}

int DRW_object_visibility_in_active_context(const Object *ob)
{
  const eEvaluationMode mode = DRW_context_get()->is_scene_render() ? DAG_EVAL_RENDER :
                                                                      DAG_EVAL_VIEWPORT;
  return BKE_object_visibility(ob, mode);
}

bool DRW_object_use_hide_faces(const Object *ob)
{
  if (ob->type == OB_MESH) {
    switch (ob->mode) {
      case OB_MODE_SCULPT:
      case OB_MODE_TEXTURE_PAINT:
      case OB_MODE_VERTEX_PAINT:
      case OB_MODE_WEIGHT_PAINT:
        return true;
      default:
        break;
    }
  }

  return false;
}

bool DRW_object_is_visible_psys_in_active_context(const Object *object, const ParticleSystem *psys)
{
  const bool for_render = DRW_context_get()->is_image_render();
  /* NOTE: psys_check_enabled is using object and particle system for only
   * reading, but is using some other functions which are more generic and
   * which are hard to make const-pointer. */
  if (!psys_check_enabled(
          const_cast<Object *>(object), const_cast<ParticleSystem *>(psys), for_render))
  {
    return false;
  }
  const DRWContext *draw_ctx = DRW_context_get();
  const Scene *scene = draw_ctx->scene;
  if (object == draw_ctx->object_edit) {
    return false;
  }
  const ParticleSettings *part = psys->part;
  const ParticleEditSettings *pset = &scene->toolsettings->particle;
  if (object->mode == OB_MODE_PARTICLE_EDIT) {
    if (psys_in_edit_mode(draw_ctx->depsgraph, psys)) {
      if ((pset->flag & PE_DRAW_PART) == 0) {
        return false;
      }
      if ((part->childtype == 0) &&
          (psys->flag & PSYS_HAIR_DYNAMICS && psys->pointcache->flag & PTCACHE_BAKED) == 0)
      {
        return false;
      }
    }
  }
  return true;
}

const Mesh *DRW_object_get_editmesh_cage_for_drawing(const Object &object)
{
  /* Same as DRW_object_get_data_for_drawing, but for the cage mesh. */
  BLI_assert(object.type == OB_MESH);
  const Mesh *cage_mesh = BKE_object_get_editmesh_eval_cage(&object);
  if (cage_mesh == nullptr) {
    return nullptr;
  }

  if (BKE_subsurf_modifier_has_gpu_subdiv(cage_mesh)) {
    return cage_mesh;
  }
  return BKE_mesh_wrapper_ensure_subdivision(cage_mesh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Viewport (DRW_viewport)
 * \{ */

DRWData *DRW_viewport_data_create()
{
  DRWData *drw_data = MEM_new_zeroed<DRWData>("DRWData");

  drw_data->default_view = new draw::View("DrawDefaultView");

  for (int i = 0; i < 2; i++) {
    drw_data->view_data[i] = new DRWViewData();
  }
  return drw_data;
}

void DRWData::modules_init()
{
  using namespace blender::draw;
  DRW_pointcloud_init(this);
  DRW_gsplat_init(this);
  DRW_curves_init(this);
  DRW_volume_init(this);
}

void DRWData::modules_begin_sync()
{
  using namespace blender::draw;
  DRW_curves_begin_sync(this);
  DRW_smoke_begin_sync(this);
  DRW_gsplat_begin_sync();
}

void DRWData::modules_exit()
{
  DRW_smoke_exit(this);
}

void DRW_viewport_data_free(DRWData *drw_data)
{
  for (int i = 0; i < 2; i++) {
    delete drw_data->view_data[i];
  }
  DRW_volume_module_free(drw_data->volume_module);
  DRW_pointcloud_module_free(drw_data->pointcloud_module);
  DRW_gsplat_module_free(drw_data->gsplat_module);
  DRW_curves_module_free(drw_data->curves_module);
  delete drw_data->default_view;
  MEM_delete(drw_data);
}

static DRWData *drw_viewport_data_ensure(GPUViewport *viewport)
{
  DRWData **data_p = GPU_viewport_data_get(viewport);
  DRWData *data = *data_p;

  if (data == nullptr) {
    *data_p = data = DRW_viewport_data_create();
  }
  return data;
}

void DRWContext::acquire_data()
{
  BLI_assert(GPU_context_active_get() != nullptr);

  gpu::TexturePool::get().reset();

  {
    /* Acquire DRWData. */
    if (!this->viewport && this->data) {
      /* Manager was init first without a viewport, created DRWData, but is being re-init.
       * In this case, keep the old data. */
    }
    else if (this->viewport) {
      /* Use viewport's persistent DRWData. */
      this->data = drw_viewport_data_ensure(this->viewport);
    }
    else {
      /* Create temporary DRWData. Freed in drw_manager_exit(). */
      this->data = DRW_viewport_data_create();
    }
    int view = (this->viewport) ? GPU_viewport_active_view_get(this->viewport) : 0;
    this->view_data_active = this->data->view_data[view];

    this->view_data_active->texture_list_size_validate(int2(this->size));

    if (this->viewport) {
      DRW_view_data_default_lists_from_viewport(this->view_data_active, this->viewport);
    }
  }
  {
    /* Create the default view. */
    if (this->rv3d != nullptr) {
      draw::View::default_set(float4x4(this->rv3d->viewmat), float4x4(this->rv3d->winmat));
    }
    else if (this->region) {
      /* Assume that if rv3d is nullptr, we are drawing for a 2D area. */
      View2D *v2d = &this->region->v2d;
      rctf region_space = {0.0f, 1.0f, 0.0f, 1.0f};

      float4x4 viewmat;
      BLI_rctf_transform_calc_m4_pivot_min(&v2d->cur, &region_space, viewmat.ptr());

      float4x4 winmat = float4x4::identity();
      winmat[0][0] = winmat[1][1] = 2.0f;
      winmat[3][0] = winmat[3][1] = -1.0f;

      draw::View::default_set(viewmat, winmat);
    }
    else {
      /* Assume that this is the render mode or custom mode and
       * that the default view will be set appropriately or not used. */
      BLI_assert(this->is_image_render() || this->mode == DRWContext::CUSTOM);
    }
  }

  /* Init modules ahead of time because the begin_sync happens before DRW_render_object_iter. */
  this->data->modules_init();
}

void DRWContext::release_data()
{
  BLI_assert(GPU_context_active_get() != nullptr);

  this->data->modules_exit();

  /* Reset drawing state to avoid to side-effects. */
  draw::command::StateSet::set();

  DRW_view_data_reset(this->view_data_active);

  if (this->data != nullptr && this->viewport == nullptr) {
    DRW_viewport_data_free(this->data);
  }
  this->data = nullptr;
  this->viewport = nullptr;
}

draw::TextureFromPool &DRW_viewport_pass_texture_get(const char *pass_name)
{
  return *drw_get().view_data_active->viewport_compositor_passes.lookup_or_add_cb(
      pass_name, [&]() { return std::make_unique<draw::TextureFromPool>(pass_name); });
}

bool DRW_viewport_pass_texture_exists(const char *pass_name)
{
  return drw_get().view_data_active->viewport_compositor_passes.contains(pass_name);
}

void DRW_viewport_request_redraw()
{
  if (drw_get().viewport) {
    GPU_viewport_tag_update(drw_get().viewport);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplis
 * \{ */

/* The Dupli systems generate a lot of transient objects that share the batch caches.
 * So we ensure to only clear and generate the cache once per source instance type using this
 * set. */
/* TODO(fclem): This should be reconsidered as this has some unneeded overhead and complexity.
 * Maybe it isn't needed at all. */
struct DupliCacheManager {
 private:
  /* Key identifying a single instance source. */
  struct DupliKey {
    Object *ob = nullptr;
    ID *ob_data = nullptr;

    DupliKey() = default;
    DupliKey(const DupliObject *ob_dupli) : ob(ob_dupli->ob), ob_data(ob_dupli->ob_data) {}

    uint64_t hash() const
    {
      return get_default_hash(this->ob, this->ob_data);
    }

    friend bool operator==(const DupliKey &a, const DupliKey &b)
    {
      return a.ob == b.ob && a.ob_data == b.ob_data;
    }
  };

  /* Last key used. Allows to avoid the overhead of polling the `dupli_set` for each instance.
   * This helps when a Dupli system generates a lot of similar geometry consecutively. */
  DupliKey last_key_ = {};

  /* Set containing all visited Dupli source object. */
  Set<DupliKey> *dupli_set_ = nullptr;

 public:
  void try_add(draw::ObjectRef &ob_ref);
  void extract_all(ExtractionGraph &extraction);
};

void DupliCacheManager::try_add(draw::ObjectRef &ob_ref)
{
  if (ob_ref.is_dupli() == false) {
    return;
  }
  if (last_key_ == ob_ref.dupli_object_) {
    /* Same data as previous iteration. No need to perform the check again. */
    return;
  }

  last_key_ = ob_ref.dupli_object_;

  if (dupli_set_ == nullptr) {
    dupli_set_ = MEM_new<Set<DupliKey>>("DupliCacheManager::dupli_set_");
  }

  if (dupli_set_->add(last_key_)) {
    /* Key is newly added. It is the first time we sync this object. */
    /* TODO: Meh a bit out of place but this is nice as it is
     * only done once per instance type. */
    /* Note that this can happen for geometry data whose type is different from the original
     * object (e.g. Text evaluated as Mesh, Geometry node instance etc...).
     * In this case, key.ob is not going to have the same data type as ob_ref.object nor the same
     * data at all. */
    draw::drw_batch_cache_validate(ob_ref.object);
  }
}

void DupliCacheManager::extract_all(ExtractionGraph &extraction)
{
  /* Reset for next iter. */
  last_key_ = {};

  if (dupli_set_ == nullptr) {
    return;
  }

  /* Note these can referenced by the temporary object pointer `Object *ob` and needs to have at
   * least the same lifetime. */
  bke::ObjectRuntime tmp_runtime;
  Object tmp_object;

  using Iter = Set<DupliKey>::Iterator;
  Iter begin = dupli_set_->begin();
  Iter end = dupli_set_->end();
  for (Iter iter = begin; iter != end; ++iter) {
    const DupliKey &key = *iter;
    Object *ob = iter->ob;

    if (key.ob_data != ob->data) {
      /* Copy both object data and runtime. */
      tmp_runtime = *ob->runtime;
      tmp_object = dna::shallow_copy(*ob);
      tmp_object.runtime = &tmp_runtime;
      /* Geometry instances shouldn't be rendered with edit mode overlays. */
      tmp_object.mode = OB_MODE_OBJECT;
      /* Do not modify the original bound-box. */
      BKE_object_replace_data_on_shallow_copy(&tmp_object, key.ob_data);

      ob = &tmp_object;
    }

    draw::drw_batch_cache_generate_requested(ob, *extraction.graph);
  }

  /* TODO(fclem): Could eventually keep the set allocated. */
  MEM_SAFE_DELETE(dupli_set_);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name ObjectRef
 * \{ */

namespace draw {

ObjectRef::ObjectRef(Object *ob, Object *dupli_parent, DupliObject *dupli_object)
    : dupli_object_(dupli_object), dupli_parent_(dupli_parent), object(ob)
{
}

ObjectRef::ObjectRef(Object &ob, Object *dupli_parent, const VectorList<DupliObject *> &duplis)
    : dupli_object_(duplis[0]), dupli_parent_(dupli_parent), duplis_(&duplis), object(&ob)
{
}

}  // namespace draw

/** \} */

/* -------------------------------------------------------------------- */
/** \name Scene Iteration
 *
 * Iterate the objects and duplis of the scene for drawing and selection,
 * see #foreach_obref_in_scene and #draw_filter_from_viewport_object_impl.
 *
 * Viewport Selectability & Visibility Settings
 * ============================================
 *
 * The per object type toggles in the 3D viewport header, see: #159219.
 *
 * Visibility applies to what users see, as if the instances were made real:
 * a cube instanced by an empty is still a mesh.
 * So instances are filtered by the type of the object they come from, not their instancer's.
 *
 * When an object evaluates to geometry of a different type than its own
 * (a text object's mesh, geometry-nodes output), the geometry is drawn as an instance
 * of the object (see #object_has_geometry_set_instances) and takes the object's type:
 * a text object is "Text" to the user whatever it evaluates to,
 * so hiding "Text" hides text objects and hiding "Mesh" doesn't.
 *
 * Selectability applies to the object that gets selected,
 * since picking an instance selects its instancer, the instance's own type isn't checked.
 *
 * Viewport Drawing
 * ----------------
 *
 * - Hiding a type hides the objects and instances of that type.
 * - An instancer of a hidden type still shows its instances of other types.
 *
 * Viewport Selection
 * ------------------
 *
 * - Anything hidden in the viewport can't be selected.
 * - An instance of an unselectable type can still be picked, selecting its instancer,
 *   so an empty can be selected through its mesh instances with mesh selection disabled.
 * - An unselectable object (by type or the outliner toggle) isn't drawn for selection,
 *   nor are its instances since picking them would select it.
 *   So they never block clicks on objects behind them.
 * - When an instancer's type is hidden its instances are still drawn for selection
 *   but can't be picked (that would select it), so they block clicks on objects behind them.
 *   They could be skipped like an unselectable instancer's, however to my knowledge
 *   users haven't reported this as a problem, so leave as-is.
 * - Objects in pose or edit mode ignore their type's selectability toggle and the outliner's,
 *   see the element select note in #draw_filter_from_viewport_object_impl.
 * \{ */

namespace draw {

static bool supports_handle_ranges(DupliObject *dupli, Object *parent, const DRWContext &draw_ctx)
{
  int ob_type = dupli->ob_data ? BKE_object_obdata_to_type(dupli->ob_data) : OB_EMPTY;
  if (!ELEM(ob_type, OB_MESH, OB_CURVES_LEGACY, OB_SURF, OB_FONT, OB_POINTCLOUD)) {
    /* TODO: Add Grease Pencil support. */
    return false;
  }

  Object *ob = dupli->ob;
  if (eDrawType(min(int(ob->dt), int(parent->dt))) == OB_BOUNDBOX) {
    return false;
  }

  if (BKE_sculptsession_use_pbvh_draw(ob, draw_ctx.rv3d)) {
    return false;
  }

  if (ob_type == OB_MESH) {
    for (ParticleSystem &psys : ob->particlesystem) {
      const int draw_as = (psys.part->draw_as == PART_DRAW_REND) ? psys.part->ren_as :
                                                                   psys.part->draw_as;
      if (!ELEM(draw_as, PART_DRAW_NOT, PART_DRAW_OB, PART_DRAW_GR) &&
          DRW_object_is_visible_psys_in_active_context(ob, &psys))
      {
        /* Particles don't support handle ranges.
         * Objects and Group particles are the only exceptions,
         * since they're generated as regular instances by the Depsgraph. */
        return false;
      }
    }
    /* Smoke drawing doesn't support handle ranges. */
    return !BKE_modifiers_findby_type(ob, eModifierType_Fluid);
  }

  return true;
}

enum class InstancesFlags : uint8_t {
  IsNegativeScale = 1 << 0,
};
ENUM_OPERATORS(InstancesFlags);

struct InstancesKey {
  uint64_t hash_value;

  Object *object;
  ID *ob_data;
  const bke::GeometrySet *preview_base_geometry;
  int preview_instance_index;
  InstancesFlags flags;

  InstancesKey(Object *object,
               ID *ob_data,
               InstancesFlags flags,
               const bke::GeometrySet *preview_base_geometry,
               int preview_instance_index)
      : object(object),
        ob_data(ob_data),
        preview_base_geometry(preview_base_geometry),
        preview_instance_index(preview_instance_index),
        flags(flags)
  {
    hash_value = get_default_hash(object);
    hash_value = get_default_hash(hash_value, ob_data);
    hash_value = get_default_hash(hash_value, preview_base_geometry);
    hash_value = get_default_hash(hash_value, preview_instance_index);
    hash_value = get_default_hash(hash_value, uint8_t(flags));
  }

  uint64_t hash() const
  {
    return hash_value;
  }

  bool operator==(const InstancesKey &k) const
  {
    if (hash_value != k.hash_value) {
      return false;
    }
    if (object != k.object) {
      return false;
    }
    if (ob_data != k.ob_data) {
      return false;
    }
    if (flags != k.flags) {
      return false;
    }
    if (preview_base_geometry != k.preview_base_geometry) {
      return false;
    }
    if (preview_instance_index != k.preview_instance_index) {
      return false;
    }
    return true;
  }
};

namespace {
/**
 * Result of the per-object predicate passed to #foreach_obref_in_scene.
 * Controls two independent decisions: whether the object itself is drawn, and whether
 * its duplis (if any) are generated and iterated.
 */
enum class DrawFilter {
  /**
   * Draw this object. If it is an instancer, its duplis are walked and passed to the
   * predicate and draw callback in turn.
   */
  Draw,
  /**
   * Draw this object, but skip its duplis, #object_duplilist is never called for them.
   *
   * Equivalent to #Draw when there are no duplis to cull (a dupli or an object without instances).
   */
  DrawNonRecursive,
  /**
   * Skip drawing this object, but still generate and iterate its duplis (if any).
   * A dupli may be visible when its instancer is not.
   */
  Skip,
  /**
   * Skip this object and its duplis. Used for instancers that the caller's filter rejects
   * or that can't be selected, so #object_duplilist is never called for them.
   *
   * Equivalent to #Skip when there are no duplis to cull (a dupli or an object without instances).
   */
  SkipRecursive,
};

/**
 * Whether `ob` would spawn duplis on the #foreach_obref_in_scene dupli path.
 *
 * Answers "does this object generate instances?"
 * without checking viewport-visibility of those instances.
 */
bool is_object_instancer(const Object &ob)
{
  return (ob.transflag & OB_DUPLI) || (ob.runtime->geometry_set_eval != nullptr);
}

/**
 * This shared function decides which objects are displayed/selectable.
 * As the logic involved here is fairly involved, avoid the checks between
 * drawing and selection diverging.
 *
 * The `check_select` argument applies some additional checks,
 * since there are times when an object may be drawn but not selectable,
 * however the reverse should never occur (hidden but selectable).
 *
 * This function should only be accessed via wrapper functions:
 *
 * - #draw_filter_from_viewport_object_for_draw
 * - #draw_filter_from_viewport_object_for_select
 *
 * \param dupli: The dupli `ob` was created from, null unless `ob` is a dupli.
 * \param object_filter_fn: Optional caller filter (may be null).
 * \param check_select: Also apply the selection checks (type exclusion & select-ability).
 */
DrawFilter draw_filter_from_viewport_object_impl(const DRWContext &draw_ctx,
                                                 Object &ob,
                                                 const DupliObject *dupli,
                                                 const DRW_ObjectFilterFn object_filter_fn,
                                                 void *object_filter_user_data,
                                                 const bool check_select)
{
  const View3D &v3d = *draw_ctx.v3d;

  /* The temporary object for a dupli takes its type from its data (a text's evaluated mesh is
   * `OB_MESH`), use the type of the object it instances so generated geometry follows its
   * object's toggles. For what else it copies from that object and the instancer,
   * see #DEG_iterator_temp_object_from_dupli. */
  const ObjectType ob_type = (dupli != nullptr) ? dupli->ob->type : ob.type;

  /* NOTE: checks returning `SkipRecursive` must run before those returning `Skip`,
   * an object rejected by both would otherwise walk its duplis.
   * The element select branch can `Skip` first, an object hits either it or the select-ability
   * check, never both. */

  /* Duplis skip the caller's filter, it already ran on their instancer. */
  if ((dupli == nullptr) && (object_filter_fn != nullptr)) {
    if (object_filter_fn(&ob, object_filter_user_data) == false) {
      return DrawFilter::SkipRecursive;
    }
  }

  if (check_select) {
    /* When selecting elements (pose-bones, edit-mode bones & meta-ball elements),
     * check for visibility not select-ability as the elements have their own selection
     * restriction flags.
     *
     * NOTE: this also ignores the object type & outliner select-ability for the object
     * (also when weight painting an object an armature in pose mode deforms).
     * What should happen here isn't well defined, keep as-is. */
    const bool use_element_select = ((draw_ctx.object_pose != nullptr) &&
                                     (ob.mode & OB_MODE_POSE)) ||
                                    (ob.mode & OB_MODE_EDIT);
    if (use_element_select) {
      if ((ob.base_flag & BASE_ENABLED_AND_VISIBLE_IN_DEFAULT_VIEWPORT) == 0) {
        return DrawFilter::Skip;
      }
    }
    else if (((ob.base_flag & BASE_SELECTABLE) == 0) ||
             ((dupli == nullptr) && ((v3d.object_type_exclude_select & (1 << ob_type)) != 0)))
    {
      /* Picking a dupli selects its instancer (they share a `select_id`),
       * so the duplis of an unselectable instancer are skipped too,
       * otherwise they block clicks on objects behind them.
       * A dupli's own type isn't checked as it's the instancer that's selected. */
      return DrawFilter::SkipRecursive;
    }
  }

  /* Only skips the object itself, a dupli may be visible when its instancer is not. */
  if (!BKE_object_is_visible_in_viewport_ex(&v3d, &ob, ob_type)) {
    return DrawFilter::Skip;
  }

  return DrawFilter::Draw;
}

/** Predicate for the viewport draw loop, see #draw_filter_from_viewport_object_impl. */
DrawFilter draw_filter_from_viewport_object_for_draw(const DRWContext &draw_ctx,
                                                     Object &ob,
                                                     const DupliObject *dupli)
{
  return draw_filter_from_viewport_object_impl(draw_ctx, ob, dupli, nullptr, nullptr, false);
}

/** Predicate for the selection loop, see #draw_filter_from_viewport_object_impl. */
DrawFilter draw_filter_from_viewport_object_for_select(const DRWContext &draw_ctx,
                                                       Object &ob,
                                                       const DupliObject *dupli,
                                                       const DRW_ObjectFilterFn object_filter_fn,
                                                       void *object_filter_user_data)
{
  return draw_filter_from_viewport_object_impl(
      draw_ctx, ob, dupli, object_filter_fn, object_filter_user_data, true);
}
}  // namespace

/**
 * Iterate the scene, invoking `draw_object_cb` for objects and duplis that
 * `should_draw_object_cb` accepts.
 *
 * \param draw_ctx: The active draw context; supplies depsgraph, evaluation mode, and
 * viewport state.
 *
 * \param should_draw_object_cb: Per-object predicate.
 * See #DrawFilter for return-value semantics.
 *
 * Invoked:
 * - Once per top-level scene object,
 *   but only when the object is either self-visible or has duplis to process;
 *   fully hidden non-instancers are short-circuited without a call.
 *   The `dupli` argument is null except for preview duplis.
 * - Once per dupli (or for a group of duplis with the same `InstancesKey`) on a temporary #Object,
 *   the `dupli` argument is the #DupliObject it was created from.
 *   On this path the return value controls only whether the dupli is drawn;
 *   #SkipRecursive has no extra effect.
 *
 * \param draw_object_cb: Callback to sync an `ObjectRef` (populate the engines to prepare for
 * drawing). A single `ObjectRef` can point to multiple compatible (same `InstancesKey`) `Object`
 * instances.
 */
static void foreach_obref_in_scene(
    DRWContext &draw_ctx,
    FunctionRef<DrawFilter(Object &, const DupliObject *dupli)> should_draw_object_cb,
    FunctionRef<void(ObjectRef &)> draw_object_cb)
{
  DupliList duplilist;
  Map<InstancesKey, VectorList<DupliObject *>> dupli_map;
  Set<InstancesKey> dupli_set_2d;

  Object tmp_object;
  bke::ObjectRuntime tmp_runtime;

  Depsgraph *depsgraph = draw_ctx.depsgraph;
  eEvaluationMode eval_mode = DEG_get_mode(depsgraph);
  View3D *v3d = draw_ctx.v3d;

  const bool is_2d_view = draw_ctx.space_data && draw_ctx.space_data->spacetype == SPACE_IMAGE;

  DEGObjectIterSettings deg_iter_settings = {nullptr};
  deg_iter_settings.depsgraph = depsgraph;
  deg_iter_settings.flags = DEG_ITER_OBJECT_FLAG_LINKED_DIRECTLY |
                            DEG_ITER_OBJECT_FLAG_LINKED_VIA_SET;
  if (v3d && v3d->flag2 & V3D_SHOW_VIEWER) {
    deg_iter_settings.viewer_path = &v3d->viewer_path;
  }

  DEG_OBJECT_ITER_BEGIN (&deg_iter_settings, ob) {

    if (!DEG_iterator_object_is_visible(eval_mode, ob)) {
      continue;
    }

    const int visibility = BKE_object_visibility(ob, eval_mode);
    const bool ob_visible = visibility & (OB_VISIBLE_SELF | OB_VISIBLE_PARTICLES);
    const bool instances_visible = (visibility & OB_VISIBLE_INSTANCES) && is_object_instancer(*ob);
    /* Don't create duplis from temporary preview objects, object_duplilist_preview already takes
     * care of everything. (See #146194, #146211) */
    const bool is_preview_dupli = data_.dupli_parent && data_.dupli_object_current;
    const bool process_duplis = instances_visible && !is_preview_dupli;

    /* Fully hidden non-instancers don't need a predicate call: the iterator has nothing
     * to do with them. Skip them before invoking the predicate. */
    if (!ob_visible && !process_duplis) {
      continue;
    }

    /* Decide drawability for the top-level object, then fall through to the dupli path. */
    const DrawFilter parent_filter = should_draw_object_cb(*ob, data_.dupli_object_current);

    if (ELEM(parent_filter, DrawFilter::Draw, DrawFilter::DrawNonRecursive) && ob_visible) {
      /* NOTE: object_duplilist_preview is still handled by DEG_OBJECT_ITER,
       * dupli_parent and dupli_object_current won't be null for these. The dupli parent is also
       * set when the object itself is iterated before its preview duplis. */
      Object *dupli_parent = data_.dupli_object_current ? data_.dupli_parent : nullptr;
      ObjectRef ob_ref(ob, dupli_parent, data_.dupli_object_current);
      draw_object_cb(ob_ref);
    }

    if (!process_duplis) {
      continue;
    }

    if (ELEM(parent_filter, DrawFilter::SkipRecursive, DrawFilter::DrawNonRecursive)) {
      /* Filter rejected this instancer's duplis; skip them entirely. */
      continue;
    }

    /* Generate and walk this instancer's duplis. */
    duplilist.clear();
    object_duplilist(draw_ctx.depsgraph, ob, deg_iter_settings.included_objects, duplilist);

    if (duplilist.is_empty()) {
      continue;
    }

    dupli_map.clear();
    dupli_set_2d.clear();
    for (DupliObject &dupli : duplilist) {

      if (!DEG_iterator_dupli_is_visible(&dupli, eval_mode)) {
        continue;
      }

      /* TODO: Optimize.
       * We can't check the dupli.ob since visibility may be different than the dupli itself.
       * But we should be able to check the dupli visibility without creating a temp object. */
#if 0
      if (should_draw_object_cb(*dupli.ob, &dupli) != DrawFilter::Draw) {
        continue;
      }
#endif

      const bool is_negative_scale = is_negative_m4(dupli.mat);
      std::optional<InstancesKey> key;
      auto get_key = [&]() -> const InstancesKey & {
        if (!key) {
          key.emplace(dupli.ob,
                      dupli.ob_data,
                      is_negative_scale ? InstancesFlags::IsNegativeScale : InstancesFlags(0),
                      dupli.preview_base_geometry,
                      dupli.preview_instance_index);
        }
        return *key;
      };

      if (is_2d_view && !dupli_set_2d.add(get_key())) {
        /* For 2d views (UVs), draw each instanced object only once. */
        continue;
      }

      if (supports_handle_ranges(&dupli, ob, draw_ctx)) {
        dupli_map.lookup_or_add_default(get_key()).append(&dupli);
        continue;
      }

      /* Otherwise, sync the dupli as a single object. */
      if (!evil::DEG_iterator_temp_object_from_dupli(
              ob, &dupli, eval_mode, false, &tmp_object, &tmp_runtime) ||
          !ELEM(should_draw_object_cb(tmp_object, &dupli),
                DrawFilter::Draw,
                DrawFilter::DrawNonRecursive))
      {
        evil::DEG_iterator_temp_object_free_properties(&dupli, &tmp_object);
        continue;
      }

      tmp_object.light_linking = dupli.ob->light_linking;
      SET_FLAG_FROM_TEST(tmp_object.transflag, is_negative_scale, OB_NEG_SCALE);
      tmp_object.runtime->object_to_world = float4x4(dupli.mat);
      tmp_object.runtime->world_to_object = invert(tmp_object.runtime->object_to_world);

      draw::ObjectRef ob_ref(&tmp_object, ob, &dupli);
      draw_object_cb(ob_ref);

      evil::DEG_iterator_temp_object_free_properties(&dupli, &tmp_object);
    }

    for (const auto &[key, instances] : dupli_map.items()) {
      DupliObject *first_dupli = instances.first();
      if (!evil::DEG_iterator_temp_object_from_dupli(
              ob, first_dupli, eval_mode, false, &tmp_object, &tmp_runtime) ||
          !ELEM(should_draw_object_cb(tmp_object, first_dupli),
                DrawFilter::Draw,
                DrawFilter::DrawNonRecursive))
      {
        evil::DEG_iterator_temp_object_free_properties(first_dupli, &tmp_object);
        continue;
      }

      tmp_object.light_linking = first_dupli->ob->light_linking;
      SET_FLAG_FROM_TEST(tmp_object.transflag,
                         flag_is_set(key.flags, InstancesFlags::IsNegativeScale),
                         OB_NEG_SCALE);
      /* Should use DrawInstances data instead. */
      tmp_object.runtime->object_to_world = float4x4();
      tmp_object.runtime->world_to_object = float4x4();
#ifndef NDEBUG
      tmp_object.runtime->is_draw_dupli_reference_tmp_object = true;
#endif

      draw::ObjectRef ob_ref(tmp_object, ob, instances);
      draw_object_cb(ob_ref);

      evil::DEG_iterator_temp_object_free_properties(first_dupli, &tmp_object);
    }
  }
  DEG_OBJECT_ITER_END;
}

}  // namespace draw

/** \} */

/* -------------------------------------------------------------------- */
/** \name Garbage Collection
 * \{ */

void DRW_cache_free_old_batches(Main *bmain)
{
  using namespace blender::draw;
  Scene *scene;
  static int lasttime = 0;
  int ctime = int(BLI_time_now_seconds());

  if (U.vbotimeout == 0 || (ctime - lasttime) < U.vbocollectrate || ctime == lasttime) {
    return;
  }

  lasttime = ctime;

  for (scene = bmain->scenes.first(); scene; scene = static_cast<Scene *>(scene->id.next)) {
    for (ViewLayer &view_layer : scene->view_layers) {
      Depsgraph *depsgraph = BKE_scene_get_depsgraph(scene, &view_layer);
      if (depsgraph == nullptr) {
        continue;
      }
      /* Skip depsgraphs that may still hold dangling IDs from before their last rebuild
       * (e.g. an inactive view layer), to avoid dereferencing freed data below. Pending ID
       * updates are fine, the evaluated copies stay valid until the next evaluation. */
      if (DEG_relations_need_update(depsgraph)) {
        continue;
      }

      /* TODO(fclem): This is not optimal since it iter over all dupli instances.
       * In this case only the source object should be tagged. */
      DEGObjectIterSettings deg_iter_settings = {nullptr};
      deg_iter_settings.depsgraph = depsgraph;
      deg_iter_settings.flags = DEG_OBJECT_ITER_FOR_RENDER_ENGINE_FLAGS;
      DEG_OBJECT_ITER_BEGIN (&deg_iter_settings, ob) {
        DRW_batch_cache_free_old(ob, ctime);
      }
      DEG_OBJECT_ITER_END;
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rendering (DRW_engines)
 * \{ */

static void drw_engines_cache_populate(draw::ObjectRef &ref,
                                       DupliCacheManager &dupli_cache,
                                       ExtractionGraph &extraction)
{
  if (ref.is_dupli() == false) {
    draw::drw_batch_cache_validate(ref.object);
  }
  else {
    dupli_cache.try_add(ref);
  }

  DRWContext &ctx = drw_get();
  if (ref.preview_overlay_only()) {
    DrawEngine::Pointer &overlay = ctx.view_data_active->overlay;
    if (overlay.instance && overlay.instance->used) {
      overlay.instance->object_sync(ref, *DRW_manager_get());
    }
  }
  else {
    ctx.view_data_active->foreach_enabled_engine(
        [&](DrawEngine &instance) { instance.object_sync(ref, *DRW_manager_get()); });
  }

  /* TODO: in the future it would be nice to generate once for all viewports.
   * But we need threaded DRW manager first. */
  if (ref.is_dupli() == false) {
    draw::drw_batch_cache_generate_requested(ref.object, *extraction.graph);
  }
  /* Batch generation for duplis happens after iter_callback. */
}

void DRWContext::sync(iter_callback_t iter_callback)
{
  /* Enable modules and init for next sync. */
  data->modules_begin_sync();

  DupliCacheManager dupli_handler;
  ExtractionGraph extraction;

  /* Custom callback defines the set of object to sync. */
  iter_callback(dupli_handler, extraction);

  dupli_handler.extract_all(extraction);
  for (Object *object : this->delayed_extraction) {
    draw::drw_batch_cache_generate_requested_evaluated_mesh_or_curve(object, *extraction.graph);
  }
  this->delayed_extraction.clear();

  extraction.work_and_wait();

  DRW_curves_update(*view_data_active->manager);
}

void DRWContext::engines_init_and_sync(iter_callback_t iter_callback)
{
  double start_time = BLI_time_now_seconds();

  view_data_active->foreach_enabled_engine([&](DrawEngine &instance) { instance.init(); });

  view_data_active->manager->begin_sync(this->obact);

  view_data_active->foreach_enabled_engine([&](DrawEngine &instance) { instance.begin_sync(); });

  sync(iter_callback);

  view_data_active->foreach_enabled_engine([&](DrawEngine &instance) { instance.end_sync(); });

  view_data_active->manager->end_sync();

  last_sync_time_ = float(BLI_time_now_seconds() - start_time);
}

/**
 * The render border is relative to the camera frame, which is rotated on screen when the camera
 * view is rolled. Engines can only render an axis aligned region, so they render the expanded
 * bounds of the rotated border. This masks out the pixels outside the border.
 */
static void drw_render_border_mask(const DRWContext &ctx)
{
  const View3D *v3d = ctx.v3d;
  const RegionView3D *rv3d = ctx.rv3d;

  /* Check if we need to do any render border masking. */
  if (v3d == nullptr || rv3d == nullptr || rv3d->persp != RV3D_CAMOB || v3d->camera == nullptr ||
      rv3d->camroll == 0.0f)
  {
    return;
  }

  bool uses_render_border = false;
  ctx.view_data_active->foreach_enabled_engine(
      [&](DrawEngine &instance) { uses_render_border |= instance.uses_render_border(); });
  if (!uses_render_border) {
    return;
  }

  rctf border, unrolled_border;
  if (!BKE_camera_view_render_border(ctx.scene,
                                     ctx.depsgraph,
                                     v3d,
                                     rv3d,
                                     int(ctx.size.x),
                                     int(ctx.size.y),
                                     &border,
                                     &unrolled_border))
  {
    return;
  }

  float roll_angle = rv3d->camroll;
  if ((rv3d->rflag & RV3D_FLIP_X) != 0) {
    roll_angle = -roll_angle;
  }

  /* Compute corners of the render border. */
  const float2 pivot = ctx.size * 0.5f;
  const float2x2 roll = math::from_rotation<float2x2>(math::AngleRadian(roll_angle));
  const float2 corner[4] = {
      pivot + roll * (float2(unrolled_border.xmin, unrolled_border.ymin) - pivot),
      pivot + roll * (float2(unrolled_border.xmax, unrolled_border.ymin) - pivot),
      pivot + roll * (float2(unrolled_border.xmax, unrolled_border.ymax) - pivot),
      pivot + roll * (float2(unrolled_border.xmin, unrolled_border.ymax) - pivot),
  };

  GPU_debug_group_begin("RenderBorderMask");

  gpu::FrameBuffer *previous_fb = GPU_framebuffer_active_get();

  DefaultFramebufferList *dfbl = ctx.viewport_framebuffer_list_get();
  GPU_framebuffer_viewport_reset(dfbl->default_fb);
  GPU_framebuffer_bind(dfbl->default_fb);

  GPU_matrix_push_projection();
  GPU_matrix_push();
  GPU_matrix_identity_set();
  GPU_matrix_ortho_set(0.0f, ctx.size.x, 0.0f, ctx.size.y, -1.0f, 1.0f);

  /* Replace the RGBA and depth pixels without blending. */
  GPU_blend(GPU_BLEND_NONE);
  GPU_depth_test(GPU_DEPTH_ALWAYS);
  GPU_depth_mask(true);
  GPU_color_mask(true, true, true, true);

  /* Scissor set to the expanded render border bounds. */
  rcti scissor;
  const rcti viewport_rect = {0, int(ctx.size.x), 0, int(ctx.size.y)};
  BLI_rcti_rctf_copy_floor(&scissor, &border);
  BLI_rcti_isect(&scissor, &viewport_rect, &scissor);
  GPU_scissor_test(true);
  GPU_scissor(scissor.xmin, scissor.ymin, BLI_rcti_size_x(&scissor), BLI_rcti_size_y(&scissor));

  GPU_apply_state();

  uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32_32);
  immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);
  immUniformColor4f(0.0f, 0.0f, 0.0f, 0.0f);

  /* Draw 4 quads to mask out the area outside the rotated border. */
  const float extend = 2.0f * (ctx.size.x + ctx.size.y);
  /* View space forward is -Z, and we have set the far plane at unit length. */
  const float far_z = -1.0f;

  immBegin(GPU_PRIM_TRIS, 6 * 4);
  for (const int i : IndexRange(4)) {
    const float2 v0 = corner[i];
    const float2 v1 = corner[(i + 1) % 4];
    const float2 tangent = math::normalize(v1 - v0);
    const float2 normal = float2(tangent.y, -tangent.x);
    const float2 quad[4] = {
        v0 - tangent * extend,
        v1 + tangent * extend,
        v1 + tangent * extend + normal * extend,
        v0 - tangent * extend + normal * extend,
    };
    for (const int j : {0, 1, 2, 0, 2, 3}) {
      immVertex3f(pos, quad[j].x, quad[j].y, far_z);
    }
  }
  immEnd();

  immUnbindProgram();

  GPU_scissor_test(false);

  GPU_matrix_pop();
  GPU_matrix_pop_projection();

  draw::command::StateSet::set();
  GPU_framebuffer_bind(previous_fb);

  GPU_debug_group_end();
}

void DRWContext::engines_draw_scene()
{
  double start_time = BLI_time_now_seconds();
  /* Start Drawing */
  draw::command::StateSet::set();

  bool render_border_masked = false;

  view_data_active->foreach_enabled_engine([&](DrawEngine &instance) {
#ifdef __APPLE__
    if (G.debug & G_DEBUG_GPU) {
      /* Put each engine inside their own command buffers. */
      GPU_flush();
    }
#endif

    if (&instance == view_data_active->overlay.instance && this->mode == DRWContext::VIEWPORT) {
      /* Mask the render result before the overlay engine. */
      drw_render_border_mask(*this);
      render_border_masked = true;
    }

    GPU_debug_group_begin(instance.name_get().c_str());
    instance.draw(*DRW_manager_get());
    GPU_debug_group_end();
  });

  if (!render_border_masked && this->mode == DRWContext::VIEWPORT) {
    drw_render_border_mask(*this);
  }

  /* Reset state after drawing */
  draw::command::StateSet::set();

  /* Fix 3D view "lagging" on APPLE and WIN32+NVIDIA. (See #56996, #61474) */
  if (GPU_type_matches_ex(GPU_DEVICE_ANY, GPU_OS_ANY, GPU_DRIVER_ANY, GPU_BACKEND_OPENGL)) {
    GPU_flush();
  }

  last_submission_time_ = float(BLI_time_now_seconds() - start_time);
}

void DRW_draw_region_engine_info(const BLFStyle &font_style,
                                 const BLFDrawParams &draw_params,
                                 int xoffset,
                                 int *yoffset,
                                 int line_height)
{
  BLFDrawParams params = draw_params;
  DRWContext &ctx = drw_get();
  ctx.view_data_active->foreach_enabled_engine([&](DrawEngine &instance) {
    if (instance.info[0] != '\0') {
      const char *buf_step = IFACE_(instance.info);
      do {
        const char *buf = buf_step;
        buf_step = BLI_strchr_or_end(buf, '\n');
        const int buf_len = buf_step - buf;
        *yoffset -= line_height;
        params.position = float3(xoffset, *yoffset, 0.0f);
        BLF_draw(font_style, params, StringRef(buf, buf_len));
      } while (*buf_step ? ((void)buf_step++, true) : false);
    }
  });
}

void DRWContext::enable_engines(bool gpencil_engine_needed, RenderEngineType *render_engine_type)
{
  DRWViewData &view_data = *this->view_data_active;

  SpaceLink *space_data = this->space_data;
  if (space_data && space_data->spacetype == SPACE_IMAGE) {
    if (DRW_engine_external_acquire_for_image_editor(this)) {
      view_data.external.set_used(true);
    }
    else {
      view_data.image.set_used(true);
    }
    view_data.overlay.set_used(true);
    return;
  }

  if (space_data && space_data->spacetype == SPACE_NODE) {
    /* Only enable when drawing the space image backdrop. */
    SpaceNode *snode = reinterpret_cast<SpaceNode *>(space_data);
    if ((snode->flag & SNODE_BACKDRAW) != 0) {
      view_data.image.set_used(true);
      view_data.overlay.set_used(true);
    }
    return;
  }

  if (ELEM(this->mode, DRWContext::SELECT_OBJECT, DRWContext::SELECT_OBJECT_MATERIAL)) {
    view_data.grease_pencil.set_used(gpencil_engine_needed);
    view_data.object_select.set_used(true);
    return;
  }

  if (ELEM(this->mode, DRWContext::SELECT_EDIT_MESH)) {
    view_data.edit_select.set_used(true);
    return;
  }

  if (ELEM(this->mode, DRWContext::DEPTH, DRWContext::DEPTH_ACTIVE_OBJECT)) {
    view_data.grease_pencil.set_used(gpencil_engine_needed);
    view_data.overlay.set_used(true);
    return;
  }

  /* Regular V3D drawing. */
  {
    const eDrawType drawtype = eDrawType(this->v3d->shading.type);
    const bool use_xray = XRAY_ENABLED(this->v3d);

    /* Base engine. */
    switch (drawtype) {
      case OB_WIRE:
      case OB_SOLID:
        view_data.workbench.set_used(true);
        break;
      case OB_MATERIAL:
      case OB_RENDER:
      default:
        if (render_engine_type == &DRW_engine_viewport_eevee_type) {
          view_data.eevee.set_used(true);
        }
        else if (render_engine_type == &DRW_engine_viewport_workbench_type) {
          view_data.workbench.set_used(true);
        }
        else if ((render_engine_type->flag & RE_INTERNAL) == 0) {
          view_data.external.set_used(true);
        }
        else {
          BLI_assert_unreachable();
        }
        break;
    }

    if ((drawtype >= OB_SOLID) || !use_xray) {
      view_data.grease_pencil.set_used(gpencil_engine_needed);
    }

    view_data.compositor.set_used(is_viewport_compositor_used());

    view_data.overlay.set_used(true);

#ifdef WITH_DRAW_DEBUG
    if (G.debug_value == 31) {
      view_data.edit_select_debug.set_used(true);
    }
#endif
  }
}

void DRWContext::engines_data_validate()
{
  DRW_view_data_free_unused(this->view_data_active);
}

static bool gpencil_object_is_excluded(View3D *v3d)
{
  if (v3d) {
    return ((v3d->object_type_exclude_viewport & (1 << OB_GREASE_PENCIL)) != 0);
  }
  return false;
}

static bool gpencil_any_exists(Depsgraph *depsgraph)
{
  return (DEG_id_type_any_exists(depsgraph, ID_GD_LEGACY) ||
          DEG_id_type_any_exists(depsgraph, ID_GP));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Callbacks
 * \{ */

#ifdef WITH_XR_OPENXR
static void drw_callbacks_xr(DRWContext &draw_ctx, const int cb_type)
{
  /* XR-specific callbacks (controllers and custom draw functions). */
  const View3D *v3d = draw_ctx.v3d;

  if ((v3d->flag2 & V3D_XR_SHOW_CONTROLLERS) != 0) {
    ARegionType *art = WM_xr_surface_controller_region_type_get();
    if (art) {
      ED_region_surface_draw_cb_draw(draw_ctx.evil_C, art, cb_type);
    }
  }
  if ((v3d->flag2 & V3D_XR_SHOW_CUSTOM_OVERLAYS) != 0) {
    SpaceType *st = BKE_spacetype_from_id(SPACE_VIEW3D);
    if (st) {
      ARegionType *art = BKE_regiontype_from_id(st, RGN_TYPE_XR);
      if (art) {
        ED_region_surface_draw_cb_draw(draw_ctx.evil_C, art, cb_type);
      }
    }
  }
}
#endif

static void drw_callbacks_pre_scene(DRWContext &draw_ctx)
{
  if (draw_ctx.evil_C == nullptr) {
    return;
  }

  const RegionView3D *rv3d = draw_ctx.rv3d;

  GPU_matrix_projection_set(rv3d->winmat);
  GPU_matrix_set(rv3d->viewmat);

  draw::command::StateSet::set();
  DRW_submission_start();

  if (draw_ctx.mode != DRWContext::VIEWPORT_XR) {
    /* Regular View3D region pre-view callbacks. */
    ED_region_draw_cb_draw(draw_ctx.evil_C, draw_ctx.region, REGION_DRAW_PRE_VIEW);

    /* View3D XR session mirror pre-view callbacks. */
#ifdef WITH_XR_OPENXR
    if ((draw_ctx.v3d->flag & V3D_XR_SESSION_MIRROR) != 0) {
      drw_callbacks_xr(draw_ctx, REGION_DRAW_PRE_VIEW);
    }
#endif
  }
#ifdef WITH_XR_OPENXR
  else {
    /* XR surface pre-view callbacks. */
    drw_callbacks_xr(draw_ctx, REGION_DRAW_PRE_VIEW);
  }
#endif

  DRW_submission_end();

  /* State is reset later at the beginning of `draw_ctx.engines_draw_scene()`. */
}

static void drw_callbacks_post_scene_view3d(DRWContext &draw_ctx)
{
  Depsgraph *depsgraph = draw_ctx.depsgraph;
  ARegion *region = draw_ctx.region;
  RegionView3D *rv3d = draw_ctx.rv3d;
  View3D *v3d = draw_ctx.v3d;

  const bool do_annotations = draw_show_annotation();

  DefaultFramebufferList *dfbl = DRW_context_get()->viewport_framebuffer_list_get();

  GPU_framebuffer_bind(dfbl->overlay_fb);

  GPU_matrix_projection_set(rv3d->winmat);
  GPU_matrix_set(rv3d->viewmat);

  /* annotations - temporary drawing buffer (3d space) */
  /* XXX: Or should we use a proper draw/overlay engine for this case? */
  if (do_annotations) {
    GPU_depth_test(GPU_DEPTH_NONE);
    /* XXX: as `scene->gpd` is not copied for copy-on-eval yet. */
    ED_annotation_draw_view3d(DEG_get_input_scene(depsgraph), depsgraph, v3d, region, true);
    GPU_depth_test(GPU_DEPTH_LESS_EQUAL);
  }

  if (draw_ctx.evil_C) {
    GPU_depth_test(GPU_DEPTH_NONE);
    /* Apply state for callbacks. */
    GPU_apply_state();

    ED_region_draw_cb_draw(draw_ctx.evil_C, draw_ctx.region, REGION_DRAW_POST_VIEW);

    /* View3D XR mirror view. */
#ifdef WITH_XR_OPENXR
    if ((v3d->flag & V3D_XR_SESSION_MIRROR) != 0) {
      drw_callbacks_xr(draw_ctx, REGION_DRAW_POST_VIEW);
    }
#endif

    /* Callback can be nasty and do whatever they want with the state.
     * Don't trust them! */
    draw::command::StateSet::set();

    /* Needed so gizmo isn't occluded. */
    if ((v3d->gizmo_flag & V3D_GIZMO_HIDE) == 0) {
      GPU_depth_test(GPU_DEPTH_NONE);
      DRW_draw_gizmo_3d(draw_ctx.evil_C, region);
    }

    GPU_depth_test(GPU_DEPTH_NONE);
    DRW_draw_region_info(draw_ctx.evil_C, region);

    /* Annotations - temporary drawing buffer (screen-space). */
    /* XXX: Or should we use a proper draw/overlay engine for this case? */
    if (((v3d->flag2 & V3D_HIDE_OVERLAYS) == 0) && (do_annotations)) {
      GPU_depth_test(GPU_DEPTH_NONE);
      /* XXX: as `scene->gpd` is not copied for copy-on-eval yet */
      ED_annotation_draw_view3d(DEG_get_input_scene(depsgraph), depsgraph, v3d, region, false);
    }

    if ((v3d->gizmo_flag & V3D_GIZMO_HIDE) == 0) {
      /* Draw 2D after region info so we can draw on top of the camera passepartout overlay.
       * 'DRW_draw_region_info' sets the projection in pixel-space. */
      GPU_depth_test(GPU_DEPTH_NONE);
      DRW_draw_gizmo_2d(draw_ctx.evil_C, region);
    }

    GPU_depth_test(GPU_DEPTH_LESS_EQUAL);
  }
}

#ifdef WITH_XR_OPENXR
static void drw_callbacks_post_scene_xr_surface(DRWContext &draw_ctx)
{
  Depsgraph *depsgraph = draw_ctx.depsgraph;
  ARegion *region = draw_ctx.region;
  RegionView3D *rv3d = draw_ctx.rv3d;
  View3D *v3d = draw_ctx.v3d;

  if (v3d && ((v3d->flag2 & V3D_SHOW_ANNOTATION) != 0)) {
    GPU_depth_test(GPU_DEPTH_NONE);
    /* XXX: as `scene->gpd` is not copied for copy-on-eval yet */
    ED_annotation_draw_view3d(DEG_get_input_scene(depsgraph), depsgraph, v3d, region, true);
    GPU_depth_test(GPU_DEPTH_LESS_EQUAL);
  }

  DefaultFramebufferList *dfbl = DRW_context_get()->viewport_framebuffer_list_get();

  draw::command::StateSet::set();

  GPU_framebuffer_bind(dfbl->overlay_fb);

  GPU_matrix_projection_set(rv3d->winmat);
  GPU_matrix_set(rv3d->viewmat);

  if (((v3d->flag2 & V3D_XR_SHOW_CONTROLLERS) != 0) ||
      ((v3d->flag2 & V3D_XR_SHOW_CUSTOM_OVERLAYS) != 0))
  {
    GPU_depth_test(GPU_DEPTH_NONE);
    GPU_apply_state();

    drw_callbacks_xr(draw_ctx, REGION_DRAW_POST_VIEW);

    draw::command::StateSet::set();
  }

  GPU_depth_test(GPU_DEPTH_LESS_EQUAL);
}
#endif

static void drw_callbacks_post_scene(DRWContext &draw_ctx)
{

  /* State has been reset at the end `draw_ctx.engines_draw_scene()`. */
  DRW_submission_start();

  if (draw_ctx.mode != DRWContext::VIEWPORT_XR) {
    /* Regular View3D post-view callbacks. */
    drw_callbacks_post_scene_view3d(draw_ctx);
  }
#ifdef WITH_XR_OPENXR
  else {
    /* XR surface post-view callbacks. */
    drw_callbacks_post_scene_xr_surface(draw_ctx);
  }
#endif

  DRW_submission_end();

  draw::command::StateSet::set();
}

static void drw_callbacks_pre_scene_2D(DRWContext &draw_ctx)
{
  if (draw_ctx.evil_C) {
    draw::command::StateSet::set();
    DRW_submission_start();
    ED_region_draw_cb_draw(draw_ctx.evil_C, draw_ctx.region, REGION_DRAW_PRE_VIEW);
    DRW_submission_end();
  }

  /* State is reset later at the beginning of `draw_ctx.engines_draw_scene()`. */
}

static void drw_callbacks_post_scene_2D(DRWContext &draw_ctx, View2D &v2d)
{
  const bool do_annotations = draw_show_annotation();
  const bool do_draw_gizmos = (draw_ctx.space_data->spacetype != SPACE_IMAGE);

  /* State has been reset at the end `draw_ctx.engines_draw_scene()`. */

  DRW_submission_start();
  if (draw_ctx.evil_C) {
    DefaultFramebufferList *dfbl = DRW_context_get()->viewport_framebuffer_list_get();

    GPU_framebuffer_bind(dfbl->overlay_fb);

    GPU_depth_test(GPU_DEPTH_NONE);
    GPU_matrix_push_projection();

    wmOrtho2(v2d.cur.xmin, v2d.cur.xmax, v2d.cur.ymin, v2d.cur.ymax);

    if (do_annotations) {
      ED_annotation_draw_view2d(draw_ctx.evil_C, true);
    }

    GPU_depth_test(GPU_DEPTH_NONE);

    ED_region_draw_cb_draw(draw_ctx.evil_C, draw_ctx.region, REGION_DRAW_POST_VIEW);

    GPU_matrix_pop_projection();
    /* Callback can be nasty and do whatever they want with the state.
     * Don't trust them! */
    draw::command::StateSet::set();

    GPU_depth_test(GPU_DEPTH_NONE);

    if (do_annotations) {
      ED_annotation_draw_view2d(draw_ctx.evil_C, false);
    }
  }

  ED_region_pixelspace(draw_ctx.region);

  if (do_draw_gizmos) {
    GPU_depth_test(GPU_DEPTH_NONE);
    DRW_draw_gizmo_2d(draw_ctx.evil_C, draw_ctx.region);
  }

  DRW_submission_end();

  draw::command::StateSet::set();
}

DRWTextStore *DRW_text_cache_ensure()
{
  DRWContext &draw_ctx = drw_get();
  BLI_assert(draw_ctx.text_store_p);
  if (*draw_ctx.text_store_p == nullptr) {
    *draw_ctx.text_store_p = DRW_text_cache_create();
  }
  return *draw_ctx.text_store_p;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Main Draw Loops (DRW_draw)
 * \{ */

/**
 * Used for both regular and off-screen drawing.
 * The global `DRWContext` needs to be set before calling this function.
 */
static void drw_draw_render_loop_3d(DRWContext &draw_ctx, RenderEngineType *engine_type)
{
  using namespace blender::draw;
  Depsgraph *depsgraph = draw_ctx.depsgraph;
  View3D *v3d = draw_ctx.v3d;

  /* Check if scene needs to perform the populate loop */
  const bool internal_engine = (engine_type->flag & RE_INTERNAL) != 0;
  const bool draw_type_render = v3d->shading.type == OB_RENDER;
  const bool overlays_on = (v3d->flag2 & V3D_HIDE_OVERLAYS) == 0;
  const bool gpencil_engine_needed = DRW_render_check_grease_pencil(depsgraph, v3d);
  const bool do_populate_loop = internal_engine || overlays_on || !draw_type_render ||
                                gpencil_engine_needed;

  auto should_draw_object = [&](Object &ob, const DupliObject *dupli) -> DrawFilter {
    return draw_filter_from_viewport_object_for_draw(draw_ctx, ob, dupli);
  };

  draw_ctx.enable_engines(gpencil_engine_needed, engine_type);
  draw_ctx.engines_data_validate();
  draw_ctx.engines_init_and_sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    /* Only iterate over objects for internal engines or when overlays are enabled */
    if (do_populate_loop) {
      foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
        drw_engines_cache_populate(ob_ref, duplis, extraction);
      });
    }
  });

  /* No frame-buffer allowed before drawing. */
  BLI_assert(GPU_framebuffer_active_get() == GPU_framebuffer_back_get());
  GPU_framebuffer_bind(draw_ctx.default_framebuffer());
  GPU_framebuffer_clear_depth_stencil(draw_ctx.default_framebuffer(), 1.0f, 0xFF);

  drw_callbacks_pre_scene(draw_ctx);
  draw_ctx.engines_draw_scene();
  drw_callbacks_post_scene(draw_ctx);

  if (WM_draw_region_get_bound_viewport(draw_ctx.region)) {
    /* Don't unbind the frame-buffer yet in this case and let
     * GPU_viewport_unbind do it, so that we can still do further
     * drawing of action zones on top. */
  }
  else {
    GPU_framebuffer_restore();
  }
}

static void drw_draw_render_loop_2d(DRWContext &draw_ctx)
{
  using namespace blender::draw;

  ARegion *region = draw_ctx.region;

  bool do_populate_loop = false;
  if (draw_ctx.space_data->spacetype == SPACE_IMAGE) {
    const SpaceImage *space_image = reinterpret_cast<const SpaceImage *>(draw_ctx.space_data);
    const bool show_overlays = space_image->overlay.flag & SI_OVERLAY_SHOW_OVERLAYS;
    const bool space_mode_is_uv = space_image->mode == SI_MODE_UV;
    const bool space_mode_is_paint = space_image->mode == SI_MODE_PAINT;
    const bool show_paint_uv_guide = space_mode_is_paint &&
                                     !(space_image->flag & SI_NO_DRAW_UV_GUIDE);
    do_populate_loop = show_overlays && (space_mode_is_uv || show_paint_uv_guide);
  }

  draw_ctx.enable_engines();
  draw_ctx.engines_data_validate();
  draw_ctx.engines_init_and_sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    /* Only iterate over objects when overlay uses object data. */
    if (!do_populate_loop) {
      return;
    }

    /* Only selected and/or active objects can ever be drawn to 2D editors. */
    auto should_draw_object = [&](Object &ob, const DupliObject * /*dupli*/) -> DrawFilter {
      if (ob.base_flag & BASE_SELECTED) {
        return DrawFilter::Draw;
      }
      if (&ob == draw_ctx.obact) {
        return DrawFilter::DrawNonRecursive;
      }
      return DrawFilter::SkipRecursive;
    };

    foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
      drw_engines_cache_populate(ob_ref, duplis, extraction);
    });
  });

  /* No frame-buffer allowed before drawing. */
  BLI_assert(GPU_framebuffer_active_get() == GPU_framebuffer_back_get());
  GPU_framebuffer_bind(draw_ctx.default_framebuffer());
  GPU_framebuffer_clear_depth_stencil(draw_ctx.default_framebuffer(), 1.0f, 0xFF);

  drw_callbacks_pre_scene_2D(draw_ctx);
  draw_ctx.engines_draw_scene();
  drw_callbacks_post_scene_2D(draw_ctx, region->v2d);

  if (WM_draw_region_get_bound_viewport(region)) {
    /* Don't unbind the frame-buffer yet in this case and let
     * GPU_viewport_unbind do it, so that we can still do further
     * drawing of action zones on top. */
  }
  else {
    GPU_framebuffer_restore();
  }
}

void DRW_draw_view(const bContext *C)
{
  Depsgraph *depsgraph = CTX_data_expect_evaluated_depsgraph(C);
  ARegion *region = CTX_wm_region(C);
  View3D *v3d = CTX_wm_view3d(C);
  GPUViewport *viewport = WM_draw_region_get_bound_viewport(region);

  DRWContext draw_ctx(DRWContext::VIEWPORT, depsgraph, viewport, C);
  draw_ctx.acquire_data();

  if (draw_ctx.v3d) {
    Scene *scene = DEG_get_evaluated_scene(depsgraph);
    RenderEngineType *engine_type = ED_view3d_engine_type(scene, draw_ctx.v3d->shading.type);

    draw_ctx.options.draw_background = (scene->r.alphamode == R_ADDSKY) ||
                                       (draw_ctx.v3d->shading.type != OB_RENDER);

    drw_draw_render_loop_3d(draw_ctx, engine_type);
  }
  else {
    drw_draw_render_loop_2d(draw_ctx);
  }
  if (v3d) {
    v3d->runtime.last_sync_time = draw_ctx.last_sync_time();
    v3d->runtime.last_submission_time = draw_ctx.last_submission_time();
  }
  draw_ctx.release_data();
}

void DRW_draw_render_loop_offscreen(Depsgraph *depsgraph,
                                    RenderEngineType *engine_type,
                                    ARegion *region,
                                    View3D *v3d,
                                    bContext *context,
                                    const bool is_image_render,
                                    const bool draw_background,
                                    const bool do_color_management,
                                    GPUOffScreen *ofs,
                                    GPUViewport *viewport)
{
  const bool is_xr_surface = ((v3d->flag & V3D_XR_SESSION_SURFACE) != 0);

  /* Create temporary viewport if needed or update the existing viewport. */
  GPUViewport *render_viewport = viewport;
  if (viewport == nullptr) {
    render_viewport = GPU_viewport_create();
  }

  GPU_viewport_bind_from_offscreen(render_viewport, ofs, is_xr_surface);

  /* Just here to avoid an assert but shouldn't be required in practice. */
  GPU_framebuffer_restore();

  /* TODO(fclem): We might want to differentiate between render preview and offscreen render in the
   * future. The later can do progressive rendering. */
  BLI_assert(is_xr_surface == !is_image_render);
  UNUSED_VARS_NDEBUG(is_image_render);
  DRWContext::Mode mode = is_xr_surface ? DRWContext::VIEWPORT_XR : DRWContext::VIEWPORT_RENDER;

  DRWContext draw_ctx(mode, depsgraph, render_viewport, context, region, v3d);
  draw_ctx.acquire_data();
  draw_ctx.options.draw_background = draw_background;

  drw_draw_render_loop_3d(draw_ctx, engine_type);

  draw_ctx.release_data();

  if (draw_background) {
    /* HACK(@fclem): In this case we need to make sure the final alpha is 1.
     * We use the blend mode to ensure that. A better way to fix that would
     * be to do that in the color-management shader. */
    GPU_offscreen_bind(ofs, false);
    GPU_clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    /* Pre-multiply alpha over black background. */
    GPU_blend(GPU_BLEND_ALPHA_PREMULT);
  }

  GPU_matrix_identity_set();
  GPU_matrix_identity_projection_set();
  const bool do_overlays = (v3d->flag2 & V3D_HIDE_OVERLAYS) == 0 ||
                           ELEM(v3d->shading.type, OB_WIRE, OB_SOLID) ||
                           (ELEM(v3d->shading.type, OB_MATERIAL) &&
                            (v3d->shading.flag & V3D_SHADING_SCENE_WORLD) == 0) ||
                           (ELEM(v3d->shading.type, OB_RENDER) &&
                            (v3d->shading.flag & V3D_SHADING_SCENE_WORLD_RENDER) == 0);
  GPU_viewport_unbind_from_offscreen(render_viewport, ofs, do_color_management, do_overlays);

  if (draw_background) {
    /* Reset default. */
    GPU_blend(GPU_BLEND_NONE);
  }

  /* Free temporary viewport. */
  if (viewport == nullptr) {
    GPU_viewport_free(render_viewport);
  }
}

static bool depsgraph_contains_visible_grease_pencil_geometry(
    Depsgraph *depsgraph, const bool skip_grease_pencil_objects)
{
  using namespace blender::bke;
  bool found = false;
  DEG_foreach_ID(depsgraph, [&](const ID *id) {
    const ID *id_eval = DEG_get_evaluated_id(depsgraph, id);
    if (found) {
      return;
    }
    if (id_eval->id_type() == ID_OB) {
      const Object *ob = reinterpret_cast<const Object *>(id_eval);
      if (skip_grease_pencil_objects && ob->type == OB_GREASE_PENCIL) {
        return;
      }
      const bool is_self_visible = BKE_object_visibility(ob, DAG_EVAL_RENDER) & OB_VISIBLE_SELF;
      const bool contains_grease_pencil_geometry =
          ob->runtime->contained_geometry_types &
          uint16_t(1 << size_t(GeometryComponent::Type::GreasePencil));
      if (is_self_visible && contains_grease_pencil_geometry) {
        found = true;
      }
    }
  });
  return found;
}

bool DRW_render_check_grease_pencil(Depsgraph *depsgraph, View3D *v3d)
{
  if (v3d && gpencil_object_is_excluded(v3d)) {
    /* Grease pencil generated by other object types follows the visibility of their type,
     * the grease pencil objects themselves are hidden by the per object filter. */
    return depsgraph_contains_visible_grease_pencil_geometry(depsgraph, true);
  }

  if (gpencil_any_exists(depsgraph)) {
    return true;
  }

  return depsgraph_contains_visible_grease_pencil_geometry(depsgraph, false);
}

void DRW_render_gpencil(RenderEngine *engine, Depsgraph *depsgraph)
{
  using namespace blender::draw;
  /* This function should only be called if there are grease pencil objects,
   * especially important to avoid failing in background renders without GPU context. */
  BLI_assert(DRW_render_check_grease_pencil(depsgraph));

  Scene *scene = DEG_get_evaluated_scene(depsgraph);
  ViewLayer *view_layer = DEG_get_evaluated_view_layer(depsgraph);
  RenderResult *render_result = RE_engine_get_result(engine);
  RenderLayer *render_layer = RE_GetRenderLayer(render_result, view_layer->name);
  if (render_layer == nullptr) {
    return;
  }

  Render *render = engine->re;

  DRW_render_context_enable(render);

  DRWContext draw_ctx(DRWContext::RENDER, depsgraph, {engine->resolution_x, engine->resolution_y});
  draw_ctx.acquire_data();
  draw_ctx.options.draw_background = scene->r.alphamode == R_ADDSKY;

  /* Main rendering. */
  rctf view_rect;
  rcti render_rect;
  RE_GetViewPlane(render, &view_rect, &render_rect);
  if (BLI_rcti_is_empty(&render_rect)) {
    BLI_rcti_init(&render_rect, 0, draw_ctx.size[0], 0, draw_ctx.size[1]);
  }

  for (RenderView *render_view = render_result->views.first(); render_view != nullptr;
       render_view = render_view->next)
  {
    RE_SetActiveRenderView(render, render_view->name);
    gpencil::Engine::render_to_image(engine, render_layer, render_rect);
  }

  command::StateSet::set();

  GPU_depth_test(GPU_DEPTH_NONE);

  gpu::TexturePool::get().reset(true);

  draw_ctx.release_data();

  /* Restore Drawing area. */
  GPU_framebuffer_restore();

  DRW_render_context_disable(render);
}

void DRW_render_to_image(
    RenderEngine *engine,
    Depsgraph *depsgraph,
    std::function<void(RenderEngine *, RenderLayer *, const rcti)> render_view_cb,
    std::function<void(RenderResult *)> store_metadata_cb)
{
  using namespace blender::draw;
  Scene *scene = DEG_get_evaluated_scene(depsgraph);
  ViewLayer *view_layer = DEG_get_evaluated_view_layer(depsgraph);
  Render *render = engine->re;

  /* IMPORTANT: We don't support immediate mode in render mode!
   * This shall remain in effect until immediate mode supports
   * multiple threads. */

  /* Begin GPU workload Boundary */
  GPU_render_begin();

  DRWContext draw_ctx(DRWContext::RENDER, depsgraph, {engine->resolution_x, engine->resolution_y});
  draw_ctx.acquire_data();
  draw_ctx.options.draw_background = scene->r.alphamode == R_ADDSKY;

  /* Main rendering. */
  rctf view_rect;
  rcti render_rect;
  RE_GetViewPlane(render, &view_rect, &render_rect);
  if (BLI_rcti_is_empty(&render_rect)) {
    BLI_rcti_init(&render_rect, 0, draw_ctx.size[0], 0, draw_ctx.size[1]);
  }

  /* Reset state before drawing */
  command::StateSet::set();

  /* set default viewport */
  GPU_viewport(0, 0, draw_ctx.size[0], draw_ctx.size[1]);

  /* Init render result. */
  RenderResult *render_result = RE_engine_begin_result(engine,
                                                       0,
                                                       0,
                                                       draw_ctx.size[0],
                                                       draw_ctx.size[1],
                                                       view_layer->name,
                                                       /*RR_ALL_VIEWS*/ nullptr);
  RenderLayer *render_layer = render_result->layers.first();
  for (RenderView *render_view = render_result->views.first(); render_view != nullptr;
       render_view = render_view->next)
  {
    RE_SetActiveRenderView(render, render_view->name);
    render_view_cb(engine, render_layer, render_rect);
  }

  RE_engine_end_result(engine, render_result, false, false, false);

  store_metadata_cb(RE_engine_get_result(engine));

  GPU_framebuffer_restore();

  gpu::TexturePool::get().reset(true);

  draw_ctx.release_data();
  DRW_cache_free_old_subdiv();

  /* End GPU workload Boundary */
  GPU_render_end();
}

void DRW_render_object_iter(
    RenderEngine *engine,
    Depsgraph *depsgraph,
    std::function<void(draw::ObjectRef &, RenderEngine *, Depsgraph *)> callback)
{
  using namespace blender::draw;

  DRWContext &draw_ctx = drw_get();

  /* Without a viewport there are no viewport settings to hide objects, draw everything. */
  auto should_draw_object_all = [](Object & /*ob*/, const DupliObject * /*dupli*/) -> DrawFilter {
    return DrawFilter::Draw;
  };
  auto should_draw_object_viewport = [&](Object &ob, const DupliObject *dupli) -> DrawFilter {
    return draw_filter_from_viewport_object_for_draw(draw_ctx, ob, dupli);
  };
  FunctionRef<DrawFilter(Object &, const DupliObject *)> should_draw_object =
      should_draw_object_viewport;
  if (draw_ctx.v3d == nullptr) {
    should_draw_object = should_draw_object_all;
  }

  draw_ctx.sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
      if (ob_ref.is_dupli() == false) {
        draw::drw_batch_cache_validate(ob_ref.object);
      }
      else {
        duplis.try_add(ob_ref);
      }
      callback(ob_ref, engine, depsgraph);
      if (ob_ref.is_dupli() == false) {
        draw::drw_batch_cache_generate_requested(ob_ref.object, *extraction.graph);
      }
      /* Batch generation for duplis happens after iter_callback. */
    });
  });
}

void DRW_custom_pipeline_begin(DRWContext &draw_ctx, Depsgraph * /*depsgraph*/)
{
  draw_ctx.acquire_data();
  draw_ctx.data->modules_begin_sync();
}

void DRW_custom_pipeline_end(DRWContext &draw_ctx)
{
  GPU_framebuffer_restore();

  /* The use of custom pipeline in other thread using the same
   * resources as the main thread (viewport) may lead to data
   * races and undefined behavior on certain drivers. Using
   * GPU_finish to sync seems to fix the issue. (see #62997) */
  GPUBackendType type = GPU_backend_get_type();
  if (type == GPU_BACKEND_OPENGL) {
    GPU_finish();
  }

  gpu::TexturePool::get().reset(true);
  draw_ctx.release_data();
}

void DRW_cache_restart()
{
  using namespace blender::draw;
  DRWContext &draw_ctx = drw_get();
  draw_ctx.data->modules_exit();
  draw_ctx.acquire_data();
  draw_ctx.data->modules_begin_sync();
}

void DRW_render_set_time(RenderEngine *engine, Depsgraph *depsgraph, int frame, float subframe)
{
  DRWContext &draw_ctx = drw_get();
  RE_engine_frame_set(engine, frame, subframe);
  draw_ctx.scene = DEG_get_evaluated_scene(depsgraph);
  draw_ctx.view_layer = DEG_get_evaluated_view_layer(depsgraph);
}

static struct DRWSelectBuffer {
  gpu::FrameBuffer *framebuffer_depth_only;
  gpu::Texture *texture_depth;
} g_select_buffer = {nullptr};

static void draw_select_framebuffer_depth_only_setup(const int size[2])
{
  if (g_select_buffer.framebuffer_depth_only == nullptr) {
    g_select_buffer.framebuffer_depth_only = GPU_framebuffer_create("framebuffer_depth_only");
  }

  if ((g_select_buffer.texture_depth != nullptr) &&
      ((GPU_texture_width(g_select_buffer.texture_depth) != size[0]) ||
       (GPU_texture_height(g_select_buffer.texture_depth) != size[1])))
  {
    GPU_texture_free(g_select_buffer.texture_depth);
    g_select_buffer.texture_depth = nullptr;
  }

  if (g_select_buffer.texture_depth == nullptr) {
    eGPUTextureUsage usage = GPU_TEXTURE_USAGE_SHADER_READ | GPU_TEXTURE_USAGE_ATTACHMENT;
    g_select_buffer.texture_depth = GPU_texture_create_2d(
        "select_depth", size[0], size[1], 1, gpu::TextureFormat::SFLOAT_32_DEPTH, usage, nullptr);

    GPU_framebuffer_texture_attach(
        g_select_buffer.framebuffer_depth_only, g_select_buffer.texture_depth, 0, 0);

    GPU_framebuffer_check_valid(g_select_buffer.framebuffer_depth_only, nullptr);
  }
}

void DRW_draw_select_loop(Depsgraph *depsgraph,
                          ARegion *region,
                          View3D *v3d,
                          bool draw_surface,
                          bool /*use_nearest*/,
                          const bool do_material_sub_selection,
                          const rcti *rect,
                          DRW_SelectPassFn select_pass_fn,
                          void *select_pass_user_data,
                          DRW_ObjectFilterFn object_filter_fn,
                          void *object_filter_user_data)
{
  using namespace blender::draw;
  const int viewport_size[2] = {BLI_rcti_size_x(rect), BLI_rcti_size_y(rect)};

  const bool use_gpencil = !draw_surface && DRW_render_check_grease_pencil(depsgraph, v3d);

  DRWContext::Mode mode = do_material_sub_selection ? DRWContext::SELECT_OBJECT_MATERIAL :
                                                      DRWContext::SELECT_OBJECT;

  DRWContext draw_ctx(mode, depsgraph, viewport_size, nullptr, region, v3d);
  draw_ctx.acquire_data();
  draw_ctx.enable_engines(use_gpencil);
  draw_ctx.engines_data_validate();
  draw_ctx.engines_init_and_sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    auto should_draw_object = [&](Object &ob, const DupliObject *dupli) -> DrawFilter {
      return draw_filter_from_viewport_object_for_select(
          draw_ctx, ob, dupli, object_filter_fn, object_filter_user_data);
    };

    foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
      drw_engines_cache_populate(ob_ref, duplis, extraction);
    });
  });

  /* Setup frame-buffer. */
  draw_select_framebuffer_depth_only_setup(viewport_size);
  GPU_framebuffer_bind(g_select_buffer.framebuffer_depth_only);
  GPU_framebuffer_clear_depth(g_select_buffer.framebuffer_depth_only, 1.0f);

  /* WORKAROUND: Needed for Select-Next for keeping the same code-flow as Overlay-Next. */
  /* TODO(pragma37): Some engines retrieve the depth texture before this point (See #132922).
   * Check with @fclem. */
  BLI_assert(DRW_context_get()->viewport_texture_list_get()->depth == nullptr);
  DRW_context_get()->viewport_texture_list_get()->depth = g_select_buffer.texture_depth;

  drw_callbacks_pre_scene(draw_ctx);
  /* Only 1-2 passes. */
  while (true) {
    if (!select_pass_fn(DRW_SELECT_PASS_PRE, select_pass_user_data)) {
      break;
    }
    draw_ctx.engines_draw_scene();
    if (!select_pass_fn(DRW_SELECT_PASS_POST, select_pass_user_data)) {
      break;
    }
  }

  /* WORKAROUND: Do not leave ownership to the viewport list. */
  DRW_context_get()->viewport_texture_list_get()->depth = nullptr;

  draw_ctx.release_data();

  GPU_framebuffer_restore();
}

void DRW_draw_depth_loop(Depsgraph *depsgraph,
                         ARegion *region,
                         View3D *v3d,
                         GPUViewport *viewport,
                         const bool use_gpencil,
                         const bool use_only_selected,
                         const bool use_only_active_object)
{
  using namespace blender::draw;

  DRWContext draw_ctx(use_only_active_object ? DRWContext::DEPTH_ACTIVE_OBJECT : DRWContext::DEPTH,
                      depsgraph,
                      viewport,
                      nullptr,
                      region,
                      v3d);
  draw_ctx.acquire_data();
  draw_ctx.enable_engines(use_gpencil);
  draw_ctx.engines_init_and_sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    auto should_draw_object = [&](Object &ob, const DupliObject *dupli) -> DrawFilter {
      if (const DrawFilter filter = draw_filter_from_viewport_object_for_draw(draw_ctx, ob, dupli);
          filter != DrawFilter::Draw)
      {
        return filter;
      }
      if (use_only_selected && !(ob.base_flag & BASE_SELECTED)) {
        return DrawFilter::Skip;
      }
      return DrawFilter::Draw;
    };

    if (use_only_active_object) {
      draw::ObjectRef ob_ref(draw_ctx.obact);
      drw_engines_cache_populate(ob_ref, duplis, extraction);
    }
    else {
      foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
        drw_engines_cache_populate(ob_ref, duplis, extraction);
      });
    }
  });

  /* Setup frame-buffer. */
  gpu::Texture *depth_tx = GPU_viewport_depth_texture(viewport);
  gpu::FrameBuffer *depth_fb = nullptr;
  GPU_framebuffer_ensure_config(&depth_fb,
                                {
                                    GPU_ATTACHMENT_TEXTURE(depth_tx),
                                    GPU_ATTACHMENT_NONE,
                                });
  GPU_framebuffer_bind(depth_fb);
  GPU_framebuffer_clear_depth(depth_fb, 1.0f);

  draw_ctx.engines_draw_scene();

  /* TODO: Reading depth for operators should be done here. */

  GPU_framebuffer_restore();
  GPU_framebuffer_free(depth_fb);

  draw_ctx.release_data();
}

void DRW_draw_select_id(Depsgraph *depsgraph, ARegion *region, View3D *v3d)
{
  SELECTID_Context *sel_ctx = DRW_select_engine_context_get();
  GPUViewport *viewport = WM_draw_region_get_viewport(region);
  if (!viewport) {
    /* Selection engine requires a viewport.
     * TODO(@germano): This should be done internally in the engine. */
    sel_ctx->max_index_drawn_len = 1;
    return;
  }

  using namespace blender::draw;

  /* Make sure select engine gets the correct vertex size. */
  ui::theme::theme_set(SPACE_VIEW3D, RGN_TYPE_WINDOW);

  DRWContext draw_ctx(DRWContext::SELECT_EDIT_MESH, depsgraph, viewport, nullptr, region, v3d);
  draw_ctx.acquire_data();
  draw_ctx.enable_engines();
  draw_ctx.engines_init_and_sync([&](DupliCacheManager &duplis, ExtractionGraph &extraction) {
    for (Object *obj_eval : sel_ctx->objects) {
      draw::ObjectRef ob_ref(obj_eval);
      drw_engines_cache_populate(ob_ref, duplis, extraction);
    }

    if (RETOPOLOGY_ENABLED(v3d) && !XRAY_ENABLED(v3d)) {
      auto should_draw_object = [&](Object &ob, const DupliObject *dupli) -> DrawFilter {
        if (const DrawFilter filter = draw_filter_from_viewport_object_for_draw(
                draw_ctx, ob, dupli);
            filter != DrawFilter::Draw)
        {
          return filter;
        }
        if (ob.type != OB_MESH) {
          /* The iterator has evaluated meshes for all solid objects.
           * It also has non-mesh objects however, which are not supported here. */
          return DrawFilter::Skip;
        }
        if (DRW_object_is_in_edit_mode(&ob)) {
          /* Only background (non-edit) objects are used for occlusion. */
          return DrawFilter::Skip;
        }
        return DrawFilter::Draw;
      };

      foreach_obref_in_scene(draw_ctx, should_draw_object, [&](ObjectRef &ob_ref) {
        drw_engines_cache_populate(ob_ref, duplis, extraction);
      });
    }
  });

  draw_ctx.engines_draw_scene();

  draw_ctx.release_data();
}

bool DRW_draw_in_progress()
{
  return DRWContext::is_active();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Draw Manager State
 * \{ */

const DRWContext *DRW_context_get()
{
  return &drw_get();
}

bool DRWContext::is_playback() const
{
  if (this->evil_C != nullptr) {
    wmWindowManager *wm = CTX_wm_manager(this->evil_C);
    return ED_screen_animation_playing(wm) != nullptr;
  }
  return false;
}

bool DRWContext::is_navigating() const
{
  return (rv3d) && (rv3d->runtime->tags & (bke::RV3D_TAG_NAVIGATING | bke::RV3D_TAG_PAINTING));
}

bool DRWContext::is_painting() const
{
  return (rv3d) && (rv3d->runtime->tags & (bke::RV3D_TAG_PAINTING));
}

bool DRWContext::is_transforming() const
{
  return (G.moving & (G_TRANSFORM_OBJ | G_TRANSFORM_EDIT)) != 0;
}

bool DRWContext::is_viewport_compositor_used() const
{
  if (!this->v3d || !this->rv3d) {
    return false;
  }

  return bke::compositor::is_viewport_compositor_enabled(*this->v3d, *this->rv3d) &&
         bke::compositor::is_enabled(*this->scene, bke::compositor::ExecutionMode::Preview);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name DRW_engines
 * \{ */

void DRW_engines_register()
{
  RE_engines_register(&DRW_engine_viewport_eevee_type);
  RE_engines_register(&DRW_engine_viewport_workbench_type);
}

void DRW_engines_free()
{
  eevee::Engine::free_static();
  workbench::Engine::free_static();
  draw::gpencil::Engine::free_static();
  image_engine::Engine::free_static();
  draw::overlay::Engine::free_static();
  draw::edit_select::Engine::free_static();
#ifdef WITH_DRAW_DEBUG
  draw::edit_select_debug::Engine::free_static();
#endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name DRW_module
 * \{ */

void DRW_module_init()
{
  using namespace blender::draw;
  /* setup callbacks */
  BKE_curve_batch_cache_dirty_tag_cb = DRW_curve_batch_cache_dirty_tag;
  BKE_curve_batch_cache_free_cb = DRW_curve_batch_cache_free;

  BKE_mesh_batch_cache_dirty_tag_cb = DRW_mesh_batch_cache_dirty_tag;
  BKE_mesh_batch_cache_free_cb = DRW_mesh_batch_cache_free;

  BKE_lattice_batch_cache_dirty_tag_cb = DRW_lattice_batch_cache_dirty_tag;
  BKE_lattice_batch_cache_free_cb = DRW_lattice_batch_cache_free;

  BKE_particle_batch_cache_dirty_tag_cb = DRW_particle_batch_cache_dirty_tag;
  BKE_particle_batch_cache_free_cb = DRW_particle_batch_cache_free;

  BKE_curves_batch_cache_dirty_tag_cb = DRW_curves_batch_cache_dirty_tag;
  BKE_curves_batch_cache_free_cb = DRW_curves_batch_cache_free;

  BKE_pointcloud_batch_cache_dirty_tag_cb = DRW_pointcloud_batch_cache_dirty_tag;
  BKE_pointcloud_batch_cache_free_cb = DRW_pointcloud_batch_cache_free;

  BKE_gsplat_batch_cache_dirty_tag_cb = DRW_gsplat_batch_cache_dirty_tag;
  BKE_gsplat_batch_cache_free_cb = DRW_gsplat_batch_cache_free;

  BKE_volume_batch_cache_dirty_tag_cb = DRW_volume_batch_cache_dirty_tag;
  BKE_volume_batch_cache_free_cb = DRW_volume_batch_cache_free;

  BKE_grease_pencil_batch_cache_dirty_tag_cb = DRW_grease_pencil_batch_cache_dirty_tag;
  BKE_grease_pencil_batch_cache_free_cb = DRW_grease_pencil_batch_cache_free;

  BKE_subsurf_modifier_free_gpu_cache_cb = DRW_subdiv_cache_free;
}

void DRW_module_exit()
{
  GPU_TEXTURE_FREE_SAFE(g_select_buffer.texture_depth);
  GPU_FRAMEBUFFER_FREE_SAFE(g_select_buffer.framebuffer_depth_only);

  DRW_shaders_free();
}

/** \} */

}  // namespace blender
