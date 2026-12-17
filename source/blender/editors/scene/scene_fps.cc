/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edscene
 *
 * Define `ED_scene_fps_*` functions.
 */

#include <algorithm>
#include <cmath>

#include "BLI_math_base_c.hh"

#include "DNA_scene_types.h"

#include "BKE_scene_runtime.hh"

#include "ED_scene.hh"

namespace blender {

void ED_scene_fps_average_clear(Scene *scene)
{
  scene->runtime->fps_info.reset();
}

void ED_scene_fps_average_accumulate(Scene *scene, const short fps_samples, const double ltime)
{
  const float fps_target = float(scene->frames_per_second());
  /* Averaging intervals needs +1 timestamps.
   * Needed because the intervals are computed *between* the time-steps. */
  const int times_num = ((fps_samples > 0) ? fps_samples : std::max(1, int(ceilf(fps_target)))) +
                        1;

  std::unique_ptr<bke::SceneFrameRateInfo> &fps_info = scene->runtime->fps_info;
  if (fps_info) {
    /* Reset when the target FPS changes.
     * Needed redraw times from when a different FPS was set do not contribute
     * to an average that is over/under the new target. */
    if ((fps_info->fps_target != fps_target) || (fps_info->times.size() != times_num)) {
      fps_info.reset();
    }
  }

  /* If there isn't any info, initialize it first. */
  if (!fps_info) {
    fps_info = std::make_unique<bke::SceneFrameRateInfo>();
    fps_info->fps_target = fps_target;
    fps_info->times.reinitialize(times_num);

    /* Use 100 for 2 decimal places (currently used for FPS display), could be configurable. */
    const double decimal_places = 100.0;
    fps_info->fps_target_is_fractional = std::round(fps_target) !=
                                         (std::round(fps_target * decimal_places) /
                                          decimal_places);
  }

  bke::SceneFrameRateInfo &fpsi = *fps_info;
  fpsi.times[fpsi.times_index] = ltime;
  fpsi.times_index = (fpsi.times_index + 1) % fpsi.times.size();
  if (fpsi.times_num_set < fpsi.times.size()) {
    fpsi.times_num_set++;
  }

  /* Mark as outdated. */
  fpsi.fps_average = -1.0f;
}

bool ED_scene_fps_average_calc(const Scene *scene, SceneFPS_State *r_state)
{
  bke::SceneFrameRateInfo *fps_info = scene->runtime->fps_info.get();
  if (fps_info == nullptr) {
    return false;
  }
  bke::SceneFrameRateInfo &fpsi = *fps_info;

  /* Need at least two timestamps to define an interval. */
  if (fpsi.times_num_set < 2) [[unlikely]] {
    return false;
  }

  if (fpsi.fps_average == -1.0f) {
    const int times_num = fpsi.times.size();
    const int newest_index = ((fpsi.times_index - 1) + times_num) % times_num;
    const int oldest_index = (fpsi.times_num_set < times_num) ? 0 : fpsi.times_index;
    const double delta = fpsi.times[newest_index] - fpsi.times[oldest_index];
    BLI_assert(delta >= 0.0);
    fpsi.fps_average = (delta > 0.0) ? float(double(fpsi.times_num_set - 1) / delta) : 0.0f;
  }

  r_state->fps_average = fpsi.fps_average;
  r_state->fps_target = fpsi.fps_target;
  r_state->fps_target_is_fractional = fpsi.fps_target_is_fractional;
  return true;
}

}  // namespace blender
