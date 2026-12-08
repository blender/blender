/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_bounds.hh"
#include "BLI_implicit_sharing_ptr.hh"
#include "BLI_listbase.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string_ref.hh"
#include "BLI_utildefines.hh"

#include "DNA_layer_types.h"
#include "DNA_node_types.h"
#include "DNA_scene_types.h"
#include "DNA_vec_types.h"
#include "DNA_view3d_types.h"

#include "BKE_camera.h"
#include "BKE_compositor.hh"
#include "BKE_compute_context_cache.hh"
#include "BKE_node.hh"
#include "BKE_view3d_runtime.hh"

#include "DEG_depsgraph_query.hh"

#include "ED_view3d.hh"

#include "DRW_gpu_wrapper.hh"
#include "DRW_render.hh"

#include "COM_context.hh"
#include "COM_domain.hh"
#include "COM_node_group_operation.hh"
#include "COM_realize_on_domain_operation.hh"
#include "COM_result.hh"
#include "COM_scene_compositor_effects_operation.hh"
#include "COM_utilities.hh"
#include "COM_utilities_gpu.hh"

#include "NOD_eval_log.hh"

#include "GPU_context.hh"
#include "GPU_state.hh"
#include "GPU_texture.hh"

#include "draw_view_data.hh"

#include "compositor_engine.h" /* Own include. */

namespace blender::draw::compositor_engine {

class Context : public compositor::Context {
 private:
  const Main *main_;
  const Scene *scene_;
  /* The compute context of the active viewer if one exists. */
  const ComputeContext *active_compute_context_;

 public:
  Context(compositor::StaticCacheManager &cache_manager,
          bke::ComputeContextCache &compute_context_cache,
          const Main *main,
          const Scene *scene)
      : compositor::Context(cache_manager, compute_context_cache),
        main_(main),
        scene_(scene),
        active_compute_context_(
            bke::compositor::compute_viewer_compute_context(*scene, compute_context_cache))
  {
  }

  const Main &get_main() const override
  {
    return *main_;
  }

  const Scene &get_scene() const override
  {
    return *scene_;
  }

  bool use_gpu() const override
  {
    return true;
  }

  bool is_viewport() const override
  {
    return true;
  }

  nodes::eval_log::NodesEvalLog *nodes_evaluation_log() const override
  {
    /* Logging not supported during rendering. */
    if (DRW_context_get()->is_viewport_image_render()) {
      return nullptr;
    }
    return DRW_context_get()->rv3d->runtime->nodes_evaluation_log.get();
  }

  compositor::SideEffectOutputTypes needed_side_effect_output_types() const override
  {
    return compositor::SideEffectOutputTypes::ViewerNode;
  }

  const ComputeContext *viewer_compute_context() const override
  {
    return active_compute_context_;
  }

  /* In case the viewport has no camera region or is an image render, the domain covers the entire
   * viewport. But in case the camera region is not entirely visible in the viewport, the data size
   * of the domain will only cover the intersection of the viewport and the camera regions, while
   * the display size will cover the virtual extension of the camera region. */
  compositor::Domain get_compositing_domain() const override
  {
    const DRWContext *draw_ctx = DRW_context_get();

    /* A viewport render, the domain is the entire viewport, but we adapt the pixel size to the
     * render size. */
    if (draw_ctx->is_viewport_image_render()) {
      compositor::Domain domain = compositor::Domain(int2(draw_ctx->viewport_size_get()));
      if (flag_is_set(this->get_render_data().compositor_proxy_flags,
                      CompositorProxyFlags::AdaptToRenderScale))
      {
        domain.pixel_size = float2(this->get_render_data().size / 100.0f);
      }
      return domain;
    }

    /* No camera region, the domain is the entire viewport. */
    if (draw_ctx->rv3d->persp != RV3D_CAMOB) {
      return compositor::Domain(int2(draw_ctx->viewport_size_get()));
    }

    const rctf camera_border = BKE_camera_view_border(draw_ctx->scene,
                                                      draw_ctx->depsgraph,
                                                      draw_ctx->v3d,
                                                      draw_ctx->rv3d,
                                                      draw_ctx->region->winx,
                                                      draw_ctx->region->winy,
                                                      false,
                                                      false,
                                                      true);
    const Bounds<int2> camera_region = Bounds<int2>(
        int2(int(camera_border.xmin), int(camera_border.ymin)),
        int2(int(camera_border.xmax), int(camera_border.ymax)));

    const Bounds<int2> render_region = Bounds<int2>(int2(0), int2(draw_ctx->viewport_size_get()));
    const Bounds<int2> border_region = bounds::intersect(render_region, camera_region).value();

    compositor::Domain domain = compositor::Domain(camera_region.size());
    domain.data_size = border_region.size();
    domain.data_offset = border_region.min - camera_region.min;

    if (flag_is_set(this->get_render_data().compositor_proxy_flags,
                    CompositorProxyFlags::AdaptToRenderScale))
    {
      const int2 full_render_size = int2(this->get_render_data().xsch,
                                         this->get_render_data().ysch);
      domain.pixel_size = float2(domain.display_size) / float2(full_render_size);
    }

    return domain;
  }

  /* Get the bounds of the camera region in pixels relative to the viewport. In case the viewport
   * has no camera region or is an image render, return the bounds of the entire viewport. */
  Bounds<int2> get_camera_region() const
  {
    const DRWContext *draw_ctx = DRW_context_get();
    const int2 viewport_size = int2(draw_ctx->viewport_size_get());
    const Bounds<int2> render_region = Bounds<int2>(int2(0), viewport_size);

    /* No camera region or is a viewport render, the domain is the entire viewport. */
    if (draw_ctx->rv3d->persp != RV3D_CAMOB || draw_ctx->is_viewport_image_render()) {
      return render_region;
    }

    const rctf camera_border = BKE_camera_view_border(draw_ctx->scene,
                                                      draw_ctx->depsgraph,
                                                      draw_ctx->v3d,
                                                      draw_ctx->rv3d,
                                                      draw_ctx->region->winx,
                                                      draw_ctx->region->winy,
                                                      false,
                                                      false,
                                                      true);
    const Bounds<int2> camera_region = Bounds<int2>(
        int2(int(camera_border.xmin), int(camera_border.ymin)),
        int2(int(camera_border.xmax), int(camera_border.ymax)));

    return bounds::intersect(render_region, camera_region).value_or(Bounds<int2>(int2(0)));
  }

  void write_output(const compositor::Result &result)
  {
    gpu::Texture *output = DRW_context_get()->viewport_texture_list_get()->color;
    if (result.is_single_value()) {
      GPU_texture_clear(output, GPU_DATA_FLOAT, result.get_single_value<compositor::Color>());
      return;
    }

    gpu::Shader *shader = this->get_shader("compositor_write_output",
                                           compositor::ResultPrecision::Half);
    GPU_shader_bind(shader);

    const Bounds<int2> bounds = this->get_camera_region();
    GPU_shader_uniform_2iv(shader, "lower_bound", bounds.min);
    GPU_shader_uniform_2iv(shader, "upper_bound", bounds.max);

    result.bind_as_texture(shader, "input_tx");

    const int image_unit = GPU_shader_get_sampler_binding(shader, "output_img");
    GPU_texture_image_bind(output, image_unit);

    compositor::compute_dispatch_threads_at_least(shader, result.domain().data_size);

    result.unbind_as_texture();
    GPU_texture_image_unbind(output);
    GPU_shader_unbind();
  }

  void write_viewer(compositor::Result &result) override
  {
    using namespace compositor;

    /* Realize the result on the compositing domain if needed. */
    const Domain compositing_domain = this->get_compositing_domain();
    const InputDescriptor input_descriptor = {ResultType::Color,
                                              InputRealizationMode::OperationDomain};
    SimpleOperation *realization_operation = RealizeOnDomainOperation::construct_if_needed(
        *this, result, input_descriptor, compositing_domain);

    if (!realization_operation) {
      this->write_output(result);
      return;
    }

    Result realize_input = this->create_result(result.type(), result.precision());
    realize_input.share_data(result);
    realization_operation->map_input_to_result(&realize_input);
    realization_operation->evaluate();

    Result &realized_result = realization_operation->get_result();
    this->write_output(realized_result);
    realized_result.release();
    delete realization_operation;
  }

  compositor::Result get_invalid_pass()
  {
    compositor::Result invalid_pass = this->create_result(compositor::ResultType::Color);
    invalid_pass.allocate_invalid();
    return invalid_pass;
  }

  /* Get the pass that corresponds to the given pass name. If no pass with the given name exists,
   * returns an unallocated result instead. */
  compositor::Result get_pass_result(const char *pass_name)
  {
    /* Return the pass that was written by the engine if such pass was found. */
    if (DRW_viewport_pass_texture_exists(pass_name)) {
      gpu::Texture *pass_texture = DRW_viewport_pass_texture_get(pass_name).gpu_texture();
      compositor::Result pass = compositor::Result(*this, GPU_texture_format(pass_texture));
      const auto *texture_reference = new ImplicitSharedValue<compositor::GPUTextureReference>(
          pass_texture);
      pass.share_data(pass_texture, ImplicitSharingPtr<>(texture_reference));
      return pass;
    }

    /* The combined pass is a special case where we return the viewport color texture if the engine
     * didn't provide a combined pass. */
    if (STREQ(pass_name, RE_PASSNAME_COMBINED)) {
      gpu::Texture *combined_texture = DRW_context_get()->viewport_texture_list_get()->color;
      compositor::Result pass = compositor::Result(*this, GPU_texture_format(combined_texture));
      const auto *texture_reference = new ImplicitSharedValue<compositor::GPUTextureReference>(
          combined_texture);
      pass.share_data(combined_texture, ImplicitSharingPtr<>(texture_reference));
      return pass;
    }

    return this->create_result(compositor::ResultType::Color);
  }

  compositor::Result crop_pass(const compositor::Result &pass)
  {
    const char *shader_name = pass.type() == compositor::ResultType::Float ?
                                  "compositor_image_crop_float" :
                                  "compositor_image_crop_float4";
    gpu::Shader *shader = this->get_shader(shader_name, pass.precision());
    GPU_shader_bind(shader);

    /* The compositing space is limited to a subset of the pass texture, so only read that
     * compositing region into an appropriately sized result. */
    const int2 lower_bound = this->get_camera_region().min;
    GPU_shader_uniform_2iv(shader, "lower_bound", lower_bound);

    pass.bind_as_texture(shader, "input_tx");

    compositor::Result cropped_pass = this->create_result(pass.type(), pass.precision());
    cropped_pass.allocate_texture(this->get_compositing_domain());
    cropped_pass.bind_as_image(shader, "output_img");

    compositor::compute_dispatch_threads_at_least(shader, cropped_pass.domain().data_size);

    GPU_shader_unbind();
    pass.unbind_as_texture();
    cropped_pass.unbind_as_image();

    return cropped_pass;
  }

  compositor::Result get_pass(const Scene *scene, int view_layer_index, const char *name) override
  {
    /* Blender aliases the Image pass name to be the Combined pass, so we return the combined pass
     * in that case. */
    const char *pass_name = StringRef(name) == "Image" ? "Combined" : name;

    const Scene *original_scene = DEG_get_original(scene_);
    if (DEG_get_original(scene) != original_scene) {
      return this->get_invalid_pass();
    }

    ViewLayer *view_layer = static_cast<ViewLayer *>(
        BLI_findlink(&original_scene->view_layers, view_layer_index));
    if (!view_layer || StringRef(view_layer->name) != DRW_context_get()->view_layer->name) {
      return this->get_invalid_pass();
    }

    compositor::Result pass = this->get_pass_result(pass_name);
    if (!pass.is_allocated()) {
      return this->get_invalid_pass();
    }

    /* The pass data window matches the compositing domain data window, so update its display
     * window and return it as is. */
    const compositor::Domain compositing_domain = this->get_compositing_domain();
    if (this->get_camera_region().min == int2(0) &&
        compositing_domain.data_size == pass.domain().data_size)
    {
      pass.domain() = compositing_domain;
      return pass;
    }

    return this->crop_pass(pass);
  }

  StringRef get_view_name() const override
  {
    const SceneRenderView *view = static_cast<SceneRenderView *>(
        BLI_findlink(&get_render_data().views, DRW_context_get()->v3d->multiview_eye));
    return view->name;
  }

  compositor::ResultPrecision get_precision() const override
  {
    switch (get_scene().r.compositor_precision) {
      case SCE_COMPOSITOR_PRECISION_AUTO:
        return compositor::ResultPrecision::Half;
      case SCE_COMPOSITOR_PRECISION_FULL:
        return compositor::ResultPrecision::Full;
    }

    BLI_assert_unreachable();
    return compositor::ResultPrecision::Half;
  }

  void evaluate()
  {
    compositor::SceneCompositorEffectsOperation operation =
        compositor::SceneCompositorEffectsOperation(*this);

    /* Use original scene since it contains view layers that get_pass() relies on.*/
    const Scene *original_scene = DEG_get_original(scene_);
    const int active_view_layer_index = BLI_findstringindex(&original_scene->view_layers,
                                                            DRW_context_get()->view_layer->name,
                                                            offsetof(ViewLayer, name));
    compositor::Result combined_pass = this->get_pass(
        scene_, active_view_layer_index, RE_PASSNAME_COMBINED);
    operation.map_input_to_result(&combined_pass);
    operation.evaluate();

    if (!operation.has_output()) {
      operation.free_results();
      return;
    }

    /* If the no viewer output exist, write the output as a viewer. */
    compositor::Result &output_result = operation.get_result();
    if (!this->viewer_compute_context()) {
      this->write_viewer(output_result);
    }

    output_result.release();
  }
};

class Instance : public DrawEngine {
 private:
  compositor::StaticCacheManager cache_manager_;

 public:
  StringRefNull name_get() final
  {
    return "Compositor";
  }

  void init() final {};
  void begin_sync() final {};
  void object_sync(draw::ObjectRef & /*ob_ref*/, draw::Manager & /*manager*/) final {};
  void end_sync() final {};

  void draw(Manager & /*manager*/) final
  {
    /* Reset log before evaluation, but not for rendering since we do not log in those cases. */
    if (!DRW_context_get()->is_viewport_image_render()) {
      DRW_context_get()->rv3d->runtime->nodes_evaluation_log =
          std::make_unique<nodes::eval_log::NodesEvalLog>();
    }

    bke::ComputeContextCache compute_context_cache;
    Context context(cache_manager_,
                    compute_context_cache,
                    DEG_get_bmain(DRW_context_get()->depsgraph),
                    DRW_context_get()->scene);
    if (context.get_camera_region().is_empty()) {
      return;
    }

    DRW_submission_start();

#if defined(__APPLE__)
    if (GPU_backend_get_type() == GPU_BACKEND_METAL) {
      /* NOTE(Metal): Isolate Compositor compute work in individual command buffer to improve
       * workload scheduling. When expensive compositor nodes are in the graph, these can stall out
       * the GPU for extended periods of time and sub-optimally schedule work for execution. */
      GPU_flush();
    }
#endif

    context.evaluate();
    context.cache_manager().reset();

#if defined(__APPLE__)
    /* NOTE(Metal): Following previous flush to break command stream, with compositor command
     * buffers potentially being heavy, we avoid issuing subsequent commands until compositor work
     * has completed. If subsequent work is prematurely queued up, the subsequent command buffers
     * will be blocked behind compositor work and may trigger a command buffer time-out error. As a
     * result, we should wait for compositor work to complete.
     *
     * This is not an efficient approach for peak performance, but a catch-all to prevent command
     * buffer failure, until the offending cases can be resolved. */
    if (GPU_backend_get_type() == GPU_BACKEND_METAL) {
      GPU_finish();
    }
#endif
    DRW_submission_end();
  }
};

DrawEngine *Engine::create_instance()
{
  return new Instance();
}

}  // namespace blender::draw::compositor_engine
