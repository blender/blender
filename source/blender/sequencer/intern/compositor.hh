/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#pragma once

#include "BKE_compute_context_cache_fwd.hh"

#include "COM_context.hh"
#include "COM_node_group_operation.hh"
#include "SEQ_render.hh"

struct PointerRNA;
struct bNodeTreeInterfaceSocket;
enum eNodeSocketDatatype : short;

namespace blender::seq {

/**
 * Allocate result as a single value, and fill it from the RNA property of the given input.
 */
void set_input_result_from_rna(PointerRNA &inputs_ptr,
                               const bNodeTreeInterfaceSocket &socket,
                               eNodeSocketDatatype socket_type,
                               const ComputeContext &compute_context,
                               compositor::Result &result);

class CompositorContext : public compositor::Context {
 protected:
  const RenderData &render_data_;
  const Strip *strip_ = nullptr;
  float2 result_translation_ = float2(0, 0);

  /* True if GPU compute is supported and can be used, if false, we fallback to CPU. */
  bool gpu_supported_ = true;

 public:
  CompositorContext(compositor::StaticCacheManager &cache_manager,
                    bke::ComputeContextCache &compute_context_cache,
                    const RenderData &render_data,
                    const Strip &strip)
      : compositor::Context(cache_manager, compute_context_cache),
        render_data_(render_data),
        strip_(&strip)
  {
  }
  const Main &get_main() const override
  {
    return *render_data_.bmain;
  }
  const Scene &get_scene() const override
  {
    return *render_data_.scene;
  }
  const Strip *get_strip() const override
  {
    return strip_;
  }

  void set_gpu_supported(const bool supported)
  {
    gpu_supported_ = supported;
  }

  bool use_gpu() const override
  {
    return gpu_supported_ &&
           this->render_data_.scene->r.compositor_device == SCE_COMPOSITOR_DEVICE_GPU;
  }

  compositor::SideEffectOutputTypes needed_side_effect_output_types() const override
  {
    if (!render_data_.render) {
      return compositor::SideEffectOutputTypes::ViewerNode;
    }
    return compositor::SideEffectOutputTypes::None;
  }

  StringRef get_view_name() const override;

  compositor::ResultPrecision get_precision() const override;

  float2 get_result_translation() const
  {
    return result_translation_;
  }

 protected:
  void create_result_from_input(compositor::Result &result, ImBuf &input);
  void write_viewer_impl(const compositor::Result &result, ImBuf &image);
  void write_output(const compositor::Result &result, ImBuf &image);
  void write_outputs(const bNodeTree &node_group,
                     compositor::NodeGroupOperation &node_group_operation,
                     ImBuf &output_image);
  void set_output_refcount(const bNodeTree &node_group,
                           compositor::NodeGroupOperation &node_group_operation);
};

}  // namespace blender::seq
