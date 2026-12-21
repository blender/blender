/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_rect.hh"
#include "BLI_string.hh"

#include "BKE_context.hh"
#include "BKE_global.hh"
#include "BKE_library.hh"
#include "BKE_screen.hh"

#include "BLT_translation.hh"

#include "DNA_ID.h"
#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_listBase.h"
#include "DNA_screen_types.h"
#include "DNA_userdef_types.h"

#include "RNA_access.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "GPU_immediate.hh"
#include "GPU_state.hh"

#include "UI_interface_c.hh"
#include "UI_interface_icons.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"
#include "UI_tree_view.hh"
#include "UI_view2d.hh"

#include "ED_anim_api.hh"
#include "ED_anim_filter.hh"
#include "ED_anim_filter_draw.hh"
#include "ED_anim_filter_iter.hh"
#include "ED_keyframes_draw.hh"
#include "ED_space_action.hh"
#include "ED_space_graph.hh"
#include "ED_undo.hh"

#include "WM_api.hh"

#include "anim_filter_collect_intern.hh"
#include "anim_filter_draw_intern.hh"

namespace blender::ed::animfilter {

std::optional<uchar3> get_actiongroup_color(const bActionGroup *agrp)
{
  if (!agrp) {
    return std::nullopt;
  }

  const int8_t color_index = agrp->customCol;
  if (color_index == 0) {
    return std::nullopt;
  }

  const ThemeWireColor *wire_color;
  if (color_index < 0) {
    wire_color = &agrp->cs;
  }
  else {
    const bTheme *btheme = ui::theme::theme_get();
    wire_color = &btheme->tarm[(color_index - 1)];
  }
  return wire_color->solid;
}

uchar4 channel_color_from_rna_pointer(const PointerRNA &ptr, const bool read_custom_group_colors)
{
  uchar4 color(0, 0, 0, 0);
  /* All those were queried by the legacy system via `get_backdrop_color`. */
  /*
  TH_ANIM_ACTIVE = Summary
  TH_HEADER = Summary collapsed?
  TH_DOPESHEET_CHANNELOB
  TH_DOPESHEET_CHANNELSUBOB
  TH_GROUP
  TH_GROUP_ACTIVE
  TH_CHANNEL
  */
  if (!ptr) {
    /* Summary color. Currently the summary is the only channel without a valid pointer. */
    blender::ui::theme::get_color_4ubv(TH_ANIM_ACTIVE, color);
  }
  else if (RNA_struct_is_ID(ptr.type)) {
    blender::ui::theme::get_color_4ubv(TH_DOPESHEET_CHANNELOB, color);
  }
  else if (ELEM(ptr.type, RNA_ActionSlot, RNA_ActionLayer)) {
    blender::ui::theme::get_color_4ubv(TH_DOPESHEET_CHANNELSUBOB, color);
  }
  else if (ELEM(ptr.type, RNA_PoseBone, RNA_ActionGroup, RNA_GreasePencilLayerGroup, RNA_ShapeKey))
  {
    blender::ui::theme::get_color_4ubv(TH_GROUP, color);
  }
  if (ptr.type == RNA_ActionGroup) {
    blender::ui::theme::get_color_4ubv(TH_GROUP, color);
    if (read_custom_group_colors) {
      std::optional<uchar3> action_group_color = get_actiongroup_color(
          reinterpret_cast<bActionGroup *>(ptr.data));
      if (action_group_color) {
        color.xyz = action_group_color->xyz;
      }
    }
  }
  return color;
}

void draw_channel_tree(const bContext &C, std::unique_ptr<ui::AbstractTreeView> channel_tree_view)
{
  ARegion *region = CTX_wm_region(&C);
  ui::Block *block = ui::block_begin(&C, region, __func__, ui::EmbossType::None);
  ui::Layout &layout = ui::block_layout(block,
                                        ui::LayoutDirection::Vertical,
                                        ui::LayoutType::Panel,
                                        0,
                                        -UI_TIME_SCRUB_MARGIN_Y - ANIM_UI_get_channel_skip(),
                                        region->winx,
                                        0,
                                        0,
                                        ui::style_get());

  ui::AbstractTreeView *tree_view = ui::block_add_view(
      *block, "channel_tree", std::move(channel_tree_view));

  /* Just making it explicit that this is the row height we use as a base. */
  tree_view->set_row_height(UI_UNIT_Y);
  tree_view->set_row_scale_y(ANIM_UI_get_channel_scale_factor());
  tree_view->set_row_padding(ANIM_UI_get_channel_skip());
  tree_view->set_indent_scale(0.5);
  tree_view->allow_multiselect_items();
  ui::TreeViewBuilder::build_tree_view(C, *tree_view, layout, /*add_box=*/false);

  ui::block_layout_resolve(block);
  ui::block_align_end(block);
  ui::block_end(&C, block);
  ui::block_draw(&C, block);
}

struct DrawSettings {
  /* Sizes. */
  /* See `channel_ui_data_init` for reference. */
  int motion_line_height = ANIM_UI_get_key_size();
  int interpolation_line_height = 0.1f * UI_UNIT_Y;
  /* Colors. */
  float4 sel;
  float4 unsel;
  float4 ipo_linear;
  float4 ipo_constant;
  float4 ipo_other;
  float4 ipo_mix;

  DrawSettings()
  {
    ui::theme::get_color_4fv(TH_LONGKEY_SELECT, sel);
    ui::theme::get_color_4fv(TH_LONGKEY, unsel);
    ui::theme::get_color_4fv(TH_DOPESHEET_IPOLINE, ipo_linear);
    ui::theme::get_color_4fv(TH_DOPESHEET_IPOCONST, ipo_constant);
    ui::theme::get_color_4fv(TH_DOPESHEET_IPOOTHER, ipo_other);
    ui::theme::get_color_4fv(TH_KEYTYPE_KEYFRAME, ipo_mix);

    /* Logic copied from `channel_ui_data_init`. */
    ipo_mix[3] *= 0.5;
  }
};

static bool point_less_than(const KeyPoint &p, const float frame)
{
  return p.frame < frame;
}

static bool point_greater_than(const float frame, const KeyPoint &p)
{
  return frame < p.frame;
}

static eKeyframeHandleDrawOpts draw_type_from_handle_summary(KeyframeHandleSummary summary)
{
  /* enum values match perfectly with eKeyframeHandleDrawOpts. */
  return eKeyframeHandleDrawOpts(summary);
}

static eKeyframeExtremeDrawOpts draw_type_from_extreme_summary(KeyframeExtremeSummary summary)
{
  switch (summary) {
    case KeyframeExtremeSummary::MIXED:
      return KEYFRAME_EXTREME_NONE;
    case KeyframeExtremeSummary::MAXIMUM:
      return KEYFRAME_EXTREME_MAX;
    case KeyframeExtremeSummary::MINIMUM:
      return KEYFRAME_EXTREME_MIN;
  }

  return KEYFRAME_EXTREME_NONE;
}

static void draw_channel_keys(AnimationChannel &channel,
                              const float y,
                              const View2D &v2d,
                              const KeyDrawSettings &key_draw_settings)
{
  Span<KeyPoint> datapoints = channel.datapoints();
  if (datapoints.is_empty()) {
    return;
  }
  const float key_size = ANIM_UI_get_key_size();
  /* Using binary search to find the bounds to draw. */
  const KeyPoint *start = std::lower_bound(
      datapoints.begin(), datapoints.end(), v2d.cur.xmin - key_size, point_less_than);
  if (start == datapoints.end()) {
    return;
  }
  const KeyPoint *end = std::upper_bound(
      start, datapoints.end(), v2d.cur.xmax + key_size, point_greater_than);
  const int key_count = std::distance(start, end);
  if (key_count == 0) {
    return;
  }
  GPU_blend(GPU_BLEND_ALPHA);

  GPUVertFormat *format = immVertexFormat();
  KeyframeShaderBindings sh_bindings;

  sh_bindings.pos_id = GPU_vertformat_attr_add(format, "pos", gpu::VertAttrType::SFLOAT_32_32);
  sh_bindings.size_id = GPU_vertformat_attr_add(format, "size", gpu::VertAttrType::SFLOAT_32);
  sh_bindings.color_id = GPU_vertformat_attr_add(
      format, "color", gpu::VertAttrType::UNORM_8_8_8_8);
  sh_bindings.outline_color_id = GPU_vertformat_attr_add(
      format, "outlineColor", gpu::VertAttrType::UNORM_8_8_8_8);
  sh_bindings.flags_id = GPU_vertformat_attr_add(format, "flags", gpu::VertAttrType::UINT_32);

  GPU_program_point_size(true);
  immBindBuiltinProgram(GPU_SHADER_KEYFRAME_SHAPE);
  immUniform1f("outline_scale", 1.0f);
  immUniform2f("ViewportSize", BLI_rcti_size_x(&v2d.mask) + 1, BLI_rcti_size_y(&v2d.mask) + 1);
  immBegin(GPU_PRIM_POINTS, key_count);

  for (const KeyPoint *point = start; point != end; point++) {
    draw_keyframe_shape(
        point->frame,
        y,
        key_size,
        point->is_selected,
        point->key_type,
        KEYFRAME_SHAPE_BOTH,
        1.0,
        &sh_bindings,
        key_draw_settings.draw_handle_types ? draw_type_from_handle_summary(point->handle_type) :
                                              KEYFRAME_HANDLE_NONE,
        key_draw_settings.draw_extremes ? draw_type_from_extreme_summary(point->extreme_type) :
                                          KEYFRAME_EXTREME_NONE);
  }

  immEnd();
  GPU_program_point_size(false);
  immUnbindProgram();

  GPU_blend(GPU_BLEND_NONE);
}

/* Draw extras that are not keyframes like lines between keys. */
static void draw_channel_decorations(AnimationChannel &channel,
                                     const float y,
                                     const DrawSettings &settings,
                                     const View2D &v2d)
{
  Span<KeyPoint> datapoints = channel.datapoints();
  if (datapoints.size() < 2) {
    return;
  }

  IndexRange indices = datapoints.index_range();
  /* Decorations are always drawn to the next point, so we can ignore the last point. */
  indices = indices.drop_back(1);
  for (const int i : indices) {
    const KeyPoint &point = datapoints[i];
    rctf box;
    box.xmin = point.frame;
    box.xmax = datapoints[i + 1].frame;
    if (box.xmax < v2d.cur.xmin || box.xmin > v2d.cur.xmax) {
      continue;
    }

    if (!point.has_motion) {
      box.ymin = y - settings.motion_line_height / 2;
      box.ymax = y + settings.motion_line_height / 2;
      ui::draw_roundbox_4fv(&box, true, 3.0f, point.is_selected ? settings.sel : settings.unsel);
    }

    const float *interpolation_color = nullptr;

    switch (point.interpolation) {
      case InterpolationSummary::LINEAR:
        interpolation_color = settings.ipo_linear;
        break;
      case InterpolationSummary::CONSTANT:
        interpolation_color = settings.ipo_constant;
        break;
      case InterpolationSummary::MIXED:
        interpolation_color = settings.ipo_mix;
        break;
      default:
        break;
    }
    if (interpolation_color) {
      box.ymin = y - settings.interpolation_line_height / 2;
      box.ymax = y + settings.interpolation_line_height / 2;
      ui::draw_roundbox_4fv(&box, true, 3.0f, interpolation_color);
    }
  }
}

static bool is_channel_visible(const View2D &v2d, const float row_top, const float channel_step)
{
  return row_top > v2d.cur.ymin && row_top - channel_step < v2d.cur.ymax;
}

void draw_dopesheet_key_area(SummaryChannel &root,
                             View2D &v2d,
                             const KeyDrawSettings &key_draw_settings)
{
  const float channel_step = ANIM_UI_get_channel_step();
  const float skip = ANIM_UI_get_channel_skip();
  const float first_channel = ANIM_UI_get_first_channel_top(&v2d);
  constexpr int8_t summary_alpha = 90;
  constexpr int8_t data_alpha = 50;

  GPUVertFormat *format = immVertexFormat();
  const uint pos = GPU_vertformat_attr_add(format, "pos", gpu::VertAttrType::SFLOAT_32_32);
  immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);
  GPU_blend(GPU_BLEND_ALPHA);
  int row_offset = 0;
  foreach_expanded(
      root, key_draw_settings.show_summary, [&](AnimationChannel &channel, const int row_index) {
        const float row_top = first_channel - (row_index + row_offset) * channel_step;
        if (!is_channel_visible(v2d, row_top, channel_step)) {
          return;
        }
        uchar4 color(0);
        if (channel.type() == AnimationChannelType::DATA) {
          DataChannel &data_channel = static_cast<DataChannel &>(channel);
          blender::ui::theme::get_color_4ubv(TH_CHANNEL, color);
          if ((U.animation_flag & USER_ANIM_SHOW_CHANNEL_GROUP_COLORS) &&
              data_channel.data_type() == DataChannelType::FCURVE)
          {
            FCurve *fcurve = data_channel.source().data_as<FCurve>();
            std::optional<uchar3> action_group_color = get_actiongroup_color(fcurve->grp);
            if (action_group_color) {
              color.xyz = action_group_color->xyz;
            }
          }
          color[3] = data_alpha;
        }
        else {
          color = channel_color_from_rna_pointer(
              channel.source(), U.animation_flag & USER_ANIM_SHOW_CHANNEL_GROUP_COLORS);
          color[3] = summary_alpha;
        }
        immUniformColor4ubv(color);
        immRectf(pos,
                 v2d.cur.xmin,
                 row_top - skip / 2.0f,
                 v2d.cur.xmax + 0,
                 row_top - channel_step + skip / 2.0);
      });
  immUnbindProgram();
  GPU_blend(GPU_BLEND_NONE);

  DrawSettings settings;
  foreach_expanded(
      root, key_draw_settings.show_summary, [&](AnimationChannel &channel, const int row_index) {
        const float row_top = first_channel - (row_offset + row_index) * channel_step;
        if (is_channel_visible(v2d, row_top, channel_step)) {
          const float row_center = row_top - channel_step / 2.0;
          draw_channel_decorations(channel, row_center, settings, v2d);
          draw_channel_keys(channel, row_center, v2d, key_draw_settings);
        }
      });
}

static AnimationChannel *find_channel_under_cursor(const SummaryChannel &root,
                                                   const View2D &v2d,
                                                   const int channel_y,
                                                   const bool visit_root)
{
  const int index = ANIM_UI_get_channel_index(v2d, channel_y);
  return get_channel_by_index(&root, visit_root, index);
}

std::pair<AnimationChannel *, const KeyPoint *> dopesheet_key_area_closest_to_pos(
    const SummaryChannel &root,
    const View2D &v2d,
    const int2 region_position,
    const bool visit_root)
{
  DrawSettings settings;

  AnimationChannel *channel_under_cursor = find_channel_under_cursor(
      root, v2d, ui::view2d_region_to_view_y(&v2d, region_position.y), visit_root);
  if (!channel_under_cursor) {
    /* If there is no channel, there can be no key. */
    return {nullptr, nullptr};
  }

  const float key_size = ANIM_UI_get_key_size();
  /* The range in which to look for keyframes. Calculated from the v2d so it depends on the zoom
   * level. */
  const Bounds<float> select_range = {
      ui::view2d_region_to_view_x(&v2d, region_position.x - int(key_size / 2.0)),
      ui::view2d_region_to_view_x(&v2d, region_position.x + int(key_size / 2.0)),
  };
  const KeyPoint *closest_datapoint = channel_under_cursor->closest_datapoint(
      ui::view2d_region_to_view_x(&v2d, region_position.x), select_range);

  return {channel_under_cursor, closest_datapoint};
}

}  // namespace blender::ed::animfilter
