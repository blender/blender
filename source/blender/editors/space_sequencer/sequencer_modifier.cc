/* SPDX-FileCopyrightText: 2012 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spseq
 */

#include "BLI_listbase.hh"
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "DNA_scene_types.h"

#include "DEG_depsgraph.hh"

#include "BKE_context.hh"

#include "ED_sequencer.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "SEQ_modifier.hh"
#include "SEQ_relations.hh"
#include "SEQ_select.hh"
#include "SEQ_sound.hh"

#include "UI_interface_c.hh"

#include "sequencer_intern.hh"

namespace blender::ed::vse {

/**
 * If the "modifier" property is not set, fill the modifier property with the name of the modifier
 * with a UI panel below the mouse cursor, unless a specific modifier is set with a context
 * pointer. Used in order to apply modifier operators on hover over their panels.
 */
static bool strip_modifier_invoke_properties_with_hover(bContext *C,
                                                        wmOperator *op,
                                                        const wmEvent *event,
                                                        wmOperatorStatus *r_retval)
{
  if (RNA_struct_property_is_set(op->ptr, "modifier")) {
    return true;
  }

  /* Note that the context pointer is *not* the active modifier, it is set in UI layouts. */
  PointerRNA ctx_ptr = CTX_data_pointer_get_type(C, "modifier", RNA_StripModifier);
  if (ctx_ptr) {
    StripModifierData *smd = static_cast<StripModifierData *>(ctx_ptr.data);
    RNA_string_set(op->ptr, "modifier", smd->name);
    return true;
  }

  PointerRNA *panel_ptr = ui::region_panel_custom_data_under_cursor(C, event);
  if (panel_ptr == nullptr || !*panel_ptr) {
    /* The operators using this function can typically be called from UIs that aren't related to
     * the modifiers UI at all. So include #OPERATOR_PASS_THROUGH to not block events from reaching
     * other operators/handlers. */
    *r_retval = (OPERATOR_PASS_THROUGH | OPERATOR_CANCELLED);
    return false;
  }

  if (!RNA_struct_is_a(panel_ptr->type, RNA_StripModifier)) {
    /* Work around multiple operators using the same shortcut. The operators for the other
     * stacks in the property editor use the same key, and will not run after these return
     * OPERATOR_CANCELLED. */
    *r_retval = (OPERATOR_PASS_THROUGH | OPERATOR_CANCELLED);
    return false;
  }

  const StripModifierData *smd = static_cast<const StripModifierData *>(panel_ptr->data);
  RNA_string_set(op->ptr, "modifier", smd->name);
  return true;
}

/* -------------------------------------------------------------------- */
/** \name Add modifier operator
 * \{ */

static wmOperatorStatus strip_modifier_add_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);
  eStripModifierType type = RNA_enum_get<eStripModifierType>(op->ptr, "type");

  StripModifierData *smd = seq::modifier_new(strip, nullptr, type);
  seq::modifier_persistent_uid_init(*strip, *smd);

  seq::relations_invalidate_cache(scene, strip);
  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

static const EnumPropertyItem *filter_modifiers_by_sequence_type_itemf(bContext *C,
                                                                       PointerRNA * /*ptr*/,
                                                                       PropertyRNA * /*prop*/,
                                                                       bool * /*r_free*/)
{
  if (C == nullptr) {
    return rna_enum_strip_modifier_type_items;
  }

  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);
  if (strip) {
    if (ELEM(strip->type, STRIP_TYPE_SOUND)) {
      return rna_enum_strip_sound_modifier_type_items;
    }
  }
  return rna_enum_strip_video_modifier_type_items;
}

void SEQUENCER_OT_strip_modifier_add(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Add Strip Modifier";
  ot->idname = "SEQUENCER_OT_strip_modifier_add";
  ot->description = "Add a modifier to the strip";

  /* API callbacks. */
  ot->exec = strip_modifier_add_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  prop = srna.add_enum("type")
             .label("Type")
             .items(rna_enum_dummy_NULL_items)
             .items_func(filter_modifiers_by_sequence_type_itemf)
             .translation_context(BLT_I18NCONTEXT_ID_SEQUENCE);
  ot->prop = prop;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Remove Modifier Operator
 * \{ */

static wmOperatorStatus strip_modifier_remove_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);
  char name[MAX_NAME];

  RNA_string_get(op->ptr, "name", name);

  StripModifierData *smd = seq::modifier_find_by_name(strip, name);
  if (!smd) {
    return OPERATOR_CANCELLED;
  }

  seq::modifier_remove(strip, smd);

  if (ELEM(strip->type, STRIP_TYPE_SOUND)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS | ID_RECALC_AUDIO);
  }
  else {
    seq::relations_invalidate_cache(scene, strip);
  }
  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

void SEQUENCER_OT_strip_modifier_remove(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Remove Strip Modifier";
  ot->idname = "SEQUENCER_OT_strip_modifier_remove";
  ot->description = "Remove a modifier from the strip";

  /* API callbacks. */
  ot->exec = strip_modifier_remove_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_string("name")
      .label("Name")
      .description("Name of modifier to remove")
      .maxlength(MAX_NAME)
      .default_value("Name")
      .hidden();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Move Operator
 * \{ */

enum {
  SEQ_MODIFIER_MOVE_UP = 0,
  SEQ_MODIFIER_MOVE_DOWN,
};

static wmOperatorStatus strip_modifier_move_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);
  char name[MAX_NAME];
  int direction;
  StripModifierData *smd;

  RNA_string_get(op->ptr, "name", name);
  direction = RNA_enum_get(op->ptr, "direction");

  smd = seq::modifier_find_by_name(strip, name);
  if (!smd) {
    return OPERATOR_CANCELLED;
  }

  if (direction == SEQ_MODIFIER_MOVE_UP) {
    if (smd->prev) {
      BLI_remlink(&strip->modifiers, smd);
      BLI_insertlinkbefore(&strip->modifiers, smd->prev, smd);
    }
  }
  else if (direction == SEQ_MODIFIER_MOVE_DOWN) {
    if (smd->next) {
      BLI_remlink(&strip->modifiers, smd);
      BLI_insertlinkafter(&strip->modifiers, smd->next, smd);
    }
  }

  if (ELEM(strip->type, STRIP_TYPE_SOUND)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS | ID_RECALC_AUDIO);
  }
  else {
    seq::relations_invalidate_cache(scene, strip);
  }

  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

void SEQUENCER_OT_strip_modifier_move(wmOperatorType *ot)
{
  static const EnumPropertyItem direction_items[] = {
      {SEQ_MODIFIER_MOVE_UP, "UP", 0, "Up", "Move modifier up in the stack"},
      {SEQ_MODIFIER_MOVE_DOWN, "DOWN", 0, "Down", "Move modifier down in the stack"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* identifiers */
  ot->name = "Move Strip Modifier";
  ot->idname = "SEQUENCER_OT_strip_modifier_move";
  ot->description = "Move modifier up and down in the stack";

  /* API callbacks. */
  ot->exec = strip_modifier_move_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_string("name")
      .label("Name")
      .description("Name of modifier to remove")
      .maxlength(MAX_NAME)
      .default_value("Name")
      .hidden();
  srna.add_enum("direction")
      .label("Type")
      .items(direction_items)
      .default_value(SEQ_MODIFIER_MOVE_UP)
      .hidden();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Copy to Selected Operator
 * \{ */

enum {
  SEQ_MODIFIER_COPY_REPLACE = 0,
  SEQ_MODIFIER_COPY_APPEND = 1,
};

static wmOperatorStatus strip_modifier_copy_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *active_strip = seq::select_active_get(scene);
  const int type = RNA_enum_get(op->ptr, "type");

  if (!active_strip || !active_strip->modifiers.first_) {
    return OPERATOR_CANCELLED;
  }

  std::string modifier_name = RNA_string_get(op->ptr, "modifier");
  StripModifierData *src_smd = nullptr;
  if (!modifier_name.empty()) {
    src_smd = seq::modifier_find_by_name(active_strip, modifier_name.c_str());
    if (!src_smd) {
      return OPERATOR_CANCELLED;
    }
  }

  int isSound = ELEM(active_strip->type, STRIP_TYPE_SOUND);

  VectorSet<Strip *> selected = selected_strips_from_context(C);
  selected.remove(active_strip);

  for (Strip *strip_iter : selected) {
    int strip_iter_is_sound = ELEM(strip_iter->type, STRIP_TYPE_SOUND);
    /* If original is sound, only copy to "sound" strips
     * If original is not sound, only copy to "not sound" strips
     */
    if (isSound != strip_iter_is_sound) {
      continue;
    }

    if (type == SEQ_MODIFIER_COPY_REPLACE) {
      if (strip_iter->modifiers.first_) {
        StripModifierData *smd_tmp, *smd = strip_iter->modifiers.first();
        while (smd) {
          smd_tmp = smd->next;
          BLI_remlink(&strip_iter->modifiers, smd);
          seq::modifier_free(smd);
          smd = smd_tmp;
        }
        strip_iter->modifiers.clear_no_delete();
      }
    }

    if (src_smd) {
      StripModifierData *smd_new = seq::modifier_copy(*strip_iter, src_smd, 0);
      seq::modifier_persistent_uid_init(*strip_iter, *smd_new);
      seq::modifier_set_active(strip_iter, smd_new);
    }
    else {
      for (StripModifierData &smd : active_strip->modifiers) {
        StripModifierData *smd_new = seq::modifier_copy(*strip_iter, &smd, 0);
        seq::modifier_persistent_uid_init(*strip_iter, *smd_new);
        /* When appending to an existing stack, ensure at most one is active. */
        if ((type == SEQ_MODIFIER_COPY_APPEND) && (smd.flag & STRIP_MODIFIER_FLAG_ACTIVE) != 0) {
          seq::modifier_set_active(strip_iter, smd_new);
        }
      }
    }
  }

  if (ELEM(active_strip->type, STRIP_TYPE_SOUND)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS | ID_RECALC_AUDIO);
  }
  else {
    seq::relations_invalidate_cache(scene, active_strip);
  }

  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

void SEQUENCER_OT_strip_modifier_copy(wmOperatorType *ot)
{
  static const EnumPropertyItem type_items[] = {
      {SEQ_MODIFIER_COPY_REPLACE, "REPLACE", 0, "Replace", "Replace modifiers in destination"},
      {SEQ_MODIFIER_COPY_APPEND,
       "APPEND",
       0,
       "Append",
       "Append active modifiers to selected strips"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* identifiers */
  ot->name = "Copy to Selected Strips";
  ot->idname = "SEQUENCER_OT_strip_modifier_copy";
  ot->description = "Copy modifiers of the active strip to all selected strips";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = strip_modifier_copy_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type")
                 .label("Type")
                 .description(
                     "Whether to replace all modifiers on the selected strips or append to "
                     "their existing modifier stack")
                 .items(type_items)
                 .default_value(SEQ_MODIFIER_COPY_REPLACE);
  srna.add_string("modifier")
      .label("Modifier")
      .description("Name of the modifier to copy. If empty, copy all modifiers")
      .maxlength(MAX_NAME)
      .hidden();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Strip Modifier
 * \{ */

static wmOperatorStatus strip_modifier_duplicate_exec(bContext *C, wmOperator *op)
{
  Scene *sequencer_scene = CTX_data_sequencer_scene(C);
  Strip *active_strip = seq::select_active_get(sequencer_scene);
  if (!active_strip || active_strip->modifiers.is_empty()) {
    return OPERATOR_CANCELLED;
  }

  std::string modifier_name = RNA_string_get(op->ptr, "modifier");
  StripModifierData *smd = [&]() {
    if (modifier_name.empty()) {
      /* Use the active modifier. */
      return seq::modifier_get_active(active_strip);
    }
    return seq::modifier_find_by_name(active_strip, modifier_name.c_str());
  }();

  if (!smd) {
    return OPERATOR_CANCELLED;
  }

  StripModifierData *smd_new = seq::modifier_copy(*active_strip, smd, 0);
  seq::modifier_persistent_uid_init(*active_strip, *smd_new);
  seq::modifier_set_active(active_strip, smd_new);

  seq::relations_invalidate_cache(sequencer_scene, active_strip);

  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, sequencer_scene);

  return OPERATOR_FINISHED;
}

static wmOperatorStatus strip_modifier_duplicate_invoke(bContext *C,
                                                        wmOperator *op,
                                                        const wmEvent *event)
{
  wmOperatorStatus retval;
  if (strip_modifier_invoke_properties_with_hover(C, op, event, &retval)) {
    return strip_modifier_duplicate_exec(C, op);
  }
  return retval;
}

void SEQUENCER_OT_strip_modifier_duplicate(wmOperatorType *ot)
{
  ot->name = "Duplicate Modifier";
  ot->idname = "SEQUENCER_OT_strip_modifier_duplicate";
  ot->description = "Duplicate (active) modifier of the active strip";

  ot->invoke = strip_modifier_duplicate_invoke;
  ot->exec = strip_modifier_duplicate_exec;
  ot->poll = sequencer_strip_editable_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_string("modifier")
                 .label("Modifier")
                 .description(
                     "Name of the modifier to duplicate. If empty duplicate the active modifier")
                 .maxlength(MAX_NAME)
                 .hidden();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Redefine Equalizer Graphs Operator
 * \{ */

static wmOperatorStatus strip_modifier_equalizer_redefine_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);
  StripModifierData *smd;
  char name[MAX_NAME];
  RNA_string_get(op->ptr, "name", name);
  int number = RNA_enum_get(op->ptr, "graphs");

  smd = seq::modifier_find_by_name(strip, name);
  if (!smd) {
    return OPERATOR_CANCELLED;
  }

  seq::sound_equalizermodifier_set_graphs(reinterpret_cast<SoundEqualizerModifierData *>(smd),
                                          number);

  seq::relations_invalidate_cache(scene, strip);
  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

void SEQUENCER_OT_strip_modifier_equalizer_redefine(wmOperatorType *ot)
{

  static const EnumPropertyItem enum_modifier_equalizer_presets_items[] = {
      {1, "SIMPLE", 0, "Unique", "One unique graphical definition"},
      {2, "DOUBLE", 0, "Double", "Graphical definition in 2 sections"},
      {3, "TRIPLE", 0, "Triplet", "Graphical definition in 3 sections"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Redefine Equalizer Graphs";
  ot->idname = "SEQUENCER_OT_strip_modifier_equalizer_redefine";
  ot->description = "Redefine equalizer graphs";

  /* API callbacks. */
  ot->exec = strip_modifier_equalizer_redefine_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  prop = srna.add_enum("graphs")
             .label("Graphs")
             .description("Number of graphs")
             .items(enum_modifier_equalizer_presets_items)
             .default_value(1)
             .translation_context(BLT_I18NCONTEXT_ID_SEQUENCE);
  ot->prop = prop;
  srna.add_string("name")
      .label("Name")
      .description("Name of modifier to redefine")
      .maxlength(MAX_NAME)
      .default_value("Name")
      .hidden();
}

/** \} */

/* ------------------------------------------------------------------- */
/** \name Move to Index Modifier Operator
 * \{ */

static wmOperatorStatus modifier_move_to_index_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);

  char name[MAX_NAME];
  RNA_string_get(op->ptr, "modifier", name);
  const int index = RNA_int_get(op->ptr, "index");

  StripModifierData *smd = seq::modifier_find_by_name(strip, name);
  if (!smd) {
    return OPERATOR_CANCELLED;
  }

  if (!seq::modifier_move_to_index(strip, smd, index)) {
    return OPERATOR_CANCELLED;
  }

  if (ELEM(strip->type, STRIP_TYPE_SOUND)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS | ID_RECALC_AUDIO);
  }
  else {
    seq::relations_invalidate_cache(scene, strip);
  }

  WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

static wmOperatorStatus modifier_move_to_index_invoke(bContext *C,
                                                      wmOperator *op,
                                                      const wmEvent * /*event*/)
{
  BLI_assert(RNA_struct_property_is_set(op->ptr, "modifier"));
  return modifier_move_to_index_exec(C, op);
}

void SEQUENCER_OT_strip_modifier_move_to_index(wmOperatorType *ot)
{
  ot->name = "Move Active Strip Modifier to Index";
  ot->description =
      "Change the strip modifier's index in the stack so it evaluates after the set number of "
      "others";
  ot->idname = "SEQUENCER_OT_strip_modifier_move_to_index";

  ot->invoke = modifier_move_to_index_invoke;
  ot->exec = modifier_move_to_index_exec;
  ot->poll = sequencer_strip_editable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO | OPTYPE_INTERNAL;

  rna::StructBuilder srna = ot->srna;
  srna.add_string("modifier")
      .label("Modifier")
      .description("Name of the modifier to edit")
      .maxlength(MAX_NAME)
      .hidden();
  srna.add_int("index")
      .label("Index")
      .description("The index to move the modifier to")
      .range(0, INT_MAX);
}

/** \} */

/* ------------------------------------------------------------------- */
/** \name Set Active Modifier Operator
 * \{ */

static wmOperatorStatus modifier_set_active_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  Strip *strip = seq::select_active_get(scene);

  char name[MAX_NAME];
  RNA_string_get(op->ptr, "modifier", name);

  StripModifierData *smd = seq::modifier_find_by_name(strip, name);
  /* If there is no modifier set for this operator, clear the active modifier field. */
  seq::modifier_set_active(strip, smd);

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return OPERATOR_FINISHED;
}

static wmOperatorStatus modifier_set_active_invoke(bContext *C,
                                                   wmOperator *op,
                                                   const wmEvent *event)
{
  wmOperatorStatus retval;
  if (strip_modifier_invoke_properties_with_hover(C, op, event, &retval)) {
    return modifier_set_active_exec(C, op);
  }
  return retval;
}

void SEQUENCER_OT_strip_modifier_set_active(wmOperatorType *ot)
{
  ot->name = "Set Active Strip Modifier";
  ot->description = "Activate the strip modifier to use as the context";
  ot->idname = "SEQUENCER_OT_strip_modifier_set_active";

  ot->invoke = modifier_set_active_invoke;
  ot->exec = modifier_set_active_exec;
  ot->poll = sequencer_strip_editable_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO | OPTYPE_INTERNAL;

  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_string("modifier")
                 .label("Modifier")
                 .description("Name of the strip modifier to edit")
                 .maxlength(MAX_NAME)
                 .hidden();
}

/** \} */

}  // namespace blender::ed::vse
