/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editors
 */
#pragma once

#include <memory>

#include "BLI_math_vector_types.hh"

#include "RNA_types.hh"

/* Forward declarations from other namespaces. */
namespace blender {
struct bContext;
struct View2D;

namespace ui {
class AbstractTreeView;
}
}  // namespace blender

namespace blender::ed::animfilter {

class AnimationChannel;
class SummaryChannel;
struct KeyPoint;

/**
 * Draw the whole tree starting at the root using the legacy UI code.
 * TODO maybe the drawing code should not be in this header?
 */
void draw_channel_tree(const bContext &C, std::unique_ptr<ui::AbstractTreeView> channel_tree_view);

struct KeyDrawSettings {
  /* Modify the keyframe shape to indicate the key handle. */
  bool draw_handle_types = false;
  /* Draw extra indicators within keyframes to show if the key is a minimum or
   * maximum. */
  bool draw_extremes = false;
  /* Determines if the summary key line is drawn. Keep in sync with channel box. See
   * ChannelTreeSettings::show_summary. */
  bool show_summary = true;
};
void draw_dopesheet_key_area(SummaryChannel &root,
                             View2D &v2d,
                             const KeyDrawSettings &key_draw_settings);

/**
 * Find the channel and keypoint that are closest to the given position.
 *
 * \param region_position position in region space, such as mouse cursor x/y coordinates.
 */
std::pair<AnimationChannel *, const KeyPoint *> dopesheet_key_area_closest_to_pos(
    const SummaryChannel &root, const View2D &v2d, int2 region_position, bool visit_root);

}  // namespace blender::ed::animfilter
