/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 *
 * Infinite grid and axes implementation. This is shown in both 3D viewport and 2D image views.
 * The shader draws a regularly spaced infinite grid of intersecting lines on a foor, and up to
 * three colored major axes through origin. The floor can be placed on XY/YZ/XZ planes, with axes
 * following X/Y/Z. It supports perspective and orthographic cameras. In the 3D viewport, it is
 * drawn several times at different depths and overlapped for a softer, blended appearance. It
 * can be toggled in the overlay dropdown, and follows Blender's unit system settings.
 */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_base.bsl.hh"
#include "gpu_shader_math_vector_compare.bsl.hh"
#include "gpu_shader_utildefines.bsl.hh"

#include "draw_view.bsl.hh"

#include "overlay_common.bsl.hh"
#include "overlay_shader_shared.hh"

namespace overlay::grid {

/* -------------------------------------------------------------------- */
/** \name Common functions and structs
 * \{ */

struct BBox {
  float3 minv;
  float3 maxv;
};

enum class Axis : uchar { X = 0u, Y = 1u, Z = 2u };
enum class Plane : uchar { XY = 0u, YZ = 1u, XZ = 2u };

/** Swizzle helper on Axis, to avoid using `v[i]` access on some platforms. */
template<typename T, typename VecT> T swizzle_axis_get(VecT v, Axis axis)
{
  switch (axis) {
    case Axis::X:
      return v.x;
    case Axis::Y:
      return v.y;
    case Axis::Z:
      return v.z;
    default:
      return T(0.0f);
  }
}
template float swizzle_axis_get<float, float3>(float3, Axis axis);
template uint swizzle_axis_get<uint, uint3>(uint3, Axis axis);

/** Swizzle helper on Axis, to avoid using `v[i] = value` on some platforms. */
template<typename VecT, typename T> void swizzle_axis_set(VecT &v, T value, Axis axis)
{
  switch (axis) {
    case Axis::X:
      v.x = value;
      break;
    case Axis::Y:
      v.y = value;
      break;
    case Axis::Z:
      v.z = value;
      break;
  }
}
template void swizzle_axis_set<float3, float>(float3 &, float, Axis axis);
template void swizzle_axis_set<uint3, uint>(uint3 &, uint, Axis axis);

/** Given a plane, return the axis orthogonal to that plane. */
Axis orthogonal_axis(Plane plane)
{
  switch (plane) {
    case Plane::YZ:
      return Axis::X;
    case Plane::XZ:
      return Axis::Y;
    default: /* Plane::XY */
      return Axis::Z;
  }
}

/** Given a plane and an axis, return the other axis spanning that plane. */
Axis flip_axis(Plane plane, Axis axis)
{
  if (plane == Plane::YZ && axis != Axis::X) {
    return axis == Axis::Y ? Axis::Z : Axis::Y;
  }
  if (plane == Plane::XZ && axis != Axis::Y) {
    return axis == Axis::X ? Axis::Z : Axis::X;
  }
  if (plane == Plane::XY && axis != Axis::Z) {
    return axis == Axis::X ? Axis::Y : Axis::X;
  }
  return axis;
}

/** Given a vector assumed on the XY plane, swizzle it to a given plane. */
template<typename VecT> VecT rotate_to_plane(Plane plane, VecT v)
{
  switch (plane) {
    case Plane::YZ:
      return v.zxy;
    case Plane::XZ:
      return v.xzy;
    default: /* Plane::XY */
      return v;
  }
}
template uint3 rotate_to_plane<uint3>(Plane, uint3);
template float3 rotate_to_plane<float3>(Plane, float3);

/** Return the axis that results from `rotate_to_plane` above. */
Axis rotate_to_plane(Plane plane, Axis axis)
{
  uint3 mask = uint3(0u);
  swizzle_axis_set(mask, 1u, axis);
  mask = rotate_to_plane(plane, mask) * uint3(0u, 1u, 2u);
  return Axis(mask.x + mask.y + mask.z);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Grid resource table.
 * \{ */

struct Grid {
  /* Per level step size, based on selected units/subdivision, padded for std140. */
  [[uniform(0)]] const float4 (&steps)[OVERLAY_GRID_STEPS_LEN];
  /* Flags toggling grid plane, visible axes, and miscellaneous camera state. */
  [[push_constant]] const int flags;
  /* Toggle for if the current draw does the grid or the major axes. */
  [[push_constant]] const bool is_major_axis_draw;
  /* Index of current grid draw. */
  [[push_constant]] const int grid_iter;
  /* Nr. of lines along an axis. */
  [[push_constant]] const int num_lines;
  /* Fractional level, dependent on camera. */
  [[push_constant]] const float camera_level;
  /* Fractional offset, dependent on camera. */
  [[push_constant]] const float3 camera_offset;
  /* Clipping rectangle, specified in image views. */
  [[push_constant]] const float3 clip_dist;

  /** Test whether a given axis through origin should be colored. */
  bool is_major_axis_enabled(Axis axis) const
  {
    switch (axis) {
      case Axis::X:
        return flag_test(flags, SHOW_AXIS_X);
      case Axis::Y:
        return flag_test(flags, SHOW_AXIS_Y);
      case Axis::Z:
        return flag_test(flags, SHOW_AXIS_Z);
      default:
        return false;
    }
  }

  /** Return the floor plane to which the grid is oriented in world space. */
  Plane world_plane() const
  {
    if (flag_test(flags, PLANE_XZ)) {
      return Plane::XZ;
    }
    if (flag_test(flags, PLANE_YZ)) {
      return Plane::YZ;
    }
    return Plane::XY;
  }

  /** Return the non-fractional level at which the world grid's lowest level is placed. */
  int world_level(int local_level) const
  {
    /* In 3D views (non-SIMA, non-aligned), offset by -1 to render a sub-level. */
    const int level_offset = flag_test(flags, GRID_SIMA | GRID_ALIGNED) ? 0 : 1;
    return clamp(
        int(camera_level) - level_offset + local_level, 0, int(OVERLAY_GRID_STEPS_LEN - 1));
  }

  /* Get bounding box for the grid's clipping region. */
  BBox world_bbox(Plane plane, Axis axis, int level) const
  {
    if (flag_test(flags, GRID_SIMA)) {
      /* SpaceImage views simply clip to a region. */
      return BBox{.minv = float3(0.0f), .maxv = float3(clip_dist.xy, 1.0f)};
    }
    if (is_major_axis_draw && orthogonal_axis(plane) == axis) {
      /* Orthogonal axis is not clipped. */
      return BBox{.minv = float3(-FLT_MAX), .maxv = float3(FLT_MAX)};
    }
    /* Regular views clip to push constant. */
    const float3 offset = step_offset(plane, axis, level);
    return BBox{.minv = offset - clip_dist, .maxv = offset + clip_dist};
  }

  /** Get the correct step size for a grid line's level along the line's axis. */
  float step_size(Axis axis, int level, int level_offset = 0) const
  {
    const int level_clamp = clamp(level + level_offset, 0, int(OVERLAY_GRID_STEPS_LEN - 1));
    return swizzle_axis_get<float, float3>(steps[level_clamp].xyz, axis);
  }

  /** Get the correct, rounded offset for a grid line to move/snap along axes. */
  float3 step_offset(Plane plane, Axis axis, int level) const
  {
    /* Load camera offsets along line axis, and flipped axis on the same plane. */
    const Axis flip = flip_axis(plane, axis);
    const float axis_offset = swizzle_axis_get<float, float3>(camera_offset, axis);
    const float flip_offset = swizzle_axis_get<float, float3>(camera_offset, flip);
    /* All (major, minor) lines move along the line axis. */
    float3 offset = float3(0.0f);
    swizzle_axis_set(offset, axis_offset, axis);
    if (!is_major_axis_draw) {
      /* Minor lines also snap along the flipped axis. Major lines go through origin. */
      const float step = step_size(axis, level);
      swizzle_axis_set(offset, round(flip_offset / step) * step, flip);
    }
    return offset;
  }
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Line definition.
 * \{ */

struct Line {
  /* Vertex position, which is an endpoint of the line. */
  float3 P;
  /* Level: a single draw produces multiple grids at increasing levels of a hierarchy. */
  int level;
  /* Axis and plane define the line's placement. */
  Axis axis;
  Plane plane;

  /**
   * Create a floor grid on the XY plane, with major axes through origin.
   * The grid centers on origin, and spans [-1, 1] on X/Y.
   * Major axes intersect origin, and span [-1, 1] on X/Y/Z.
   */
  static Line create(uint vert_id, uint num_lines, uint num_levels, bool is_major_axis_line)
  {
    return is_major_axis_line ? Line::create_axis_impl(vert_id, num_levels) :
                                Line::create_line_impl(vert_id, num_lines, num_levels);
  }

  /**
   * Transform a local grid into world space: scale, rotate, translate to match
   * the intended state of the grid in the view.
   */
  Line local_to_world([[resource_table]] const Grid &grid) const
  {
    Line ws_line = {.level = grid.world_level(level), .plane = grid.world_plane()};
    /* Rotate grid to correct plane. */
    ws_line.axis = rotate_to_plane(ws_line.plane, axis);
    ws_line.P = rotate_to_plane(ws_line.plane, P);
    /* Scale grid lines to [-N, N] so they step 1m intervals. */
    ws_line.P *= max(float(grid.num_lines >> 1u), 1.0f);
    /* Scale and offset grid lines, so each level follows the camera in level-appropriate steps. */
    ws_line.P = ws_line.P * grid.step_size(ws_line.axis, ws_line.level) +
                grid.step_offset(ws_line.plane, ws_line.axis, ws_line.level);
    /* Apply additional SpaceImage constraints. */
    if (flag_test(grid.flags, GRID_SIMA)) {
      /* Set z to place the grid in front of/behind images/UDIMS (#156275), and always behind the
       * UV mesh. See `overlay_edit_uv.bsl.hh` for the full z-order. */
      ws_line.P.z = flag_test(grid.flags, GRID_OVER_IMAGE) ? 0.45f : 0.76f;
    }
    return ws_line;
  }

  /** Clamp line endpoint to within a bounding box. */
  Line clip(BBox bbox) const
  {
    Line line = *this;
    line.P = clamp(P, bbox.minv, bbox.maxv);
    return line;
  }

  /** Return true if this line runs along the axis orthogonal to its floor plane. */
  bool is_orthogonal() const
  {
    return axis == orthogonal_axis(plane);
  }

 private:
  static Line create_line_impl(uint vert_id, uint num_lines, uint num_levels)
  {
    Line line = {.plane = Plane::XY};
    /* Every pair of verts forms a line, indicated by bit 0.
     * Every pair of lines flips floor axis, indicated by bit 1.
     * Every set of num_lines lines encodes a level, overlapped. */
    const bool side = bool(vert_id & 0x1u);
    vert_id >>= 1u;
    line.axis = Axis(vert_id & 0x1u);
    vert_id >>= 1u;
    line.level = int(num_levels) - 1 - int(vert_id / num_lines);
    vert_id %= num_lines;
    /* Scale vertex index to [-1, 1]. */
    const float lines_half = max(float(num_lines >> 1u), 1.0f);
    const float line_index = (float(vert_id) - lines_half) / lines_half;
    /* Generate grid of N+1 lines, equidistantly placed on [-1, 1] over the X-axis. */
    line.P.x = line_index;
    line.P.y = side ? 1.0f : -1.0f;
    line.P.z = 0.0f;
    line.P.xy = (line.axis == Axis::Y) ? line.P.xy : line.P.yx;
    return line;
  }

  static Line create_axis_impl(uint vert_id, uint num_levels)
  {
    Line line = {.plane = Plane::XY};
    /* Every pair of verts forms a line, indicated by bit 0.
     * Every pair of lines rotates X-, Y-, Z-axes, indicated by bit 1.
     * For an axis line, the top-most draw level is used. */
    const bool side = bool(vert_id & 0x1u);
    vert_id >>= 1u;
    line.axis = Axis(vert_id);
    line.level = int(num_levels) - 1;
    /* Output a vertex as [-1, 1] on the axis, through origin. */
    line.P = float3(0.0f);
    swizzle_axis_set(line.P, side ? 1.0f : -1.0f, line.axis);
    return line;
  }
};

namespace cull {

/** Discard lines entirely outside a specified region. */
bool line_outside_bounds(BBox bbox, Line &ws_line)
{
  const Axis other = flip_axis(ws_line.plane, ws_line.axis);
  const float clip_min = swizzle_axis_get<float, float3>(max(bbox.minv, ws_line.P), other);
  const float clip_max = swizzle_axis_get<float, float3>(min(bbox.maxv, ws_line.P), other);
  return clip_min != clip_max;
}

/** Discard axis lines if they are disabled. */
bool line_axis_unused(Line ws_line, [[resource_table]] const Grid &grid)
{
  return grid.is_major_axis_draw && !grid.is_major_axis_enabled(ws_line.axis);
}

/** Discard lines if their level exceeds the maximum. */
bool line_level_exceeded(Line ws_line)
{
  return uint(ws_line.level) >= OVERLAY_GRID_STEPS_LEN;
}

/** Discard lines if they are overlapped by higher-level or axis lines. */
bool line_occluded(Line ls_line, Line ws_line, [[resource_table]] const Grid &grid)
{
  if (grid.is_major_axis_draw) {
    /* Never discard axis lines. */
    return false;
  }
  if (flag_test(grid.flags, GRID_SIMA)) {
    /* Never discard in UV editor. */
    return false;
  }

  /* Check whether a higher-level grid line occludes this one: given step sizes s1
   * (current) and s2 (one up) and integer position i*s1, compute j = i*s1/s2.
   * If j is close to integer, we can discard the current line. */
  if (uint(ls_line.level) < OVERLAY_GRID_STEPS_DRAW - 1 &&
      uint(ws_line.level) < OVERLAY_GRID_STEPS_LEN - 1)
  {
    const Axis other = flip_axis(ws_line.plane, ws_line.axis);
    const float f = swizzle_axis_get<float, float3>(ws_line.P, other);
    const float j = abs(f) / grid.step_size(ws_line.axis, ws_line.level, 1);
    if (is_equal(floor(j), j, 1e-4f)) {
      return true;
    }
  }

  return false;
}

}  // namespace cull

/** \} */

/* -------------------------------------------------------------------- */
/** \name Pipeline stages.
 * \{ */

struct VertOut {
  /* Line data. */
  [[smooth]] float3 lP;
  [[smooth]] float3 wP;
  [[flat]] float alpha;
  [[flat]] float emphasis;
  /* Anti-aliasing data. */
  [[flat]] float2 edge_start;
  [[no_perspective]] float2 edge_pos;
};

struct FragOut {
  [[frag_color(0)]] float4 color;
  [[frag_color(1)]] float4 line;
};

[[vertex]] void vert([[resource_table]] const Grid &grid,
                     [[resource_table]] const Uniform &uni,
                     [[resource_table]] const draw::View &views,
                     [[vertex_id]] const int &vert_id,
                     [[position]] float4 &position,
                     [[out]] VertOut &v_out)
{
  const uint view_id = 0;
  const ViewMatrices view = views.get(view_id);

  /* Discard by default on return. */
  position = float4(NAN_FLT);

  /* Build local and world-space grid lines. */
  Line ls_line = Line::create(
      vert_id, grid.num_lines, OVERLAY_GRID_STEPS_DRAW, grid.is_major_axis_draw);
  Line ws_line = ls_line.local_to_world(grid);

  const BBox bbox = grid.world_bbox(ws_line.plane, ws_line.axis, ws_line.level);
  if (/* Lines entirely outside the bounding box are discarded. */
      cull::line_outside_bounds(bbox, ws_line) ||
      /* Unused orthogonal lines disabled lines are discarded. */
      cull::line_axis_unused(ws_line, grid) ||
      /* Lines occluded by higher-level lines or major lines are discarded. */
      cull::line_occluded(ls_line, ws_line, grid) ||
      /* Lines exceeding level step size information are discarded. */
      cull::line_level_exceeded(ws_line))
  {
    return;
  }
  /* Surviving lines are clamped to within a bounding box. */
  ws_line = ws_line.clip(bbox);

  /* Line endpoint stage outputs. */
  v_out.lP = ls_line.P;
  v_out.wP = ws_line.P;
  v_out.emphasis = saturate(float(ls_line.level) - fract(grid.camera_level));
  v_out.alpha = saturate(ls_line.level + 1.0f - fract(grid.camera_level));
  if (!view.is_perspective()) {
    /* Add pixel-size fade for orthographic/planar, as we lack proper df/dx, df/dy. */
    const float step = grid.step_size(ws_line.axis, ws_line.level);
    v_out.alpha *= smoothstep(step * 0.25f, step * pow3f(0.25f), uni.uniform_buf.pixel_fac);
  }

  position = view.point_world_to_homogenous(ws_line.P);
  if (view.is_perspective() || flag_test(grid.flags, GRID_SIMA)) {
    /* To minimize z-fighting, the grid is drawn N times with progressive z-bias, making it fade
     * through geometry. The slight negative z-offset makes the grid "ghost" over geometry on the
     * same plane, while the offset range determines how much fade-in there is. */
    constexpr float z_near_offset = -0.00020f;
    constexpr float z_far_offset = 0.00025f;
    constexpr float z_steps = float(OVERLAY_GRID_ITER_LEN * OVERLAY_GRID_STEPS_DRAW);
    const float z_factor = float(grid.grid_iter * OVERLAY_GRID_STEPS_DRAW + ls_line.level) /
                           z_steps;
    position.z += mix(z_far_offset, z_near_offset, z_factor);
  }
  else if (flag_test(grid.flags, GRID_BEHIND_GEOMETRY)) {
    /* Force z to far plane, placing the grid behind all geometry. */
    position.z = 1.0f;
  }

  /* Anti-aliasing edge stage outputs. */
  v_out.edge_start = v_out.edge_pos = uni.proj(position);
}

[[fragment]] void frag([[resource_table]] const Grid &grid,
                       [[resource_table]] const Uniform &uni,
                       [[resource_table]] const draw::View &views,
                       [[frag_coord]] const float4 &frag_coord,
                       [[in]] const VertOut &v_in,
                       [[out]] FragOut &f_out)
{
  const uint view_id = 0;
  const ViewMatrices view = views.get(view_id);

  /* Test if a transformed vertex output overlaps with an active axis line. This means all
   * lines, axis or not, take that color. Avoids precision shenanigans at extreme scales. */
  constexpr float axis_epsilon = 2e-7f;
  const bool3 axis_mask = bool3(flag_test(grid.flags, SHOW_AXIS_X) &&
                                    is_equal<float2>(v_in.wP.yz, float2(0.0f), axis_epsilon),
                                flag_test(grid.flags, SHOW_AXIS_Y) &&
                                    is_equal<float2>(v_in.wP.xz, float2(0.0f), axis_epsilon),
                                flag_test(grid.flags, SHOW_AXIS_Z) &&
                                    is_equal<float2>(v_in.wP.xy, float2(0.0f), axis_epsilon));

  /* Axis line color is fixed by theme.
   * Grid line color is a mix of [grid, grid_emphasis], dependent on the level. */
  if (axis_mask.x) {
    f_out.color = uni.uniform_buf.colors.grid_axis_x;
  }
  else if (axis_mask.y) {
    f_out.color = uni.uniform_buf.colors.grid_axis_y;
  }
  else if (axis_mask.z) {
    f_out.color = uni.uniform_buf.colors.grid_axis_z;
  }
  else if (!grid.is_major_axis_draw) {
    f_out.color = mix(
        uni.uniform_buf.colors.grid, uni.uniform_buf.colors.grid_emphasis, v_in.emphasis);
  }
  f_out.color.a *= v_in.alpha;

  /* Attenuate output differently in perspective/orthographic. */
  if (view.is_perspective()) {
    /* Compute normalized view vector. */
    float3 V = view.position() - v_in.wP;
    float dist = length(V);
    V /= dist;

    /* Fade towards edge of grid. */
    float length_fade = 1.0f - min(1.0f, length(v_in.lP));
    f_out.color.a *= length_fade;

    /* Fade floor towards shallow angles. */
    if (v_in.wP.z == 0.0f) {
      f_out.color.a *= 1.0f - pow3f(1.0f - abs(V.z));
    }

    /* Fade towards clip plane. */
    float far_clip = -view.far();
    f_out.color.a *= 1.0f - smoothstep(0.0f, 0.5f * far_clip, dist - 0.5f * far_clip);
  }
  else {
    /* Fade at edge of grid for orthographic cameras, in case of extremely small units. */
    if (!flag_test(grid.flags, GRID_SIMA | GRID_ALIGNED)) {
      float length_fade = 1.0f - min(1.0f, dot(v_in.lP, v_in.lP));
      f_out.color.a *= pow2f(length_fade);
    }

    /* Fade at steep angles. */
    if (grid.world_plane() == Plane::XY) {
      float3 V = -view.forward();
      f_out.color.a *= 1.0f - pow3f(1.0f - abs(V.z));
    }
  }

  /* Alpha discard by stipple pattern; for low alpha we dither to account
   * for overlays incompatible with depth+blending, like MeshEdit. */
  constexpr float dash_length = 4.0f; /* Length of dash pattern line segments. */
  constexpr float fade_start = 0.1f;  /* Cutoff for dash fade; alpha above is fully drawn. */
  float dist = distance(v_in.edge_start, v_in.edge_pos);
  if (f_out.color.a < (1.0f / fade_start) &&
      (f_out.color.a / fade_start) < fract(dist / dash_length))
  {
    gpu_discard_fragment();
  }

  /* Grid iteration additive alpha in perspective view; lower iterations
   * are given stronger alpha to minimize pop-in of upper iterations. */
  if (view.is_perspective()) {
    float additive_alpha[OVERLAY_GRID_ITER_LEN] = {1.0f, 0.50f, 0.25f, 0.125f};
    f_out.color.a *= additive_alpha[grid.grid_iter];
  }

  /* Viewport anti-aliasing output.
   * - #159243: do not output AA information on straight lines in e.g. orthographic views,
   *   as these will periodically lie above/below a pixel, causing shimmering in motion.
   * - Do not output AA information on minor lines that are colored as major axis lines;
   *   the information below may not share the axis direction.
   */
  const bool overlaps_axis = any(axis_mask) && !grid.is_major_axis_draw;
  if (f_out.color.a != 0.0f && !flag_test(grid.flags, GRID_SIMA | GRID_ALIGNED) && !overlaps_axis)
  {
    f_out.line = overlay::pack_line_data(frag_coord.xy, v_in.edge_start, v_in.edge_pos);
  }
  else {
    f_out.line = float4(0.0f);
  }
}

/** \} */

}  // namespace overlay::grid

PipelineGraphic overlay_grid(overlay::grid::vert, overlay::grid::frag);
