/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BKE_attribute.h"

#include "BLT_translation.hh"

#include "DNA_grease_pencil_types.h"
#include "DNA_scene_types.h"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "RNA_types.hh"
#include "rna_internal.hh"

#include "WM_api.hh"

namespace blender {

const EnumPropertyItem rna_enum_stroke_depth_order_items[] = {
    {0,
     "2D",
     0,
     "2D Layers",
     "Display strokes using Grease Pencil layer order and stroke order to define depth"},
    {GREASE_PENCIL_STROKE_ORDER_3D,
     "3D",
     0,
     "3D Location",
     "Display strokes using real 3D position in 3D space"},
    {0, nullptr, 0, nullptr, nullptr},
};

}

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BKE_attribute.hh"
#  include "BKE_curves.hh"
#  include "BKE_global.hh"
#  include "BKE_grease_pencil.hh"

#  include "BLI_listbase.hh"
#  include "BLI_math_matrix.hh"
#  include "BLI_span.hh"
#  include "BLI_string.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_grease_pencil.hh"

namespace blender {

static GreasePencil *rna_grease_pencil(const PointerRNA *ptr)
{
  return reinterpret_cast<GreasePencil *>(ptr->owner_id);
}

static void rna_grease_pencil_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(&rna_grease_pencil(ptr)->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, rna_grease_pencil(ptr));
}

static void rna_grease_pencil_autolock(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  if (grease_pencil->flag & GREASE_PENCIL_AUTOLOCK_LAYERS) {
    grease_pencil->autolock_inactive_layers();
  }
  else {
    for (Layer *layer : grease_pencil->layers_for_write()) {
      layer->set_locked(false);
    }
  }

  rna_grease_pencil_update(nullptr, nullptr, ptr);
}

static void rna_grease_pencil_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(&rna_grease_pencil(ptr)->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, rna_grease_pencil(ptr));
}

static int rna_Drawing_user_count_get(PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  const GreasePencilDrawing *drawing = static_cast<const GreasePencilDrawing *>(ptr->data);
  return drawing->wrap().user_count();
}

static int rna_GreasePencilDrawing_curve_offset_data_length(PointerRNA *ptr)
{
  const GreasePencilDrawing *drawing = static_cast<GreasePencilDrawing *>(ptr->data);
  if (drawing->geometry.curve_num == 0) {
    return 0;
  }
  return drawing->geometry.curve_num + 1;
}

static void rna_GreasePencilDrawing_curve_offset_data_begin(CollectionPropertyIterator *iter,
                                                            PointerRNA *ptr)
{
  GreasePencilDrawing *drawing = static_cast<GreasePencilDrawing *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           drawing->geometry.wrap().offsets_for_write().data(),
                           sizeof(int),
                           drawing->geometry.curve_num + 1,
                           false,
                           nullptr);
}

static bool rna_GreasePencilDrawing_curve_offset_data_lookup_int(PointerRNA *ptr,
                                                                 int index,
                                                                 PointerRNA *r_ptr)
{
  GreasePencilDrawing *drawing = static_cast<GreasePencilDrawing *>(ptr->data);
  if (drawing->geometry.curve_num == 0 || index < 0 || index >= drawing->geometry.curve_num + 1) {
    return false;
  }
  rna_pointer_create_with_ancestors(
      *ptr, RNA_IntAttributeValue, &drawing->geometry.wrap().offsets_for_write()[index], *r_ptr);
  return true;
}

static void rna_GreasePencilLayer_frames_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  Layer &layer = static_cast<GreasePencilLayer *>(ptr->data)->wrap();
  Span<FramesMapKeyT> sorted_keys = layer.sorted_keys();

  rna_iterator_array_begin(iter,
                           ptr,
                           (void *)sorted_keys.data(),
                           sizeof(FramesMapKeyT),
                           sorted_keys.size(),
                           false,
                           nullptr);
}

static PointerRNA rna_GreasePencilLayer_frames_get(CollectionPropertyIterator *iter)
{
  using namespace bke::greasepencil;
  const FramesMapKeyT frame_key = *static_cast<FramesMapKeyT *>(rna_iterator_array_get(iter));
  const Layer &layer = static_cast<GreasePencilLayer *>(iter->parent.data)->wrap();
  const GreasePencilFrame *frame = layer.frames().lookup_ptr(frame_key);
  return RNA_pointer_create_with_parent(
      iter->parent,
      RNA_GreasePencilFrame,
      static_cast<void *>(const_cast<GreasePencilFrame *>(frame)));
}

static int rna_GreasePencilLayer_frames_length(PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  Layer &layer = static_cast<GreasePencilLayer *>(ptr->data)->wrap();
  return layer.frames().size();
}

static bool rna_GreasePencilLayer_frames_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  using namespace bke::greasepencil;
  Layer &layer = static_cast<GreasePencilLayer *>(ptr->data)->wrap();
  if (index < 0 || index >= layer.sorted_keys().size()) {
    return false;
  }
  const FramesMapKeyT frame_key = layer.sorted_keys()[index];
  const GreasePencilFrame *frame = layer.frames().lookup_ptr(frame_key);
  rna_pointer_create_with_ancestors(*ptr,
                                    RNA_GreasePencilFrame,
                                    static_cast<void *>(const_cast<GreasePencilFrame *>(frame)),
                                    *r_ptr);
  return true;
}

static std::pair<int, const bke::greasepencil::Layer *> find_layer_of_frame(
    const GreasePencil &grease_pencil, const GreasePencilFrame &find_frame)
{
  using namespace bke::greasepencil;
  for (const Layer *layer : grease_pencil.layers()) {
    for (const auto &[key, frame] : layer->frames().items()) {
      if (&frame == &find_frame) {
        return {int(key), layer};
      }
    }
  }
  return {0, nullptr};
}

static std::pair<int, bke::greasepencil::Layer *> find_layer_of_frame(
    GreasePencil &grease_pencil, const GreasePencilFrame &find_frame)
{
  using namespace bke::greasepencil;
  for (Layer *layer : grease_pencil.layers_for_write()) {
    for (const auto &[key, frame] : layer->frames().items()) {
      if (&frame == &find_frame) {
        return {int(key), layer};
      }
    }
  }
  return {0, nullptr};
}

static PointerRNA rna_Frame_drawing_get(PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  GreasePencilFrame &frame_to_find = *static_cast<GreasePencilFrame *>(ptr->data);
  if (frame_to_find.is_end()) {
    return {};
  }

  /* RNA doesn't give access to the parented layer object, so we have to iterate over all layers
   * and search for the matching GreasePencilFrame pointer in the frames collection. */
  auto [frame_number, this_layer] = find_layer_of_frame(grease_pencil, frame_to_find);
  if (this_layer == nullptr) {
    return {};
  }

  const Drawing *drawing = grease_pencil.get_drawing_at(*this_layer, frame_number);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_GreasePencilDrawing, static_cast<void *>(const_cast<Drawing *>(drawing)));
}

static void rna_Frame_drawing_set(PointerRNA *frame_ptr,
                                  const PointerRNA drawing_ptr,
                                  ReportList * /*reports*/)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *rna_grease_pencil(frame_ptr);
  GreasePencilFrame &frame_to_find = *static_cast<GreasePencilFrame *>(frame_ptr->data);
  /* It shouldn't be possible for the user to get an PointerRNA to a frame that just marks the end
   * of another frame. */
  BLI_assert(!frame_to_find.is_end());

  /* RNA doesn't give access to the parented layer object, so we have to iterate over all layers
   * and search for the matching GreasePencilFrame pointer in the frames collection. */
  auto [frame_number, this_layer] = find_layer_of_frame(grease_pencil, frame_to_find);
  /* Layer should exist. */
  BLI_assert(this_layer != nullptr);

  Drawing *dst_drawing = grease_pencil.get_drawing_at(*this_layer, frame_number);
  if (dst_drawing == nullptr) {
    return;
  }
  const Drawing *src_drawing = static_cast<const Drawing *>(drawing_ptr.data);
  if (src_drawing == nullptr) {
    /* Clear the drawing. */
    *dst_drawing = {};
  }
  else {
    *dst_drawing = *src_drawing;
  }
}

static int rna_Frame_frame_number_get(PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  GreasePencilFrame &frame_to_find = *static_cast<GreasePencilFrame *>(ptr->data);

  /* RNA doesn't give access to the parented layer object, so we have to iterate over all layers
   * and search for the matching GreasePencilFrame pointer in the frames collection. */
  auto [frame_number, this_layer] = find_layer_of_frame(grease_pencil, frame_to_find);
  /* Layer should exist. */
  BLI_assert(this_layer != nullptr);
  return frame_number;
}

static void rna_grease_pencil_layer_mask_name_get(PointerRNA *ptr, char *dst)
{
  GreasePencilLayerMask *mask = static_cast<GreasePencilLayerMask *>(ptr->data);
  if (mask->layer_name != nullptr) {
    strcpy(dst, mask->layer_name);
  }
  else {
    dst[0] = '\0';
  }
}

static int rna_grease_pencil_layer_mask_name_length(PointerRNA *ptr)
{
  GreasePencilLayerMask *mask = static_cast<GreasePencilLayerMask *>(ptr->data);
  if (mask->layer_name != nullptr) {
    return strlen(mask->layer_name);
  }
  return 0;
}

static void rna_grease_pencil_layer_mask_name_set(PointerRNA *ptr, const char *value)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  GreasePencilLayerMask *mask = static_cast<GreasePencilLayerMask *>(ptr->data);

  const std::string oldname(mask->layer_name);
  if (bke::greasepencil::TreeNode *node = grease_pencil->find_node_by_name(oldname)) {
    grease_pencil->rename_node(*grease_pencil->id.owner_bmain_for_write(), *node, value);
  }
}

static int rna_grease_pencil_active_mask_index_get(PointerRNA *ptr)
{
  GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ptr->data);
  return layer->active_mask_index;
}

static void rna_grease_pencil_active_mask_index_set(PointerRNA *ptr, int value)
{
  GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ptr->data);
  layer->active_mask_index = value;
}

static void rna_grease_pencil_active_mask_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ptr->data);
  *min = 0;
  *max = max_ii(0, layer->masks.count() - 1);
}

static void tree_node_name_get(bke::greasepencil::TreeNode &node, char *dst)
{
  if (!node.name().is_empty()) {
    strcpy(dst, node.name().c_str());
  }
  else {
    dst[0] = '\0';
  }
}

static int tree_node_name_length(bke::greasepencil::TreeNode &node)
{
  if (!node.name().is_empty()) {
    return node.name().size();
  }
  return 0;
}

static std::optional<std::string> tree_node_name_path(bke::greasepencil::TreeNode &node,
                                                      const char *prefix)
{
  using namespace bke::greasepencil;
  BLI_assert(!node.name().is_empty());
  std::string name_esc = BLI_str_escape(node.name());
  return fmt::format("{}[\"{}\"]", prefix, name_esc);
}

static StructRNA *rna_GreasePencilTreeNode_refine(PointerRNA *ptr)
{
  GreasePencilLayerTreeNode *node = static_cast<GreasePencilLayerTreeNode *>(ptr->data);
  switch (node->type) {
    case GP_LAYER_TREE_LEAF:
      return RNA_GreasePencilLayer;
    case GP_LAYER_TREE_GROUP:
      return RNA_GreasePencilLayerGroup;
    default:
      BLI_assert_unreachable();
  }
  return nullptr;
}

static void rna_GreasePencilTreeNode_name_get(PointerRNA *ptr, char *value)
{
  GreasePencilLayerTreeNode *node = static_cast<GreasePencilLayerTreeNode *>(ptr->data);
  tree_node_name_get(node->wrap(), value);
}

static int rna_GreasePencilTreeNode_name_length(PointerRNA *ptr)
{
  GreasePencilLayerTreeNode *node = static_cast<GreasePencilLayerTreeNode *>(ptr->data);
  return tree_node_name_length(node->wrap());
}

static void rna_GreasePencilTreeNode_name_set(PointerRNA *ptr, const char *value)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  GreasePencilLayerTreeNode *node = static_cast<GreasePencilLayerTreeNode *>(ptr->data);

  grease_pencil->rename_node(*grease_pencil->id.owner_bmain_for_write(), node->wrap(), value);
}

static PointerRNA rna_GreasePencilTreeNode_parent_layer_group_get(PointerRNA *ptr)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  GreasePencilLayerTreeNode *node = static_cast<GreasePencilLayerTreeNode *>(ptr->data);
  /* Return 'None' when node is in the root group. This group is not meant to be seen. */
  if (node->parent == nullptr || node->parent == grease_pencil->root_group_ptr) {
    return {};
  }
  return RNA_pointer_create_with_parent(
      *ptr, RNA_GreasePencilLayerGroup, static_cast<void *>(node->parent));
}

static int rna_GreasePencilTreeNode_channel_color_editable(const PointerRNA * /*ptr*/,
                                                           const char **r_info)
{
  if (U.animation_flag & USER_ANIM_SHOW_CHANNEL_GROUP_COLORS) {
    return PROP_EDITABLE;
  }

  *r_info = TIP_("Channel colors are disabled in Animation Preferences");
  return 0;
}

static void rna_iterator_grease_pencil_layers_begin(CollectionPropertyIterator *iter,
                                                    PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  const Span<const Layer *> layers = grease_pencil->layers();

  iter->internal.count.item = 0;
  iter->valid = !layers.is_empty();
}

static void rna_iterator_grease_pencil_layers_next(CollectionPropertyIterator *iter)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = static_cast<GreasePencil *>(iter->parent.data);
  const Span<const Layer *> layers = grease_pencil->layers();

  iter->internal.count.item++;
  iter->valid = layers.index_range().contains(iter->internal.count.item);
}

static PointerRNA rna_iterator_grease_pencil_layers_get(CollectionPropertyIterator *iter)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = static_cast<GreasePencil *>(iter->parent.data);
  Span<Layer *> layers = grease_pencil->layers_for_write();

  return RNA_pointer_create_discrete(iter->parent.owner_id,
                                     RNA_GreasePencilLayer,
                                     static_cast<void *>(layers[iter->internal.count.item]));
}

static int rna_iterator_grease_pencil_layers_length(PointerRNA *ptr)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  return grease_pencil->layers().size();
}

static std::optional<std::string> rna_GreasePencilLayer_path(const PointerRNA *ptr)
{
  GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ptr->data);
  return tree_node_name_path(layer->wrap().as_node(), "layers");
}

static int rna_GreasePencilLayer_pass_index_get(PointerRNA *ptr)
{
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  const VArray layer_passes = *grease_pencil.attributes().lookup_or_default<int>(
      "pass_index", bke::AttrDomain::Layer, 0);
  return layer_passes[layer_idx];
}

static void rna_GreasePencilLayer_pass_index_set(PointerRNA *ptr, int value)
{
  GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  bke::SpanAttributeWriter<int> layer_passes =
      grease_pencil.attributes_for_write().ensure_for_write_span<int>("pass_index",
                                                                      bke::AttrDomain::Layer);
  layer_passes.span[layer_idx] = std::max(0, value);
  layer_passes.finish();
}

static void rna_GreasePencilLayer_parent_set(PointerRNA *ptr,
                                             PointerRNA value,
                                             ReportList * /*reports*/)
{
  bke::greasepencil::Layer &layer = static_cast<GreasePencilLayer *>(ptr->data)->wrap();
  Object *parent = static_cast<Object *>(value.data);

  ed::greasepencil::grease_pencil_layer_parent_set(layer, parent, layer.parent_bone_name(), false);
}

static void rna_GreasePencilLayer_bone_set(PointerRNA *ptr, const char *value)
{
  bke::greasepencil::Layer &layer = static_cast<GreasePencilLayer *>(ptr->data)->wrap();

  ed::greasepencil::grease_pencil_layer_parent_set(layer, layer.parent, value, false);
}

static void rna_GreasePencilLayer_tint_color_get(PointerRNA *ptr, float *values)
{
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  const VArray tint_colors = *grease_pencil.attributes().lookup_or_default<ColorGeometry4f>(
      "tint_color", bke::AttrDomain::Layer, ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f));
  copy_v3_v3(values, tint_colors[layer_idx]);
}

static void rna_GreasePencilLayer_tint_color_set(PointerRNA *ptr, const float *values)
{
  GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  bke::SpanAttributeWriter<ColorGeometry4f> tint_colors =
      grease_pencil.attributes_for_write().ensure_for_write_span<ColorGeometry4f>(
          "tint_color",
          bke::AttrDomain::Layer,
          bke::AttributeInitValue(ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f)));
  copy_v3_v3(tint_colors.span[layer_idx], values);
  tint_colors.finish();
}

static float rna_GreasePencilLayer_tint_factor_get(PointerRNA *ptr)
{
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  const VArray tint_colors = *grease_pencil.attributes().lookup_or_default<ColorGeometry4f>(
      "tint_color", bke::AttrDomain::Layer, ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f));
  return tint_colors[layer_idx][3];
}

static void rna_GreasePencilLayer_tint_factor_set(PointerRNA *ptr, const float value)
{
  GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  bke::SpanAttributeWriter<ColorGeometry4f> tint_colors =
      grease_pencil.attributes_for_write().ensure_for_write_span<ColorGeometry4f>(
          "tint_color",
          bke::AttrDomain::Layer,
          bke::AttributeInitValue(ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f)));
  tint_colors.span[layer_idx][3] = value;
  tint_colors.finish();
}

static float rna_GreasePencilLayer_radius_offset_get(PointerRNA *ptr)
{
  const GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  const VArray radius_offsets = *grease_pencil.attributes().lookup_or_default<float>(
      "radius_offset", bke::AttrDomain::Layer, 0.0f);
  return radius_offsets[layer_idx];
}

static void rna_GreasePencilLayer_radius_offset_set(PointerRNA *ptr, const float value)
{
  GreasePencil &grease_pencil = *rna_grease_pencil(ptr);
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  const int layer_idx = *grease_pencil.get_layer_index(layer);

  bke::SpanAttributeWriter<float> radius_offsets =
      grease_pencil.attributes_for_write().ensure_for_write_span<float>(
          "radius_offset", bke::AttrDomain::Layer, bke::AttributeInitValue(0.0f));
  radius_offsets.span[layer_idx] = value;
  radius_offsets.finish();
}

static void rna_GreasePencilLayer_matrix_local_get(PointerRNA *ptr, float *values)
{
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  std::copy_n(layer.local_transform().base_ptr(), 16, values);
}

static void rna_GreasePencilLayer_matrix_parent_inverse_get(PointerRNA *ptr, float *values)
{
  const bke::greasepencil::Layer &layer =
      static_cast<const GreasePencilLayer *>(ptr->data)->wrap();
  std::copy_n(layer.parent_inverse().base_ptr(), 16, values);
}

static PointerRNA rna_GreasePencil_active_layer_get(PointerRNA *ptr)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  if (grease_pencil->has_active_layer()) {
    return RNA_pointer_create_with_parent(
        *ptr, RNA_GreasePencilLayer, static_cast<void *>(grease_pencil->get_active_layer()));
  }
  return {};
}

static void rna_GreasePencil_active_layer_set(PointerRNA *ptr,
                                              PointerRNA value,
                                              ReportList * /*reports*/)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  grease_pencil->set_active_layer(static_cast<bke::greasepencil::Layer *>(value.data));
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED | NA_SELECTED, grease_pencil);
}

static PointerRNA rna_GreasePencil_active_group_get(PointerRNA *ptr)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  if (grease_pencil->has_active_group()) {
    return RNA_pointer_create_with_parent(
        *ptr, RNA_GreasePencilLayerGroup, static_cast<void *>(grease_pencil->get_active_group()));
  }
  return {};
}

static void rna_GreasePencil_active_group_set(PointerRNA *ptr,
                                              PointerRNA value,
                                              ReportList * /*reports*/)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  TreeNode *node = static_cast<TreeNode *>(value.data);
  if (node->is_group()) {
    grease_pencil->set_active_node(node);
    WM_main_add_notifier(NC_GPENCIL | NA_EDITED | NA_SELECTED, grease_pencil);
  }
}

static std::optional<std::string> rna_GreasePencilLayerGroup_path(const PointerRNA *ptr)
{
  GreasePencilLayerTreeGroup *group = static_cast<GreasePencilLayerTreeGroup *>(ptr->data);
  return tree_node_name_path(group->wrap().as_node(), "layer_groups");
}

static void rna_GreasePencilLayerGroup_is_expanded_set(PointerRNA *ptr, const bool value)
{
  GreasePencilLayerTreeGroup *group = static_cast<GreasePencilLayerTreeGroup *>(ptr->data);
  group->wrap().set_expanded(value);
}

static void rna_GreasePencilLayerGroup_children_begin(CollectionPropertyIterator *iter,
                                                      PointerRNA *ptr)
{
  using namespace blender::bke::greasepencil;
  LayerGroup *layer_group = static_cast<LayerGroup *>(ptr->data);
  ListBaseT<GreasePencilLayerTreeNode> *children = &layer_group->children;

  rna_iterator_listbase_begin(iter, ptr, children, nullptr);
}

static void rna_GreasePencilLayerGroup_children_next(CollectionPropertyIterator *iter)
{
  rna_iterator_listbase_next(iter);
}

static PointerRNA rna_GreasePencilLayerGroup_children_get(CollectionPropertyIterator *iter)
{
  return RNA_pointer_create_discrete(
      iter->parent.owner_id, RNA_GreasePencilTreeNode, rna_iterator_listbase_get(iter));
}

static int rna_GreasePencilLayerGroup_children_length(PointerRNA *ptr)
{
  using namespace blender::bke::greasepencil;
  TreeNode *node = static_cast<TreeNode *>(ptr->data);

  BLI_assert(node->is_group());

  return node->as_group().num_direct_nodes();
}

static bool rna_GreasePencilLayerGroup_children_lookup_int(PointerRNA *ptr,
                                                           int index,
                                                           PointerRNA *r_ptr)
{
  using namespace blender::bke::greasepencil;
  LayerGroup *layer_group = static_cast<LayerGroup *>(ptr->data);
  ListBaseT<GreasePencilLayerTreeNode> *lb = &layer_group->children;

  *r_ptr = rna_listbase_lookup_int(ptr, RNA_GreasePencilTreeNode, lb, index);
  return true;
}

static void rna_iterator_grease_pencil_layer_groups_begin(CollectionPropertyIterator *iter,
                                                          PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  const Span<const LayerGroup *> groups = grease_pencil->layer_groups();

  iter->internal.count.item = 0;
  iter->valid = !groups.is_empty();
}

static void rna_iterator_grease_pencil_layer_groups_next(CollectionPropertyIterator *iter)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = static_cast<GreasePencil *>(iter->parent.data);
  const Span<const LayerGroup *> groups = grease_pencil->layer_groups();

  iter->internal.count.item++;
  iter->valid = groups.index_range().contains(iter->internal.count.item);
}

static PointerRNA rna_iterator_grease_pencil_layer_groups_get(CollectionPropertyIterator *iter)
{
  using namespace bke::greasepencil;
  GreasePencil *grease_pencil = static_cast<GreasePencil *>(iter->parent.data);
  Span<LayerGroup *> groups = grease_pencil->layer_groups_for_write();

  return RNA_pointer_create_discrete(iter->parent.owner_id,
                                     RNA_GreasePencilLayerGroup,
                                     static_cast<void *>(groups[iter->internal.count.item]));
}

static int rna_iterator_grease_pencil_layer_groups_length(PointerRNA *ptr)
{
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  return grease_pencil->layer_groups().size();
}

static void rna_iterator_grease_pencil_root_nodes_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  using namespace blender::bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);

  LayerGroup &root_group = grease_pencil->root_group();
  ListBaseT<GreasePencilLayerTreeNode> *children = &root_group.children;

  rna_iterator_listbase_begin(iter, ptr, children, nullptr);
}

static void rna_iterator_grease_pencil_root_nodes_next(CollectionPropertyIterator *iter)
{
  rna_iterator_listbase_next(iter);
}

static PointerRNA rna_iterator_grease_pencil_root_nodes_get(CollectionPropertyIterator *iter)
{
  return RNA_pointer_create_discrete(
      iter->parent.owner_id, RNA_GreasePencilTreeNode, rna_iterator_listbase_get(iter));
}

static int rna_iterator_grease_pencil_root_nodes_length(PointerRNA *ptr)
{
  using namespace blender::bke::greasepencil;
  GreasePencil *grease_pencil = rna_grease_pencil(ptr);
  return grease_pencil->root_group().num_direct_nodes();
}

static int rna_group_color_tag_get(PointerRNA *ptr)
{
  using namespace bke::greasepencil;
  GreasePencilLayerTreeGroup *group = static_cast<GreasePencilLayerTreeGroup *>(ptr->data);
  return group->color_tag;
}

static void rna_group_color_tag_set(PointerRNA *ptr, int value)
{
  GreasePencilLayerTreeGroup *group = static_cast<GreasePencilLayerTreeGroup *>(ptr->data);
  group->color_tag = GroupColorTag(value);
  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_SELECTED, nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_grease_pencil_drawing(BlenderRNA *brna)
{
  static const EnumPropertyItem rna_enum_drawing_type_items[] = {
      {GP_DRAWING, "DRAWING", 0, "Drawing", ""},
      {GP_DRAWING_REFERENCE, "REFERENCE", 0, "Reference", ""},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilDrawing");
  srna.sdna("GreasePencilDrawing")
      .label("Grease Pencil Drawing")
      .description("A Grease Pencil drawing");

  /* Type. */
  srna.add_enum("type")
      .sdna("base.type")
      .items(rna_enum_drawing_type_items)
      .editable(false)
      .label("Type")
      .description("Drawing type")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* User Count. */
  srna.add_int("user_count")
      .funcs("rna_Drawing_user_count_get")
      .editable(false)
      .label("User Count")
      .description("The number of keyframes this drawing is used by")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Curve offsets. */
  srna.add_collection("curve_offsets")
      .struct_type("IntAttributeValue")
      .override_ignore()
      .funcs("rna_GreasePencilDrawing_curve_offset_data_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_GreasePencilDrawing_curve_offset_data_length",
             "rna_GreasePencilDrawing_curve_offset_data_lookup_int")
      .editable(false)
      .label("Curve Offsets")
      .description("Offset indices of the first point of each curve")
      .update("rna_grease_pencil_update");

  RNA_api_grease_pencil_drawing(srna);

  /* Attributes. */
  rna_def_attributes_common(srna, AttributeOwnerType::GreasePencilDrawing);
}

static void rna_def_grease_pencil_frame(BlenderRNA *brna)
{
  static const EnumPropertyItem rna_enum_keyframe_type_items[] = {
      {BEZT_KEYTYPE_KEYFRAME,
       "KEYFRAME",
       ICON_KEYTYPE_KEYFRAME_VEC,
       "Keyframe",
       "Normal keyframe, e.g. for key poses"},
      {BEZT_KEYTYPE_BREAKDOWN,
       "BREAKDOWN",
       ICON_KEYTYPE_BREAKDOWN_VEC,
       "Breakdown",
       "A breakdown pose, e.g. for transitions between key poses"},
      {BEZT_KEYTYPE_MOVEHOLD,
       "MOVING_HOLD",
       ICON_KEYTYPE_MOVING_HOLD_VEC,
       "Moving Hold",
       "A keyframe that is part of a moving hold"},
      {BEZT_KEYTYPE_EXTREME,
       "EXTREME",
       ICON_KEYTYPE_EXTREME_VEC,
       "Extreme",
       "An 'extreme' pose, or some other purpose as needed"},
      {BEZT_KEYTYPE_JITTER,
       "JITTER",
       ICON_KEYTYPE_JITTER_VEC,
       "Jitter",
       "A filler or baked keyframe for keying on ones, or some other purpose as needed"},
      {BEZT_KEYTYPE_GENERATED,
       "GENERATED",
       ICON_KEYTYPE_GENERATED_VEC,
       "Generated",
       "A key generated automatically by a tool, not manually created"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilFrame");
  srna.sdna("GreasePencilFrame")
      .label("Grease Pencil Frame")
      .description("A Grease Pencil keyframe");

  /* Drawing. */
  srna.add_pointer("drawing")
      .struct_type("GreasePencilDrawing")
      .funcs("rna_Frame_drawing_get", "rna_Frame_drawing_set")
      .editable()
      .label("Drawing")
      .description("A Grease Pencil drawing")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Frame number. */
  srna.add_int("frame_number")
      /* TODO: Make property editable, ensure frame number isn't already in use. */
      .editable(false)
      .funcs("rna_Frame_frame_number_get")
      .range(MINAFRAME, MAXFRAME)
      .label("Frame Number")
      .description("The frame number in the scene")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Selection status. */
  srna.add_bool("select")
      .sdna("flag", GP_FRAME_SELECTED)
      .label("Select")
      .description("Frame Selection in the Dope Sheet")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Keyframe type. */
  srna.add_enum("keyframe_type")
      .sdna("type")
      .animatable(false)
      .items(rna_enum_keyframe_type_items)
      .label("Keyframe Type")
      .description("Type of keyframe")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");
}

static void rna_def_grease_pencil_frames(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("GreasePencilFrames");
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilFrames");
  srna.sdna("GreasePencilLayer")
      .label("Grease Pencil Frames")
      .description("Collection of Grease Pencil frames");

  RNA_api_grease_pencil_frames(srna);
}

static void rna_def_grease_pencil_layer_mask(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLayerMask");
  srna.sdna("GreasePencilLayerMask")
      .label("Grease Pencil Masking Layers")
      .description("List of Mask Layers");
  // .path_func("rna_GreasePencilLayerMask_path")

  srna.add_string("name")
      .label("Layer")
      .description("Mask layer name")
      .sdna("layer_name")
      .funcs("rna_grease_pencil_layer_mask_name_get",
             "rna_grease_pencil_layer_mask_name_length",
             "rna_grease_pencil_layer_mask_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .name_property()
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA | NA_RENAME);

  srna.add_bool("hide")
      .sdna("flag", GP_LAYER_MASK_HIDE)
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide")
      .description("Set mask Visibility")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("invert")
      .sdna("flag", GP_LAYER_MASK_INVERT)
      .icon(ICON_SELECT_INTERSECT, 1)
      .label("Invert")
      .description("Invert mask")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");
}

static void rna_def_grease_pencil_layer_masks(BlenderRNA *brna,
                                              rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("GreasePencilLayerMasks");
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLayerMasks");
  srna.sdna("GreasePencilLayer")
      .label("Grease Pencil Mask Layers")
      .description("Collection of Grease Pencil masking layers");

  srna.add_int("active_mask_index", PROP_UNSIGNED)
      .animatable(false)
      .funcs("rna_grease_pencil_active_mask_index_get",
             "rna_grease_pencil_active_mask_index_set",
             "rna_grease_pencil_active_mask_index_range")
      .label("Active Layer Mask Index")
      .description("Active index in layer mask array");
  RNA_api_grease_pencil_layer_masks(srna);
}

static void rna_def_grease_pencil_tree_node(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilTreeNode");
  srna.label("Tree Node")
      .description("Grease Pencil node in the layer tree. Either a layer or a group")
      .sdna("GreasePencilLayerTreeNode")
      .refine_func("rna_GreasePencilTreeNode_refine");

  /* Name. */
  srna.add_string("name")
      .label("Name")
      .description("The name of the tree node")
      .funcs("rna_GreasePencilTreeNode_name_get",
             "rna_GreasePencilTreeNode_name_length",
             "rna_GreasePencilTreeNode_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .name_property()
      .update(NC_GPENCIL | ND_DATA | NA_RENAME, "rna_grease_pencil_update");

  /* Visibility. */
  srna.add_bool("hide")
      .sdna("flag", GP_LAYER_TREE_NODE_HIDE)
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide")
      .description("Set tree node visibility")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Lock. */
  srna.add_bool("lock")
      .sdna("flag", GP_LAYER_TREE_NODE_LOCKED)
      .icon(ICON_UNLOCKED, 1)
      .label("Locked")
      .description("Protect tree node from editing")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Select. */
  srna.add_bool("select")
      .sdna("flag", GP_LAYER_TREE_NODE_SELECT)
      .label("Select")
      .description("Tree node is selected")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Onion Skinning. */
  srna.add_bool("use_onion_skinning")
      .icon(ICON_ONIONSKIN_OFF, 1)
      .sdna_negative("flag", GP_LAYER_TREE_NODE_HIDE_ONION_SKINNING)
      .label("Onion Skinning")
      .description("Display onion skins before and after the current frame")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Use Masks. */
  srna.add_bool("use_masks")
      .icon(ICON_CLIPUV_HLT, -1)
      .sdna_negative("flag", GP_LAYER_TREE_NODE_HIDE_MASKS)
      .label("Use Masks")
      .description(
          "The visibility of drawings in this tree node is affected by the layers in the masks "
          "list")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Channel color. */
  srna.add_float_array("channel_color", 3, PROP_COLOR)
      .sdna("color")
      .editable_func("rna_GreasePencilTreeNode_channel_color_editable")
      .label("Channel Color")
      .description("Color of the channel in the dope sheet")
      .update(NC_GPENCIL | NA_EDITED);

  /* Next tree node. */
  srna.add_pointer("next_node")
      .sdna("next")
      .struct_type("GreasePencilTreeNode")
      .label("Next Node")
      .description("The layer tree node after (i.e. above) this one")
      .editable(false)
      .animatable(false)
      .override_no_comparison();

  /* Previous tree node. */
  srna.add_pointer("prev_node")
      .sdna("prev")
      .struct_type("GreasePencilTreeNode")
      .label("Previous Node")
      .description("The layer tree node before (i.e. below) this one")
      .editable(false)
      .animatable(false)
      .override_no_comparison();

  /* Parent group. */
  srna.add_pointer("parent_group")
      .struct_type("GreasePencilLayerGroup")
      .funcs("rna_GreasePencilTreeNode_parent_layer_group_get")
      .label("Parent Layer Group")
      .description("The parent group of this layer tree node")
      .editable(false)
      .animatable(false)
      .override_no_comparison();
}

static void rna_def_grease_pencil_layer(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem rna_enum_layer_blend_modes_items[] = {
      {GP_LAYER_BLEND_NONE, "REGULAR", 0, "Regular", ""},
      {GP_LAYER_BLEND_HARDLIGHT, "HARDLIGHT", 0, "Hard Light", ""},
      {GP_LAYER_BLEND_ADD, "ADD", 0, "Add", ""},
      {GP_LAYER_BLEND_SUBTRACT, "SUBTRACT", 0, "Subtract", ""},
      {GP_LAYER_BLEND_MULTIPLY, "MULTIPLY", 0, "Multiply", ""},
      {GP_LAYER_BLEND_DIVIDE, "DIVIDE", 0, "Divide", ""},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLayer", "GreasePencilTreeNode");
  srna.sdna("GreasePencilLayer")
      .label("Grease Pencil Layer")
      .description("Collection of related drawings")
      .path_func("rna_GreasePencilLayer_path");

  /* Frames. */
  prop = srna.add_collection("frames")
             .struct_type("GreasePencilFrame")
             .label("Frames")
             .description("Grease Pencil frames")
             .funcs("rna_GreasePencilLayer_frames_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_GreasePencilLayer_frames_get",
                    "rna_GreasePencilLayer_frames_length",
                    "rna_GreasePencilLayer_frames_lookup_int");
  rna_def_grease_pencil_frames(brna, prop);

  /* Mask Layers */
  prop = srna.add_collection("mask_layers")
             .sdna("masks")
             .struct_type("GreasePencilLayerMask")
             .label("Masks")
             .description("List of Masking Layers");
  rna_def_grease_pencil_layer_masks(brna, prop);

  /* Lock Frame. */
  srna.add_bool("lock_frame")
      .sdna_struct("GreasePencilLayerTreeNode", "flag", GP_LAYER_TREE_NODE_MUTE)
      .icon(ICON_UNLOCKED, 1)
      .animatable(false)
      .label("Frame Locked")
      .description("Lock current frame displayed by layer")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Opacity */
  srna.add_float("opacity", PROP_FACTOR)
      .sdna_struct("GreasePencilLayer", "opacity")
      .label("Opacity")
      .description("Layer Opacity")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Tint Color. */
  srna.add_float_array("tint_color", 3, PROP_COLOR)
      .funcs("rna_GreasePencilLayer_tint_color_get", "rna_GreasePencilLayer_tint_color_set")
      .range(0.0f, 1.0f)
      .label("Tint Color")
      .description("Color for tinting stroke colors")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Tint Factor. */
  srna.add_float("tint_factor", PROP_FACTOR)
      .funcs("rna_GreasePencilLayer_tint_factor_get", "rna_GreasePencilLayer_tint_factor_set")
      .range(0.0f, 1.0f)
      .label("Tint Factor")
      .description("Factor of tinting color")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Radius Offset. */
  srna.add_float("radius_offset", PROP_TRANSLATION)
      .funcs("rna_GreasePencilLayer_radius_offset_get", "rna_GreasePencilLayer_radius_offset_set")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Radius Offset")
      .description("Radius change to apply to current strokes")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("use_lights")
      .sdna_struct("GreasePencilLayerTreeNode", "flag", GP_LAYER_TREE_NODE_USE_LIGHTS)
      .label("Use Lights")
      .description("Enable the use of lights on stroke and fill materials")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Pass index for modifiers. */
  srna.add_int("pass_index", PROP_UNSIGNED)
      .label("Pass Index")
      .description(
          "Identifier that can be used with some modifiers to restrict their "
          "influence to only certain layers")
      .funcs("rna_GreasePencilLayer_pass_index_get", "rna_GreasePencilLayer_pass_index_set")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_pointer("parent")
      .struct_type("Object")
      .funcs(nullptr, "rna_GreasePencilLayer_parent_set")
      .editable()
      .id_self_check()
      .overridable_library()
      .label("Parent")
      .description("Parent object")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_dependency_update");

  srna.add_string("parent_bone")
      .sdna("parsubstr")
      .funcs(nullptr, nullptr, "rna_GreasePencilLayer_bone_set")
      .label("Parent Bone")
      .description("Name of parent bone. Only used when the parent object is an armature.")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_dependency_update");

  srna.add_float_array("translation", 3, PROP_TRANSLATION)
      .sdna("translation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Translation")
      .description("Translation of the layer")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_float_array("rotation", 3, PROP_EULER)
      .sdna("rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Rotation")
      .description("Euler rotation of the layer")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .sdna("scale")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .label("Scale")
      .description("Scale of the layer")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_string("viewlayer_render")
      .sdna("viewlayername")
      .label("ViewLayer")
      .description(
          "Only include Layer in this View Layer render output (leave blank to include always)");

  srna.add_bool("use_viewlayer_masks")
      .sdna_negative_struct(
          "GreasePencilLayerTreeNode", "flag", GP_LAYER_TREE_NODE_DISABLE_MASKS_IN_VIEWLAYER)
      .label("Use Masks in Render")
      .description("Include the mask layers when rendering the view-layer")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_enum("blend_mode")
      .sdna("blend_mode")
      .items(rna_enum_layer_blend_modes_items)
      .label("Blend Mode")
      .description("Blend mode")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("ignore_locked_materials")
      .sdna_struct("GreasePencilLayerTreeNode", "flag", GP_LAYER_TREE_NODE_IGNORE_LOCKED_MATERIALS)
      .animatable(false)
      .label("Ignore Material Locking")
      .description("Allow editing strokes even if they use locked materials")
      .update(NC_GPENCIL | ND_DATA);
  /* Local transformation matrix. */
  srna.add_float_array("matrix_local", {4, 4}, PROP_MATRIX)
      .editable(false)
      .label("Local Matrix")
      .description("Local transformation matrix of the layer")
      .funcs("rna_GreasePencilLayer_matrix_local_get")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Inverse transform of layer's parent. */
  srna.add_float_array("matrix_parent_inverse", {4, 4}, PROP_MATRIX)
      .editable(false)
      .label("Inverse Parent Matrix")
      .description("Inverse of layer's parent transformation matrix")
      .funcs("rna_GreasePencilLayer_matrix_parent_inverse_get");

  RNA_api_grease_pencil_layer(srna);
}

static void rna_def_grease_pencil_layers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("GreasePencilv3Layers");
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilv3Layers");
  srna.sdna("GreasePencil")
      .label("Grease Pencil Layers")
      .description("Collection of Grease Pencil layers");

  srna.add_pointer("active")
      .struct_type("GreasePencilLayer")
      .funcs("rna_GreasePencil_active_layer_get", "rna_GreasePencil_active_layer_set")
      .editable()
      .label("Active Layer")
      .description("Active Grease Pencil layer")
      .update(NC_GPENCIL | ND_DATA | NA_SELECTED);

  RNA_api_grease_pencil_layers(srna);
}

const EnumPropertyItem enum_layergroup_color_items[] = {
    {LAYERGROUP_COLOR_NONE, "NONE", ICON_X, "Reset color tag", ""},
    {LAYERGROUP_COLOR_01, "COLOR1", ICON_LAYERGROUP_COLOR_01, "Color tag 1", ""},
    {LAYERGROUP_COLOR_02, "COLOR2", ICON_LAYERGROUP_COLOR_02, "Color tag 2", ""},
    {LAYERGROUP_COLOR_03, "COLOR3", ICON_LAYERGROUP_COLOR_03, "Color tag 3", ""},
    {LAYERGROUP_COLOR_04, "COLOR4", ICON_LAYERGROUP_COLOR_04, "Color tag 4", ""},
    {LAYERGROUP_COLOR_05, "COLOR5", ICON_LAYERGROUP_COLOR_05, "Color tag 5", ""},
    {LAYERGROUP_COLOR_06, "COLOR6", ICON_LAYERGROUP_COLOR_06, "Color tag 6", ""},
    {LAYERGROUP_COLOR_07, "COLOR7", ICON_LAYERGROUP_COLOR_07, "Color tag 7", ""},
    {LAYERGROUP_COLOR_08, "COLOR8", ICON_LAYERGROUP_COLOR_08, "Color tag 8", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_grease_pencil_layer_group(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "GreasePencilLayerGroup", "GreasePencilTreeNode");
  srna.sdna("GreasePencilLayerTreeGroup")
      .label("Grease Pencil Layer Group")
      .description("Group of Grease Pencil layers")
      .icon(ICON_GREASEPENCIL_LAYER_GROUP)
      .path_func("rna_GreasePencilLayerGroup_path");

  /* Expanded */
  srna.add_bool("is_expanded")
      .sdna_struct("GreasePencilLayerTreeNode", "flag", GP_LAYER_TREE_NODE_EXPANDED)
      .label("Expanded")
      .description("The layer group is expanded in the UI")
      .library_editable()
      .overridable_library()
      .funcs(nullptr, "rna_GreasePencilLayerGroup_is_expanded_set")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Color tag. */
  srna.add_enum("color_tag")
      .funcs("rna_group_color_tag_get", "rna_group_color_tag_set")
      .items(enum_layergroup_color_items);

  /* Children */
  srna.add_collection("children")
      .struct_type("GreasePencilTreeNode")
      .funcs("rna_GreasePencilLayerGroup_children_begin",
             "rna_GreasePencilLayerGroup_children_next",
             nullptr,
             "rna_GreasePencilLayerGroup_children_get",
             "rna_GreasePencilLayerGroup_children_length",
             "rna_GreasePencilLayerGroup_children_lookup_int")
      .label("Children")
      .description(
          "The direct children of this layer group. Ordered by stack order, "
          "meaning the first child is the bottom most child in the layer tree.");
}

static void rna_def_grease_pencil_layer_groups(BlenderRNA *brna,
                                               rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("GreasePencilv3LayerGroup");
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilv3LayerGroup");
  srna.sdna("GreasePencil")
      .label("Grease Pencil Group")
      .description("Collection of Grease Pencil layers");

  srna.add_pointer("active")
      .struct_type("GreasePencilLayerGroup")
      .funcs("rna_GreasePencil_active_group_get", "rna_GreasePencil_active_group_set")
      .editable()
      .label("Active Layer Group")
      .description("Active Grease Pencil layer group")
      .update(NC_GPENCIL | ND_DATA | NA_SELECTED);

  RNA_api_grease_pencil_layer_groups(srna);
}

static void rna_def_grease_pencil_onion_skinning(rna::StructBuilder srna)
{
  static const EnumPropertyItem prop_enum_onion_modes_items[] = {
      {GP_ONION_SKINNING_MODE_ABSOLUTE,
       "ABSOLUTE",
       0,
       "Frames",
       "Frames in absolute range of the scene frame"},
      {GP_ONION_SKINNING_MODE_RELATIVE,
       "RELATIVE",
       0,
       "Keyframes",
       "Frames in relative range of the Grease Pencil keyframes"},
      {GP_ONION_SKINNING_MODE_SELECTED, "SELECTED", 0, "Selected", "Only selected keyframes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_enum_onion_keyframe_type_items[] = {
      {GREASE_PENCIL_ONION_SKINNING_FILTER_ALL, "ALL", 0, "All", "Include all Keyframe types"},
      {GP_ONION_SKINNING_FILTER_KEYTYPE_KEYFRAME,
       "KEYFRAME",
       ICON_KEYTYPE_KEYFRAME_VEC,
       "Keyframe",
       "Normal keyframe, e.g. for key poses"},
      {GP_ONION_SKINNING_FILTER_KEYTYPE_BREAKDOWN,
       "BREAKDOWN",
       ICON_KEYTYPE_BREAKDOWN_VEC,
       "Breakdown",
       "A breakdown pose, e.g. for transitions between key poses"},
      {GP_ONION_SKINNING_FILTER_KEYTYPE_MOVEHOLD,
       "MOVING_HOLD",
       ICON_KEYTYPE_MOVING_HOLD_VEC,
       "Moving Hold",
       "A keyframe that is part of a moving hold"},
      {GP_ONION_SKINNING_FILTER_KEYTYPE_EXTREME,
       "EXTREME",
       ICON_KEYTYPE_EXTREME_VEC,
       "Extreme",
       "An 'extreme' pose, or some other purpose as needed"},
      {GP_ONION_SKINNING_FILTER_KEYTYPE_JITTER,
       "JITTER",
       ICON_KEYTYPE_JITTER_VEC,
       "Jitter",
       "A filler or baked keyframe for keying on ones, or some other purpose as needed"},
      {BEZT_KEYTYPE_GENERATED,
       "GENERATED",
       ICON_KEYTYPE_GENERATED_VEC,
       "Generated",
       "A key generated automatically by a tool, not manually created"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_int("ghost_before_range")
      .sdna("onion_skinning_settings.num_frames_before")
      .range(0, 120)
      .animatable(false)
      .label("Frames Before")
      .description(
          "Maximum number of frames to show before current frame "
          "(0 = don't show any frames before current)")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_int("ghost_after_range")
      .sdna("onion_skinning_settings.num_frames_after")
      .range(0, 120)
      .animatable(false)
      .label("Frames After")
      .description(
          "Maximum number of frames to show after current frame "
          "(0 = don't show any frames after current)")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("use_ghost_custom_colors")
      .sdna("onion_skinning_settings.flag", GP_ONION_SKINNING_USE_CUSTOM_COLORS)
      .animatable(false)
      .label("Use Custom Ghost Colors")
      .description("Use custom colors for ghost frames")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_float_array("before_color", 3, PROP_COLOR)
      .sdna("onion_skinning_settings.color_before")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Before Color")
      .description("Base color for ghosts before the active frame")
      .update(NC_SCREEN | NC_SCENE | ND_TOOLSETTINGS | ND_DATA | NC_GPENCIL,
              "rna_grease_pencil_update");

  srna.add_float_array("after_color", 3, PROP_COLOR)
      .sdna("onion_skinning_settings.color_after")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("After Color")
      .description("Base color for ghosts after the active frame")
      .update(NC_SCREEN | NC_SCENE | ND_TOOLSETTINGS | ND_DATA | NC_GPENCIL,
              "rna_grease_pencil_update");

  srna.add_enum("onion_mode")
      .sdna("onion_skinning_settings.mode")
      .items(prop_enum_onion_modes_items)
      .animatable(false)
      .label("Mode")
      .description("Mode to display frames")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_enum("onion_keyframe_type")
      .sdna("onion_skinning_settings.filter")
      .animatable(false)
      .items(prop_enum_onion_keyframe_type_items)
      .label("Filter by Type")
      .description("Type of keyframe (for filtering)")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("use_onion_fade")
      .sdna("onion_skinning_settings.flag", GP_ONION_SKINNING_USE_FADE)
      .animatable(false)
      .label("Fade")
      .description("Display onion keyframes with a fade in color transparency")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_bool("use_onion_loop")
      .sdna("onion_skinning_settings.flag", GP_ONION_SKINNING_SHOW_LOOP)
      .animatable(false)
      .label("Show Start Frame")
      .description("Display onion keyframes for looping animations")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  srna.add_float("onion_factor")
      .sdna("onion_skinning_settings.opacity")
      .range(0.0, 1.0f)
      .animatable(false)
      .label("Onion Opacity")
      .description("Change fade opacity of displayed onion frames")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");
}

static void rna_def_grease_pencil_data(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencil", "ID");
  srna.sdna("GreasePencil")
      .label("Grease Pencil")
      .description("Grease Pencil data-block")
      .icon(ICON_OUTLINER_DATA_GREASEPENCIL);

  /* attributes */
  rna_def_attributes_common(srna, AttributeOwnerType::GreasePencil);

  /* Animation Data */
  rna_def_animdata_common(srna);

  /* Materials */
  srna.add_collection("materials")
      .sdna("material_array", "material_array_num")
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

  /* Layers */
  prop = srna.add_collection("layers")
             .struct_type("GreasePencilLayer")
             .funcs("rna_iterator_grease_pencil_layers_begin",
                    "rna_iterator_grease_pencil_layers_next",
                    nullptr,
                    "rna_iterator_grease_pencil_layers_get",
                    "rna_iterator_grease_pencil_layers_length",
                    nullptr, /* TODO */
                    nullptr /* TODO */)
             .label("Layers")
             .description("Grease Pencil layers");
  rna_def_grease_pencil_layers(brna, prop);

  /* Layer Groups */
  prop = srna.add_collection("layer_groups")
             .struct_type("GreasePencilLayerGroup")
             .funcs("rna_iterator_grease_pencil_layer_groups_begin",
                    "rna_iterator_grease_pencil_layer_groups_next",
                    nullptr,
                    "rna_iterator_grease_pencil_layer_groups_get",
                    "rna_iterator_grease_pencil_layer_groups_length",
                    nullptr, /* TODO */
                    nullptr /* TODO */)
             .label("Layer Groups")
             .description("Grease Pencil layer groups");
  rna_def_grease_pencil_layer_groups(brna, prop);

  /* Root nodes. */
  srna.add_collection("root_nodes")
      .struct_type("GreasePencilTreeNode")
      .funcs("rna_iterator_grease_pencil_root_nodes_begin",
             "rna_iterator_grease_pencil_root_nodes_next",
             nullptr,
             "rna_iterator_grease_pencil_root_nodes_get",
             "rna_iterator_grease_pencil_root_nodes_length")
      .label("Root Nodes")
      .description(
          "The root nodes of the layer tree. Ordered by stack order, meaning the "
          "first node is the bottom most node in the layer tree.");

  srna.add_bool("use_autolock_layers")
      .sdna("flag", GREASE_PENCIL_AUTOLOCK_LAYERS)
      .label("Auto-Lock Layers")
      .description(
          "Automatically lock all layers except the active one to avoid accidental changes")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_autolock");

  /* Uses a single flag, because the depth order can only be 2D or 3D. */
  srna.add_enum("stroke_depth_order")
      .sdna_bitflag("flag")
      .items(rna_enum_stroke_depth_order_items)
      .label("Stroke Depth Order")
      .description(
          "Defines how the strokes are ordered in 3D space (for objects not displayed 'In Front')")
      .update(NC_GPENCIL | ND_DATA, "rna_grease_pencil_update");

  /* Onion skinning. */
  rna_def_grease_pencil_onion_skinning(srna);

  RNA_api_grease_pencil(srna);
}

void RNA_def_grease_pencil(BlenderRNA *brna)
{
  rna_def_grease_pencil_data(brna);
  rna_def_grease_pencil_tree_node(brna);
  rna_def_grease_pencil_layer(brna);
  rna_def_grease_pencil_layer_mask(brna);
  rna_def_grease_pencil_layer_group(brna);
  rna_def_grease_pencil_frame(brna);
  rna_def_grease_pencil_drawing(brna);
}

}  // namespace blender

#endif
