/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::box_mask {

/* Matches CMPNodeMaskType. */
enum MaskType : uchar {
  MASK_TYPE_ADD = 0,
  MASK_TYPE_SUBTRACT = 1,
  MASK_TYPE_MULTIPLY = 2,
  MASK_TYPE_NOT = 3,
};

struct Resources {
  [[compilation_constant]] const MaskType mask_type;
  [[push_constant]] const int2 display_size;
  [[push_constant]] const int2 data_offset;
  [[push_constant]] const float2 location;
  [[push_constant]] const float2 size;
  [[push_constant]] const float cos_angle;
  [[push_constant]] const float sin_angle;
  [[sampler(0)]] const sampler2D base_mask_tx;
  [[sampler(1)]] const sampler2D mask_value_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_mask_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float2 uv = float2(texel + srt.data_offset) / float2(srt.display_size - int2(1));
  uv -= srt.location;
  uv.y *= float(srt.display_size.y) / float(srt.display_size.x);
  uv = float2x2(srt.cos_angle, -srt.sin_angle, srt.sin_angle, srt.cos_angle) * uv;
  bool is_inside = all(lessThan(abs(uv), srt.size));

  float base_mask_value = texture_load(srt.base_mask_tx, texel).x;
  float value = texture_load(srt.mask_value_tx, texel).x;

  float output_mask_value = 0.0f;
  if (srt.mask_type == MASK_TYPE_ADD) [[static_branch]] {
    output_mask_value = is_inside ? max(base_mask_value, value) : base_mask_value;
  }
  else if (srt.mask_type == MASK_TYPE_SUBTRACT) [[static_branch]] {
    output_mask_value = is_inside ? clamp(base_mask_value - value, 0.0f, 1.0f) : base_mask_value;
  }
  else if (srt.mask_type == MASK_TYPE_MULTIPLY) [[static_branch]] {
    output_mask_value = is_inside ? base_mask_value * value : 0.0f;
  }
  else if (srt.mask_type == MASK_TYPE_NOT) [[static_branch]] {
    output_mask_value = is_inside ? (base_mask_value > 0.0f ? 0.0f : value) : base_mask_value;
  }

  imageStore(srt.output_mask_img, texel, float4(output_mask_value));
}

}  // namespace compositor::box_mask

PipelineCompute compositor_box_mask_add(compositor::box_mask::compute_main,
                                        compositor::box_mask::Resources{
                                            .mask_type = compositor::box_mask::MASK_TYPE_ADD,
                                        });
PipelineCompute compositor_box_mask_subtract(
    compositor::box_mask::compute_main,
    compositor::box_mask::Resources{
        .mask_type = compositor::box_mask::MASK_TYPE_SUBTRACT,
    });
PipelineCompute compositor_box_mask_multiply(
    compositor::box_mask::compute_main,
    compositor::box_mask::Resources{
        .mask_type = compositor::box_mask::MASK_TYPE_MULTIPLY,
    });
PipelineCompute compositor_box_mask_not(compositor::box_mask::compute_main,
                                        compositor::box_mask::Resources{
                                            .mask_type = compositor::box_mask::MASK_TYPE_NOT,
                                        });
