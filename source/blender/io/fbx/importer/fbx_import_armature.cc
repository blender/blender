/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup fbx
 */

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

#include "BKE_action.hh"
#include "BKE_armature.hh"
#include "BKE_lib_id.hh"
#include "BKE_object.hh"

#include "BLI_math_rotation_c.hh"
#include "BLI_math_vector.hh"
#include "BLI_stack.hh"
#include "BLI_vector.hh"

#include "DNA_object_types.h"

#include "ED_armature.hh"

#include "IO_fbx.hh"

#include "fbx_import_armature.hh"

namespace blender::io::fbx {

static constexpr float auto_orient_min_length = 1.0e-5f;

struct ArmatureImportContext {
  Main &bmain;
  const ufbx_scene &fbx;
  const FBXImportParams &params;
  FbxElementMapping &mapping;

  /* Bone lengths calculated by automatic bone orientation. */
  Map<const ufbx_node *, float> auto_bone_length;
  /* Typical bone length of the current armature (zero if unknown). */
  float typical_bone_length = 0.0f;

  /* Animated transform properties (translation, rotation, scale) of each node, in anim layer
   * order. Used to check whether a bone has translation animation. */
  struct NodeTransformAnim {
    const ufbx_anim_layer *layer;
    const ufbx_anim_prop *prop;
  };
  Map<const ufbx_node *, Vector<NodeTransformAnim>> node_transform_anims;

  ArmatureImportContext(Main &main,
                        const ufbx_scene &fbx,
                        const FBXImportParams &params,
                        FbxElementMapping &mapping)
      : bmain(main), fbx(fbx), params(params), mapping(mapping)
  {
  }

  float file_length(const float length) const
  {
    return length * float(this->fbx.metadata.geometry_scale);
  }

  float3 calc_child_bone_local_pos(const ufbx_node *child, const ufbx_matrix &world_to_arm) const;
  float3 calc_bone_incoming_dir(const ufbx_node *node, const ufbx_matrix &world_to_arm) const;
  void calc_bone_orientations(const ufbx_node *arm_node,
                              const Set<const ufbx_node *> &bone_nodes,
                              const ufbx_matrix &world_to_arm);
  void gather_node_transform_anims();
  bool is_translation_animated(const ufbx_node *node) const;
  bool has_uniform_scale(const ufbx_node *node, const ufbx_matrix &world_to_arm) const;
  FbxBoneScale calc_inherited_scale(const ufbx_node *node, const ufbx_matrix &world_to_arm) const;
  Object *create_armature_for_node(const ufbx_node *node);
  void create_armature_bones(const ufbx_node *node,
                             Object *arm_obj,
                             const Set<const ufbx_node *> &bone_nodes,
                             EditBone *parent_bone,
                             const ufbx_matrix &parent_mtx,
                             const ufbx_matrix &world_to_arm,
                             const float parent_bone_size);
  void find_armatures(const ufbx_node *node);
  void calc_bone_bind_matrices();
};

float3 ArmatureImportContext::calc_child_bone_local_pos(const ufbx_node *child,
                                                        const ufbx_matrix &world_to_arm) const
{
  /* Estimate child position from local transform. If the child
   * is skinned/posed, then use the posed transform. */
  ufbx_vec3 pos = child->local_transform.translation;
  if (this->mapping.bone_to_bind_matrix.contains(child)) {
    ufbx_matrix local_mtx = this->mapping.calc_local_bind_matrix(child, world_to_arm);
    pos = local_mtx.cols[3];
  }
  return float3(pos.x, pos.y, pos.z);
}

float3 ArmatureImportContext::calc_bone_incoming_dir(const ufbx_node *node,
                                                     const ufbx_matrix &world_to_arm) const
{
  /* Direction from parent joint towards this joint, in the local space of this joint. */
  ufbx_matrix local_mtx;
  if (this->mapping.bone_to_bind_matrix.contains(node)) {
    local_mtx = this->mapping.calc_local_bind_matrix(node, world_to_arm);
  }
  else {
    local_mtx = ufbx_transform_to_matrix(&node->local_transform);
  }
  const ufbx_vec3 &pos = local_mtx.cols[3];
  if (math::length(float3(pos.x, pos.y, pos.z)) < this->file_length(auto_orient_min_length)) {
    /* Coincident joints have no sensible incoming direction. */
    return float3(0.0f);
  }
  const ufbx_matrix local_inv = ufbx_matrix_invert(&local_mtx);
  const float3 dir = -float3(local_inv.cols[3].x, local_inv.cols[3].y, local_inv.cols[3].z);
  return math::normalize(dir);
}

/* Build bone correction matrix that rotates bone Y axis to point along the given
 * axis (0=X, 1=Y, 2=Z) with the given sign. Resulting matrix is rotation only,
 * by multiples of 90 degrees. */
static ufbx_matrix make_bone_correction_matrix(int axis, float sign)
{
  BLI_assert(axis >= 0 && axis <= 2);
  const float3 new_y = axis == 0 ? float3(sign, 0.0f, 0.0f) :
                       axis == 1 ? float3(0.0f, sign, 0.0f) :
                                   float3(0.0f, 0.0f, sign);
  float3 new_x, new_z;
  if (axis != 2) {
    new_z = float3(0.0f, 0.0f, 1.0f);
    new_x = math::cross(new_y, new_z);
  }
  else {
    new_x = float3(1.0f, 0.0f, 0.0f);
    new_z = math::cross(new_x, new_y);
  }
  ufbx_matrix mtx = ufbx_identity_matrix;
  for (int i = 0; i < 3; i++) {
    mtx.cols[0].v[i] = new_x[i];
    mtx.cols[1].v[i] = new_y[i];
    mtx.cols[2].v[i] = new_z[i];
  }
  return mtx;
}

/* Automatic bone orientation logic.
 *
 * Blender bones always point along their Y axis, and are visualized as such. But in FBX, joints
 * do not have a "direction", rather just parent-child hierarchy. FBX files produced by
 * other applications often have for example X axis pointing along the bone direction.
 *
 * - For each bone, figure out local direction it "should" point to: towards the child joint
 *   (with multiple children, the one that best continues the parent->bone direction), or for
 *   leaf bones, continuing the parent->bone direction (or away from the skeleton center for
 *   standalone bones).
 * - Pick one axis (X/Y/Z, ignoring the sign) for the whole armature, by majority vote among
 *   bones that have a single child.
 * - Pick the sign per bone, since with mirrored skeletons some bones might point along
 *   the +axis, and others point along the -axis. If the bone direction is not clearly along the
 *   axis, use the sign of the parent bone, or for leaf bones, keep their own Y axis if it is
 *   within 60 degrees of their direction.
 * - Bones with a child far away from the armature axis (most often happens with root bones or
 *   various helper bones) use the axis closest to the child direction instead. Same for leaf
 *   bones, if their direction is within 30 degrees of some axis (e.g. head top end bones).
 * - Rotate each bone from the picked axis to point exactly along its direction, using the smallest
 *   rotation so that bone roll stays close to the original joint orientation. Bones with
 *   non-uniform scale keep the axis aligned orientation (rotation by multiples of 90 degrees),
 *   to avoid introducing shear. */
void ArmatureImportContext::calc_bone_orientations(const ufbx_node *arm_node,
                                                   const Set<const ufbx_node *> &bone_nodes,
                                                   const ufbx_matrix &world_to_arm)
{
  struct BoneDir {
    float3 dir = float3(0.0f); /* Normalized, or zero if unknown. */
    int child_count = 0;
    /* Whether to rotate the bone to point exactly along the direction. */
    bool aim = false;
  };
  Map<const ufbx_node *, BoneDir> bone_dirs;

  /* Bone lengths to use, if any correction ends up being done. */
  Map<const ufbx_node *, float> bone_lengths;

  /* Children closer than this fraction of the farthest child distance are treated as at the head
   * (often various twist bones). The farthest child distance is limited by typical bone length,
   * so a single faraway helper does not make real joints be treated as coincident. */
  constexpr float coincident_rel_length = 1.0e-3f;
  /* Children with directions within ~5 degrees of the best aligned child are considered to be
   * along the same direction (e.g. twist bone halfway to the next joint). */
  constexpr float same_dir_cos = 0.996f;
  /* Scores within this tolerance of the best score are considered equal. */
  constexpr float score_tolerance = 1.0e-3f;

  struct ChildCandidate {
    float3 pos;
    float len;
    float score;
    bool in_chain; /* Has child bones itself. */
  };

  /* Center of all joints, for guessing direction of standalone leaf bones. */
  float3 center(0.0f);
  for (const ufbx_node *node : bone_nodes) {
    const ufbx_matrix bind = this->mapping.get_node_bind_matrix(node);
    const ufbx_matrix mtx = ufbx_matrix_mul(&world_to_arm, &bind);
    center += float3(mtx.cols[3].x, mtx.cols[3].y, mtx.cols[3].z) / float(bone_nodes.size());
  }

  for (const ufbx_node *node : bone_nodes) {
    BoneDir info;
    const float3 incoming = this->calc_bone_incoming_dir(node, world_to_arm);

    /* Gather child bones, and drop the ones that are at bone head. */
    Vector<ChildCandidate> candidates;
    float max_child_len = 0.0f;
    for (const ufbx_node *fchild : node->children) {
      if (bone_nodes.contains(fchild)) {
        const float3 pos = this->calc_child_bone_local_pos(fchild, world_to_arm);
        const bool in_chain = std::ranges::any_of(
            fchild->children, [&](const ufbx_node *n) { return bone_nodes.contains(n); });
        candidates.append({pos, math::length(pos), 0.0f, in_chain});
        max_child_len = math::max(max_child_len, candidates.last().len);
      }
    }
    const float ref_len = this->typical_bone_length > 0.0f ?
                              math::min(max_child_len, this->typical_bone_length) :
                              max_child_len;
    const float coincident_len = math::max(this->file_length(auto_orient_min_length),
                                           ref_len * coincident_rel_length);
    const bool has_coincident_children = candidates.remove_if([&](const ChildCandidate &cand) {
      return cand.len < coincident_len;
    }) > 0;
    info.child_count = int(candidates.size());

    /* Score reflects how well the child continues parent->bone direction (or child distance
     * if direction is not known). */
    for (ChildCandidate &cand : candidates) {
      cand.score = math::is_zero(incoming) ? cand.len : math::dot(cand.pos / cand.len, incoming);
    }

    if (!candidates.is_empty()) {
      /* Find the child that best continues the parent->bone direction. Exact ties are resolved
       * by length and then position. */
      const ChildCandidate *aligned = &candidates[0];
      for (const ChildCandidate &cand : candidates) {
        if (std::tie(cand.score, cand.len, cand.pos.x, cand.pos.y, cand.pos.z) >
            std::tie(aligned->score, aligned->len, aligned->pos.x, aligned->pos.y, aligned->pos.z))
        {
          aligned = &cand;
        }
      }

      /* Out of equally good children, pick one that continues the joint chain (and not e.g. a
       * helper leaf bone), and then the farthest one (to avoid picking e.g. a twist bone). Resolve
       * exact ties by alignment and then position. */
      const float3 aligned_dir = aligned->pos / aligned->len;
      const ChildCandidate *best = aligned;
      /* Scores are child distances if parent->bone direction is not known; compare them
       * relative to the distance. */
      const float score_scale = math::is_zero(incoming) ? aligned->len : 1.0f;
      bool ambiguous = false;
      float3 tied_sum(0.0f);
      for (const ChildCandidate &cand : candidates) {
        const bool same_dir = math::dot(cand.pos / cand.len, aligned_dir) > same_dir_cos;
        const float score_diff = (aligned->score - cand.score) / score_scale;
        const bool same_score = score_diff < score_tolerance;
        const bool tie = same_dir || same_score;
        ambiguous |= same_score && !same_dir;
        tied_sum += same_score ? cand.pos : float3(0.0f);
        if (tie &&
            std::tie(cand.in_chain, cand.len, cand.score, cand.pos.x, cand.pos.y, cand.pos.z) >
                std::tie(
                    best->in_chain, best->len, best->score, best->pos.x, best->pos.y, best->pos.z))
        {
          best = &cand;
        }
      }
      bone_lengths.add(node, best->len);

      /* If equally good children point in different directions (e.g. symmetric ears of a head),
       * point towards their midpoint (but do not aim at it, since there is no joint there). Only
       * aim at children that continue the joint chain (or the only child, e.g. foot -> toe), and
       * are not going back towards the parent. */
      const float tied_len = math::length(tied_sum);
      info.dir = ambiguous && tied_len > best->len * 1.0e-3f ? tied_sum / tied_len :
                                                               best->pos / best->len;
      info.aim = !ambiguous && (best->in_chain || info.child_count == 1) &&
                 math::dot(info.dir, incoming) > 0.0f;
    }
    else {
      info.dir = incoming;
      if (!bone_nodes.contains(node->parent)) {
        /* Standalone bone, point away from the skeleton center. */
        const ufbx_matrix bind = this->mapping.get_node_bind_matrix(node);
        const ufbx_matrix local_to_arm = ufbx_matrix_mul(&world_to_arm, &bind);
        const ufbx_matrix arm_to_local = ufbx_matrix_invert(&local_to_arm);
        const ufbx_vec3 c = ufbx_transform_position(&arm_to_local,
                                                    {.x = center.x, .y = center.y, .z = center.z});
        const float3 away = -float3(c.x, c.y, c.z);
        if (math::length(away) > this->file_length(auto_orient_min_length)) {
          info.dir = math::normalize(away);
        }
      }
      if (has_coincident_children) {
        /* All children are at the bone head, minimum bone length clamp will handle this. */
        bone_lengths.add(node, 0.0f);
      }
    }
    bone_dirs.add(node, info);
  }

  /* Vote on the axis. Prefer bones with a single child, since their direction is unambiguous;
   * use all bones with children if there are no such bones. */
  int votes[3] = {0, 0, 0};
  for (const bool single_only : {true, false}) {
    for (const BoneDir &info : bone_dirs.values()) {
      if (single_only ? info.child_count != 1 : info.child_count == 0) {
        continue;
      }
      votes[math::dominant_axis(info.dir)]++;
    }
    if (votes[0] + votes[1] + votes[2] > 0) {
      break;
    }
  }

  /* For ties, prefer Y (no change compared to Blender), then X. */
  int axis = 1;
  for (const int candidate : {0, 2}) {
    if (votes[candidate] > votes[axis]) {
      axis = candidate;
    }
  }

  /* Pick sign for each bone, going down the hierarchy from the root bones. */
  Stack<std::pair<const ufbx_node *, float>> stack;
  for (const ufbx_node *fchild : arm_node->children) {
    if (bone_nodes.contains(fchild)) {
      stack.push({fchild, 1.0f});
    }
  }
  /* Only switch sign from parent when bone direction is within 60 degrees of the axis. */
  const float min_axis_cos = 0.5f;
  /* Leaf bone directions are only a guess; only snap them to an axis within 30 degrees. */
  const float leaf_axis_cos = 0.866f;
  bool any_correction = false;
  Vector<const ufbx_node *> outlier_bones;
  while (!stack.is_empty()) {
    const auto [node, parent_sign] = stack.pop();
    const BoneDir &info = bone_dirs.lookup(node);
    const float dir_along_axis = info.dir[axis];
    float sign = parent_sign;
    int bone_axis = axis;
    if (math::abs(dir_along_axis) >= min_axis_cos) {
      sign = dir_along_axis > 0.0f ? 1.0f : -1.0f;
    }
    else if (info.child_count == 0 && math::abs(info.dir.y) >= min_axis_cos) {
      /* Leaf bone direction is only a guess; keep its own Y axis if that is roughly along it
       * (e.g. eye bones oriented differently than the rest of the skeleton). */
      bone_axis = 1;
    }
    else if (info.child_count > 0 ||
             math::abs(info.dir[math::dominant_axis(info.dir)]) >= leaf_axis_cos)
    {
      /* Outlier, will probably get its own axis below. */
      outlier_bones.append(node);
    }
    const float bone_sign = bone_axis == axis ? sign : (info.dir.y > 0.0f ? 1.0f : -1.0f);
    if (bone_axis != 1 || bone_sign != 1.0f) {
      this->mapping.bone_to_correction.add(node,
                                           make_bone_correction_matrix(bone_axis, bone_sign));
      any_correction = true;
    }
    for (const ufbx_node *fchild : node->children) {
      if (bone_nodes.contains(fchild)) {
        stack.push({fchild, sign});
      }
    }
  }

  /* Outlier bones that have children use the axis closest to their child direction, unless the
   * skeleton already follows Blender convention of +Y axis. */
  if (!any_correction) {
    outlier_bones.clear();
  }
  for (const ufbx_node *node : outlier_bones) {
    const float3 dir = bone_dirs.lookup(node).dir;
    const int bone_axis = math::dominant_axis(dir);
    const float bone_sign = dir[bone_axis] > 0.0f ? 1.0f : -1.0f;
    if (bone_axis == 1 && bone_sign == 1.0f) {
      this->mapping.bone_to_correction.remove(node);
    }
    else {
      this->mapping.bone_to_correction.add_overwrite(
          node, make_bone_correction_matrix(bone_axis, bone_sign));
    }
  }

  /* Rotate bones to point exactly along their direction. Skip tiny (under 0.5 degrees) rotations
   * so that already well oriented bones stay exactly as they are, and large (over 60 degrees) ones
   * of bones that are not along any axis. */
  for (const auto item : bone_dirs.items()) {
    const float3 dir = item.value.dir;
    ufbx_matrix mtx = this->mapping.bone_to_correction.lookup_default(item.key,
                                                                      ufbx_identity_matrix);
    const float3 cur_dir(mtx.cols[1].x, mtx.cols[1].y, mtx.cols[1].z);
    const float cos = math::dot(cur_dir, dir);
    if (!item.value.aim || cos > 0.99996f || cos < 0.5f ||
        !this->has_uniform_scale(item.key, world_to_arm))
    {
      continue;
    }
    float rot[3][3];
    rotation_between_vecs_to_mat3(rot, cur_dir, dir);
    ufbx_matrix rot_mtx = ufbx_identity_matrix;
    for (int i = 0; i < 9; i++) {
      rot_mtx.cols[i / 3].v[i % 3] = rot[i / 3][i % 3];
    }
    this->mapping.bone_to_correction.add_overwrite(item.key, ufbx_matrix_mul(&rot_mtx, &mtx));
  }

  for (const auto item : bone_lengths.items()) {
    this->auto_bone_length.add(item.key, item.value);
  }
}

void ArmatureImportContext::gather_node_transform_anims()
{
  for (const ufbx_anim_layer *layer : this->fbx.anim_layers) {
    for (const ufbx_anim_prop &prop : layer->anim_props) {
      if (prop.element->type != UFBX_ELEMENT_NODE || prop.anim_value == nullptr) {
        continue;
      }
      if (!STREQ(prop.prop_name.data, UFBX_Lcl_Translation) &&
          !STREQ(prop.prop_name.data, UFBX_Lcl_Rotation) &&
          !STREQ(prop.prop_name.data, UFBX_Lcl_Scaling))
      {
        continue;
      }
      const ufbx_node *node = ufbx_as_node(prop.element);
      this->node_transform_anims.lookup_or_add_default(node).append({layer, &prop});
    }
  }
}

bool ArmatureImportContext::is_translation_animated(const ufbx_node *node) const
{
  const Vector<NodeTransformAnim> *anims = this->node_transform_anims.lookup_ptr(node);
  if (anims == nullptr) {
    return false;
  }

  /* It is not enough to check just presence of translation animation, because
   * translation can change due to rotation/scale around a pivot too. Evaluate the transform
   * the same way as animation import does. */
  const ufbx_vec3 &cur_pos = node->local_transform.translation;
  Set<double> key_times;
  for (int64_t i = 0; i < anims->size();) {
    const ufbx_anim_layer *layer = (*anims)[i].layer;
    key_times.clear();
    for (; i < anims->size() && (*anims)[i].layer == layer; i++) {
      for (const ufbx_anim_curve *curve : (*anims)[i].prop->anim_value->curves) {
        if (curve == nullptr) {
          continue;
        }
        for (const ufbx_keyframe &key : curve->keyframes) {
          key_times.add(key.time);
        }
      }
    }

    for (const double time : key_times) {
      const ufbx_transform xform = ufbx_evaluate_transform(layer->anim, node, time);
      for (int axis = 0; axis < 3; axis++) {
        const ufbx_real eps = 1.0e-4 * math::max(ufbx_real(this->file_length(1.0f)),
                                                 math::abs(cur_pos.v[axis]));
        if (math::abs(xform.translation.v[axis] - cur_pos.v[axis]) > eps) {
          return true;
        }
      }
    }
  }
  return false;
}

static bool is_uniform_scale(const float3 &scale)
{
  return math::reduce_max(scale) - math::reduce_min(scale) <= 1.0e-3f * math::reduce_max(scale);
}

/* Whether bind matrices of the bone and its parent, and the bone transform (current and
 * animated) all have uniform scale. Only then bone axes can be arbitrarily rotated without
 * changing how the bone deforms. */
bool ArmatureImportContext::has_uniform_scale(const ufbx_node *node,
                                              const ufbx_matrix &world_to_arm) const
{
  for (const ufbx_node *bind_node : {node, static_cast<const ufbx_node *>(node->parent)}) {
    if (bind_node == nullptr || bind_node->is_root) {
      continue;
    }
    const ufbx_matrix bind = this->mapping.get_node_bind_matrix(bind_node);
    const ufbx_matrix m = ufbx_matrix_mul(&world_to_arm, &bind);
    float3 scale;
    for (int i = 0; i < 3; i++) {
      scale[i] = math::length(float3(m.cols[i].x, m.cols[i].y, m.cols[i].z));
    }
    if (!is_uniform_scale(scale)) {
      return false;
    }
  }
  const ufbx_vec3 &scale = node->local_transform.scale;
  if (!is_uniform_scale(float3(scale.x, scale.y, scale.z))) {
    return false;
  }

  /* Check scale at all the animation keys. */
  const Vector<NodeTransformAnim> *anims = this->node_transform_anims.lookup_ptr(node);
  for (const NodeTransformAnim &anim : anims ? anims->as_span() : Span<NodeTransformAnim>()) {
    if (!STREQ(anim.prop->prop_name.data, UFBX_Lcl_Scaling)) {
      continue;
    }
    for (const ufbx_anim_curve *curve : anim.prop->anim_value->curves) {
      for (const ufbx_keyframe &key : curve ? curve->keyframes : ufbx_keyframe_list{}) {
        const ufbx_vec3 s = ufbx_evaluate_anim_value_vec3(anim.prop->anim_value, key.time);
        if (!is_uniform_scale(float3(s.x, s.y, s.z))) {
          return false;
        }
      }
    }
  }

  return true;
}

/* FBX ignores only the immediate parent's local scale, whereas Blender's Inherit Scale
 * None ignores all ancestor scales. Restore the missing uniform scale in the pose. */
FbxBoneScale ArmatureImportContext::calc_inherited_scale(const ufbx_node *node,
                                                         const ufbx_matrix &world_to_arm) const
{
  FbxBoneScale result;
  while (this->mapping.node_is_blender_bone.contains(node->parent)) {
    const bool ignore_parent = node->inherit_mode == UFBX_INHERIT_MODE_IGNORE_PARENT_SCALE;
    node = node->parent;
    if (ignore_parent) {
      continue;
    }
    if (!this->has_uniform_scale(node, world_to_arm)) {
      return {};
    }

    /* Only the change from the rest scale contributes to the pose. */
    const ufbx_matrix bind = this->mapping.calc_local_bind_matrix(node, world_to_arm);
    const ufbx_real bind_scale = ufbx_matrix_to_transform(&bind).scale.x;
    if (bind_scale == 0.0) {
      return {};
    }
    result.factor /= bind_scale * node->adjust_post_scale;
    const ufbx_prop *scale = ufbx_find_prop(&node->props, UFBX_Lcl_Scaling);
    if (this->params.use_anim && scale && (scale->flags & UFBX_PROP_FLAG_ANIMATED)) {
      result.animated_ancestors.append(node);
    }
    else {
      result.factor *= node->local_transform.scale.x;
    }
  }
  return result;
}

Object *ArmatureImportContext::create_armature_for_node(const ufbx_node *node)
{
  BLI_assert_msg(node != nullptr, "fbx: node for armature creation should not be null");

  const char *arm_name = get_fbx_name(node->name, "Armature");
  const char *obj_name = get_fbx_name(node->name, "Armature");

  bArmature *arm = BKE_armature_add(&this->bmain, arm_name);
  Object *obj = BKE_object_add_only_object(&this->bmain, OB_ARMATURE, obj_name);
  obj->dtx |= OB_DRAW_IN_FRONT;
  obj->data = id_cast<ID *>(arm);
  this->mapping.imported_objects.add(obj);
  if (!node->is_root) {
    this->mapping.el_to_object.add(&node->element, obj);
    if (this->params.use_custom_props) {
      read_custom_properties(node->props, obj->id, this->params.props_enum_as_string);
    }
    node_matrix_to_obj(node, obj, this->mapping);

    /* Record world to fbx node matrix for the armature object. */
    ufbx_matrix world_to_arm = ufbx_matrix_invert(&node->node_to_world);
    this->mapping.armature_world_to_arm_node_matrix.add(obj, world_to_arm);

    /* Record world to posed root node matrix. */
    if (node->bind_pose && node->bind_pose->is_bind_pose) {
      for (const ufbx_bone_pose &pose : node->bind_pose->bone_poses) {
        if (pose.bone_node == node) {
          world_to_arm = ufbx_matrix_invert(&pose.bone_to_world);
          break;
        }
      }
    }
    this->mapping.armature_world_to_arm_pose_matrix.add(obj, world_to_arm);
  }
  else {
    /* For armatures created at root, make them have the same rotation/scale
     * as done by ufbx for all regular nodes. */
    ufbx_matrix_to_obj(this->mapping.global_conv_matrix, obj);
    ufbx_matrix world_to_arm = ufbx_matrix_invert(&this->mapping.global_conv_matrix);
    this->mapping.armature_world_to_arm_pose_matrix.add(obj, world_to_arm);
    this->mapping.armature_world_to_arm_node_matrix.add(obj, world_to_arm);
  }
  return obj;
}

void ArmatureImportContext::create_armature_bones(const ufbx_node *node,
                                                  Object *arm_obj,
                                                  const Set<const ufbx_node *> &bone_nodes,
                                                  EditBone *parent_bone,
                                                  const ufbx_matrix &parent_mtx,
                                                  const ufbx_matrix &world_to_arm,
                                                  const float parent_bone_size)
{
  BLI_assert(node != nullptr && !node->is_root);
  bArmature *arm = id_cast<bArmature *>(arm_obj->data);

  /* Create an EditBone. */
  std::string name;
  if (node->is_geometry_transform_helper) {
    /* Name geometry transform adjustment helpers with parent name and _GeomAdjust suffix. */
    name = get_fbx_name(node->parent->name, "Bone") + std::string("_GeomAdjust");
  }
  else {
    name = get_fbx_name(node->name, "Bone");
  }
  EditBone *bone = ED_armature_ebone_add(arm, name.c_str());
  this->mapping.node_to_name.add(node, bone->name);
  this->mapping.node_is_blender_bone.add(node);
  this->mapping.bone_to_armature.add(node, arm_obj);
  bone->flag |= BONE_SELECTED;
  bone->parent = parent_bone;
  if (node->inherit_mode == UFBX_INHERIT_MODE_IGNORE_PARENT_SCALE) {
    bone->inherit_scale_mode = BONE_INHERIT_SCALE_NONE;
  }

  ufbx_matrix bone_mtx = this->mapping.get_node_bind_matrix(node);
  bone_mtx = ufbx_matrix_mul(&world_to_arm, &bone_mtx);
  bone_mtx.cols[0] = ufbx_vec3_normalize(bone_mtx.cols[0]);
  bone_mtx.cols[1] = ufbx_vec3_normalize(bone_mtx.cols[1]);
  bone_mtx.cols[2] = ufbx_vec3_normalize(bone_mtx.cols[2]);

  /* Calculate bone tail position. */
  float bone_size = 0.0f;
  int child_bone_count = 0;
  for (const ufbx_node *fchild : node->children) {
    if (!bone_nodes.contains(fchild)) {
      continue;
    }
    bone_size += math::length(this->calc_child_bone_local_pos(fchild, world_to_arm));
    child_bone_count++;
  }
  if (const float *auto_length = this->auto_bone_length.lookup_ptr(node)) {
    bone_size = *auto_length;
  }
  else if (child_bone_count > 0) {
    bone_size /= child_bone_count;
  }
  else {
    /* This is leaf bone, set length to min of (parent bone length, typical bone length). */
    bone_size = parent_bone_size;
    if (this->typical_bone_length > 0.0f) {
      bone_size = math::min(bone_size, this->typical_bone_length);
    }
    /* If we do not have actual pose/skin matrix for this bone, apply local transform onto parent
     * matrix. */
    if (!this->mapping.bone_to_bind_matrix.contains(node)) {
      ufbx_matrix offset_mtx = ufbx_transform_to_matrix(&node->local_transform);
      bone_mtx = ufbx_matrix_mul(&parent_mtx, &offset_mtx);
      bone_mtx.cols[0] = ufbx_vec3_normalize(bone_mtx.cols[0]);
      bone_mtx.cols[1] = ufbx_vec3_normalize(bone_mtx.cols[1]);
      bone_mtx.cols[2] = ufbx_vec3_normalize(bone_mtx.cols[2]);
    }
  }
  /* Zero length bones are automatically collapsed into their parent when you leave edit mode,
   * so enforce a minimum length. */
  bone_size = math::max(bone_size, this->file_length(0.01f));
  this->mapping.bone_to_length.add(node, bone_size);

  bone->tail[0] = 0.0f;
  bone->tail[1] = bone_size;
  bone->tail[2] = 0.0f;
  /* Set bone matrix. Note: the uncorrected `bone_mtx` is what gets passed to the children. */
  const ufbx_matrix *correction = this->mapping.find_bone_correction(node);
  float bone_matrix[4][4];
  if (correction != nullptr) {
    const ufbx_matrix corrected_mtx = ufbx_matrix_mul(&bone_mtx, correction);
    matrix_to_m44(corrected_mtx, bone_matrix);
  }
  else {
    matrix_to_m44(bone_mtx, bone_matrix);
  }
  ED_armature_ebone_from_mat4(bone, bone_matrix);

  /* Mark bone as connected to parent if head approximately in the same place as parent tail, in
   * both rest pose and current pose.
   * Connected bones ignore their pose translation, so do not connect bones that have
   * translation animation. */
  if (parent_bone != nullptr) {
    float3 self_head_rest(bone->head);
    float3 par_tail_rest(parent_bone->tail);
    const float connect_dist = this->file_length(1.0e-4f);
    const float connect_dist_sq = connect_dist * connect_dist;
    float dist_sq_rest = math::distance_squared(self_head_rest, par_tail_rest);
    if (dist_sq_rest < connect_dist_sq) {
      /* Bones seem connected in rest pose, now check their current transforms. */
      ufbx_vec3 self_head_cur_u = ufbx_transform_position(&world_to_arm,
                                                          node->node_to_world.cols[3]);
      ufbx_vec3 par_tail;
      par_tail.x = 0;
      par_tail.y = parent_bone_size;
      par_tail.z = 0;
      if (const ufbx_matrix *par_correction = this->mapping.find_bone_correction(node->parent)) {
        par_tail = ufbx_transform_position(par_correction, par_tail);
      }
      const ufbx_matrix par_to_arm = ufbx_matrix_mul(&world_to_arm, &node->parent->node_to_world);
      ufbx_vec3 par_tail_cur_u = ufbx_transform_position(&par_to_arm, par_tail);
      float3 self_head_cur(self_head_cur_u.x, self_head_cur_u.y, self_head_cur_u.z);
      float3 par_tail_cur(par_tail_cur_u.x, par_tail_cur_u.y, par_tail_cur_u.z);
      float dist_sq_cur = math::distance_squared(self_head_cur, par_tail_cur);

      if (dist_sq_cur < connect_dist_sq && !this->is_translation_animated(node)) {
        bone->flag |= BONE_CONNECTED;
      }
    }
  }

  /* Recurse into child bones. */
  for (const ufbx_node *fchild : node->children) {
    if (!bone_nodes.contains(fchild)) {
      continue;
    }

    bool skip_child = false;
    if (this->params.ignore_leaf_bones) {
      if (node->children.count == 1 && fchild->children.count == 0 &&
          !mapping.bone_is_skinned.contains(fchild))
      {
        skip_child = true;
        /* We are skipping this bone, but still record it --
         * so that later code does not try to create an empty for it. */
        this->mapping.node_is_blender_bone.add(fchild);
      }
    }

    if (!skip_child) {
      create_armature_bones(fchild, arm_obj, bone_nodes, bone, bone_mtx, world_to_arm, bone_size);
    }
  }
}

/* Need to create armature if we are root bone, or any child is a non-root bone. Nodes that
 * skin clusters are bound to are bones too, even when they are not skeleton nodes (e.g. Softimage
 * files skin meshes to regular null nodes). */
static bool need_create_armature_for_node(const ufbx_node *node,
                                          const Set<const ufbx_node *> &skinned)
{
  if (node->bone && node->bone->is_root) {
    return true;
  }
  for (const ufbx_node *fchild : node->children) {
    if ((fchild->bone && !fchild->bone->is_root) ||
        (!fchild->bone && skinned.contains(fchild) && !skinned.contains(node)))
    {
      return true;
    }
  }
  return false;
}

static void find_bones(const ufbx_node *node,
                       const Set<const ufbx_node *> &skinned,
                       Set<const ufbx_node *> &r_bones)
{
  if (node->bone != nullptr || skinned.contains(node)) {
    r_bones.add(node);
  }
  for (const ufbx_node *child : node->children) {
    find_bones(child, skinned, r_bones);
  }
}

static void find_fake_bones(const ufbx_node *root_node,
                            const Set<const ufbx_node *> &bones,
                            Set<const ufbx_node *> &r_fake_bones)
{
  for (const ufbx_node *bone_node : bones) {
    const ufbx_node *node = bone_node->parent;
    while (!ELEM(node, nullptr, root_node)) {
      if (!bones.contains(node)) {
        r_fake_bones.add(node);
      }
      node = node->parent;
    }
  }
}

static Set<const ufbx_node *> find_all_bones(const ufbx_node *root_node,
                                             const Set<const ufbx_node *> &skinned)
{
  /* Find regular FBX bones nodes anywhere under our root armature node. */
  Set<const ufbx_node *> bones;
  find_bones(root_node, skinned, bones);

  /* There might be non-bone nodes in between, e.g. FBX structure being like:
   * BoneA -> MeshB -> BoneC -> MeshD. Blender Armature can only contain
   * bones, so in this case "MeshB" has to have a bone created for it as well.
   * "Fake bones" are any non-bone FBX nodes in between root armature node
   * and the actual bone node. */
  Set<const ufbx_node *> fake_bones;
  find_fake_bones(root_node, bones, fake_bones);
  for (const ufbx_node *b : fake_bones) {
    bones.add(b);
  }
  return bones;
}

/* "Typical" bone length: median (over parent bones) of the distance to the
 * farthest child joint. */
static float estimate_typical_bone_length(const ufbx_node *armature_node,
                                          const Set<const ufbx_node *> &bone_nodes,
                                          const FbxElementMapping &mapping,
                                          const ufbx_matrix &world_to_arm,
                                          const float min_length)
{
  /* Use one value per parent, so that several helper bones placed at or very near
   * a joint (e.g. twist, sockets) do not  outvote the main joint chain. */
  Vector<float> distances;
  for (const ufbx_node *parent : bone_nodes) {
    if (parent == armature_node) {
      continue;
    }
    const ufbx_vec3 parent_head = mapping.get_node_bind_matrix(parent).cols[3];
    float max_distance = 0.0f;
    for (const ufbx_node *child : parent->children) {
      /* Geometry transform helpers are not real joints, ignore them. */
      if (!bone_nodes.contains(child) || child->is_geometry_transform_helper) {
        continue;
      }
      const ufbx_vec3 head = mapping.get_node_bind_matrix(child).cols[3];
      const ufbx_vec3 dir = {
          .x = head.x - parent_head.x, .y = head.y - parent_head.y, .z = head.z - parent_head.z};
      const ufbx_vec3 offset = ufbx_transform_direction(&world_to_arm, dir);
      const float distance = math::length(float3(offset.x, offset.y, offset.z));
      if (distance > min_length && std::isfinite(distance)) {
        max_distance = math::max(max_distance, distance);
      }
    }
    if (max_distance > 0.0f) {
      distances.append(max_distance);
    }
  }
  if (distances.is_empty()) {
    return 0.0f;
  }
  std::ranges::sort(distances);
  return (distances[(distances.size() - 1) / 2] + distances[distances.size() / 2]) * 0.5f;
}

void ArmatureImportContext::find_armatures(const ufbx_node *node)
{
  const bool needs_arm = need_create_armature_for_node(node, this->mapping.bone_is_skinned);
  if (needs_arm) {
    /* Create armature. */
    Object *arm_obj = this->create_armature_for_node(node);
    ufbx_matrix world_to_arm = this->mapping.armature_world_to_arm_pose_matrix.lookup_default(
        arm_obj, ufbx_identity_matrix);

    Set<const ufbx_node *> bone_nodes = find_all_bones(node, this->mapping.bone_is_skinned);
    this->typical_bone_length = estimate_typical_bone_length(
        node, bone_nodes, this->mapping, world_to_arm, this->file_length(auto_orient_min_length));
    const float standalone_bone_length = this->typical_bone_length > 0.0f ?
                                             this->typical_bone_length :
                                             this->file_length(1.0f);

    if (this->params.auto_bone_orientation) {
      this->calc_bone_orientations(node, bone_nodes, world_to_arm);
    }

    /* Create bones in edit mode. */
    bArmature *arm = id_cast<bArmature *>(arm_obj->data);
    ED_armature_to_edit(arm);
    this->mapping.node_to_name.add(node, BKE_id_name(arm_obj->id));
    for (const ufbx_node *fchild : node->children) {
      if (bone_nodes.contains(fchild)) {
        create_armature_bones(fchild,
                              arm_obj,
                              bone_nodes,
                              nullptr,
                              ufbx_identity_matrix,
                              world_to_arm,
                              standalone_bone_length);
      }
    }

    if (this->mapping.bake_axes) {
      /* Bake axis conversion into the bones. Armature gets the inverse rotation later, so the
       * bones stay where they are in world space. */
      float rotation[4][4];
      matrix_to_m44(this->mapping.bake_axes_matrix, rotation);
      ED_armature_edit_transform(arm, rotation, false);
    }

    ED_armature_from_edit(&this->bmain, arm);
    ED_armature_edit_free(arm);

    /* Setup pose on the object, and custom properties on the bone pose channels. */
    for (const ufbx_node *fbone : bone_nodes) {
      if (!this->mapping.node_is_blender_bone.contains(fbone)) {
        continue; /* Blender bone was not created for it (e.g. root bone in some cases). */
      }
      bPoseChannel *pchan = BKE_pose_channel_find_name(
          arm_obj->pose, this->mapping.node_to_name.lookup_default(fbone, "").c_str());
      if (pchan == nullptr) {
        continue;
      }
      if (this->params.use_custom_props) {
        read_custom_properties(fbone->props, *pchan, this->params.props_enum_as_string);
      }

      /* For bones that have rest/bind information, put their current transform into
       * the current pose. */
      if (this->mapping.bone_to_bind_matrix.contains(fbone)) {
        ufbx_matrix bind_local_mtx = this->mapping.calc_local_bind_matrix(fbone, world_to_arm);
        ufbx_matrix bind_local_mtx_inv = ufbx_matrix_invert(&bind_local_mtx);
        ufbx_transform xform = fbone->local_transform;
        if (fbone->node_depth <= 1) {
          ufbx_matrix matrix = ufbx_matrix_mul(&world_to_arm, &fbone->node_to_world);
          xform = ufbx_matrix_to_transform(&matrix);
        }
        ufbx_matrix pose_mtx = calc_bone_pose_matrix(
            xform, *fbone, bind_local_mtx_inv, this->mapping.find_bone_correction(fbone));

        float pchan_matrix[4][4];
        matrix_to_m44(pose_mtx, pchan_matrix);
        BKE_pchan_apply_mat4(pchan, pchan_matrix, false);
      }
      if (fbone->inherit_mode == UFBX_INHERIT_MODE_IGNORE_PARENT_SCALE) {
        FbxBoneScale scale = this->calc_inherited_scale(fbone, world_to_arm);
        if (!scale.animated_ancestors.is_empty() || scale.factor != 1.0) {
          const float factor = float(scale.evaluate(nullptr, 0.0));
          for (float &component : pchan->scale) {
            component *= factor;
          }
          this->mapping.bone_inherited_scale.add(fbone, std::move(scale));
        }
      }
    }
  }

  /* Recurse into children that have not been turned into bones yet. */
  for (const ufbx_node *fchild : node->children) {
    if (!this->mapping.node_is_blender_bone.contains(fchild)) {
      this->find_armatures(fchild);
    }
  }
}

static const ufbx_node *find_common_ancestor(const ufbx_node *a, const ufbx_node *b)
{
  while (a != b) {
    if (a->node_depth >= b->node_depth) {
      a = a->parent;
    }
    else {
      b = b->parent;
    }
  }
  return a;
}

/* How far the bind matrix is from the current bone transform: distance between bone positions,
 * and positions of child nodes when they would be attached to the bind matrix instead. */
static double calc_distance_to_current_pose(const ufbx_node *node, const ufbx_matrix &bind)
{
  auto distance = [](const ufbx_vec3 &a, const ufbx_vec3 &b) {
    return math::distance(double3(a.x, a.y, a.z), double3(b.x, b.y, b.z));
  };
  const ufbx_matrix current_inv = ufbx_matrix_invert(&node->node_to_world);
  const ufbx_matrix current_to_bind = ufbx_matrix_mul(&bind, &current_inv);
  double result = distance(bind.cols[3], node->node_to_world.cols[3]);
  for (const ufbx_node *child : node->children) {
    const ufbx_vec3 &pos = child->node_to_world.cols[3];
    result += distance(ufbx_transform_position(&current_to_bind, pos), pos);
  }
  return result;
}

void ArmatureImportContext::calc_bone_bind_matrices()
{
  /* Figure out bind matrices for bone nodes:
   * - Get them from "pose" objects in FBX that are marked as "bind pose",
   * - From all "skin deformer" objects in FBX; these override the ones from "poses".
   * - For all the bone nodes that do not have a matrix yet, record their world matrix
   *   as bind matrix, see #get_node_bind_matrix.
   *
   * Each skinned mesh could be bound to a different pose, but in Blender armature has just
   * one rest pose, and meshes are "baked" into it (see #calc_mesh_bind_corrections).
   * If bone bind matrices were picked independently, this could produce a rest pose
   * that is a mix of very different bind poses, which then looks distorted in edit mode.
   *
   * So process bones down from the root, and attach the skin bind pose rigidly to the already
   * processed bones of the same skin. When several skins bind the bone, pick the one closest to
   * the current bone transform. */
  Map<const ufbx_node *, ufbx_matrix> &resolved = this->mapping.bone_to_bind_matrix;
  for (const ufbx_pose *fpose : this->fbx.poses) {
    if (!fpose->is_bind_pose) {
      continue;
    }
    for (const ufbx_bone_pose &bone_pose : fpose->bone_poses) {
      resolved.add_overwrite(bone_pose.bone_node, bone_pose.bone_to_world);
    }
  }

  struct SkinBinds {
    Map<const ufbx_node *, ufbx_matrix> bind_matrices;
    Vector<const ufbx_node *> resolved_bones;
  };
  Vector<SkinBinds> skins(this->fbx.skin_deformers.count);
  for (const int64_t index : skins.index_range()) {
    for (const ufbx_skin_cluster *fbone : this->fbx.skin_deformers[index]->clusters) {
      skins[index].bind_matrices.add_overwrite(fbone->bone_node, fbone->bind_to_world);
      this->mapping.bone_is_skinned.add(fbone->bone_node);
    }
  }

  /* Process nodes in depth first order. */
  Stack<const ufbx_node *> stack;
  stack.push(this->fbx.root_node);
  while (!stack.is_empty()) {
    const ufbx_node *node = stack.pop();
    for (size_t i = node->children.count; i > 0; i--) {
      stack.push(node->children[i - 1]);
    }

    /* Prefer skins with uniform scale relative to the parent bone (non-uniform scale can't be
     * represented by armature rest pose, but meshes baked into it can absorb it), then skins
     * attached to bones closest in the hierarchy, then ones closest to the current bone
     * transform. */
    const ufbx_matrix *parent_bind = node->parent ? resolved.lookup_ptr(node->parent) : nullptr;
    const ufbx_matrix parent_inv = parent_bind ? ufbx_matrix_invert(parent_bind) :
                                                 ufbx_identity_matrix;
    std::optional<ufbx_matrix> best_bind;
    std::tuple<bool, int64_t, double> best_score;
    for (const SkinBinds &skin : skins) {
      const ufbx_matrix *skin_bind = skin.bind_matrices.lookup_ptr(node);
      if (skin_bind == nullptr) {
        continue;
      }
      /* Attach to the already processed bone of this skin that is closest in the hierarchy
       * through a common ancestor bone. */
      ufbx_matrix bind = *skin_bind;
      const ufbx_node *anchor = nullptr;
      int64_t anchor_depth = -1;
      for (const ufbx_node *bone : skin.resolved_bones) {
        const ufbx_node *ancestor = find_common_ancestor(bone, node);
        if (resolved.contains(ancestor) && ancestor->node_depth > anchor_depth) {
          anchor = bone;
          anchor_depth = ancestor->node_depth;
        }
      }
      if (anchor != nullptr) {
        const ufbx_matrix anchor_inv = ufbx_matrix_invert(&skin.bind_matrices.lookup(anchor));
        const ufbx_matrix offset = ufbx_matrix_mul(&resolved.lookup(anchor), &anchor_inv);
        bind = ufbx_matrix_mul(&offset, &bind);
      }
      const ufbx_matrix local = ufbx_matrix_mul(&parent_inv, &bind);
      const float3 scale(math::length(double3(local.cols[0].x, local.cols[0].y, local.cols[0].z)),
                         math::length(double3(local.cols[1].x, local.cols[1].y, local.cols[1].z)),
                         math::length(double3(local.cols[2].x, local.cols[2].y, local.cols[2].z)));
      const std::tuple<bool, int64_t, double> score = {
          is_uniform_scale(scale), anchor_depth, -calc_distance_to_current_pose(node, bind)};
      if (!best_bind.has_value() || score > best_score) {
        best_bind = bind;
        best_score = score;
      }
    }

    if (best_bind.has_value()) {
      resolved.add_overwrite(node, *best_bind);
      for (SkinBinds &skin : skins) {
        if (skin.bind_matrices.contains(node)) {
          skin.resolved_bones.append(node);
        }
      }
    }
  }
}

void import_armatures(Main &bmain,
                      const ufbx_scene &fbx,
                      FbxElementMapping &mapping,
                      const FBXImportParams &params)
{
  ArmatureImportContext context(bmain, fbx, params, mapping);
  context.calc_bone_bind_matrices();
  if (params.use_anim) {
    context.gather_node_transform_anims();
  }
  context.find_armatures(fbx.root_node);
}

}  // namespace blender::io::fbx
