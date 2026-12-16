/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup modifiers
 */

#include "DNA_meshdata_types.h"
#include "DNA_modifier_types.h"
#include "DNA_scene_types.h"

#include "BKE_armature.hh"
#include "BKE_curves.hh"
#include "BKE_geometry_set.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_lib_query.hh"
#include "BKE_material.hh"
#include "BKE_modifier.hh"
#include "BKE_screen.hh"

#include "BLO_read_write.hh"

#include "DEG_depsgraph_query.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "BLT_translation.hh"

#include "WM_types.hh"

#include "RNA_access.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "MOD_grease_pencil_util.hh"
#include "MOD_modifiertypes.hh"
#include "MOD_ui_common.hh"

namespace blender {

using bke::greasepencil::Drawing;

static ModifierData *new_data()
{
  GreasePencilArmatureModifierData *amd = MEM_new<GreasePencilArmatureModifierData>(__func__);
  modifier::greasepencil::init_influence_data(&amd->influence, false);
  return &amd->modifier;
}

static ModifierData *copy_data(const ModifierData *md, const int flag)
{
  const auto *amd = reinterpret_cast<const GreasePencilArmatureModifierData *>(md);
  GreasePencilArmatureModifierData *tamd = MEM_new<GreasePencilArmatureModifierData>(__func__,
                                                                                     *amd);
  modifier::greasepencil::copy_influence_data(&amd->influence, &tamd->influence, flag);
  return &tamd->modifier;
}

static void free_data(ModifierData *md)
{
  auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);
  modifier::greasepencil::free_influence_data(&amd->influence);
  MEM_delete(amd);
}

static void foreach_ID_link(ModifierData *md, Object *ob, IDWalkFunc walk, void *user_data)
{
  auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);
  modifier::greasepencil::foreach_influence_ID_link(&amd->influence, ob, walk, user_data);
  walk(user_data, ob, reinterpret_cast<ID **>(&amd->object), IDWALK_CB_NOP);
}

static bool is_disabled(const Scene * /*scene*/, ModifierData *md, bool /*use_render_params*/)
{
  auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);

  /* The object type check is only needed here in case we have a placeholder
   * object assigned (because the library containing the armature is missing).
   *
   * In other cases it should be impossible to have a type mismatch. */
  return !amd->object || amd->object->type != OB_ARMATURE;
}

static void update_depsgraph(ModifierData *md, const ModifierUpdateDepsgraphContext *ctx)
{
  auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);
  if (amd->object != nullptr) {
    DEG_add_object_relation(ctx->node, amd->object, DEG_OB_COMP_EVAL_POSE, "Armature Modifier");
    DEG_add_object_relation(ctx->node, amd->object, DEG_OB_COMP_TRANSFORM, "Armature Modifier");
  }
  DEG_add_object_relation(ctx->node, ctx->object, DEG_OB_COMP_TRANSFORM, "Armature Modifier");
}

static ImplicitSharingPtrAndData save_shared_attribute(const bke::GAttributeReader &attribute)
{
  if (!attribute) {
    return {};
  }
  if (attribute.sharing_info && attribute.varray.is_span()) {
    const void *data = attribute.varray.get_internal_span().data();
    attribute.sharing_info->add_user();
    return {ImplicitSharingPtr(attribute.sharing_info), data};
  }
  auto *data = new ImplicitSharedValue<GArray<>>(attribute.varray.type(), attribute.varray.size());
  attribute.varray.materialize(data->data.data());
  return {ImplicitSharingPtr<>(data), data->data.data()};
}

static void modify_curves(ModifierData &md,
                          const ModifierEvalContext &ctx,
                          Drawing &drawing,
                          bke::GreasePencilDrawingEditHints *edit_hints)
{
  const auto &amd = reinterpret_cast<GreasePencilArmatureModifierData &>(md);
  /* The influence flag is where the "invert" flag is stored,
   * but armature functions expect `deformflag` to have the flag set as well.
   * Copy to `deformflag` here to keep old functions happy. */
  const int deformflag = amd.deformflag |
                         (amd.influence.flag & GREASE_PENCIL_INFLUENCE_INVERT_VERTEX_GROUP ?
                              ARM_DEF_INVERT_VGROUP :
                              0);

  if (drawing.strokes().deform_verts().is_empty()) {
    return;
  }

  IndexMaskMemory mask_memory;
  const IndexMask curves_mask = modifier::greasepencil::get_filtered_stroke_mask(
      ctx.object, drawing.strokes(), amd.influence, mask_memory);

  auto deform_curves = [&](MutableSpan<float3> positions,
                           std::optional<MutableSpan<float3>> handle_positions_left,
                           std::optional<MutableSpan<float3>> handle_positions_right,
                           std::optional<Span<float3>> old_positions,
                           std::optional<Span<float3>> old_handle_positions_left,
                           std::optional<Span<float3>> old_handle_positions_right,
                           std::optional<MutableSpan<float3x3>> deform_mats,
                           Span<MDeformVert> dverts,
                           const OffsetIndices<int> points_by_curve) {
    /* Deform verts attribute can be empty after converting Bezier curves (#152102). */
    if (dverts.is_empty()) {
      return;
    }
    curves_mask.foreach_index(
        [&](const int curve_i) {
          const IndexRange points = points_by_curve[curve_i];
          std::optional<Span<float3>> old_positions_for_curve;
          std::optional<Span<float3>> old_handle_positions_left_for_curve;
          std::optional<Span<float3>> old_handle_positions_right_for_curve;
          if (old_positions) {
            old_positions_for_curve = old_positions->slice(points);
          }
          if (old_handle_positions_left) {
            old_handle_positions_left_for_curve = old_handle_positions_left->slice(points);
          }
          if (old_handle_positions_right) {
            old_handle_positions_right_for_curve = old_handle_positions_right->slice(points);
          }
          std::optional<MutableSpan<float3x3>> deform_mats_for_curve;
          if (deform_mats) {
            deform_mats_for_curve = deform_mats->slice(points);
          }
          BKE_armature_deform_coords_with_curves(*amd.object,
                                                 *ctx.object,
                                                 &drawing.strokes().vertex_group_names,
                                                 positions.slice(points),
                                                 old_positions_for_curve,
                                                 deform_mats_for_curve,
                                                 dverts.slice(points),
                                                 deformflag,
                                                 amd.influence.vertex_group_name);
          if (handle_positions_left) {
            BKE_armature_deform_coords_with_curves(*amd.object,
                                                   *ctx.object,
                                                   &drawing.strokes().vertex_group_names,
                                                   handle_positions_left->slice(points),
                                                   old_handle_positions_left_for_curve,
                                                   std::nullopt,
                                                   dverts.slice(points),
                                                   deformflag,
                                                   amd.influence.vertex_group_name);
          }
          if (handle_positions_right) {
            BKE_armature_deform_coords_with_curves(*amd.object,
                                                   *ctx.object,
                                                   &drawing.strokes().vertex_group_names,
                                                   handle_positions_right->slice(points),
                                                   old_handle_positions_right_for_curve,
                                                   std::nullopt,
                                                   dverts.slice(points),
                                                   deformflag,
                                                   amd.influence.vertex_group_name);
          }
        },
        exec_mode::grain_size(128));
  };

  /* Cached position data for supporting the multi-modifier feature. This data is only valid as
   * long as topology does not change. */
  const ImplicitSharingPtrAndData old_positions_data = save_shared_attribute(
      drawing.strokes().attributes().lookup("position", bke::AttrType::Float3));
  const ImplicitSharingPtrAndData old_handle_positions_left_data = save_shared_attribute(
      drawing.strokes().attributes().lookup("handle_left", bke::AttrType::Float3));
  const ImplicitSharingPtrAndData old_handle_positions_right_data = save_shared_attribute(
      drawing.strokes().attributes().lookup("handle_right", bke::AttrType::Float3));
  const Span<float3> old_positions = {static_cast<const float3 *>(old_positions_data.data),
                                      drawing.strokes().points_num()};
  const std::optional<Span<float3>> old_handle_positions_left =
      old_handle_positions_left_data.data == nullptr ?
          std::nullopt :
          std::make_optional(
              Span<float3>(static_cast<const float3 *>(old_handle_positions_left_data.data),
                           drawing.strokes().points_num()));
  const std::optional<Span<float3>> old_handle_positions_right =
      old_handle_positions_right_data.data == nullptr ?
          std::nullopt :
          std::make_optional(
              Span<float3>(static_cast<const float3 *>(old_handle_positions_right_data.data),
                           drawing.strokes().points_num()));

  /* Deform curve data and edit hints at the same time. */
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  std::optional<MutableSpan<float3x3>> deform_mats;
  if (edit_hints) {
    deform_mats = edit_hints->deform_mats ?
                      edit_hints->deform_mats->as_mutable_span() :
                      edit_hints->deform_mats.emplace(curves.points_num(), float3x3::identity());
  }
  deform_curves(curves.positions_for_write(),
                curves.handle_positions_left_for_write(),
                curves.handle_positions_right_for_write(),
                old_positions,
                old_handle_positions_left,
                old_handle_positions_right,
                deform_mats,
                curves.deform_verts(),
                curves.points_by_curve());
  /* Copy deformed positions to edit hints if necessary. */
  if (edit_hints) {
    if (edit_hints->positions() && edit_hints->positions()->data() != curves.positions().data()) {
      edit_hints->positions_for_write()->copy_from(curves.positions());
    }
    if (edit_hints->handle_positions_left() && curves.handle_positions_left() &&
        edit_hints->handle_positions_left()->data() != curves.handle_positions_left()->data())
    {
      edit_hints->handle_positions_left_for_write()->copy_from(*curves.handle_positions_left());
    }
    if (edit_hints->handle_positions_right() && curves.handle_positions_right() &&
        edit_hints->handle_positions_right()->data() != curves.handle_positions_right()->data())
    {
      edit_hints->handle_positions_right_for_write()->copy_from(*curves.handle_positions_right());
    }
  }

  drawing.tag_positions_changed();
}

static void modify_geometry_set(ModifierData *md,
                                const ModifierEvalContext *ctx,
                                bke::GeometrySet *geometry_set)
{
  using namespace modifier::greasepencil;

  const auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);

  if (!geometry_set->has_grease_pencil()) {
    return;
  }
  bke::GeometryComponentEditData::remember_deformed_positions_if_necessary(*geometry_set);

  GreasePencil &grease_pencil = *geometry_set->get_grease_pencil_for_write();
  const int frame = grease_pencil.runtime->eval_frame;

  MutableSpan<bke::GreasePencilDrawingEditHints> edit_hints = {};
  if (geometry_set->has_component<bke::GeometryComponentEditData>()) {
    bke::GeometryComponentEditData &edit_component =
        geometry_set->get_component_for_write<bke::GeometryComponentEditData>();
    if (auto &hints = edit_component.grease_pencil_edit_hints_) {
      if (!hints->drawing_hints) {
        hints->drawing_hints.emplace(hints->grease_pencil_id_orig.layers().size());
      }
      edit_hints = *hints->drawing_hints;
    }
  }

  IndexMaskMemory mask_memory;
  const IndexMask layer_mask = get_filtered_layer_mask(grease_pencil, amd->influence, mask_memory);
  const Vector<LayerDrawingInfo> drawings = get_drawing_infos_by_layer(
      grease_pencil, layer_mask, frame);
  threading::parallel_for_each(drawings, [&](const LayerDrawingInfo &info) {
    if (edit_hints.is_empty()) {
      modify_curves(*md, *ctx, *info.drawing, nullptr);
    }
    else {
      modify_curves(*md, *ctx, *info.drawing, &edit_hints[info.layer_index]);
    }
  });
}

static void panel_draw(const bContext *C, Panel *panel)
{
  ui::Layout &layout = *panel->layout;

  PointerRNA ob_ptr;
  PointerRNA *ptr = modifier_panel_get_property_pointers(panel, &ob_ptr);

  layout.use_property_split_set(true);

  layout.prop(ptr, "object", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  modifier::greasepencil::draw_vertex_group_settings(C, layout, ptr);

  ui::Layout &col = layout.column(true, IFACE_("Bind To"));
  col.prop(ptr, "use_vertex_groups", UI_ITEM_NONE, IFACE_("Vertex Groups"), ICON_NONE);
  col.prop(ptr, "use_bone_envelopes", UI_ITEM_NONE, IFACE_("Bone Envelopes"), ICON_NONE);

  modifier_error_message_draw(layout, ptr);
}

static void panel_register(ARegionType *region_type)
{
  modifier_panel_register(region_type, eModifierType_GreasePencilArmature, panel_draw);
}

static void blend_write(BlendWriter *writer, const ID * /*id_owner*/, const ModifierData *md)
{
  const auto *amd = reinterpret_cast<const GreasePencilArmatureModifierData *>(md);

  writer->write_struct(amd);
  modifier::greasepencil::write_influence_data(writer, &amd->influence);
}

static void blend_read(BlendDataReader *reader, ModifierData *md)
{
  auto *amd = reinterpret_cast<GreasePencilArmatureModifierData *>(md);

  modifier::greasepencil::read_influence_data(reader, &amd->influence);
}

ModifierTypeInfo modifierType_GreasePencilArmature = {
    /*idname*/ "GreasePencilArmature",
    /*name*/ N_("Armature"),
    /*struct_name*/ "GreasePencilArmatureModifierData",
    /*struct_size*/ sizeof(GreasePencilArmatureModifierData),
    /*srna*/ &RNA_GreasePencilArmatureModifier,
    /*type*/ ModifierTypeType::OnlyDeform,
    /*flags*/ eModifierTypeFlag_AcceptsGreasePencil | eModifierTypeFlag_SupportsEditmode |
        eModifierTypeFlag_EnableInEditmode | eModifierTypeFlag_SupportsMapping,
    /*icon*/ ICON_MOD_ARMATURE,

    /*new_data*/ new_data,
    /*copy_data*/ copy_data,
    /*free_data*/ free_data,

    /*deform_verts*/ nullptr,
    /*deform_matrices*/ nullptr,
    /*deform_verts_EM*/ nullptr,
    /*deform_matrices_EM*/ nullptr,
    /*modify_mesh*/ nullptr,
    /*modify_geometry_set*/ modify_geometry_set,

    /*required_data_mask*/ nullptr,
    /*is_disabled*/ is_disabled,
    /*update_depsgraph*/ update_depsgraph,
    /*depends_on_time*/ nullptr,
    /*depends_on_normals*/ nullptr,
    /*foreach_ID_link*/ foreach_ID_link,
    /*foreach_tex_link*/ nullptr,
    /*free_runtime_data*/ nullptr,
    /*panel_register*/ panel_register,
    /*blend_write*/ blend_write,
    /*blend_read*/ blend_read,
};

}  // namespace blender
