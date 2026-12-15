/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_math_base_c.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_brush_types.h"
#include "DNA_scene_types.h"

#include "BKE_paint.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "bmesh.hh"

namespace blender {

static const EnumPropertyItem rna_enum_particle_edit_hair_brush_items_data[] = {
    {PE_BRUSH_COMB, "COMB", 0, "Comb", "Comb hairs"},
    {PE_BRUSH_SMOOTH, "SMOOTH", 0, "Smooth", "Smooth hairs"},
    {PE_BRUSH_ADD, "ADD", 0, "Add", "Add hairs"},
    {PE_BRUSH_LENGTH, "LENGTH", 0, "Length", "Make hairs longer or shorter"},
    {PE_BRUSH_PUFF, "PUFF", 0, "Puff", "Make hairs stand up"},
    {PE_BRUSH_CUT, "CUT", 0, "Cut", "Cut hairs"},
    {PE_BRUSH_WEIGHT, "WEIGHT", 0, "Weight", "Weight hair particles"},
};

const Span<EnumPropertyItem> rna_enum_particle_edit_hair_brush_items =
    rna_enum_particle_edit_hair_brush_items_data;

#ifndef RNA_RUNTIME
static const EnumPropertyItem rna_enum_gpencil_lock_axis_items[] = {
    {GP_LOCKAXIS_VIEW,
     "VIEW",
     ICON_RESTRICT_VIEW_ON,
     "View",
     "Align strokes to current view plane"},
    {GP_LOCKAXIS_Y,
     "AXIS_Y",
     ICON_AXIS_FRONT,
     "Front (X-Z)",
     "Project strokes to plane locked to Y"},
    {GP_LOCKAXIS_X,
     "AXIS_X",
     ICON_AXIS_SIDE,
     "Side (Y-Z)",
     "Project strokes to plane locked to X"},
    {GP_LOCKAXIS_Z, "AXIS_Z", ICON_AXIS_TOP, "Top (X-Y)", "Project strokes to plane locked to Z"},
    {GP_LOCKAXIS_CURSOR,
     "CURSOR",
     ICON_PIVOT_CURSOR,
     "Cursor",
     "Align strokes to current 3D cursor orientation"},
};

static const EnumPropertyItem rna_enum_gpencil_paint_mode[] = {
    {GPPAINT_FLAG_USE_MATERIAL,
     "MATERIAL",
     0,
     "Material",
     "Paint using the active material base color"},
    {GPPAINT_FLAG_USE_VERTEXCOLOR,
     "VERTEXCOLOR",
     0,
     "Color Attribute",
     "Paint the material with a color attribute"},
};
#endif

static const EnumPropertyItem rna_enum_canvas_source_items[] = {
    {PAINT_CANVAS_SOURCE_COLOR_ATTRIBUTE, "COLOR_ATTRIBUTE", 0, "Color Attribute", ""},
    {PAINT_CANVAS_SOURCE_MATERIAL, "MATERIAL", 0, "Material", ""},
    {PAINT_CANVAS_SOURCE_IMAGE, "IMAGE", 0, "Image", ""},
};

static const EnumPropertyItem rna_enum_symmetrize_direction_items_data[] = {
    {BMO_SYMMETRIZE_NEGATIVE_X, "NEGATIVE_X", 0, "-X to +X", ""},
    {BMO_SYMMETRIZE_POSITIVE_X, "POSITIVE_X", 0, "+X to -X", ""},

    {BMO_SYMMETRIZE_NEGATIVE_Y, "NEGATIVE_Y", 0, "-Y to +Y", ""},
    {BMO_SYMMETRIZE_POSITIVE_Y, "POSITIVE_Y", 0, "+Y to -Y", ""},

    {BMO_SYMMETRIZE_NEGATIVE_Z, "NEGATIVE_Z", 0, "-Z to +Z", ""},
    {BMO_SYMMETRIZE_POSITIVE_Z, "POSITIVE_Z", 0, "+Z to -Z", ""},
};

const Span<EnumPropertyItem> rna_enum_symmetrize_direction_items =
    rna_enum_symmetrize_direction_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME
#  include "MEM_guardedalloc.h"

#  include "BKE_brush.hh"
#  include "BKE_collection.hh"
#  include "BKE_colortools.hh"
#  include "BKE_context.hh"
#  include "BKE_image.hh"
#  include "BKE_layer.hh"
#  include "BKE_material.hh"
#  include "BKE_object.hh"
#  include "BKE_paint.hh"
#  include "BKE_paint_types.hh"
#  include "BKE_particle.h"
#  include "BKE_pointcache.h"

#  include "DEG_depsgraph.hh"

#  include "ED_gpencil_legacy.hh"
#  include "ED_image.hh"
#  include "ED_paint.hh"
#  include "ED_particle.hh"

namespace blender {

static const EnumPropertyItem rna_enum_particle_edit_disconnected_hair_brush_items_data[] = {
    {PE_BRUSH_COMB, "COMB", 0, "Comb", "Comb hairs"},
    {PE_BRUSH_SMOOTH, "SMOOTH", 0, "Smooth", "Smooth hairs"},
    {PE_BRUSH_LENGTH, "LENGTH", 0, "Length", "Make hairs longer or shorter"},
    {PE_BRUSH_CUT, "CUT", 0, "Cut", "Cut hairs"},
    {PE_BRUSH_WEIGHT, "WEIGHT", 0, "Weight", "Weight hair particles"},
};

const Span<EnumPropertyItem> rna_enum_particle_edit_disconnected_hair_brush_items =
    rna_enum_particle_edit_disconnected_hair_brush_items_data;

static const EnumPropertyItem particle_edit_cache_brush_items[] = {
    {PE_BRUSH_COMB, "COMB", 0, "Comb", "Comb paths"},
    {PE_BRUSH_SMOOTH, "SMOOTH", 0, "Smooth", "Smooth paths"},
    {PE_BRUSH_LENGTH, "LENGTH", 0, "Length", "Make paths longer or shorter"},
};

static PointerRNA rna_ParticleEdit_brush_get(PointerRNA *ptr)
{
  ParticleEditSettings *pset = static_cast<ParticleEditSettings *>(ptr->data);
  ParticleBrushData *brush = nullptr;

  brush = &pset->brush[pset->brushtype];

  return RNA_pointer_create_with_parent(*ptr, RNA_ParticleBrush, brush);
}

static PointerRNA rna_ParticleBrush_curve_get(PointerRNA * /*ptr*/)
{
  return {};
}

static void rna_ParticleEdit_redo(bContext *C, PointerRNA * /*ptr*/)
{
  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  PTCacheEdit *edit = PE_get_current(depsgraph, scene, ob);

  if (!edit) {
    return;
  }

  if (ob) {
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }

  if (edit->psys) {
    BKE_particle_batch_cache_dirty_tag(edit->psys, BKE_PARTICLE_BATCH_DIRTY_ALL);
    psys_free_path_cache(edit->psys, edit);
  }
  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_ParticleEdit_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob) {
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }

  /* Sync tool setting changes from original to evaluated scenes. */
  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_ParticleEdit_tool_set(PointerRNA *ptr, int value)
{
  ParticleEditSettings *pset = static_cast<ParticleEditSettings *>(ptr->data);

  /* redraw hair completely if weight brush is/was used */
  if ((pset->brushtype == PE_BRUSH_WEIGHT || value == PE_BRUSH_WEIGHT) && pset->object) {
    Object *ob = pset->object;
    if (ob) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
    }
  }

  pset->brushtype = value;
}
static Span<EnumPropertyItem> rna_ParticleEdit_tool_itemf(bContext *C,
                                                          PointerRNA * /*ptr*/,
                                                          PropertyRNA * /*prop*/,
                                                          Vector<EnumPropertyItem> & /*r_items*/)
{
  if (C) {
    const Main *bmain = CTX_data_main(C);
    const Scene *scene = CTX_data_scene(C);
    ViewLayer *view_layer = CTX_data_view_layer(C);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    Object *ob = BKE_view_layer_active_object_get(view_layer);
#  if 0
  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
  Scene *scene = CTX_data_scene(C);
  PTCacheEdit *edit = PE_get_current(depsgraph, scene, ob);
  ParticleSystem *psys = edit ? edit->psys : nullptr;
#  else
    /* use this rather than PE_get_current() - because the editing cache is
     * dependent on the cache being updated which can happen after this UI
     * draws causing a glitch #28883. */
    ParticleSystem *psys = psys_get_current(ob);
#  endif

    if (psys) {
      if (psys->flag & PSYS_GLOBAL_HAIR) {
        return rna_enum_particle_edit_disconnected_hair_brush_items;
      }
      else {
        return rna_enum_particle_edit_hair_brush_items;
      }
    }
  }

  return particle_edit_cache_brush_items;
}

static bool rna_ParticleEdit_editable_get(PointerRNA *ptr)
{
  ParticleEditSettings *pset = static_cast<ParticleEditSettings *>(ptr->data);

  return (pset->object && pset->scene && PE_get_current(nullptr, pset->scene, pset->object));
}
static bool rna_ParticleEdit_hair_get(PointerRNA *ptr)
{
  ParticleEditSettings *pset = static_cast<ParticleEditSettings *>(ptr->data);

  if (pset->scene) {
    PTCacheEdit *edit = PE_get_current(nullptr, pset->scene, pset->object);

    return (edit && edit->psys);
  }

  return 0;
}

static std::optional<std::string> rna_ParticleEdit_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.particle_edit";
}

static PointerRNA rna_Paint_brush_get(PointerRNA *ptr)
{
  Paint *paint = static_cast<Paint *>(ptr->data);
  Brush *brush = BKE_paint_brush(paint);
  if (!brush) {
    return {};
  }
  return RNA_id_pointer_create(&brush->id);
}

static bool rna_Paint_brush_poll(PointerRNA *ptr, PointerRNA value)
{
  const Paint *paint = static_cast<Paint *>(ptr->data);
  const Brush *brush = static_cast<Brush *>(value.data);

  return (brush == nullptr) || (paint->runtime->ob_mode & brush->ob_mode) != 0;
}

static void rna_Sculpt_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob) {
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
  }
}

static void rna_Paint_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob) {
    DEG_id_tag_update(&ob->id, ID_RECALC_SHADING);
    WM_main_add_notifier(NC_OBJECT | ND_OB_SHADING, ob);
  }
}

static std::optional<std::string> rna_Sculpt_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.sculpt";
}

static std::optional<std::string> rna_VertexPaint_path(const PointerRNA *ptr)
{
  const Scene *scene = id_cast<Scene *>(ptr->owner_id);
  const ToolSettings *ts = scene->toolsettings;
  if (ptr->data == ts->vpaint) {
    return "tool_settings.vertex_paint";
  }
  return "tool_settings.weight_paint";
}

static std::optional<std::string> rna_ImagePaintSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.image_paint";
}

static std::optional<std::string> rna_PaintModeSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.paint_mode";
}

static std::optional<std::string> rna_UvSculpt_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.uv_sculpt";
}

static std::optional<std::string> rna_CurvesSculpt_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.curves_sculpt";
}

static std::optional<std::string> rna_GpPaint_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_paint";
}

static std::optional<std::string> rna_GpVertexPaint_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_vertex_paint";
}

static std::optional<std::string> rna_GpSculptPaint_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_sculpt_paint";
}

static std::optional<std::string> rna_GpWeightPaint_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_weight_paint";
}

static std::optional<std::string> rna_ParticleBrush_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.particle_edit.brush";
}

static void rna_ImaPaint_viewport_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  /* not the best solution maybe, but will refresh the 3D viewport */
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

static void rna_ImaPaint_mode_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob && ob->type == OB_MESH) {
    /* of course we need to invalidate here */
    BKE_texpaint_slots_refresh_object(scene, ob);

    /* We assume that changing the current mode will invalidate the uv layers
     * so we need to refresh display. */
    ED_paint_proj_mesh_data_check(*scene, *ob, nullptr, nullptr, nullptr, nullptr);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  }
}

static void rna_ImaPaint_stencil_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob && ob->type == OB_MESH) {
    ED_paint_proj_mesh_data_check(*scene, *ob, nullptr, nullptr, nullptr, nullptr);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  }
}

static void rna_ImaPaint_canvas_update(bContext *C, PointerRNA * /*ptr*/)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  Image *ima = scene->toolsettings->imapaint.canvas;

  ED_space_image_sync(bmain, ima, false);

  if (ob && ob->type == OB_MESH) {
    ED_paint_proj_mesh_data_check(*scene, *ob, nullptr, nullptr, nullptr, nullptr);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  }
}

static void rna_UvSculpt_curve_preset_set(PointerRNA *ptr, int value)
{
  Scene *scene = reinterpret_cast<Scene *>(ptr->owner_id);
  if (value == BRUSH_CURVE_CUSTOM) {
    if (!scene->toolsettings->uvsculpt.curve_distance_falloff) {
      scene->toolsettings->uvsculpt.curve_distance_falloff = BKE_curvemapping_add(
          1, 0.0f, 0.0f, 1.0f, 1.0f);
    }
  }
  scene->toolsettings->uvsculpt.curve_distance_falloff_preset = int8_t(value);
}

/* -------------------------------------------------------------------- */
/** \name Paint mode settings
 * \{ */

static void rna_PaintModeSettings_canvas_source_update(bContext *C, PointerRNA * /*ptr*/)
{
  Scene *scene = CTX_data_scene(C);
  Object *ob = CTX_data_active_object(C);
  /* When canvas source changes the #pbvh::Tree would require updates when switching between color
   * attributes. */
  if (ob && ob->type == OB_MESH) {
    BKE_texpaint_slots_refresh_object(scene, ob);
    DEG_id_tag_update(&ob->id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, &ob->id);
  }
}

static void rna_PaintModeSettings_canvas_image_update(bContext *C, PointerRNA *ptr)
{
  PaintModeSettings *settings = static_cast<PaintModeSettings *>(ptr->data);
  BKE_image_signal(
      CTX_data_main(C), settings->canvas_image, &settings->image_user, IMA_SIGNAL_USER_NEW_IMAGE);
}

/** \} */

static bool rna_ImaPaint_detect_data(ImagePaintSettings *imapaint)
{
  return imapaint->missing_data == 0;
}

static std::optional<std::string> rna_GPencilSculptSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_sculpt";
}

static std::optional<std::string> rna_GPencilSculptGuide_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.gpencil_sculpt.guide";
}

static const MeshAutomaskingSettings *rna_MeshAutomaskingSettings_address_get(const Paint *paint)
{
  if (!paint) {
    return nullptr;
  }

  return paint->mesh_automasking_settings;
}

static std::optional<std::string> rna_MeshAutomaskingSettings_path(const PointerRNA *ptr)
{
  switch (GS(ptr->owner_id->name)) {
    case ID_SCE: {
      const Scene *scene = reinterpret_cast<Scene *>(ptr->owner_id);
      const ToolSettings *tool_settings = scene ? scene->toolsettings : nullptr;
      if (tool_settings == nullptr) {
        return std::nullopt;
      }
      if (rna_MeshAutomaskingSettings_address_get(
              reinterpret_cast<Paint *>(tool_settings->sculpt)) == ptr->data)
      {
        return "tool_settings.sculpt.mesh_automasking_settings";
      }
      if (rna_MeshAutomaskingSettings_address_get(
              reinterpret_cast<Paint *>(tool_settings->vpaint)) == ptr->data)
      {
        return "tool_settings.vertex_paint.mesh_automasking_settings";
      }
      if (rna_MeshAutomaskingSettings_address_get(
              reinterpret_cast<Paint *>(tool_settings->wpaint)) == ptr->data)
      {
        return "tool_settings.weight_paint.mesh_automasking_settings";
      }
      if (rna_MeshAutomaskingSettings_address_get(&tool_settings->imapaint.paint) == ptr->data) {
        return "tool_settings.image_paint.mesh_automasking_settings";
      }
      return std::nullopt;
    }
    case ID_BR:
      return "mesh_automasking_settings";
    default:
      BLI_assert_unreachable();
      return std::nullopt;
  }
}

static void rna_MeshAutomaskingSettings_invert_cavity_set(PointerRNA *ptr, bool val)
{
  MeshAutomaskingSettings *automasking_settings = static_cast<MeshAutomaskingSettings *>(
      ptr->data);

  if (val) {
    automasking_settings->flags &= ~BRUSH_AUTOMASKING_CAVITY_NORMAL;
    automasking_settings->flags |= BRUSH_AUTOMASKING_CAVITY_INVERTED;
  }
  else {
    automasking_settings->flags &= ~BRUSH_AUTOMASKING_CAVITY_INVERTED;
  }
}

static void rna_MeshAutomaskingSettings_cavity_set(PointerRNA *ptr, bool val)
{
  MeshAutomaskingSettings *automasking_settings = static_cast<MeshAutomaskingSettings *>(
      ptr->data);

  if (val) {
    automasking_settings->flags &= ~BRUSH_AUTOMASKING_CAVITY_INVERTED;
    automasking_settings->flags |= BRUSH_AUTOMASKING_CAVITY_NORMAL;
  }
  else {
    automasking_settings->flags &= ~BRUSH_AUTOMASKING_CAVITY_NORMAL;
  }
}

static void rna_MeshAutomaskingSettings_update(bContext *C, PointerRNA *ptr)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Brush *brush = BKE_paint_brush(BKE_paint_get_active(*bmain, scene, view_layer));

  switch (GS(ptr->owner_id->name)) {
    case ID_BR:
      WM_main_add_notifier(NC_BRUSH | NA_EDITED, brush);
      break;
    case ID_SCE:
      WM_main_add_notifier(NC_SCENE | ND_TOOLSETTINGS, scene);
      break;
    default:
      BLI_assert_unreachable();
  }
}

static void rna_UnifiedPaintSettings_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Brush *br = BKE_paint_brush(BKE_paint_get_active(*bmain, scene, view_layer));
  /* TODO: Verify if tagging the brush for these settings being changed is correct. */
  WM_main_add_notifier(NC_BRUSH | NA_EDITED, br);
  WM_main_add_notifier(NC_SCENE | ND_TOOLSETTINGS, scene);
}

static void rna_UnifiedPaintSettings_color_update(bContext *C, PointerRNA *ptr)
{
  UnifiedPaintSettings *ups = static_cast<UnifiedPaintSettings *>(ptr->data);
  rna_UnifiedPaintSettings_update(C, ptr);
  BKE_brush_color_sync_legacy(ups);
}

static void rna_UnifiedPaintSettings_size_set(PointerRNA *ptr, int value)
{
  UnifiedPaintSettings *ups = static_cast<UnifiedPaintSettings *>(ptr->data);

  /* scale unprojected size so it stays consistent with brush size */
  BKE_brush_scale_unprojected_size(&ups->unprojected_size, value, ups->size);
  ups->size = value;
}

static void rna_UnifiedPaintSettings_unprojected_size_set(PointerRNA *ptr, float value)
{
  UnifiedPaintSettings *ups = static_cast<UnifiedPaintSettings *>(ptr->data);

  /* scale brush size so it stays consistent with unprojected_size */
  BKE_brush_scale_size(&ups->size, value, ups->unprojected_size);
  ups->unprojected_size = value;
}

static void rna_UnifiedPaintSettings_size_update(bContext *C, PointerRNA *ptr)
{
  /* changing the unified size should invalidate the overlay but also update the brush */
  bke::paint::invalidate_overlay_all(*CTX_data_scene(C));
  rna_UnifiedPaintSettings_update(C, ptr);
}

static const UnifiedPaintSettings *rna_UnifiedPaintSettings_address_get(const Paint *paint)
{
  if (!paint) {
    return nullptr;
  }

  return &paint->unified_paint_settings;
}

static std::optional<std::string> rna_UnifiedPaintSettings_path(const PointerRNA *ptr)
{
  const Scene *scene = reinterpret_cast<Scene *>(ptr->owner_id);
  const ToolSettings *tool_settings = scene ? scene->toolsettings : nullptr;
  if (tool_settings == nullptr) {
    return std::nullopt;
  }
  if (rna_UnifiedPaintSettings_address_get(reinterpret_cast<Paint *>(tool_settings->vpaint)) ==
      ptr->data)
  {
    return "tool_settings.vertex_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(reinterpret_cast<Paint *>(tool_settings->wpaint)) ==
      ptr->data)
  {
    return "tool_settings.weight_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(reinterpret_cast<Paint *>(tool_settings->sculpt)) ==
      ptr->data)
  {
    return "tool_settings.sculpt.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(reinterpret_cast<Paint *>(tool_settings->gp_paint)) ==
      ptr->data)
  {
    return "tool_settings.gpencil_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(
          reinterpret_cast<Paint *>(tool_settings->gp_vertexpaint)) == ptr->data)
  {
    return "tool_settings.gpencil_vertex_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(
          reinterpret_cast<Paint *>(tool_settings->gp_sculptpaint)) == ptr->data)
  {
    return "tool_settings.gpencil_sculpt_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(
          reinterpret_cast<Paint *>(tool_settings->gp_weightpaint)) == ptr->data)
  {
    return "tool_settings.gpencil_weight_paint.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(
          reinterpret_cast<Paint *>(tool_settings->curves_sculpt)) == ptr->data)
  {
    return "tool_settings.curves_sculpt.unified_paint_settings";
  }
  if (rna_UnifiedPaintSettings_address_get(&tool_settings->imapaint.paint) == ptr->data) {
    return "tool_settings.image_paint.unified_paint_settings";
  }
  return std::nullopt;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_paint_curve(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PaintCurve", "ID");
  srna.label("Paint Curve").icon(ICON_CURVE_BEZCURVE);
}

/* Paint settings only read by tools from the original scene use #PROP_NO_DEG_UPDATE,
 * to avoid evaluating the scene and restarting viewport render sampling. The depsgraph
 * makes the evaluated scene point to the original scene tool settings, so not even
 * a copy is needed. */

static void rna_def_paint_curve_visibility_flag(rna::StructBuilder srna,
                                                const char *prop_name,
                                                const char *ui_name,
                                                const int64_t flag)
{
  srna.add_bool(prop_name)
      .sdna("curve_visibility_flags", flag)
      .no_deg_update()
      .label(ui_name)
      .description(nullptr)
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_paint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Paint");
  srna.label("Paint");

  /* Global Settings */
  srna.add_pointer("brush")
      .editable(false)
      .struct_type("Brush")
      .funcs("rna_Paint_brush_get", nullptr, nullptr, "rna_Paint_brush_poll")
      .label("Brush")
      .description("Active brush")
      .update(NC_BRUSH | NA_SELECTED);

  srna.add_pointer("brush_asset_reference")
      .editable(false)
      .label("Brush Asset Reference")
      .description(
          "A weak reference to the matching brush asset, used e.g. to restore "
          "the last used brush on file load");

  srna.add_pointer("palette").editable().label("Palette").description("Active Palette");

  srna.add_bool("show_brush")
      .sdna("flags", PAINT_SHOW_BRUSH)
      .no_deg_update()
      .label("Show Brush")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("show_brush_on_surface")
      .sdna("flags", PAINT_SHOW_BRUSH_ON_SURFACE)
      .no_deg_update()
      .label("Show Brush On Surface")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("show_low_resolution")
      .sdna("flags", PAINT_FAST_NAVIGATE)
      .no_deg_update()
      .label("Fast Navigate")
      .description("For multires, show low resolution while navigating the view")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_sculpt_delay_updates")
      .sdna("flags", PAINT_SCULPT_DELAY_UPDATES)
      .no_deg_update()
      .label("Delay Viewport Updates")
      .description("Update the geometry when it enters the view, providing faster view navigation")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("show_bvh_nodes")
      .sdna("debug_flags", PAINT_DEBUG_SHOW_BVH_NODES)
      .label("Show BVH Nodes")
      .description("Show the underlying BVH nodes as differently colored faces")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_Paint_update");

  srna.add_bool("use_symmetry_x")
      .sdna("symmetry_flags", PAINT_SYMM_X)
      .no_deg_update()
      .label("Symmetry X")
      .description("Mirror brush across the X axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_symmetry_y")
      .sdna("symmetry_flags", PAINT_SYMM_Y)
      .no_deg_update()
      .label("Symmetry Y")
      .description("Mirror brush across the Y axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_symmetry_z")
      .sdna("symmetry_flags", PAINT_SYMM_Z)
      .no_deg_update()
      .label("Symmetry Z")
      .description("Mirror brush across the Z axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_symmetry_feather")
      .sdna("symmetry_flags", PAINT_SYMMETRY_FEATHER)
      .no_deg_update()
      .label("Symmetry Feathering")
      .description("Reduce the strength of the brush where it overlaps symmetrical daubs")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_pointer("cavity_curve")
      .never_null()
      .no_deg_update()
      .label("Curve")
      .description("Editable cavity curve")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_cavity")
      .sdna("flags", PAINT_USE_CAVITY_MASK)
      .no_deg_update()
      .label("Cavity Mask")
      .description("Mask painting according to mesh geometry cavity")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float_array("tile_offset", 3, PROP_XYZ_LENGTH)
      .sdna("tile_offset")
      .no_deg_update()
      .range(0.01, FLT_MAX)
      .soft_range(0.01, 100)
      .step(1 * 100)
      .precision(2)
      .label("Tiling offset for the X Axis")
      .description("Stride at which tiled strokes are copied");

  srna.add_bool("tile_x")
      .sdna("symmetry_flags", PAINT_TILE_X)
      .no_deg_update()
      .label("Tile X")
      .description("Tile along X axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("tile_y")
      .sdna("symmetry_flags", PAINT_TILE_Y)
      .no_deg_update()
      .label("Tile Y")
      .description("Tile along Y axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("tile_z")
      .sdna("symmetry_flags", PAINT_TILE_Z)
      .no_deg_update()
      .label("Tile Z")
      .description("Tile along Z axis")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  rna_def_paint_curve_visibility_flag(
      srna, "show_strength_curve", "Show Strength Curve", PAINT_CURVE_SHOW_STRENGTH);
  rna_def_paint_curve_visibility_flag(
      srna, "show_size_curve", "Show Size Curve", PAINT_CURVE_SHOW_SIZE);
  rna_def_paint_curve_visibility_flag(
      srna, "show_jitter_curve", "Show Jitter Curve", PAINT_CURVE_SHOW_JITTER);
  rna_def_paint_curve_visibility_flag(
      srna, "show_hardness_curve", "Show Hardness Curve", PAINT_CURVE_SHOW_HARDNESS);
  rna_def_paint_curve_visibility_flag(
      srna, "show_auto_smooth_curve", "Show Auto-Smooth Curve", PAINT_CURVE_SHOW_AUTO_SMOOTH);
  rna_def_paint_curve_visibility_flag(
      srna, "show_spacing_curve", "Show Spacing Curve", PAINT_CURVE_SHOW_SPACING);
  rna_def_paint_curve_visibility_flag(
      srna, "show_plane_offset_curve", "Show Plane Offset Curve", PAINT_CURVE_SHOW_PLANE_OFFSET);
  rna_def_paint_curve_visibility_flag(
      srna, "show_area_radius_curve", "Show Area Radius Curve", PAINT_CURVE_SHOW_AREA_RADIUS);
  rna_def_paint_curve_visibility_flag(
      srna, "show_flow_curve", "Show Flow Curve", PAINT_CURVE_SHOW_FLOW);
  rna_def_paint_curve_visibility_flag(
      srna, "show_wet_mix_curve", "Show Wet Mix Curve", PAINT_CURVE_SHOW_WET_MIX);
  rna_def_paint_curve_visibility_flag(srna,
                                      "show_wet_persistence_curve",
                                      "Show Wet Persistence Curve",
                                      PAINT_CURVE_SHOW_WET_PERSISTENCE);
  rna_def_paint_curve_visibility_flag(
      srna, "show_density_curve", "Show Density Curve", PAINT_CURVE_SHOW_DENSITY);

  /* Unified Paint Settings */
  srna.add_pointer("unified_paint_settings")
      .never_null()
      .struct_type("UnifiedPaintSettings")
      .label("Unified Paint Settings")
      .description(nullptr);

  srna.add_pointer("mesh_automasking_settings")
      .never_null()
      .struct_type("MeshAutomaskingSettings")
      .label("Mesh Automasking Settings")
      .description(nullptr);
}

static void rna_def_unified_paint_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem brush_size_unit_items[] = {
      {0, "VIEW", 0, "View", "Measure brush size relative to the view"},
      {UNIFIED_PAINT_BRUSH_LOCK_SIZE,
       "SCENE",
       0,
       "Scene",
       "Measure brush size relative to the scene"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "UnifiedPaintSettings");
  srna.path_func("rna_UnifiedPaintSettings_path")
      .label("Unified Paint Settings")
      .description("Overrides for some of the active brush's settings")
      .undo(false);

  /* high-level flags to enable or disable unified paint settings */
  srna.add_bool("use_unified_size")
      .sdna("flag", UNIFIED_PAINT_SIZE_DEPRECATED)
      .label("Use Unified Size")
      .description("Instead of per-brush size, the size is shared across brushes")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .deprecated("Replaced by per-brush unified settings", 503, 600);

  srna.add_bool("use_unified_strength")
      .sdna("flag", UNIFIED_PAINT_ALPHA_DEPRECATED)
      .label("Use Unified Strength")
      .description("Instead of per-brush strength, the strength is shared across brushes")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .deprecated("Replaced by per-brush unified settings", 503, 600);

  srna.add_bool("use_unified_weight")
      .sdna("flag", UNIFIED_PAINT_WEIGHT_DEPRECATED)
      .label("Use Unified Weight")
      .description("Instead of per-brush weight, the weight is shared across brushes")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .deprecated("Replaced by per-brush unified settings", 503, 600);

  srna.add_bool("use_unified_color")
      .sdna("flag", UNIFIED_PAINT_COLOR_DEPRECATED)
      .label("Use Unified Color")
      .description("Instead of per-brush color, the color is shared across brushes")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .deprecated("Replaced by per-brush unified settings", 503, 600);

  srna.add_bool("use_unified_input_samples")
      .sdna("flag", UNIFIED_PAINT_INPUT_SAMPLES_DEPRECATED)
      .label("Use Unified Input Samples")
      .description("Instead of per-brush input samples, the value is shared across brushes")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .deprecated("Replaced by per-brush unified settings", 503, 600);

  /* unified paint settings that override the equivalent settings
   * from the active brush */
  srna.add_int("size", PROP_PIXEL_DIAMETER)
      .funcs(nullptr, "rna_UnifiedPaintSettings_size_set")
      .context_update()
      .no_deg_update()
      .range(1, MAX_BRUSH_PIXEL_DIAMETER * 10)
      .soft_range(1, MAX_BRUSH_PIXEL_DIAMETER)
      .label("Size")
      .description("Diameter of the brush")
      .update("rna_UnifiedPaintSettings_size_update");

  srna.add_float("unprojected_size", PROP_DISTANCE_DIAMETER)
      .funcs(nullptr, "rna_UnifiedPaintSettings_unprojected_size_set")
      .context_update()
      .no_deg_update()
      .range(0.001, FLT_MAX)
      .soft_range(0.001, 1)
      .step(1)
      .precision(-1)
      .label("Unprojected Size")
      .description("Diameter of brush in Blender units")
      .update("rna_UnifiedPaintSettings_size_update");

  srna.add_float("strength", PROP_FACTOR)
      .sdna("alpha")
      .context_update()
      .no_deg_update()
      .range(0.0f, 10.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .label("Strength")
      .description("How powerful the effect of the brush is when applied")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_float("weight", PROP_FACTOR)
      .sdna("weight")
      .context_update()
      .no_deg_update()
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Weight")
      .description("Weight to assign in vertex groups")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_float_array("color", 3, PROP_COLOR)
      .context_update()
      .no_deg_update()
      .range(0.0, 1.0)
      .sdna("color")
      .label("Color")
      .update("rna_UnifiedPaintSettings_color_update");

  srna.add_float_array("secondary_color", 3, PROP_COLOR)
      .context_update()
      .no_deg_update()
      .range(0.0, 1.0)
      .sdna("secondary_color")
      .label("Secondary Color")
      .update("rna_UnifiedPaintSettings_color_update");

  srna.add_bool("use_color_jitter")
      .context_update()
      .no_deg_update()
      .sdna("flag", UNIFIED_PAINT_COLOR_JITTER)
      .label("Use Color Jitter")
      .description("Jitter brush color")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_float("hue_jitter")
      .context_update()
      .no_deg_update()
      .sdna("hsv_jitter[0]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Hue Jitter")
      .description("Color jitter effect on hue")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_float("saturation_jitter")
      .context_update()
      .no_deg_update()
      .sdna("hsv_jitter[1]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Saturation Jitter")
      .description("Color jitter effect on saturation")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_float("value_jitter")
      .context_update()
      .no_deg_update()
      .sdna("hsv_jitter[2]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Value Jitter")
      .description("Color jitter effect on value")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_stroke_random_hue")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_HUE_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_stroke_random_sat")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_SAT_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_stroke_random_val")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_VAL_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_random_press_hue")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_HUE_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_random_press_sat")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_SAT_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_bool("use_random_press_val")
      .context_update()
      .no_deg_update()
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_VAL_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_int("input_samples", PROP_UNSIGNED)
      .sdna("input_samples")
      .context_update()
      .no_deg_update()
      .range(1, PAINT_MAX_INPUT_SAMPLES)
      .label("Input Samples")
      .description("Number of input samples to average together to smooth the brush stroke")
      .update("rna_UnifiedPaintSettings_update");

  srna.add_enum("use_locked_size") /* as an enum */
      .context_update()
      .no_deg_update()
      .sdna_bitflag("flag")
      .items(brush_size_unit_items)
      .label("Size Unit")
      .description("Measure brush size relative to the view or the scene")
      .update("rna_UnifiedPaintSettings_update");
}

static void rna_def_mesh_automasking_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshAutomaskingSettings");
  srna.path_func("rna_MeshAutomaskingSettings_path")
      .label("Automasking Settings")
      .description("Automasking settings for mesh painting & sculpting.")
      .undo(false);

  for (const EnumPropertyItem &entry : rna_enum_shared_automasking_flag_items) {
    rna::BoolPropertyBuilder prop = srna.add_bool(entry.identifier)
                                        .context_update()
                                        .no_deg_update()
                                        .sdna("flags", entry.value)
                                        .label(entry.name)
                                        .description(entry.description);

    if (entry.value == BRUSH_AUTOMASKING_CAVITY_NORMAL) {
      prop.funcs(nullptr, "rna_MeshAutomaskingSettings_cavity_set");
    }
    else if (entry.value == BRUSH_AUTOMASKING_CAVITY_INVERTED) {
      prop.funcs(nullptr, "rna_MeshAutomaskingSettings_invert_cavity_set");
    }

    prop.update("rna_MeshAutomaskingSettings_update");
  }

  srna.add_int("boundary_edges_propagation_steps", PROP_UNSIGNED)
      .context_update()
      .no_deg_update()
      .sdna("boundary_edges_propagation_steps")
      .range(1, AUTOMASKING_BOUNDARY_EDGES_MAX_PROPAGATION_STEPS)
      .label("Propagation Steps")
      .description(
          "Distance where boundary edge automasking is going to protect vertices "
          "from the fully masked edge")
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_float("cavity_factor", PROP_FACTOR)
      .context_update()
      .no_deg_update()
      .sdna("cavity_factor")
      .label("Cavity Factor")
      .description("The contrast of the cavity mask")
      .range(0.0f, 5.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_int("cavity_blur_steps")
      .context_update()
      .no_deg_update()
      .sdna("cavity_blur_steps")
      .label("Blur Steps")
      .description("The number of times the cavity mask is blurred")
      .range(0, 25)
      .soft_range(0, 10)
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_pointer("cavity_curve")
      .context_update()
      .no_deg_update()
      .sdna("cavity_curve")
      .struct_type("CurveMapping")
      .label("Cavity Curve")
      .description("Curve used for the sensitivity")
      .animatable(false)
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_pointer("cavity_curve_op")
      .context_update()
      .no_deg_update()
      .sdna("cavity_curve_op")
      .struct_type("CurveMapping")
      .label("Cavity Curve")
      .description("Curve used for the sensitivity")
      .animatable(false)
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_float("start_normal_limit", PROP_ANGLE)
      .context_update()
      .no_deg_update()
      .sdna("start_normal_limit")
      .range(0.0001f, M_PI)
      .label("Area Normal Limit")
      .description("The range of angles that will be affected")
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_float("start_normal_falloff", PROP_FACTOR)
      .context_update()
      .no_deg_update()
      .sdna("start_normal_falloff")
      .range(0.0001f, 1.0f)
      .label("Area Normal Falloff")
      .description("Extend the angular range with a falloff gradient")
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_float("view_normal_limit", PROP_ANGLE)
      .context_update()
      .no_deg_update()
      .sdna("view_normal_limit")
      .range(0.0001f, M_PI)
      .label("View Normal Limit")
      .description("The range of angles that will be affected")
      .update("rna_MeshAutomaskingSettings_update");

  srna.add_float("view_normal_falloff", PROP_FACTOR)
      .context_update()
      .no_deg_update()
      .sdna("view_normal_falloff")
      .range(0.0001f, 1.0f)
      .label("View Normal Falloff")
      .description("Extend the angular range with a falloff gradient")
      .update("rna_MeshAutomaskingSettings_update");
}

static void rna_def_sculpt(BlenderRNA *brna)
{
  static const EnumPropertyItem detail_refine_items[] = {
      {SCULPT_DYNTOPO_SUBDIVIDE,
       "SUBDIVIDE",
       0,
       "Subdivide Edges",
       "Subdivide long edges to add mesh detail where needed"},
      {SCULPT_DYNTOPO_COLLAPSE,
       "COLLAPSE",
       0,
       "Collapse Edges",
       "Collapse short edges to remove mesh detail where possible"},
      {SCULPT_DYNTOPO_SUBDIVIDE | SCULPT_DYNTOPO_COLLAPSE,
       "SUBDIVIDE_COLLAPSE",
       0,
       "Subdivide Collapse",
       "Both subdivide long edges and collapse short edges to refine mesh detail"},
  };

  static const EnumPropertyItem detail_type_items[] = {
      {0,
       "RELATIVE",
       0,
       "Relative Detail",
       "Mesh detail is relative to the brush size and detail size"},
      {SCULPT_DYNTOPO_DETAIL_CONSTANT,
       "CONSTANT",
       0,
       "Constant Detail",
       "Mesh detail is constant in world space according to detail size"},
      {SCULPT_DYNTOPO_DETAIL_BRUSH,
       "BRUSH",
       0,
       "Brush Detail",
       "Mesh detail is relative to brush size"},
      {SCULPT_DYNTOPO_DETAIL_MANUAL,
       "MANUAL",
       0,
       "Manual Detail",
       "Mesh detail does not change on each stroke, only when using Flood Fill"},
  };

  static const EnumPropertyItem sculpt_transform_mode_items[] = {
      {SCULPT_TRANSFORM_MODE_ALL_VERTICES,
       "ALL_VERTICES",
       0,
       "All Vertices",
       "Applies the transformation to all vertices in the mesh"},
      {SCULPT_TRANSFORM_MODE_RADIUS_ELASTIC,
       "RADIUS_ELASTIC",
       0,
       "Elastic",
       "Applies the transformation simulating elasticity using the radius of the cursor"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Sculpt", "Paint");
  srna.path_func("rna_Sculpt_path").label("Sculpt").undo(false);

  srna.add_bool("lock_x")
      .sdna("flags", SCULPT_LOCK_X)
      .no_deg_update()
      .label("Lock X")
      .description("Disallow changes to the X axis of vertices")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("lock_y")
      .sdna("flags", SCULPT_LOCK_Y)
      .no_deg_update()
      .label("Lock Y")
      .description("Disallow changes to the Y axis of vertices")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("lock_z")
      .sdna("flags", SCULPT_LOCK_Z)
      .no_deg_update()
      .label("Lock Z")
      .description("Disallow changes to the Z axis of vertices")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_deform_only")
      .sdna("flags", SCULPT_ONLY_DEFORM)
      .label("Use Deform Only")
      .description(
          "Use only deformation modifiers (temporary disable all "
          "constructive modifiers except multi-resolution)")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_Sculpt_update");

  srna.add_float("detail_size", PROP_PIXEL)
      .no_deg_update()
      .range(0.5, 40.0)
      .step(0.1)
      .precision(2)
      .scale_type(PROP_SCALE_CUBIC)
      .label("Detail Size")
      .description("Maximum edge length for dynamic topology sculpting (in pixels)")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("detail_percent", PROP_PERCENTAGE)
      .no_deg_update()
      .range(0.5, 100.0)
      .precision(2)
      .label("Detail Percentage")
      .description("Maximum edge length for dynamic topology sculpting (in brush percentage)")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("constant_detail_resolution")
      .sdna("constant_detail")
      .no_deg_update()
      .range(0.0001, FLT_MAX)
      .soft_range(0.001, 1000.0)
      .precision(2)
      .label("Resolution")
      .description(
          "Maximum edge length for dynamic topology sculpting (as divisor "
          "of Blender unit - higher value means smaller edge length)")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_enum("symmetrize_direction")
      .no_deg_update()
      .items(rna_enum_symmetrize_direction_items)
      .label("Direction")
      .description("Source and destination for symmetrize operator");

  srna.add_enum("detail_refine_method")
      .sdna_bitflag("flags")
      .items(detail_refine_items)
      .no_deg_update()
      .label("Detail Refine Method")
      .description("In dynamic-topology mode, how to add or remove mesh detail")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_enum("detail_type_method")
      .sdna_bitflag("flags")
      .items(detail_type_items)
      .no_deg_update()
      .label("Detail Type Method")
      .description("In dynamic-topology mode, how mesh detail size is calculated")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("gravity", PROP_FACTOR)
      .sdna("gravity_factor")
      .no_deg_update()
      .range(0.0f, 1.0f)
      .step(0.1)
      .label("Gravity")
      .description("Amount of gravity after each dab")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_enum("transform_mode")
      .items(sculpt_transform_mode_items)
      .no_deg_update()
      .label("Transform Mode")
      .description("How the transformation is going to be applied to the target")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_pointer("gravity_object")
      .editable()
      .label("Orientation")
      .description("Object whose Z axis defines orientation of gravity")
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_uv_sculpt(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UvSculpt");
  srna.path_func("rna_UvSculpt_path").label("UV Sculpting").undo(false);

  srna.add_int("size", PROP_PIXEL_DIAMETER)
      .no_deg_update()
      .soft_range(1, MAX_BRUSH_PIXEL_DIAMETER)
      .range(1, MAX_BRUSH_PIXEL_DIAMETER * 10)
      .label("Size")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("strength", PROP_FACTOR)
      .no_deg_update()
      .range(0.0f, 1.0f)
      .label("Strength")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_pointer("curve_distance_falloff")
      .no_deg_update()
      .struct_type("CurveMapping")
      .label("Falloff Curve")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_enum("curve_distance_falloff_preset")
      .items(rna_enum_brush_curve_preset_items)
      .label("Falloff Curve Preset")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY)
      .funcs(nullptr, "rna_UvSculpt_curve_preset_set")
      .no_deg_update()
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_gp_paint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GpPaint", "Paint");
  srna.path_func("rna_GpPaint_path").label("Grease Pencil Paint").undo(false);

  /* Use vertex color (main switch). */
  srna.add_enum("color_mode")
      .sdna("mode")
      .no_deg_update()
      .items(rna_enum_gpencil_paint_mode)
      .label("Mode")
      .description("Paint Mode")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .animatable(false);
}

static void rna_def_gp_vertexpaint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GpVertexPaint", "Paint");
  srna.path_func("rna_GpVertexPaint_path").label("Grease Pencil Vertex Paint").undo(false);
}

static void rna_def_gp_sculptpaint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GpSculptPaint", "Paint");
  srna.path_func("rna_GpSculptPaint_path").label("Grease Pencil Sculpt Paint").undo(false);
}

static void rna_def_gp_weightpaint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GpWeightPaint", "Paint");
  srna.path_func("rna_GpWeightPaint_path").label("Grease Pencil Weight Paint").undo(false);
}

/* use for weight paint too */
static void rna_def_vertex_paint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VertexPaint", "Paint");
  srna.sdna("VPaint")
      .path_func("rna_VertexPaint_path")
      .label("Vertex Paint")
      .description("Properties of vertex and weight paint mode")
      .undo(false);

  /* weight paint only */
  srna.add_bool("use_group_restrict")
      .sdna("flag", VP_FLAG_VGROUP_RESTRICT)
      .no_deg_update()
      .label("Restrict")
      .description("Restrict painting to vertices in the group")
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_paint_mode(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PaintModeSettings");
  srna.sdna("PaintModeSettings")
      .path_func("rna_PaintModeSettings_path")
      .label("Paint Mode")
      .description("Properties of paint mode")
      .undo(false);

  srna.add_enum("canvas_source")
      .items(rna_enum_canvas_source_items)
      .context_update()
      .label("Source")
      .description("Source to select canvas from")
      .update("rna_PaintModeSettings_canvas_source_update");

  srna.add_pointer("canvas_image")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll")
      .editable()
      .context_update()
      .label("Texture")
      .description("Image used as painting target")
      .update("rna_PaintModeSettings_canvas_image_update");
}

static void rna_def_image_paint(BlenderRNA *brna)
{
  static const EnumPropertyItem paint_type_items[] = {
      {IMAGEPAINT_MODE_MATERIAL,
       "MATERIAL",
       0,
       "Material",
       "Detect image slots from the material"},
      {IMAGEPAINT_MODE_IMAGE,
       "IMAGE",
       0,
       "Single Image",
       "Set image for texture painting directly"},
  };

  static const EnumPropertyItem paint_interp_items[] = {
      {IMAGEPAINT_INTERP_LINEAR, "LINEAR", 0, "Linear", "Linear interpolation"},
      {IMAGEPAINT_INTERP_CLOSEST,
       "CLOSEST",
       0,
       "Closest",
       "No interpolation (sample closest texel)"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ImagePaint", "Paint");
  srna.sdna("ImagePaintSettings")
      .path_func("rna_ImagePaintSettings_path")
      .label("Image Paint")
      .description("Properties of image and texture painting mode")
      .undo(false);

  /* functions */
  rna::FunctionBuilder func = srna.add_function("detect_data", "rna_ImaPaint_detect_data");
  func.description("Check if required texpaint data exist");

  /* return type */
  func.add_bool("ok").label("").default_value(true).function_return();

  /* booleans */
  srna.add_bool("use_occlude")
      .sdna_negative("flag", IMAGEPAINT_PROJECT_XRAY)
      .no_deg_update()
      .label("Occlude")
      .description("Only paint onto the faces directly under the brush (slower)")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_backface_culling")
      .sdna_negative("flag", IMAGEPAINT_PROJECT_BACKFACE)
      .no_deg_update()
      .label("Cull")
      .description("Ignore faces pointing away from the view (faster)")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_normal_falloff")
      .sdna_negative("flag", IMAGEPAINT_PROJECT_FLAT)
      .no_deg_update()
      .label("Normal")
      .description("Paint most on faces pointing towards the view")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_stencil_layer")
      .sdna("flag", IMAGEPAINT_PROJECT_LAYER_STENCIL)
      .no_deg_update()
      .label("Stencil Layer")
      .description("Set the mask layer from the UV map buttons")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  srna.add_bool("invert_stencil")
      .sdna("flag", IMAGEPAINT_PROJECT_LAYER_STENCIL_INV)
      .no_deg_update()
      .label("Invert")
      .description("Invert the stencil layer")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  srna.add_pointer("stencil_image")
      .sdna("stencil")
      .editable()
      .context_update()
      .no_deg_update()
      .label("Stencil Image")
      .description("Image used as stencil")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_stencil_update")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  srna.add_pointer("canvas")
      .editable()
      .context_update()
      .label("Canvas")
      .description("Image used as canvas")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_canvas_update")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  srna.add_pointer("clone_image")
      .sdna("clone")
      .editable()
      .no_deg_update()
      .label("Clone Image")
      .description("Image used as clone source")
      .update(NC_SCENE | ND_TOOLSETTINGS)
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  srna.add_float_array("stencil_color", 3, PROP_COLOR_GAMMA)
      .range(0.0, 1.0)
      .sdna("stencil_col")
      .no_deg_update()
      .label("Stencil Color")
      .description("Stencil color in the viewport")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  srna.add_float("dither")
      .no_deg_update()
      .range(0.0, 2.0)
      .label("Dither")
      .description("Amount of dithering when painting on byte images")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_clone_layer")
      .sdna("flag", IMAGEPAINT_PROJECT_LAYER_CLONE)
      .no_deg_update()
      .label("Clone Map")
      .description("Use another UV map as clone source, otherwise use the 3D cursor as the source")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  /* integers */

  srna.add_int("seam_bleed", PROP_PIXEL)
      .no_deg_update()
      .soft_range(0, 8)
      .label("Bleed")
      .description("Extend paint beyond the faces' UVs to reduce seams (in pixels, slower)");

  srna.add_int("normal_angle", PROP_UNSIGNED)
      .no_deg_update()
      .range(0, 90)
      .label("Angle")
      .description("Paint most on faces pointing towards the view according to this angle");

  srna.add_int_array("screen_grab_size", 2)
      .label("Screen Grab Size")
      .description("Size to capture the image for re-projecting")
      .soft_range(0, 0)
      .range(512, 16384)
      .subtype(PROP_PIXEL)
      .no_deg_update();

  srna.add_enum("mode")
      .context_update()
      .items(paint_type_items)
      .label("Mode")
      .description("Mode of operation for projection painting")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_mode_update");

  srna.add_enum("interpolation")
      .sdna("interp")
      .context_update()
      .items(paint_interp_items)
      .label("Interpolation")
      .description("Texture filtering type")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_mode_update");

  /* Missing data */
  srna.add_bool("missing_uvs")
      .sdna("missing_data", IMAGEPAINT_MISSING_UVS)
      .label("Missing UVs")
      .description("A UV layer is missing on the mesh")
      .editable(false);

  srna.add_bool("missing_materials")
      .sdna("missing_data", IMAGEPAINT_MISSING_MATERIAL)
      .label("Missing Materials")
      .description("The mesh is missing materials")
      .editable(false);

  srna.add_bool("missing_stencil")
      .sdna("missing_data", IMAGEPAINT_MISSING_STENCIL)
      .label("Missing Stencil")
      .description("Image Painting does not have a stencil")
      .editable(false);

  srna.add_bool("missing_texture")
      .sdna("missing_data", IMAGEPAINT_MISSING_TEX)
      .label("Missing Texture")
      .description("Image Painting does not have a texture to paint on")
      .editable(false);

  srna.add_float("clone_alpha", PROP_FACTOR)
      .sdna("clone_alpha")
      .no_deg_update()
      .range(0.0f, 1.0f)
      .label("Clone Alpha")
      .description("Opacity of clone image display")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float_array("clone_offset", 2, PROP_XYZ)
      .sdna("clone_offset")
      .no_deg_update()
      .label("Clone Offset")
      .soft_range(-1.0f, 1.0f)
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_particle_edit(BlenderRNA *brna)
{
  static const EnumPropertyItem select_mode_items[] = {
      {SCE_SELECT_PATH, "PATH", ICON_PARTICLE_PATH, "Path", "Path edit mode"},
      {SCE_SELECT_POINT, "POINT", ICON_PARTICLE_POINT, "Point", "Point select mode"},
      {SCE_SELECT_END, "TIP", ICON_PARTICLE_TIP, "Tip", "Tip select mode"},
  };

  static const EnumPropertyItem puff_mode[] = {
      {0, "ADD", 0, "Add", "Make hairs more puffy"},
      {1, "SUB", 0, "Sub", "Make hairs less puffy"},
  };

  static const EnumPropertyItem length_mode[] = {
      {0, "GROW", 0, "Grow", "Make hairs longer"},
      {1, "SHRINK", 0, "Shrink", "Make hairs shorter"},
  };

  static const EnumPropertyItem edit_type_items[] = {
      {PE_TYPE_PARTICLES, "PARTICLES", 0, "Particles", ""},
      {PE_TYPE_SOFTBODY, "SOFT_BODY", 0, "Soft Body", ""},
      {PE_TYPE_CLOTH, "CLOTH", 0, "Cloth", ""},
  };

  /* edit */

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleEdit");
  srna.sdna("ParticleEditSettings")
      .path_func("rna_ParticleEdit_path")
      .label("Particle Edit")
      .description("Properties of particle editing mode")
      .undo(false);

  srna.add_enum("tool")
      .sdna("brushtype")
      .items(rna_enum_particle_edit_hair_brush_items)
      .funcs(nullptr, "rna_ParticleEdit_tool_set", "rna_ParticleEdit_tool_itemf")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .label("Tool");

  srna.add_enum("select_mode")
      .sdna_bitflag("selectmode")
      .items(select_mode_items)
      .label("Selection Mode")
      .description("Particle select and display mode")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_update");

  srna.add_bool("use_preserve_length")
      .sdna("flag", PE_KEEP_LENGTHS)
      .no_deg_update()
      .label("Keep Lengths")
      .description("Keep path lengths constant");

  srna.add_bool("use_preserve_root")
      .sdna("flag", PE_LOCK_FIRST)
      .no_deg_update()
      .label("Keep Root")
      .description("Keep root keys unmodified");

  srna.add_bool("use_emitter_deflect")
      .sdna("flag", PE_DEFLECT_EMITTER)
      .no_deg_update()
      .label("Deflect Emitter")
      .description("Keep paths from intersecting the emitter");

  srna.add_float("emitter_distance", PROP_DISTANCE)
      .sdna("emitterdist")
      .no_deg_update()
      .soft_range(0.0f, 10.0f)
      .label("Emitter Distance")
      .description("Distance to keep particles away from the emitter");

  srna.add_bool("use_fade_time")
      .sdna("flag", PE_FADE_TIME)
      .label("Fade Time")
      .description("Fade paths and keys further away from current frame")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_update");

  srna.add_bool("use_auto_velocity")
      .sdna("flag", PE_AUTO_VELOCITY)
      .no_deg_update()
      .label("Auto Velocity")
      .description("Calculate point velocities automatically");

  srna.add_bool("show_particles")
      .context_update()
      .sdna("flag", PE_DRAW_PART)
      .label("Display Particles")
      .description("Display actual particles")
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_redo");

  srna.add_bool("use_default_interpolate")
      .sdna("flag", PE_INTERPOLATE_ADDED)
      .no_deg_update()
      .label("Interpolate")
      .description("Interpolate new particles from the existing ones")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_int("default_key_count")
      .sdna("totaddkey")
      .no_deg_update()
      .range(2, SHRT_MAX)
      .soft_range(2, 20)
      .step(10)
      .label("Keys")
      .description("How many keys to make new particles with");

  srna.add_pointer("brush")
      .never_null()
      .struct_type("ParticleBrush")
      .funcs("rna_ParticleEdit_brush_get")
      .label("Brush");

  srna.add_int("display_step")
      .sdna("draw_step")
      .context_update()
      .range(1, 10)
      .label("Steps")
      .description("How many steps to display the path with")
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_redo");

  srna.add_int("fade_frames")
      .range(1, 100)
      .label("Frames")
      .description("How many frames to fade")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_update");

  srna.add_enum("type")
      .context_update()
      .sdna("edittype")
      .items(edit_type_items)
      .label("Type")
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_redo");

  srna.add_bool("is_editable")
      .funcs("rna_ParticleEdit_editable_get")
      .editable(false)
      .label("Editable")
      .description("A valid edit mode exists");

  srna.add_bool("is_hair")
      .funcs("rna_ParticleEdit_hair_get")
      .editable(false)
      .label("Hair")
      .description("Editing hair");

  srna.add_pointer("object").editable(false).label("Object").description("The edited object");

  srna.add_pointer("shape_object")
      .editable()
      .context_update()
      .label("Shape Object")
      .description("Outer shape to use for tools")
      .funcs(nullptr, nullptr, nullptr, "rna_Mesh_object_poll")
      .update(NC_OBJECT | ND_DRAW, "rna_ParticleEdit_redo");

  /* brush */

  srna = rna::add_struct(brna, "ParticleBrush");
  srna.sdna("ParticleBrushData")
      .path_func("rna_ParticleBrush_path")
      .label("Particle Brush")
      .description("Particle editing brush");

  srna.add_int("size", PROP_PIXEL)
      .no_deg_update()
      .range(1, SHRT_MAX)
      .soft_range(1, MAX_BRUSH_PIXEL_RADIUS)
      .step(10)
      .label("Radius")
      .description("Radius of the brush in pixels");

  srna.add_float("strength", PROP_FACTOR)
      .no_deg_update()
      .range(0.001, 1.0)
      .label("Strength")
      .description("Brush strength")
      .translation_context(BLT_I18NCONTEXT_AMOUNT);

  srna.add_int("count")
      .no_deg_update()
      .range(1, 1000)
      .soft_range(1, 100)
      .step(10)
      .label("Count")
      .description("Particle count");

  srna.add_int("steps")
      .sdna("step")
      .no_deg_update()
      .range(1, SHRT_MAX)
      .soft_range(1, 50)
      .step(10)
      .label("Steps")
      .description("Brush steps");

  srna.add_enum("puff_mode").sdna("invert").items(puff_mode).no_deg_update().label("Puff Mode");

  srna.add_bool("use_puff_volume")
      .sdna("flag", PE_BRUSH_DATA_PUFF_VOLUME)
      .no_deg_update()
      .label("Puff Volume")
      .description(
          "Apply puff to unselected end-points (helps maintain hair volume when puffing root)");

  srna.add_enum("length_mode")
      .sdna("invert")
      .items(length_mode)
      .no_deg_update()
      .label("Length Mode");

  /* dummy */
  srna.add_pointer("curve")
      .struct_type("CurveMapping")
      .funcs("rna_ParticleBrush_curve_get")
      .label("Curve");
}

/* srna -- gpencil speed guides */
static void rna_def_gpencil_guides(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GPencilSculptGuide");
  srna.sdna("GP_Sculpt_Guide")
      .path_func("rna_GPencilSculptGuide_path")
      .label("Grease Pencil Sculpt Guide")
      .description("Guides for drawing");

  static const EnumPropertyItem prop_gpencil_guidetypes[] = {
      {GP_GUIDE_CIRCULAR, "CIRCULAR", 0, "Circular", "Use single point to create rings"},
      {GP_GUIDE_RADIAL, "RADIAL", 0, "Radial", "Use single point as direction"},
      {GP_GUIDE_PARALLEL, "PARALLEL", 0, "Parallel", "Parallel lines"},
      {GP_GUIDE_GRID, "GRID", 0, "Grid", "Grid allows horizontal and vertical lines"},
      {GP_GUIDE_ISO, "ISO", 0, "Isometric", "Grid allows isometric and vertical lines"},
  };

  static const EnumPropertyItem prop_gpencil_guide_references[] = {
      {GP_GUIDE_REF_CURSOR, "CURSOR", 0, "Cursor", "Use cursor as reference point"},
      {GP_GUIDE_REF_CUSTOM, "CUSTOM", 0, "Custom", "Use custom reference point"},
      {GP_GUIDE_REF_OBJECT, "OBJECT", 0, "Object", "Use object as reference point"},
  };

  srna.add_bool("use_guide")
      .sdna("use_guide")
      .no_deg_update()
      .default_value(false)
      .label("Use Guides")
      .description("Enable speed guides")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_snapping")
      .sdna("use_snapping")
      .no_deg_update()
      .default_value(false)
      .label("Use Snapping")
      .description("Enable snapping to guides angle or spacing options")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_pointer("reference_object")
      .sdna("reference_object")
      .label("Object")
      .description("Object used for reference point")
      .editable()
      .id_self_check()
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  srna.add_enum("reference_point")
      .sdna("reference_point")
      .no_deg_update()
      .items(prop_gpencil_guide_references)
      .label("Type")
      .description("Type of speed guide")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");

  srna.add_enum("type")
      .sdna("type")
      .items(prop_gpencil_guidetypes)
      .no_deg_update()
      .label("Type")
      .description("Type of speed guide")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .no_deg_update()
      .range(-(M_PI * 2.0f), (M_PI * 2.0f))
      .label("Angle")
      .description("Direction of lines")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("angle_snap", PROP_ANGLE)
      .sdna("angle_snap")
      .no_deg_update()
      .range(-(M_PI * 2.0f), (M_PI * 2.0f))
      .label("Angle Snap")
      .description("Angle snapping")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("spacing", PROP_DISTANCE)
      .sdna("spacing")
      .no_deg_update()
      .range(0.0f, FLT_MAX)
      .step(1)
      .label("Spacing")
      .description("Guide spacing")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float_array("location", 3, PROP_DISTANCE)
      .sdna("location")
      .no_deg_update()
      .animatable(false)
      .label("Location")
      .description("Custom reference point for guides")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_ImaPaint_viewport_update");
}

static void rna_def_gpencil_sculpt(BlenderRNA *brna)
{
  /* == Settings == */
  rna::StructBuilder srna = rna::add_struct(brna, "GPencilSculptSettings");
  srna.sdna("GP_Sculpt_Settings")
      .path_func("rna_GPencilSculptSettings_path")
      .label("GPencil Sculpt Settings")
      .description("General properties for Grease Pencil stroke sculpting tools")
      .undo(false);

  srna.add_pointer("guide")
      .never_null()
      .struct_type("GPencilSculptGuide")
      .animatable(false)
      .label("Guide");

  srna.add_bool("use_multiframe_falloff")
      .sdna("flag", GP_SCULPT_SETT_FLAG_FRAME_FALLOFF)
      .no_deg_update()
      .label("Use Falloff")
      .description(
          "Use falloff effect when edit in multiframe mode to compute brush effect by frame")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_thickness_curve")
      .sdna("flag", GP_SCULPT_SETT_FLAG_PRIMITIVE_CURVE)
      .no_deg_update()
      .label("Use Curve")
      .description("Use curve to define primitive stroke thickness")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_scale_thickness")
      .sdna("flag", GP_SCULPT_SETT_FLAG_SCALE_THICKNESS)
      .no_deg_update()
      .label("Scale Stroke Thickness")
      .description("Scale the stroke thickness when transforming strokes")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_automasking_stroke")
      .sdna("flag", GP_SCULPT_SETT_FLAG_AUTOMASK_STROKE)
      .no_deg_update()
      .label("Auto-Masking Strokes")
      .description("Affect only strokes below the cursor")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_automasking_layer_stroke")
      .sdna("flag", GP_SCULPT_SETT_FLAG_AUTOMASK_LAYER_STROKE)
      .no_deg_update()
      .label("Auto-Masking Layer")
      .description("Affect only strokes below the cursor")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_automasking_material_stroke")
      .sdna("flag", GP_SCULPT_SETT_FLAG_AUTOMASK_MATERIAL_STROKE)
      .no_deg_update()
      .label("Auto-Masking Material")
      .description("Affect only strokes below the cursor")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_automasking_layer_active")
      .sdna("flag", GP_SCULPT_SETT_FLAG_AUTOMASK_LAYER_ACTIVE)
      .no_deg_update()
      .label("Auto-Masking Layer")
      .description("Affect only the Active Layer")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_automasking_material_active")
      .sdna("flag", GP_SCULPT_SETT_FLAG_AUTOMASK_MATERIAL_ACTIVE)
      .no_deg_update()
      .label("Auto-Masking Material")
      .description("Affect only the Active Material")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  /* custom falloff curve */
  srna.add_pointer("multiframe_falloff_curve")
      .sdna("cur_falloff")
      .no_deg_update()
      .struct_type("CurveMapping")
      .label("Curve")
      .description("Custom curve to control falloff of brush effect by Grease Pencil frames")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  /* custom primitive curve */
  srna.add_pointer("thickness_primitive_curve")
      .sdna("cur_primitive")
      .no_deg_update()
      .struct_type("CurveMapping")
      .label("Curve")
      .description("Custom curve to control primitive thickness")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  /* lock axis */
  srna.add_enum("lock_axis")
      .sdna("lock_axis")
      .items(rna_enum_gpencil_lock_axis_items)
      .label("Lock Axis")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA);

  /* threshold for cutter */
  srna.add_float("intersection_threshold")
      .sdna("isect_threshold")
      .no_deg_update()
      .range(0.0f, 10.0f)
      .default_value(0.1f)
      .label("Threshold")
      .description("Threshold for stroke intersections")
      .animatable(false);
}

static void rna_def_curves_sculpt(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CurvesSculpt", "Paint");
  srna.path_func("rna_CurvesSculpt_path").label("Curves Sculpt Paint").undo(false);
}

void RNA_def_sculpt_paint(BlenderRNA *brna)
{
  /* *** Non-Animated *** */
  RNA_define_animate_sdna(false);
  rna_def_paint_curve(brna);
  rna_def_paint(brna);
  rna_def_unified_paint_settings(brna);
  rna_def_mesh_automasking_settings(brna);
  rna_def_sculpt(brna);
  rna_def_uv_sculpt(brna);
  rna_def_gp_paint(brna);
  rna_def_gp_vertexpaint(brna);
  rna_def_gp_sculptpaint(brna);
  rna_def_gp_weightpaint(brna);
  rna_def_vertex_paint(brna);
  rna_def_paint_mode(brna);
  rna_def_image_paint(brna);
  rna_def_particle_edit(brna);
  rna_def_gpencil_guides(brna);
  rna_def_gpencil_sculpt(brna);
  rna_def_curves_sculpt(brna);
  RNA_define_animate_sdna(true);
}

}  // namespace blender

#endif
