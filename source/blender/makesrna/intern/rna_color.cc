/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_color_types.h"
#include "DNA_texture_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_color_space_convert_default_items[] = {
    {0,
     "NONE",
     0,
     "None",
     "Do not perform any color transform on load, treat colors as in scene linear space "
     "already"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_color_space_interop_id_default_items[] = {
    {-1, "NONE", 0, "None", "The color space has no interop ID"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "RNA_access.hh"
#  include "RNA_path.hh"

#  include "DNA_image_types.h"
#  include "DNA_material_types.h"
#  include "DNA_movieclip_types.h"
#  include "DNA_node_types.h"
#  include "DNA_object_types.h"
#  include "DNA_particle_types.h"
#  include "DNA_sequence_types.h"

#  include "MEM_guardedalloc.h"

#  include "BLI_listbase.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_colorband.hh"
#  include "BKE_colortools.hh"
#  include "BKE_context.hh"
#  include "BKE_image.hh"
#  include "BKE_linestyle.h"
#  include "BKE_main.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_node_legacy_types.hh"
#  include "BKE_node_tree_update.hh"

#  include "DEG_depsgraph.hh"

#  include "IMB_colormanagement.hh"

#  include "MOV_read.hh"

#  include "SEQ_iterator.hh"
#  include "SEQ_relations.hh"

namespace blender {

struct SeqCurveMappingUpdateData {
  Scene *scene;
  CurveMapping *curve;
};

static bool seq_update_modifier_curve(Strip *strip, void *user_data)
{
  /* Invalidate cache of any strips that have modifiers using this
   * curve mapping. */
  SeqCurveMappingUpdateData *data = static_cast<SeqCurveMappingUpdateData *>(user_data);
  for (StripModifierData &smd : strip->modifiers) {
    if (smd.type == eSeqModifierType_Curves) {
      CurvesModifierData *cmd = reinterpret_cast<CurvesModifierData *>(&smd);
      if (&cmd->curve_mapping == data->curve) {
        seq::relations_invalidate_cache(data->scene, strip);
      }
    }
  }
  return true;
}

static void seq_notify_curve_update(CurveMapping *curve, ID *id)
{
  if (id && GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);
    if (scene->ed) {
      SeqCurveMappingUpdateData data{scene, curve};
      seq::foreach_strip(&scene->ed->seqbase, seq_update_modifier_curve, &data);
    }
  }
}

static int rna_CurveMapping_curves_length(PointerRNA *ptr)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);
  int len;

  for (len = 0; len < CM_TOT; len++) {
    if (!cumap->cm[len].curve) {
      break;
    }
  }

  return len;
}

static void rna_CurveMapping_curves_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  rna_iterator_array_begin(
      iter, ptr, cumap->cm, sizeof(CurveMap), rna_CurveMapping_curves_length(ptr), 0, nullptr);
}

static void rna_CurveMapping_clip_set(PointerRNA *ptr, bool value)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  /* Clipping is always done for wrapped curves, so don't allow user to change it. */
  if (cumap->flag & CUMA_USE_WRAPPING) {
    return;
  }

  if (value) {
    cumap->flag |= CUMA_DO_CLIP;
  }
  else {
    cumap->flag &= ~CUMA_DO_CLIP;
  }

  BKE_curvemapping_changed(cumap, false);
}

static void rna_CurveMapping_black_level_set(PointerRNA *ptr, const float *values)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);
  cumap->black[0] = values[0];
  cumap->black[1] = values[1];
  cumap->black[2] = values[2];
  BKE_curvemapping_set_black_white(cumap, nullptr, nullptr);
}

static void rna_CurveMapping_white_level_set(PointerRNA *ptr, const float *values)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);
  cumap->white[0] = values[0];
  cumap->white[1] = values[1];
  cumap->white[2] = values[2];
  BKE_curvemapping_set_black_white(cumap, nullptr, nullptr);
}

static void rna_CurveMapping_tone_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  /* Film-like tone only works with the combined curve, which is the fourth curve, so if the user
   * changed to film-like make the combined curve current, as we now hide the rest of the curves
   * since they no longer have an effect. */
  CurveMapping *curve_mapping = static_cast<CurveMapping *>(ptr->data);
  if (curve_mapping->tone == CURVE_TONE_FILMLIKE) {
    curve_mapping->cur = 3;
  }

  seq_notify_curve_update(curve_mapping, ptr->owner_id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
}

static void rna_CurveMapping_extend_update(Main * /*bmain*/,
                                           Scene * /*scene*/,
                                           PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
}

static void rna_CurveMapping_clipminx_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  *min = -100.0f;
  *max = cumap->clipr.xmax;
}

static void rna_CurveMapping_clipminy_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  *min = -100.0f;
  *max = cumap->clipr.ymax;
}

static void rna_CurveMapping_clipmaxx_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  *min = cumap->clipr.xmin;
  *max = 100.0f;
}

static void rna_CurveMapping_clipmaxy_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  CurveMapping *cumap = static_cast<CurveMapping *>(ptr->data);

  *min = cumap->clipr.ymin;
  *max = 100.0f;
}

static std::optional<std::string> rna_ColorRamp_path(const PointerRNA *ptr)
{
  /* handle the cases where a single data-block may have 2 ramp types */
  if (ptr->owner_id) {
    ID *id = ptr->owner_id;

    switch (GS(id->name)) {
      case ID_NT: {
        bNodeTree *ntree = id_cast<bNodeTree *>(id);
        bNode *node;

        for (node = ntree->nodes.first(); node; node = node->next) {
          if (ELEM(node->type_legacy, SH_NODE_VALTORGB, TEX_NODE_VALTORGB)) {
            if (node->storage == ptr->data) {
              /* all node color ramp properties called 'color_ramp'
               * prepend path from ID to the node
               */
              PointerRNA node_ptr = RNA_pointer_create_discrete(id, RNA_Node, node);
              std::string node_path = RNA_path_from_ID_to_struct(&node_ptr).value_or("");
              return fmt::format("{}.color_ramp", node_path);
            }
          }
        }
        break;
      }

      case ID_LS: {
        /* may be nullptr */
        return BKE_linestyle_path_to_color_ramp(id_cast<FreestyleLineStyle *>(id),
                                                static_cast<ColorBand *>(ptr->data));
      }

      /* Grease Pencil gradients are stored under the #MaterialGPencilStyle the material. */
      case ID_MA: {
        return "grease_pencil.gradient";
      }

      default:
        /* everything else just uses 'color_ramp' */
        return "color_ramp";
    }
  }
  else {
    /* everything else just uses 'color_ramp' */
    return "color_ramp";
  }

  return std::nullopt;
}

static std::optional<std::string> rna_ColorRampElement_path(const PointerRNA *ptr)
{
  PointerRNA ramp_ptr;
  PropertyRNA *prop;
  std::optional<std::string> path;
  int index;

  /* helper macro for use here to try and get the path
   * - this calls the standard code for getting a path to a texture...
   */

#  define COLRAMP_GETPATH \
    { \
      prop = RNA_struct_find_property(&ramp_ptr, "elements"); \
      if (prop) { \
        index = RNA_property_collection_lookup_index(&ramp_ptr, prop, ptr); \
        if (index != -1) { \
          std::string texture_path = rna_ColorRamp_path(&ramp_ptr).value_or(""); \
          path = fmt::format("{}.elements[{}]", texture_path, index); \
        } \
      } \
    } \
    (void)0

  /* determine the path from the ID-block to the ramp */
  /* FIXME: this is a very slow way to do it, but it will have to suffice... */
  if (ptr->owner_id) {
    ID *id = ptr->owner_id;

    switch (GS(id->name)) {
      case ID_NT: {
        bNodeTree *ntree = id_cast<bNodeTree *>(id);
        bNode *node;

        for (node = ntree->nodes.first(); node; node = node->next) {
          if (ELEM(node->type_legacy, SH_NODE_VALTORGB, TEX_NODE_VALTORGB)) {
            ramp_ptr = RNA_pointer_create_discrete(id, RNA_ColorRamp, node->storage);
            COLRAMP_GETPATH;
          }
        }
        break;
      }
      case ID_LS: {
        ListBaseT<LinkData> listbase;
        LinkData *link;

        BKE_linestyle_modifier_list_color_ramps(id_cast<FreestyleLineStyle *>(id), &listbase);
        for (link = listbase.first(); link; link = link->next) {
          ramp_ptr = RNA_pointer_create_discrete(id, RNA_ColorRamp, link->data);
          COLRAMP_GETPATH;
        }
        listbase.free_no_destruct();
        break;
      }
      case ID_MA: {

        /** Grease Pencil gradients are stored under the #MaterialGPencilStyle the material.
         * Create pointer to the ID block, and try to resolve "gradient" pointer. */
        ramp_ptr = RNA_id_pointer_create(id);
        if (RNA_path_resolve(&ramp_ptr, "grease_pencil.gradient", &ramp_ptr, &prop)) {
          COLRAMP_GETPATH;
        }
        break;
      }

      default: /* everything else should have a "color_ramp" property */
      {
        /* create pointer to the ID block, and try to resolve "color_ramp" pointer */
        ramp_ptr = RNA_id_pointer_create(id);
        if (RNA_path_resolve(&ramp_ptr, "color_ramp", &ramp_ptr, &prop)) {
          COLRAMP_GETPATH;
        }
        break;
      }
    }
  }

  /* cleanup the macro we defined */
#  undef COLRAMP_GETPATH

  return path;
}

static void rna_ColorRamp_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->owner_id) {
    ID *id = ptr->owner_id;

    switch (GS(id->name)) {
      case ID_MA: {
        Material *ma = id_cast<Material *>(ptr->owner_id);

        DEG_id_tag_update(&ma->id, 0);
        WM_main_add_notifier(NC_MATERIAL | ND_SHADING_DRAW, ma);
        break;
      }
      case ID_NT: {
        bNodeTree *ntree = id_cast<bNodeTree *>(id);
        bNode *node;

        for (node = ntree->nodes.first(); node; node = node->next) {
          if (ELEM(node->type_legacy, SH_NODE_VALTORGB, TEX_NODE_VALTORGB)) {
            BKE_ntree_update_tag_node_property(ntree, node);
            BKE_main_ensure_invariants(*bmain, ntree->id);
          }
        }
        break;
      }
      case ID_TE: {
        Tex *tex = id_cast<Tex *>(ptr->owner_id);

        DEG_id_tag_update(&tex->id, 0);
        WM_main_add_notifier(NC_TEXTURE, tex);
        break;
      }
      case ID_LS: {
        FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);

        WM_main_add_notifier(NC_LINESTYLE, linestyle);
        break;
      }
      case ID_OB: {
        Object *ob = id_cast<Object *>(ptr->owner_id);
        /* Color Ramp for particle display is owned by the object (see #54422) */
        WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, ob);
        break;
      }
      case ID_PA: {
        ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
        WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, part);
        break;
      }
      default:
        break;
    }
  }
}

static void rna_ColorRamp_eval(ColorBand *coba, float position, float color[4])
{
  BKE_colorband_evaluate(coba, position, color);
}

static CBData *rna_ColorRampElement_new(ColorBand *coba, ReportList *reports, float position)
{
  CBData *element = BKE_colorband_element_add(coba, position);

  if (element == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Unable to add element to colorband (limit %d)", MAXCOLORBAND);
  }

  return element;
}

static void rna_ColorRampElement_remove(ColorBand *coba,
                                        ReportList *reports,
                                        PointerRNA *element_ptr)
{
  CBData *element = static_cast<CBData *>(element_ptr->data);
  int index = int(element - coba->data);
  if (!BKE_colorband_element_remove(coba, index)) {
    BKE_report(reports, RPT_ERROR, "Element not found in element collection or last element");
    return;
  }

  element_ptr->invalidate();
}

static void rna_CurveMap_remove_point(CurveMap *cuma, ReportList *reports, PointerRNA *point_ptr)
{
  CurveMapPoint *point = static_cast<CurveMapPoint *>(point_ptr->data);
  if (BKE_curvemap_remove_point(cuma, point) == false) {
    BKE_report(reports, RPT_ERROR, "Unable to remove curve point");
    return;
  }

  point_ptr->invalidate();
}

static void rna_Scopes_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scopes *s = static_cast<Scopes *>(ptr->data);
  s->ok = 0;
}

static const ColorManagedDisplaySettings *rna_display_settings_from_view_settings(
    const PointerRNA *ptr, const Scene *scene = nullptr)
{
  /* Assumes view_settings and display_settings are stored next to each other. */
  PointerRNA parent_ptr = ptr->parent();
  if (parent_ptr) {
    PointerRNA display_ptr = RNA_pointer_get(&parent_ptr, "display_settings");
    if (display_ptr.type == RNA_ColorManagedDisplaySettings) {
      return display_ptr.data_as<const ColorManagedDisplaySettings>();
    }
  }

  if (ptr->owner_id && GS(ptr->owner_id->name) == ID_SCE) {
    return &reinterpret_cast<const Scene *>(ptr->owner_id)->display_settings;
  }

  if (scene) {
    /* Shouldn't be necessary and is not correct in general, but just in case. */
    return &scene->display_settings;
  }

  return nullptr;
}

static ColorManagedViewSettings *rna_view_settings_from_display_settings(PointerRNA *ptr)
{
  /* Assumes view_settings and display_settings are stored next to each other. */
  PointerRNA parent_ptr = ptr->parent();
  if (parent_ptr) {
    PointerRNA view_ptr = RNA_pointer_get(&parent_ptr, "view_settings");
    if (view_ptr.type == RNA_ColorManagedViewSettings) {
      return view_ptr.data_as<ColorManagedViewSettings>();
    }
  }

  return nullptr;
}

static int rna_ColorManagedDisplaySettings_display_device_get(PointerRNA *ptr)
{
  ColorManagedDisplaySettings *display = static_cast<ColorManagedDisplaySettings *>(ptr->data);

  return IMB_colormanagement_display_get_named_index(display->display_device);
}

static void rna_ColorManagedDisplaySettings_display_device_set(PointerRNA *ptr, int value)
{
  ColorManagedDisplaySettings *display = static_cast<ColorManagedDisplaySettings *>(ptr->data);
  const char *name = IMB_colormanagement_display_get_indexed_name(value);

  /* Keep the current display for invalid indices, that may come from animation. */
  if (name && name[0]) {
    STRNCPY_UTF8(display->display_device, name);
  }
}

static const EnumPropertyItem *rna_ColorManagedDisplaySettings_display_device_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_display_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

static void rna_display_and_view_settings_node_update(Main *bmain, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (id && GS(id->name) == ID_NT) {
    /* Find a node ancestor and tag it. */
    PointerRNA node_ptr = ptr->parent();
    while (node_ptr && !RNA_struct_is_a(node_ptr.type, RNA_Node)) {
      node_ptr = node_ptr.parent();
    }

    if (node_ptr) {
      bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
      bNode *node = node_ptr.data_as<bNode>();
      BKE_ntree_update_tag_node_property(ntree, node);
      BKE_main_ensure_invariants(*bmain, ntree->id);
    }
  }
}

static void rna_ColorManagedDisplaySettings_display_device_update(Main *bmain,
                                                                  Scene * /*scene*/,
                                                                  PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (id && GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);

    IMB_colormanagement_validate_settings(&scene->display_settings, &scene->view_settings);

    DEG_id_tag_update(id, 0);
    WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);

    /* Color management can be baked into shaders, need to refresh. */
    for (Material *ma = bmain->materials.first(); ma; ma = static_cast<Material *>(ma->id.next)) {
      DEG_id_tag_update(&ma->id, ID_RECALC_SYNC_TO_EVAL);
    }
  }
  else {
    ColorManagedViewSettings *view_settings = rna_view_settings_from_display_settings(ptr);
    if (view_settings) {
      IMB_colormanagement_validate_settings(ptr->data_as<const ColorManagedDisplaySettings>(),
                                            view_settings);
      if (ptr->owner_id) {
        DEG_id_tag_update(ptr->owner_id, 0);
      }
    }

    rna_display_and_view_settings_node_update(bmain, ptr);
  }
}

static int rna_ColorManagedViewSettings_view_transform_get(PointerRNA *ptr)
{
  ColorManagedViewSettings *view = static_cast<ColorManagedViewSettings *>(ptr->data);
  return IMB_colormanagement_view_get_id_by_name(view->view_transform);
}

static void rna_ColorManagedViewSettings_view_transform_set(PointerRNA *ptr, int value)
{
  ColorManagedViewSettings *view = static_cast<ColorManagedViewSettings *>(ptr->data);

  const char *view_name = IMB_colormanagement_view_get_name_by_id(value);
  if (!view_name) {
    return;
  }

  STRNCPY_UTF8(view->view_transform, view_name);

  const char *look_name = IMB_colormanagement_look_validate_for_view(view_name, view->look);
  if (look_name) {
    STRNCPY_UTF8(view->look, look_name);
  }
}

static const EnumPropertyItem *rna_ColorManagedViewSettings_view_transform_itemf(
    bContext *C, PointerRNA *ptr, PropertyRNA * /*prop*/, bool *r_free)
{
  const ColorManagedDisplaySettings *display_settings = rna_display_settings_from_view_settings(
      ptr, CTX_data_scene(C));

  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_view_items_add(&items, &totitem, display_settings->display_device);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;
  return items;
}

static int rna_ColorManagedViewSettings_look_get(PointerRNA *ptr)
{
  ColorManagedViewSettings *view = static_cast<ColorManagedViewSettings *>(ptr->data);

  return IMB_colormanagement_look_get_named_index(view->look);
}

static void rna_ColorManagedViewSettings_look_set(PointerRNA *ptr, int value)
{
  ColorManagedViewSettings *view = static_cast<ColorManagedViewSettings *>(ptr->data);

  const char *name = IMB_colormanagement_look_get_indexed_name(value);

  if (name) {
    STRNCPY_UTF8(view->look, name);
  }
}

static const EnumPropertyItem *rna_ColorManagedViewSettings_look_itemf(bContext * /*C*/,
                                                                       PointerRNA *ptr,
                                                                       PropertyRNA * /*prop*/,
                                                                       bool *r_free)
{
  ColorManagedViewSettings *view = static_cast<ColorManagedViewSettings *>(ptr->data);
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_look_items_add(&items, &totitem, view->view_transform);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;
  return items;
}

static void rna_ColorManagedViewSettings_use_curves_set(PointerRNA *ptr, bool value)
{
  ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(ptr->data);

  if (value) {
    view_settings->flag |= COLORMANAGE_VIEW_USE_CURVES;

    if (view_settings->curve_mapping == nullptr) {
      view_settings->curve_mapping = BKE_curvemapping_add(4, 0.0f, 0.0f, 1.0f, 1.0f);
    }
  }
  else {
    view_settings->flag &= ~COLORMANAGE_VIEW_USE_CURVES;
  }
}

static void rna_ColorManagedViewSettings_whitepoint_get(PointerRNA *ptr, float value[3])
{
  const ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(
      ptr->data);
  IMB_colormanagement_get_whitepoint(view_settings->temperature, view_settings->tint, value);
}

static void rna_ColorManagedViewSettings_whitepoint_set(PointerRNA *ptr, const float value[3])
{
  ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(ptr->data);
  IMB_colormanagement_set_whitepoint(value, view_settings->temperature, view_settings->tint);
}

static bool rna_ColorManagedViewSettings_is_hdr_get(PointerRNA *ptr)
{
  ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(ptr->data);
  if (GS(ptr->owner_id->name) != ID_SCE) {
    return false;
  }
  const Scene *scene = reinterpret_cast<const Scene *>(ptr->owner_id);
  if (&scene->view_settings != view_settings) {
    return false;
  }
  return IMB_colormanagement_display_is_hdr(&scene->display_settings,
                                            view_settings->view_transform);
}

static bool rna_ColorManagedViewSettings_support_emulation_get(PointerRNA *ptr)
{
  ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(ptr->data);
  if (GS(ptr->owner_id->name) != ID_SCE) {
    return false;
  }
  const Scene *scene = reinterpret_cast<const Scene *>(ptr->owner_id);
  if (&scene->view_settings != view_settings) {
    return false;
  }
  return IMB_colormanagement_display_support_emulation(&scene->display_settings,
                                                       view_settings->view_transform);
}

static int rna_ViewSettings_only_view_look_editable(const PointerRNA *ptr, const char **r_info)
{
  ColorManagedViewSettings *view_settings = static_cast<ColorManagedViewSettings *>(ptr->data);

  if (view_settings->flag & COLORMANAGE_VIEW_ONLY_VIEW_LOOK) {
    if (r_info) {
      *r_info = N_("Only view transform and look can be edited for these settings");
    }
    return 0;
  }

  return PROP_EDITABLE;
}

static bool rna_ColorManagedColorspaceSettings_is_data_get(PointerRNA *ptr)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);
  const char *data_name = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DATA);
  return STREQ(colorspace->name, data_name);
}

static void rna_ColorManagedColorspaceSettings_is_data_set(PointerRNA *ptr, bool value)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);
  if (value) {
    const char *data_name = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DATA);
    IMB_colormanagement_colorspace_settings_set(colorspace, data_name);
  }
}

static int rna_ColorManagedColorspaceSettings_colorspace_get(PointerRNA *ptr)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);

  return IMB_colormanagement_colorspace_get_named_index(colorspace->name);
}

static void rna_ColorManagedColorspaceSettings_colorspace_set(PointerRNA *ptr, int value)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);
  const char *name = IMB_colormanagement_colorspace_get_indexed_name(value);

  if (name && name[0]) {
    IMB_colormanagement_colorspace_settings_set(colorspace, name);
  }
}

static int rna_ColorManagedColorspaceSettings_interop_id_get(PointerRNA *ptr)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);
  return IMB_colormanagement_colorspace_get_interop_id_index(colorspace->name,
                                                             colorspace->interop_id);
}

static void rna_ColorManagedColorspaceSettings_interop_id_set(PointerRNA *ptr, int value)
{
  ColorManagedColorspaceSettings *colorspace = static_cast<ColorManagedColorspaceSettings *>(
      ptr->data);
  IMB_colormanagement_colorspace_interop_id_set(colorspace->name, colorspace->interop_id, value);
}

static const EnumPropertyItem *rna_ColorManagedColorspaceSettings_interop_id_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  RNA_enum_items_add(&items, &totitem, rna_enum_color_space_interop_id_default_items);
  IMB_colormanagement_interop_id_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

static const EnumPropertyItem *rna_ColorManagedColorspaceSettings_colorspace_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_colorspace_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

static void rna_ColorManagedColorspaceSettings_reload_update(Main *bmain,
                                                             Scene * /*scene*/,
                                                             PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (!id) {
    /* Happens for color space settings on operators. */
    return;
  }

  if (GS(id->name) == ID_IM) {
    Image *ima = id_cast<Image *>(id);

    DEG_id_tag_update(&ima->id, 0);
    DEG_id_tag_update(&ima->id, ID_RECALC_SOURCE);

    BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_COLORMANAGE);

    WM_main_add_notifier(NC_IMAGE | ND_DISPLAY, &ima->id);
    WM_main_add_notifier(NC_IMAGE | NA_EDITED, &ima->id);
  }
  else if (GS(id->name) == ID_MC) {
    MovieClip *clip = id_cast<MovieClip *>(id);

    DEG_id_tag_update(&clip->id, ID_RECALC_SOURCE);
    seq::relations_invalidate_movieclip_strips(bmain, clip);

    WM_main_add_notifier(NC_MOVIECLIP | ND_DISPLAY, &clip->id);
    WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, &clip->id);
  }
  else if (GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);
    seq::relations_invalidate_scene_strips(bmain, scene);

    if (scene->ed) {
      ColorManagedColorspaceSettings *colorspace_settings =
          static_cast<ColorManagedColorspaceSettings *>(ptr->data);

      if (&scene->sequencer_colorspace_settings == colorspace_settings) {
        /* Scene colorspace was changed. */
        seq::cache_cleanup(scene, seq::CacheCleanup::All);
      }
      else {
        /* Strip colorspace was likely changed. */
        Strip *strip = rna_strip_find_by_colorspace_settings(scene->ed, colorspace_settings);

        if (strip) {
          if (strip->data->proxy && strip->data->proxy->anim) {
            MOV_close(strip->data->proxy->anim);
            strip->data->proxy->anim = nullptr;
          }

          seq::relations_invalidate_cache_raw(scene, strip);
        }
      }

      WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
    }
  }
}

static std::optional<std::string> rna_ColorManagedSequencerColorspaceSettings_path(
    const PointerRNA * /*ptr*/)
{
  return "sequencer_colorspace_settings";
}

static void rna_ColorManagement_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (!id) {
    return;
  }

  if (GS(id->name) == ID_SCE) {
    WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
  }
  else {
    rna_display_and_view_settings_node_update(bmain, ptr);
  }
}

/* this function only exists because #BKE_curvemap_evaluateF uses a 'const' qualifier */
static float rna_CurveMapping_evaluateF(CurveMapping *cumap,
                                        ReportList *reports,
                                        CurveMap *cuma,
                                        float value)
{
  if (&cumap->cm[0] != cuma && &cumap->cm[1] != cuma && &cumap->cm[2] != cuma &&
      &cumap->cm[3] != cuma)
  {
    BKE_report(reports, RPT_ERROR, "CurveMapping does not own CurveMap");
    return 0.0f;
  }

  if (!cuma->table) {
    BKE_curvemapping_init(cumap);
  }
  return BKE_curvemap_evaluateF(cumap, cuma, value);
}

static void rna_CurveMap_initialize(CurveMapping *cumap)
{
  BKE_curvemapping_init(cumap);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_curvemappoint(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_handle_type_items[] = {
      {0, "AUTO", 0, "Auto Handle", ""},
      {CUMA_HANDLE_AUTO_ANIM, "AUTO_CLAMPED", 0, "Auto-Clamped Handle", ""},
      {CUMA_HANDLE_VECTOR, "VECTOR", 0, "Vector Handle", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CurveMapPoint");
  srna.label("CurveMapPoint").description("Point of a curve used for a curve mapping");

  srna.add_float_array("location", 2, PROP_XYZ)
      .sdna("x")
      .label("Location")
      .description("X/Y coordinates of the curve point");

  srna.add_enum("handle_type")
      .sdna_bitflag("flag")
      .items(prop_handle_type_items)
      .label("Handle Type")
      .description("Curve interpolation at this point: Bézier or vector");

  srna.add_bool("select")
      .sdna("flag", CUMA_SELECT)
      .label("Select")
      .description("Selection state of the curve point");
}

static void rna_def_curvemap_points_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CurveMapPoints");
  rna::StructBuilder srna = rna::add_struct(brna, "CurveMapPoints");
  srna.sdna("CurveMap").label("Curve Map Point").description("Collection of Curve Map Points");

  rna::FunctionBuilder func = srna.add_function("new", "BKE_curvemap_insert");
  func.description("Add point to CurveMap");
  func.add_float("position")
      .label("Position")
      .description("Position to add point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_float("value")
      .label("Value")
      .description("Value of point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_pointer("point")
      .struct_type("CurveMapPoint")
      .label("")
      .description("New point")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_CurveMap_remove_point");
  func.use_reports().description("Delete point from CurveMap");
  func.add_pointer("point")
      .struct_type("CurveMapPoint")
      .label("")
      .description("PointElement to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_curvemap(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "CurveMap");
  srna.label("CurveMap").description("Curve in a curve mapping");

  prop = srna.add_collection("points")
             .sdna("curve", "totpoint")
             .struct_type("CurveMapPoint")
             .label("Points");
  rna_def_curvemap_points_api(brna, prop);
}

static void rna_def_curvemapping(BlenderRNA *brna)
{
  static const EnumPropertyItem tone_items[] = {
      {CURVE_TONE_STANDARD,
       "STANDARD",
       0,
       "Standard",
       "Combined curve is applied to each channel individually, which may result in a change of "
       "hue"},
      {CURVE_TONE_FILMLIKE, "FILMLIKE", 0, "Filmlike", "Keeps the hue constant"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_extend_items[] = {
      {0, "HORIZONTAL", 0, "Horizontal", ""},
      {CUMA_EXTEND_EXTRAPOLATE, "EXTRAPOLATED", 0, "Extrapolated", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CurveMapping");
  srna.label("CurveMapping")
      .description(
          "Curve mapping to map color, vector and scalar values to other values using "
          "a user defined curve");

  srna.add_enum("tone")
      .sdna("tone")
      .items(tone_items)
      .label("Tone")
      .description("Tone of the curve")
      .update("rna_CurveMapping_tone_update");

  srna.add_bool("use_clip")
      .sdna("flag", CUMA_DO_CLIP)
      .label("Clip")
      .description("Force the curve view to fit a defined boundary")
      .funcs(nullptr, "rna_CurveMapping_clip_set");

  srna.add_float("clip_min_x")
      .sdna("clipr.xmin")
      .range(-100.0f, 100.0f)
      .label("Clip Min X")
      .funcs(nullptr, nullptr, "rna_CurveMapping_clipminx_range");

  srna.add_float("clip_min_y")
      .sdna("clipr.ymin")
      .range(-100.0f, 100.0f)
      .label("Clip Min Y")
      .funcs(nullptr, nullptr, "rna_CurveMapping_clipminy_range");

  srna.add_float("clip_max_x")
      .sdna("clipr.xmax")
      .range(-100.0f, 100.0f)
      .label("Clip Max X")
      .funcs(nullptr, nullptr, "rna_CurveMapping_clipmaxx_range");

  srna.add_float("clip_max_y")
      .sdna("clipr.ymax")
      .range(-100.0f, 100.0f)
      .label("Clip Max Y")
      .funcs(nullptr, nullptr, "rna_CurveMapping_clipmaxy_range");

  srna.add_enum("extend")
      .sdna_bitflag("flag")
      .items(prop_extend_items)
      .label("Extend")
      .description("Extrapolate the curve or extend it horizontally")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY)
      .update("rna_CurveMapping_extend_update");

  srna.add_collection("curves")
      .funcs("rna_CurveMapping_curves_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_CurveMapping_curves_length")
      .struct_type("CurveMap")
      .label("Curves");

  srna.add_float_array("black_level", 3, PROP_COLOR)
      .sdna("black")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1000.0f, 1000.0f)
      .step(1)
      .label("Black Level")
      .description("For RGB curves, the color that black is mapped to")
      .funcs(nullptr, "rna_CurveMapping_black_level_set");

  srna.add_float_array("white_level", 3, PROP_COLOR)
      .sdna("white")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1000.0f, 1000.0f)
      .step(1)
      .label("White Level")
      .description("For RGB curves, the color that white is mapped to")
      .funcs(nullptr, "rna_CurveMapping_white_level_set");

  rna::FunctionBuilder func = srna.add_function("update", "BKE_curvemapping_changed_all");
  func.description("Update curve mapping after making changes");

  func = srna.add_function("reset_view", "BKE_curvemapping_reset_view");
  func.description("Reset the curve mapping grid to its clipping size");

  func = srna.add_function("initialize", "rna_CurveMap_initialize");
  func.description("Initialize curve");

  func = srna.add_function("evaluate", "rna_CurveMapping_evaluateF");
  func.use_reports().description("Evaluate curve at given location");
  func.add_pointer("curve")
      .struct_type("CurveMap")
      .label("curve")
      .description("Curve to evaluate")
      .never_null()
      .required();
  func.add_float("position")
      .label("Position")
      .description("Position to evaluate curve at")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_float("value")
      .label("Value")
      .description("Value of curve at given location")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_return();
}

static void rna_def_color_ramp_element(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ColorRampElement");
  srna.sdna("CBData")
      .path_func("rna_ColorRampElement_path")
      .label("Color Ramp Element")
      .description("Element defining a color at a position in the color ramp");

  srna.add_float_array("color", 4, PROP_COLOR)
      .sdna("r")
      .label("Color")
      .description("Set color of selected color stop")
      .update("rna_ColorRamp_update");

  srna.add_float("alpha", PROP_COLOR)
      .sdna("a")
      .label("Alpha")
      .description("Set alpha of selected color stop")
      .update("rna_ColorRamp_update");

  srna.add_float("position")
      .sdna("pos")
      .range(0, 1)
      .step(0.5f)
      .label("Position")
      .description("Set position of selected color stop")
      .update("rna_ColorRamp_update");
}

static void rna_def_color_ramp_element_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ColorRampElements");
  rna::StructBuilder srna = rna::add_struct(brna, "ColorRampElements");
  srna.sdna("ColorBand")
      .path_func("rna_ColorRampElement_path")
      .label("Color Ramp Elements")
      .description("Collection of Color Ramp Elements");

  /* TODO: make these functions generic in `texture.cc`. */
  rna::FunctionBuilder func = srna.add_function("new", "rna_ColorRampElement_new");
  func.description("Add element to Color Ramp").use_reports();
  func.add_float("position")
      .label("Position")
      .description("Position to add element")
      .range(0.0f, 1.0f)
      .step(1)
      .required();
  /* return type */
  func.add_pointer("element")
      .struct_type("ColorRampElement")
      .label("")
      .description("New element")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_ColorRampElement_remove");
  func.description("Delete element from Color Ramp").use_reports();
  func.add_pointer("element")
      .struct_type("ColorRampElement")
      .label("")
      .description("Element to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_color_ramp(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::FunctionBuilder func;

  static const EnumPropertyItem prop_interpolation_items[] = {
      {COLBAND_INTERP_EASE, "EASE", 0, "Ease", ""},
      {COLBAND_INTERP_CARDINAL, "CARDINAL", 0, "Cardinal", ""},
      {COLBAND_INTERP_LINEAR, "LINEAR", 0, "Linear", ""},
      {COLBAND_INTERP_B_SPLINE, "B_SPLINE", 0, "B-Spline", ""},
      {COLBAND_INTERP_CONSTANT, "CONSTANT", 0, "Constant", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_mode_items[] = {
      {COLBAND_BLEND_RGB, "RGB", 0, "RGB", ""},
      {COLBAND_BLEND_HSV, "HSV", 0, "HSV", ""},
      {COLBAND_BLEND_HSL, "HSL", 0, "HSL", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_hsv_items[] = {
      {COLBAND_HUE_NEAR, "NEAR", 0, "Near", ""},
      {COLBAND_HUE_FAR, "FAR", 0, "Far", ""},
      {COLBAND_HUE_CW, "CW", 0, "Clockwise", ""},
      {COLBAND_HUE_CCW, "CCW", 0, "Counter-Clockwise", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ColorRamp");
  srna.sdna("ColorBand")
      .path_func("rna_ColorRamp_path")
      .label("Color Ramp")
      .description("Color ramp mapping a scalar value to a color");

  prop = srna.add_collection("elements", PROP_COLOR)
             .sdna("data", "tot")
             .struct_type("ColorRampElement")
             .label("Elements")
             .update("rna_ColorRamp_update");
  rna_def_color_ramp_element_api(brna, prop);

  srna.add_enum("interpolation")
      .sdna("ipotype")
      .items(prop_interpolation_items)
      .label("Interpolation")
      .description("Set interpolation between color stops")
      .update("rna_ColorRamp_update");

  srna.add_enum("hue_interpolation")
      .sdna("ipotype_hue")
      .items(prop_hsv_items)
      .label("Color Interpolation")
      .description("Set color interpolation")
      .update("rna_ColorRamp_update");

  srna.add_enum("color_mode")
      .sdna("color_mode")
      .items(prop_mode_items)
      .label("Color Mode")
      .description("Set color mode to use for interpolation")
      .update("rna_ColorRamp_update");

#  if 0 /* use len(elements) */
  srna.add_int("total")
      .sdna("tot")
      /* needs a function to do the right thing when adding elements like colorband_add_cb() */
      .editable(false)
      .range(0, 31) /* MAXCOLORBAND = 32 */
      .label("Total")
      .description("Total number of elements")
      .update("rna_ColorRamp_update");
#  endif

  func = srna.add_function("evaluate", "rna_ColorRamp_eval");
  func.description("Evaluate Color Ramp");
  func.add_float("position")
      .label("Position")
      .description("Evaluate Color Ramp at position")
      .default_value(1.0f)
      .range(0.0f, 1.0f)
      .step(1)
      .required();
  /* return */
  func.add_float_array("color", 4, PROP_COLOR)
      .label("Color")
      .description("Color at given position")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_output();
}

static void rna_def_histogram(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_mode_items[] = {
      {HISTO_MODE_LUMA, "LUMA", 0, "Luma", "Luma"},
      {HISTO_MODE_RGB, "RGB", 0, "RGB", "Red Green Blue"},
      {HISTO_MODE_R, "R", 0, "R", "Red"},
      {HISTO_MODE_G, "G", 0, "G", "Green"},
      {HISTO_MODE_B, "B", 0, "B", "Blue"},
      {HISTO_MODE_ALPHA, "A", 0, "A", "Alpha"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Histogram");
  srna.label("Histogram").description("Statistical view of the levels of color in an image");

  srna.add_enum("mode")
      .sdna("mode")
      .items(prop_mode_items)
      .label("Mode")
      .description("Channels to display in the histogram")
      .translation_context(BLT_I18NCONTEXT_COLOR);

  srna.add_bool("show_line")
      .sdna("flag", HISTO_FLAG_LINE)
      .label("Show Line")
      .description("Display lines rather than filled shapes")
      .icon(ICON_GRAPH);
}

static void rna_def_scopes(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_wavefrm_mode_items[] = {
      {SCOPES_WAVEFRM_LUMA, "LUMA", ICON_COLOR, "Luma", ""},
      {SCOPES_WAVEFRM_RGB_PARADE, "PARADE", ICON_COLOR, "Parade", ""},
      {SCOPES_WAVEFRM_YCC_601, "YCBCR601", ICON_COLOR, "YCbCr (ITU 601)", ""},
      {SCOPES_WAVEFRM_YCC_709, "YCBCR709", ICON_COLOR, "YCbCr (ITU 709)", ""},
      {SCOPES_WAVEFRM_YCC_JPEG, "YCBCRJPG", ICON_COLOR, "YCbCr (JPEG)", ""},
      {SCOPES_WAVEFRM_RGB, "RGB", ICON_COLOR, "Red Green Blue", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_vecscope_mode_items[] = {
      {SCOPES_VECSCOPE_LUMA, "LUMA", ICON_COLOR, "Luma", ""},
      {SCOPES_VECSCOPE_RGB, "RGB", ICON_COLOR, "Red Green Blue", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Scopes");
  srna.label("Scopes").description("Scopes for statistical view of an image");

  srna.add_bool("use_full_resolution")
      .sdna_struct("Scopes", "sample_full", 1)
      .label("Full Sample")
      .description("Sample every pixel of the image")
      .update("rna_Scopes_update");

  srna.add_float("accuracy", PROP_PERCENTAGE)
      .sdna_struct("Scopes", "accuracy")
      .range(0.0, 100.0)
      .precision(1)
      .label("Accuracy")
      .description("Proportion of original image source pixel lines to sample")
      .update("rna_Scopes_update");

  srna.add_pointer("histogram")
      .never_null()
      .sdna_struct("Scopes", "hist")
      .struct_type("Histogram")
      .label("Histogram")
      .description("Histogram for viewing image statistics");

  srna.add_enum("waveform_mode")
      .sdna_struct("Scopes", "wavefrm_mode")
      .items(prop_wavefrm_mode_items)
      .label("Waveform Mode")
      .update("rna_Scopes_update");

  srna.add_float("waveform_alpha", PROP_FACTOR)
      .sdna_struct("Scopes", "wavefrm_alpha")
      .range(0, 1)
      .label("Waveform Opacity")
      .description("Opacity of the points");

  srna.add_enum("vectorscope_mode")
      .sdna_struct("Scopes", "vecscope_mode")
      .items(prop_vecscope_mode_items)
      .label("Vectorscope Mode")
      .update("rna_Scopes_update");

  srna.add_float("vectorscope_alpha", PROP_FACTOR)
      .sdna_struct("Scopes", "vecscope_alpha")
      .range(0, 1)
      .label("Vectorscope Opacity")
      .description("Opacity of the points");
}

static void rna_def_colormanage(BlenderRNA *brna)
{
  static const EnumPropertyItem display_device_items[] = {
      {0, "NONE", 0, "None", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem emulation_items[] = {
      {COLORMANAGE_DISPLAY_EMULATION_OFF,
       "OFF",
       0,
       "Off",
       "Directly output image as produced by OpenColorIO. This is not correct in general, but "
       "may be used when the system configuration and actual display device is known to match "
       "the chosen display"},
      {COLORMANAGE_DISPLAY_EMULATION_AUTO,
       "AUTO",
       0,
       "Automatic",
       "Display images consistent with most other applications, to preview images and video for "
       "export. A best effort is made to emulate the chosen display on the actual display "
       "device."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem look_items[] = {
      {0, "NONE", 0, "None", "Do not modify image in an artistic manner"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem view_transform_items[] = {
      {0,
       "NONE",
       0,
       "None",
       "Do not perform any color transform on display, use old non-color managed technique for "
       "display"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* ** Display Settings ** */
  rna::StructBuilder srna = rna::add_struct(brna, "ColorManagedDisplaySettings");
  srna.path_func("rna_ColorManagedDisplaySettings_path")
      .label("ColorManagedDisplaySettings")
      .description("Color management specific to display device");

  srna.add_enum("display_device")
      .items(display_device_items)
      .funcs("rna_ColorManagedDisplaySettings_display_device_get",
             "rna_ColorManagedDisplaySettings_display_device_set",
             "rna_ColorManagedDisplaySettings_display_device_itemf")
      .label("Display")
      .description(
          "Display name. For viewing, this is the display device that will be emulated by "
          "limiting "
          "the gamut and HDR colors. For image and video output, this is the display space used "
          "for "
          "writing.")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_WINDOW, "rna_ColorManagedDisplaySettings_display_device_update");

  srna.add_enum("emulation")
      .items(emulation_items)
      .label("Display Emulation")
      .description("Control how images in the chosen display are mapped to the physical display")
      .update(NC_WINDOW, "rna_ColorManagedDisplaySettings_display_device_update");

  /* ** View Settings ** */
  srna = rna::add_struct(brna, "ColorManagedViewSettings");
  srna.path_func("rna_ColorManagedViewSettings_path")
      .label("ColorManagedViewSettings")
      .description("Color management settings used for displaying images on the display");

  srna.add_enum("look")
      .items(look_items)
      .funcs("rna_ColorManagedViewSettings_look_get",
             "rna_ColorManagedViewSettings_look_set",
             "rna_ColorManagedViewSettings_look_itemf")
      .label("Look")
      .description("Additional transform applied before view transform for artistic needs")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_WINDOW, "rna_ColorManagement_update");

  srna.add_enum("view_transform")
      .items(view_transform_items)
      .funcs("rna_ColorManagedViewSettings_view_transform_get",
             "rna_ColorManagedViewSettings_view_transform_set",
             "rna_ColorManagedViewSettings_view_transform_itemf")
      .label("View")
      .description("View used when converting image to a display space")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_WINDOW, "rna_ColorManagement_update");

  srna.add_float("exposure", PROP_FACTOR)
      .sdna("exposure")
      .default_value(0.0f)
      .range(-32.0f, 32.0f)
      .soft_range(-10.0f, 10.0f)
      .step(1)
      .label("Exposure")
      .description("Exposure (stops) applied before display transform, multiplying by 2^exposure")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_float("gamma", PROP_FACTOR)
      .sdna("gamma")
      .default_value(1.0f)
      .range(0.0f, 5.0f)
      .label("Gamma")
      .description(
          "Additional gamma encoding after display transform, for output with custom gamma")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_pointer("curve_mapping")
      .sdna("curve_mapping")
      .label("Curve")
      .description("Color curve mapping applied before display transform")
      .update(NC_WINDOW, "rna_ColorManagement_update");

  srna.add_bool("use_curve_mapping")
      .sdna("flag", COLORMANAGE_VIEW_USE_CURVES)
      .funcs(nullptr, "rna_ColorManagedViewSettings_use_curves_set")
      .label("Use Curves")
      .description("Use RGB curved for pre-display transformation")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_bool("use_white_balance")
      .sdna("flag", COLORMANAGE_VIEW_USE_WHITE_BALANCE)
      .label("Use White Balance")
      .description("Perform chromatic adaption from a different white point")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_float("white_balance_temperature", PROP_COLOR_TEMPERATURE)
      .sdna("temperature")
      .default_value(6500.0f)
      .range(1800.0f, 100000.0f)
      .soft_range(2000.0f, 11000.0f)
      .step(100)
      .precision(0)
      .label("Temperature")
      .description("Color temperature of the scene's white point")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_float("white_balance_tint", PROP_FACTOR)
      .sdna("tint")
      .default_value(10.0f)
      .range(-500.0f, 500.0f)
      .soft_range(-150.0f, 150.0f)
      .step(1)
      .precision(1)
      .label("Tint")
      .description("Color tint of the scene's white point (the default of 10 matches daylight)")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_float_array("white_balance_whitepoint", 3, PROP_COLOR)
      .funcs("rna_ColorManagedViewSettings_whitepoint_get",
             "rna_ColorManagedViewSettings_whitepoint_set")
      .label("White Point")
      .description(
          "The color which gets mapped to white "
          "(automatically converted to/from temperature and tint)")
      .update(NC_WINDOW, "rna_ColorManagement_update")
      .editable_func("rna_ViewSettings_only_view_look_editable");

  srna.add_bool("is_hdr")
      .editable(false)
      .label("Is HDR")
      .description("The display and view transform supports high dynamic range colors")
      .funcs("rna_ColorManagedViewSettings_is_hdr_get");

  srna.add_bool("support_emulation")
      .editable(false)
      .label("Support Emulation")
      .description(
          "The display and view transform supports automatic emulation for another display "
          "device, "
          "using the display color spaces mechanism in OpenColorIO v2 configurations")
      .funcs("rna_ColorManagedViewSettings_support_emulation_get");

  /* ** Color-space ** */
  srna = rna::add_struct(brna, "ColorManagedInputColorspaceSettings");
  srna.path_func("rna_ColorManagedInputColorspaceSettings_path")
      .label("ColorManagedInputColorspaceSettings")
      .description("Input color space settings");

  srna.add_enum("name")
      .enum_no_context()
      .animatable(false)
      .items(rna_enum_color_space_convert_default_items)
      .funcs("rna_ColorManagedColorspaceSettings_colorspace_get",
             "rna_ColorManagedColorspaceSettings_colorspace_set",
             "rna_ColorManagedColorspaceSettings_colorspace_itemf")
      .label("Input Color Space")
      .description(
          "Color space in the image file, to convert to and from when saving and loading the "
          "image")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_WINDOW, "rna_ColorManagedColorspaceSettings_reload_update");

  srna.add_enum("interop_id")
      .enum_no_context()
      .animatable(false)
      .items(rna_enum_color_space_interop_id_default_items)
      .funcs("rna_ColorManagedColorspaceSettings_interop_id_get",
             "rna_ColorManagedColorspaceSettings_interop_id_set",
             "rna_ColorManagedColorspaceSettings_interop_id_itemf")
      .label("Interop ID")
      .description(
          "Identifier of the color space that works across OpenColorIO "
          "configurations, as defined by the ASWF Color Interop Forum")
      .update(NC_WINDOW, "rna_ColorManagedColorspaceSettings_reload_update");

  srna.add_bool("is_data")
      .animatable(false)
      .funcs("rna_ColorManagedColorspaceSettings_is_data_get",
             "rna_ColorManagedColorspaceSettings_is_data_set")
      .label("Is Data")
      .description(
          "Treat image as non-color data without color management, like normal or displacement "
          "maps")
      .update(NC_WINDOW, "rna_ColorManagedColorspaceSettings_reload_update");

  //
  srna = rna::add_struct(brna, "ColorManagedSequencerColorspaceSettings");
  srna.path_func("rna_ColorManagedSequencerColorspaceSettings_path")
      .label("ColorManagedSequencerColorspaceSettings")
      .description("Input color space settings");

  srna.add_enum("name")
      .enum_no_context()
      .items(rna_enum_color_space_convert_default_items)
      .funcs("rna_ColorManagedColorspaceSettings_colorspace_get",
             "rna_ColorManagedColorspaceSettings_colorspace_set",
             "rna_ColorManagedColorspaceSettings_colorspace_itemf")
      .label("Color Space")
      .description("Color space that the sequencer operates in")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_WINDOW, "rna_ColorManagedColorspaceSettings_reload_update");

  srna.add_enum("interop_id")
      .enum_no_context()
      .animatable(false)
      .items(rna_enum_color_space_interop_id_default_items)
      .funcs("rna_ColorManagedColorspaceSettings_interop_id_get",
             "rna_ColorManagedColorspaceSettings_interop_id_set",
             "rna_ColorManagedColorspaceSettings_interop_id_itemf")
      .label("Interop ID")
      .description(
          "Identifier of the color space that works across OpenColorIO "
          "configurations, as defined by the ASWF Color Interop Forum")
      .update(NC_WINDOW, "rna_ColorManagedColorspaceSettings_reload_update");
}

void RNA_def_color(BlenderRNA *brna)
{
  rna_def_curvemappoint(brna);
  rna_def_curvemap(brna);
  rna_def_curvemapping(brna);
  rna_def_color_ramp_element(brna);
  rna_def_color_ramp(brna);
  rna_def_histogram(brna);
  rna_def_scopes(brna);
  rna_def_colormanage(brna);
}

}  // namespace blender

#endif
