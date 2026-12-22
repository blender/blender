/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup fbx
 */

#include <algorithm>

#include "ANIM_action.hh"
#include "ANIM_animdata.hh"

#include "BKE_action.hh"
#include "BKE_fcurve.hh"
#include "BKE_idprop.hh"
#include "BKE_lib_id.hh"
#include "BKE_object_types.hh"

#include "BLI_function_ref.hh"
#include "BLI_linear_allocator.hh"
#include "BLI_map.hh"
#include "BLI_math_axis_angle.hh"
#include "BLI_math_base.hh"
#include "BLI_math_quaternion.hh"
#include "BLI_set.hh"
#include "BLI_string.hh"
#include "BLI_vector.hh"
#include "BLI_vector_set.hh"

#include "DNA_camera_types.h"
#include "DNA_key_types.h"
#include "DNA_light_types.h"
#include "DNA_material_types.h"
#include "DNA_object_types.h"

#include "IO_validate.hh"

#include "fbx_import_anim.hh"
#include "fbx_import_util.hh"

#include "CLG_log.h"

namespace blender::io::fbx {

static CLG_LogRef LOG = {"io.fbx"};

static FCurve *create_fcurve(animrig::Channelbag &channelbag,
                             const animrig::FCurveDescriptor &descriptor,
                             int64_t key_count)
{
  if (!validate::size_fits_in_int(key_count)) {
    CLOG_WARN(&LOG, "Animation curve too large to import, exceeds max int size");
    key_count = 0;
  }
  FCurve &cu = channelbag.fcurve_ensure(nullptr, descriptor);
  BKE_fcurve_bezt_resize(cu, key_count);
  return &cu;
}

static void set_curve_sample(FCurve *curve,
                             int64_t key_index,
                             float time,
                             float value,
                             eBezTriple_Interpolation ipo = BEZT_IPO_LIN)
{
  BLI_assert(key_index >= 0 && key_index < curve->totvert);
  BezTriple &bez = curve->bezt[key_index];
  bez.vec[1][0] = time;
  bez.vec[1][1] = value;
  bez.ipo = ipo;
  bez.f1 = bez.f2 = bez.f3 = BEZT_FLAG_SELECT;
  bez.h1 = bez.h2 = HD_AUTO_ANIM;
}

struct CurveSample {
  double time_sec;
  float value;
};

/* Animation curve of a single non-transform property, or of one channel of
 * a vector property. */
struct PropertyCurve {
  ID *target_id = nullptr;
  std::string rna_path;
  int array_index = 0;
  /* Note: values already converted to Blender values. */
  Vector<CurveSample> samples;
  bool constant_ipo = false;
  /* For shape key weight curves: key block whose slider range should include all the values. */
  KeyBlock *shape_key_block = nullptr;
};

/* All the animated properties of one FBX element. */
struct ElementAnimations {
  const ufbx_element *fbx_elem = nullptr;
  int64_t order = 0;
  /* Object or armature with the transform animation. */
  ID *target_id = nullptr;
  eRotationModes object_rotmode = ROT_MODE_QUAT;
  Vector<const ufbx_anim_prop *> transform_props;
  const FbxBoneScale *inherited_scale = nullptr;
  bool only_inherited_scale = false;
  Vector<PropertyCurve> property_curves;

  bool has_transform() const
  {
    return !transform_props.is_empty();
  }
};

static ID *find_object_data(const FbxElementMapping &mapping,
                            const ufbx_element &element,
                            short object_type)
{
  if (element.instances.count == 0) {
    return nullptr;
  }
  Object *obj = mapping.el_to_object.lookup_default(&element.instances[0]->element, nullptr);
  if (obj == nullptr || obj->type != object_type) {
    return nullptr;
  }
  return obj->data;
}

static const ufbx_anim_curve *find_anim_curve(const ufbx_anim_layer &flayer,
                                              const ufbx_element &element,
                                              const char *prop_name)
{
  const ufbx_anim_prop *fprop = ufbx_find_anim_prop(&flayer, &element, prop_name);
  return fprop ? fprop->anim_value->curves[0] : nullptr;
}

/* Whether all curve values are the same as the statically imported property value. */
static bool samples_match_value(Span<CurveSample> samples, float value)
{
  return std::ranges::all_of(samples, [&](const CurveSample &sample) {
    return math::abs(sample.value - value) <= 1.0e-5f * math::max(1.0f, math::abs(value));
  });
}

/* Adds curves for a property that has the given number of channels, converting FBX values
 * into Blender values. If the static property value is given (pointer to the first channel),
 * curves that do not change it are skipped. Returns the added curves. */
static MutableSpan<PropertyCurve> add_property_curves(Vector<PropertyCurve> &r_curves,
                                                      const ufbx_anim_prop &fprop,
                                                      ID *target_id,
                                                      StringRefNull rna_path,
                                                      int channels,
                                                      const float *static_value,
                                                      FunctionRef<double(double)> convert)
{
  const int64_t first = r_curves.size();
  for (int ch = 0; ch < channels; ch++) {
    const ufbx_anim_curve *input = fprop.anim_value->curves[ch];
    if (input == nullptr) {
      continue;
    }
    PropertyCurve curve;
    curve.target_id = target_id;
    curve.rna_path = rna_path;
    curve.array_index = channels > 1 ? ch : 0;
    for (const ufbx_keyframe &key : input->keyframes) {
      curve.samples.append({key.time, float(convert(key.value))});
    }
    if (static_value != nullptr && samples_match_value(curve.samples, static_value[ch])) {
      continue;
    }
    r_curves.append(std::move(curve));
  }
  return r_curves.as_mutable_span().drop_front(first);
}

static MutableSpan<PropertyCurve> add_property_curves(Vector<PropertyCurve> &r_curves,
                                                      const ufbx_anim_prop &fprop,
                                                      ID *target_id,
                                                      StringRefNull rna_path,
                                                      int channels,
                                                      const float *static_value,
                                                      double scale = 1.0)
{
  return add_property_curves(
      r_curves, fprop, target_id, rna_path, channels, static_value, [&](double v) {
        return v * scale;
      });
}

static void gather_camera_curves(const FbxElementMapping &mapping,
                                 const ufbx_metadata &metadata,
                                 const ufbx_anim_layer &flayer,
                                 const ufbx_anim_prop &fprop,
                                 Vector<PropertyCurve> &r_curves)
{
  const ufbx_camera *fcam = ufbx_as_camera(fprop.element);
  Camera *cam = id_cast<Camera *>(find_object_data(mapping, *fprop.element, OB_CAMERA));
  if (fcam == nullptr || cam == nullptr) {
    return;
  }

  /* Which FOV property drives the focal length (if any), and the film size along it. */
  const ufbx_aperture_mode mode = fcam->aperture_mode;
  const char *fov_name = mode == UFBX_APERTURE_MODE_FOCAL_LENGTH            ? nullptr :
                         mode == UFBX_APERTURE_MODE_HORIZONTAL_AND_VERTICAL ? "FieldOfViewX" :
                                                                              "FieldOfView";
  const double fov_film_mm = 25.4 * (mode == UFBX_APERTURE_MODE_VERTICAL ? fcam->film_size_inch.y :
                                                                           fcam->film_size_inch.x);
  const double unit_scale = metadata.geometry_scale * metadata.root_scale;

  const StringRefNull name = fprop.prop_name.data;
  if (name == "FocalLength") {
    /* Focal length is used unless camera uses field of view, and that is animated. */
    if (fov_name == nullptr || find_anim_curve(flayer, *fprop.element, fov_name) == nullptr) {
      add_property_curves(r_curves, fprop, &cam->id, "lens", 1, &cam->lens);
    }
  }
  else if (fov_name != nullptr && name == fov_name) {
    add_property_curves(r_curves, fprop, &cam->id, "lens", 1, &cam->lens, [&](double fov) {
      const double half_tan = math::tan(DEG2RAD(fov) * 0.5);
      return half_tan > 0.0 ? fov_film_mm * 0.5 / half_tan : 0.0;
    });
  }
  else if (name == "FocusDistance") {
    /* Animation curves containing camera focus distance have values multiplied by 1000.0 */
    add_property_curves(r_curves,
                        fprop,
                        &cam->id,
                        "dof.focus_distance",
                        1,
                        &cam->dof.focus_distance,
                        unit_scale / 1000.0);
  }
  else if (name == "NearPlane") {
    add_property_curves(r_curves, fprop, &cam->id, "clip_start", 1, &cam->clip_start, unit_scale);
  }
  else if (name == "FarPlane") {
    add_property_curves(r_curves, fprop, &cam->id, "clip_end", 1, &cam->clip_end, unit_scale);
  }
  else if (name == "FilmOffsetX" && fcam->film_size_inch.x > 0.0) {
    /* Blender shift is relative to the sensor width. */
    add_property_curves(
        r_curves, fprop, &cam->id, "shift_x", 1, &cam->shiftx, 1.0 / fcam->film_size_inch.x);
  }
  else if (name == "FilmOffsetY" && fcam->film_size_inch.x > 0.0) {
    add_property_curves(
        r_curves, fprop, &cam->id, "shift_y", 1, &cam->shifty, 1.0 / fcam->film_size_inch.x);
  }
  else if (name == "OrthoZoom") {
    add_property_curves(r_curves, fprop, &cam->id, "ortho_scale", 1, &cam->ortho_scale);
  }
}

static void gather_light_curves(const FbxElementMapping &mapping,
                                const ufbx_anim_layer &flayer,
                                const ufbx_anim_prop &fprop,
                                Vector<PropertyCurve> &r_curves)
{
  const ufbx_light *flight = ufbx_as_light(fprop.element);
  Light *lamp = id_cast<Light *>(find_object_data(mapping, *fprop.element, OB_LAMP));
  if (flight == nullptr || lamp == nullptr) {
    return;
  }

  const StringRefNull name = fprop.prop_name.data;
  if (name == "Color") {
    add_property_curves(r_curves, fprop, &lamp->id, "color", 3, &lamp->r);
  }
  else if (name == "Intensity") {
    /* FBX intensity is in percent. */
    add_property_curves(r_curves, fprop, &lamp->id, "energy", 1, &lamp->energy, 0.01);
  }
  else if ((lamp->type == LA_SPOT) && ELEM(name, "InnerAngle", "OuterAngle")) {
    const ufbx_anim_curve *inner = find_anim_curve(flayer, *fprop.element, "InnerAngle");
    const ufbx_anim_curve *outer = find_anim_curve(flayer, *fprop.element, "OuterAngle");
    if (name == "OuterAngle") {
      add_property_curves(
          r_curves, fprop, &lamp->id, "spot_size", 1, &lamp->spotsize, DEG2RAD(1.0));
    }
    /* Spot blend depends on both angles. Create the curve once, when either inner angle
     * is processed or it is not animated. */
    if (name == "OuterAngle" && inner != nullptr) {
      return;
    }
    Set<double> key_times;
    for (const ufbx_anim_curve *input : {inner, outer}) {
      if (input != nullptr) {
        for (const ufbx_keyframe &key : input->keyframes) {
          key_times.add(key.time);
        }
      }
    }
    PropertyCurve curve;
    curve.target_id = &lamp->id;
    curve.rna_path = "spot_blend";
    for (const double t : key_times) {
      const double inner_angle = ufbx_evaluate_curve(inner, t, flight->inner_angle);
      const double outer_angle = ufbx_evaluate_curve(outer, t, flight->outer_angle);
      const double blend = outer_angle > 0.0 ? 1.0 - inner_angle / outer_angle : 0.0;
      curve.samples.append({t, float(blend)});
    }
    std::ranges::sort(curve.samples, {}, &CurveSample::time_sec);
    if (!samples_match_value(curve.samples, lamp->spotblend)) {
      r_curves.append(std::move(curve));
    }
  }
}

static void gather_visibility_curves(const FbxElementMapping &mapping,
                                     const ufbx_anim_prop &fprop,
                                     Vector<PropertyCurve> &r_curves)
{
  const ufbx_node *fnode = ufbx_as_node(fprop.element);
  Object *obj = mapping.el_to_object.lookup_default(fprop.element, nullptr);
  if (fnode == nullptr || obj == nullptr || mapping.node_is_blender_bone.contains(fnode)) {
    return;
  }
  /* Visible when integer part is not zero, same as ufbx `node->visible` logic. Skip curves that
   * never change the static visibility; these are common in files. */
  const float static_hidden = fnode->visible ? 0.0f : 1.0f;
  auto to_hidden = [](double v) { return int64_t(v) == 0 ? 1.0 : 0.0; };
  for (const char *rna_path : {"hide_viewport", "hide_render"}) {
    for (PropertyCurve &curve :
         add_property_curves(r_curves, fprop, &obj->id, rna_path, 1, &static_hidden, to_hidden))
    {
      curve.constant_ipo = true;
    }
  }
}

static void gather_user_property_curves(const FbxElementMapping &mapping,
                                        const ufbx_anim_prop &fprop,
                                        Vector<PropertyCurve> &r_curves)
{
  /* Find custom property created by static import. This is only done for numeric and
   * vector types, and if custom property import is enabled. */
  const ufbx_node *fnode = ufbx_as_node(fprop.element);
  if (fnode == nullptr) {
    return;
  }
  ID *target_id = nullptr;
  const IDProperty *group = nullptr;
  std::string rna_prefix;
  if (mapping.node_is_blender_bone.contains(fnode)) {
    Object *arm_obj = mapping.bone_to_armature.lookup_default(fnode, nullptr);
    const std::string bone_name = mapping.node_to_name.lookup_default(fnode, "");
    const bPoseChannel *pchan = arm_obj ?
                                    BKE_pose_channel_find_name(arm_obj->pose, bone_name.c_str()) :
                                    nullptr;
    if (pchan == nullptr) {
      return;
    }
    target_id = &arm_obj->id;
    group = pchan->prop;
    rna_prefix = "pose.bones[\"" + BLI_str_escape(bone_name.c_str()) + "\"]";
  }
  else if (Object *obj = mapping.el_to_object.lookup_default(fprop.element, nullptr)) {
    target_id = &obj->id;
    group = obj->id.properties;
  }
  const std::string name = get_custom_property_name(fprop.prop_name.data);
  const IDProperty *idprop = IDP_GetPropertyFromGroup_null(group, name);
  if (idprop == nullptr) {
    return;
  }

  /* Figure out static value to skip curves that never change it. */
  float static_value[3];
  int channels = 1;
  if (idprop->type == IDP_DOUBLE) {
    static_value[0] = float(IDP_double_get(idprop));
  }
  else if (ELEM(idprop->type, IDP_INT, IDP_BOOLEAN)) {
    static_value[0] = float(IDP_int_or_bool_get(idprop));
  }
  else if (idprop->type == IDP_ARRAY && idprop->subtype == IDP_DOUBLE && idprop->len >= 3) {
    channels = 3; /* Only three channels can be animated in FBX. */
    for (int ch = 0; ch < channels; ch++) {
      static_value[ch] = float(IDP_array_double_get(idprop)[ch]);
    }
  }
  else {
    return;
  }

  const std::string rna_path = rna_prefix + "[\"" + BLI_str_escape(name.c_str()) + "\"]";
  const bool is_int = idprop->type != IDP_DOUBLE && idprop->type != IDP_ARRAY;
  for (PropertyCurve &curve : add_property_curves(r_curves,
                                                  fprop,
                                                  target_id,
                                                  rna_path,
                                                  channels,
                                                  static_value,
                                                  [&](double v) {
                                                    /* Same as static import truncation. */
                                                    return is_int ? double(int64_t(v)) : v;
                                                  }))
  {
    curve.constant_ipo = is_int;
  }
}

/* Figures out Blender curves of an animated non-transform property. */
static void gather_property_curves(const FbxElementMapping &mapping,
                                   const ufbx_metadata &metadata,
                                   const ufbx_anim_layer &flayer,
                                   const ufbx_anim_prop &fprop,
                                   Vector<PropertyCurve> &r_curves)
{
  const StringRefNull name = fprop.prop_name.data;
  switch (fprop.element->type) {
    case UFBX_ELEMENT_NODE:
      if (name == "Visibility") {
        gather_visibility_curves(mapping, fprop, r_curves);
      }
      else if (fprop.prop_name.length > 0) {
        const ufbx_prop *prop = ufbx_find_prop(&fprop.element->props, name.c_str());
        if (prop != nullptr && (prop->flags & UFBX_PROP_FLAG_USER_DEFINED) != 0) {
          gather_user_property_curves(mapping, fprop, r_curves);
        }
      }
      break;
    case UFBX_ELEMENT_CAMERA:
      gather_camera_curves(mapping, metadata, flayer, fprop, r_curves);
      break;
    case UFBX_ELEMENT_LIGHT:
      gather_light_curves(mapping, flayer, fprop, r_curves);
      break;
    case UFBX_ELEMENT_MATERIAL:
      if (name == "DiffuseColor") {
        Material *mat = mapping.mat_to_material.lookup_default(
            reinterpret_cast<const ufbx_material *>(fprop.element), nullptr);
        if (mat == nullptr) {
          return;
        }
        add_property_curves(r_curves, fprop, &mat->id, "diffuse_color", 3, nullptr);
        /* Also animate the node tree diffuse color input. */
        if (mat->nodetree != nullptr) {
          add_property_curves(r_curves,
                              fprop,
                              reinterpret_cast<ID *>(mat->nodetree),
                              "nodes[\"Principled BSDF\"].inputs[0].default_value",
                              3,
                              nullptr);
        }
      }
      break;
    default:
      if (name == "DeformPercent") {
        /* Blend shape weight, converted from FBX percent. */
        if (const FbxShapeKey *shape_key = mapping.el_to_shape_key.lookup_ptr(fprop.element)) {
          KeyBlock *block = shape_key->block;
          std::string rna_path = std::string("key_blocks[\"") + BLI_str_escape(block->name) +
                                 "\"].value";
          for (PropertyCurve &curve : add_property_curves(
                   r_curves, fprop, &shape_key->key->id, rna_path, 1, nullptr, 0.01))
          {
            curve.shape_key_block = block;
          }
        }
      }
      break;
  }
}

static bool has_keyframes(const ufbx_anim_prop &prop)
{
  for (const ufbx_anim_curve *curve : prop.anim_value->curves) {
    if (curve && curve->keyframes.count > 0) {
      return true;
    }
  }
  return false;
}

static Vector<ElementAnimations> gather_animated_properties(const FbxElementMapping &mapping,
                                                            const ufbx_metadata &metadata,
                                                            const ufbx_anim_layer &flayer)
{
  int64_t order = 0;
  Map<const ufbx_element *, ElementAnimations> elem_map;
  Vector<PropertyCurve> property_curves;
  for (const ufbx_anim_prop &fprop : flayer.anim_props) {
    if (!has_keyframes(fprop)) {
      continue;
    }
    const bool is_position = STREQ(fprop.prop_name.data, "Lcl Translation");
    const bool is_rotation = STREQ(fprop.prop_name.data, "Lcl Rotation");
    const bool is_scale = STREQ(fprop.prop_name.data, "Lcl Scaling");

    if (!is_position && !is_rotation && !is_scale) {
      /* Non-transform property. */
      property_curves.clear();
      gather_property_curves(mapping, metadata, flayer, fprop, property_curves);
      if (property_curves.is_empty()) {
        continue;
      }
      ElementAnimations &anims = elem_map.lookup_or_add_default(fprop.element);
      anims.fbx_elem = fprop.element;
      anims.order = order++;
      anims.property_curves.extend(property_curves);
      continue;
    }

    /* Animating Bone/Armature/Object transform. */
    const ufbx_node *fnode = ufbx_as_node(fprop.element);
    Object *obj = nullptr;
    if (fnode) {
      obj = mapping.bone_to_armature.lookup_default(fnode, nullptr);
    }
    if (obj == nullptr) {
      obj = mapping.el_to_object.lookup_default(fprop.element, nullptr);
    }
    if (obj == nullptr) {
      continue;
    }
    /* The original animation is in the wrong space for a reparented mesh. */
    if (mapping.meshes_reparented_to_armature.contains(obj)) {
      continue;
    }

    ElementAnimations &anims = elem_map.lookup_or_add_default(fprop.element);
    anims.fbx_elem = fprop.element;
    anims.order = order++;
    anims.target_id = &obj->id;
    anims.object_rotmode = static_cast<eRotationModes>(obj->rotmode);

    anims.transform_props.append(&fprop);
  }

  /* Scaled ancestor can indirectly animate a bone. */
  for (const auto item : mapping.bone_inherited_scale.items()) {
    const ufbx_node *bone = item.key;
    ElementAnimations *anims = elem_map.lookup_ptr(&bone->element);
    for (const ufbx_node *ancestor : item.value.animated_ancestors) {
      const ufbx_anim_prop *prop = ufbx_find_anim_prop(
          &flayer, &ancestor->element, UFBX_Lcl_Scaling);
      if (!prop || !has_keyframes(*prop)) {
        continue;
      }
      if (!anims) {
        anims = &elem_map.lookup_or_add_default(&bone->element);
        anims->fbx_elem = &bone->element;
        anims->order = order + bone->typed_id;
      }
      if (!anims->has_transform()) {
        anims->only_inherited_scale = true;
        anims->target_id = &mapping.bone_to_armature.lookup(bone)->id;
      }
      anims->transform_props.append(prop);
    }
    if (anims) {
      anims->inherited_scale = &item.value;
    }
  }

  /* Sort returned result in the original fbx file order. */
  Vector<ElementAnimations> animations(elem_map.values().begin(), elem_map.values().end());
  std::ranges::sort(animations, [](const ElementAnimations &a, const ElementAnimations &b) {
    return a.order < b.order;
  });
  return animations;
}

static void finalize_curve(FCurve *cu)
{
  if (cu != nullptr) {
    BKE_fcurve_handles_recalc(*cu);
  }
}

static void create_transform_curve_desc(const FbxElementMapping &mapping,
                                        const ElementAnimations &anim,
                                        LinearAllocator<> &curve_name_alloc,
                                        Vector<animrig::FCurveDescriptor> &r_curve_desc)
{
  /* For animated bones, prepend bone path to animation curve path. */
  std::string rna_prefix;
  std::string group_name_str = get_fbx_name(anim.fbx_elem->name);
  const ufbx_node *fnode = ufbx_as_node(anim.fbx_elem);
  const bool is_bone = mapping.node_is_blender_bone.contains(fnode);
  if (is_bone) {
    group_name_str = mapping.node_to_name.lookup_default(fnode, "");
    rna_prefix = std::string("pose.bones[\"") + BLI_str_escape(group_name_str) + "\"].";
  }

  StringRefNull group_name = curve_name_alloc.copy_string(group_name_str);

  StringRefNull rna_position = curve_name_alloc.copy_string(rna_prefix + "location");

  StringRefNull rna_rotation;
  int rot_channels = 3;
  /* Bones are created with quaternion rotation. */
  eRotationModes rot_mode = is_bone ? ROT_MODE_QUAT : anim.object_rotmode;
  switch (rot_mode) {
    case ROT_MODE_QUAT:
      rna_rotation = curve_name_alloc.copy_string(rna_prefix + "rotation_quaternion");
      rot_channels = 4;
      break;
    case ROT_MODE_AXISANGLE:
      rna_rotation = curve_name_alloc.copy_string(rna_prefix + "rotation_axis_angle");
      rot_channels = 4;
      break;
    default:
      rna_rotation = curve_name_alloc.copy_string(rna_prefix + "rotation_euler");
      rot_channels = 3;
      break;
  }

  StringRefNull rna_scale = curve_name_alloc.copy_string(rna_prefix + "scale");

  /* Fill the f-curve descriptors. */
  if (!anim.only_inherited_scale) {
    for (int i = 0; i < 3; i++) {
      r_curve_desc.append({rna_position, i, {}, {}, group_name});
    }
    for (int i = 0; i < rot_channels; i++) {
      r_curve_desc.append({rna_rotation, i, {}, {}, group_name});
    }
  }
  for (int i = 0; i < 3; i++) {
    r_curve_desc.append({rna_scale, i, {}, {}, group_name});
  }
}

static void create_transform_curve_data(const FbxElementMapping &mapping,
                                        const ufbx_anim *fbx_anim,
                                        const ElementAnimations &anim,
                                        const double fps,
                                        const float anim_offset,
                                        FCurve **curves)
{
  const ufbx_node *fnode = ufbx_as_node(anim.fbx_elem);
  ufbx_matrix bone_xform = ufbx_identity_matrix;
  const bool is_bone = mapping.node_is_blender_bone.contains(fnode);
  /* Parent bone length for non-bones parented to a bone. */
  const ufbx_real bone_parent_length = is_bone ? 0.0 :
                                                 mapping.bone_to_length.lookup_default(
                                                     fnode->parent, 0.0);
  if (is_bone) {
    /* Bone transform curves need to be transformed to the bind transform
     * in joint-local space:
     * - Calculate local space bind matrix: inv(parent_bind) * bind
     * - Invert the result; this will be used to transform loc/rot/scale curves. */

    const bool bone_at_scene_root = fnode->node_depth <= 1;
    ufbx_matrix world_to_arm = ufbx_identity_matrix;
    if (!bone_at_scene_root) {
      Object *arm_obj = mapping.bone_to_armature.lookup_default(fnode, nullptr);
      if (arm_obj != nullptr) {
        world_to_arm = mapping.armature_world_to_arm_pose_matrix.lookup_default(
            arm_obj, ufbx_identity_matrix);
      }
    }

    /* Without a bind pose the original local transform is the rest transform. Deriving it
     * from world matrices would include the inverse of the ignored parent scale. */
    if (anim.inherited_scale && !mapping.bone_to_bind_matrix.contains(fnode)) {
      bone_xform = fnode->node_to_parent;
    }
    else {
      bone_xform = mapping.calc_local_bind_matrix(fnode, world_to_arm);
    }
    bone_xform = ufbx_matrix_invert(&bone_xform);
  }

  /* Objects parented to a bone have their transform relative to the bone tail, apply the same
   * offset to the animated transform. */
  bool has_bone_parent_offset = false;
  ufbx_matrix bone_parent_offset = ufbx_identity_matrix;
  if (!is_bone && anim.target_id->id_type() == ID_OB) {
    const Object *obj = reinterpret_cast<const Object *>(anim.target_id);
    if (obj->parent != nullptr && obj->partype == PARBONE && fnode->parent != nullptr &&
        mapping.node_is_blender_bone.contains(fnode->parent))
    {
      has_bone_parent_offset = true;
      bone_parent_offset = mapping.calc_bone_child_offset_matrix(fnode->parent);
    }
  }

  /* Non-bone objects get their transforms adjusted for manual orientation or
   * axis conversion baking. */
  const Object *adjust_object = nullptr;
  if ((mapping.bake_axes || mapping.rotate_scene) && !is_bone &&
      anim.target_id->id_type() == ID_OB)
  {
    adjust_object = reinterpret_cast<const Object *>(anim.target_id);
  }

  int rot_channels = 3;
  /* Bones are created with quaternion rotation. */
  eRotationModes rot_mode = is_bone ? ROT_MODE_QUAT : anim.object_rotmode;
  switch (rot_mode) {
    case ROT_MODE_QUAT:
      rot_channels = 4;
      break;
    case ROT_MODE_AXISANGLE:
      rot_channels = 4;
      break;
    default:
      rot_channels = 3;
      break;
  }

  /* Note: Python importer was always creating all pos/rot/scale curves: "due to all FBX
   * transform magic, we need to add curves for whole loc/rot/scale in any case".
   *
   * Also, we create a full transform keyframe at any point where input pos/rot/scale curves have
   * a keyframe. It should not be needed if we fully imported curves with all their proper
   * handles, but again currently this is to match Python importer behavior. */
  Set<double> unique_key_times;
  for (const ufbx_anim_prop *prop : anim.transform_props) {
    for (const ufbx_anim_curve *curve : prop->anim_value->curves) {
      for (const ufbx_keyframe &key : curve ? curve->keyframes : ufbx_keyframe_list{}) {
        if (key.interpolation == UFBX_INTERPOLATION_CUBIC) {
          /* Hack: force cubic keyframes to be linear, to match Python importer behavior. */
          const_cast<ufbx_keyframe &>(key).interpolation = UFBX_INTERPOLATION_LINEAR;
        }
        unique_key_times.add(key.time);
      }
    }
  }
  Vector<double> sorted_key_times(unique_key_times.begin(), unique_key_times.end());
  std::ranges::sort(sorted_key_times);

  int64_t pos_index = 0;
  int64_t rot_index = pos_index + 3;
  int64_t scale_index = anim.only_inherited_scale ? 0 : rot_index + rot_channels;
  int64_t tot_curves = scale_index + 3;
  int64_t key_count = sorted_key_times.size();
  if (!validate::size_fits_in_int(key_count)) {
    CLOG_WARN(&LOG, "Animation curve too large to import, exceeds max int size");
    key_count = 0;
  }
  for (int64_t i = 0; i < tot_curves; i++) {
    BLI_assert_msg(curves[i], "fbx: animation curve was not created successfully");
    if (curves[i]) {
      BKE_fcurve_bezt_resize(*curves[i], key_count);
    }
  }

  /* Evaluate transforms at all the key times. */
  math::Quaternion quat_prev = math::Quaternion::identity();
  for (int64_t i = 0; i < key_count; i++) {
    double t = sorted_key_times[i];
    float tf = float(t * fps + anim_offset);
    ufbx_transform xform = ufbx_evaluate_transform(fbx_anim, fnode, t);

    /* Camera/light axes must be corrected before applying the bone-parent offset. */
    if (fnode->camera || fnode->light ||
        (fnode->parent && (fnode->parent->camera || fnode->parent->light)))
    {
      const ufbx_matrix matrix = camera_light_transform_to_matrix(xform, *fnode);
      xform = ufbx_matrix_to_transform(&matrix);
    }

    if (is_bone) {
      ufbx_matrix matrix = calc_bone_pose_matrix(
          xform, *fnode, bone_xform, mapping.find_bone_correction(fnode));
      xform = ufbx_matrix_to_transform(&matrix);
      if (anim.inherited_scale) {
        const ufbx_real scale = anim.inherited_scale->evaluate(fbx_anim, t);
        for (ufbx_real &component : xform.scale.v) {
          component *= scale;
        }
      }
    }
    else if (has_bone_parent_offset) {
      ufbx_matrix matrix = ufbx_transform_to_matrix(&xform);
      matrix = ufbx_matrix_mul(&bone_parent_offset, &matrix);
      xform = ufbx_matrix_to_transform(&matrix);
    }
    else {
      /* FBX attaches objects to the bone head, Blender attaches to the tail. */
      xform.translation.y -= bone_parent_length;
    }
    if (adjust_object != nullptr) {
      adjust_object_transform(mapping, *adjust_object, xform);
    }

    set_curve_sample(curves[scale_index + 0], i, tf, float(xform.scale.x));
    set_curve_sample(curves[scale_index + 1], i, tf, float(xform.scale.y));
    set_curve_sample(curves[scale_index + 2], i, tf, float(xform.scale.z));
    if (anim.only_inherited_scale) {
      continue;
    }

    set_curve_sample(curves[pos_index + 0], i, tf, float(xform.translation.x));
    set_curve_sample(curves[pos_index + 1], i, tf, float(xform.translation.y));
    set_curve_sample(curves[pos_index + 2], i, tf, float(xform.translation.z));

    math::Quaternion quat(xform.rotation.w, xform.rotation.x, xform.rotation.y, xform.rotation.z);
    switch (rot_mode) {
      case ROT_MODE_QUAT:
        /* Ensure shortest interpolation path between consecutive quaternions. */
        if (i != 0 && math::dot(quat, quat_prev) < 0.0f) {
          quat = -quat;
        }
        quat_prev = quat;
        set_curve_sample(curves[rot_index + 0], i, tf, quat.w);
        set_curve_sample(curves[rot_index + 1], i, tf, quat.x);
        set_curve_sample(curves[rot_index + 2], i, tf, quat.y);
        set_curve_sample(curves[rot_index + 3], i, tf, quat.z);
        break;
      case ROT_MODE_AXISANGLE: {
        const math::AxisAngle axis_angle = math::to_axis_angle(quat);
        set_curve_sample(curves[rot_index + 0], i, tf, axis_angle.angle().radian());
        set_curve_sample(curves[rot_index + 1], i, tf, axis_angle.axis().x);
        set_curve_sample(curves[rot_index + 2], i, tf, axis_angle.axis().y);
        set_curve_sample(curves[rot_index + 3], i, tf, axis_angle.axis().z);
      } break;
      default: {
        math::EulerXYZ euler = math::to_euler(quat);
        set_curve_sample(curves[rot_index + 0], i, tf, euler.x().radian());
        set_curve_sample(curves[rot_index + 1], i, tf, euler.y().radian());
        set_curve_sample(curves[rot_index + 2], i, tf, euler.z().radian());
      } break;
    }
  }
}

static void create_property_curve(const PropertyCurve &prop_curve,
                                  animrig::Channelbag &channelbag,
                                  const double fps,
                                  const float anim_offset)
{
  FCurve *curve = create_fcurve(
      channelbag, {prop_curve.rna_path, prop_curve.array_index}, prop_curve.samples.size());
  const eBezTriple_Interpolation ipo = prop_curve.constant_ipo ? BEZT_IPO_CONST : BEZT_IPO_LIN;
  KeyBlock *block = prop_curve.shape_key_block;
  float min_value = block ? block->slidermin : 0.0f;
  float max_value = block ? block->slidermax : 0.0f;
  for (int64_t i = 0; i < curve->totvert; i++) {
    const CurveSample &sample = prop_curve.samples[i];
    set_curve_sample(curve, i, float(sample.time_sec * fps + anim_offset), sample.value, ipo);
    min_value = std::min(min_value, sample.value);
    max_value = std::max(max_value, sample.value);
  }
  if (block != nullptr) {
    expand_shape_key_range(*block, min_value, max_value);
  }
  finalize_curve(curve);
}

/* Use FBX animation stack time range as the action's manual frame range, when it differs
 * from the keyframe range. */
static void set_action_frame_range(animrig::Action &action,
                                   const ufbx_anim_stack &fstack,
                                   const double fps,
                                   const float anim_offset)
{
  if (fstack.time_end <= fstack.time_begin) {
    return;
  }

  const float2 key_range = action.get_frame_range_of_keys(false);
  const float range_start = float(fstack.time_begin * fps + anim_offset);
  const float range_end = float(fstack.time_end * fps + anim_offset);
  /* Ignore ranges that do not overlap the keys at all. */
  if (range_start > key_range[1] || range_end < key_range[0]) {
    return;
  }
  constexpr float tolerance = 0.001f;
  if (math::abs(range_start - key_range[0]) < tolerance &&
      math::abs(range_end - key_range[1]) < tolerance)
  {
    return;
  }
  action.flag |= ACT_FRAME_RANGE;
  action.frame_start = range_start;
  action.frame_end = range_end;
}

void import_animations(Main &bmain,
                       const ufbx_scene &fbx,
                       const FbxElementMapping &mapping,
                       const double fps,
                       const float anim_offset)
{
  /* Note: mixing is completely ignored for now, each layer results in an independent set of
   * actions. */
  for (const ufbx_anim_stack *fstack : fbx.anim_stacks) {
    for (const ufbx_anim_layer *flayer : fstack->layers) {
      Vector<ElementAnimations> animations = gather_animated_properties(
          mapping, fbx.metadata, *flayer);
      if (animations.is_empty()) {
        continue;
      }

      /* Create action for this layer. */
      std::string action_name = fstack->name.data;
      if (!STREQ(fstack->name.data, flayer->name.data) && fstack->layers.count != 1) {
        action_name += '|';
        action_name += flayer->name.data;
      }
      animrig::Action &action = animrig::action_add(bmain, action_name);
      id_fake_user_set(&action.id);
      action.layer_keystrip_ensure();
      animrig::StripKeyframeData &strip_data =
          action.layer(0)->strip(0)->data<animrig::StripKeyframeData>(action);

      /* Figure out the set of IDs that are animated. We want to preserve the order
       * of this set to match order of animations inside the FBX file. */
      VectorSet<ID *> animated_ids;
      Map<ID *, Vector<const ElementAnimations *>> id_to_transform_anims;
      Map<ID *, Vector<const PropertyCurve *>> id_to_property_curves;
      for (const ElementAnimations &anim : animations) {
        if (anim.has_transform()) {
          animated_ids.add(anim.target_id);
          id_to_transform_anims.lookup_or_add_default(anim.target_id).append(&anim);
        }
        for (const PropertyCurve &prop_curve : anim.property_curves) {
          animated_ids.add(prop_curve.target_id);
          id_to_property_curves.lookup_or_add_default(prop_curve.target_id).append(&prop_curve);
        }
      }

      /* Create action slots for each animated ID. */
      for (ID *id : animated_ids) {
        /* Create a slot for this ID. */
        BLI_assert(id != nullptr);
        const std::string slot_name = id->name;
        animrig::Slot &slot = action.slot_add_for_id_type(id->id_type());
        action.slot_identifier_define(slot, slot_name);

        /* Assign this action & slot to ID. */
        const AnimData *adt = BKE_animdata_ensure_id(id);
        BLI_assert_msg(adt != nullptr, "fbx: could not create animation data for an ID");
        if (adt->action == nullptr) {
          bool ok = animrig::assign_action(&action, *id);
          BLI_assert_msg(ok, "fbx: could not assign action to ID");
          UNUSED_VARS_NDEBUG(ok);
        }
        if (adt->slot_handle == animrig::Slot::unassigned) {
          animrig::ActionSlotAssignmentResult res = animrig::assign_action_slot(&slot, *id);
          BLI_assert_msg(res == animrig::ActionSlotAssignmentResult::OK,
                         "fbx: failed to assign slot to ID");
          UNUSED_VARS_NDEBUG(res);
        }
        animrig::Channelbag &channelbag = strip_data.channelbag_for_slot_ensure(slot);

        /* Create transform animation curves for this ID. */
        const Vector<const ElementAnimations *> *id_anims_ptr = id_to_transform_anims.lookup_ptr(
            id);
        const Span<const ElementAnimations *> id_anims = id_anims_ptr ?
                                                             id_anims_ptr->as_span() :
                                                             Span<const ElementAnimations *>();
        /* Batch create the transform curves: creating them one by one is not very fast,
         * especially for armatures where many bones often are animated. So first create
         * their descriptors, then create the f-curves in one step, and finally fill their data. */
        Vector<animrig::FCurveDescriptor> curve_desc;
        Vector<int64_t> anim_transform_curve_index(id_anims.size());
        LinearAllocator name_alloc;
        for (const int64_t index : id_anims.index_range()) {
          anim_transform_curve_index[index] = curve_desc.size();
          create_transform_curve_desc(mapping, *id_anims[index], name_alloc, curve_desc);
        }
        Vector<FCurve *> transform_curves;
        if (!curve_desc.is_empty()) {
          transform_curves = channelbag.fcurve_create_many(nullptr, curve_desc.as_span());
        }
        for (const int64_t index : id_anims.index_range()) {
          create_transform_curve_data(mapping,
                                      flayer->anim,
                                      *id_anims[index],
                                      fps,
                                      anim_offset,
                                      transform_curves.data() + anim_transform_curve_index[index]);
        }
        for (FCurve *curve : transform_curves) {
          finalize_curve(curve);
        }

        /* Create other property animation curves for this ID. */
        if (const Vector<const PropertyCurve *> *curves = id_to_property_curves.lookup_ptr(id)) {
          for (const PropertyCurve *curve : *curves) {
            create_property_curve(*curve, channelbag, fps, anim_offset);
          }
        }
      }

      set_action_frame_range(action, *fstack, fps, anim_offset);
    }
  }
}

}  // namespace blender::io::fbx
