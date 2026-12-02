/* SPDX-FileCopyrightText: 2016 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "MEM_guardedalloc.h"

#include "BLI_linear_allocator.hh"
#include "BLI_math_color_c.hh"
#include "BLI_math_geom_c.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_math_vector.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"

#include "BKE_attribute.hh"
#include "BKE_editmesh.hh"
#include "BKE_editmesh_cache.hh"
#include "BKE_global.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_mapping.hh"
#include "BKE_mesh_types.hh"
#include "BKE_mesh_wrapper.hh"
#include "BKE_object.hh"
#include "BKE_unit.hh"
#include "BKE_view3d_runtime.hh"

#include "DNA_mesh_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"
#include "DNA_screen_types.h"
#include "DNA_userdef_types.h"
#include "DNA_view3d_types.h"

#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "ED_view3d.hh"

#include "UI_interface.hh"
#include "UI_resources.hh"

#include "BLF_api.hh"
#include "WM_api.hh"

#include "draw_manager_text.hh"
#include "intern/bmesh_polygon.hh"

namespace blender {

struct ViewCachedString {
  float vec[3];
  union {
    uchar ub[4];
    int pack;
  } col;
  short sco[2];
  short xoffs, yoffs;
  short flag;
  bool shadow;
  bool align_center;

  StringRef str;
};

struct DRWTextStore {
  Vector<ViewCachedString> cache_strings;
  /** Backing storage for owned copies referenced by #ViewCachedString::str. */
  LinearAllocator<> string_allocator;
};

DRWTextStore *DRW_text_cache_create()
{
  return MEM_new<DRWTextStore>(__func__);
}

void DRW_text_cache_destroy(DRWTextStore *dt)
{
  if (dt == nullptr) {
    return;
  }
  MEM_delete(dt);
}

void DRW_text_cache_add(DRWTextStore *dt,
                        const float co[3],
                        const char *str,
                        const int str_len,
                        short xoffs,
                        short yoffs,
                        short flag,
                        const uchar col[4],
                        const bool shadow,
                        const bool align_center)
{
  ViewCachedString vos;

  if (flag & DRW_TEXT_CACHE_STRING_PTR) {
    BLI_assert(str_len == strlen(str));
    vos.str = StringRef(str);
  }
  else {
    vos.str = dt->string_allocator.copy_string(StringRef(str, str_len));
  }

  copy_v3_v3(vos.vec, co);
  copy_v4_v4_uchar(vos.col.ub, col);
  vos.xoffs = xoffs;
  vos.yoffs = yoffs;
  vos.flag = flag;
  vos.shadow = shadow;
  vos.align_center = align_center;

  dt->cache_strings.append(vos);
}

static void drw_text_cache_draw_ex(DRWTextStore *dt, const ARegion *region)
{
  int col_pack_prev = 0;

  float original_proj[4][4];
  GPU_matrix_projection_get(original_proj);
  wmOrtho2_region_pixelspace(region);

  GPU_matrix_push();
  GPU_matrix_identity_set();

  BLF_default_size(ui::style_get()->widget.points);
  const int font_id = BLF_set_default();

  float outline_dark_color[4] = {0, 0, 0, 0.8f};
  float outline_light_color[4] = {1, 1, 1, 0.8f};
  bool outline_is_dark = true;

  for (ViewCachedString &vos : dt->cache_strings) {
    if (vos.sco[0] != IS_CLIPPED) {
      if (col_pack_prev != vos.col.pack) {
        BLF_color4ubv(font_id, vos.col.ub);
        const uchar lightness = srgb_to_grayscale_byte(vos.col.ub);
        outline_is_dark = lightness > 96;
        col_pack_prev = vos.col.pack;
      }

      if (vos.align_center) {
        /* Measure the size of the string, then offset to align to the vertex. */
        float width, height;
        BLF_width_and_height(font_id, vos.str.data(), size_t(vos.str.size()), &width, &height);
        vos.xoffs -= short(width / 2.0f);
        vos.yoffs -= short(height / 2.0f);
      }

      const int font_id = BLF_default();
      if (vos.shadow) {
        BLF_enable(font_id, BLF_SHADOW);
        BLF_shadow(font_id,
                   FontShadowType::Outline,
                   outline_is_dark ? outline_dark_color : outline_light_color);
        BLF_shadow_offset(font_id, 0, 0);
      }
      else {
        BLF_disable(font_id, BLF_SHADOW);
      }
      BLF_draw_default(float(vos.sco[0] + vos.xoffs),
                       float(vos.sco[1] + vos.yoffs),
                       2.0f,
                       vos.str.data(),
                       size_t(vos.str.size()));
    }
  }

  GPU_matrix_pop();
  GPU_matrix_projection_set(original_proj);
}

void DRW_text_cache_draw(DRWTextStore *dt, const ARegion *region, const View3D *v3d)
{
  if (v3d) {
    RegionView3D *rv3d = static_cast<RegionView3D *>(region->regiondata);
    int tot = 0;
    /* project first and test */
    for (ViewCachedString &vos : dt->cache_strings) {
      if (ED_view3d_project_short_ex(
              region,
              (vos.flag & DRW_TEXT_CACHE_GLOBALSPACE) ? rv3d->persmat : rv3d->runtime->persmatob,
              (vos.flag & DRW_TEXT_CACHE_LOCALCLIP) != 0,
              vos.vec,
              vos.sco,
              V3D_PROJ_TEST_CLIP_BB | V3D_PROJ_TEST_CLIP_WIN | V3D_PROJ_TEST_CLIP_NEAR) ==
          V3D_PROJ_RET_OK)
      {
        tot++;
      }
      else {
        vos.sco[0] = IS_CLIPPED;
      }
    }

    if (tot) {
      /* Disable clipping for text */
      const bool rv3d_clipping_enabled = RV3D_CLIPPING_ENABLED(v3d, rv3d);
      if (rv3d_clipping_enabled) {
        GPU_clip_distances(0);
      }

      drw_text_cache_draw_ex(dt, region);

      if (rv3d_clipping_enabled) {
        GPU_clip_distances(6);
      }
    }
  }
  else {
    /* project first */
    const View2D *v2d = &region->v2d;
    float viewmat[4][4];
    rctf region_space = {0.0f, float(region->winx), 0.0f, float(region->winy)};
    BLI_rctf_transform_calc_m4_pivot_min(&v2d->cur, &region_space, viewmat);

    for (ViewCachedString &vos : dt->cache_strings) {
      float p[3];
      copy_v3_v3(p, vos.vec);
      mul_m4_v3(viewmat, p);

      vos.sco[0] = p[0];
      vos.sco[1] = p[1];
    }

    drw_text_cache_draw_ex(dt, region);
  }
}

namespace {

struct MeasureStatsContext {
  const View3D *v3d;
  const Object *ob;
  const UnitSettings *unit;
  DRWTextStore *dt;
  /* Do not use ASCII when using non-default unit system, some unit chars are UTF8
   * (micro, square, etc.). See #36090. */
  short txt_flag = DRW_TEXT_CACHE_GLOBALSPACE;
  /** Use a float conversion matching the grid size. */
  const char *conv_float;
  float4x4 clip_planes;
  /** When 2 or more edge-info options are enabled, space apart. */
  short edge_tex_sep;
  short edge_index_yoffs;
  bool do_global;
  bool do_moving;
  bool is_rad;
  short selectmode;
  uchar4 edge_len_col;
  uchar4 edge_ang_col;
  uchar4 face_area_col;
  uchar4 face_ang_col;
  uchar4 index_col;
};

}  // namespace

static std::optional<float3> edge_text_position(const MeasureStatsContext &ctx,
                                                const float3 &v1,
                                                const float3 &v2)
{
  float3 v1_clip, v2_clip;
  if (!clip_segment_v3_plane_n(v1, v2, ctx.clip_planes.ptr(), 4, v1_clip, v2_clip)) {
    return std::nullopt;
  }
  return math::transform_point(ctx.ob->object_to_world(), 0.5 * (v1_clip + v2_clip));
}

static void edge_length_text_add(const MeasureStatsContext &ctx, float3 v1, float3 v2)
{
  const std::optional<float3> co = edge_text_position(ctx, v1, v2);
  if (!co) {
    return;
  }
  if (ctx.do_global) {
    v1 = ctx.ob->object_to_world().view<3, 3>() * v1;
    v2 = ctx.ob->object_to_world().view<3, 3>() * v2;
  }
  char numstr[32];
  const size_t numstr_len =
      ctx.unit->system ? BKE_unit_value_as_string_scaled(
                             numstr, len_v3v3(v1, v2), 3, B_UNIT_LENGTH, *ctx.unit, false, true) :
                         SNPRINTF_RLEN(numstr, ctx.conv_float, len_v3v3(v1, v2));
  DRW_text_cache_add(
      ctx.dt, *co, numstr, numstr_len, 0, ctx.edge_tex_sep, ctx.txt_flag, ctx.edge_len_col);
}

static void edge_angle_text_add(
    const MeasureStatsContext &ctx, const float3 &v1, const float3 &v2, float3 no_a, float3 no_b)
{
  const std::optional<float3> co = edge_text_position(ctx, v1, v2);
  if (!co) {
    return;
  }
  if (ctx.do_global) {
    const float3x3 normal_matrix = math::transpose(float3x3(ctx.ob->world_to_object()));
    no_a = math::normalize(normal_matrix * no_a);
    no_b = math::normalize(normal_matrix * no_b);
  }
  const float angle = angle_normalized_v3v3(no_a, no_b);
  char numstr[32];
  const size_t numstr_len = SNPRINTF_RLEN(numstr,
                                          "%.3f%s",
                                          (ctx.is_rad) ? angle : RAD2DEGF(angle),
                                          (ctx.is_rad) ? "r" : BLI_STR_UTF8_DEGREE_SIGN);
  DRW_text_cache_add(
      ctx.dt, *co, numstr, numstr_len, 0, -ctx.edge_tex_sep, ctx.txt_flag, ctx.edge_ang_col);
}

static float triangle_area(const MeasureStatsContext &ctx, float3 v1, float3 v2, float3 v3)
{
  if (ctx.do_global) {
    v1 = ctx.ob->object_to_world().view<3, 3>() * v1;
    v2 = ctx.ob->object_to_world().view<3, 3>() * v2;
    v3 = ctx.ob->object_to_world().view<3, 3>() * v3;
  }
  return area_tri_v3(v1, v2, v3);
}

static void face_area_text_add(const MeasureStatsContext &ctx,
                               const float area,
                               const float3 &center)
{
  const float3 co = math::transform_point(ctx.ob->object_to_world(), center);
  char numstr[32];
  const size_t numstr_len = ctx.unit->system ?
                                BKE_unit_value_as_string_scaled(
                                    numstr, area, 3, B_UNIT_AREA, *ctx.unit, false, true) :
                                SNPRINTF_RLEN(numstr, ctx.conv_float, area);
  DRW_text_cache_add(ctx.dt, co, numstr, numstr_len, 0, 0, ctx.txt_flag, ctx.face_area_col);
}

static void face_corner_angle_text_add(const MeasureStatsContext &ctx,
                                       float3 v_prev,
                                       const float3 &v,
                                       float3 v_next,
                                       const float3 &face_center)
{
  const float3 co = math::transform_point(ctx.ob->object_to_world(),
                                          math::interpolate(face_center, v, 0.8f));
  float3 v_angle = v;
  if (ctx.do_global) {
    v_prev = ctx.ob->object_to_world().view<3, 3>() * v_prev;
    v_angle = ctx.ob->object_to_world().view<3, 3>() * v_angle;
    v_next = ctx.ob->object_to_world().view<3, 3>() * v_next;
  }
  const float angle = angle_v3v3v3(v_prev, v_angle, v_next);
  char numstr[32];
  const size_t numstr_len = SNPRINTF_RLEN(numstr,
                                          "%.3f%s",
                                          (ctx.is_rad) ? angle : RAD2DEGF(angle),
                                          (ctx.is_rad) ? "r" : BLI_STR_UTF8_DEGREE_SIGN);
  DRW_text_cache_add(ctx.dt, co, numstr, numstr_len, 0, 0, ctx.txt_flag, ctx.face_ang_col);
}

static void index_text_add(const MeasureStatsContext &ctx, const float3 &co, const int index)
{
  char numstr[32];
  const size_t numstr_len = SNPRINTF_RLEN(numstr, "%d", index);
  DRW_text_cache_add(ctx.dt,
                     math::transform_point(ctx.ob->object_to_world(), co),
                     numstr,
                     numstr_len,
                     0,
                     0,
                     ctx.txt_flag,
                     ctx.index_col,
                     true,
                     false);
}

static void edge_index_text_add(const MeasureStatsContext &ctx,
                                const float3 &v1,
                                const float3 &v2,
                                const int index)
{
  const std::optional<float3> co = edge_text_position(ctx, v1, v2);
  if (!co) {
    return;
  }
  char numstr[32];
  const size_t numstr_len = SNPRINTF_RLEN(numstr, "%d", index);
  DRW_text_cache_add(ctx.dt,
                     *co,
                     numstr,
                     numstr_len,
                     0,
                     ctx.edge_index_yoffs,
                     ctx.txt_flag,
                     ctx.index_col,
                     true,
                     false);
}

static void edit_mesh_measure_stats_bmesh(const MeasureStatsContext &ctx,
                                          const Mesh &cage,
                                          const EditMesh &em,
                                          BMesh &bm)
{
  const eView3DOverlay_EditFlag edit_flag = ctx.v3d->overlay.edit_flag;
  const bool do_moving = ctx.do_moving;
  /* Allow for displaying shape keys and deform modifiers. The cage is indexed with BMesh indices,
   * so it needs at least as many elements. Modifiers like Mirror append after the originals. */
  const bool cage_covers_bmesh = BKE_mesh_wrapper_vert_len(&cage) >= bm.totvert &&
                                 BKE_mesh_wrapper_face_len(&cage) >= bm.totface;
  const Span<float3> vert_positions = cage_covers_bmesh ? BKE_mesh_wrapper_vert_coords(&cage) :
                                                          Span<float3>();
  const bool use_coords = !vert_positions.is_empty();
  if (use_coords) {
    BM_mesh_elem_index_ensure(&bm, BM_VERT);
  }
  const auto vert_co = [&](const BMVert *v) -> float3 {
    return use_coords ? vert_positions[BM_elem_index_get(v)] : float3(v->co);
  };

  BMIter iter;

  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_LEN) {
    BMEdge *eed;
    BM_ITER_MESH (eed, &iter, &bm, BM_EDGES_OF_MESH) {
      /* Draw selected edges, or edges next to selected verts while dragging. */
      if (BM_elem_flag_test(eed, BM_ELEM_SELECT) ||
          (do_moving && (BM_elem_flag_test(eed->v1, BM_ELEM_SELECT) ||
                         BM_elem_flag_test(eed->v2, BM_ELEM_SELECT))))
      {
        edge_length_text_add(ctx, vert_co(eed->v1), vert_co(eed->v2));
      }
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_ANG) {
    Span<float3> face_normals;
    if (use_coords) {
      BM_mesh_elem_index_ensure(&bm, BM_FACE);
      /* TODO: This is not const correct for wrapper meshes, but it should be okay because
       * every evaluated object gets its own evaluated cage mesh (they are not shared). */
      face_normals = BKE_mesh_wrapper_face_normals(const_cast<Mesh *>(&cage));
    }
    const auto face_no = [&](const BMFace *f) -> float3 {
      return use_coords ? face_normals[BM_elem_index_get(f)] : float3(f->no);
    };

    BMEdge *eed;
    BM_ITER_MESH (eed, &iter, &bm, BM_EDGES_OF_MESH) {
      BMLoop *l_a, *l_b;
      if (!BM_edge_loop_pair(eed, &l_a, &l_b)) {
        continue;
      }
      /* Draw selected edges, or edges next to selected verts while dragging. */
      if (BM_elem_flag_test(eed, BM_ELEM_SELECT) ||
          (do_moving && (BM_elem_flag_test(eed->v1, BM_ELEM_SELECT) ||
                         BM_elem_flag_test(eed->v2, BM_ELEM_SELECT) ||
                         /* Special case, this is useful to show when verts connected
                          * to this edge via a face are being transformed. */
                         BM_elem_flag_test(l_a->next->next->v, BM_ELEM_SELECT) ||
                         BM_elem_flag_test(l_a->prev->v, BM_ELEM_SELECT) ||
                         BM_elem_flag_test(l_b->next->next->v, BM_ELEM_SELECT) ||
                         BM_elem_flag_test(l_b->prev->v, BM_ELEM_SELECT))))
      {
        edge_angle_text_add(
            ctx, vert_co(eed->v1), vert_co(eed->v2), face_no(l_a->f), face_no(l_b->f));
      }
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_FACE_AREA) {
    /* would be nice to use BM_face_calc_area, but that is for 2d faces
     * so instead add up tessellation triangle areas */
    BMFace *f;
    /* Alternative to using `poly_to_tri_count(i, BM_elem_index_get(f->l_first))`
     * without having to add an extra loop. */
    int tri_index = 0;
    BM_ITER_MESH (f, &iter, &bm, BM_FACES_OF_MESH) {
      const int f_corner_tris_len = f->len - 2;
      if (BM_elem_flag_test(f, BM_ELEM_SELECT)) {
        float area = 0.0f;
        float3 center(0.0f);
        for (const std::array<BMLoop *, 3> &tri :
             em.looptris.as_span().slice(tri_index, f_corner_tris_len))
        {
          const float3 v1 = vert_co(tri[0]->v);
          const float3 v2 = vert_co(tri[1]->v);
          const float3 v3 = vert_co(tri[2]->v);
          center += v1;
          center += v2;
          center += v3;
          area += triangle_area(ctx, v1, v2, v3);
        }
        face_area_text_add(ctx, area, center * (1.0f / float(f_corner_tris_len * 3)));
      }
      tri_index += f_corner_tris_len;
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_FACE_ANG) {
    BMFace *efa;
    BM_ITER_MESH (efa, &iter, &bm, BM_FACES_OF_MESH) {
      const bool is_face_sel = BM_elem_flag_test_bool(efa, BM_ELEM_SELECT);
      if (!(is_face_sel || do_moving)) {
        continue;
      }
      std::optional<float3> center;
      BMIter liter;
      BMLoop *loop;
      BM_ITER_ELEM (loop, &liter, efa, BM_LOOPS_OF_FACE) {
        if (!(is_face_sel || (do_moving && (BM_elem_flag_test(loop->v, BM_ELEM_SELECT) ||
                                            BM_elem_flag_test(loop->prev->v, BM_ELEM_SELECT) ||
                                            BM_elem_flag_test(loop->next->v, BM_ELEM_SELECT)))))
        {
          continue;
        }
        /* Lazy init center calculation. */
        if (!center) {
          center.emplace();
          if (use_coords) {
            BM_face_calc_center_bounds_vcos(&bm, efa, *center, vert_positions);
          }
          else {
            BM_face_calc_center_bounds(efa, *center);
          }
        }
        face_corner_angle_text_add(
            ctx, vert_co(loop->prev->v), vert_co(loop->v), vert_co(loop->next->v), *center);
      }
    }
  }

  /* This option is for mesh ops and addons debugging; only available in UI if Blender starts
   * with `--debug`. */
  if (edit_flag & V3D_OVERLAY_EDIT_INDICES) {
    int i;
    if (ctx.selectmode & SCE_SELECT_VERTEX) {
      BMVert *v;
      BM_ITER_MESH_INDEX (v, &iter, &bm, BM_VERTS_OF_MESH, i) {
        if (BM_elem_flag_test(v, BM_ELEM_SELECT)) {
          index_text_add(ctx, vert_co(v), i);
        }
      }
    }
    if (ctx.selectmode & SCE_SELECT_EDGE) {
      BMEdge *eed;
      BM_ITER_MESH_INDEX (eed, &iter, &bm, BM_EDGES_OF_MESH, i) {
        if (BM_elem_flag_test(eed, BM_ELEM_SELECT)) {
          edge_index_text_add(ctx, vert_co(eed->v1), vert_co(eed->v2), i);
        }
      }
    }
    if (ctx.selectmode & SCE_SELECT_FACE) {
      BMFace *f;
      BM_ITER_MESH_INDEX (f, &iter, &bm, BM_FACES_OF_MESH, i) {
        if (BM_elem_flag_test(f, BM_ELEM_SELECT)) {
          float3 co;
          if (use_coords) {
            BM_face_calc_center_median_vcos(&bm, f, co, vert_positions);
          }
          else {
            BM_face_calc_center_median(f, co);
          }
          index_text_add(ctx, co, i);
        }
      }
    }
  }
}

static float3 face_center_bounds_calc(const Span<float3> positions, const Span<int> face_verts)
{
  float3 min(std::numeric_limits<float>::max());
  float3 max(std::numeric_limits<float>::lowest());
  for (const int vert : face_verts) {
    math::min_max(positions[vert], min, max);
  }
  return math::midpoint(min, max);
}

static void edit_mesh_measure_stats_mesh(const MeasureStatsContext &ctx,
                                         const Mesh &cage,
                                         const Mesh &mesh_orig)
{
  if (cage.verts_num != mesh_orig.verts_num || cage.edges_num != mesh_orig.edges_num ||
      cage.faces_num != mesh_orig.faces_num)
  {
    return;
  }
  const eView3DOverlay_EditFlag edit_flag = ctx.v3d->overlay.edit_flag;
  const bool do_moving = ctx.do_moving;
  const Span<float3> positions = cage.vert_positions();
  const Span<int2> edges = cage.edges();
  const OffsetIndices faces = cage.faces();
  const Span<int> corner_verts = cage.corner_verts();

  const bke::AttributeAccessor orig_attributes = mesh_orig.attributes();
  const VArraySpan<bool> select_vert = *orig_attributes.lookup_or_default<bool>(
      ".select_vert", bke::AttrDomain::Point, false);
  const VArraySpan<bool> select_edge = *orig_attributes.lookup_or_default<bool>(
      ".select_edge", bke::AttrDomain::Edge, false);
  const VArraySpan<bool> select_poly = *orig_attributes.lookup_or_default<bool>(
      ".select_poly", bke::AttrDomain::Face, false);

  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_LEN) {
    for (const int edge : edges.index_range()) {
      const int2 edge_verts = edges[edge];
      /* Draw selected edges, or edges next to selected verts while dragging. */
      if (select_edge[edge] ||
          (do_moving && (select_vert[edge_verts[0]] || select_vert[edge_verts[1]])))
      {
        edge_length_text_add(ctx, positions[edge_verts[0]], positions[edge_verts[1]]);
      }
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_ANG) {
    const Span<float3> face_normals = cage.face_normals();
    const Span<int> corner_to_face = cage.corner_to_face_map();
    Array<int> edge_to_corner_offsets;
    Array<int> edge_to_corner_indices;
    const GroupedSpan<int> edge_to_corner_map = bke::mesh::build_edge_to_corner_map(
        cage.corner_edges(), edges.size(), edge_to_corner_offsets, edge_to_corner_indices);

    /* Whether the vertices of the corner's face around its edge, but not on it, are selected. */
    const auto face_other_verts_selected = [&](const int corner) {
      const IndexRange face = faces[corner_to_face[corner]];
      const int corner_next = bke::mesh::face_corner_next(face, corner);
      return select_vert[corner_verts[bke::mesh::face_corner_next(face, corner_next)]] ||
             select_vert[corner_verts[bke::mesh::face_corner_prev(face, corner)]];
    };

    for (const int edge : edges.index_range()) {
      /* Like #BM_edge_loop_pair, only manifold edges have an angle. */
      const Span<int> edge_corners = edge_to_corner_map[edge];
      if (edge_corners.size() != 2) {
        continue;
      }
      const int corner_a = edge_corners[0];
      const int corner_b = edge_corners[1];
      const int2 edge_verts = edges[edge];
      /* Draw selected edges, or edges next to selected verts while dragging. */
      if (select_edge[edge] ||
          (do_moving &&
           (select_vert[edge_verts[0]] || select_vert[edge_verts[1]] ||
            /* Special case, this is useful to show when verts connected
             * to this edge via a face are being transformed. */
            face_other_verts_selected(corner_a) || face_other_verts_selected(corner_b))))
      {
        edge_angle_text_add(ctx,
                            positions[edge_verts[0]],
                            positions[edge_verts[1]],
                            face_normals[corner_to_face[corner_a]],
                            face_normals[corner_to_face[corner_b]]);
      }
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_FACE_AREA) {
    const Span<int3> corner_tris = cage.corner_tris();
    for (const int face : faces.index_range()) {
      if (!select_poly[face]) {
        continue;
      }
      const IndexRange tris = bke::mesh::face_triangles_range(faces, face);
      float area = 0.0f;
      float3 center(0.0f);
      for (const int3 &tri : corner_tris.slice(tris)) {
        const float3 v1 = positions[corner_verts[tri[0]]];
        const float3 v2 = positions[corner_verts[tri[1]]];
        const float3 v3 = positions[corner_verts[tri[2]]];
        center += v1;
        center += v2;
        center += v3;
        area += triangle_area(ctx, v1, v2, v3);
      }
      face_area_text_add(ctx, area, center * (1.0f / float(tris.size() * 3)));
    }
  }

  if (edit_flag & V3D_OVERLAY_EDIT_FACE_ANG) {
    for (const int face : faces.index_range()) {
      const bool is_face_sel = select_poly[face];
      if (!(is_face_sel || do_moving)) {
        continue;
      }
      const IndexRange face_corners = faces[face];
      std::optional<float3> center;
      for (const int corner : face_corners) {
        const int vert_prev = corner_verts[bke::mesh::face_corner_prev(face_corners, corner)];
        const int vert = corner_verts[corner];
        const int vert_next = corner_verts[bke::mesh::face_corner_next(face_corners, corner)];
        if (!(is_face_sel || (do_moving && (select_vert[vert] || select_vert[vert_prev] ||
                                            select_vert[vert_next]))))
        {
          continue;
        }
        /* Lazy init center calculation. */
        if (!center) {
          center = face_center_bounds_calc(positions, corner_verts.slice(face_corners));
        }
        face_corner_angle_text_add(
            ctx, positions[vert_prev], positions[vert], positions[vert_next], *center);
      }
    }
  }

  /* This option is for mesh ops and addons debugging; only available in UI if Blender starts
   * with `--debug`. */
  if (edit_flag & V3D_OVERLAY_EDIT_INDICES) {
    if (ctx.selectmode & SCE_SELECT_VERTEX) {
      for (const int vert : positions.index_range()) {
        if (select_vert[vert]) {
          index_text_add(ctx, positions[vert], vert);
        }
      }
    }
    if (ctx.selectmode & SCE_SELECT_EDGE) {
      for (const int edge : edges.index_range()) {
        if (select_edge[edge]) {
          edge_index_text_add(ctx, positions[edges[edge][0]], positions[edges[edge][1]], edge);
        }
      }
    }
    if (ctx.selectmode & SCE_SELECT_FACE) {
      for (const int face : faces.index_range()) {
        if (select_poly[face]) {
          index_text_add(
              ctx, bke::mesh::face_center_calc(positions, corner_verts.slice(faces[face])), face);
        }
      }
    }
  }
}

void DRW_text_edit_mesh_measure_stats(const ARegion *region,
                                      const View3D *v3d,
                                      const Object *ob,
                                      const UnitSettings &unit,
                                      DRWTextStore *dt)
{
  const Mesh *mesh = BKE_object_get_editmesh_eval_cage(ob);
  if (!mesh) {
    return;
  }
  const EditMesh *em = mesh->runtime->edit_mesh.get();
  const Mesh *mesh_orig = BKE_object_get_pre_modified_mesh(ob);
  if (!BKE_editmesh_eval_orig_map_available(*mesh, mesh_orig)) {
    return;
  }
  const eView3DOverlay_EditFlag edit_flag = v3d->overlay.edit_flag;

  MeasureStatsContext ctx;
  ctx.v3d = v3d;
  ctx.ob = ob;
  ctx.unit = &unit;
  ctx.dt = dt;
  ctx.selectmode = em->selectmode;
  ctx.do_global = (v3d->flag & V3D_GLOBAL_STATS) != 0;
  ctx.do_moving = (G.moving & G_TRANSFORM_EDIT) != 0;
  ctx.is_rad = (unit.system_rotation == USER_UNIT_ROT_RADIANS);

  short edge_tex_count = 0;
  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_LEN) {
    edge_tex_count += 1;
  }
  if (edit_flag & V3D_OVERLAY_EDIT_EDGE_ANG) {
    edge_tex_count += 1;
  }
  if ((edit_flag & V3D_OVERLAY_EDIT_INDICES) && (em->selectmode & SCE_SELECT_EDGE)) {
    edge_tex_count += 1;
  }
  ctx.edge_tex_sep = short((edge_tex_count - 1) * 5.0f * UI_SCALE_FAC);
  if (edge_tex_count == 2) {
    ctx.edge_index_yoffs = (edit_flag & V3D_OVERLAY_EDIT_EDGE_LEN) ? -ctx.edge_tex_sep :
                                                                     ctx.edge_tex_sep;
  }
  else {
    ctx.edge_index_yoffs = 0;
  }

  /* Make the precision of the display value proportionate to the grid-size. */
  const float grid = unit.system ? unit.scale_length : v3d->grid;
  if (grid <= 0.01f) {
    ctx.conv_float = "%.6g";
  }
  else if (grid <= 0.1f) {
    ctx.conv_float = "%.5g";
  }
  else if (grid <= 1.0f) {
    ctx.conv_float = "%.4g";
  }
  else if (grid <= 10.0f) {
    ctx.conv_float = "%.3g";
  }
  else {
    ctx.conv_float = "%.2g";
  }

  if (edit_flag &
      (V3D_OVERLAY_EDIT_EDGE_LEN | V3D_OVERLAY_EDIT_EDGE_ANG | V3D_OVERLAY_EDIT_INDICES))
  {
    BoundBox bb;
    const rcti rect = {0, region->winx, 0, region->winy};

    ED_view3d_clipping_calc(&bb, ctx.clip_planes.ptr(), region, ob, &rect);
  }

  ctx.edge_len_col = uchar4(0, 0, 0, 255);
  ctx.edge_ang_col = uchar4(0, 0, 0, 255);
  ctx.face_area_col = uchar4(0, 0, 0, 255);
  ctx.face_ang_col = uchar4(0, 0, 0, 255);
  ui::theme::get_color_3ubv(TH_DRAWEXTRA_EDGELEN, ctx.edge_len_col);
  ui::theme::get_color_3ubv(TH_DRAWEXTRA_EDGEANG, ctx.edge_ang_col);
  ui::theme::get_color_3ubv(TH_DRAWEXTRA_FACEAREA, ctx.face_area_col);
  ui::theme::get_color_3ubv(TH_DRAWEXTRA_FACEANG, ctx.face_ang_col);
  ui::theme::get_color_4ubv(TH_TEXT_HI, ctx.index_col);

  /* The cage is drawn, but the original elements' state decides how to access it. */
  if (BMesh *bm = const_cast<BMesh *>(BKE_editmesh_bmesh_get(mesh_orig))) {
    edit_mesh_measure_stats_bmesh(ctx, *mesh, *em, *bm);
  }
  else {
    edit_mesh_measure_stats_mesh(ctx, *mesh, *BKE_object_get_original_mesh(ob));
  }
}

}  // namespace blender
