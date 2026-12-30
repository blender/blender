/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "GPU_shader.hh"

#include "COM_context.hh"
#include "COM_result.hh"
#include "COM_utilities.hh"

#include "COM_algorithm_pad.hh"

namespace blender::compositor {

static const char *get_shader_name(const ResultType type, const PaddingMethod padding_method)
{
  switch (padding_method) {
    case PaddingMethod::Zero:
      switch (type) {
        case ResultType::Color:
        case ResultType::Float4:
          return "compositor_pad_zero_float4";
        case ResultType::Float:
          return "compositor_pad_zero_float";
        default:
          break;
      }
      break;
    case PaddingMethod::Extend:
      switch (type) {
        case ResultType::Float2:
          return "compositor_pad_extend_float2";
        case ResultType::Float:
          return "compositor_pad_extend_float";
        default:
          break;
      }
      break;
  }

  BLI_assert_unreachable();
  return "";
}

static const char *get_output_image_name(const ResultType type)
{
  switch (type) {
    case ResultType::Float:
      return "output_float_img";
    case ResultType::Float2:
      return "output_float2_img";
    case ResultType::Color:
    case ResultType::Float4:
      return "output_float4_img";
    default:
      break;
  }

  BLI_assert_unreachable();
  return "";
}

static void pad_gpu(Context &context,
                    const Result &input,
                    Result &output,
                    const int2 size,
                    const PaddingMethod padding_method)
{
  gpu::Shader *shader = context.get_shader(get_shader_name(input.type(), padding_method));
  GPU_shader_bind(shader);

  GPU_shader_uniform_2iv(shader, "size", size);

  input.bind_as_texture(shader, "input_tx");
  output.bind_as_image(shader, get_output_image_name(input.type()));

  compute_dispatch_threads_at_least(shader, output.domain().data_size);

  GPU_shader_unbind();
  input.unbind_as_texture();
  output.unbind_as_image();
}

static void pad_cpu(const Result &input,
                    Result &output,
                    const int2 size,
                    const PaddingMethod padding_method)
{
  const int2 output_size = output.domain().data_size;
  switch (padding_method) {
    case PaddingMethod::Zero:
      switch (input.type()) {
        case ResultType::Color:
          parallel_for(output_size, [&](const int2 texel) {
            output.store_pixel(texel, input.load_pixel_zero<Color>(texel - size));
          });
          break;
        case ResultType::Float4:
          parallel_for(output_size, [&](const int2 texel) {
            output.store_pixel(texel, input.load_pixel_zero<float4>(texel - size));
          });
          break;
        case ResultType::Float:
          parallel_for(output_size, [&](const int2 texel) {
            output.store_pixel(texel, input.load_pixel_zero<float>(texel - size));
          });
          break;
        default:
          BLI_assert_unreachable();
      }
      break;
    case PaddingMethod::Extend:
      switch (input.type()) {
        case ResultType::Float:
          parallel_for(output_size, [&](const int2 texel) {
            output.store_pixel(texel, input.load_pixel_extended<float>(texel - size));
          });
          break;
        case ResultType::Float2:
          parallel_for(output_size, [&](const int2 texel) {
            output.store_pixel(texel, input.load_pixel_extended<float2>(texel - size));
          });
          break;
        default:
          BLI_assert_unreachable();
      }
      break;
  }
}

void pad(Context &context,
         const Result &input,
         Result &output,
         const int2 size,
         const PaddingMethod padding_method)
{
  if (input.is_single_value()) {
    output.share_data(input);
    return;
  }

  Domain extended_domain = input.domain();
  extended_domain.data_size += size * 2;
  extended_domain.display_size += size * 2;
  output.allocate_texture(extended_domain);

  if (context.use_gpu()) {
    pad_gpu(context, input, output, size, padding_method);
  }
  else {
    pad_cpu(input, output, size, padding_method);
  }
}

}  // namespace blender::compositor
