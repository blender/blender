/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_meta_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "MEM_guardedalloc.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_rotation_c.hh"
#  include "BLI_math_vector_c.hh"

#  include "DNA_object_types.h"
#  include "DNA_scene_types.h"

#  include "BKE_main.hh"
#  include "BKE_mball.hh"
#  include "BKE_scene.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static int rna_Meta_texspace_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  MetaBall *mb = static_cast<MetaBall *>(ptr->data);
  return (mb->texspace_flag & MB_TEXSPACE_FLAG_AUTO) ? 0 : int(PROP_EDITABLE);
}

static void rna_Meta_texspace_location_get(PointerRNA *ptr, float *values)
{
  MetaBall *mb = static_cast<MetaBall *>(ptr->data);

  /* tex_space_mball() needs object.. ugh */

  copy_v3_v3(values, mb->texspace_location);
}

static void rna_Meta_texspace_location_set(PointerRNA *ptr, const float *values)
{
  MetaBall *mb = static_cast<MetaBall *>(ptr->data);

  copy_v3_v3(mb->texspace_location, values);
}

static void rna_Meta_texspace_size_get(PointerRNA *ptr, float *values)
{
  MetaBall *mb = static_cast<MetaBall *>(ptr->data);

  /* tex_space_mball() needs object.. ugh */

  copy_v3_v3(values, mb->texspace_size);
}

static void rna_Meta_texspace_size_set(PointerRNA *ptr, const float *values)
{
  MetaBall *mb = static_cast<MetaBall *>(ptr->data);

  copy_v3_v3(mb->texspace_size, values);
}

static void rna_MetaBall_redraw_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_MetaBall_update_data(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  MetaBall *mb = id_cast<MetaBall *>(ptr->owner_id);

  /* NOTE: The check on the number of users allows to avoid many repetitive (slow) updates in some
   * cases, like e.g. importers. Calling `BKE_mball_properties_copy` on an obdata with no users
   * would be meaningless anyway, as by definition it would not be used by any object, so not part
   * of any meta-ball group. */
  if (mb->id.us > 0) {
    BKE_mball_properties_copy(bmain, mb);

    DEG_id_tag_update(&mb->id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, mb);
  }
}

static void rna_MetaBall_update_rotation(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  MetaElem *ml = static_cast<MetaElem *>(ptr->data);
  normalize_qt(ml->quat);
  rna_MetaBall_update_data(bmain, scene, ptr);
}

static MetaElem *rna_MetaBall_elements_new(MetaBall *mb, int type)
{
  MetaElem *ml = BKE_mball_element_add(mb, type);

  /* cheating way for importers to avoid slow updates */
  if (mb->id.us > 0) {
    DEG_id_tag_update(&mb->id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, &mb->id);
  }

  return ml;
}

static void rna_MetaBall_elements_remove(MetaBall *mb, ReportList *reports, PointerRNA *ml_ptr)
{
  MetaElem *ml = static_cast<MetaElem *>(ml_ptr->data);

  if (BLI_remlink_safe(&mb->elems, ml) == false) {
    BKE_reportf(
        reports, RPT_ERROR, "Metaball '%s' does not contain spline given", mb->id.name + 2);
    return;
  }

  MEM_delete(ml);
  ml_ptr->invalidate();

  /* cheating way for importers to avoid slow updates */
  if (mb->id.us > 0) {
    DEG_id_tag_update(&mb->id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, &mb->id);
  }
}

static void rna_MetaBall_elements_clear(MetaBall *mb)
{
  mb->elems.free_no_destruct();

  /* cheating way for importers to avoid slow updates */
  if (mb->id.us > 0) {
    DEG_id_tag_update(&mb->id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, &mb->id);
  }
}

static bool rna_Meta_is_editmode_get(PointerRNA *ptr)
{
  MetaBall *mb = id_cast<MetaBall *>(ptr->owner_id);
  return (mb->editelems != nullptr);
}

static std::optional<std::string> rna_MetaElement_path(const PointerRNA *ptr)
{
  const MetaBall *mb = id_cast<MetaBall *>(ptr->owner_id);
  const MetaElem *ml = static_cast<MetaElem *>(ptr->data);
  int index = -1;

  if (mb->editelems) {
    index = BLI_findindex(mb->editelems, ml);
  }
  if (index == -1) {
    index = BLI_findindex(&mb->elems, ml);
  }
  if (index == -1) {
    return std::nullopt;
  }

  return fmt::format("elements[{}]", index);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_metaelement(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MetaElement");
  srna.sdna("MetaElem")
      .label("Metaball Element")
      .description("Blobby element in a metaball data-block")
      .path_func("rna_MetaElement_path")
      .icon(ICON_OUTLINER_DATA_META);

  /* enums */
  srna.add_enum("type")
      .items(rna_enum_metaelem_type_items)
      .label("Type")
      .description("Metaball type")
      .update("rna_MetaBall_update_data");

  /* number values */
  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .sdna("x")
      .label("Location")
      .update("rna_MetaBall_update_data");

  srna.add_float_array("rotation", 4, PROP_QUATERNION)
      .sdna("quat")
      .label("Rotation")
      .description("Normalized quaternion rotation")
      .update("rna_MetaBall_update_rotation");

  srna.add_float("radius", PropertySubType(PROP_UNSIGNED | PROP_UNIT_LENGTH))
      .sdna("rad")
      .label("Radius")
      .range(0.0f, FLT_MAX)
      .update("rna_MetaBall_update_data");

  srna.add_float("size_x", PROP_DISTANCE)
      .sdna("expx")
      .proportional()
      .range(0.0f, 20.0f)
      .label("Size X")
      .description("Size of element, use of components depends on element type")
      .update("rna_MetaBall_update_data");

  srna.add_float("size_y", PROP_DISTANCE)
      .sdna("expy")
      .proportional()
      .range(0.0f, 20.0f)
      .label("Size Y")
      .description("Size of element, use of components depends on element type")
      .update("rna_MetaBall_update_data");

  srna.add_float("size_z", PROP_DISTANCE)
      .sdna("expz")
      .proportional()
      .range(0.0f, 20.0f)
      .label("Size Z")
      .description("Size of element, use of components depends on element type")
      .update("rna_MetaBall_update_data");

  srna.add_float("stiffness")
      .sdna("s")
      .range(0.0f, 10.0f)
      .label("Stiffness")
      .description("Stiffness defines how much of the element to fill")
      .translation_context(BLT_I18NCONTEXT_ID_METABALL)
      .update("rna_MetaBall_update_data");

  /* flags */
  srna.add_bool("use_negative")
      .sdna("flag", MB_NEGATIVE)
      .label("Negative")
      .description("Set metaball as negative one")
      .update("rna_MetaBall_update_data");

  srna.add_bool("use_scale_stiffness")
      .sdna_negative("flag", MB_SCALE_RAD)
      .label("Scale Stiffness")
      .description("Scale stiffness instead of radius")
      .update("rna_MetaBall_redraw_data");

  srna.add_bool("select")
      .sdna("flag", 1) /* SELECT */
      .label("Select")
      .description("Select element")
      .update("rna_MetaBall_redraw_data");

  srna.add_bool("hide")
      .sdna("flag", MB_HIDE)
      .label("Hide")
      .description("Hide element")
      .update("rna_MetaBall_update_data");
}

/* mball.elements */
static void rna_def_metaball_elements(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("MetaBallElements");
  rna::StructBuilder srna = rna::add_struct(brna, "MetaBallElements");
  srna.sdna("MetaBall").label("Metaball Elements").description("Collection of metaball elements");

  rna::FunctionBuilder func = srna.add_function("new", "rna_MetaBall_elements_new");
  func.description("Add a new element to the metaball");
  func.add_enum("type")
      .label("")
      .description("Type for the new metaball element")
      .items(rna_enum_metaelem_type_items)
      .default_value(MB_BALL);
  func.add_pointer("element")
      .struct_type("MetaElement")
      .label("")
      .description("The newly created metaball element")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_MetaBall_elements_remove");
  func.description("Remove an element from the metaball").use_reports();
  func.add_pointer("element")
      .struct_type("MetaElement")
      .label("")
      .description("The element to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_MetaBall_elements_clear");
  func.description("Remove all elements from the metaball");

  srna.add_pointer("active")
      .sdna("lastelem")
      .label("Active Element")
      .description("Last selected element");
}

static void rna_def_metaball(BlenderRNA *brna)
{
  PropertyRNA *prop;
  static const EnumPropertyItem prop_update_items[] = {
      {MB_UPDATE_ALWAYS, "UPDATE_ALWAYS", 0, "Always", "While editing, update metaball always"},
      {MB_UPDATE_HALFRES,
       "HALFRES",
       0,
       "Half",
       "While editing, update metaball in half resolution"},
      {MB_UPDATE_FAST, "FAST", 0, "Fast", "While editing, update metaball without polygonization"},
      {MB_UPDATE_NEVER, "NEVER", 0, "Never", "While editing, don't update metaball at all"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MetaBall", "ID");
  srna.label("MetaBall")
      .description("Metaball data-block to define blobby surfaces")
      .icon(ICON_META_DATA);

  prop = srna.add_collection("elements")
             .sdna("elems")
             .struct_type("MetaElement")
             .label("Elements")
             .description("Metaball elements");
  rna_def_metaball_elements(brna, prop);

  /* enums */
  srna.add_enum("update_method")
      .sdna("flag")
      .items(prop_update_items)
      .label("Update")
      .description("Metaball edit update behavior")
      .update("rna_MetaBall_update_data");

  /* number values */
  srna.add_float("resolution", PROP_DISTANCE)
      .sdna("wiresize")
      .range(0.005f, 10000.0f)
      .soft_range(0.05f, 1000.0f)
      .step(2.5f)
      .label("Viewport Size")
      .description("Polygonization resolution in the 3D viewport")
      .update("rna_MetaBall_update_data");

  srna.add_float("render_resolution", PROP_DISTANCE)
      .sdna("rendersize")
      .range(0.005f, 10000.0f)
      .soft_range(0.025f, 1000.0f)
      .step(2.5f)
      .label("Render Size")
      .description("Polygonization resolution in rendering")
      .update("rna_MetaBall_update_data");

  srna.add_float("threshold")
      .sdna("thresh")
      .range(0.0f, 5.0f)
      .label("Threshold")
      .description("Influence of metaball elements")
      .update("rna_MetaBall_update_data");

  /* texture space */
  srna.add_bool("use_auto_texspace")
      .sdna("texspace_flag", MB_TEXSPACE_FLAG_AUTO)
      .label("Auto Texture Space")
      .description("Adjust active object's texture space automatically when transforming object");

  srna.add_float_array("texspace_location", 3, PROP_TRANSLATION)
      .label("Texture Space Location")
      .description("Texture space location")
      .editable_func("rna_Meta_texspace_editable")
      .funcs("rna_Meta_texspace_location_get", "rna_Meta_texspace_location_set")
      .update("rna_MetaBall_update_data");

  srna.add_float_array("texspace_size", 3, PROP_XYZ)
      .proportional()
      .label("Texture Space Size")
      .description("Texture space size")
      .editable_func("rna_Meta_texspace_editable")
      .funcs("rna_Meta_texspace_size_get", "rna_Meta_texspace_size_set")
      .update("rna_MetaBall_update_data");

  /* not supported yet */
#  if 0
  srna.add_float("texspace_rot", PROP_EULER)
      .sdna("rot")
      .label("Texture Space Rotation")
      .description("Texture space rotation")
      .editable_func("rna_Meta_texspace_editable")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_MetaBall_update_data");
#  endif

  /* materials */
  srna.add_collection("materials")
      .sdna("mat", "totcol")
      .struct_type("Material")
      .label("Materials")
      .srna("IDMaterials") /* see rna_ID.cc */
      .funcs(nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             "rna_IDMaterials_assign_int");

  srna.add_bool("is_editmode")
      .funcs("rna_Meta_is_editmode_get")
      .editable(false)
      .label("Is Editmode")
      .description("True when used in editmode");

  /* anim */
  rna_def_animdata_common(srna);

  RNA_api_meta(srna);
}

void RNA_def_meta(BlenderRNA *brna)
{
  rna_def_metaelement(brna);
  rna_def_metaball(brna);
}

}  // namespace blender

#endif
