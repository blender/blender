/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_lattice_types.h"
#include "DNA_object_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "BLI_string.hh"

#  include "DNA_curve_types.h"
#  include "DNA_meshdata_types.h"
#  include "DNA_scene_types.h"

#  include "BKE_deform.hh"
#  include "BKE_lattice.hh"
#  include "BKE_main.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  include "ED_lattice.hh"

namespace blender {

static void rna_LatticePoint_co_get(PointerRNA *ptr, float *values)
{
  Lattice *lt = id_cast<Lattice *>(ptr->owner_id);
  BPoint *bp = static_cast<BPoint *>(ptr->data);
  int index = bp - lt->def;
  int u, v, w;

  BKE_lattice_index_to_uvw(lt, index, &u, &v, &w);

  values[0] = lt->fu + u * lt->du;
  values[1] = lt->fv + v * lt->dv;
  values[2] = lt->fw + w * lt->dw;
}

static void rna_LatticePoint_groups_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Lattice *lt = id_cast<Lattice *>(ptr->owner_id);

  if (lt->dvert) {
    BPoint *bp = static_cast<BPoint *>(ptr->data);
    MDeformVert *dvert = lt->dvert + (bp - lt->def);

    rna_iterator_array_begin(iter,
                             ptr,
                             static_cast<void *>(dvert->dw),
                             sizeof(MDeformWeight),
                             dvert->totweight,
                             0,
                             nullptr);
  }
  else {
    rna_iterator_array_begin(iter, ptr, nullptr, 0, 0, 0, nullptr);
  }
}

static void rna_Lattice_points_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);
  int tot = lt->pntsu * lt->pntsv * lt->pntsw;

  if (lt->editlatt && lt->editlatt->latt->def) {
    rna_iterator_array_begin(
        iter, ptr, static_cast<void *>(lt->editlatt->latt->def), sizeof(BPoint), tot, 0, nullptr);
  }
  else if (lt->def) {
    rna_iterator_array_begin(
        iter, ptr, static_cast<void *>(lt->def), sizeof(BPoint), tot, 0, nullptr);
  }
  else {
    rna_iterator_array_begin(iter, ptr, nullptr, 0, 0, 0, nullptr);
  }
}

static void rna_Lattice_update_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

/**
 * Copy settings to edit-lattice, we could split this up differently
 * (one update call per property) but for now that's overkill.
 */
static void rna_Lattice_update_data_editlatt(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  const Lattice *lt = id_cast<Lattice *>(ptr->owner_id);
  if (lt->editlatt) {
    Lattice *lt_em = lt->editlatt->latt;
    BKE_lattice_params_copy(lt_em, lt);
  }

  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Lattice_update_size(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Lattice *lt = id_cast<Lattice *>(ptr->owner_id);
  Object *ob;
  int newu, newv, neww;

  /* We don't modify the actual `pnts`, but go through `opnts` instead. */
  newu = (lt->opntsu > 0) ? lt->opntsu : lt->pntsu;
  newv = (lt->opntsv > 0) ? lt->opntsv : lt->pntsv;
  neww = (lt->opntsw > 0) ? lt->opntsw : lt->pntsw;

  /* #BKE_lattice_resize needs an object, any object will have the same result */
  for (ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    if (ob->data == id_cast<const ID *>(lt)) {
      BKE_lattice_resize(lt, newu, newv, neww, ob);
      if (lt->editlatt) {
        BKE_lattice_resize(lt->editlatt->latt, newu, newv, neww, ob);
      }
      break;
    }
  }

  /* otherwise without, means old points are not repositioned */
  if (!ob) {
    BKE_lattice_resize(lt, newu, newv, neww, nullptr);
    if (lt->editlatt) {
      BKE_lattice_resize(lt->editlatt->latt, newu, newv, neww, nullptr);
    }
  }

  lt->opntsu = lt->opntsv = lt->opntsw = 0;

  rna_Lattice_update_data(bmain, scene, ptr);
}

static void rna_Lattice_use_outside_set(PointerRNA *ptr, bool value)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);

  if (value) {
    lt->flag |= LT_OUTSIDE;
  }
  else {
    lt->flag &= ~LT_OUTSIDE;
  }

  outside_lattice(lt);

  if (lt->editlatt) {
    if (value) {
      lt->editlatt->latt->flag |= LT_OUTSIDE;
    }
    else {
      lt->editlatt->latt->flag &= ~LT_OUTSIDE;
    }

    outside_lattice(lt->editlatt->latt);
  }
}

static int rna_Lattice_size_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);

  return (lt->key == nullptr) ? int(PROP_EDITABLE) : 0;
}

static int rna_Lattice_points_u_get(PointerRNA *ptr)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);
  return (lt->opntsu > 0) ? lt->opntsu : lt->pntsu;
}

static void rna_Lattice_points_u_set(PointerRNA *ptr, int value)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);

  lt->opntsu = std::clamp(value, 1, 64);
}

static int rna_Lattice_points_v_get(PointerRNA *ptr)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);
  return (lt->opntsv > 0) ? lt->opntsv : lt->pntsv;
}

static void rna_Lattice_points_v_set(PointerRNA *ptr, int value)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);

  lt->opntsv = std::clamp(value, 1, 64);
}

static int rna_Lattice_points_w_get(PointerRNA *ptr)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);
  return (lt->opntsw > 0) ? lt->opntsw : lt->pntsw;
}

static void rna_Lattice_points_w_set(PointerRNA *ptr, int value)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);

  lt->opntsw = std::clamp(value, 1, 64);
}

static void rna_Lattice_vg_name_set(PointerRNA *ptr, const char *value)
{
  Lattice *lt = static_cast<Lattice *>(ptr->data);
  STRNCPY(lt->vgroup, value);

  if (lt->editlatt) {
    STRNCPY(lt->editlatt->latt->vgroup, value);
  }
}

/* annoying, but is a consequence of RNA structures... */
static std::optional<std::string> rna_LatticePoint_path(const PointerRNA *ptr)
{
  const Lattice *lt = id_cast<Lattice *>(ptr->owner_id);
  const void *point = ptr->data;
  const BPoint *points = nullptr;

  if (lt->editlatt && lt->editlatt->latt->def) {
    points = lt->editlatt->latt->def;
  }
  else {
    points = lt->def;
  }

  if (points && point) {
    int tot = lt->pntsu * lt->pntsv * lt->pntsw;

    /* only return index if in range */
    if ((point >= (void *)points) && (point < (void *)(points + tot))) {
      int pt_index = int((BPoint *)point - points);

      return fmt::format("points[{}]", pt_index);
    }
  }

  return "";
}

static bool rna_Lattice_is_editmode_get(PointerRNA *ptr)
{
  Lattice *lt = id_cast<Lattice *>(ptr->owner_id);
  return (lt->editlatt != nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_latticepoint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LatticePoint");
  srna.sdna("BPoint")
      .label("LatticePoint")
      .description("Point in the lattice grid")
      .path_func("rna_LatticePoint_path");

  srna.add_bool("select")
      .sdna("f1", SELECT)
      .label("Point selected")
      .description("Selection status");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .editable(false)
      .funcs("rna_LatticePoint_co_get")
      .label("Location")
      .description(
          "Original undeformed location used to calculate the strength of the deform effect "
          "(edit/animate the Deformed Location instead)");

  srna.add_float_array("co_deform", 3, PROP_TRANSLATION)
      .sdna("vec")
      .label("Deformed Location")
      .update("rna_Lattice_update_data");

  srna.add_float("weight_softbody")
      .sdna("weight")
      .range(0.01f, 100.0f)
      .label("Weight")
      .description("Softbody goal weight")
      .update("rna_Lattice_update_data");

  srna.add_collection("groups")
      .funcs("rna_LatticePoint_groups_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .struct_type("VertexGroupElement")
      .label("Groups")
      .description("Weights for the vertex groups this point is member of");
}

static void rna_def_lattice(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Lattice", "ID");
  srna.label("Lattice")
      .description("Lattice data-block defining a grid for deforming other objects")
      .icon(ICON_LATTICE_DATA);

  srna.add_int("points_u")
      .sdna("pntsu")
      .funcs("rna_Lattice_points_u_get", "rna_Lattice_points_u_set")
      .range(1, 64)
      .animatable(false)
      .label("U")
      .description("Points in U direction (cannot be changed when there are shape keys)")
      .update("rna_Lattice_update_size")
      .editable_func("rna_Lattice_size_editable");

  srna.add_int("points_v")
      .sdna("pntsv")
      .funcs("rna_Lattice_points_v_get", "rna_Lattice_points_v_set")
      .range(1, 64)
      .animatable(false)
      .label("V")
      .description("Points in V direction (cannot be changed when there are shape keys)")
      .update("rna_Lattice_update_size")
      .editable_func("rna_Lattice_size_editable");

  srna.add_int("points_w")
      .sdna("pntsw")
      .funcs("rna_Lattice_points_w_get", "rna_Lattice_points_w_set")
      .range(1, 64)
      .animatable(false)
      .label("W")
      .description("Points in W direction (cannot be changed when there are shape keys)")
      .update("rna_Lattice_update_size")
      .editable_func("rna_Lattice_size_editable");

  srna.add_enum("interpolation_type_u")
      .sdna("typeu")
      .items(rna_enum_keyblock_type_items)
      .label("Interpolation Type U")
      .update("rna_Lattice_update_data_editlatt");

  srna.add_enum("interpolation_type_v")
      .sdna("typev")
      .items(rna_enum_keyblock_type_items)
      .label("Interpolation Type V")
      .update("rna_Lattice_update_data_editlatt");

  srna.add_enum("interpolation_type_w")
      .sdna("typew")
      .items(rna_enum_keyblock_type_items)
      .label("Interpolation Type W")
      .update("rna_Lattice_update_data_editlatt");

  srna.add_bool("use_outside")
      .sdna("flag", LT_OUTSIDE)
      .funcs(nullptr, "rna_Lattice_use_outside_set")
      .label("Outside")
      .description("Only display and take into account the outer vertices")
      .update("rna_Lattice_update_data_editlatt");

  srna.add_string("vertex_group")
      .sdna("vgroup")
      .label("Vertex Group")
      .description("Vertex group to apply the influence of the lattice")
      .funcs(nullptr, nullptr, "rna_Lattice_vg_name_set")
      .update("rna_Lattice_update_data_editlatt");

  srna.add_pointer("shape_keys")
      .sdna("key")
      .overridable_library()
      .no_ownership(false)
      .label("Shape Keys");

  srna.add_collection("points")
      .struct_type("LatticePoint")
      .funcs("rna_Lattice_points_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .label("Points")
      .description("Points of the lattice");

  srna.add_bool("is_editmode")
      .funcs("rna_Lattice_is_editmode_get")
      .editable(false)
      .label("Is Editmode")
      .description("True when used in editmode");

  /* pointers */
  rna_def_animdata_common(srna);

  RNA_api_lattice(srna);
}

void RNA_def_lattice(BlenderRNA *brna)
{
  rna_def_lattice(brna);
  rna_def_latticepoint(brna);
}

}  // namespace blender

#endif
