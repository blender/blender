/* SPDX-FileCopyrightText: 2020-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpencil
 */

#pragma once

#include "draw_grease_pencil.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpencil_defines.hh"
#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_common_hash.bsl.hh"
#include "gpu_shader_math_vector.bsl.hh"

namespace gpencil {

struct VertOut {
  [[smooth]] float4 color_mul;
  [[smooth]] float4 color_add;
  [[smooth]] float3 P;
  [[smooth]] float2 uv;
  [[flat]] float4 aspect;
  [[flat]] float2 sspos_0;
  [[flat]] float4 sspos_1;
  [[flat]] float4 sspos_2;
  [[flat]] float2 sspos_3;
  [[flat]] float3 point_length;
  [[flat]] uint mat_flag;
  [[flat]] float depth;
  [[no_perspective]] float4 thickness;
  [[no_perspective]] float hardness;
};

struct Resources {
  [[sampler(2)]] sampler2D gp_fill_tx;
  [[sampler(3)]] sampler2D gp_stroke_tx;
  [[sampler(4)]] sampler2DDepth gp_scene_depth_tx;
  [[sampler(5)]] sampler2D gp_mask_tx;

  [[uniform(4), frequency(BATCH)]] gpMaterial (&gp_materials)[GPENCIL_MATERIAL_BUFFER_LEN];
  [[uniform(3), frequency(BATCH)]] gpLight (&gp_lights)[GPENCIL_LIGHT_BUFFER_LEN];

  [[push_constant]] float2 viewport_size;
  /* Per Object */
  [[push_constant]] float3 gp_normal;
  [[push_constant]] bool gp_stroke_order3d;
  [[push_constant]] int gp_material_offset;
  /* Per Layer */
  [[push_constant]] float gp_vertex_color_opacity;
  [[push_constant]] float4 gp_layer_tint;
  [[push_constant]] float gp_layer_opacity;
  [[push_constant]] float gp_stroke_index_offset;

  void color_output(
      VertOut &v_out, float4 stroke_col, float4 vert_col, float vert_strength, float mix_tex) const
  {
    /* Mix stroke with other colors. */
    float4 mixed_col = stroke_col;
    mixed_col.rgb = mix(mixed_col.rgb, vert_col.rgb, vert_col.a * gp_vertex_color_opacity);
    mixed_col.rgb = mix(mixed_col.rgb, gp_layer_tint.rgb, gp_layer_tint.a);
    mixed_col.a *= vert_strength * gp_layer_opacity;
    /**
     * This is what the fragment shader looks like.
     * out = col * v_out.color_mul + col.a * v_out.color_add.
     * v_out.color_mul is how much of the texture color to keep.
     * v_out.color_add is how much of the mixed color to add.
     * Note that we never add alpha. This is to keep the texture act as a stencil.
     * We do however, modulate the alpha (reduce it).
     */
    /* We add the mixed color. This is 100% mix (no texture visible). */
    v_out.color_mul = float4(mixed_col.aaa, mixed_col.a);
    v_out.color_add = float4(mixed_col.rgb * mixed_col.a, 0.0f);
    /* Then we blend according to the texture mix factor.
     * Note that we keep the alpha modulation. */
    v_out.color_mul.rgb *= mix_tex;
    v_out.color_add.rgb *= 1.0f - mix_tex;
  }

  float3 gpencil_lighting(float3 P) const
  {
    float3 light_accum = float3(0.0f);
    for (int i = 0; i < GPENCIL_LIGHT_BUFFER_LEN; i++) {
      if (float3(gp_lights[i].light_color).x == -1.0f) {
        break;
      }
      float3 L = gp_lights[i].position - P;
      float vis = 1.0f;
      gpLightType type = gp_lights[i].type;
      /* Spot Attenuation. */
      if (type == GP_LIGHT_TYPE_SPOT) {
        float3x3 rot_scale = float3x3(gp_lights[i].right, gp_lights[i].up, gp_lights[i].forward);
        float3 local_L = rot_scale * L;
        local_L /= abs(local_L.z);
        float ellipse = inversesqrt(length_squared(local_L));
        vis *= smoothstep(
            0.0f, 1.0f, (ellipse - gp_lights[i].spot_size) / gp_lights[i].spot_blend);
        /* Also mask +Z cone. */
        vis *= step(0.0f, local_L.z);
      }
      /* Inverse square decay. Skip for suns. */
      float L_len_sqr = length_squared(L);
      if (type < GP_LIGHT_TYPE_SUN) {
        vis /= L_len_sqr;
      }
      else {
        L = gp_lights[i].forward;
        L_len_sqr = 1.0f;
      }
      /* Lambertian falloff */
      if (type != GP_LIGHT_TYPE_AMBIENT) {
        L /= sqrt(L_len_sqr);
        vis *= clamp(dot(gp_normal, L), 0.0f, 1.0f);
      }
      light_accum += vis * gp_lights[i].light_color;
    }
    /* Clamp to avoid NaNs. */
    return clamp(light_accum, 0.0f, 1e10f);
  }
};

[[vertex]]
void vert_main([[resource_table]] Resources &srt,
               [[resource_table]] draw::Resource &resources,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::Infos &infos,
               [[resource_table]] const draw::View &views,
               [[resource_table]] const draw::GreasePencil &gpencil,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  uint resource_id = resources.get(inst_index).resource_id<1>();

  const ObjectMatrices obj = models.get(resource_id);
  const ObjectInfos info = infos.get(resource_id);
  const ViewMatrices view = views.get(0);

  float vert_strength;
  float4 vert_color;
  float3 vert_N;

  const draw::GreasePencil::PointData point_data1 = gpencil.stroke_point_data(vert_id);
  const gpMaterial gp_mat = srt.gp_materials[point_data1.mat + srt.gp_material_offset];
  const gpMaterialFlag gp_flag = gp_mat.flag;

  v_out.point_length.z = gp_mat.stroke_u_scale;

  out_pos = gpencil.process_vertex(vert_id,
                                   obj,
                                   info,
                                   view,
                                   float4(srt.viewport_size, 1.0f / srt.viewport_size),
                                   v_out.P,
                                   vert_N,
                                   vert_color,
                                   vert_strength,
                                   v_out.uv,
                                   v_out.sspos_0,
                                   v_out.sspos_1,
                                   v_out.sspos_2,
                                   v_out.sspos_3,
                                   v_out.point_length,
                                   v_out.aspect,
                                   v_out.thickness,
                                   v_out.hardness,
                                   gp_flag,
                                   gp_mat.alignment_rot);

  if (flag_test(vert_id, GP_IS_STROKE_VERTEX_BIT)) {
    if (!flag_test(gp_flag, GP_STROKE_ALIGNMENT)) {
      v_out.uv.x *= gp_mat.stroke_u_scale;
    }

    /* Special case: We don't use vertex color if material Holdout. */
    if (flag_test(gp_flag, GP_STROKE_HOLDOUT)) {
      vert_color = float4(0.0f);
    }

    srt.color_output(
        v_out, gp_mat.stroke_color, vert_color, vert_strength, gp_mat.stroke_texture_mix);

    v_out.mat_flag = gp_flag & ~GP_FILL_FLAGS;
    v_out.mat_flag |= uint(point_data1.mat + srt.gp_material_offset) << GPENCIL_MATID_SHIFT;

    if (srt.gp_stroke_order3d) {
      /* Use the fragment depth (see fragment shader). */
      v_out.depth = -1.0f;
    }
    else if (flag_test(gp_flag, GP_STROKE_OVERLAP)) {
      /* Use the index of the point as depth.
       * This means the stroke can overlap itself. */
      v_out.depth = (float(point_data1.point_id) + srt.gp_stroke_index_offset + 2.0f) * 0.0000002f;
    }
    else {
      /* Use the index of first point of the stroke as depth.
       * We render using a greater depth test this means the stroke
       * cannot overlap itself.
       * We offset by one so that the fill can be overlapped by its stroke.
       * The offset is ok since we pad the strokes data because of adjacency infos. */
      v_out.depth = (float(point_data1.stroke_id) + srt.gp_stroke_index_offset + 2.0f) *
                    0.0000002f;
    }
  }
  else {
    float4 uv1 = gpencil.stroke_point_uv(vert_id);
    float4 fcol1 = gpencil.stroke_point_fill_color(vert_id);
    float4 fill_col = gp_mat.fill_color;

    /* Special case: We don't modulate alpha in gradient mode. */
    if (flag_test(gp_flag, GP_FILL_GRADIENT_USE)) {
      fill_col.a = 1.0f;
    }

    /* Decode fill opacity. */
    float4 fcol_decode = float4(fcol1.rgb, floor(fcol1.a / 10.0f));
    float fill_opacity = fcol1.a - (fcol_decode.a * 10);
    fcol_decode.a /= 10000.0f;

    /* Special case: We don't use vertex color if material Holdout. */
    if (flag_test(gp_flag, GP_FILL_HOLDOUT)) {
      fcol_decode = float4(0.0f);
    }

    /* Apply opacity. */
    fill_col.a *= fill_opacity;
    /* If factor is > 1 force opacity. */
    if (fill_opacity > 1.0f) {
      fill_col.a += fill_opacity - 1.0f;
    }

    fill_col.a = clamp(fill_col.a, 0.0f, 1.0f);

    srt.color_output(v_out, fill_col, fcol_decode, 1.0f, gp_mat.fill_texture_mix);

    v_out.mat_flag = gp_flag & GP_FILL_FLAGS;
    v_out.mat_flag |= GP_FILL;
    v_out.mat_flag |= uint(point_data1.mat + srt.gp_material_offset) << GPENCIL_MATID_SHIFT;

    v_out.uv = float2x2(gp_mat.fill_uv_rot_scale.xy, gp_mat.fill_uv_rot_scale.zw) * uv1.xy +
               gp_mat.fill_uv_offset;

    if (srt.gp_stroke_order3d) {
      /* Use the fragment depth (see fragment shader). */
      v_out.depth = -1.0f;
    }
    else {
      /* Use the index of first point of the stroke as depth. */
      v_out.depth = (float(point_data1.stroke_id) + srt.gp_stroke_index_offset + 1.0f) *
                    0.0000002f;
    }
  }
}

/* dx and dy are only needed for dots and squares. */
float4 get_color(const Resources &srt, const VertOut &v_out, float2 uv, float2 dx, float2 dy)
{
  float4 col;
  if (flag_test(v_out.mat_flag, GP_STROKE_TEXTURE_USE)) {
    bool premul = flag_test(v_out.mat_flag, GP_STROKE_TEXTURE_PREMUL);
    col = textureGrad(srt.gp_stroke_tx, uv, dx, dy);
    if (premul && !(col.a == 0.0f || col.a == 1.0f)) {
      col.rgb = col.rgb / col.a;
    }
  }
  else if (flag_test(v_out.mat_flag, GP_FILL_TEXTURE_USE)) {
    bool use_clip = flag_test(v_out.mat_flag, GP_FILL_TEXTURE_CLIP);
    float2 uvs = (use_clip) ? clamp(uv, 0.0f, 1.0f) : uv;
    bool premul = flag_test(v_out.mat_flag, GP_FILL_TEXTURE_PREMUL);
    col = textureGrad(srt.gp_fill_tx, uvs, dx, dy);
    if (premul && !(col.a == 0.0f || col.a == 1.0f)) {
      col.rgb = col.rgb / col.a;
    }
  }
  else if (flag_test(v_out.mat_flag, GP_FILL_GRADIENT_USE)) {
    bool radial = flag_test(v_out.mat_flag, GP_FILL_GRADIENT_RADIAL);
    float fac = clamp(radial ? length(uv * 2.0f - 1.0f) : uv.x, 0.0f, 1.0f);
    col = textureLod(srt.gp_fill_tx, float2(fac, 0.0f), 0.0f);
  }
  else /* SOLID */ {
    col = float4(1.0f);
  }
  col.rgb *= col.a;

  /* When `v_out.color_mul` is interpolated for each fragment, it might not always be
   * exactly 1.0 in the default case. To fix this, clamp any value very close to 1.0 to 1.0. See
   * #156278. */
  float4 color_mul_fixed = max(step(1.0f - 1e-6f, v_out.color_mul), v_out.color_mul);
  /* Composite all other colors on top of texture color.
   * Everything is pre-multiply by `col.a` to have the stencil effect. */
  col = col * color_mul_fixed + col.a * v_out.color_add;

  col.rgb *= srt.gpencil_lighting(v_out.P);

  if (flag_test(v_out.mat_flag, GP_STROKE_ALIGNMENT)) {  // dot and squares
    uv = uv * 2.0f - 1.0f;
    if (flag_test(v_out.mat_flag, GP_STROKE_DOTS)) {
      col *= draw::GreasePencil::stroke_hardess_mask(length(uv), v_out.hardness);
    }
    else {
      uv = abs(uv);
      col *= draw::GreasePencil::stroke_hardess_mask(max(uv.x, uv.y), v_out.hardness);
    }
  }

  return col;
}

float2x2 calculate_rotation_matrix(float2 x_axis)
{
  float2 y_axis = orthogonal(x_axis);
  return transpose(float2x2(x_axis, y_axis));
}

struct RandomParameters {
  float random_size;
  float random_strength;
  float random_rotation;

  float random_hue;
  float random_saturation;
  float random_value;

  float random_noise_scale;
  float random_seed_offset;
};

RandomParameters unpack_random(uint4 random_packed)
{
  float2 unpacked_x = unpackUnorm2x16(random_packed.x);
  float4 unpacked_y = unpackUnorm4x8(random_packed.y);
  float2 unpacked_z = unpackUnorm2x16(random_packed.z);
  return {unpacked_x.x,
          unpacked_x.y,
          unpacked_y.x,
          unpacked_y.y,
          unpacked_y.z,
          unpacked_y.w,
          unpacked_z.x * GP_RANDOM_NOISE_SCALE_MAX,
          unpacked_z.y * GP_RANDOM_SEED_OFFSET_SCALE};
}

float simple_noise(float x)
{
  int int_x = int(x);
  float factor = smoothstep(0.0f, 1.0f, fract(x));
  return mix(hash_uint_to_float(uint(int_x)), hash_uint_to_float(uint(int_x) + 1u), factor);
}

float noise_level_2(float x)
{
  return (simple_noise(x) + simple_noise(x * 0.353953f)) * 0.5f;
}

float4 get_dot_color(
    const Resources &srt, const VertOut &v_out, float2 uv, int i, float2 dx, float2 dy)
{
  uint matid = v_out.mat_flag >> GPENCIL_MATID_SHIFT;
  RandomParameters Parameters = unpack_random(srt.gp_materials[matid].random_packed);

  float noise_x = float(i) * Parameters.random_noise_scale + Parameters.random_seed_offset;

  /* Apply scale, rotate and aspect around the center of the dot/square. */
  uv -= 0.5f;

  if (Parameters.random_rotation > 0.0f || Parameters.random_size > 0.0f) {
    float rand_rot = noise_level_2(noise_x + 69637.532f);
    rand_rot -= 0.5f;
    rand_rot *= 2.0f;
    rand_rot *= M_PI;
    rand_rot *= Parameters.random_rotation;

    float2x2 mat = calculate_rotation_matrix(float2(cos(rand_rot), sin(rand_rot)));

    if (Parameters.random_size > 0.0f) {
      float rand_siz = noise_level_2(noise_x + 18559.853f);
      rand_siz *= Parameters.random_size;
      rand_siz = 1.0f - rand_siz;

      rand_siz = 1.0f / rand_siz;
      mat[0] = mat[0] * rand_siz;
      mat[1] = mat[1] * rand_siz;
    }

    uv = mat * uv;
    dx = mat * dx;
    dy = mat * dy;
  }

  uv *= v_out.aspect.xy;
  dx *= v_out.aspect.xy;
  dy *= v_out.aspect.xy;

  uv += 0.5f;

  float4 col = get_color(srt, v_out, uv, dx, dy);
  if (Parameters.random_hue > 0.0f || Parameters.random_saturation > 0.0f ||
      Parameters.random_value > 0.0f)
  {
    float4 col_hsva;
    rgb_to_hsv(col, col_hsva);

    float rand_hue = noise_level_2(noise_x + 97715.184f);
    float rand_sat = noise_level_2(noise_x + 16430.953f);
    float rand_val = noise_level_2(noise_x + 86191.195f);

    col_hsva.x += (rand_hue - 0.5f) * Parameters.random_hue;
    col_hsva.y *= 1.0f + (rand_sat * 2.0f - 1.0f) * Parameters.random_saturation;
    col_hsva.z *= 1.0f - Parameters.random_value + rand_val * 2.0f * Parameters.random_value;

    col_hsva.x = fract(col_hsva.x);
    col_hsva.y = clamp(col_hsva.y, 0.0f, 1.0f);
    col_hsva.z = clamp(col_hsva.z, 0.0f, 1.0f);

    hsv_to_rgb(col_hsva, col);
  }

  if (Parameters.random_strength > 0.0f) {
    float rand = noise_level_2(noise_x + 68916.135f);

    rand -= 1.0f;
    rand *= Parameters.random_strength;
    rand += 1.0f;

    col *= rand;
  }

  return col;
}

float4 alpha_over(float4 base, float4 over)
{
  return (1.0f - over.w) * base + over;
}

float4 to_cam(float4 a, bool is_perspective)
{
  if (is_perspective) {
    return float4(a.x / a.z, a.y / a.z, a.z, a.w / a.z);
  }
  return a;
}

float4 from_cam(float4 a, bool is_perspective)
{
  if (is_perspective) {
    return float4(a.x * a.z, a.y * a.z, a.z, a.w * a.z);
  }
  return a;
}

float point_i_to_local_t(const VertOut &v_out, bool is_perspective, float i, float4 p1, float4 p2)
{
  float i_start = v_out.point_length.x;
  float i_end = v_out.point_length.y;
  float point_density = v_out.point_length.z;
  float i_delta = i_end - i_start;

  uint placement_mode = v_out.mat_flag & GP_DOTS_PLACEMENT_MODE;

  if (placement_mode == GP_DOTS_PLACEMENT_MODE_RADIUS) {
    float4 P1 = from_cam(p1, is_perspective);
    float4 P2 = from_cam(p2, is_perspective);
    float r1 = P1.w;
    float r2 = P2.w;
    float a = r2 - r1;
    float l = length(P1.xyz - P2.xyz);

    if (abs(a) < 0.001f * l) {
      return (i / point_density - i_start) / i_delta;
    }

    if (!is_perspective) {
      float b = 2.0f * log(a / r1 + 1.0f) / i_delta;
      float exp_b = exp(b);
      l = a * (exp_b + 1.0f) / (exp_b - 1.0f);
    }

    /* Avoid division by zero. */
    if (r1 <= 0.0f || l <= 0.0f || l == a) {
      return 0.0f;
    }

    float E = (l + a) / (l - a);
    float E_i = pow(E, (i / point_density - i_start) / 2.0f);

    return r1 * (E_i - 1.0f) / a;
  }

  return (i / point_density - i_start) / i_delta;
}

float local_t_to_point_i(const VertOut &v_out, bool is_perspective, float t, float4 p1, float4 p2)
{
  float i_start = v_out.point_length.x;
  float i_end = v_out.point_length.y;
  float point_density = v_out.point_length.z;
  float i_delta = i_end - i_start;

  uint placement_mode = v_out.mat_flag & GP_DOTS_PLACEMENT_MODE;

  if (placement_mode == GP_DOTS_PLACEMENT_MODE_RADIUS) {
    float4 P1 = from_cam(p1, is_perspective);
    float4 P2 = from_cam(p2, is_perspective);
    float r1 = P1.w;
    float r2 = P2.w;
    float a = r2 - r1;
    float l = length(P1.xyz - P2.xyz);

    if (abs(a) < 0.001f * l) {
      return (t * i_delta + i_start) * point_density;
    }

    if (!is_perspective) {
      float b = 2.0f * log(a / r1 + 1.0f) / i_delta;
      float exp_b = exp(b);
      l = a * (exp_b + 1.0f) / (exp_b - 1.0f);
    }

    /* Avoid division by zero. */
    if (r1 <= 0.0f || l <= 0.0f || l == a) {
      return 0.0f;
    }

    float E = (l + a) / (l - a);
    float E_i = t * a / r1 + 1.0f;

    return (2.0f * log(E_i) / log(E) + i_start) * point_density;
  }

  return (t * i_delta + i_start) * point_density;
}

float screen_t_to_local_t(float screen_t, float z1, float z2, bool is_perspective)
{
  if (!is_perspective) {
    return screen_t;
  }

  float f = (1.0f - screen_t);
  float k = z2 / z1 - 1.0f;
  return screen_t / (k * f + 1.0f);
}

/**
 * Calculate the `t` values for the two circles on a uneven capsule that intersection the point
 * `p0`.
 */
float2 uneven_capsule_intersection(float2 p0, float2 p1, float2 p2, float r1, float r2)
{
  float l = distance(p1, p2);

  float local_dis_sq = dot(p2 - p1, p2 - p1);
  float X = (dot(p0 - p1, p2 - p1) / local_dis_sq) * l;
  float2 p_t = p1 + (p2 - p1) * (X / l);
  float Y = distance(p_t, p0);

  float a = l * l - (r2 - r1) * (r2 - r1);
  float b = -2.0f * (r1 * (r2 - r1) + l * X);
  float c = Y * Y + X * X - r1 * r1;

  float discriminant = b * b - 4.0f * a * c;
  if (discriminant < 0.0f) {
    return float2(-1.0f, -1.0f);
  }

  /* The quadratic equation. */
  float2 t = (float2(-1.0f, 1.0f) * sqrt(discriminant) - b) / (2.0f * a);

  if (r1 < r2) {
    if (l - r2 < -r1) {
      return float2(t.x, 1.0f);
    }
  }
  else {
    if (l + r2 < r1) {
      return float2(0.0f, t.y);
    }
  }

  return t;
}

int2 get_bounds(const VertOut &v_out, bool is_perspective, float2 p0, float4 p1, float4 p2)
{
  uint placement_mode = v_out.mat_flag & GP_DOTS_PLACEMENT_MODE;
  if (placement_mode == GP_DOTS_PLACEMENT_MODE_COUNT && v_out.point_length.z == 1.0f) {
    return int2(0, 1);
  }

  int min_lower = int(ceil(local_t_to_point_i(v_out, is_perspective, 0.0f, p1, p2)));
  int max_upper = int(ceil(local_t_to_point_i(v_out, is_perspective, 1.0f, p1, p2)));

  if (!(p1.z > 0.0f && p2.z > 0.0f)) {
    return int2(min_lower, max_upper);
  }

  float r1 = p1.w;
  float r2 = p2.w;

  /* Scale each circle up by the diagonal of the square. */
  bool is_squares = !flag_test(v_out.mat_flag, GP_STROKE_DOTS);
  if (is_squares) {
    r1 *= M_SQRT2;
    r2 *= M_SQRT2;
  }

  float2 ts = uneven_capsule_intersection(p0, p1.xy, p2.xy, r1, r2);

  if (ts.x == -1.0f && ts.y == -1.0f) {
    return int2(0, 0);
  }

  if (ts.y < 0.0f || ts.x > 1.0f) {
    return int2(0, 0);
  }

  float t_min = screen_t_to_local_t(saturate(ts.x), p1.z, p2.z, is_perspective);
  float t_max = screen_t_to_local_t(saturate(ts.y), p1.z, p2.z, is_perspective);

  int lower = int(floor(local_t_to_point_i(v_out, is_perspective, t_min, p1, p2)));
  int upper = int(ceil(local_t_to_point_i(v_out, is_perspective, t_max, p1, p2))) + 1;

  lower = max(min_lower, lower);
  upper = min(max_upper, upper);

  return int2(lower, upper);
}

float3 ndc_to_view(const ViewMatrices &view, float2 viewport_size, float4 ndc)
{
  if (view.is_perspective()) {
    float3 view_pos = (view.wininv * ndc).xyz;
    view_pos.z *= -1.0f;
    return view_pos;
  }
  float aspect = viewport_size.x / viewport_size.y;
  return float3(ndc.xy / float2(1.0f, aspect), 1.0f);
}

struct FragOut {
  [[frag_color(0)]] float4 color;
  [[frag_color(1)]] float4 reveal;
};

[[fragment]]
void frag_main([[resource_table]] const Resources &srt,
               [[resource_table]] const draw::View &views,
               [[frag_coord]] const float4 frag_co,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out,
               [[frag_depth(any)]] float &out_frag_depth)
{
  const ViewMatrices view = views.get(0);
  const bool is_perspective = view.is_perspective();
  const float2 vp_size = srt.viewport_size;

  uint placement_mode = v_out.mat_flag & GP_DOTS_PLACEMENT_MODE;
  bool is_single_dot = placement_mode == GP_DOTS_PLACEMENT_MODE_COUNT &&
                       v_out.point_length.z == 1.0f;

  float4 frag_color;

  if (flag_test(v_out.mat_flag, GP_FILL)) {
    /* Fills. */
    float2 dx = gpu_dfdx(v_out.uv);
    float2 dy = gpu_dfdy(v_out.uv);

    frag_color = get_color(srt, v_out, v_out.uv, dx, dy);
  }
  else {
    if (flag_test(v_out.mat_flag, GP_STROKE_ALIGNMENT)) {
      /* Dots and squares. */
      if (!is_single_dot) {
        float radius1 = draw::GreasePencil::screen_space_to_radius(v_out.sspos_1);
        float radius2 = draw::GreasePencil::screen_space_to_radius(v_out.sspos_2);

        float4 ndc1 = draw::GreasePencil::screen_space_to_ndc(v_out.sspos_1, vp_size);
        float4 ndc2 = draw::GreasePencil::screen_space_to_ndc(v_out.sspos_2, vp_size);

        float3 v1 = ndc_to_view(view, vp_size, ndc1);
        float3 v2 = ndc_to_view(view, vp_size, ndc2);

        float3 view_dir = ndc_to_view(
            view, vp_size, float4(frag_co.xy / vp_size.xy, 0.0f, 1.0f) * 2.0f - 1.0f);
        float2 view_coord = view_dir.xy / view_dir.z;

        float scale_fac = 2.0f / vp_size.x;
        if (is_perspective) {
          scale_fac *= view.wininv[0][0] / view_dir.z;
        }

        float4 P1 = float4(v1, radius1 * scale_fac);
        float4 P2 = float4(v2, radius2 * scale_fac);

        float4 p1 = to_cam(P1, is_perspective);
        float4 p2 = to_cam(P2, is_perspective);

        int2 bounds = get_bounds(v_out, is_perspective, view_coord, p1, p2);
        int lower = bounds.x;
        int upper = bounds.y;

        float2 pre_dx = gpu_dfdx(view_coord);
        float2 pre_dy = gpu_dfdy(view_coord);

        frag_color = float4(0.0f);
        /* Loop through backwards so we can break early. */
        for (int i = upper - 1; i >= lower; i--) {
          float t = point_i_to_local_t(v_out, is_perspective, float(i), p1, p2);

          float4 pos = to_cam(P1 + (P2 - P1) * t, is_perspective);

          float2 uv = (view_coord - pos.xy) / pos.w;
          float2 dx = pre_dx / pos.w;
          float2 dy = pre_dy / pos.w;

          float2x2 mat = calculate_rotation_matrix(v_out.aspect.zw);
          uv = mat * uv;
          dx = mat * dx;
          dy = mat * dy;

          uv = uv * 0.5f + 0.5f;
          dx = dx * 0.5f;
          dy = dy * 0.5f;

          frag_color = alpha_over(get_dot_color(srt, v_out, uv, i, dx, dy), frag_color);

          /* Break early if full opacity. */
          if (frag_color.w > 0.999f) {
            break;
          }
        }
      }
      else {
        int i = int(v_out.point_length.x);
        float2 dx = gpu_dfdx(v_out.uv);
        float2 dy = gpu_dfdy(v_out.uv);

        frag_color = get_dot_color(srt, v_out, v_out.uv, i, dx, dy);
      }
    }
    else {
      /* Lines. */
      float2 dx = gpu_dfdx(v_out.uv);
      float2 dy = gpu_dfdy(v_out.uv);

      frag_color = get_color(srt, v_out, v_out.uv, dx, dy);
      frag_color *= draw::GreasePencil::stroke_mask(frag_co.xy,
                                                    v_out.sspos_1.xy,
                                                    v_out.sspos_2.xy,
                                                    v_out.sspos_0,
                                                    v_out.sspos_3,
                                                    v_out.uv,
                                                    v_out.mat_flag,
                                                    v_out.thickness.x,
                                                    v_out.hardness,
                                                    v_out.thickness.zw);
    }
  }

  /* To avoid aliasing artifacts, we reduce the opacity of small strokes. */
  frag_color *= smoothstep(0.0f, 1.0f, v_out.thickness.y);

  /* Holdout materials. */
  if (flag_test(v_out.mat_flag, GP_STROKE_HOLDOUT | GP_FILL_HOLDOUT)) {
    frag_out.reveal = frag_color.aaaa;
  }
  else {
    /* NOT holdout materials.
     * For compatibility with colored alpha buffer.
     * Note that we are limited to mono-chromatic alpha blending here
     * because of the blend equation and the limit of 1 color target
     * when using custom color blending. */
    frag_out.reveal = float4(0.0f, 0.0f, 0.0f, frag_color.a);

    if (frag_color.a < 0.001f) {
      gpu_discard_fragment();
      return;
    }
  }

  float2 fb_size = max(float2(textureSize(srt.gp_scene_depth_tx, 0).xy),
                       float2(textureSize(srt.gp_mask_tx, 0).xy));
  float2 uvs = frag_co.xy / fb_size;
  /* Manual depth test */
  float scene_depth = texture(srt.gp_scene_depth_tx, uvs).r;
  if (frag_co.z > scene_depth) {
    gpu_discard_fragment();
    return;
  }

  /* FIXME(fclem): Grrr. This is bad for performance but it's the easiest way to not get
   * depth written where the mask obliterate the layer. */
  float mask = texture(srt.gp_mask_tx, uvs).r;
  if (mask < 0.001f) {
    gpu_discard_fragment();
    return;
  }

  frag_out.color = frag_color;

  /* We override the fragment depth using the fragment shader to ensure a constant value.
   * This has a cost as the depth test cannot happen early.
   * We could do this in the vertex shader but then perspective interpolation of uvs and
   * fragment clipping gets really complicated. */
  if (v_out.depth >= 0.0f) {
    out_frag_depth = v_out.depth;
  }
  else {
    out_frag_depth = frag_co.z;
  }
}

}  // namespace gpencil

PipelineGraphic gpencil_geometry(gpencil::vert_main, gpencil::frag_main);
