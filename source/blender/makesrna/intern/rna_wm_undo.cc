/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLI_listbase.hh"
#include "BLI_utildefines.hh"

#include "BKE_undo_system.hh"
#include "DNA_windowmanager_types.h"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"

#include "rna_internal.hh"

namespace blender {

#ifdef RNA_RUNTIME

static int rna_UndoStack_steps_length(PointerRNA *ptr)
{
  UndoStack *ustack = static_cast<UndoStack *>(ptr->data);
  return BLI_listbase_count(&ustack->steps);
}

static PointerRNA rna_UndoStack_steps_get(CollectionPropertyIterator *iter)
{
  UndoStep *us = static_cast<UndoStep *>(rna_iterator_listbase_get(iter));
  return RNA_pointer_create_with_parent(iter->parent, RNA_UndoStep, us);
}

static void rna_UndoStack_steps_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  UndoStack *ustack = static_cast<UndoStack *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &ustack->steps, nullptr);
}

static int rna_UndoStack_active_index_get(PointerRNA *ptr)
{
  UndoStack *ustack = static_cast<UndoStack *>(ptr->data);
  return BLI_findindex(&ustack->steps, ustack->step_active);
}

static PointerRNA rna_UndoStack_active_get(PointerRNA *ptr)
{
  UndoStack *ustack = static_cast<UndoStack *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_UndoStep, ustack->step_active);
}

static void rna_UndoStep_name_get(PointerRNA *ptr, char *value)
{
  UndoStep *us = static_cast<UndoStep *>(ptr->data);
  BLI_strncpy(value, us->name, sizeof(us->name));
}

static int rna_UndoStep_name_length(PointerRNA *ptr)
{
  UndoStep *us = static_cast<UndoStep *>(ptr->data);
  return strlen(us->name);
}

static int rna_UndoStep_type_get(PointerRNA *ptr)
{
  const UndoStep *us = static_cast<const UndoStep *>(ptr->data);
  if (!us->type) {
    return 0;
  }
  int index = 0, type_index = 0;
  BKE_undosys_type_foreach([&](const UndoType *ut) {
    if (ut == us->type) {
      type_index = index;
      return false;
    }
    index++;
    return true;
  });
  return type_index;
}

static const EnumPropertyItem *rna_UndoStep_type_itemf(bContext * /*C*/,
                                                       PointerRNA * /*ptr*/,
                                                       PropertyRNA * /*prop*/,
                                                       bool *r_free)
{
  EnumPropertyItem *item = nullptr;
  int totitem = 0, index = 0;

  BKE_undosys_type_foreach([&](const UndoType *ut) {
    EnumPropertyItem tmp = {0, "", 0, "", ""};
    tmp.value = index++;
    tmp.identifier = ut->identifier;
    tmp.name = ut->identifier;
    RNA_enum_item_add(&item, &totitem, &tmp);
    return true;
  });

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;
  return item;
}

static bool rna_UndoStep_is_substep_get(PointerRNA *ptr)
{
  UndoStep *us = static_cast<UndoStep *>(ptr->data);
  return us->skip;
}

#else /* !RNA_RUNTIME */

void RNA_def_undo(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UndoStep");
  srna.label("Undo Step")
      .description("A single step in the undo history")
      .no_datablock_idproperties();

  srna.add_string("name")
      .editable(false)
      .funcs("rna_UndoStep_name_get", "rna_UndoStep_name_length")
      .label("Name")
      .description("Label of the undo step");

  srna.add_enum("type")
      .editable(false)
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs("rna_UndoStep_type_get", nullptr, "rna_UndoStep_type_itemf")
      .label("Type")
      .description("Type of the undo step");

  srna.add_bool("is_substep")
      .editable(false)
      .funcs("rna_UndoStep_is_substep_get")
      .label("Is Substep")
      .description(
          "If true, this is a sub-step and should not be shown to the user "
          "for undo/redo selection as it is not accessible on its own");

  srna = rna::add_struct(brna, "UndoStack");
  srna.label("Undo Stack").description("Read-only access to the undo stack");

  srna.add_collection("steps")
      .struct_type("UndoStep")
      .label("Steps")
      .description("List of undo steps")
      .funcs("rna_UndoStack_steps_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_UndoStack_steps_get",
             "rna_UndoStack_steps_length");

  srna.add_int("active_index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_UndoStack_active_index_get")
      .label("Active Index")
      .description("Index of currently active undo step");

  srna.add_pointer("active")
      .editable(false)
      .struct_type("UndoStep")
      .funcs("rna_UndoStack_active_get")
      .label("Active")
      .description("Currently active undo step");
}

#endif /* RNA_RUNTIME */

}  // namespace blender
