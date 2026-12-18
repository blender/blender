/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/**
 * Depth of Field Gather accumulator.
 * We currently have only 2 which are very similar.
 * One is for the half-resolution gather passes and the other one for slight in focus regions.
 */

#include "eevee_colorspace_lib.bsl.hh"
#include "eevee_depth_of_field_lib.bsl.hh"
#include "eevee_reverse_z_lib.bsl.hh"
#include "eevee_sampling_lib.bsl.hh"
#include "gpu_shader_debug_gradients.bsl.hh"
#include "gpu_shader_math_angle.bsl.hh"
#include "gpu_shader_math_matrix_construct.bsl.hh"
#include "gpu_shader_math_safe.bsl.hh"
#include "gpu_shader_sampling.bsl.hh"

/* -------------------------------------------------------------------- */
/** \name Options.
 * \{ */

namespace eevee::dof {

struct DofGatherData {
  float4 color;
  float weight;
  float dist; /* TODO remove */
  /* For scatter occlusion. */
  float coc;
  float coc_sqr;
  /* For ring bucket merging. */
  float transparency;

  float layer_opacity;
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Constants.
 * \{ */

/** \} */

static constexpr int gather_ring_density = 3;
static constexpr int gather_density_change_ring = 1;
static constexpr float coc_radius_error = 2.0f;

struct AccumulatorConstants {
  [[compilation_constant]] const bool is_hole_fill;
  [[compilation_constant]] const bool is_resolve;
  [[compilation_constant]] const bool is_foreground;
  [[compilation_constant]] const bool use_lut;

  int gather_ring_count() const
  {
    if (is_hole_fill) [[static_branch]] {
      /* No need for very high density for hole_fill. */
      return 3;
    }
    else {
      return DOF_GATHER_RING_COUNT;
    }
  }

  /* Dictates the maximum good quality blur. */
  int gather_max_density_change() const
  {
    if (is_hole_fill) [[static_branch]] {
      return 0;
    }
    else {
      return 50;
    }
  }

  float unit_ring_radius() const
  {
    return 1.0f / float(gather_ring_count());
  }
  float unit_sample_radius() const
  {
    return 1.0f / float(gather_ring_count() + 0.5f);
  }
  float large_kernel_radius() const
  {
    return 0.5f + float(gather_ring_count());
  }
  float smaller_kernel_radius() const
  {
    return 0.5f + float(gather_ring_count() - gather_density_change_ring);
  }
  /* NOTE(fclem) the bias is reducing issues with density change visible transition. */
  float radius_downscale_factor() const
  {
    return smaller_kernel_radius() / large_kernel_radius();
  }
  int change_density_at_ring() const
  {
    return gather_ring_count() - gather_density_change_ring + 1;
  }
};

struct Accumulator {
  [[resource_table]] AccumulatorConstants consts;

  [[sampler(5), condition(use_lut)]] sampler2D bokeh_lut_tx;

  [[uniform(0)]] const DepthOfFieldData &dof_buf;

  [[resource_table]] Sampling sampling;
  [[resource_table]] draw::View views;

  /* -------------------------------------------------------------------- */
  /** \name Gather common.
   * \{ */

  /* Intersection with the center of the kernel. */
  float dof_intersection_weight(float coc,
                                float distance_from_center,
                                float intersection_multiplier)
  {
    if (no_smooth_intersection) {
      return step(0.0f, (abs(coc) - distance_from_center));
    }
    /* (Slide 64). */
    return saturate((abs(coc) - distance_from_center) * intersection_multiplier + 0.5f);
  }

  /* Returns weight of the sample for the outer bucket (containing previous
   * rings). */
  float dof_gather_accum_weight(float coc, float bordering_radius, bool first_ring)
  {
    /* First ring has nothing to be mixed against. */
    if (first_ring) {
      return 0.0f;
    }
    return saturate(coc - bordering_radius);
  }

  void dof_gather_amend_weight(DofGatherData &sample_data, float weight)
  {
    sample_data.color *= weight;
    sample_data.coc *= weight;
    sample_data.coc_sqr *= weight;
    sample_data.weight *= weight;
  }

  void dof_gather_accumulate_sample(DofGatherData sample_data,
                                    float weight,
                                    DofGatherData &accum_data)
  {
    accum_data.color += sample_data.color * weight;
    accum_data.coc += sample_data.coc * weight;
    accum_data.coc_sqr += sample_data.coc * (sample_data.coc * weight);
    accum_data.weight += weight;
  }

  void dof_gather_accumulate_sample_pair(DofGatherData pair_data[2],
                                         float bordering_radius,
                                         float intersection_multiplier,
                                         bool first_ring,
                                         const bool do_fast_gather,
                                         const bool foreground,
                                         DofGatherData &ring_data,
                                         DofGatherData &accum_data)
  {
    if (do_fast_gather) {
      for (int i = 0; i < 2; i++) {
        dof_gather_accumulate_sample(pair_data[i], 1.0f, accum_data);
        accum_data.layer_opacity += 1.0f;
      }
      return;
    }

#if 0
    constexpr float mirroring_threshold = -dof_layer_threshold - dof_layer_offset;
    /* TODO(fclem) Promote to parameter? dither with Noise? */
    constexpr float mirroring_min_distance = 15.0f;
    if (pair_data[0].coc < mirroring_threshold &&
        (pair_data[1].coc - mirroring_min_distance) > pair_data[0].coc)
    {
      pair_data[1].coc = pair_data[0].coc;
    }
    else if (pair_data[1].coc < mirroring_threshold &&
             (pair_data[0].coc - mirroring_min_distance) > pair_data[1].coc)
    {
      pair_data[0].coc = pair_data[1].coc;
    }
#endif

    for (int i = 0; i < 2; i++) {
      float sample_weight = dof_sample_weight(pair_data[i].coc);
      float layer_weight = dof_layer_weight(pair_data[i].coc, foreground, consts.is_resolve);
      float inter_weight = dof_intersection_weight(
          pair_data[i].coc, pair_data[i].dist, intersection_multiplier);
      float weight = inter_weight * layer_weight * sample_weight;

      /* If a CoC is larger than bordering radius we accumulate it to the general accumulator.
       * If not, we accumulate to the ring bucket. This is to have more consistent sample
       * occlusion.
       */
      float accum_weight = dof_gather_accum_weight(pair_data[i].coc, bordering_radius, first_ring);
      dof_gather_accumulate_sample(pair_data[i], weight * accum_weight, accum_data);
      dof_gather_accumulate_sample(pair_data[i], weight * (1.0f - accum_weight), ring_data);

      accum_data.layer_opacity += layer_weight;

      if (foreground) {
        ring_data.transparency += 1.0f - inter_weight * layer_weight;
      }
      else {
        float coc = foreground ? -pair_data[i].coc : pair_data[i].coc;
        ring_data.transparency += saturate(coc - bordering_radius);
      }
    }
  }

  void dof_gather_accumulate_sample_ring(DofGatherData ring_data,
                                         int sample_count,
                                         bool first_ring,
                                         const bool do_fast_gather,
                                         /* accum_data occludes the ring_data if true. */
                                         const bool reversed_occlusion,
                                         DofGatherData &accum_data)
  {
    if (do_fast_gather) {
      /* Do nothing as ring_data contains nothing. All samples are already in
       * accum_data. */
      return;
    }

    if (first_ring) {
      /* Layer opacity is directly accumulated into accum_data data. */
      accum_data.color = ring_data.color;
      accum_data.coc = ring_data.coc;
      accum_data.coc_sqr = ring_data.coc_sqr;
      accum_data.weight = ring_data.weight;

      accum_data.transparency = ring_data.transparency / float(sample_count);
      return;
    }

    if (ring_data.weight == 0.0f) {
      return;
    }

    float ring_avg_coc = ring_data.coc / ring_data.weight;
    float accum_avg_coc = accum_data.coc / accum_data.weight;

    /* Smooth test to set opacity to see if the ring average coc occludes the
     * accumulation. Test is reversed to be multiplied against opacity. */
    float ring_occlu = saturate(accum_avg_coc - ring_avg_coc);
    /* The bias here is arbitrary. Seems to avoid weird looking foreground in most
     * cases. We might need to make it a parameter or find a relative bias. */
    float accum_occlu = saturate((ring_avg_coc - accum_avg_coc) * 0.1f - 1.0f);

    if (consts.is_resolve) {
      ring_occlu = accum_occlu = 0.0f;
    }

    if (no_gather_occlusion) {
      ring_occlu = 0.0f;
      accum_occlu = 0.0f;
    }

    /* (Slide 40) */
    float ring_opacity = saturate(1.0f - ring_data.transparency / float(sample_count));
    float accum_opacity = 1.0f - accum_data.transparency;

    if (reversed_occlusion) {
      /* Accum_data occludes the ring. */
      float alpha = (accum_data.weight == 0.0f) ? 0.0f : accum_opacity * accum_occlu;
      float one_minus_alpha = 1.0f - alpha;

      accum_data.color += ring_data.color * one_minus_alpha;
      accum_data.coc += ring_data.coc * one_minus_alpha;
      accum_data.coc_sqr += ring_data.coc_sqr * one_minus_alpha;
      accum_data.weight += ring_data.weight * one_minus_alpha;

      accum_data.transparency *= 1.0f - ring_opacity;
    }
    else {
      /* Ring occludes the accum_data (Same as reference). */
      float alpha = (accum_data.weight == 0.0f) ? 1.0f : (ring_opacity * ring_occlu);
      float one_minus_alpha = 1.0f - alpha;

      accum_data.color = accum_data.color * one_minus_alpha + ring_data.color;
      accum_data.coc = accum_data.coc * one_minus_alpha + ring_data.coc;
      accum_data.coc_sqr = accum_data.coc_sqr * one_minus_alpha + ring_data.coc_sqr;
      accum_data.weight = accum_data.weight * one_minus_alpha + ring_data.weight;
    }
  }

  /* FIXME(fclem) Seems to be wrong since it needs `ringcount + 1` as input for
   * slight-focus gather. */
  /* This should be replaced by web_sample_count_get() but doing so is breaking other things. */
  int dof_gather_total_sample_count(const int ring_count, const int ring_density)
  {
    return (ring_count * ring_count - ring_count) * ring_density + 1;
  }

  void dof_gather_accumulate_center_sample(DofGatherData center_data,
                                           float bordering_radius,
                                           int i_radius,
                                           const bool do_fast_gather,
                                           const bool foreground,
                                           const bool resolve,
                                           DofGatherData &accum_data)
  {
    float layer_weight = dof_layer_weight(center_data.coc, foreground, resolve);
    float sample_weight = dof_sample_weight(center_data.coc);
    float weight = layer_weight * sample_weight;
    float accum_weight = dof_gather_accum_weight(center_data.coc, bordering_radius, false);

    if (do_fast_gather) {
      /* Hope for the compiler to optimize the above. */
      layer_weight = 1.0f;
      sample_weight = 1.0f;
      accum_weight = 1.0f;
      weight = 1.0f;
    }

    center_data.transparency = 1.0f - weight;

    dof_gather_accumulate_sample(center_data, weight * accum_weight, accum_data);

    if (!do_fast_gather) {
      if (resolve) {
        /* NOTE(fclem): Hack to smooth transition to full in-focus opacity. */
        int total_sample_count = dof_gather_total_sample_count(i_radius + 1,
                                                               dof_slight_focus_density);
        float fac = saturate(1.0f - abs(center_data.coc) / float(dof_layer_threshold));
        accum_data.layer_opacity += float(total_sample_count) * fac * fac;
      }
      accum_data.layer_opacity += layer_weight;

      /* Logic of dof_gather_accumulate_sample(). */
      weight *= (1.0f - accum_weight);
      center_data.coc_sqr = center_data.coc * (center_data.coc * weight);
      center_data.color *= weight;
      center_data.coc *= weight;
      center_data.weight = weight;

      if (foreground && !resolve) {
        /* Reduce issue with closer foreground over distant foreground. */
        float ring_area = square(bordering_radius);
        dof_gather_amend_weight(center_data, ring_area);
      }

      /* Accumulate center as its own ring. */
      dof_gather_accumulate_sample_ring(
          center_data, 1, false, do_fast_gather, foreground, accum_data);
    }
  }

  int dof_gather_total_sample_count_with_density_change(const int ring_count,
                                                        const int ring_density,
                                                        int density_change)
  {
    int sample_count_per_density_change = dof_gather_total_sample_count(ring_count, ring_density) -
                                          dof_gather_total_sample_count(
                                              ring_count - gather_density_change_ring,
                                              ring_density);

    return dof_gather_total_sample_count(ring_count, ring_density) +
           sample_count_per_density_change * density_change;
  }

  void dof_gather_accumulate_resolve(int total_sample_count,
                                     DofGatherData accum_data,
                                     float4 &out_col,
                                     float &out_weight,
                                     float2 &out_occlusion)
  {
    float weight_inv = safe_rcp(accum_data.weight);
    out_col = accum_data.color * weight_inv;
    out_occlusion = float2(abs(accum_data.coc), accum_data.coc_sqr) * weight_inv;

    if (consts.is_foreground) {
      out_weight = 1.0f - accum_data.transparency;
    }
    else if (accum_data.weight > 0.0f) {
      out_weight = accum_data.layer_opacity / float(total_sample_count);
    }
    else {
      out_weight = 0.0f;
    }
    /* Gathering may not accumulate to 1.0 alpha because of float precision. */
    if (out_weight > 0.99f) {
      out_weight = 1.0f;
    }
    else if (out_weight < 0.01f) {
      out_weight = 0.0f;
    }
    /* Same thing for alpha channel. */
    if (out_col.a > 0.993f) {
      out_col.a = 1.0f;
    }
    else if (out_col.a < 0.003f) {
      out_col.a = 0.0f;
    }
  }

  float dof_load_gather_coc(sampler2D gather_input_coc_tx, float2 uv, float lod)
  {
    float coc = textureLod(gather_input_coc_tx, uv, lod).r;
    /* We gather at half-resolution. CoC must be divided by 2 to be compared against radii. */
    return coc * 0.5f;
  }

  /** \} */

  /* -------------------------------------------------------------------- */
  /** \name Common Gather accumulator.
   * \{ */

  /* Radii needs to be half-resolution CoC sizes. */
  bool dof_do_density_change(float base_radius, float min_intersectable_radius)
  {
    /* Reduce artifact for very large blur. */
    min_intersectable_radius *= 0.1f;

    bool need_new_density = (base_radius * consts.unit_ring_radius() > min_intersectable_radius);
    bool larger_than_min_density = (base_radius * consts.radius_downscale_factor() >
                                    float(consts.gather_ring_count()));

    return need_new_density && larger_than_min_density;
  }

  void dof_gather_init(float2 frag_coord,
                       float base_radius,
                       float2 noise,
                       float2 &center_co,
                       float &lod,
                       float &intersection_multiplier)
  {
    /* Jitter center half a ring to reduce undersampling. */
    float2 jitter_ofs = 0.499f * sample_disk(noise);
    if (consts.use_lut) {
      jitter_ofs *= dof_buf.bokeh_anisotropic_scale;
    }
    center_co = frag_coord + jitter_ofs * base_radius * consts.unit_sample_radius();

    /* TODO(fclem) Seems like the default lod selection is too big. Bias to avoid blocky moving out
     * of focus shapes. */
    constexpr float lod_bias = -2.0f;
    lod = max(floor(log2(base_radius * consts.unit_sample_radius()) + 0.5f) + lod_bias, 0.0f);

    if (no_gather_mipmaps) {
      lod = 0.0f;
    }
    /* (Slide 64). */
    intersection_multiplier = pow(0.5f, lod);
  }

  void dof_gather_accumulator(float2 frag_coord,
                              sampler2D color_tx,
                              sampler2D color_bilinear_tx,
                              sampler2D coc_tx,
                              float base_radius,
                              float min_intersectable_radius,
                              const bool do_fast_gather,
                              const bool do_density_change,
                              float4 &out_color,
                              float &out_weight,
                              float2 &out_occlusion)
  {
    float2 noise_offset = sampling.rng_2D_get(SAMPLING_LENS_U);
    float2 noise = no_gather_random ?
                       float2(0.0f, 0.0f) :
                       float2(random::interleaved_gradient(frag_coord, 0, noise_offset.x),
                              random::interleaved_gradient(frag_coord, 1, noise_offset.y));

    if (!do_fast_gather) {
      /* Jitter the radius to reduce noticeable density changes. */
      base_radius += noise.x * consts.unit_ring_radius() * base_radius;
    }
    else {
      /* Jittering the radius more than we need means we are going to feather the bokeh shape half
       * a ring. So we need to compensate for fast gather that does not check CoC intersection. */
      base_radius += (0.5f - noise.x) * 1.5f * consts.unit_ring_radius() * base_radius;
    }
    /* TODO(@fclem): another seed? For now Cranley-Patterson rotation with golden ratio. */
    noise.x = fract(noise.x * 6.1803398875f);

    float lod, isect_mul;
    float2 center_co;
    dof_gather_init(frag_coord + 0.5f, base_radius, noise, center_co, lod, isect_mul);

    bool first_ring = true;

    DofGatherData accum_data = {};

    int density_change = 0;
    for (int ring = consts.gather_ring_count(); ring > 0; ring--) {
      int sample_pair_count = gather_ring_density * ring;

      float step_rot = M_PI / float(sample_pair_count);
      float2x2 step_rot_mat = from_rotation(AngleRadian{step_rot});

      float angle_offset = noise.y * step_rot;
      float2 offset = float2(cos(angle_offset), sin(angle_offset));

      float ring_radius = float(ring) * consts.unit_sample_radius() * base_radius;

      /* Slide 38. */
      float bordering_radius = ring_radius + (0.5f + coc_radius_error) * base_radius *
                                                 consts.unit_sample_radius();
      DofGatherData ring_data = {};
      for (int sample_pair = 0; sample_pair < sample_pair_count; sample_pair++) {
        offset = step_rot_mat * offset;

        DofGatherData pair_data[2];
        for (int i = 0; i < 2; i++) {
          float2 offset_co = ((i == 0) ? offset : -offset);
          if (consts.use_lut) [[static_branch]] {
            /* Scaling to 0.25 for speed. Improves texture cache hit. */
            offset_co = texture(bokeh_lut_tx, offset_co * 0.25f + 0.5f).rg;
            offset_co *= (consts.is_foreground) ? -dof_buf.bokeh_anisotropic_scale :
                                                  dof_buf.bokeh_anisotropic_scale;
          }
          float2 sample_co = center_co + offset_co * ring_radius;
          float2 sample_uv = sample_co * dof_buf.gather_uv_fac;
          if (do_fast_gather) {
            pair_data[i].color = textureLod(color_bilinear_tx, sample_uv, lod);
          }
          else {
            pair_data[i].color = textureLod(color_tx, sample_uv, lod);
          }
          pair_data[i].coc = dof_load_gather_coc(coc_tx, sample_uv, lod);
          pair_data[i].dist = ring_radius;
        }

        dof_gather_accumulate_sample_pair(pair_data,
                                          bordering_radius,
                                          isect_mul,
                                          first_ring,
                                          do_fast_gather,
                                          consts.is_foreground,
                                          ring_data,
                                          accum_data);
      }

      if (consts.is_foreground) {
        /* Reduce issue with closer foreground over distant foreground. */
        /* TODO(fclem) this seems to not be completely correct as the issue remains. */
        float ring_area = (square(float(ring) + 0.5f + coc_radius_error) -
                           square(float(ring) - 0.5f + coc_radius_error)) *
                          square(base_radius * consts.unit_sample_radius());
        dof_gather_amend_weight(ring_data, ring_area);
      }

      dof_gather_accumulate_sample_ring(ring_data,
                                        sample_pair_count * 2,
                                        first_ring,
                                        do_fast_gather,
                                        consts.is_foreground,
                                        accum_data);

      first_ring = false;

      if (do_density_change && (ring == consts.change_density_at_ring()) &&
          (density_change < consts.gather_max_density_change()))
      {
        if (dof_do_density_change(base_radius, min_intersectable_radius)) {
          base_radius *= consts.radius_downscale_factor();
          ring += gather_density_change_ring;
          /* We need to account for the density change in the weights (slide 62).
           * For that multiply old kernel data by its area divided by the new kernel area. */
          const float outer_rings_weight = 1.0f / square(consts.radius_downscale_factor());
          /* Samples are already weighted per ring in foreground pass. */
          if (!consts.is_foreground) {
            dof_gather_amend_weight(accum_data, outer_rings_weight);
          }
          /* Re-init kernel position & sampling parameters. */
          dof_gather_init(frag_coord + 0.5f, base_radius, noise, center_co, lod, isect_mul);
          density_change++;
        }
      }
    }

    {
      /* Center sample. */
      float2 sample_uv = center_co * dof_buf.gather_uv_fac;
      DofGatherData center_data;
      if (do_fast_gather) {
        center_data.color = textureLod(color_bilinear_tx, sample_uv, lod);
      }
      else {
        center_data.color = textureLod(color_tx, sample_uv, lod);
      }
      center_data.coc = dof_load_gather_coc(coc_tx, sample_uv, lod);
      center_data.dist = 0.0f;

      /* Slide 38. */
      float bordering_radius = (0.5f + coc_radius_error) * base_radius *
                               consts.unit_sample_radius();

      dof_gather_accumulate_center_sample(center_data,
                                          bordering_radius,
                                          0,
                                          do_fast_gather,
                                          consts.is_foreground,
                                          false,
                                          accum_data);
    }

    int total_sample_count = dof_gather_total_sample_count_with_density_change(
        consts.gather_ring_count(), gather_ring_density, density_change);
    dof_gather_accumulate_resolve(
        total_sample_count, accum_data, out_color, out_weight, out_occlusion);

    if (debug_gather_perf && density_change > 0) {
      float fac = saturate(float(density_change) / float(10.0f));
      out_color.rgb = average(out_color.rgb) * neon_gradient(fac);
    }
    if (debug_gather_perf && do_fast_gather) {
      out_color.rgb = average(out_color.rgb) * float3(0.0f, 1.0f, 0.0f);
    }
    if (debug_scatter_perf) {
      out_color.rgb = average(out_color.rgb) * float3(0.0f, 1.0f, 0.0f);
    }

    /* Output premultiplied color so we can use bilinear sampler in resolve pass. */
    out_color *= out_weight;
  }

  /** \} */

  /* -------------------------------------------------------------------- */
  /** \name Slight focus accumulator.
   *
   * The full pixel neighborhood is gathered.
   * \{ */

  void dof_slight_focus_gather(float2 frag_coord,
                               sampler2DDepth depth_tx,
                               sampler2D color_tx,
                               sampler2D bkh_lut_tx, /* Renamed because of ugly macro job. */
                               float radius,
                               float4 &out_color,
                               float &out_weight,
                               float &out_center_coc)
  {
    float2 noise_offset = sampling.rng_2D_get(SAMPLING_LENS_U);
    float2 noise = no_gather_random ?
                       float2(0.0f) :
                       float2(random::interleaved_gradient(frag_coord, 3, noise_offset.x),
                              random::interleaved_gradient(frag_coord, 5, noise_offset.y));

    DofGatherData fg_accum = {};
    DofGatherData bg_accum = {};

    int i_radius = clamp(int(radius), 0, int(dof_layer_threshold));

    constexpr float sample_count_max = float(DOF_SLIGHT_FOCUS_SAMPLE_MAX);
    /* Scale by search area. */
    float sample_count = sample_count_max * saturate(square(radius) / square(dof_layer_threshold));

    bool first_ring = true;

    for (float s = 0.0f; s < sample_count; s++) {
      float2 rand2 = fract(random::hammersley_2d(s, sample_count) + noise);
      float2 offset = sample_disk(rand2) * radius;
      float ring_dist = length(offset);

      DofGatherData pair_data[2];
      for (int i = 0; i < 2; i++) {
        float2 sample_offset = ((i == 0) ? offset : -offset);
        /* OPTI: could precompute the factor. */
        float2 sample_uv = (frag_coord + sample_offset) / float2(textureSize(depth_tx, 0));
        float depth = reverse_z::read(textureLod(depth_tx, sample_uv, 0.0f).r);
        pair_data[i].coc = dof_coc_from_depth(views, dof_buf, sample_uv, depth);
        pair_data[i].color = colorspace::safe_color(textureLod(color_tx, sample_uv, 0.0f));
        pair_data[i].dist = ring_dist;
        if (consts.use_lut) {
          /* Contains sub-pixel distance to bokeh shape. */
          int2 lut_texel = int2(round(sample_offset)) + dof_max_slight_focus_radius;
          pair_data[i].dist = texelFetch(bkh_lut_tx, lut_texel, 0).r;
        }
        pair_data[i].coc = clamp(pair_data[i].coc, -dof_buf.coc_abs_max, dof_buf.coc_abs_max);
      }

      float bordering_radius = ring_dist + 0.5f;
      constexpr float isect_mul = 1.0f;
      DofGatherData bg_ring = {};
      dof_gather_accumulate_sample_pair(
          pair_data, bordering_radius, isect_mul, first_ring, false, false, bg_ring, bg_accum);
      /* Treat each sample as a ring. */
      dof_gather_accumulate_sample_ring(bg_ring, 2, first_ring, false, false, bg_accum);

      if (consts.use_lut) {
        /* Swap distances in order to flip bokeh shape for foreground. */
        float tmp = pair_data[0].dist;
        pair_data[0].dist = pair_data[1].dist;
        pair_data[1].dist = tmp;
      }
      DofGatherData fg_ring = {};
      dof_gather_accumulate_sample_pair(
          pair_data, bordering_radius, isect_mul, first_ring, false, true, fg_ring, fg_accum);
      /* Treat each sample as a ring. */
      dof_gather_accumulate_sample_ring(fg_ring, 2, first_ring, false, true, fg_accum);

      first_ring = false;
    }

    /* Center sample. */
    float2 sample_uv = frag_coord / float2(textureSize(depth_tx, 0));
    DofGatherData center_data;
    center_data.color = colorspace::safe_color(textureLod(color_tx, sample_uv, 0.0f));
    center_data.coc = dof_coc_from_depth(
        views, dof_buf, sample_uv, reverse_z::read(textureLod(depth_tx, sample_uv, 0.0f).r));
    center_data.coc = clamp(center_data.coc, -dof_buf.coc_abs_max, dof_buf.coc_abs_max);
    center_data.dist = 0.0f;

    out_center_coc = center_data.coc;

    /* Slide 38. */
    float bordering_radius = 0.5f;

    dof_gather_accumulate_center_sample(
        center_data, bordering_radius, i_radius, false, true, true, fg_accum);
    dof_gather_accumulate_center_sample(
        center_data, bordering_radius, i_radius, false, false, true, bg_accum);

    float4 bg_col, fg_col;
    float bg_weight, fg_weight;
    float2 unused_occlusion;

    int total_sample_count = int(sample_count) * 2 + 1;
    dof_gather_accumulate_resolve(
        total_sample_count, bg_accum, bg_col, bg_weight, unused_occlusion);
    dof_gather_accumulate_resolve(
        total_sample_count, fg_accum, fg_col, fg_weight, unused_occlusion);

    /* Fix weighting issues on perfectly focus to slight focus transitioning areas. */
    if (abs(center_data.coc) < 0.5f) {
      bg_col = center_data.color;
      bg_weight = 1.0f;
    }

    /* Alpha Over */
    float alpha = 1.0f - fg_weight;
    out_weight = bg_weight * alpha + fg_weight;
    out_color = bg_col * bg_weight * alpha + fg_col * fg_weight;
  }
};

}  // namespace eevee::dof

/** \} */
