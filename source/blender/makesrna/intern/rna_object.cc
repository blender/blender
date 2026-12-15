/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>

#include "DNA_action_types.h"
#include "DNA_layer_types.h"
#include "DNA_lightprobe_types.h"
#include "DNA_meta_types.h"
#include "DNA_object_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "BKE_paint.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "ED_object_vgroup.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "ANIM_action.hh"
#include "ANIM_action_iterators.hh"

namespace blender {

static const EnumPropertyItem rna_enum_object_mode_items_data[] = {
    {OB_MODE_OBJECT, "OBJECT", ICON_OBJECT_DATAMODE, "Object Mode", ""},
    {OB_MODE_EDIT, "EDIT", ICON_EDITMODE_HLT, "Edit Mode", ""},
    {OB_MODE_POSE, "POSE", ICON_POSE_HLT, "Pose Mode", ""},
    {OB_MODE_SCULPT, "SCULPT", ICON_SCULPTMODE_HLT, "Sculpt Mode", ""},
    {OB_MODE_VERTEX_PAINT, "VERTEX_PAINT", ICON_VPAINT_HLT, "Vertex Paint", ""},
    {OB_MODE_WEIGHT_PAINT, "WEIGHT_PAINT", ICON_WPAINT_HLT, "Weight Paint", ""},
    {OB_MODE_TEXTURE_PAINT, "TEXTURE_PAINT", ICON_TPAINT_HLT, "Texture Paint", ""},
    {OB_MODE_PARTICLE_EDIT, "PARTICLE_EDIT", ICON_PARTICLEMODE, "Particle Edit", ""},
    {OB_MODE_EDIT_GPENCIL_LEGACY,
     "EDIT_GPENCIL",
     ICON_EDITMODE_HLT,
     "Edit Mode",
     "Edit Grease Pencil Strokes"},
    {OB_MODE_SCULPT_GREASE_PENCIL,
     "SCULPT_GREASE_PENCIL",
     ICON_SCULPTMODE_HLT,
     "Sculpt Mode",
     "Sculpt Grease Pencil Strokes"},
    {OB_MODE_PAINT_GREASE_PENCIL,
     "PAINT_GREASE_PENCIL",
     ICON_GREASEPENCIL,
     "Draw Mode",
     "Paint Grease Pencil Strokes"},
    {OB_MODE_WEIGHT_GREASE_PENCIL,
     "WEIGHT_GREASE_PENCIL",
     ICON_WPAINT_HLT,
     "Weight Paint",
     "Grease Pencil Weight Paint Strokes"},
    {OB_MODE_VERTEX_GREASE_PENCIL,
     "VERTEX_GREASE_PENCIL",
     ICON_VPAINT_HLT,
     "Vertex Paint",
     "Grease Pencil Vertex Paint Strokes"},
    {OB_MODE_SCULPT_CURVES, "SCULPT_CURVES", ICON_SCULPTMODE_HLT, "Sculpt Mode", ""},
};

const Span<EnumPropertyItem> rna_enum_object_mode_items = rna_enum_object_mode_items_data;

static const EnumPropertyItem rna_enum_workspace_object_mode_items_data[] = {
    {OB_MODE_OBJECT, "OBJECT", ICON_OBJECT_DATAMODE, "Object Mode", ""},
    {OB_MODE_EDIT, "EDIT", ICON_EDITMODE_HLT, "Edit Mode", ""},
    {OB_MODE_POSE, "POSE", ICON_POSE_HLT, "Pose Mode", ""},
    {OB_MODE_SCULPT, "SCULPT", ICON_SCULPTMODE_HLT, "Sculpt Mode", ""},
    {OB_MODE_VERTEX_PAINT, "VERTEX_PAINT", ICON_VPAINT_HLT, "Vertex Paint", ""},
    {OB_MODE_WEIGHT_PAINT, "WEIGHT_PAINT", ICON_WPAINT_HLT, "Weight Paint", ""},
    {OB_MODE_TEXTURE_PAINT, "TEXTURE_PAINT", ICON_TPAINT_HLT, "Texture Paint", ""},
    {OB_MODE_PARTICLE_EDIT, "PARTICLE_EDIT", ICON_PARTICLEMODE, "Particle Edit", ""},
    {OB_MODE_EDIT_GPENCIL_LEGACY,
     "EDIT_GPENCIL",
     ICON_EDITMODE_HLT,
     "Grease Pencil Edit Mode",
     "Edit Grease Pencil Strokes"},
    {OB_MODE_SCULPT_GREASE_PENCIL,
     "SCULPT_GREASE_PENCIL",
     ICON_SCULPTMODE_HLT,
     "Grease Pencil Sculpt Mode",
     "Sculpt Grease Pencil Strokes"},
    {OB_MODE_PAINT_GREASE_PENCIL,
     "PAINT_GREASE_PENCIL",
     ICON_GREASEPENCIL,
     "Grease Pencil Draw",
     "Paint Grease Pencil Strokes"},
    {OB_MODE_VERTEX_GREASE_PENCIL,
     "VERTEX_GREASE_PENCIL",
     ICON_VPAINT_HLT,
     "Grease Pencil Vertex Paint",
     "Grease Pencil Vertex Paint Strokes"},
    {OB_MODE_WEIGHT_GREASE_PENCIL,
     "WEIGHT_GREASE_PENCIL",
     ICON_WPAINT_HLT,
     "Grease Pencil Weight Paint",
     "Grease Pencil Weight Paint Strokes"},
};

const Span<EnumPropertyItem> rna_enum_workspace_object_mode_items =
    rna_enum_workspace_object_mode_items_data;

static const EnumPropertyItem rna_enum_object_empty_drawtype_items_data[] = {
    {OB_PLAINAXES, "PLAIN_AXES", ICON_EMPTY_AXIS, "Plain Axes", ""},
    {OB_ARROWS, "ARROWS", ICON_EMPTY_ARROWS, "Arrows", ""},
    {OB_SINGLE_ARROW, "SINGLE_ARROW", ICON_EMPTY_SINGLE_ARROW, "Single Arrow", ""},
    {OB_CIRCLE, "CIRCLE", ICON_MESH_CIRCLE, "Circle", ""},
    {OB_CUBE, "CUBE", ICON_CUBE, "Cube", ""},
    {OB_EMPTY_SPHERE, "SPHERE", ICON_SPHERE, "Sphere", ""},
    {OB_EMPTY_CONE, "CONE", ICON_CONE, "Cone", ""},
    {OB_EMPTY_IMAGE, "IMAGE", ICON_FILE_IMAGE, "Image", ""},
};

const Span<EnumPropertyItem> rna_enum_object_empty_drawtype_items =
    rna_enum_object_empty_drawtype_items_data;

static const EnumPropertyItem rna_enum_object_empty_image_depth_items[] = {
    {OB_EMPTY_IMAGE_DEPTH_DEFAULT, "DEFAULT", 0, "Default", ""},
    {OB_EMPTY_IMAGE_DEPTH_FRONT, "FRONT", 0, "Front", ""},
    {OB_EMPTY_IMAGE_DEPTH_BACK, "BACK", 0, "Back", ""},
};

static const EnumPropertyItem rna_enum_object_gpencil_type_items_data[] = {
    {GP_EMPTY, "EMPTY", ICON_EMPTY_AXIS, "Blank", "Create an empty Grease Pencil object"},
    {GP_STROKE, "STROKE", ICON_STROKE, "Stroke", "Create a simple stroke with basic colors"},
    {GP_MONKEY, "MONKEY", ICON_MONKEY, "Monkey", "Construct a Suzanne Grease Pencil object"},
    RNA_ENUM_ITEM_SEPR,
    {GREASE_PENCIL_LINEART_SCENE,
     "LINEART_SCENE",
     ICON_SCENE_DATA,
     "Scene Line Art",
     "Quickly set up Line Art for the entire scene"},
    {GREASE_PENCIL_LINEART_COLLECTION,
     "LINEART_COLLECTION",
     ICON_OUTLINER_COLLECTION,
     "Collection Line Art",
     "Quickly set up Line Art for the active collection"},
    {GREASE_PENCIL_LINEART_OBJECT,
     "LINEART_OBJECT",
     ICON_OBJECT_DATA,
     "Object Line Art",
     "Quickly set up Line Art for the active object"}};

const Span<EnumPropertyItem> rna_enum_object_gpencil_type_items =
    rna_enum_object_gpencil_type_items_data;

static const EnumPropertyItem parent_type_items[] = {
    {PAROBJECT, "OBJECT", 0, "Object", "The object is parented to an object"},
    {PARSKEL, "ARMATURE", 0, "Armature", ""},
    /* PARSKEL reuse will give issues. */
    {PARSKEL, "LATTICE", 0, "Lattice", "The object is parented to a lattice"},
    {PARVERT1, "VERTEX", 0, "Vertex", "The object is parented to a vertex"},
    {PARVERT3, "VERTEX_3", 0, "3 Vertices", ""},
    {PARBONE, "BONE", 0, "Bone", "The object is parented to a bone"},
};

#define INSTANCE_ITEMS_SHARED \
  {0, "NONE", 0, "None", ""}, \
      {OB_DUPLIVERTS, "VERTS", 0, "Vertices", "Instantiate child objects on all vertices"}, \
      {OB_DUPLIFACES, "FACES", 0, "Faces", "Instantiate child objects on all faces"}

#define INSTANCE_ITEM_COLLECTION \
  {OB_DUPLICOLLECTION, "COLLECTION", 0, "Collection", "Enable collection instancing"}
static const EnumPropertyItem instance_items[] = {
    INSTANCE_ITEMS_SHARED,
    INSTANCE_ITEM_COLLECTION,
};
#ifdef RNA_RUNTIME
static const EnumPropertyItem instance_items_nogroup[] = {
    INSTANCE_ITEMS_SHARED,
};

static const EnumPropertyItem instance_items_empty[] = {
    {0, "NONE", 0, "None", ""},
    INSTANCE_ITEM_COLLECTION,
};

static const EnumPropertyItem instance_items_font[] = {
    {0, "NONE", 0, "None", ""},
    {OB_DUPLIVERTS, "VERTS", 0, "Vertices", "Use Object Font on characters"},
};
#endif
#undef INSTANCE_ITEMS_SHARED
#undef INSTANCE_ITEM_COLLECTION

static const EnumPropertyItem rna_enum_metaelem_type_items_data[] = {
    {MB_BALL, "BALL", ICON_META_BALL, "Ball", ""},
    {MB_TUBE, "CAPSULE", ICON_META_CAPSULE, "Capsule", ""},
    {MB_PLANE, "PLANE", ICON_META_PLANE, "Plane", ""},
    /* NOTE: typo at original definition! */
    {MB_ELLIPSOID, "ELLIPSOID", ICON_META_ELLIPSOID, "Ellipsoid", ""},
    {MB_CUBE, "CUBE", ICON_META_CUBE, "Cube", ""},
};

const Span<EnumPropertyItem> rna_enum_metaelem_type_items = rna_enum_metaelem_type_items_data;

static const EnumPropertyItem rna_enum_lightprobes_type_items_data[] = {
    {LIGHTPROBE_TYPE_SPHERE, "SPHERE", ICON_LIGHTPROBE_SPHERE, "Sphere", ""},
    {LIGHTPROBE_TYPE_PLANE, "PLANE", ICON_LIGHTPROBE_PLANE, "Plane", ""},
    {LIGHTPROBE_TYPE_VOLUME, "VOLUME", ICON_LIGHTPROBE_VOLUME, "Volume", ""},
};

const Span<EnumPropertyItem> rna_enum_lightprobes_type_items =
    rna_enum_lightprobes_type_items_data;

/* used for 2 enums */
#define OBTYPE_CU_CURVE {OB_CURVES_LEGACY, "CURVE", ICON_OUTLINER_OB_CURVE, "Curve", ""}
#define OBTYPE_CU_SURF {OB_SURF, "SURFACE", ICON_OUTLINER_OB_SURFACE, "Surface", ""}
#define OBTYPE_CU_FONT {OB_FONT, "FONT", ICON_OUTLINER_OB_FONT, "Text", ""}

static const EnumPropertyItem rna_enum_object_type_items_data[] = {
    {OB_MESH, "MESH", ICON_OUTLINER_OB_MESH, "Mesh", ""},
    OBTYPE_CU_CURVE,
    OBTYPE_CU_SURF,
    {OB_MBALL, "META", ICON_OUTLINER_OB_META, "Metaball", ""},
    OBTYPE_CU_FONT,
    {OB_CURVES, "CURVES", ICON_OUTLINER_OB_CURVES, "Hair Curves", ""},
    {OB_POINTCLOUD, "POINTCLOUD", ICON_OUTLINER_OB_POINTCLOUD, "Point Cloud", ""},
    {OB_VOLUME, "VOLUME", ICON_OUTLINER_OB_VOLUME, "Volume", ""},
    {OB_GREASE_PENCIL, "GREASEPENCIL", ICON_OUTLINER_OB_GREASEPENCIL, "Grease Pencil", ""},
    RNA_ENUM_ITEM_SEPR,
    {OB_ARMATURE, "ARMATURE", ICON_OUTLINER_OB_ARMATURE, "Armature", ""},
    {OB_LATTICE, "LATTICE", ICON_OUTLINER_OB_LATTICE, "Lattice", ""},
    RNA_ENUM_ITEM_SEPR,
    {OB_EMPTY, "EMPTY", ICON_OUTLINER_OB_EMPTY, "Empty", ""},
    RNA_ENUM_ITEM_SEPR,
    {OB_LAMP, "LIGHT", ICON_OUTLINER_OB_LIGHT, "Light", ""},
    {OB_LIGHTPROBE, "LIGHT_PROBE", ICON_OUTLINER_OB_LIGHTPROBE, "Light Probe", ""},
    RNA_ENUM_ITEM_SEPR,
    {OB_CAMERA, "CAMERA", ICON_OUTLINER_OB_CAMERA, "Camera", ""},
    RNA_ENUM_ITEM_SEPR,
    {OB_SPEAKER, "SPEAKER", ICON_OUTLINER_OB_SPEAKER, "Speaker", ""},
};

const Span<EnumPropertyItem> rna_enum_object_type_items = rna_enum_object_type_items_data;

static const EnumPropertyItem rna_enum_object_type_curve_items_data[] = {
    OBTYPE_CU_CURVE,
    OBTYPE_CU_SURF,
    OBTYPE_CU_FONT,
};

const Span<EnumPropertyItem> rna_enum_object_type_curve_items =
    rna_enum_object_type_curve_items_data;

static const EnumPropertyItem rna_enum_object_rotation_mode_items_data[] = {
    {ROT_MODE_QUAT, "QUATERNION", 0, "Quaternion (WXYZ)", "No Gimbal Lock"},
    {ROT_MODE_XYZ, "XYZ", 0, "XYZ Euler", "XYZ Rotation Order - prone to Gimbal Lock (default)"},
    {ROT_MODE_XZY, "XZY", 0, "XZY Euler", "XZY Rotation Order - prone to Gimbal Lock"},
    {ROT_MODE_YXZ, "YXZ", 0, "YXZ Euler", "YXZ Rotation Order - prone to Gimbal Lock"},
    {ROT_MODE_YZX, "YZX", 0, "YZX Euler", "YZX Rotation Order - prone to Gimbal Lock"},
    {ROT_MODE_ZXY, "ZXY", 0, "ZXY Euler", "ZXY Rotation Order - prone to Gimbal Lock"},
    {ROT_MODE_ZYX, "ZYX", 0, "ZYX Euler", "ZYX Rotation Order - prone to Gimbal Lock"},
    {ROT_MODE_AXISANGLE,
     "AXIS_ANGLE",
     0,
     "Axis Angle",
     "Axis Angle (W+XYZ), defines a rotation around some axis defined by 3D-Vector"},
};

const Span<EnumPropertyItem> rna_enum_object_rotation_mode_items =
    rna_enum_object_rotation_mode_items_data;

static const EnumPropertyItem rna_enum_object_axis_items_data[] = {
    {OB_POSX, "POS_X", 0, "+X", ""},
    {OB_POSY, "POS_Y", 0, "+Y", ""},
    {OB_POSZ, "POS_Z", 0, "+Z", ""},
    {OB_NEGX, "NEG_X", 0, "-X", ""},
    {OB_NEGY, "NEG_Y", 0, "-Y", ""},
    {OB_NEGZ, "NEG_Z", 0, "-Z", ""},
};

const Span<EnumPropertyItem> rna_enum_object_axis_items = rna_enum_object_axis_items_data;

static const EnumPropertyItem rna_enum_object_axis_flip_items_data[] = {
    {OB_POSX, "POS_X", 0, "-X to +X", ""},
    {OB_POSY, "POS_Y", 0, "-Y to +Y", ""},
    {OB_POSZ, "POS_Z", 0, "-Z to +Z", ""},
    {OB_NEGX, "NEG_X", 0, "+X to -X", ""},
    {OB_NEGY, "NEG_Y", 0, "+Y to -Y", ""},
    {OB_NEGZ, "NEG_Z", 0, "+Z to -Z", ""},
};

const Span<EnumPropertyItem> rna_enum_object_axis_flip_items =
    rna_enum_object_axis_flip_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include <fmt/format.h>

#  include "BLI_bounds.hh"
#  include "BLI_listbase.hh"
#  include "BLI_string.hh"

#  include "DNA_ID.h"
#  include "DNA_constraint_types.h"
#  include "DNA_gpencil_legacy_types.h"
#  include "DNA_grease_pencil_types.h"
#  include "DNA_key_types.h"
#  include "DNA_lattice_types.h"
#  include "DNA_material_types.h"
#  include "DNA_node_types.h"

#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_vector_c.hh"

#  include "BKE_armature.hh"
#  include "BKE_brush.hh"
#  include "BKE_camera.h"
#  include "BKE_collection.hh"
#  include "BKE_constraint.h"
#  include "BKE_context.hh"
#  include "BKE_curve.hh"
#  include "BKE_deform.hh"
#  include "BKE_editlattice.h"
#  include "BKE_editmesh.hh"
#  include "BKE_effect.h"
#  include "BKE_global.hh"
#  include "BKE_image.hh"
#  include "BKE_key.hh"
#  include "BKE_layer.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_library.hh"
#  include "BKE_light_linking.h"
#  include "BKE_material.hh"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_wrapper.hh"
#  include "BKE_modifier.hh"
#  include "BKE_object.hh"
#  include "BKE_object_deform.h"
#  include "BKE_particle.h"
#  include "BKE_scene.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_anim_api.hh"
#  include "ED_anim_transformable.hh"
#  include "ED_curve.hh"
#  include "ED_lattice.hh"
#  include "ED_mesh.hh"
#  include "ED_object.hh"
#  include "ED_particle.hh"

#  include "DEG_depsgraph_query.hh"

namespace blender {

static void rna_Object_internal_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_TRANSFORM);
}

static void rna_Object_internal_update_draw(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_SHADING);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ptr->owner_id);
}

static void rna_Object_matrix_world_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  /* Don't use compatibility so we get predictable rotation. */
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_object_apply_mat4(ob, ob->object_to_world().ptr(), false, true);
  rna_Object_internal_update(bmain, scene, ptr);
}

static void rna_Object_hide_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_main_collection_sync_remap(bmain);
  DEG_id_tag_update(&ob->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, &ob->id);
}

static void rna_Object_duplicator_visibility_flag_update(Main * /*bmain*/,
                                                         Scene * /*scene*/,
                                                         PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
}

static void rna_grease_pencil_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    GreasePencil *grease_pencil = id_cast<GreasePencil *>(ob->data);
    DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);
  }
}

static void rna_Object_matrix_world_get(PointerRNA *ptr, float *values)
{
  Object *ob = static_cast<Object *>(ptr->data);
  std::copy_n(ob->object_to_world().base_ptr(), 16, values);
}

static void rna_Object_matrix_world_set(PointerRNA *ptr, const float *values)
{
  Object *ob = static_cast<Object *>(ptr->data);
  ob->runtime->object_to_world = float4x4(values);
}

static void rna_Object_matrix_local_get(PointerRNA *ptr, float values[16])
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_object_matrix_local_get(ob, reinterpret_cast<float (*)[4]>(values));
}

static void rna_Object_matrix_local_set(PointerRNA *ptr, const float values[16])
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  float local_mat[4][4];

  /* Local-space matrix is truly relative to the parent,
   * but parameters stored in object are relative to parentinv matrix.
   * Undo the parent inverse part before applying it as local matrix. */
  if (ob->parent) {
    float invmat[4][4];
    invert_m4_m4(invmat, ob->parentinv);
    mul_m4_m4m4(local_mat, invmat, reinterpret_cast<float (*)[4]>(const_cast<float *>(values)));
  }
  else {
    copy_m4_m4(local_mat, reinterpret_cast<float (*)[4]>(const_cast<float *>(values)));
  }

  /* Don't use compatible so we get predictable rotation, and do not use parenting either,
   * because it's a local matrix! */
  BKE_object_apply_mat4(ob, local_mat, false, false);
}

static void rna_Object_matrix_basis_get(PointerRNA *ptr, float values[16])
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_object_to_mat4(ob, reinterpret_cast<float (*)[4]>(values));
}

static void rna_Object_matrix_basis_set(PointerRNA *ptr, const float values[16])
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_object_apply_mat4(
      ob, reinterpret_cast<float (*)[4]>(const_cast<float *>(values)), false, false);
}

void rna_Object_internal_update_data_impl(PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ptr->owner_id);
}

void rna_Object_internal_update_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  rna_Object_internal_update_data_impl(ptr);
}

void rna_Object_internal_update_data_dependency(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_Object_internal_update_data_impl(ptr);
}

static void rna_Object_active_shape_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  if (BKE_object_is_in_editmode(ob)) {
    /* exit/enter editmode to get new shape */
    switch (ob->type) {
      case OB_MESH: {
        Mesh *mesh = id_cast<Mesh *>(ob->data);
        EditMesh *em = mesh->runtime->edit_mesh.get();
        int select_mode = em->selectmode;
        EDBM_mesh_load(bmain, ob);
        EDBM_mesh_make(ob, select_mode, true);
        em = mesh->runtime->edit_mesh.get();

        DEG_id_tag_update(&mesh->id, 0);

        BKE_editmesh_looptris_and_normals_calc(em, BKE_editmesh_bmesh_ensure(mesh));
        break;
      }
      case OB_CURVES_LEGACY:
      case OB_SURF:
        ED_curve_editnurb_load(bmain, ob);
        ED_curve_editnurb_make(ob);
        break;
      case OB_LATTICE:
        BKE_editlattice_load(ob);
        BKE_editlattice_make(ob);
        break;
      default:
        break;
    }
  }

  WM_main_add_notifier(NC_OBJECT | ND_TRANSFORM, ob);
  rna_Object_internal_update_data_impl(ptr);
}

static void rna_Object_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_TRANSFORM);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_PARENT, ptr->owner_id);

  BKE_collection_object_parented_sort_index_reset(*bmain, *ob);
}

void rna_Object_data_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  if (ob->type == OB_EMPTY && ob->iuser && ob->data && GS(ob->data->name) == ID_IM) {
    BKE_image_signal(bmain, id_cast<Image *>(ob->data), ob->iuser, IMA_SIGNAL_USER_NEW_IMAGE);
  }

  rna_Object_internal_update_data_dependency(bmain, scene, ptr);
}

static PointerRNA rna_Object_data_get(PointerRNA *ptr)
{
  Object *ob = static_cast<Object *>(ptr->data);
  if (ob->type == OB_MESH) {
    Mesh *mesh = id_cast<Mesh *>(ob->data);
    mesh = BKE_mesh_wrapper_ensure_subdivision(mesh);
    return RNA_id_pointer_create(reinterpret_cast<ID *>(mesh));
  }
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ob->data));
}

static void rna_Object_data_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  Object *ob = static_cast<Object *>(ptr->data);
  ID *id = static_cast<ID *>(value.data);

  if (ob->mode & OB_MODE_EDIT) {
    return;
  }

  /* assigning nullptr only for empties */
  if ((id == nullptr) && (ob->type != OB_EMPTY)) {
    return;
  }

  if (id && ((id->tag & ID_TAG_NO_MAIN) != (ob->id.tag & ID_TAG_NO_MAIN))) {
    BKE_report(reports,
               RPT_ERROR,
               "Can only assign evaluated data to evaluated object, or original data to "
               "original object");
    return;
  }

  if (ob->type == OB_EMPTY) {
    if (ob->data) {
      id_us_min(ob->data);
      ob->data = nullptr;
    }

    if (!id || GS(id->name) == ID_IM) {
      id_us_plus(id);
      ob->data = id;
    }
  }
  else if (ob->type == OB_MESH) {
    BKE_mesh_assign_object(ob->id.owner_bmain_for_write(), ob, reinterpret_cast<Mesh *>(id));
  }
  else {
    if (ob->data) {
      id_us_min(ob->data);
    }

    /* no need to type-check here ID. this is done in the _typef() function */
    BLI_assert(OB_DATA_SUPPORT_ID(GS(id->name)));
    id_us_plus(id);

    ob->data = id;
    BKE_object_materials_sync_length(ob->id.owner_bmain_for_write(), ob, id);

    if (GS(id->name) == ID_CU_LEGACY) {
      BKE_curve_type_test(ob, true);
    }
    else if (ob->type == OB_ARMATURE) {
      BKE_pose_rebuild(ob->id.owner_bmain_for_write(), ob, id_cast<bArmature *>(ob->data), true);
    }
  }
}

static StructRNA *rna_Object_data_typef(PointerRNA *ptr)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* keep in sync with OB_DATA_SUPPORT_ID() macro */
  switch (ob->type) {
    case OB_EMPTY:
      return RNA_Image;
    case OB_MESH:
      return RNA_Mesh;
    case OB_CURVES_LEGACY:
      return RNA_Curve;
    case OB_SURF:
      return RNA_Curve;
    case OB_FONT:
      return RNA_Curve;
    case OB_MBALL:
      return RNA_MetaBall;
    case OB_LAMP:
      return RNA_Light;
    case OB_CAMERA:
      return RNA_Camera;
    case OB_LATTICE:
      return RNA_Lattice;
    case OB_ARMATURE:
      return RNA_Armature;
    case OB_SPEAKER:
      return RNA_Speaker;
    case OB_LIGHTPROBE:
      return RNA_LightProbe;
    case OB_GPENCIL_LEGACY:
      return RNA_Annotation;
    case OB_GREASE_PENCIL:
      return RNA_GreasePencil;
    case OB_CURVES:
      return RNA_Curves;
    case OB_POINTCLOUD:
      return RNA_PointCloud;
    case OB_VOLUME:
      return RNA_Volume;
    default:
      return RNA_ID;
  }
}

static void rna_Object_parent_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Object *ob = static_cast<Object *>(ptr->data);
  Object *par = static_cast<Object *>(value.data);

  {
    ed::object::parent_set(ob, par, ob->partype, ob->parsubstr);
  }
}

static bool rna_Object_parent_override_apply(Main *bmain,
                                             RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_storage = &rnaapply_ctx.ptr_storage;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PropertyRNA *prop_src = rnaapply_ctx.prop_src;
  const int len_dst = rnaapply_ctx.len_src;
  const int len_src = rnaapply_ctx.len_src;
  const int len_storage = rnaapply_ctx.len_storage;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(len_dst == len_src && (!ptr_storage || len_dst == len_storage) && len_dst == 0);
  BLI_assert(opop->operation == LIBOVERRIDE_OP_REPLACE &&
             "Unsupported RNA override operation on object parent pointer");
  UNUSED_VARS_NDEBUG(ptr_storage, len_dst, len_src, len_storage, opop);

  /* We need a special handling here because setting parent resets invert parent matrix,
   * which is evil in our case. */
  Object *ob = static_cast<Object *>(ptr_dst->data);
  Object *parent_dst = static_cast<Object *>(RNA_property_pointer_get(ptr_dst, prop_dst).data);
  Object *parent_src = static_cast<Object *>(RNA_property_pointer_get(ptr_src, prop_src).data);

  if (parent_src == parent_dst) {
    return false;
  }

  if (parent_src == nullptr) {
    /* The only case where we do want default behavior (with matrix reset). */
    ed::object::parent_set(ob, parent_src, ob->partype, ob->parsubstr);
  }
  else {
    ob->parent = parent_src;
  }
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static void rna_Object_parent_type_set(PointerRNA *ptr, int value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* Skip if type did not change (otherwise we loose parent inverse in
   * ed::object::parent_set). */
  if (ob->partype == eObject_Partype(value)) {
    return;
  }

  ed::object::parent_set(ob, ob->parent, eObject_Partype(value), ob->parsubstr);
}

static bool rna_Object_parent_type_override_apply(Main *bmain,
                                                  RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_storage = &rnaapply_ctx.ptr_storage;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PropertyRNA *prop_src = rnaapply_ctx.prop_src;
  const int len_dst = rnaapply_ctx.len_src;
  const int len_src = rnaapply_ctx.len_src;
  const int len_storage = rnaapply_ctx.len_storage;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(len_dst == len_src && (!ptr_storage || len_dst == len_storage) && len_dst == 0);
  BLI_assert(opop->operation == LIBOVERRIDE_OP_REPLACE &&
             "Unsupported RNA override operation on object parent pointer");
  UNUSED_VARS_NDEBUG(ptr_storage, len_dst, len_src, len_storage, opop);

  /* We need a special handling here because setting parent resets invert parent matrix,
   * which is evil in our case. */
  Object *ob = static_cast<Object *>(ptr_dst->data);
  const int parent_type_dst = RNA_property_enum_get(ptr_dst, prop_dst);
  const int parent_type_src = RNA_property_enum_get(ptr_src, prop_src);

  if (parent_type_dst == parent_type_src) {
    return false;
  }

  ob->partype = eObject_Partype(parent_type_src);
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static Span<EnumPropertyItem> rna_Object_parent_type_itemf(bContext * /*C*/,
                                                           PointerRNA *ptr,
                                                           PropertyRNA * /*prop*/,
                                                           Vector<EnumPropertyItem> &r_items)
{
  Object *ob = static_cast<Object *>(ptr->data);

  RNA_enum_items_add_value(r_items, parent_type_items, PAROBJECT);

  if (ob->parent) {
    Object *par = ob->parent;

    if (par->type == OB_LATTICE) {
      /* special hack: prevents this overriding others */
      RNA_enum_items_add_value(
          r_items, Span<EnumPropertyItem>(parent_type_items).drop_front(2), PARSKEL);
    }
    else if (par->type == OB_ARMATURE) {
      /* special hack: prevents this being overridden */
      RNA_enum_items_add_value(
          r_items, Span<EnumPropertyItem>(parent_type_items).drop_front(1), PARSKEL);
      RNA_enum_items_add_value(r_items, parent_type_items, PARBONE);
    }

    if (OB_TYPE_SUPPORT_PARVERT(par->type)) {
      RNA_enum_items_add_value(r_items, parent_type_items, PARVERT1);
      RNA_enum_items_add_value(r_items, parent_type_items, PARVERT3);
    }
  }

  return r_items;
}

static void rna_Object_empty_display_type_set(PointerRNA *ptr, int value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  BKE_object_empty_draw_type_set(ob, value);
}

static void rna_Object_parent_bone_set(PointerRNA *ptr, const char *value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  ed::object::parent_set(ob, ob->parent, ob->partype, value);
}

static bool rna_Object_parent_bone_override_apply(Main *bmain,
                                                  RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_storage = &rnaapply_ctx.ptr_storage;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PropertyRNA *prop_src = rnaapply_ctx.prop_src;
  const int len_dst = rnaapply_ctx.len_src;
  const int len_src = rnaapply_ctx.len_src;
  const int len_storage = rnaapply_ctx.len_storage;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(len_dst == len_src && (!ptr_storage || len_dst == len_storage) && len_dst == 0);
  BLI_assert(opop->operation == LIBOVERRIDE_OP_REPLACE &&
             "Unsupported RNA override operation on object parent bone property");
  UNUSED_VARS_NDEBUG(ptr_storage, len_dst, len_src, len_storage, opop);

  /* We need a special handling here because setting parent resets invert parent matrix,
   * which is evil in our case. */
  Object *ob = static_cast<Object *>(ptr_dst->data);
  char parent_bone_dst[MAX_ID_NAME - 2];
  RNA_property_string_get(ptr_dst, prop_dst, parent_bone_dst);
  char parent_bone_src[MAX_ID_NAME - 2];
  RNA_property_string_get(ptr_src, prop_src, parent_bone_src);

  if (STREQ(parent_bone_src, parent_bone_dst)) {
    return false;
  }

  STRNCPY(ob->parsubstr, parent_bone_src);
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static Span<EnumPropertyItem> rna_Object_instance_type_itemf(
    bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  Object *ob = static_cast<Object *>(ptr->data);

  if (ob->type == OB_EMPTY) {
    return instance_items_empty;
  }
  if (ob->type == OB_FONT) {
    return instance_items_font;
  }
  return instance_items_nogroup;
}

static void rna_Object_dup_collection_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          ReportList * /*reports*/)
{
  Object *ob = static_cast<Object *>(ptr->data);
  Collection *grp = static_cast<Collection *>(value.data);

  /* Must not let this be set if the object belongs in this group already,
   * thus causing a cycle/infinite-recursion leading to crashes on load #25298. */
  if (BKE_collection_has_object_recursive_instanced(grp, ob) == 0) {
    if (ob->type == OB_EMPTY) {
      id_us_min(id_cast<ID *>(ob->instance_collection));
      ob->instance_collection = grp;
      id_us_plus(&ob->instance_collection->id);
    }
    else {
      BKE_report(nullptr, RPT_ERROR, "Only empty objects support collection instances");
    }
  }
  else {
    BKE_report(nullptr,
               RPT_ERROR,
               "Cannot set instance-collection as object belongs (directly or indirectly) in "
               "collection being instanced, thus causing a dependency cycle");
  }
}

static void rna_Object_vertex_groups_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  WM_main_add_notifier(NC_GEOM | ND_VERTEX_GROUP, ob->data);
  rna_Object_internal_update_data_impl(ptr);
}

static void rna_Object_vertex_groups_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Object *ob = static_cast<Object *>(ptr->data);
  if (!BKE_object_supports_vertex_groups(ob)) {
    iter->valid = 0;
    return;
  }

  ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list_mutable(ob);
  iter->valid = defbase != nullptr;

  rna_iterator_listbase_begin(iter, ptr, defbase, nullptr);
}

static void rna_VertexGroup_name_set(PointerRNA *ptr, const char *value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return;
  }

  bDeformGroup *dg = static_cast<bDeformGroup *>(ptr->data);
  BKE_object_defgroup_set_name(dg, ob, value);
}

static int rna_VertexGroup_index_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return -1;
  }

  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
  return BLI_findindex(defbase, ptr->data);
}

static PointerRNA rna_Object_active_vertex_group_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return {};
  }

  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_VertexGroup, BLI_findlink(defbase, BKE_object_defgroup_active_index_get(ob) - 1));
}

static void rna_Object_active_vertex_group_set(PointerRNA *ptr,
                                               PointerRNA value,
                                               ReportList *reports)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return;
  }

  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);

  int index = BLI_findindex(defbase, value.data);
  if (index == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "VertexGroup '%s' not found in object '%s'",
                (static_cast<bDeformGroup *>(value.data))->name,
                ob->id.name + 2);
    return;
  }

  BKE_object_defgroup_active_index_set(ob, index + 1);
}

static int rna_Object_active_vertex_group_index_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return -1;
  }

  return BKE_object_defgroup_active_index_get(ob) - 1;
}

static void rna_Object_active_vertex_group_index_set(PointerRNA *ptr, int value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return;
  }

  BKE_object_defgroup_active_index_set(ob, value + 1);
}

static void rna_Object_active_vertex_group_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  *min = 0;
  if (!BKE_object_supports_vertex_groups(ob)) {
    *max = 0;
    return;
  }
  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
  *max = max_ii(0, defbase->count() - 1);
}

void rna_object_vgroup_name_index_get(PointerRNA *ptr, char *value, int index)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    value[0] = '\0';
    return;
  }

  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
  const bDeformGroup *dg = static_cast<bDeformGroup *>(BLI_findlink(defbase, index - 1));

  if (dg) {
    strcpy(value, dg->name);
  }
  else {
    value[0] = '\0';
  }
}

int rna_object_vgroup_name_index_length(PointerRNA *ptr, int index)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    return 0;
  }

  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
  bDeformGroup *dg = static_cast<bDeformGroup *>(BLI_findlink(defbase, index - 1));
  return (dg) ? strlen(dg->name) : 0;
}

void rna_object_vgroup_name_index_set(PointerRNA *ptr, const char *value, short *index)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    *index = -1;
    return;
  }

  *index = BKE_object_defgroup_name_index(ob, value) + 1;
}

void rna_object_vgroup_name_set(PointerRNA *ptr, const char *value, MutableCStr result)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!BKE_object_supports_vertex_groups(ob)) {
    result[0] = '\0';
    return;
  }

  bDeformGroup *dg = BKE_object_defgroup_find_name(ob, value);
  if (dg) {
    /* No need for BLI_strncpy_utf8, since this matches an existing group. */
    STRNCPY(result, value);
    return;
  }

  result[0] = '\0';
}

void rna_object_uvlayer_name_set(PointerRNA *ptr, const char *value, MutableCStr result)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Mesh *mesh;

  if (ob->type == OB_MESH && ob->data) {
    mesh = id_cast<Mesh *>(ob->data);

    if (mesh->uv_map_names().contains(value)) {
      STRNCPY(result, value);
      return;
    }
  }

  result[0] = '\0';
}

void rna_object_vcollayer_name_set(PointerRNA *ptr, const char *value, MutableCStr result)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Mesh *mesh;
  CustomDataLayer *layer;
  int a;

  if (ob->type == OB_MESH && ob->data) {
    mesh = id_cast<Mesh *>(ob->data);

    for (a = 0; a < mesh->fdata_legacy.totlayer; a++) {
      layer = &mesh->fdata_legacy.layers[a];

      if (layer->type == CD_MCOL && STREQ(layer->name, value)) {
        STRNCPY(result, value);
        return;
      }
    }
  }

  result[0] = '\0';
}

static int rna_Object_active_material_index_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  return std::max<int>(ob->actcol - 1, 0);
}

static void rna_Object_active_material_index_set(PointerRNA *ptr, int value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  value = std::max(std::min(value, ob->totcol - 1), 0);
  ob->actcol = value + 1;

  if (ob->type == OB_MESH) {
    Mesh *mesh = id_cast<Mesh *>(ob->data);

    if (mesh->runtime->edit_mesh) {
      mesh->runtime->edit_mesh->mat_nr = value;
    }
  }
}

static void rna_Object_active_material_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  *min = 0;
  *max = max_ii(ob->totcol - 1, 0);
}

/* returns active base material */
static PointerRNA rna_Object_active_material_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma;

  ma = (ob->totcol) ? BKE_object_material_get(ob, ob->actcol) : nullptr;
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ma));
}

static void rna_Object_active_material_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           ReportList * /*reports*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(static_cast<ID *>(value.data), 0);
  BKE_object_material_assign(ob->id.owner_bmain_for_write(),
                             ob,
                             static_cast<Material *>(value.data),
                             ob->actcol,
                             BKE_MAT_ASSIGN_EXISTING);
}

static int rna_Object_active_material_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (!ob->id.owner_bmain()) {
    return false;
  }
  bool is_editable;
  if ((ob->matbits == nullptr) || (ob->actcol == 0) || ob->matbits[ob->actcol - 1]) {
    is_editable = ID_IS_EDITABLE(ob);
  }
  else {
    is_editable = ob->data ? ID_IS_EDITABLE(ob->data) : false;
  }

  return is_editable ? int(PROP_EDITABLE) : 0;
}

static void rna_Object_active_particle_system_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  *min = 0;
  *max = max_ii(0, ob->particlesystem.count() - 1);
}

static int rna_Object_active_particle_system_index_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  return psys_get_current_num(ob);
}

static void rna_Object_active_particle_system_index_set(PointerRNA *ptr, int value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  psys_set_current_num(ob, value);
}

static void rna_Object_particle_update(Main * /*bmain*/, Scene *scene, PointerRNA *ptr)
{
  /* TODO: Disabled for now, because bContext is not available. */
#  if 0
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  PE_current_changed(nullptr, scene, ob);
#  else
  (void)scene;
  (void)ptr;
#  endif
}

/* rotation - axis-angle */
static void rna_Object_rotation_axis_angle_get(PointerRNA *ptr, float *value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* for now, assume that rotation mode is axis-angle */
  value[0] = ob->rotAngle;
  copy_v3_v3(&value[1], ob->rotAxis);
}

/* rotation - axis-angle */
static void rna_Object_rotation_axis_angle_set(PointerRNA *ptr, const float *value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* for now, assume that rotation mode is axis-angle */
  ob->rotAngle = value[0];
  copy_v3_v3(ob->rotAxis, &value[1]);

  /* TODO: validate axis? */
}

static void rna_Object_rotation_mode_set(PointerRNA *ptr, int value)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* use API Method for conversions... */
  BKE_rotMode_change_values(ob->quat,
                            ob->rot,
                            ob->rotAxis,
                            &ob->rotAngle,
                            eRotationModes(ob->rotmode),
                            eRotationModes(value));

  /* finally, set the new rotation type */
  ob->rotmode = clamp_i(value, ROT_MODE_MIN, ROT_MODE_MAX);
}

static void rna_Object_convert_rotation_mode(Object *ob,
                                             bContext *C,
                                             const short rotation_mode,
                                             const bool bake)
{
  if (rotation_mode < ROT_MODE_MIN || rotation_mode > ROT_MODE_MAX) {
    return;
  }

  ed::AnimTransformable transformable(*ob);
  convert_to_rotation_mode(*C, transformable, eRotationModes(rotation_mode), bake);
}

static void rna_Object_dimensions_get(PointerRNA *ptr, float *value)
{
  Object *ob = static_cast<Object *>(ptr->data);
  BKE_object_dimensions_eval_cached_get(ob, value);
}

static void rna_Object_dimensions_set(PointerRNA *ptr, const float *value)
{
  Object *ob = static_cast<Object *>(ptr->data);
  BKE_object_dimensions_set(ob, value, 0);
}

static int rna_Object_location_editable(const PointerRNA *ptr, int index)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (ob->protectflag & OB_LOCK_LOCX)) {
    return 0;
  }
  else if ((index == 1) && (ob->protectflag & OB_LOCK_LOCY)) {
    return 0;
  }
  else if ((index == 2) && (ob->protectflag & OB_LOCK_LOCZ)) {
    return 0;
  }
  else {
    return PROP_EDITABLE;
  }
}

static int rna_Object_scale_editable(const PointerRNA *ptr, int index)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (ob->protectflag & OB_LOCK_SCALEX)) {
    return 0;
  }
  else if ((index == 1) && (ob->protectflag & OB_LOCK_SCALEY)) {
    return 0;
  }
  else if ((index == 2) && (ob->protectflag & OB_LOCK_SCALEZ)) {
    return 0;
  }
  else {
    return PROP_EDITABLE;
  }
}

static int rna_Object_rotation_euler_editable(const PointerRNA *ptr, int index)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (ob->protectflag & OB_LOCK_ROTX)) {
    return 0;
  }
  else if ((index == 1) && (ob->protectflag & OB_LOCK_ROTY)) {
    return 0;
  }
  else if ((index == 2) && (ob->protectflag & OB_LOCK_ROTZ)) {
    return 0;
  }
  else {
    return PROP_EDITABLE;
  }
}

static int rna_Object_rotation_4d_editable(const PointerRNA *ptr, int index)
{
  Object *ob = static_cast<Object *>(ptr->data);

  /* only consider locks if locking components individually... */
  if (ob->protectflag & OB_LOCK_ROT4D) {
    /* only if the axis in question is locked, not editable... */
    if ((index == 0) && (ob->protectflag & OB_LOCK_ROTW)) {
      return 0;
    }
    else if ((index == 1) && (ob->protectflag & OB_LOCK_ROTX)) {
      return 0;
    }
    else if ((index == 2) && (ob->protectflag & OB_LOCK_ROTY)) {
      return 0;
    }
    else if ((index == 3) && (ob->protectflag & OB_LOCK_ROTZ)) {
      return 0;
    }
  }

  return PROP_EDITABLE;
}

static int rna_MaterialSlot_index(const PointerRNA *ptr)
{
  /* There is an offset, so that `ptr->data` is not null and unique across IDs. */
  return uintptr_t(ptr->data) - uintptr_t(ptr->owner_id);
}

static int rna_MaterialSlot_index_get(PointerRNA *ptr)
{
  return rna_MaterialSlot_index(ptr);
}

static int rna_MaterialSlot_material_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  const int index = rna_MaterialSlot_index(ptr);
  if (!ob->id.owner_bmain()) {
    return false;
  }
  bool is_editable;

  if ((ob->matbits == nullptr) || ob->matbits[index]) {
    is_editable = ID_IS_EDITABLE(ob);
  }
  else {
    is_editable = ob->data ? ID_IS_EDITABLE(ob->data) : false;
  }

  return is_editable ? int(PROP_EDITABLE) : 0;
}

static PointerRNA rna_MaterialSlot_material_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma;
  const int index = rna_MaterialSlot_index(ptr);

  if (DEG_is_evaluated(ob)) {
    ma = BKE_object_material_get_eval(ob, index + 1);
  }
  else {
    ma = BKE_object_material_get(ob, index + 1);
  }
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ma));
}

static void rna_MaterialSlot_material_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          ReportList * /*reports*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  int index = rna_MaterialSlot_index(ptr);

  BKE_object_material_assign(ob->id.owner_bmain_for_write(),
                             ob,
                             static_cast<Material *>(value.data),
                             index + 1,
                             BKE_MAT_ASSIGN_EXISTING);
}

static bool rna_MaterialSlot_material_poll(PointerRNA *ptr, PointerRNA value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma = static_cast<Material *>(value.data);

  if (ELEM(ob->type, OB_GREASE_PENCIL)) {
    /* GP Materials only */
    return (ma->gp_style != nullptr);
  }
  else {
    /* Everything except GP materials */
    return (ma->gp_style == nullptr);
  }
}

static int rna_MaterialSlot_link_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  int index = rna_MaterialSlot_index(ptr);
  if (index < ob->totcol) {
    return ob->matbits[index] != 0;
  }
  return false;
}

static void rna_MaterialSlot_link_set(PointerRNA *ptr, int value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  int index = rna_MaterialSlot_index(ptr);

  if (value) {
    ob->matbits[index] = 1;
    /* DEPRECATED */
    // ob->colbits |= (1 << index);
  }
  else {
    ob->matbits[index] = 0;
    /* DEPRECATED */
    // ob->colbits &= ~(1 << index);
  }
}

static int rna_MaterialSlot_name_length(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma;
  int index = rna_MaterialSlot_index(ptr);

  ma = BKE_object_material_get(ob, index + 1);

  if (ma) {
    return strlen(ma->id.name + 2);
  }

  return 0;
}

static void rna_MaterialSlot_name_get(PointerRNA *ptr, char *value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma;
  int index = rna_MaterialSlot_index(ptr);

  ma = BKE_object_material_get(ob, index + 1);

  if (ma) {
    strcpy(value, ma->id.name + 2);
  }
  else {
    value[0] = '\0';
  }
}

static void rna_MaterialSlot_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Object_internal_update(bmain, scene, ptr);

  WM_main_add_notifier(NC_OBJECT | ND_OB_SHADING, ptr->owner_id);
  WM_main_add_notifier(NC_MATERIAL | ND_SHADING_LINKS, nullptr);
  DEG_relations_tag_update(bmain);
}

static std::optional<std::string> rna_MaterialSlot_path(const PointerRNA *ptr)
{
  int index = rna_MaterialSlot_index(ptr);
  return fmt::format("material_slots[{}]", index);
}

static int rna_Object_material_slots_length(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (DEG_is_evaluated(ob)) {
    return BKE_object_material_count_eval(ob);
  }
  else {
    return ob->totcol;
  }
}

static void rna_Object_material_slots_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  const int length = rna_Object_material_slots_length(ptr);
  iter->parent = *ptr;
  iter->internal.count.item = 0;
  iter->internal.count.ptr = ptr->owner_id;
  iter->valid = length > 0;
}

static void rna_Object_material_slots_next(CollectionPropertyIterator *iter)
{
  const int length = rna_Object_material_slots_length(&iter->ptr);
  iter->internal.count.item++;
  iter->valid = iter->internal.count.item < length;
}

static PointerRNA rna_Object_material_slots_get(CollectionPropertyIterator *iter)
{
  ID *id = static_cast<ID *>(iter->internal.count.ptr);
  PointerRNA ptr = RNA_pointer_create_with_parent(
      iter->parent,
      RNA_MaterialSlot,
      /* Add offset, so that `ptr->data` is not null and unique across IDs. */
      (void *)(iter->internal.count.item + uintptr_t(id)));
  return ptr;
}

static void rna_Object_material_slots_end(CollectionPropertyIterator * /*iter*/) {}

static PointerRNA rna_Object_display_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_ObjectDisplay, ptr->data);
}

static std::optional<std::string> rna_ObjectDisplay_path(const PointerRNA * /*ptr*/)
{
  return "display";
}

static PointerRNA rna_Object_active_particle_system_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = psys_get_current(ob);
  return RNA_pointer_create_with_parent(*ptr, RNA_ParticleSystem, psys);
}

static void rna_Object_active_shape_key_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Key *key = BKE_key_from_object(ob);

  *min = 0;
  if (key) {
    *max = key->block.count() - 1;
    if (*max < 0) {
      *max = 0;
    }
  }
  else {
    *max = 0;
  }
}

static int rna_Object_active_shape_key_index_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  return std::max<int>(ob->shapenr - 1, 0);
}

static void rna_Object_active_shape_key_index_set(PointerRNA *ptr, int value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  ob->shapenr = value + 1;
}

static PointerRNA rna_Object_active_shape_key_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Key *key = BKE_key_from_object(ob);
  KeyBlock *kb;

  if (key == nullptr) {
    return {};
  }

  kb = static_cast<KeyBlock *>(BLI_findlink(&key->block, ob->shapenr - 1));
  PointerRNA keyptr = RNA_pointer_create_discrete(reinterpret_cast<ID *>(key), RNA_ShapeKey, kb);
  return keyptr;
}

static PointerRNA rna_Object_field_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  return RNA_pointer_create_with_parent(*ptr, RNA_FieldSettings, ob->pd);
}

static PointerRNA rna_Object_collision_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);

  if (ob->type != OB_MESH) {
    return {};
  }

  return RNA_pointer_create_with_parent(*ptr, RNA_CollisionSettings, ob->pd);
}

static PointerRNA rna_Object_active_constraint_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  bConstraint *con = BKE_constraints_active_get(&ob->constraints);
  return RNA_pointer_create_with_parent(*ptr, RNA_Constraint, con);
}

static void rna_Object_active_constraint_set(PointerRNA *ptr,
                                             PointerRNA value,
                                             ReportList * /*reports*/)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  BKE_constraints_active_set(&ob->constraints, static_cast<bConstraint *>(value.data));
}

static bConstraint *rna_Object_constraints_new(Object *object,
                                               Main *bmain,
                                               int type,
                                               const char *name)
{
  bConstraint *new_con = BKE_constraint_add_for_object(object, name, eBConstraint_Types(type));

  ed::object::constraint_tag_update(bmain, object, new_con);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_ADDED, object);

  /* The Depsgraph needs to be updated to reflect the new relationship that was added. */
  DEG_relations_tag_update(bmain);

  return new_con;
}

static void rna_Object_constraints_remove(Object *object,
                                          Main *bmain,
                                          ReportList *reports,
                                          PointerRNA *con_ptr)
{
  bConstraint *con = static_cast<bConstraint *>(con_ptr->data);
  if (BLI_findindex(&object->constraints, con) == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Constraint '%s' not found in object '%s'",
                con->name,
                object->id.name + 2);
    return;
  }

  BKE_constraint_remove_ex(&object->constraints, object, con);
  con_ptr->invalidate();

  ed::object::constraint_update(bmain, object);
  ed::object::constraint_active_set(object, nullptr);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_REMOVED, object);
}

static void rna_Object_constraints_remove_constraints(Object *object,
                                                      Main *bmain,
                                                      ReportList *reports,
                                                      const int *indices_ptr,
                                                      const int indices_num)
{
  ListBaseT<bConstraint> *constraints = &object->constraints;

  if (!indices_ptr || indices_num == 0) {
    ed::object::constraint_remove_all(bmain, object, constraints);
    return;
  }

  Span<int> indices(indices_ptr, indices_num);
  ed::object::constraint_remove(bmain, object, constraints, reports, indices);
}

static void rna_Object_constraints_clear(Object *object, Main *bmain)
{
  BKE_constraints_free(&object->constraints);

  ed::object::constraint_update(bmain, object);
  ed::object::constraint_active_set(object, nullptr);

  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_REMOVED, object);
}

static void rna_Object_constraints_move(
    Object *object, Main *bmain, ReportList *reports, int from, int to)
{
  if (from == to) {
    return;
  }

  if (!BLI_listbase_move_index(&object->constraints, from, to)) {
    BKE_reportf(reports, RPT_ERROR, "Could not move constraint from index '%d' to '%d'", from, to);
    return;
  }

  ed::object::constraint_tag_update(bmain, object, nullptr);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT, object);
}

static bConstraint *rna_Object_constraints_copy(Object *object, Main *bmain, PointerRNA *con_ptr)
{
  bConstraint *con = static_cast<bConstraint *>(con_ptr->data);
  bConstraint *new_con = BKE_constraint_copy_for_object(object, con);
  new_con->flag |= CONSTRAINT_OVERRIDE_LIBRARY_LOCAL;

  ed::object::constraint_tag_update(bmain, object, new_con);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_ADDED, object);

  return new_con;
}

bool rna_Object_constraints_override_apply(Main *bmain,
                                           RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(opop->operation == LIBOVERRIDE_OP_INSERT_AFTER &&
             "Unsupported RNA override operation on constraints collection");

  Object *ob_dst = reinterpret_cast<Object *>(ptr_dst->owner_id);
  Object *ob_src = reinterpret_cast<Object *>(ptr_src->owner_id);

  /* Remember that insertion operations are defined and stored in correct order, which means that
   * even if we insert several items in a row, we always insert first one, then second one, etc.
   * So we should always find 'anchor' constraint in both _src *and* _dst. */
  const size_t name_offset = offsetof(bConstraint, name);
  bConstraint *con_anchor = static_cast<bConstraint *>(
      BLI_listbase_string_or_index_find(&ob_dst->constraints,
                                        opop->subitem_reference_name,
                                        name_offset,
                                        opop->subitem_reference_index));
  /* If `con_anchor` is nullptr, `con_src` will be inserted in first position. */

  bConstraint *con_src = static_cast<bConstraint *>(BLI_listbase_string_or_index_find(
      &ob_src->constraints, opop->subitem_local_name, name_offset, opop->subitem_local_index));

  if (con_src == nullptr) {
    BLI_assert(con_src != nullptr);
    return false;
  }

  bConstraint *con_dst = BKE_constraint_duplicate_ex(con_src, 0, true);

  /* This handles nullptr anchor as expected by adding at head of list. */
  BLI_insertlinkafter(&ob_dst->constraints, con_anchor, con_dst);

  /* This should actually *not* be needed in typical cases.
   * However, if overridden source was edited, we *may* have some new conflicting names. */
  BKE_constraint_unique_name(con_dst, &ob_dst->constraints);

  //  printf("%s: We inserted a constraint...\n", __func__);
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static ModifierData *rna_Object_modifier_new(
    Object *object, bContext *C, ReportList *reports, const char *name, int type)
{
  ModifierData *md = ed::object::modifier_add(
      reports, CTX_data_main(C), CTX_data_scene(C), object, name, type);

  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_ADDED, object);

  return md;
}

static void rna_Object_modifier_remove(Object *object,
                                       bContext *C,
                                       ReportList *reports,
                                       PointerRNA *md_ptr)
{
  ModifierData *md = static_cast<ModifierData *>(md_ptr->data);
  if (ed::object::modifier_remove(reports, CTX_data_main(C), CTX_data_scene(C), object, md) ==
      false)
  {
    /* error is already set */
    return;
  }

  md_ptr->invalidate();

  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_REMOVED, object);
}

static void rna_Object_modifier_clear(Object *object, bContext *C)
{
  ed::object::modifiers_clear(CTX_data_main(C), CTX_data_scene(C), object);

  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_REMOVED, object);
}

static void rna_Object_modifier_move(Object *object, ReportList *reports, int from, int to)
{
  ModifierData *md = static_cast<ModifierData *>(BLI_findlink(&object->modifiers, from));

  if (!md) {
    BKE_reportf(reports, RPT_ERROR, "Invalid original modifier index '%d'", from);
    return;
  }

  ed::object::modifier_move_to_index(reports, RPT_ERROR, object, md, to, false);
}

static PointerRNA rna_Object_active_modifier_get(PointerRNA *ptr)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  ModifierData *md = BKE_object_active_modifier(ob);
  return RNA_pointer_create_with_parent(*ptr, RNA_Modifier, md);
}

static void rna_Object_active_modifier_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  ModifierData *md = static_cast<ModifierData *>(value.data);

  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);

  if (!value) {
    BKE_object_modifier_set_active(ob, nullptr);
    return;
  }

  if (BLI_findindex(&ob->modifiers, md) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "Modifier \"%s\" is not in the object's modifier list", md->name);
    return;
  }

  BKE_object_modifier_set_active(ob, md);
}

bool rna_Object_modifiers_override_apply(Main *bmain,
                                         RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(opop->operation == LIBOVERRIDE_OP_INSERT_AFTER &&
             "Unsupported RNA override operation on modifiers collection");

  Object *ob_dst = reinterpret_cast<Object *>(ptr_dst->owner_id);
  Object *ob_src = reinterpret_cast<Object *>(ptr_src->owner_id);

  /* Remember that insertion operations are defined and stored in correct order, which means that
   * even if we insert several items in a row, we always insert first one, then second one, etc.
   * So we should always find 'anchor' modifier in both _src *and* _dst. */
  const size_t name_offset = offsetof(ModifierData, name);
  ModifierData *mod_anchor = static_cast<ModifierData *>(
      BLI_listbase_string_or_index_find(&ob_dst->modifiers,
                                        opop->subitem_reference_name,
                                        name_offset,
                                        opop->subitem_reference_index));
  /* If `mod_anchor` is nullptr, `mod_src` will be inserted in first position. */

  ModifierData *mod_src = static_cast<ModifierData *>(BLI_listbase_string_or_index_find(
      &ob_src->modifiers, opop->subitem_local_name, name_offset, opop->subitem_local_index));

  if (mod_src == nullptr) {
    BLI_assert(mod_src != nullptr);
    return false;
  }

  /* While it would be nicer to use lower-level BKE_modifier_new() here, this one is lacking
   * special-cases handling (particles and other physics modifiers mostly), so using the ED version
   * instead, to avoid duplicating code. */
  ModifierData *mod_dst = ed::object::modifier_add(
      nullptr, bmain, nullptr, ob_dst, mod_src->name, mod_src->type);

  if (mod_dst == nullptr) {
    /* This can happen e.g. when a modifier type is tagged as `eModifierTypeFlag_Single`, and that
     * modifier has somehow been added already by another code path (e.g.
     * `rna_CollisionSettings_dependency_update` does add the `eModifierType_Collision` singleton
     * modifier).
     *
     * It can also happen if trying to add a ParticleSystem modifier without a Main currently.
     *
     * Try to handle this by finding already existing one here. */
    const ModifierTypeInfo *mti = BKE_modifier_get_info(mod_src->type);
    if (mti->flags & eModifierTypeFlag_Single) {
      mod_dst = BKE_modifiers_findby_type(ob_dst, mod_src->type);
    }

    if (mod_dst == nullptr) {
      BLI_assert(mod_src != nullptr);
      return false;
    }
  }

  /* XXX Current handling of 'copy' from particle-system modifier is *very* bad (it keeps same psys
   * pointer as source, then calling code copies psys of object separately and do some magic
   * remapping of pointers...), unfortunately several pieces of code in Object editing area rely on
   * this behavior. So for now, hacking around it to get it doing what we want it to do, as getting
   * a proper behavior would be everything but trivial, and this whole particle thingy is
   * end-of-life. */
  ParticleSystem *psys_dst = (mod_dst->type == eModifierType_ParticleSystem) ?
                                 (reinterpret_cast<ParticleSystemModifierData *>(mod_dst))->psys :
                                 nullptr;

  /* Replace the added modifier with a copy of the source modifier. */
  ModifierData *mod_new = BKE_modifier_copy_ex(mod_src, 0);
  mod_new->persistent_uid = mod_dst->persistent_uid;
  if (mod_anchor == mod_dst) {
    mod_anchor = mod_dst->prev;
  }
  BLI_remlink(&ob_dst->modifiers, mod_dst);
  BKE_modifier_free(mod_dst);
  if (mod_new->type == eModifierType_ParticleSystem) {
    /* Freeing the added modifier tagged its particle system for deletion. */
    psys_dst->flag &= ~PSYS_DELETE;
    (reinterpret_cast<ParticleSystemModifierData *>(mod_new))->psys = psys_dst;
  }

  /* This handles nullptr anchor as expected by adding at head of list. */
  BLI_insertlinkafter(&ob_dst->modifiers, mod_anchor, mod_new);

  //  printf("%s: We inserted a modifier '%s'...\n", __func__, mod_dst->name);
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

/* shader fx */
static ShaderFxData *rna_Object_shaderfx_new(
    Object *object, bContext *C, ReportList *reports, const char *name, int type)
{
  return ed::object::shaderfx_add(
      reports, CTX_data_main(C), CTX_data_scene(C), object, name, type);
}

static void rna_Object_shaderfx_remove(Object *object,
                                       bContext *C,
                                       ReportList *reports,
                                       PointerRNA *gmd_ptr)
{
  ShaderFxData *gmd = static_cast<ShaderFxData *>(gmd_ptr->data);
  if (ed::object::shaderfx_remove(reports, CTX_data_main(C), object, gmd) == false) {
    /* error is already set */
    return;
  }

  gmd_ptr->invalidate();

  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_REMOVED, object);
}

static void rna_Object_shaderfx_clear(Object *object, bContext *C)
{
  ed::object::shaderfx_clear(CTX_data_main(C), object);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_REMOVED, object);
}

static void rna_Object_boundbox_get(PointerRNA *ptr, float *values)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (const std::optional<Bounds<float3>> bounds = BKE_object_boundbox_eval_cached_get(ob)) {
    *reinterpret_cast<std::array<float3, 8> *>(values) = bounds::corners(*bounds);
  }
  else {
    std::fill_n(values, 8 * 3, 0.0f);
  }
}

static bool check_object_vgroup_support_and_warn(const Object *ob,
                                                 const char *op_name,
                                                 ReportList *reports)
{
  if (!BKE_object_supports_vertex_groups(ob)) {
    const char *ob_type_name = "Unknown";
    RNA_enum_name_from_value(rna_enum_object_type_items, ob->type, &ob_type_name);
    BKE_reportf(reports, RPT_ERROR, "%s is not supported for '%s' objects", op_name, ob_type_name);
    return false;
  }
  return true;
}

static bDeformGroup *rna_Object_vgroup_new(Object *ob,
                                           Main *bmain,
                                           ReportList *reports,
                                           const char *name)
{
  if (!check_object_vgroup_support_and_warn(ob, "VertexGroups.new()", reports)) {
    return nullptr;
  }

  bDeformGroup *defgroup = BKE_object_defgroup_add_name(ob, name);

  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);

  return defgroup;
}

static void rna_Object_vgroup_remove(Object *ob,
                                     Main *bmain,
                                     ReportList *reports,
                                     PointerRNA *defgroup_ptr)
{
  if (!check_object_vgroup_support_and_warn(ob, "VertexGroups.remove()", reports)) {
    return;
  }

  bDeformGroup *defgroup = static_cast<bDeformGroup *>(defgroup_ptr->data);
  ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list_mutable(ob);

  if (BLI_findindex(defbase, defgroup) == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "DeformGroup '%s' not in object '%s'",
                defgroup->name,
                ob->id.name + 2);
    return;
  }

  BKE_object_defgroup_remove(ob, defgroup);
  defgroup_ptr->invalidate();

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_GEOM | ND_VERTEX_GROUP, ob->data);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_Object_vgroup_clear(Object *ob, Main *bmain, ReportList *reports)
{
  if (!check_object_vgroup_support_and_warn(ob, "VertexGroups.clear()", reports)) {
    return;
  }

  BKE_object_defgroup_remove_all(ob);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_GEOM | ND_VERTEX_GROUP, ob->data);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_VertexGroup_vertex_add(ID *id,
                                       bDeformGroup *def,
                                       ReportList *reports,
                                       const int *index,
                                       int index_num,
                                       float weight,
                                       int assignmode)
{
  Object *ob = reinterpret_cast<Object *>(id);

  if (BKE_object_is_in_editmode_vgroup(ob)) {
    BKE_report(
        reports, RPT_ERROR, "VertexGroup.add(): cannot be called while object is in edit mode");
    return;
  }

  while (index_num--) {
    /* XXX: not efficient calling within loop. */
    ed::object::vgroup_vert_add(ob, def, *index++, weight, assignmode);
  }

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GEOM | ND_DATA, ob->data);
}

static void rna_VertexGroup_vertex_remove(
    ID *id, bDeformGroup *dg, ReportList *reports, const int *indices, int index_num)
{
  Object *ob = reinterpret_cast<Object *>(id);

  if (BKE_object_is_in_editmode_vgroup(ob)) {
    BKE_report(
        reports, RPT_ERROR, "VertexGroup.remove(): cannot be called while object is in edit mode");
    return;
  }

  /* Sanity check first (all indices need to be in bounds). */
  MDeformVert *dvert = nullptr;
  int tot;
  BKE_object_defgroup_array_get(ob->data, &dvert, &tot);
  for (int i = 0; i < index_num; i++) {
    const int index = indices[i];
    if ((index < 0) || (index >= tot)) {
      BKE_reportf(
          reports,
          RPT_ERROR,
          "VertexGroup.remove(): list contains invalid index %i (expected between 0 and %i)",
          index,
          tot);
      return;
    }
  }

  /* All indices good, now remove. */
  for (int i = 0; i < index_num; i++) {
    ed::object::vgroup_vert_remove(ob, dg, indices[i]);
  }

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GEOM | ND_DATA, ob->data);
}

static float rna_VertexGroup_weight(ID *id, bDeformGroup *dg, ReportList *reports, int index)
{
  float weight = ed::object::vgroup_vert_weight(reinterpret_cast<Object *>(id), dg, index);

  if (weight < 0) {
    BKE_report(reports, RPT_ERROR, "Vertex not in group");
  }
  return weight;
}

/* generic poll functions */
bool rna_Lattice_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_LATTICE;
}

bool rna_Curve_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_CURVES_LEGACY;
}

bool rna_Armature_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_ARMATURE;
}

bool rna_Mesh_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_MESH;
}

bool rna_Camera_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_CAMERA;
}

bool rna_Light_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type == OB_LAMP;
}

bool rna_Object_use_dynamic_topology_sculpting_get(PointerRNA *ptr)
{
  return BKE_object_sculpt_use_dyntopo(reinterpret_cast<Object *>(ptr->owner_id));
}

static void rna_object_lineart_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ptr->owner_id);
}

static std::optional<std::string> rna_ObjectLineArt_path(const PointerRNA * /*ptr*/)
{
  return "lineart";
}

static bool mesh_symmetry_get_common(PointerRNA *ptr, const eMeshSymmetryType sym)
{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (ob->type != OB_MESH) {
    return false;
  }

  const Mesh *mesh = id_cast<Mesh *>(ob->data);
  return mesh->symmetry & sym;
}

static bool rna_Object_mesh_symmetry_x_get(PointerRNA *ptr)
{
  return mesh_symmetry_get_common(ptr, ME_SYMMETRY_X);
}

static bool rna_Object_mesh_symmetry_y_get(PointerRNA *ptr)
{
  return mesh_symmetry_get_common(ptr, ME_SYMMETRY_Y);
}

static bool rna_Object_mesh_symmetry_z_get(PointerRNA *ptr)
{
  return mesh_symmetry_get_common(ptr, ME_SYMMETRY_Z);
}

static void mesh_symmetry_set_common(PointerRNA *ptr,
                                     const bool value,
                                     const eMeshSymmetryType sym)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (ob->type != OB_MESH) {
    return;
  }

  Mesh *mesh = id_cast<Mesh *>(ob->data);
  if (value) {
    mesh->symmetry |= sym;
  }
  else {
    mesh->symmetry &= ~sym;
  }
}

static void rna_Object_mesh_symmetry_x_set(PointerRNA *ptr, bool value)
{
  mesh_symmetry_set_common(ptr, value, ME_SYMMETRY_X);
}

static void rna_Object_mesh_symmetry_y_set(PointerRNA *ptr, bool value)
{
  mesh_symmetry_set_common(ptr, value, ME_SYMMETRY_Y);
}

static void rna_Object_mesh_symmetry_z_set(PointerRNA *ptr, bool value)
{
  mesh_symmetry_set_common(ptr, value, ME_SYMMETRY_Z);
}

static int rna_Object_mesh_symmetry_yz_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  if (ob->type != OB_MESH) {
    return 0;
  }

  const Mesh *mesh = id_cast<Mesh *>(ob->data);
  if (ob->mode == OB_MODE_WEIGHT_PAINT && mesh->editflag & ME_EDIT_MIRROR_VERTEX_GROUPS) {
    /* Only X symmetry is available in weight-paint mode. */
    return 0;
  }

  return PROP_EDITABLE;
}

void rna_Object_lightgroup_get(PointerRNA *ptr, char *value)
{
  const LightgroupMembership *lgm = (reinterpret_cast<Object *>(ptr->owner_id))->lightgroup;
  char value_buf[sizeof(lgm->name)];
  int len = BKE_lightgroup_membership_get(lgm, value_buf);
  memcpy(value, value_buf, len + 1);
}

int rna_Object_lightgroup_length(PointerRNA *ptr)
{
  const LightgroupMembership *lgm = (reinterpret_cast<Object *>(ptr->owner_id))->lightgroup;
  return BKE_lightgroup_membership_length(lgm);
}

void rna_Object_lightgroup_set(PointerRNA *ptr, const char *value)
{
  BKE_lightgroup_membership_set(&(reinterpret_cast<Object *>(ptr->owner_id))->lightgroup, value);
}

static PointerRNA rna_Object_light_linking_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_ObjectLightLinking, ptr->data);
}

static std::optional<std::string> rna_ObjectLightLinking_path(const PointerRNA * /*ptr*/)
{
  return "light_linking";
}

bool rna_Object_light_linking_override_apply(Main *bmain,
                                             RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  /* NOTE: Here:
   *   - `dst` is the new, being updated liboverride data, which is a clean copy from the linked
   *     reference data.
   *   - `src` is the old, stored liboverride data, which is the source to copy overridden data
   *     from.
   */

  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_storage = &rnaapply_ctx.ptr_storage;
  const int len_dst = rnaapply_ctx.len_src;
  const int len_src = rnaapply_ctx.len_src;
  const int len_storage = rnaapply_ctx.len_storage;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(len_dst == len_src && (!ptr_storage || len_dst == len_storage) && len_dst == 0);
  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_REPLACE,
                 "Unsupported RNA override operation on object light linking pointer");
  UNUSED_VARS_NDEBUG(ptr_storage, len_dst, len_src, len_storage, opop);

  /* LightLinking is a special case, since you cannot edit/replace it, it's either existent or not.
   * Further more, when a light-linking is added to the linked reference later on, the one created
   * for the liboverride needs to be 'merged', such that its overridable data is kept. */
  Object *ob_dst = id_cast<Object *>(ptr_dst->owner_id);
  Object *ob_src = id_cast<Object *>(ptr_src->owner_id);

  if (ob_dst->light_linking == nullptr && ob_src->light_linking == nullptr) {
    /* Nothing to do. */
    return false;
  }

  if (ob_dst->light_linking == nullptr && ob_src->light_linking != nullptr) {
    /* Copy light linking data from previous liboverride data into final liboverride one. */
    BKE_light_linking_copy(ob_dst, ob_src, 0);
    return true;
  }
  else if (ob_dst->light_linking != nullptr && ob_src->light_linking == nullptr) {
    /* Override has cleared/removed light linking data from its reference. */
    BKE_light_linking_delete(ob_dst, 0);
    return true;
  }
  else {
    BLI_assert(ob_dst->light_linking != nullptr && ob_src->light_linking != nullptr);
    /* Override had to create a light linking data, but now its reference also has one, need to
     * merge them by keeping the overridable data from the liboverride, while using the light
     * linking of the reference.
     *
     * Note that this case will not be encountered when the linked reference data already had
     * light linking data, since there will be no operation for the light linking pointer itself
     * then, only potentially for its internal overridable data (collections...). */

    /* For these collections, only replace linked data with previously defined liboverride data if
     * the latter is non-null. Otherwise, assume that the previously defined liboverride data
     * property was 'unset', and can be replaced by the linked reference value. */
    if (ob_src->light_linking->receiver_collection != nullptr) {
      id_us_min(id_cast<ID *>(ob_dst->light_linking->receiver_collection));
      ob_dst->light_linking->receiver_collection = ob_src->light_linking->receiver_collection;
      id_us_plus(id_cast<ID *>(ob_dst->light_linking->receiver_collection));
    }
    if (ob_src->light_linking->blocker_collection != nullptr) {
      id_us_min(id_cast<ID *>(ob_dst->light_linking->blocker_collection));
      ob_dst->light_linking->blocker_collection = ob_src->light_linking->blocker_collection;
      id_us_plus(id_cast<ID *>(ob_dst->light_linking->blocker_collection));
    }

    /* Note: LightLinking runtime data is currently set by depsgraph evaluation, so no need to
     * handle them here. */
  }

  if (bmain) {
    DEG_id_tag_update_ex(bmain, &ob_dst->id, ID_RECALC_SHADING);
    DEG_relations_tag_update(bmain);
    WM_main_add_notifier(bmain, NC_OBJECT | ND_DRAW, &ob_dst->id);
  }
  return true;
}

static PointerRNA rna_LightLinking_receiver_collection_get(PointerRNA *ptr)
{
  Object *object = reinterpret_cast<Object *>(ptr->owner_id);
  PointerRNA collection_ptr = RNA_id_pointer_create(
      reinterpret_cast<ID *>(BKE_light_linking_collection_get(object, LIGHT_LINKING_RECEIVER)));
  return collection_ptr;
}

static void rna_LightLinking_receiver_collection_set(PointerRNA *ptr,
                                                     PointerRNA value,
                                                     ReportList * /*reports*/)
{
  Object *object = reinterpret_cast<Object *>(ptr->owner_id);
  Collection *new_collection = static_cast<Collection *>(value.data);

  BKE_light_linking_collection_assign_only(object, new_collection, LIGHT_LINKING_RECEIVER);
}

static PointerRNA rna_LightLinking_blocker_collection_get(PointerRNA *ptr)
{
  Object *object = reinterpret_cast<Object *>(ptr->owner_id);
  PointerRNA collection_ptr = RNA_id_pointer_create(
      reinterpret_cast<ID *>(BKE_light_linking_collection_get(object, LIGHT_LINKING_BLOCKER)));
  return collection_ptr;
}

static void rna_LightLinking_blocker_collection_set(PointerRNA *ptr,
                                                    PointerRNA value,
                                                    ReportList * /*reports*/)
{
  Object *object = reinterpret_cast<Object *>(ptr->owner_id);
  Collection *new_collection = static_cast<Collection *>(value.data);

  BKE_light_linking_collection_assign_only(object, new_collection, LIGHT_LINKING_BLOCKER);
}

static void rna_LightLinking_collection_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_SHADING);

  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ptr->owner_id);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_vertex_group(BlenderRNA *brna)
{
  static const EnumPropertyItem assign_mode_items[] = {
      {WEIGHT_REPLACE, "REPLACE", 0, "Replace", "Replace"},
      {WEIGHT_ADD, "ADD", 0, "Add", "Add"},
      {WEIGHT_SUBTRACT, "SUBTRACT", 0, "Subtract", "Subtract"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VertexGroup");
  srna.sdna("bDeformGroup")
      .label("Vertex Group")
      .description("Group of vertices, used for armature deform and other purposes")
      .icon(ICON_GROUP_VERTEX);

  srna.add_string("name")
      .label("Name")
      .description("Vertex group name")
      .name_property()
      .funcs(nullptr, nullptr, "rna_VertexGroup_name_set")
      /* update data because modifiers may use #24761. */
      .update(NC_GEOM | ND_DATA | NA_RENAME, "rna_Object_internal_update_data_dependency");

  srna.add_bool("lock_weight")
      .label("")
      .description("Maintain the relative weights for the group")
      .sdna("flag")
      /* update data because modifiers may use #24761. */
      .update(NC_GEOM | ND_DATA | NA_RENAME, "rna_Object_internal_update_data");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_VertexGroup_index_get")
      .label("Index")
      .description("Index number of the vertex group");

  rna::FunctionBuilder func = srna.add_function("add", "rna_VertexGroup_vertex_add");
  func.description("Add vertices to the group").use_reports().use_self_id();
  /* TODO: see how array size of 0 works, this shouldn't be used. */
  func.add_int_array("index", 1)
      .dynamic()
      .label("")
      .description("List of indices")
      .soft_range(0, 0)
      .required();
  func.add_float("weight")
      .label("")
      .description("Vertex weight")
      .range(0.0f, 1.0f)
      .step(1)
      .required();
  func.add_enum("type")
      .label("")
      .description("Vertex assign mode")
      .items(assign_mode_items)
      .required();

  func = srna.add_function("remove", "rna_VertexGroup_vertex_remove");
  func.description("Remove vertices from the group").use_reports().use_self_id();
  /* TODO: see how array size of 0 works, this shouldn't be used. */
  func.add_int_array("index", 1)
      .dynamic()
      .label("")
      .description("List of indices")
      .soft_range(0, 0)
      .required();

  func = srna.add_function("weight", "rna_VertexGroup_weight");
  func.description("Get a vertex weight from the group").use_reports().use_self_id();
  func.add_int("index")
      .label("Index")
      .description("The index of the vertex")
      .range(0, INT_MAX)
      .required();
  func.add_float("weight")
      .label("")
      .description("Vertex weight")
      .range(0.0f, 1.0f)
      .step(1)
      .function_return();
}

static void rna_def_material_slot(BlenderRNA *brna)
{
  static const EnumPropertyItem link_items[] = {
      {1, "OBJECT", ICON_OBJECT_DATAMODE, "Object", ""},
      {0, "DATA", ICON_MESH_DATA, "Data", ""},
  };

  /* NOTE: there is no MaterialSlot equivalent in DNA, so the internal
   * pointer data points to ob->mat + index, and we manually implement
   * get/set for the properties. */

  rna::StructBuilder srna = rna::add_struct(brna, "MaterialSlot");
  srna.label("Material Slot").description("Material slot in an object").icon(ICON_MATERIAL_DATA);

  RNA_define_lib_overridable(true);

  /* WARNING! Order is crucial for override to work properly here... :/
   * 'link' must come before material pointer,
   * since it defines where (in object or obdata) that one is set! */
  srna.add_enum("link")
      .items(link_items)
      .funcs("rna_MaterialSlot_link_get", "rna_MaterialSlot_link_set")
      .label("Link")
      .description("Link material to object or the object's data")
      .update(NC_OBJECT | ND_DRAW, "rna_MaterialSlot_update");

  srna.add_pointer("material")
      .struct_type("Material")
      .editable()
      .id_refcount()
      .editable_func("rna_MaterialSlot_material_editable")
      .funcs("rna_MaterialSlot_material_get",
             "rna_MaterialSlot_material_set",
             nullptr,
             "rna_MaterialSlot_material_poll")
      .label("Material")
      .description("Material data-block used by this material slot")
      .update(NC_OBJECT | ND_DRAW, "rna_MaterialSlot_update");

  srna.add_int("slot_index").editable(false).funcs("rna_MaterialSlot_index_get");

  srna.add_string("name")
      .funcs("rna_MaterialSlot_name_get", "rna_MaterialSlot_name_length")
      .label("Name")
      .description("Material slot name")
      .editable(false)
      .override_ignore()
      .overridable_library(false)
      .name_property();

  RNA_define_lib_overridable(false);

  srna.path_func("rna_MaterialSlot_path");
}

static void rna_def_object_constraints(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ObjectConstraints");
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectConstraints");
  srna.sdna("Object").label("Object Constraints").description("Collection of object constraints");

  /* Collection active property */
  srna.add_pointer("active")
      .struct_type("Constraint")
      .funcs("rna_Object_active_constraint_get", "rna_Object_active_constraint_set")
      .editable()
      .label("Active Constraint")
      .description("Active Object constraint");

  /* Constraint collection */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Object_constraints_new");
  func.description("Add a new constraint to this object").use_main();
  /* object to add */
  func.add_enum("type")
      .label("")
      .description("Constraint type to add")
      .items(rna_enum_constraint_type_items)
      .default_value(1)
      .required();
  func.add_string("name").label("").description(
      "Name of the new constraint. If empty, the name of the constraint type is used");
  /* return type */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("New constraint")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Object_constraints_remove");
  func.description("Remove a constraint from this object").use_main().use_reports();
  /* constraint to remove */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("Removed constraint")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("remove_constraints", "rna_Object_constraints_remove_constraints");
  func.description(
          "Remove multiple constraints from this object specified by "
          "indices. If no indices are provided, remove all constraints.")
      .use_main()
      .use_reports();
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The indices of the constraints to remove")
      .range(INT_MIN, INT_MAX)
      .soft_range(0, INT_MAX);

  func = srna.add_function("clear", "rna_Object_constraints_clear");
  func.use_main().description("Remove all constraint from this object");

  func = srna.add_function("move", "rna_Object_constraints_move");
  func.description("Move a constraint to a different position").use_main().use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index to move")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();

  func = srna.add_function("copy", "rna_Object_constraints_copy");
  func.description("Add a new constraint that is a copy of the given one").use_main();
  /* constraint to copy */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("Constraint to copy - may belong to a different object")
      .never_null()
      .required()
      .rna_pointer_ref();
  /* return type */
  func.add_pointer("new_constraint")
      .struct_type("Constraint")
      .label("")
      .description("New constraint")
      .never_null()
      .function_return();
}

/* object.modifiers */
static void rna_def_object_modifiers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  rna::FunctionBuilder func;

  cprop.srna("ObjectModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectModifiers");
  srna.sdna("Object").label("Object Modifiers").description("Collection of object modifiers");

#  if 0
  srna.add_pointer("active")
      .struct_type("EditBone")
      .sdna("act_edbone")
      .editable()
      .label("Active EditBone")
      .description("Armatures active edit bone")
      // .update("rna_Armature_act_editbone_update")
      .funcs(nullptr, "rna_Armature_act_edit_bone_set");

  /* TODO: redraw. */
  // RNA_def_property_collection_active(prop, prop_act);
#  endif

  /* add modifier */
  func = srna.add_function("new", "rna_Object_modifier_new");
  func.use_context().use_reports().description("Add a new modifier");
  func.add_string("name")
      .label("")
      .description("New name for the modifier")
      .default_value("Name")
      .required();
  /* modifier to add */
  func.add_enum("type")
      .label("")
      .description("Modifier type to add")
      .items(rna_enum_object_modifier_type_items)
      .default_value(1)
      .required();
  /* return type */
  func.add_pointer("modifier")
      .struct_type("Modifier")
      .label("")
      .description("Newly created modifier")
      .function_return();

  /* remove modifier */
  func = srna.add_function("remove", "rna_Object_modifier_remove");
  func.use_context().use_reports().description("Remove an existing modifier from the object");
  /* modifier to remove */
  func.add_pointer("modifier")
      .struct_type("Modifier")
      .label("")
      .description("Modifier to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* clear all modifiers */
  func = srna.add_function("clear", "rna_Object_modifier_clear");
  func.use_context().description("Remove all modifiers from the object");

  /* move a modifier */
  func = srna.add_function("move", "rna_Object_modifier_move");
  func.description("Move a modifier to a different position").use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index to move")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();

  /* Active modifier. */
  srna.add_pointer("active")
      .struct_type("Modifier")
      .funcs("rna_Object_active_modifier_get", "rna_Object_active_modifier_set")
      .editable()
      .no_deg_update()
      .overridable_library()
      .label("Active Modifier")
      .description("The active modifier in the list")
      .update(NC_OBJECT | ND_MODIFIER);
}

/* object.shaderfxs */
static void rna_def_object_shaderfxs(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ObjectShaderFx");
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectShaderFx");
  srna.sdna("Object").label("Object Shader Effects").description("Collection of object effects");

  /* add shader_fx */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Object_shaderfx_new");
  func.use_context().use_reports().description("Add a new shader fx");
  func.add_string("name")
      .label("")
      .description("New name for the effect")
      .default_value("Name")
      .required();
  /* shader to add */
  func.add_enum("type")
      .label("")
      .description("Effect type to add")
      .items(rna_enum_object_shaderfx_type_items)
      .default_value(1)
      .required();
  /* return type */
  func.add_pointer("shader_fx")
      .struct_type("ShaderFx")
      .label("")
      .description("Newly created effect")
      .function_return();

  /* remove shader_fx */
  func = srna.add_function("remove", "rna_Object_shaderfx_remove");
  func.use_context().use_reports().description("Remove an existing effect from the object");
  /* shader to remove */
  func.add_pointer("shader_fx")
      .struct_type("ShaderFx")
      .label("")
      .description("Effect to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* clear all shader fx */
  func = srna.add_function("clear", "rna_Object_shaderfx_clear");
  func.use_context().description("Remove all effects from the object");
}

/* object.particle_systems */
static void rna_def_object_particle_systems(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  // FunctionRNA *func;
  // PropertyRNA *parm;

  cprop.srna("ParticleSystems");
  rna::StructBuilder srna = rna::add_struct(brna, "ParticleSystems");
  srna.sdna("Object").label("Particle Systems").description("Collection of particle systems");

  srna.add_pointer("active")
      .struct_type("ParticleSystem")
      .funcs("rna_Object_active_particle_system_get")
      .label("Active Particle System")
      .description("Active particle system being displayed")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_int("active_index", PROP_UNSIGNED)
      .animatable(false)
      .funcs("rna_Object_active_particle_system_index_get",
             "rna_Object_active_particle_system_index_set",
             "rna_Object_active_particle_system_index_range")
      .label("Active Particle System Index")
      .description("Index of active particle system slot")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_particle_update");
}

/* object.vertex_groups */
static void rna_def_object_vertex_groups(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("VertexGroups");
  rna::StructBuilder srna = rna::add_struct(brna, "VertexGroups");
  srna.sdna("Object").label("Vertex Groups").description("Collection of vertex groups");

  srna.add_pointer("active")
      .struct_type("VertexGroup")
      .funcs("rna_Object_active_vertex_group_get", "rna_Object_active_vertex_group_set")
      .editable()
      .label("Active Vertex Group")
      .description("Vertex groups of the object")
      .update(NC_GEOM | ND_DATA, "rna_Object_vertex_groups_update");

  srna.add_int("active_index", PROP_UNSIGNED)
      .animatable(false)
      .funcs("rna_Object_active_vertex_group_index_get",
             "rna_Object_active_vertex_group_index_set",
             "rna_Object_active_vertex_group_index_range")
      .label("Active Vertex Group Index")
      .description("Active index in vertex group array")
      .update(NC_GEOM | ND_DATA, "rna_Object_vertex_groups_update");

  /* vertex groups */ /* add_vertex_group */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Object_vgroup_new");
  func.use_main().use_reports().description("Add vertex group to object");
  func.add_string("name")
      .label("")
      .description("Vertex group name")
      .default_value("Group"); /* optional */
  func.add_pointer("group")
      .struct_type("VertexGroup")
      .label("")
      .description("New vertex group")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Object_vgroup_remove");
  func.use_main().use_reports().description("Delete vertex group from object");
  func.add_pointer("group")
      .struct_type("VertexGroup")
      .label("")
      .description("Vertex group to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_Object_vgroup_clear");
  func.use_main().use_reports().description("Delete all vertex groups from object");
}

static void rna_def_object_display(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectDisplay");
  srna.label("Object Display")
      .description("Object display settings for 3D viewport")
      .sdna("Object")
      .nested(brna, "Object")
      .path_func("rna_ObjectDisplay_path");

  RNA_define_lib_overridable(true);

  srna.add_bool("show_shadows")
      .sdna_negative("dtx", OB_DRAW_NO_SHADOW_CAST)
      .label("Shadow")
      .description("Object cast shadows in the 3D viewport")
      .update(NC_OBJECT | ND_DRAW);

  RNA_define_lib_overridable(false);
}

static void rna_def_object_lineart(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_feature_line_usage_items[] = {
      {OBJECT_LRT_INHERIT, "INHERIT", 0, "Inherit", "Use settings from the parent collection"},
      {OBJECT_LRT_INCLUDE,
       "INCLUDE",
       0,
       "Include",
       "Generate feature lines for this object's data"},
      {OBJECT_LRT_OCCLUSION_ONLY,
       "OCCLUSION_ONLY",
       0,
       "Occlusion Only",
       "Only use the object data to produce occlusion"},
      {OBJECT_LRT_EXCLUDE,
       "EXCLUDE",
       0,
       "Exclude",
       "Don't use this object for Line Art rendering"},
      {OBJECT_LRT_INTERSECTION_ONLY,
       "INTERSECTION_ONLY",
       0,
       "Intersection Only",
       "Only generate intersection lines for this collection"},
      {OBJECT_LRT_NO_INTERSECTION,
       "NO_INTERSECTION",
       0,
       "No Intersection",
       "Include this object but do not generate intersection lines"},
      {OBJECT_LRT_FORCE_INTERSECTION,
       "FORCE_INTERSECTION",
       0,
       "Force Intersection",
       "Generate intersection lines even with objects that disabled intersection"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ObjectLineArt");
  srna.label("Object Line Art")
      .description("Object Line Art settings")
      .sdna("ObjectLineArt")
      .path_func("rna_ObjectLineArt_path");

  RNA_define_lib_overridable(true);

  srna.add_enum("usage")
      .items(prop_feature_line_usage_items)
      .label("Usage")
      .description("How to use this object in Line Art calculation")
      .update("rna_object_lineart_update");

  srna.add_bool("use_crease_override")
      .sdna("flags", OBJECT_LRT_OWN_CREASE)
      .label("Use Crease")
      .description("Use this object's crease setting to overwrite scene global")
      .update("rna_object_lineart_update");

  srna.add_float("crease_threshold", PROP_ANGLE)
      .range(0, DEG2RAD(180.0f))
      .step(0.01f)
      .precision(1)
      .label("Crease")
      .description("Angles smaller than this will be treated as creases")
      .update("rna_object_lineart_update");

  srna.add_bool("use_intersection_priority_override")
      .sdna("flags", OBJECT_LRT_OWN_INTERSECTION_PRIORITY)
      .label("Use Intersection Priority")
      .description("Use this object's intersection priority to override collection setting")
      .update("rna_object_lineart_update");

  srna.add_int("intersection_priority")
      .range(0, 255)
      .label("Intersection Priority")
      .description(
          "The intersection line will be included into the object with the "
          "higher intersection priority value")
      .update(NC_GPENCIL | ND_SHADING, "rna_object_lineart_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_object_visibility(rna::StructBuilder srna)
{
  /* Hide options. */
  srna.add_bool("hide_viewport")
      .sdna("visibility_flag", OB_HIDE_VIEWPORT)
      .label("Disable in Viewports")
      .description("Globally disable in viewports")
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .update(NC_OBJECT | ND_DRAW, "rna_Object_hide_update");

  srna.add_bool("hide_select")
      .sdna("visibility_flag", OB_HIDE_SELECT)
      .animatable(false)
      .label("Disable Selection")
      .description("Disable selection in viewport")
      .icon(ICON_RESTRICT_SELECT_OFF, -1)
      .update(NC_OBJECT | ND_DRAW, "rna_Object_hide_update");

  srna.add_bool("hide_render")
      .sdna("visibility_flag", OB_HIDE_RENDER)
      .label("Disable in Renders")
      .description("Globally disable in renders")
      .icon(ICON_RESTRICT_RENDER_OFF, -1)
      .update(NC_OBJECT | ND_DRAW, "rna_Object_hide_update");

  srna.add_bool("hide_probe_volume")
      .sdna("visibility_flag", OB_HIDE_PROBE_VOLUME)
      .label("Disable in Volume Probes")
      .description("Globally disable in volume probes")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("hide_probe_sphere")
      .sdna("visibility_flag", OB_HIDE_PROBE_CUBEMAP)
      .label("Disable in Spherical Light Probes")
      .description("Globally disable in spherical light probes")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("hide_probe_plane")
      .sdna("visibility_flag", OB_HIDE_PROBE_PLANAR)
      .label("Disable in Planar Light Probes")
      .description("Globally disable in planar light probes")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("hide_surface_pick")
      .sdna("visibility_flag", OB_HIDE_SURFACE_PICK)
      .label("Disable in Surface Picking")
      .description(
          "Disable surface influence during selection, snapping and depth-picking operators. "
          "Usually used to avoid semi-transparent objects to affect scene navigation")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  /* Instancer options. */
  srna.add_bool("show_instancer_for_render")
      .sdna("duplicator_visibility_flag", OB_DUPLI_FLAG_RENDER)
      .label("Render Instancer")
      .description("Make instancer visible when rendering")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_duplicator_visibility_flag_update");

  srna.add_bool("show_instancer_for_viewport")
      .sdna("duplicator_visibility_flag", OB_DUPLI_FLAG_VIEWPORT)
      .label("Display Instancer")
      .description("Make instancer visible in the viewport")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_duplicator_visibility_flag_update");

  /* Ray visibility. */
  srna.add_bool("visible_camera")
      .sdna_negative("visibility_flag", OB_HIDE_CAMERA)
      .label("Camera Visibility")
      .description("Object visibility to camera rays")
      .icon(ICON_INDIRECT_ONLY_OFF, 1)
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_diffuse")
      .sdna_negative("visibility_flag", OB_HIDE_DIFFUSE)
      .label("Diffuse Visibility")
      .description("Object visibility to diffuse rays")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_glossy")
      .sdna_negative("visibility_flag", OB_HIDE_GLOSSY)
      .label("Glossy Visibility")
      .description("Object visibility to glossy rays")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_transmission")
      .sdna_negative("visibility_flag", OB_HIDE_TRANSMISSION)
      .label("Transmission Visibility")
      .description("Object visibility to transmission rays")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_volume_scatter")
      .sdna_negative("visibility_flag", OB_HIDE_VOLUME_SCATTER)
      .label("Volume Scatter Visibility")
      .description("Object visibility to volume scattering rays")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_shadow")
      .sdna_negative("visibility_flag", OB_HIDE_SHADOW)
      .label("Shadow Visibility")
      .description("Object visibility to shadow rays")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  /* Holdout and shadow catcher. */
  srna.add_bool("is_holdout")
      .sdna("visibility_flag", OB_HOLDOUT)
      .label("Holdout")
      .description(
          "Render objects as a holdout or matte, creating a hole in the image with zero alpha, to "
          "fill out in compositing with real footage or another render")
      .icon(ICON_HOLDOUT_OFF, 1)
      .update(NC_OBJECT | ND_DRAW, "rna_Object_hide_update");

  srna.add_bool("is_shadow_catcher")
      .sdna("visibility_flag", OB_SHADOW_CATCHER)
      .label("Shadow Catcher")
      .description(
          "Only render shadows and reflections on this object, for compositing renders into real "
          "footage. Objects with this setting are considered to already exist in the footage, "
          "objects without it are synthetic objects being composited into it.")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  srna.add_bool("visible_raycast")
      .sdna_negative("visibility_flag", OB_HIDE_RAYCAST)
      .label("Raycast Visibility")
      .description(
          "Object visibility to raycast rays. Implicitly false for Blended materials in EEVEE.")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");
}

static void rna_def_object(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem up_items[] = {
      {OB_POSX, "X", 0, "X", ""},
      {OB_POSY, "Y", 0, "Y", ""},
      {OB_POSZ, "Z", 0, "Z", ""},
  };

  static const EnumPropertyItem drawtype_items[] = {
      {OB_BOUNDBOX, "BOUNDS", 0, "Bounds", "Display the bounds of the object"},
      {OB_WIRE, "WIRE", 0, "Wire", "Display the object as a wireframe"},
      {OB_SOLID,
       "SOLID",
       0,
       "Solid",
       "Display the object as a solid (if solid drawing is enabled in the viewport)"},
      {OB_TEXTURE,
       "TEXTURED",
       0,
       "Textured",
       "Display the object with textures (if textures are enabled in the viewport)"},
  };

  static const EnumPropertyItem boundtype_items[] = {
      {OB_BOUND_BOX, "BOX", 0, "Box", "Display bounds as box"},
      {OB_BOUND_SPHERE, "SPHERE", 0, "Sphere", "Display bounds as sphere"},
      {OB_BOUND_CYLINDER, "CYLINDER", 0, "Cylinder", "Display bounds as cylinder"},
      {OB_BOUND_CONE, "CONE", 0, "Cone", "Display bounds as cone"},
      {OB_BOUND_CAPSULE, "CAPSULE", 0, "Capsule", "Display bounds as capsule"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Object", "ID");
  srna.label("Object")
      .description("Object data-block defining an object in a scene")
      .id_refcount(false)
      .icon(ICON_OBJECT_DATA);

  RNA_define_lib_overridable(true);

  srna.add_pointer("data")
      .struct_type("ID")
      .funcs("rna_Object_data_get", "rna_Object_data_set", "rna_Object_data_typef")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .editable()
      .never_unlink()
      .label("Data")
      .description("Object data")
      .update("rna_Object_data_update");

  srna.add_enum("type")
      .sdna("type")
      .items(rna_enum_object_type_items)
      .editable(false)
      .overridable_library(false)
      .label("Type")
      .description("Type of object")
      .translation_context(BLT_I18NCONTEXT_ID_ID);

  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_object_mode_items)
      .editable(false)
      .label("Mode")
      .description("Object interaction mode");

  /* for data access */
  srna.add_float_array("bound_box", {8, 3})
      .editable(false)
      .overridable_library(false)
      .override_no_comparison()
      .funcs("rna_Object_boundbox_get")
      .label("Bounding Box")
      .description(
          "Object's bounding box in object-space coordinates, all values are -1.0 when "
          "not available");

  /* parent */
  srna.add_pointer("parent")
      .funcs(nullptr, "rna_Object_parent_set")
      .editable()
      .id_self_check()
      .override_funcs(nullptr, nullptr, "rna_Object_parent_override_apply")
      .label("Parent")
      .description("Parent object")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_dependency_update");

  srna.add_enum("parent_type")
      .sdna_bitflag("partype")
      .items(parent_type_items)
      .funcs(nullptr, "rna_Object_parent_type_set", "rna_Object_parent_type_itemf")
      .override_funcs(nullptr, nullptr, "rna_Object_parent_type_override_apply")
      .label("Parent Type")
      .description("Type of parent relation")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_dependency_update");

  srna.add_int_array("parent_vertices", 3, PROP_UNSIGNED)
      .sdna("par1")
      .label("Parent Vertices")
      .description("Indices of vertices in case of a vertex parenting relation")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_string("parent_bone")
      .sdna("parsubstr")
      .funcs(nullptr, nullptr, "rna_Object_parent_bone_set")
      .override_funcs(nullptr, nullptr, "rna_Object_parent_bone_override_apply")
      .label("Parent Bone")
      .description("Name of parent bone in case of a bone parenting relation")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_dependency_update");

  srna.add_float("parent_bone_head_tail_factor", PROP_FACTOR)
      .sdna("parent_bone_head_tail_factor")
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .label("Parent Bone Head/Tail")
      .description("Position along the length of bone")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_bool("use_parent_final_indices")
      .sdna("transflag", OB_PARENT_USE_FINAL_INDICES)
      .label("Use Final Indices")
      .description("Use the final evaluated indices rather than the original mesh indices")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_bool("use_camera_lock_parent")
      .sdna("transflag", OB_TRANSFORM_ADJUST_ROOT_PARENT_FOR_VIEW_LOCK)
      .label("Camera Parent Lock")
      .description(
          "View Lock 3D viewport camera transformation affects the object's "
          "parent instead")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  /* Track and Up flags */
  /* XXX: these have been saved here for a bit longer (after old track was removed),
   *      since some other tools still refer to this */
  srna.add_enum("track_axis")
      .sdna("trackflag")
      .items(rna_enum_object_axis_items)
      .label("Track Axis")
      .description(
          "Axis that points in the 'forward' direction (applies to Instance Vertices when "
          "Align to Vertex Normal is enabled)")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_enum("up_axis")
      .sdna("upflag")
      .items(up_items)
      .label("Up Axis")
      .description(
          "Axis that points in the upward direction (applies to Instance Vertices when "
          "Align to Vertex Normal is enabled)")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  /* materials */
  srna.add_collection("material_slots")
      .struct_type("MaterialSlot")
      .override_no_prop_name()
      /* Don't dereference the material slot pointer, it is the slot index encoded in a pointer. */
      .funcs("rna_Object_material_slots_begin",
             "rna_Object_material_slots_next",
             "rna_Object_material_slots_end",
             "rna_Object_material_slots_get",
             "rna_Object_material_slots_length")
      .label("Material Slots")
      .description("Material slots in the object");

  srna.add_pointer("active_material")
      .struct_type("Material")
      .funcs("rna_Object_active_material_get",
             "rna_Object_active_material_set",
             nullptr,
             "rna_MaterialSlot_material_poll")
      .editable()
      .id_refcount()
      .editable_func("rna_Object_active_material_editable")
      .label("Active Material")
      .description("Active material being displayed")
      .update(NC_OBJECT | ND_DRAW, "rna_MaterialSlot_update");

  srna.add_int("active_material_index", PROP_UNSIGNED)
      .sdna("actcol")
      .no_deg_update()
      .animatable(false)
      .funcs("rna_Object_active_material_index_get",
             "rna_Object_active_material_index_set",
             "rna_Object_active_material_index_range")
      .label("Active Material Index")
      .description("Index of active material slot")
      .update(NC_MATERIAL | ND_SHADING_LINKS);

  /* transform */
  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .sdna("loc")
      .editable_item_func("rna_Object_location_editable")
      .label("Location")
      .description("Location of the object")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_float_array("rotation_quaternion", 4, PROP_QUATERNION)
      .sdna("quat")
      .editable_item_func("rna_Object_rotation_4d_editable")
      .label("Quaternion Rotation")
      .description("Rotation in Quaternions")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* XXX: for axis-angle, it would have been nice to have 2 separate fields for UI purposes, but
   * having a single one is better for Keyframing and other property-management situations...
   */
  srna.add_float_array("rotation_axis_angle", 4, PROP_AXISANGLE)
      .funcs("rna_Object_rotation_axis_angle_get", "rna_Object_rotation_axis_angle_set")
      .editable_item_func("rna_Object_rotation_4d_editable")
      .default_value(rna_default_axis_angle)
      .label("Axis-Angle Rotation")
      .description("Angle of Rotation for Axis-Angle rotation representation")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_float_array("rotation_euler", 3, PROP_EULER)
      .sdna("rot")
      .editable_item_func("rna_Object_rotation_euler_editable")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Euler Rotation")
      .description("Rotation in Eulers")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_enum("rotation_mode")
      .sdna("rotmode")
      .items(rna_enum_object_rotation_mode_items)
      .funcs(nullptr, "rna_Object_rotation_mode_set")
      .label("Rotation Mode")
      /* This description is shared by other "rotation_mode" properties. */
      .description("The kind of rotation to apply, values from other rotation modes are not used")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  rna::FunctionBuilder func = srna.add_function("convert_rotation_mode",
                                                "rna_Object_convert_rotation_mode");
  func.description("Changes the rotation mode and converts all animation to match that new mode")
      .use_context();
  func.add_enum("rotation_mode")
      .label("Rotation Mode")
      .description("The rotation mode to change to")
      .items(rna_enum_object_rotation_mode_items)
      .default_value(ROT_MODE_XYZ)
      .required();
  func.add_bool("bake").label("Bake").description(
      "Insert a key on every frame to ensure interpolation is preserved");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .proportional()
      .editable_item_func("rna_Object_scale_editable")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .label("Scale")
      .description("Scaling of the object")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_float_array("dimensions", 3, PROP_XYZ_LENGTH)
      /* Only as convenient helper for py API, and conflicts with animating scale. */
      .animatable(false)
      .override_no_comparison()
      .overridable_library(false)
      .funcs("rna_Object_dimensions_get", "rna_Object_dimensions_set")
      .soft_range(0.0f, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Dimensions")
      .description(
          "Absolute bounding box dimensions of the object.\n"
          "Warning: Assigning to it or its members multiple consecutive times "
          "will not work correctly, as this needs up-to-date evaluated data")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* delta transforms */
  srna.add_float_array("delta_location", 3, PROP_TRANSLATION)
      .sdna("dloc")
      .label("Delta Location")
      .description("Extra translation added to the location of the object")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_float_array("delta_rotation_euler", 3, PROP_EULER)
      .sdna("drot")
      .label("Delta Rotation (Euler)")
      .description(
          "Extra rotation added to the rotation of the object (when using Euler rotations)")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  prop = srna.add_float_array("delta_rotation_quaternion", 4, PROP_QUATERNION)
             .sdna("dquat")
             .label("Delta Rotation (Quaternion)")
             .description(
                 "Extra rotation added to the rotation of the object (when using Quaternion "
                 "rotations)")
             .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

#  if 0 /* XXX not supported well yet... */
  prop = srna.add_float_array("delta_rotation_axis_angle", 4, PROP_AXISANGLE)
      /* FIXME: this is not a single field any more! (drotAxis and drotAngle) */
      .sdna("dquat")
      .default_value(rna_default_axis_angle)
      .label("Delta Rotation (Axis Angle)")
      .description("Extra rotation added to the rotation of the object (when using Axis-Angle rotations)")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");
#  endif

  srna.add_float_array("delta_scale", 3, PROP_XYZ)
      .sdna("dscale")
      .proportional()
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .label("Delta Scale")
      .description("Extra scaling added to the scale of the object")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* transform locks */
  srna.add_bool_array("lock_location", 3)
      .sdna_bitset("protectflag", OB_LOCK_LOCX)
      .label("Lock Location")
      .description("Lock editing of location when transforming")
      .icon(ICON_UNLOCKED, 1)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_bool_array("lock_rotation", 3)
      .sdna_bitset("protectflag", OB_LOCK_ROTX)
      .label("Lock Rotation")
      .description("Lock editing of rotation when transforming")
      .icon(ICON_UNLOCKED, 1)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* XXX this is sub-optimal - it really should be included above,
   *     but due to technical reasons we can't do this! */
  srna.add_bool("lock_rotation_w")
      .sdna("protectflag", OB_LOCK_ROTW)
      .icon(ICON_UNLOCKED, 1)
      .label("Lock Rotation (4D Angle)")
      .description(
          "Lock editing of 'angle' component of four-component rotations when transforming");
  /* XXX this needs a better name */
  srna.add_bool("lock_rotations_4d")
      .sdna("protectflag", OB_LOCK_ROT4D)
      .label("Lock Rotations (4D)")
      .description(
          "Lock editing of four component rotations by components (instead of as Eulers)");

  srna.add_bool_array("lock_scale", 3)
      .sdna_bitset("protectflag", OB_LOCK_SCALEX)
      .label("Lock Scale")
      .description("Lock editing of scale when transforming")
      .icon(ICON_UNLOCKED, 1)
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* matrix */
  srna.add_float_array("matrix_world", {4, 4}, PROP_MATRIX)
      .animatable(false)
      .override_no_comparison()
      .overridable_library(false)
      .funcs("rna_Object_matrix_world_get", "rna_Object_matrix_world_set")
      .label("Matrix World")
      .description("Worldspace transformation matrix")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_matrix_world_update");

  srna.add_float_array("matrix_local", {4, 4}, PROP_MATRIX)
      .animatable(false)
      .override_no_comparison()
      .overridable_library(false)
      .label("Local Matrix")
      .description(
          "Parent relative transformation matrix.\n"
          "Warning: Only takes into account object parenting, so e.g. in case of bone parenting "
          "you get a matrix relative to the Armature object, not to the actual parent bone")
      .funcs("rna_Object_matrix_local_get", "rna_Object_matrix_local_set")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  srna.add_float_array("matrix_basis", {4, 4}, PROP_MATRIX)
      .animatable(false)
      .override_no_comparison()
      .overridable_library(false)
      .label("Input Matrix")
      .description(
          "Matrix access to location, rotation and scale (including deltas), "
          "before constraints and parenting are applied")
      .funcs("rna_Object_matrix_basis_get", "rna_Object_matrix_basis_set")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* Parent_inverse. */
  srna.add_float_array("matrix_parent_inverse", {4, 4}, PROP_MATRIX)
      .sdna("parentinv")
      .label("Parent Inverse Matrix")
      .description("Inverse of object's parent matrix at time of parenting")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Object_internal_update");

  /* modifiers */
  prop = srna.add_collection("modifiers")
             .struct_type("Modifier")
             .label("Modifiers")
             .description("Modifiers affecting the geometric data of the object")
             .override_funcs(nullptr, nullptr, "rna_Object_modifiers_override_apply")
             .override_library_insertion();
  rna_def_object_modifiers(brna, prop);

  /* Shader FX. */
  prop = srna.add_collection("shader_effects")
             .sdna("shader_fx")
             .struct_type("ShaderFx")
             .label("Shader Effects")
             .description("Effects affecting display of object");
  RNA_define_lib_overridable(false);
  rna_def_object_shaderfxs(brna, prop);
  RNA_define_lib_overridable(true);

  /* constraints */
  prop = srna.add_collection("constraints")
             .struct_type("Constraint")
             .override_library_insertion()
             .label("Constraints")
             .description("Constraints affecting the transformation of the object")
             .override_funcs(nullptr, nullptr, "rna_Object_constraints_override_apply");
#  if 0
  rna::CollectionPropertyBuilder(prop).funcs(nullptr,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             "constraints__add",
                                             "constraints__remove");
#  endif
  rna_def_object_constraints(brna, prop);

  /* vertex groups */
  prop = srna.add_collection("vertex_groups")
             .funcs("rna_Object_vertex_groups_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("VertexGroup")
             .overridable_library(false)
             .label("Vertex Groups")
             .description("Vertex groups of the object");
  rna_def_object_vertex_groups(brna, prop);

  /* empty */
  srna.add_enum("empty_display_type")
      .sdna("empty_drawtype")
      .items(rna_enum_object_empty_drawtype_items)
      .funcs(nullptr, "rna_Object_empty_display_type_set")
      .label("Empty Display Type")
      .description("Viewport display style for empties")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("empty_display_size", PROP_DISTANCE)
      .sdna("empty_drawsize")
      .range(0.0001f, 1000.0f)
      .soft_range(0.01, 100)
      .step(1)
      .precision(2)
      .label("Empty Display Size")
      .description("Size of display for empties in the viewport")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float_array("empty_image_offset", 2)
      .sdna("ima_ofs")
      .label("Origin Offset")
      .description("Origin offset distance")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1f)
      .precision(2)
      .update(NC_OBJECT | ND_DRAW);

  srna.add_pointer("image_user")
      .never_null()
      .sdna("iuser")
      .label("Image User")
      .description("Parameters defining which layer, pass and frame of the image is displayed")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("empty_image_depth")
      .items(rna_enum_object_empty_image_depth_items)
      .label("Empty Image Depth")
      .description("Determine which other objects will occlude the image")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_empty_image_perspective")
      .sdna_negative("empty_image_visibility_flag", OB_EMPTY_IMAGE_HIDE_PERSPECTIVE)
      .label("Display in Perspective Mode")
      .description("Display image in perspective mode")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_empty_image_orthographic")
      .sdna_negative("empty_image_visibility_flag", OB_EMPTY_IMAGE_HIDE_ORTHOGRAPHIC)
      .label("Display in Orthographic Mode")
      .description("Display image in orthographic mode")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_empty_image_only_axis_aligned")
      .sdna("empty_image_visibility_flag", OB_EMPTY_IMAGE_HIDE_NON_AXIS_ALIGNED)
      .label("Display Only Axis Aligned")
      .description("Only display the image when it is aligned with the view axis")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_empty_image_alpha")
      .sdna("empty_image_flag", OB_EMPTY_IMAGE_USE_ALPHA_BLEND)
      .label("Use Alpha")
      .description("Use alpha blending instead of alpha test (can produce sorting artifacts)")
      .update(NC_OBJECT | ND_DRAW);

  static const EnumPropertyItem prop_empty_image_side_items[] = {
      {0, "DOUBLE_SIDED", 0, "Both", ""},
      {OB_EMPTY_IMAGE_HIDE_BACK, "FRONT", 0, "Front", ""},
      {OB_EMPTY_IMAGE_HIDE_FRONT, "BACK", 0, "Back", ""},
  };
  srna.add_enum("empty_image_side")
      .sdna_bitflag("empty_image_visibility_flag")
      .items(prop_empty_image_side_items)
      .label("Empty Image Side")
      .description("Show front/back side")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("add_rest_position_attribute")
      .sdna("modifier_flag", OB_MODIFIER_FLAG_ADD_REST_POSITION)
      .label("Add Rest Position")
      .description(
          "Add a \"rest_position\" attribute that is a copy of the position "
          "attribute before shape keys and modifiers are evaluated")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_data");

  /* render */
  srna.add_int("pass_index", PROP_UNSIGNED)
      .sdna("index")
      .label("Pass Index")
      .description("Index number for the \"Object Index\" render pass")
      .update(NC_OBJECT, "rna_Object_internal_update_draw");

  srna.add_float_array("color", 4, PROP_COLOR)
      .label("Color")
      .description("Object color and alpha, used when the Object Color mode is enabled")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  /* physics */
  srna.add_pointer("field")
      .sdna("pd")
      .struct_type("FieldSettings")
      .funcs("rna_Object_field_get")
      .label("Field Settings")
      .description("Settings for using the object as a field in physics simulation");

  srna.add_pointer("collision")
      .sdna("pd")
      .struct_type("CollisionSettings")
      .funcs("rna_Object_collision_get")
      .label("Collision Settings")
      .description("Settings for using the object as a collider in physics simulation");

  srna.add_pointer("soft_body")
      .sdna("soft")
      .struct_type("SoftBodySettings")
      .label("Soft Body Settings")
      .description("Settings for soft body simulation");

  prop = srna.add_collection("particle_systems")
             .sdna("particlesystem")
             .struct_type("ParticleSystem")
             .label("Particle Systems")
             .description("Particle systems emitted from the object");
  rna_def_object_particle_systems(brna, prop);

  srna.add_pointer("rigid_body")
      .sdna("rigidbody_object")
      .struct_type("RigidBodyObject")
      .label("Rigid Body Settings")
      .description("Settings for rigid body simulation");

  srna.add_pointer("rigid_body_constraint")
      .sdna("rigidbody_constraint")
      .struct_type("RigidBodyConstraint")
      .label("Rigid Body Constraint")
      .description("Constraint constraining rigid bodies");

  srna.add_bool("use_simulation_cache")
      .sdna("flag", OB_FLAG_USE_SIMULATION_CACHE)
      .label("Use Simulation Cache")
      .description("Cache frames during simulation nodes playback")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW);

  rna_def_object_visibility(srna);

  /* instancing */
  srna.add_enum("instance_type")
      .sdna_bitflag("transflag")
      .items(instance_items)
      .funcs(nullptr, nullptr, "rna_Object_instance_type_itemf")
      .label("Instance Type")
      .description("If not None, object instancing method to use")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_dependency_update");

  srna.add_bool("use_instance_vertices_rotation")
      .sdna("transflag", OB_DUPLIROT)
      .label("Orient with Normals")
      .description("Rotate instance according to vertex normal")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_instance_faces_scale")
      .sdna("transflag", OB_DUPLIFACES_SCALE)
      .label("Scale to Face Sizes")
      .description("Scale instance based on face size")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_float("instance_faces_scale")
      .sdna("instance_faces_scale")
      .range(0.001f, 10000.0f)
      .label("Instance Faces Scale")
      .description("Scale the face instance objects")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_pointer("instance_collection")
      .struct_type("Collection")
      .sdna("instance_collection")
      .editable()
      .id_refcount()
      .funcs(nullptr, "rna_Object_dup_collection_set")
      .label("Instance Collection")
      .description("Instance an existing collection")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_dependency_update");

  srna.add_bool("is_instancer")
      .sdna("transflag", OB_DUPLI)
      .editable(false)
      .override_no_comparison()
      .overridable_library(false);

  /* drawing */
  srna.add_enum("display_type")
      .sdna("dt")
      .items(drawtype_items)
      .label("Display As")
      .description("How to display object in viewport")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update");

  srna.add_bool("show_bounds")
      .sdna("dtx", OB_DRAWBOUNDOX)
      .label("Display Bounds")
      .description("Display the object's bounds")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("display_bounds_type")
      .sdna("boundtype")
      .items(boundtype_items)
      .label("Display Bounds Type")
      .description("Object boundary display type")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_name")
      .sdna("dtx", OB_DRAWNAME)
      .label("Display Name")
      .description("Display the object's name")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_axis")
      .sdna("dtx", OB_AXIS)
      .label("Display Axes")
      .description("Display the object's origin and axes")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_texture_space")
      .sdna("dtx", OB_TEXSPACE)
      .label("Display Texture Space")
      .description("Display the object's texture space")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_wire")
      .sdna("dtx", OB_DRAWWIRE)
      .label("Display Wire")
      .description("Display the object's wireframe over solid shading")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_all_edges")
      .sdna("dtx", OB_DRAW_ALL_EDGES)
      .label("Display All Edges")
      .description("Display all edges for mesh objects")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_grease_pencil_lights")
      .sdna("dtx", OB_USE_GPENCIL_LIGHTS)
      .default_value(true)
      .label("Use Lights")
      .description("Lights affect Grease Pencil object")
      .update(NC_OBJECT | ND_DRAW, "rna_grease_pencil_update");

  srna.add_bool("show_transparent")
      .sdna("dtx", OB_DRAWTRANSP)
      .label("Display Transparent")
      .description("Display material transparency in the object")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_in_front")
      .sdna("dtx", OB_DRAW_IN_FRONT)
      .label("In Front")
      .description("Make the object display in front of others")
      .update(NC_OBJECT | ND_DRAW, "rna_grease_pencil_update");

  /* pose */
  srna.add_pointer("pose").sdna("pose").struct_type("Pose").label("Pose").description(
      "Current pose for armatures");

  /* shape keys */
  srna.add_bool("show_only_shape_key")
      .sdna("shapeflag", OB_SHAPE_LOCK)
      .label("Solo Active Shape Key")
      .description("Only show the active shape key at full value")
      .icon(ICON_SOLO_OFF, 1)
      .update("rna_Object_internal_update_data");

  srna.add_bool("use_shape_key_edit_mode")
      .sdna("shapeflag", OB_SHAPE_EDIT_MODE)
      .label("Shape Key Edit Mode")
      .description("Display shape keys in edit mode (for meshes only)")
      .icon(ICON_EDITMODE_HLT)
      .update("rna_Object_internal_update_data");

  srna.add_pointer("active_shape_key")
      .struct_type("ShapeKey")
      .override_ignore()
      .override_no_comparison()
      .overridable_library(false)
      .funcs("rna_Object_active_shape_key_get")
      .label("Active Shape Key")
      .description("Current shape key");

  srna.add_int("active_shape_key_index")
      .sdna("shapenr")
      .animatable(false) /* XXX this is really unpredictable... */
      .funcs("rna_Object_active_shape_key_index_get",
             "rna_Object_active_shape_key_index_set",
             "rna_Object_active_shape_key_index_range")
      .label("Active Shape Key Index")
      .description("Current shape key index")
      .update("rna_Object_active_shape_update");

  /* sculpt */
  srna.add_bool("use_dynamic_topology_sculpting")
      .funcs("rna_Object_use_dynamic_topology_sculpting_get")
      .editable(false)
      .label("Dynamic Topology Sculpting")
      .description(nullptr);

  /* Base Settings */
  srna.add_bool("is_from_instancer")
      .sdna("base_flag", BASE_FROM_DUPLI)
      .label("Base from Instancer")
      .description("Object comes from a instancer")
      .editable(false)
      .override_no_comparison()
      .overridable_library(false);

  srna.add_bool("is_from_set")
      .sdna("base_flag", BASE_FROM_SET)
      .label("Base from Set")
      .description("Object comes from a background set")
      .editable(false)
      .override_no_comparison()
      .overridable_library(false);

  /* Object Display */
  srna.add_pointer("display")
      .never_null()
      .struct_type("ObjectDisplay")
      .funcs("rna_Object_display_get")
      .label("Object Display")
      .description("Object display settings for 3D viewport");

  /* Line Art */
  srna.add_pointer("lineart")
      .never_null()
      .struct_type("ObjectLineArt")
      .label("Line Art")
      .description("Line Art settings for the object");

  /* Mesh Symmetry Settings */

  srna.add_bool("use_mesh_mirror_x")
      .funcs("rna_Object_mesh_symmetry_x_get", "rna_Object_mesh_symmetry_x_set")
      .editable()
      .label("X")
      .description("Enable mesh symmetry in the X axis")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_mesh_mirror_y")
      .funcs("rna_Object_mesh_symmetry_y_get", "rna_Object_mesh_symmetry_y_set")
      .editable()
      .editable_func("rna_Object_mesh_symmetry_yz_editable")
      .label("Y")
      .description("Enable mesh symmetry in the Y axis")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_mesh_mirror_z")
      .funcs("rna_Object_mesh_symmetry_z_get", "rna_Object_mesh_symmetry_z_set")
      .editable()
      .editable_func("rna_Object_mesh_symmetry_yz_editable")
      .label("Z")
      .description("Enable mesh symmetry in the Z axis")
      .update(NC_OBJECT | ND_DRAW);

  /* Lightgroup Membership */
  srna.add_string("lightgroup")
      .funcs(
          "rna_Object_lightgroup_get", "rna_Object_lightgroup_length", "rna_Object_lightgroup_set")
      .editable()
      .label("Lightgroup")
      .description("Lightgroup that the object belongs to")
      .update(NC_OBJECT | ND_DRAW, "rna_Object_internal_update_draw");

  /* Light Linking. */
  srna.add_pointer("light_linking")
      .never_null()
      .struct_type("ObjectLightLinking")
      .funcs("rna_Object_light_linking_get")
      .overridable_library()
      .override_funcs(nullptr, nullptr, "rna_Object_light_linking_override_apply")
      .label("Light Linking")
      .description("Light linking settings");

  /* Shadow terminator. */
  srna.add_float("shadow_terminator_normal_offset", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0, 10)
      .step(0.01f)
      .precision(4)
      .label("Shadow Terminator Normal Offset")
      .description(
          "Offset rays from the surface to reduce shadow terminator artifact on low poly "
          "geometry. "
          "Only affect triangles that are affected by the geometry offset")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("shadow_terminator_geometry_offset", PROP_FACTOR)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Shadow Terminator Geometry Offset")
      .description(
          "Offset rays from the surface to reduce shadow terminator artifact on "
          "low poly geometry. Only affects triangles at grazing angles to light")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("shadow_terminator_shading_offset", PROP_FACTOR)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Shadow Terminator Shading Offset")
      .description(
          "Push the shadow terminator towards the light to hide artifacts on low poly geometry")
      .update(NC_OBJECT | ND_DRAW);

  RNA_define_lib_overridable(false);

  /* anim */
  rna_def_animdata_common(srna);

  rna_def_animviz_common(srna);
  rna_def_motionpath_common(srna);

  RNA_api_object(srna);
}

static void rna_def_object_light_linking(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectLightLinking");
  srna.label("Object Light Linking")
      .sdna("Object")
      .nested(brna, "Object")
      .path_func("rna_ObjectLightLinking_path");

  RNA_define_lib_overridable(true);

  srna.add_pointer("receiver_collection")
      .struct_type("Collection")
      .editable()
      .id_refcount()
      .funcs("rna_LightLinking_receiver_collection_get",
             "rna_LightLinking_receiver_collection_set")
      .label("Receiver Collection")
      .description("Collection which defines light linking relation of this emitter")
      .update(NC_OBJECT | ND_DRAW, "rna_LightLinking_collection_update");

  srna.add_pointer("blocker_collection")
      .struct_type("Collection")
      .editable()
      .id_refcount()
      .funcs("rna_LightLinking_blocker_collection_get", "rna_LightLinking_blocker_collection_set")
      .label("Blocker Collection")
      .description("Collection which defines objects which block light from this emitter")
      .update(NC_OBJECT | ND_DRAW, "rna_LightLinking_collection_update");

  RNA_define_lib_overridable(false);
}

void RNA_def_object(BlenderRNA *brna)
{
  rna_def_object(brna);

  RNA_define_animate_sdna(false);
  rna_def_vertex_group(brna);
  rna_def_material_slot(brna);
  rna_def_object_display(brna);
  rna_def_object_lineart(brna);
  rna_def_object_light_linking(brna);
  RNA_define_animate_sdna(true);
}

}  // namespace blender

#endif
