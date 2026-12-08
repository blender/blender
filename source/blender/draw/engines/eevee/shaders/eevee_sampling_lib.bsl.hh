/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw_engine
 *
 * Sampling data accessor.
 * To be used with noise functions and sample mapping functions in `gpu_shader_sampling.bsl.hh`.
 */

#pragma once

#include "eevee_sampling_shared.hh"

/* -------------------------------------------------------------------- */
/** \name Sampling data.
 *
 * Return a random values from Low Discrepancy Sequence in [0..1) range.
 * This value is uniform (constant) for the whole scene sample.
 * You might want to couple it with a noise function.
 * \{ */

namespace eevee {

struct Sampling {
  [[storage(SAMPLING_BUF_SLOT, read)]] const SamplingData &sampling_buf;

  float rng_1D_get(const eSamplingDimension dim) const
  {
    return sampling_buf.dimensions[dim];
  }

  float2 rng_2D_get(const eSamplingDimension dim) const
  {
    return float2(sampling_buf.dimensions[dim], sampling_buf.dimensions[dim + 1u]);
  }

  float3 rng_3D_get(const eSamplingDimension dim) const
  {
    return float3(sampling_buf.dimensions[dim],
                  sampling_buf.dimensions[dim + 1u],
                  sampling_buf.dimensions[dim + 2u]);
  }
};

}  // namespace eevee

/** \} */
