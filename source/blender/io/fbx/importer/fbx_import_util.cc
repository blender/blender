/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup fbx
 */

#include <algorithm>
#include <cmath>

#include <xxhash.h>

#include "BKE_idprop.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"

#include "BLI_math_base.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"

#include "DNA_key_types.h"
#include "DNA_object_types.h"

#include "fbx_import_util.hh"

#include "CLG_log.h"

namespace blender::io::fbx {

static CLG_LogRef LOG = {"io.fbx"};

void expand_shape_key_range(KeyBlock &block, const float min_weight, const float max_weight)
{
  /* Match the hard limits in ShapeKey RNA. */
  constexpr float hard_min = -10.0f;
  constexpr float hard_max = 10.0f;
  /* Leave room for editing the weight, as the Python importer did. */
  if (min_weight < block.slidermin) {
    block.slidermin = std::max(hard_min, std::floor(2.0f * min_weight));
  }
  if (max_weight > block.slidermax) {
    block.slidermax = std::min(hard_max, std::ceil(2.0f * max_weight));
  }
  if (min_weight < hard_min || max_weight > hard_max) {
    CLOG_WARN(
        &LOG, "Shape key '%s' has weights outside the supported range [-10, 10]", block.name);
  }
}

const char *get_fbx_name(const ufbx_string &name, const char *def)
{
  return name.length > 0 ? name.data : def;
}

bool bake_axes_rotates_object_data(const Object &obj)
{
  return !ELEM(obj.type, OB_CAMERA, OB_LAMP);
}

bool bake_axes_rotates_parent_space(const Object &obj)
{
  return obj.parent != nullptr && obj.partype != PARBONE &&
         bake_axes_rotates_object_data(*obj.parent);
}

void adjust_object_transform(const FbxElementMapping &mapping,
                             const Object &obj,
                             ufbx_transform &xform)
{
  /* Local matrix T*R*S gets a rotation on the left when the space the object is in gets
   * rotated: D for the whole scene, or the baked rotation C for the parent. When the
   * data of the object is rotated by C, it gets inv(C) on the right. */
  if (obj.parent == nullptr) {
    if (mapping.rotate_scene) {
      xform.translation = ufbx_quat_rotate_vec3(mapping.scene_rotation, xform.translation);
      xform.rotation = ufbx_quat_mul(mapping.scene_rotation, xform.rotation);
    }
  }
  else if (mapping.bake_axes && bake_axes_rotates_parent_space(obj)) {
    xform.translation = ufbx_quat_rotate_vec3(mapping.bake_axes_rotation, xform.translation);
    xform.rotation = ufbx_quat_mul(mapping.bake_axes_rotation, xform.rotation);
  }
  if (mapping.bake_axes && bake_axes_rotates_object_data(obj)) {
    ufbx_quat rotation_inv = mapping.bake_axes_rotation;
    rotation_inv.x = -rotation_inv.x;
    rotation_inv.y = -rotation_inv.y;
    rotation_inv.z = -rotation_inv.z;
    xform.rotation = ufbx_quat_mul(xform.rotation, rotation_inv);
    /* C * S * inv(C): the scale axes get permuted. */
    const ufbx_matrix &m = mapping.bake_axes_matrix;
    const ufbx_vec3 scale = xform.scale;
    for (int row = 0; row < 3; row++) {
      xform.scale.v[row] = math::abs(m.cols[0].v[row]) * scale.x +
                           math::abs(m.cols[1].v[row]) * scale.y +
                           math::abs(m.cols[2].v[row]) * scale.z;
    }
  }
}

void matrix_to_m44(const ufbx_matrix &src, float dst[4][4])
{
  dst[0][0] = src.m00;
  dst[1][0] = src.m01;
  dst[2][0] = src.m02;
  dst[3][0] = src.m03;
  dst[0][1] = src.m10;
  dst[1][1] = src.m11;
  dst[2][1] = src.m12;
  dst[3][1] = src.m13;
  dst[0][2] = src.m20;
  dst[1][2] = src.m21;
  dst[2][2] = src.m22;
  dst[3][2] = src.m23;
  dst[0][3] = 0.0f;
  dst[1][3] = 0.0f;
  dst[2][3] = 0.0f;
  dst[3][3] = 1.0f;
}

ufbx_matrix calc_bone_pose_matrix(const ufbx_transform &local_xform,
                                  const ufbx_node &node,
                                  const ufbx_matrix &local_bind_inv_matrix,
                                  const ufbx_matrix *correction)
{
  ufbx_transform xform = local_xform;

  /* For bones that have "ignore parent scale" on them, ufbx helpfully applies global scale to
   * the evaluated transform. However we really need to get local transform without global
   * scale, so undo that. */
  if (node.adjust_post_scale != 1.0) {
    xform.scale.x /= node.adjust_post_scale;
    xform.scale.y /= node.adjust_post_scale;
    xform.scale.z /= node.adjust_post_scale;
  }

  /* Transformed to the bind transform in joint-local space. */
  ufbx_matrix matrix = ufbx_transform_to_matrix(&xform);
  matrix = ufbx_matrix_mul(&local_bind_inv_matrix, &matrix);

  if (correction != nullptr) {
    /* Automatic orientation changes bone local axes while preserving the motion.
     * We need to express the pose transform in the new axes: 1) map from the corrected axes
     * to the original ones, 2) apply the original pose, 3) map back to the corrected axes,
     * or `inverse(correction) * matrix * correction` in matrix terms. */
    const ufbx_matrix correction_inv = ufbx_matrix_invert(correction);
    matrix = ufbx_matrix_mul(&correction_inv, &matrix);
    matrix = ufbx_matrix_mul(&matrix, correction);
  }
  return matrix;
}

void ufbx_matrix_to_obj(const ufbx_matrix &mtx, Object *obj)
{
  float obmat[4][4];
  matrix_to_m44(mtx, obmat);
  BKE_object_apply_mat4(obj, obmat, true, false);
  BKE_object_to_mat4(obj, obj->runtime->object_to_world.ptr());
}

ufbx_matrix camera_light_transform_to_matrix(const ufbx_transform &transform,
                                             const ufbx_node &node)
{
  ufbx_transform local = transform;
  ufbx_transform correction = ufbx_identity_transform;
  if (node.camera || node.light) {
    correction.rotation = node.adjust_post_rotation;
    ufbx_quat inverse = correction.rotation;
    inverse.x = -inverse.x;
    inverse.y = -inverse.y;
    inverse.z = -inverse.z;
    local.rotation = ufbx_quat_mul(local.rotation, inverse);
  }

  /* Apply axis correction to the matrix, including scale. */
  ufbx_matrix matrix = ufbx_transform_to_matrix(&local);
  const ufbx_matrix post = ufbx_transform_to_matrix(&correction);
  matrix = ufbx_matrix_mul(&matrix, &post);
  if (node.parent && (node.parent->camera || node.parent->light)) {
    correction.rotation = node.parent->adjust_post_rotation;
    const ufbx_matrix parent_post = ufbx_transform_to_matrix(&correction);
    const ufbx_matrix parent_inverse = ufbx_matrix_invert(&parent_post);
    matrix = ufbx_matrix_mul(&parent_inverse, &matrix);
  }
  return matrix;
}

void node_matrix_to_obj(const ufbx_node *node, Object *obj, const FbxElementMapping &mapping)
{
  ufbx_matrix local = node->node_depth < 2 ? node->node_to_world : node->node_to_parent;
  if (node->camera || node->light ||
      (node->parent && (node->parent->camera || node->parent->light)))
  {
    local = camera_light_transform_to_matrix(node->local_transform, *node);
    if (node->node_depth < 2 && node->parent) {
      local = ufbx_matrix_mul(&node->parent->node_to_world, &local);
    }
  }
  ufbx_matrix mtx = ufbx_matrix_mul(&local, &node->geometry_to_node);

  /* Handle case of an object parented to a bone: need to set
   * bone as parent, and make transform be at the end of the bone. */
  const ufbx_node *parbone = node->parent;
  if (obj->parent == nullptr && parbone && mapping.node_is_blender_bone.contains(parbone)) {
    Object *arm = mapping.bone_to_armature.lookup_default(parbone, nullptr);
    if (arm != nullptr) {
      if (mapping.node_is_blender_bone.contains(node)) {
        /* The node itself is a "fake bone", in which case parent it to the matching
         * fake bone, and matrix is just what puts transform at the bone tail. */
        parbone = node;
        mtx = ufbx_identity_matrix;
      }
      const ufbx_matrix offset_mtx = mapping.calc_bone_child_offset_matrix(parbone);
      mtx = ufbx_matrix_mul(&offset_mtx, &mtx);

      obj->parent = arm;
      obj->partype = PARBONE;
      STRNCPY_UTF8(obj->parsubstr, mapping.node_to_name.lookup_default(parbone, "").c_str());
    }
  }

  ufbx_matrix_to_obj(mtx, obj);
}

/* For custom property names that are too long, take the prefix and
 * append 7 digit hash of the original full name. */
static StringRef custom_property_name(const StringRef name, char (&buffer)[MAX_IDPROP_NAME])
{
  if (name.size() < MAX_IDPROP_NAME) {
    return name;
  }

  constexpr int suffix_size = 8;
  name.copy_utf8_truncated(MutableCStr(buffer, sizeof(buffer) - suffix_size));
  const size_t prefix_size = strlen(buffer);
  const unsigned int hash = XXH3_64bits(name.data(), name.size()) & 0x0fffffff;
  BLI_snprintf(buffer + prefix_size, sizeof(buffer) - prefix_size, "_%07x", hash);
  return StringRef(buffer);
}

std::string get_custom_property_name(StringRef fbx_name)
{
  char buffer[MAX_IDPROP_NAME];
  return custom_property_name(fbx_name, buffer);
}

static void add_custom_property(IDProperty *group, IDProperty *property)
{
  if (property != nullptr && !IDP_AddToGroup(group, property)) {
    IDP_FreeProperty(property);
  }
}

static void read_ufbx_property(const ufbx_prop &prop, IDProperty *idgroup, bool enums_as_strings)
{
  IDProperty *idprop = nullptr;
  IDPropertyTemplate val = {0};
  char name_buffer[MAX_IDPROP_NAME];
  const StringRef name = custom_property_name(StringRef(prop.name.data, prop.name.length),
                                              name_buffer);

  switch (prop.type) {
    case UFBX_PROP_BOOLEAN:
      val.i = prop.value_int;
      idprop = IDP_New(IDP_BOOLEAN, &val, name);
      break;
    case UFBX_PROP_INTEGER: {
      bool parsed_as_enum = false;
      if (enums_as_strings && (prop.flags & UFBX_PROP_FLAG_VALUE_STR) &&
          (prop.value_str.length > 0))
      {
        /* "Enum" property with integer value, and enum names as `~` separated string. */
        const char *tilde = prop.value_str.data;
        int enum_index = -1;
        while (true) {
          const char *tilde_start = tilde;
          tilde = BLI_strchr_or_end(tilde_start, '~');
          if (tilde == tilde_start) {
            break;
          }
          /* We have an enum value string. */
          enum_index++;
          if (enum_index == prop.value_int) {
            /* Found the needed one. */
            parsed_as_enum = true;
            std::string str_val = StringRef(tilde_start, tilde).trim();
            val.string.str = str_val.c_str();
            val.string.len = str_val.size() + 1; /* .len needs to include null terminator. */
            val.string.subtype = IDP_STRING_SUB_UTF8;
            idprop = IDP_New(IDP_STRING, &val, name);
            break;
          }
          if (tilde[0] == 0) {
            break;
          }
          tilde++;
        }
      }

      if (!parsed_as_enum) {
        val.i = prop.value_int;
        idprop = IDP_New(IDP_INT, &val, name);
      }

    } break;
    case UFBX_PROP_NUMBER:
      val.d = prop.value_real;
      idprop = IDP_New(IDP_DOUBLE, &val, name);
      break;
    case UFBX_PROP_STRING:
      if (name == "UDP3DSMAX") {
        /* 3dsmax user properties are coming as `UDP3DSMAX` property. Parse them
         * as multi-line text, splitting across `=` within each line. */
        const char *line = prop.value_str.data;
        while (true) {
          const char *line_start = line;
          line = BLI_strchr_or_end(line_start, '\n');
          if (line == line_start) {
            break;
          }

          /* We have a line, split it by '=' and trim name/value. */
          const char *eq_pos = line_start;
          while (eq_pos != line && eq_pos[0] != '=') {
            eq_pos++;
          }
          if (eq_pos[0] == '=') {
            const StringRef str_name = custom_property_name(StringRef(line_start, eq_pos).trim(),
                                                            name_buffer);
            std::string str_val = StringRef(eq_pos + 1, line).trim();
            val.string.str = str_val.c_str();
            val.string.len = str_val.size() + 1; /* .len needs to include null terminator. */
            val.string.subtype = IDP_STRING_SUB_UTF8;
            add_custom_property(idgroup, IDP_New(IDP_STRING, &val, str_name));
          }

          if (line[0] == 0) {
            break;
          }
          line++;
        }
      }
      else {
        val.string.str = prop.value_str.data;
        val.string.len = prop.value_str.length + 1; /* .len needs to include null terminator. */
        val.string.subtype = IDP_STRING_SUB_UTF8;
        idprop = IDP_New(IDP_STRING, &val, name);
      }
      break;
    case UFBX_PROP_VECTOR:
    case UFBX_PROP_COLOR:
      val.array.len = 3;
      val.array.type = IDP_DOUBLE;
      idprop = IDP_New(IDP_ARRAY, &val, name);
      {
        double *dst = static_cast<double *>(idprop->data.pointer);
        dst[0] = prop.value_vec3.x;
        dst[1] = prop.value_vec3.y;
        dst[2] = prop.value_vec3.z;
      }
      break;
    case UFBX_PROP_COLOR_WITH_ALPHA:
      val.array.len = 4;
      val.array.type = IDP_DOUBLE;
      idprop = IDP_New(IDP_ARRAY, &val, name);
      {
        double *dst = static_cast<double *>(idprop->data.pointer);
        dst[0] = prop.value_vec4.x;
        dst[1] = prop.value_vec4.y;
        dst[2] = prop.value_vec4.z;
        dst[3] = prop.value_vec4.w;
      }
      break;
    default:
      break;
  }

  add_custom_property(idgroup, idprop);
}

void read_custom_properties(const ufbx_props &props, ID &id, bool enums_as_strings)
{
  for (const ufbx_prop &prop : props.props) {
    if ((prop.flags & UFBX_PROP_FLAG_USER_DEFINED) == 0) {
      continue;
    }
    IDProperty *idgroup = IDP_EnsureProperties(&id);
    read_ufbx_property(prop, idgroup, enums_as_strings);
  }
}

static IDProperty *pchan_EnsureProperties(bPoseChannel &pchan)
{
  if (pchan.prop == nullptr) {
    pchan.prop = bke::idprop::create_group("").release();
  }
  return pchan.prop;
}

void read_custom_properties(const ufbx_props &props, bPoseChannel &pchan, bool enums_as_strings)
{
  for (const ufbx_prop &prop : props.props) {
    if ((prop.flags & UFBX_PROP_FLAG_USER_DEFINED) == 0) {
      continue;
    }
    IDProperty *idgroup = pchan_EnsureProperties(pchan);
    read_ufbx_property(prop, idgroup, enums_as_strings);
  }
}

}  // namespace blender::io::fbx
