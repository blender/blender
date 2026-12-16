/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup draw
 *
 * A unique identifier for each object component.
 * It is used to access each component data such as matrices and object attributes.
 * It is valid only for the current draw, it is not persistent.
 *
 * The most significant bit is used to encode if the object needs to invert the front face winding
 * because of its object matrix handedness. This is handy because this means sorting inside
 * #DrawGroup command will put all inverted commands last.
 *
 * Default value of 0 points toward an non-cull-able object with unit bounding box centered at
 * the origin.
 */

#include "BKE_duplilist.hh"
#include "draw_shader_shared.hh"

/* random */
#include "BLI_hash_c.hh"

/* find_rgba_attribute */
#include "GPU_material.hh"

/* particles_matrix */
#include "BLI_math_matrix.hh"
#include "DNA_collection_types.h"

/* parent_is_in_edit_paint_mode */
#include "BKE_context.hh"
#include "BKE_paint.hh"
#include "DNA_layer_types.h"
#include "DRW_render.hh"

/* ObjectKey */
#include "DEG_depsgraph_query.hh"

namespace blender {

struct DupliCacheManager;

namespace draw {

static constexpr uint64_t LIGHT_LINK_MASK_ALL = ~uint64_t(0);

/**
 * Index for getting a specific resource from the Draw Manager resource arrays.
 * (e.g. object matrices)
 * Last bit contains handedness.
 *
 * NOTE: From the draw_pass and draw_command perspective, the 0 index is still valid and points to
 * default initialized Manager resources. Valid ResourceHandles start at index 1.
 */
struct ResourceID {
  uint32_t raw;

  ResourceID() = default;
  ResourceID(uint raw_) : raw(raw_) {};
  ResourceID(uint index, bool inverted_handedness)
  {
    raw = index;
    SET_FLAG_FROM_TEST(raw, inverted_handedness, 0x80000000u);
  }

  bool has_inverted_handedness() const
  {
    return (raw & 0x80000000u) != 0;
  }

  uint index() const
  {
    return (raw & 0x7FFFFFFFu);
  }
};

/**
 * Refers to a range of contiguous indices in the Draw Manager resource arrays.
 * Typically used to render instances of an object, but can represent a single instance too.
 * The associated objects must share handedness and state so they can be rendered together.
 */
struct ResourceIDRange {
  /* First handle in the range. */
  ResourceID first = 0;
  /* Number of handles in the range. */
  uint32_t count = 1;

  ResourceIDRange() = default;
  ResourceIDRange(ResourceID id) : first(id) {}
  ResourceIDRange(ResourceID first_id, uint len) : first(first_id), count(len) {}

  bool has_inverted_handedness() const
  {
    return first.has_inverted_handedness();
  }

  IndexRange id_range() const
  {
    BLI_assert(count > 0);
    BLI_assert(first.raw != 0 || count == 1);
    return {first.raw, count};
  }
};

/**
 * Safety wrapper around ResourceID, meant to be used by engine code.
 * Valid handles can only be created by the Draw Manager.
 *
 * ResourceHandleRange is usually preferred over this class.
 * ResourceHandle should only be used in paths where handling objects in batches is not possible.
 */
class ResourceHandle {
  friend class Manager;
  friend class ResourceHandleRange;

  ResourceID id_ = {};

  ResourceHandle(uint raw) : id_(raw) {}
  ResourceHandle(uint index, bool inverted_handedness) : id_(index, inverted_handedness) {}

 public:
  ResourceHandle() = default;

  bool is_valid() const
  {
    return id_.raw != 0;
  }

  bool has_inverted_handedness() const
  {
    return id_.has_inverted_handedness();
  }

  uint raw() const
  {
    return id_.raw;
  }

  uint index() const
  {
    return id_.index();
  }

  operator ResourceID() const
  {
    BLI_assert(is_valid());
    return id_;
  }
};

/**
 * Safety wrapper around ResourceIDRange, meant to be used by engine code.
 * Valid handles can only be created by the Draw Manager.
 */
class ResourceHandleRange {
  friend class Manager;
  friend class ResourceHandle;

  ResourceIDRange id_ = {};

  ResourceHandleRange(ResourceHandle first_handle, uint len) : id_(first_handle.id_, len) {}

 public:
  ResourceHandleRange() = default;
  ResourceHandleRange(ResourceHandle handle) : id_(handle.id_) {}

  bool is_valid() const
  {
    return id_.first.raw != 0;
  }

  bool has_inverted_handedness() const
  {
    return id_.has_inverted_handedness();
  }

  IndexRange id_range() const
  {
    return id_.id_range();
  }

  operator ResourceIDRange() const
  {
    BLI_assert(is_valid());
    return id_;
  }

  /* Returns a single handle within this range.
   * May be required for passes that require per-instance setups,
   * so their drawing can't be batched into a single draw call. */
  ResourceHandle sub_handle(int index) const
  {
    BLI_assert(index < id_.count);
    return ResourceHandle(id_.first.index() + index, id_.first.has_inverted_handedness());
  }

  operator ResourceHandle() const
  {
    BLI_assert(id_.count == 1);
    return ResourceHandle(id_.first.raw);
  }

  uint raw() const
  {
    BLI_assert(id_.count == 1);
    return id_.first.raw;
  }

  uint index() const
  {
    BLI_assert(id_.count == 1);
    return id_.first.index();
  }
};

/* TODO(fclem): Move to somewhere more appropriated after cleaning up the header dependencies. */
class ObjectRef {
  friend class Manager;
  friend class ObjectKey;
  friend DupliCacheManager;

 private:
  /** Duplicated object that corresponds to the current object. */
  DupliObject *const dupli_object_ = nullptr;
  /** Object that created the dupli-list the current object is part of. */
  Object *const dupli_parent_ = nullptr;

  /** List of (render-compatible) duplis when rendering a ranges. */
  const VectorList<DupliObject *> *duplis_ = nullptr;

  /** Unique handle per object ref. */
  ResourceHandleRange handle_ = {};
  ResourceHandleRange sculpt_handle_ = {};

  /* For ParticleSystems of the main object. */
  uint sub_key_ = 0;

 public:
  Object *const object;

  explicit ObjectRef(Object *ob,
                     Object *dupli_parent = nullptr,
                     DupliObject *dupli_object = nullptr);
  explicit ObjectRef(Object &ob, Object *dupli_parent, const VectorList<DupliObject *> &duplis);
  explicit ObjectRef(const ObjectRef &ob_ref, uint sub_key) : ObjectRef(ob_ref)
  {
    sub_key_ = sub_key;
  };

  /* Is the object coming from a Dupli system. */
  bool is_dupli() const
  {
    return dupli_parent_ != nullptr;
  }

  bool is_active(const Object *active_object) const
  {
    return (dupli_parent_ ? dupli_parent_ : object) == active_object;
  }

  bool is_range() const
  {
    return duplis_ != nullptr;
  }

  int instances_count() const
  {
    if (duplis_) {
      return duplis_->size();
    }
    return 1;
  }

  float4x4 object_to_world(int instance_index) const
  {
    if (is_range()) {
      return float4x4((*duplis_)[instance_index]->mat);
    }
    else {
      BLI_assert(instance_index == 0);
      return object->object_to_world();
    }
  }

  float4x4 object_to_world() const
  {
    BLI_assert(!is_range());
    return object_to_world(0);
  }

  float random(int instance_index) const
  {
    if (instance_index != 0) {
      BLI_assert(is_range());
      return (*duplis_)[instance_index]->random_id * (1.0f / float(0xFFFFFFFF));
    }

    if (dupli_parent_ == nullptr) {
      /* TODO(fclem): this is rather costly to do at draw time. Maybe we can
       * put it in ob->runtime and make depsgraph ensure it is up to date. */
      return BLI_hash_int_2d(BLI_hash_string(object->id.name + 2), 0) * (1.0f / float(0xFFFFFFFF));
    }
    return dupli_object_->random_id * (1.0f / float(0xFFFFFFFF));
  }

  bool find_rgba_attribute(const char *name,
                           bool use_dupli,
                           int instance_index,
                           float r_value[4]) const
  {
    if (instance_index != 0) {
      BLI_assert(is_range());
      if (use_dupli) {
        /* If requesting instance data, check the parent particle system and object. */
        return BKE_object_dupli_find_rgba_attribute(
            object, (*duplis_)[instance_index], dupli_parent_, name, r_value);
      }
    }

    /* If requesting instance data, check the parent particle system and object. */
    if (use_dupli) {
      return BKE_object_dupli_find_rgba_attribute(
          object, dupli_object_, dupli_parent_, name, r_value);
    }
    return BKE_object_dupli_find_rgba_attribute(object, nullptr, nullptr, name, r_value);
  }

  bool find_rgba_attribute(const GPUUniformAttr &attr, int instance_index, float r_value[4]) const
  {
    return find_rgba_attribute(attr.name, attr.use_dupli, instance_index, r_value);
  }

  uint64_t get_light_set_membership() const
  {
    const LightLinking *light_linking = object->light_linking;
    return (light_linking) ? light_linking->runtime.light_set_membership : LIGHT_LINK_MASK_ALL;
  }

  uint8_t get_receiver_light_set() const
  {
    if (dupli_parent_) {
      const LightLinking *parent_light_linking = dupli_parent_->light_linking;
      if (parent_light_linking && parent_light_linking->runtime.receiver_light_set) {
        return parent_light_linking->runtime.receiver_light_set;
      }
    }

    const LightLinking *light_linking = object->light_linking;
    return (light_linking) ? light_linking->runtime.receiver_light_set : 0;
  }

  uint64_t get_shadow_set_membership() const
  {
    const LightLinking *light_linking = object->light_linking;
    return (light_linking) ? light_linking->runtime.shadow_set_membership : LIGHT_LINK_MASK_ALL;
  }

  uint8_t get_blocker_shadow_set() const
  {
    if (dupli_parent_) {
      const LightLinking *parent_light_linking = dupli_parent_->light_linking;
      if (parent_light_linking && parent_light_linking->runtime.blocker_shadow_set) {
        return parent_light_linking->runtime.blocker_shadow_set;
      }
    }

    const LightLinking *light_linking = object->light_linking;
    return (light_linking) ? light_linking->runtime.blocker_shadow_set : 0;
  }

  uint recalc_flags(uint64_t last_update) const
  {
    /* TODO: There should also be a way to get the min last_update for all objects in the range. */
    auto get_flags = [&](const bke::ObjectRuntime &runtime) {
      uint flags = 0;
      SET_FLAG_FROM_TEST(flags, runtime.last_update_transform > last_update, ID_RECALC_TRANSFORM);
      SET_FLAG_FROM_TEST(flags, runtime.last_update_geometry > last_update, ID_RECALC_GEOMETRY);
      SET_FLAG_FROM_TEST(flags, runtime.last_update_shading > last_update, ID_RECALC_SHADING);
      return flags;
    };

    uint flags = get_flags(*object->runtime);
    if (dupli_parent_) {
      flags |= get_flags(*dupli_parent_->runtime);
    }

    return flags;
  }

  /* Particle data are stored in world space. If an object is instanced, the associated particle
   * systems need to be offset appropriately. */
  float4x4 particles_matrix() const
  {
    /* Objects with particles don't support instancing optimizations yet. */
    BLI_assert(!is_range());

    /* TODO: Pass particle systems as a separate ObRef? */
    float4x4 dupli_mat = float4x4::identity();
    if (dupli_parent_ && dupli_object_) {
      if (dupli_object_->type & OB_DUPLICOLLECTION) {
        Collection *collection = dupli_parent_->instance_collection;
        if (collection != nullptr) {
          dupli_mat[3] -= float4(float3(collection->instance_offset), 0.0f);
        }
        dupli_mat = dupli_parent_->object_to_world() * dupli_mat;
      }
      else {
        dupli_mat = object->object_to_world() * math::invert(dupli_object_->ob->object_to_world());
      }
    }
    return dupli_mat;
  }

  int preview_instance_index() const
  {
    if (dupli_object_) {
      return dupli_object_->preview_instance_index;
    }
    return -1;
  }

  const bke::GeometrySet *preview_base_geometry() const
  {
    if (dupli_object_) {
      return dupli_object_->preview_base_geometry;
    }
    return nullptr;
  }

  /**
   * The object is a viewer node preview that should only be drawn by the overlay engine (e.g.
   * from a #View3DFacesOverlayBundle), not by render engines.
   */
  bool preview_overlay_only() const
  {
    if (dupli_object_) {
      return dupli_object_->preview_overlay_only;
    }
    return false;
  }

  bool parent_is_in_edit_paint_mode(const Object *active_object,
                                    eObjectMode ob_mode,
                                    eContextObjectMode ctx_mode) const
  {
    /* TODO: Deduplicate code with Overlay engine.
     * Move to BKE ? Or check if T72490 is still relevant. */

    if (!dupli_parent_ || active_object != dupli_parent_) {
      return false;
    }

    if (dupli_parent_->runtime->sculpt_session &&
        (dupli_parent_->runtime->sculpt_session->mode_type == OB_MODE_SCULPT))
    {
      return true;
    }

    if (ob_mode & (OB_MODE_ALL_PAINT_MESH | OB_MODE_ALL_PAINT_GPENCIL)) {
      return true;
    }

    if (DRW_object_is_in_edit_mode(dupli_parent_)) {
      /* Also check for context mode as the object mode is not 100% reliable. (see T72490) */
      switch (dupli_parent_->type) {
        case OB_MESH:
          return ctx_mode == CTX_MODE_EDIT_MESH;
        case OB_ARMATURE:
          return ctx_mode == CTX_MODE_EDIT_ARMATURE;
        case OB_CURVES_LEGACY:
          return ctx_mode == CTX_MODE_EDIT_CURVE;
        case OB_SURF:
          return ctx_mode == CTX_MODE_EDIT_SURFACE;
        case OB_LATTICE:
          return ctx_mode == CTX_MODE_EDIT_LATTICE;
        case OB_MBALL:
          return ctx_mode == CTX_MODE_EDIT_METABALL;
        case OB_FONT:
          return ctx_mode == CTX_MODE_EDIT_TEXT;
        case OB_CURVES:
          return ctx_mode == CTX_MODE_EDIT_CURVES;
        case OB_POINTCLOUD:
          return ctx_mode == CTX_MODE_EDIT_POINTCLOUD;
        case OB_GREASE_PENCIL:
          return ctx_mode == CTX_MODE_EDIT_GREASE_PENCIL;
        case OB_VOLUME:
          /* No edit mode yet. */
          return false;
        default:
          return false;
      }
    }
    return false;
  }
};

/* -------------------------------------------------------------------- */
/** \name ObjectKey
 *
 * Unique key to identify each object in a hash-map.
 * Note that we get a unique key for each object component.
 * \{ */

class ObjectKey {
  /** Hash value of the key. */
  uint64_t hash_value_ = 0;
  /** Original Object or source object for duplis. */
  Object *ob_ = nullptr;
  /** Original Parent object for duplis. */
  Object *parent_ = nullptr;
  /** Dupli objects recursive unique identifier */
  int id_[MAX_DUPLI_RECUR];
  /** Used for particle system hair. */
  int sub_key_ = 0;

 public:
  ObjectKey() = default;

  ObjectKey(const ObjectRef &ob_ref, int instance_index)
  {
    ob_ = DEG_get_original(ob_ref.object);
    hash_value_ = get_default_hash(ob_);

    if (DupliObject *dupli = instance_index ? (*ob_ref.duplis_)[instance_index] :
                                              ob_ref.dupli_object_)
    {
      parent_ = ob_ref.dupli_parent_;
      hash_value_ = get_default_hash(hash_value_, get_default_hash(parent_));
      for (int i : IndexRange(MAX_DUPLI_RECUR)) {
        id_[i] = dupli->persistent_id[i];
        if (id_[i] == std::numeric_limits<int>::max()) {
          break;
        }
        hash_value_ = get_default_hash(hash_value_, get_default_hash(id_[i]));
      }
    }

    if (ob_ref.sub_key_ != 0) {
      sub_key_ = ob_ref.sub_key_;
      hash_value_ = get_default_hash(hash_value_, get_default_hash(sub_key_));
    }
  }

  ObjectKey(const ObjectRef &ob_ref) : ObjectKey(ob_ref, 0)
  {
    BLI_assert(!ob_ref.is_range());
  }

  /* Special handles that will have nullptr object.
   * Used for inserting helper items inside the hash-maps without creating a dummy #Object. */
  explicit ObjectKey(int key)
  {
    sub_key_ = key;
    hash_value_ = get_default_hash(ob_);
    hash_value_ = get_default_hash(hash_value_, get_default_hash(sub_key_));
  }

  uint64_t hash() const
  {
    return hash_value_;
  }

  bool operator==(const ObjectKey &k) const
  {
    if (hash_value_ != k.hash_value_) {
      return false;
    }
    if (ob_ != k.ob_) {
      return false;
    }
    if (parent_ != k.parent_) {
      return false;
    }
    if (sub_key_ != k.sub_key_) {
      return false;
    }
    if (parent_) {
      for (int i : IndexRange(MAX_DUPLI_RECUR)) {
        if (id_[i] != k.id_[i]) {
          return false;
        }
        if (id_[i] == std::numeric_limits<int>::max()) {
          break;
        }
      }
    }
    return true;
  }
};

/** \} */

};  // namespace draw

}  // namespace blender
