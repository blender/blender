/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "BKE_attribute_math.hh"

#include "GPU_vertex_buffer.hh"

#include "attribute_convert.hh"

namespace blender::draw {

GPUVertFormat init_format_for_attribute(const bke::AttrType data_type, const StringRef vbo_name)
{
  GPUVertFormat format{};
  bke::attribute_math::to_static_type(data_type, [&]<typename T>() {
    using Converter = AttributeConverter<T>;
    if constexpr (!std::is_void_v<typename Converter::VBOType>) {
      GPU_vertformat_attr_add_legacy(&format,
                                     vbo_name,
                                     Converter::gpu_component_type,
                                     Converter::gpu_component_len,
                                     Converter::gpu_fetch_mode);
    }
  });
  return format;
}

}  // namespace blender::draw
