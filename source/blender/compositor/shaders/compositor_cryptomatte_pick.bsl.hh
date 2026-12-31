/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Blender provides a Cryptomatte picker operator (UI_OT_eyedropper_color) that can pick a
 * Cryptomatte entity from an image. That image is a specially encoded image that the picker
 * operator can understand. In particular, its red channel is the identifier of the entity in the
 * first rank, while the green and blue channels are arbitrary [0, 1] compressed versions of the
 * identifier to make the image more humane-viewable, but they are actually ignored by the picker
 * operator, as can be seen in functions like eyedropper_color_sample_text_update, where only the
 * red channel is considered.
 *
 * This shader just computes this special image given the first Cryptomatte layer. The output needs
 * to be in full precision since the identifier is a 32-bit float.
 *
 * This is the same concept as the "keyable" image described in section "Matte Extraction:
 * Implementation Details" in the original Cryptomatte publication:
 *
 *   Friedman, Jonah, and Andrew C. Jones. "Fully automatic id mattes with support for motion blur
 *   and transparency." ACM SIGGRAPH 2015 Posters. 2015. 1-1.
 *
 * Except we put the identifier in the red channel by convention instead of the suggested blue
 * channel. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::cryptomatte_pick {

struct Resources {
  [[sampler(0)]] const sampler2D first_layer_tx;
  [[image(0, write, SFLOAT_32_32_32_32)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Each layer stores two ranks, each rank contains a pair, the identifier and the coverage of
   * the entity identified by the identifier. */
  float2 first_rank = texture_load(srt.first_layer_tx, texel).xy;
  float id_of_first_rank = first_rank.x;

  /* There is no logic to this, we just compute arbitrary compressed versions of the identifier in
   * the [0, 1] range to make the image more human-viewable. */
  uint hash_value = floatBitsToUint(id_of_first_rank);
  float green = float(hash_value << 8) / float(0xFFFFFFFFu);
  float blue = float(hash_value << 16) / float(0xFFFFFFFFu);

  imageStore(srt.output_img, texel, float4(id_of_first_rank, green, blue, 1.0f));
}

}  // namespace compositor::cryptomatte_pick

PipelineCompute compositor_cryptomatte_pick(compositor::cryptomatte_pick::compute_main);
