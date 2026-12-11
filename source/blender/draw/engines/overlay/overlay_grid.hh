/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup overlay
 */

#pragma once

#include "DEG_depsgraph_query.hh"

#include "DNA_camera_types.h"
#include "DNA_screen_types.h"
#include "DNA_space_types.h"

#include "BLI_math_color_c.hh"
#include "BLI_math_vector.hh"

#include "ED_image.hh"
#include "ED_view3d.hh"

#include "draw_shader_shared.hh"
#include "overlay_base.hh"

namespace blender::draw::overlay {

/**
 * Draw 2D or 3D grid as well at global X, Y and Z axes.
 */
class Grid : Overlay {
 private:
  PassSimple grid_ps_ = {"grid_ps_"};

  /* Grid level step sizes. */
  UniformArrayBuffer<float4, OVERLAY_GRID_STEPS_LEN> grid_steps_buf_;
  /* Push constants. */
  int flags_ = 0;
  int num_iters_ = 0;
  int num_lines_ = 0;
  float grid_level_ = 0.0f;
  float3 grid_offset_ = float3(0);
  float3 grid_clip_dist_ = float3(0);

 public:
  void begin_sync(Resources &res, const State &state) final
  {
    enabled_ = init(state);
    if (!enabled_) {
      grid_ps_.init();
      return;
    }

    DRWState ps_draw_state = DRW_STATE_WRITE_COLOR | DRW_STATE_BLEND_ALPHA;

    grid_ps_.init();
    grid_ps_.bind_ubo(OVERLAY_GLOBALS_SLOT, &res.globals_buf);
    grid_ps_.bind_ubo(DRW_CLIPPING_UBO_SLOT, &res.clip_planes_buf);
    grid_ps_.state_set(ps_draw_state);

    /* Background quad draw in UV/Image editor. */
    if (state.is_space_image()) {
      float3 tile_scale(grid_clip_dist_.x, grid_clip_dist_.y, 0.0f);
      const float4 color_back = math::interpolate(
          res.theme.colors.background, res.theme.colors.grid, 0.5f);

      auto &sub = grid_ps_.sub("grid_background");
      sub.shader_set(res.shaders->uv_image_borders.get());
      sub.state_set(ps_draw_state | DRW_STATE_DEPTH_LESS_EQUAL);
      sub.push_constant("color", color_back);
      sub.push_constant("tile_scale", tile_scale);
      sub.push_constant("tile_pos", float3(0.0f, 0.0f, 1.0f)); /* Background is placed at z=1. */
      sub.draw(res.shapes.quad_solid.get());
    }

    /* Grid and axis line draws. */
    if (flags_) {
      /* Floor lines, plus 3 axis lines. */
      const uint num_verts_grid = 4 * OVERLAY_GRID_STEPS_DRAW * num_lines_;
      const uint num_verts_axis = 6;
      const auto draw_state = ps_draw_state | DRW_STATE_DEPTH_LESS_EQUAL | DRW_STATE_BLEND_ADD;

      auto &sub = grid_ps_.sub("grid");
      sub.shader_set(res.shaders->grid.get());
      sub.bind_ubo("steps", &grid_steps_buf_);
      sub.push_constant("flags", &flags_);
      sub.push_constant("num_lines", &num_lines_);
      sub.push_constant("camera_level", &grid_level_);
      sub.push_constant("camera_offset", &grid_offset_);
      sub.push_constant("clip_dist", &grid_clip_dist_);
      for (int grid_iter = 0; grid_iter < num_iters_; grid_iter++) {
        /* NOTE(not_mark): Only the first iteration draws to depth as a workaround for
         * clipping with the mesh edit overlay while it's drawn after (See #154540). */
        sub.state_set(draw_state | (grid_iter == 0 ? DRW_STATE_WRITE_DEPTH : DRWState(0)));
        sub.push_constant("grid_iter", grid_iter);
        if (bool(flags_ & SHOW_GRID)) {
          sub.push_constant("is_major_axis_draw", false);
          sub.draw_procedural(GPUPrimType::GPU_PRIM_LINES, -1, num_verts_grid, 0);
        }
        if (bool(flags_ & (SHOW_AXIS_X | SHOW_AXIS_Y | SHOW_AXIS_Z))) {
          sub.push_constant("is_major_axis_draw", true);
          sub.draw_procedural(GPUPrimType::GPU_PRIM_LINES, -1, num_verts_axis, 0);
        }
      }
    }

    /* Outline draw in UV/Image editors. */
    if (state.is_space_image()) {
      const SpaceImage *sima = (const SpaceImage *)state.space_data;

      float4 theme_color;
      ui::theme::get_color_shade_4fv(TH_BACK, 60, theme_color);
      srgb_to_linearrgb_v4(theme_color, theme_color);

      auto &sub = grid_ps_.sub("wire_border");
      sub.shader_set(res.shaders->uv_image_borders.get());
      sub.push_constant("color", theme_color);
      sub.push_constant("tile_scale", float3(1.0f));
      /* Outline draws lines around tile grid */
      for (const int x : IndexRange(sima->tile_grid_shape[0])) {
        for (const int y : IndexRange(sima->tile_grid_shape[1])) {
          sub.push_constant("tile_pos", float3(x, y, 0.0f));
          /* Tile position is passed through push constants, draw a single instance. */
          sub.draw(res.shapes.quad_wire.get());
        }
      }
    }
  }

  void draw_line(Framebuffer &framebuffer, Manager &manager, View &view) final
  {
    if (!enabled_) {
      return;
    }

    grid_steps_buf_.push_update();
    GPU_framebuffer_bind(framebuffer);
    manager.submit(grid_ps_, view);
  }

 private:
  bool init(const State &state)
  {
    /* Set config flags to default values. */
    flags_ = 0;
    if (state.hide_overlays) {
      return false;
    }
    if (state.is_space_v3d()) {
      return init_v3d(state);
    }
    if (state.is_space_image()) {
      return init_space_image(state);
    }
    /* Grid is currently unsupported in SPACE_NODE and such. */
    return false;
  }

  bool init_space_image(const State &state)
  {
    const View2D *v2d = &state.region->v2d;
    SpaceImage *sima = (SpaceImage *)state.space_data;

    /* Grid is currently visible in UV and Image editors, if enabled. */
    const bool show_grid = bool(sima->overlay.flag & SI_OVERLAY_SHOW_GRID_BACKGROUND);
    if (!show_grid) {
      return false;
    }

    /* Configure grid flags s.t. GRID_OVER_IMAGE is taken into account. */
    flags_ = SHOW_GRID | GRID_SIMA;
    if (sima->flag & SI_GRID_OVER_IMAGE) {
      flags_ |= GRID_OVER_IMAGE;
    }

    /* Query grid step/level scaling; these can differ per axis. */
    std::array<float, SI_GRID_STEPS_LEN> steps_x, steps_y;
    ED_space_image_grid_steps(sima, steps_x.data(), steps_y.data(), SI_GRID_STEPS_LEN);
    for (int i : IndexRange(SI_GRID_STEPS_LEN)) {
      /* NOTE(not_mark): grid steps data appears to be flipped on X/Y. */
      grid_steps_buf_[i].x = steps_y[i];
      grid_steps_buf_[i].y = grid_steps_buf_[i].z = steps_x[i];
    } /* Clip rectangle can be specified in UV editor view. */
    grid_clip_dist_.x = float(sima->tile_grid_shape[0]);
    grid_clip_dist_.y = float(sima->tile_grid_shape[1]);
    grid_clip_dist_.z = FLT_MAX;

    /* Align the grid to the camera center. */
    grid_offset_.x = 0.5f * (v2d->cur.xmax + v2d->cur.xmin);
    grid_offset_.y = 0.5f * (v2d->cur.ymax + v2d->cur.ymin);
    grid_offset_.z = 0.0f;

    /* Restrict center to clip. Otherwise, user moving away from image will see grid vanish. */
    grid_offset_ = math::clamp(grid_offset_, float3(0.0f), grid_clip_dist_);

    /* Query grid image zoom level. Then find the lowest relevant grid level + fractional. */
    float dist = ED_space_image_zoom_level(v2d, SI_GRID_STEPS_LEN) * 4.0f;
    for (int i : IndexRange(SI_GRID_STEPS_LEN + 1)) {
      float prev = (i > 0) ? std::min(grid_steps_buf_[i - 1].x, grid_steps_buf_[i - 1].y) : 0.0f;
      float curr = (i < OVERLAY_GRID_STEPS_LEN) ?
                       std::min(grid_steps_buf_[i].x, grid_steps_buf_[i].y) :
                       std::numeric_limits<float>::infinity();
      if (curr >= dist || i == OVERLAY_GRID_STEPS_LEN) {
        grid_level_ = static_cast<float>(i) + safe_divide(dist - prev, curr - prev);
        break;
      }
    }

    /* Determine the practical size of the viewport in line steps. */
    const uint lowest_level = std::min(uint(grid_level_), uint(OVERLAY_GRID_STEPS_LEN - 1));
    const float2 lowest_step = grid_steps_buf_[lowest_level].xy();
    float2 viewport_size = float2((v2d->cur.xmax - v2d->cur.xmin),
                                  (v2d->cur.ymax - v2d->cur.ymin));
    viewport_size = math::min(viewport_size, grid_clip_dist_.xy());

    /* We limit to 8192 lines per axis. This hits the current maximum framebuffer size on
     * the VK roadmap. In addition, lines are faded when they are 2-4 pixels apart. */
    const float viewport_extent = math::reduce_max(viewport_size);
    uint max_lines_x = 2u * uint(ceilf(viewport_extent / lowest_step.x)) + 1u;
    uint max_lines_y = 2u * uint(ceilf(viewport_extent / lowest_step.y)) + 1u;
    num_lines_ = std::min(std::max(max_lines_x, max_lines_y), 8192u);
    num_iters_ = 1u;

    return true;
  }

  bool init_v3d(const State &state)
  {
    /* Query different options from overlay state */
    const bool show_axis_x = (state.v3d_gridflag & V3D_SHOW_X) != 0;
    const bool show_axis_y = (state.v3d_gridflag & V3D_SHOW_Y) != 0;
    const bool show_axis_z = (state.v3d_gridflag & V3D_SHOW_Z) != 0;
    const bool show_persp = (state.v3d_gridflag & V3D_SHOW_FLOOR) != 0;
    const bool show_ortho = (state.v3d_gridflag & V3D_SHOW_ORTHO_GRID) != 0;

    if (!(show_axis_x || show_axis_y || show_axis_z || show_persp || show_ortho)) {
      return false;
    }

    const View3D *v3d = state.v3d;
    const RegionView3D *rv3d = state.rv3d;

    /* Set `grid_flag_` dependent on view configuration. */
    if (rv3d->is_persp || rv3d->view == RV3D_VIEW_USER) {
      /* Perspective/orthographic; set selected axes and floor bit. */
      int plane_flag = PLANE_XY;
      flags_ |= (show_axis_x ? (SHOW_AXIS_X | plane_flag) : 0) |
                (show_axis_y ? (SHOW_AXIS_Y | plane_flag) : 0) |
                (show_axis_z ? (SHOW_AXIS_Z | plane_flag) : 0) |
                (show_persp ? (SHOW_GRID | plane_flag) : 0);
    }
    else {
      /* Fixed plane orthographic: set axis/plane bits dependent on the view
       * (top, right, left, etc.) that is selected. */
      if (ELEM(rv3d->view, RV3D_VIEW_RIGHT, RV3D_VIEW_LEFT)) {
        int plane_flag = PLANE_YZ | GRID_ALIGNED;
        flags_ |= (show_axis_y ? (SHOW_AXIS_Y | plane_flag) : 0) |
                  (show_axis_z ? (SHOW_AXIS_Z | plane_flag) : 0) |
                  (show_ortho ? (SHOW_GRID | plane_flag) : 0);
      }
      else if (ELEM(rv3d->view, RV3D_VIEW_TOP, RV3D_VIEW_BOTTOM)) {
        int plane_flag = PLANE_XY | GRID_ALIGNED;
        flags_ |= (show_axis_x ? (SHOW_AXIS_X | plane_flag) : 0) |
                  (show_axis_y ? (SHOW_AXIS_Y | plane_flag) : 0) |
                  (show_ortho ? (SHOW_GRID | plane_flag) : 0);
      }
      else if (ELEM(rv3d->view, RV3D_VIEW_FRONT, RV3D_VIEW_BACK)) {
        int plane_flag = PLANE_XZ | GRID_ALIGNED;
        flags_ |= (show_axis_x ? (SHOW_AXIS_X | plane_flag) : 0) |
                  (show_axis_z ? (SHOW_AXIS_Z | plane_flag) : 0) |
                  (show_ortho ? (SHOW_GRID | plane_flag) : 0);
      }

      /* Force `GRID_BEHIND_GEOMETRY` for fixed plane views, to place it on the far plane. */
      if (flags_) {
        flags_ |= GRID_BEHIND_GEOMETRY;
      }
    }

    if (flags_ == 0) {
      /* Skip draw when no flag is set. */
      return false;
    }

    /* Query grid scales from unit/scaling; this range suffices for user-visible levels. */
    Array<float, SI_GRID_STEPS_LEN> steps(SI_GRID_STEPS_LEN);
    ED_view3d_grid_steps(state.scene, v3d, rv3d, steps.data());
    for (int i : IndexRange(SI_GRID_STEPS_LEN)) {
      /* If the current level is not specified, or the same size as the previous level,
       * we apply a 10x scale to the previous level and use that. */
      if (i > 0 && (steps[i] == 0.0f || steps[i] == steps[i - 1])) {
        grid_steps_buf_[i] = grid_steps_buf_[i - 1] * 10.0f;
      }
      else {
        grid_steps_buf_[i] = float4(steps[i]);
      }
    }

    /* Camera parameters. */
    float3 drw_view_position = rv3d->viewinv[3], drw_view_forward = rv3d->viewinv[2];

    /* Compute distance to a relevant floor point-of-interest from the camera. The grid translates
     * with this point and is only drawn around it. */
    float dist;
    if (rv3d->is_persp) {
      /* Scale depends on distance to a point on the floor plane; we interpolate between the
       * point viewed by the camera and the point directly below it, dependent on azimuth. */
      dist = interpolate(abs(drw_view_position.z / drw_view_forward.z),
                         abs(drw_view_position.z),
                         1.0f - abs(drw_view_forward.z));
    }
    else if (bool(flags_ & GRID_ALIGNED)) {
      /* #155497: use the same zoom-derived distance as `ED_view3d_grid_view_scale()` for
       * axis-aligned orthographic views. */
      dist = 10.0f * 12.0f / (state.region->sizex * rv3d->winmat[0][0]);
      /* Keep the selected level from going below the smallest available grid step. */
      const float min_step = std::min(grid_steps_buf_[0].x, grid_steps_buf_[0].y);
      dist = std::max(dist, min_step);
    }
    else {
      /* Scale is simply specified by orthographic view. */
      dist = rv3d->dist;
    }

    /* Extract grid offset for moving grid "with the camera". */
    grid_offset_ = packed_float3(0.0f);
    if (ELEM(rv3d->view, RV3D_VIEW_RIGHT, RV3D_VIEW_LEFT)) {
      grid_offset_.yz() = drw_view_position.yz();
    }
    else if (ELEM(rv3d->view, RV3D_VIEW_TOP, RV3D_VIEW_BOTTOM)) {
      grid_offset_.xy() = drw_view_position.xy();
    }
    else if (ELEM(rv3d->view, RV3D_VIEW_FRONT, RV3D_VIEW_BACK)) {
      grid_offset_.x = drw_view_position.x;
      grid_offset_.z = drw_view_position.z;
    }
    else if (rv3d->is_persp) {
      float3 camera_offs = drw_view_position - dist * drw_view_forward;
      grid_offset_.xy() = camera_offs.xy();
    }
    else { /* Orthographic. */
      const float forward_z = drw_view_forward.z;
      constexpr float eps = 1e-6f;
      if (abs(forward_z) > eps) {
        /* Center the grid on the intersection of the orthographic view ray with the XY plane. */
        float3 camera_offs = drw_view_position -
                             drw_view_forward * safe_divide(drw_view_position.z, forward_z);
        grid_offset_.xy() = camera_offs.xy();
      }
      else {
        grid_offset_.xy() = drw_view_position.xy();
      }
    }

    /* Find the lowest relevant grid level for the above distance. */
    for (int i : IndexRange(SI_GRID_STEPS_LEN)) {
      float curr = std::min(grid_steps_buf_[i].x, grid_steps_buf_[i].y);
      float next = (i < SI_GRID_STEPS_LEN - 1) ?
                       std::min(grid_steps_buf_[i + 1].x, grid_steps_buf_[i + 1].y) :
                       curr * 10.0f;
      if (next >= dist || i == OVERLAY_GRID_STEPS_LEN - 1) {
        grid_level_ = static_cast<float>(i) + safe_divide(dist - curr, next - curr);
        break;
      }
    }

    /* Set clipping rectangle for lines, dependent on camera/viewport. */
    /* TODO(not_mark): use for finite grid clipping. */
    if (rv3d->persp == RV3D_CAMOB && v3d->camera && v3d->camera->type == OB_CAMERA) {
      Object *camera_object = DEG_get_evaluated(state.depsgraph, v3d->camera);
      /* Only set the GRID_CAMERA flag when the grid/axis is being drawn. Otherwise this could lead
       * to an out of bound access in the shader. */
      if (flags_) {
        flags_ |= GRID_CAMERA;
      }

      float clip_dist = ((Camera *)camera_object->data)->clip_end;
      grid_clip_dist_ = float3(clip_dist);
    }
    else {
      bool use_clip_end = rv3d->is_persp ||
                          ((v3d->flag & (V3D_XR_SESSION_SURFACE | V3D_XR_SESSION_MIRROR)) != 0);
      grid_clip_dist_ = use_clip_end ?
                            float3(v3d->clip_end) :
                            float3(std::max(4.0f / rv3d->winmat[0][0], 4.0f / rv3d->winmat[1][1]));
    }

    /* This suffices for most cases, and in others we fade to hide it. */
    if (rv3d->is_persp) {
      /* In perspective views, we draw a fixed number of lines, but draw them N times
       * at different Z to mitigate flickering. */
      num_lines_ = 151u;
      num_iters_ = OVERLAY_GRID_ITER_LEN;
    }
    else if ((flags_ & GRID_ALIGNED) != 0) {
      /* Determine the practical size of the viewport in line steps. */

      const uint lowest_level = std::min(uint(grid_level_), uint(OVERLAY_GRID_STEPS_LEN - 1));
      const float2 lowest_step = grid_steps_buf_[lowest_level].xy();
      const float2 viewport_size = float2(1.0f / rv3d->winmat[0][0], 1.0f / rv3d->winmat[1][1]);
      /* We limit to 8192 lines per axis. This hits the current maximum framebuffer size on
       * the VK roadmap. In addition, lines are faded when they are 2-4 pixels apart. */
      const uint max_lines_x = 2u * uint(ceilf(viewport_size.x / lowest_step.x)) + 1u;
      const uint max_lines_y = 2u * uint(ceilf(viewport_size.y / lowest_step.y)) + 1u;
      num_lines_ = std::min(std::max(max_lines_x, max_lines_y), 8192u);
      num_iters_ = 1u;
    }
    else {
      /* In other orthographic views, we draw a fixed number of lines. */
      num_lines_ = 301u;
      num_iters_ = 1;
    }

    return true;
  }
};
}  // namespace blender::draw::overlay
