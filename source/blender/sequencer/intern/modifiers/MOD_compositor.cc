/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include "BLT_translation.hh"

#include "COM_domain.hh"
#include "COM_result.hh"
#include "COM_utilities.hh"

#include "DNA_node_types.h"
#include "DNA_sequence_types.h"

#include "BKE_anim_data.hh"
#include "BKE_animsys.hh"
#include "BKE_compositor.hh"
#include "BKE_compute_context_cache.hh"
#include "BKE_compute_contexts.hh"
#include "BKE_context.hh"
#include "BKE_idprop.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "DEG_depsgraph_query.hh"

#include "IMB_colormanagement.hh"

#include "NOD_composite.hh"
#include "NOD_compositor_nodes_caller_ui.hh"
#include "NOD_compositor_nodes_srna.hh"

#include "PRF_profile.hh"

#include "SEQ_modifier.hh"
#include "SEQ_select.hh"
#include "SEQ_sequencer.hh"
#include "SEQ_transform.hh"

#include "UI_interface.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "cache/compositor_cache.hh"
#include "compositor.hh"
#include "modifier.hh"
#include "render.hh"

namespace blender::seq {

void compositor_modifier_nodes_update_interface(Main &bmain,
                                                Scene &sequencer_scene,
                                                SequencerCompositorModifierData &cmd)
{
  if (!cmd.modifier.system_properties) {
    cmd.modifier.system_properties =
        bke::idprop::create_group("SequencerCompositorModifierProperties").release();
  }

  /* In case the node group is missing, do not update the properties to avoid the values reverting
   * to their default value if the node group later becomes available. */
  if (!cmd.node_group || ID_MISSING(cmd.node_group)) {
    return;
  }

  PointerRNA properties_ptr = RNA_pointer_create_discrete(
      &sequencer_scene.id, RNA_SequencerCompositorModifierProperties, &cmd);
  RNA_ensure_and_sync_system_properties(bmain, properties_ptr, *cmd.modifier.system_properties);

  DEG_id_tag_update(&sequencer_scene.id, ID_RECALC_SEQUENCER_STRIPS);
}

class CompositorModifierContext : public CompositorContext {
 private:
  const ModifierApplyContext &mod_context_;
  SequencerCompositorModifierData *modifier_data_;

  ImBuf *image_buffer_;
  compositor::Result mask_;
  ImBuf *mask_buffer_ = nullptr;
  int timeline_frame_;

  /* The compute context of the active viewer if one exists. */
  const ComputeContext *viewer_compute_context_;

  bool owns_mask_ = false;
  PointerRNA properties_ptr_;

 public:
  CompositorModifierContext(const ModifierApplyContext &mod_context,
                            compositor::StaticCacheManager &cache_manager,
                            bke::ComputeContextCache &compute_context_cache,
                            SequencerCompositorModifierData *modifier_data)
      : CompositorContext(
            cache_manager, compute_context_cache, mod_context.render_data, mod_context.strip),
        mod_context_(mod_context),
        modifier_data_(modifier_data),
        image_buffer_(mod_context.result.image),
        mask_(*this, compositor::ResultType::Color, compositor::ResultPrecision::Full),
        timeline_frame_(mod_context.timeline_frame),
        viewer_compute_context_(bke::compositor::compute_viewer_compute_context(
            *render_data_.scene, *modifier_data_->node_group, compute_context_cache))
  {
    PointerRNA ptr = RNA_pointer_create_discrete(
        &mod_context.render_data.scene->id, RNA_SequencerCompositorModifierData, modifier_data);
    properties_ptr_ = RNA_pointer_get(&ptr, "properties");
  }

  void free_resources()
  {
    IMB_freeImBuf(this->mask_buffer_);
    this->mask_buffer_ = nullptr;

    if (this->owns_mask_) {
      this->mask_.release();
      this->owns_mask_ = false;
    }
  }

  const ComputeContext *viewer_compute_context() const override
  {
    return viewer_compute_context_;
  }

  compositor::Domain get_compositing_domain() const override
  {
    return compositor::Domain(int2(image_buffer_->x, image_buffer_->y));
  }

  void write_viewer(compositor::Result &viewer_result) override
  {
    write_viewer_impl(viewer_result, *image_buffer_);
  }

  void evaluate()
  {
    using namespace compositor;
    const StripModifierData &smd = this->modifier_data_->modifier;
    const bool is_mask_used = smd.mask_input_type == STRIP_MASK_INPUT_STRIP ?
                                  smd.mask_strip != nullptr :
                                  smd.mask_id != nullptr;

    const bNodeTree &node_group = *DEG_get_evaluated<bNodeTree>(render_data_.depsgraph,
                                                                modifier_data_->node_group);
    const bke::DataBlockComputeContext &compute_context =
        this->compute_context_cache().for_data_block(nullptr, this->get_scene().id);
    NodeGroupOperation node_group_operation(*this, node_group, compute_context);
    set_output_refcount(node_group, node_group_operation);

    node_group.ensure_topology_cache();
    PointerRNA inputs_ptr = RNA_pointer_get(&properties_ptr_, "inputs");
    BLI_assert(inputs_ptr);

    /* Map the inputs to the operation. */
    Vector<std::unique_ptr<Result>> inputs;
    const Span<const bNodeTreeInterfaceSocket *> interface_inputs = node_group.interface_inputs();
    for (const bNodeTreeInterfaceSocket *input_socket : interface_inputs) {
      const bke::bNodeSocketType &typeinfo = input_socket->socket_typeinfo();
      const eNodeSocketDatatype socket_type = typeinfo.type;
      const bool valid_socket_type = node_group.typeinfo->valid_socket_type(node_group.typeinfo,
                                                                            &typeinfo);
      /* Fallback to ResultType::Float for invalid inputs. */
      const ResultType result_type = valid_socket_type ?
                                         compositor::get_node_interface_socket_result_type(
                                             *input_socket) :
                                         ResultType::Float;
      Result *input_result = new Result(this->create_result(result_type, ResultPrecision::Full));
      if (input_socket == interface_inputs[0]) {
        if (socket_type == SOCK_RGBA) {
          /* First socket is the image input. */
          create_result_from_input(*input_result, *image_buffer_);
        }
        else {
          input_result->allocate_invalid();
        }
      }
      else if (is_mask_used && input_socket == interface_inputs[1]) {
        if (socket_type == SOCK_RGBA) {
          /* Second socket is the mask input. */
          render_mask_input(this->mod_context_, this->timeline_frame_);
          if (this->mask_.is_allocated()) {
            input_result->set_type(this->mask_.type());
            input_result->set_precision(this->mask_.precision());
            input_result->share_data(this->mask_);
            input_result->set_transformation(this->mod_context_.transform_comp_result);
          }
          else {
            input_result->allocate_invalid();
          }
        }
        else {
          input_result->allocate_invalid();
        }
      }
      else if (valid_socket_type) {
        /* Remaining inputs read their value from the exposed RNA property. */
        set_input_result_from_rna(
            inputs_ptr, *input_socket, socket_type, compute_context, *input_result);
      }
      else {
        /* Unsupported sockets. */
        input_result->allocate_invalid();
      }

      node_group_operation.map_input_to_result(UString(input_socket->identifier), input_result);
      inputs.append(std::unique_ptr<Result>(input_result));
    }

    {
      PRF_scope_with_name("SeqCompositorEvaluate", ProfileCategory::Draw);
      node_group_operation.evaluate();
    }
    this->write_outputs(node_group, node_group_operation, *this->image_buffer_);
  }

  /* Render mask - similar to #modifier_render_mask_input except for the Mask ID
   * path we do a more efficient approach than rendering into a full ImBuf. */
  void render_mask_input(const ModifierApplyContext &context, int timeline_frame)
  {
    PRF_scope_with_name("SeqRenderMaskInput", ProfileCategory::Draw);
    const StripModifierData &smd = this->modifier_data_->modifier;
    if (smd.mask_input_type == STRIP_MASK_INPUT_STRIP && smd.mask_strip) {
      this->mask_buffer_ = seq_render_strip(&context.render_data,
                                            &context.render_state,
                                            smd.mask_strip,
                                            timeline_frame)
                               .image;
      if (this->mask_buffer_ != nullptr) {
        this->create_result_from_input(this->mask_, *this->mask_buffer_);
        this->owns_mask_ = true;
      }
    }
    else if (smd.mask_input_type == STRIP_MASK_INPUT_ID && smd.mask_id) {
      int frame_index = 0;
      if (smd.mask_time == STRIP_MASK_TIME_RELATIVE) {
        frame_index = smd.mask_id->sfra + timeline_frame - context.strip.start;
      }
      else if (smd.mask_time == STRIP_MASK_TIME_ABSOLUTE) {
        frame_index = timeline_frame;
      }

      /* Mask is a grayscale value, similar to alpha, so conceptually it is already a
       * "linear" quantity. However, masks used to be turned into grayscale images and
       * interpreted as being in "sequencer working space" (default: sRGB), so keep at least
       * that behavior working as before -- if sequencer space is sRGB, convert value to
       * linear for the compositor. */
      const bool seq_space_is_srgb = IMB_colormanagement_space_name_is_srgb(
          context.render_data.scene->sequencer_colorspace_settings.name);

      const int width = context.render_data.rectx;
      const int height = context.render_data.recty;
      this->mask_.set_type(compositor::ResultType::Float);
      this->mask_.share_data(
          this->cache_manager().cached_masks.get(*this,
                                                 smd.mask_id,
                                                 compositor::Domain(int2(width, height)),
                                                 1.0f,
                                                 true,
                                                 frame_index,
                                                 1,
                                                 0.0f,
                                                 seq_space_is_srgb));
      this->owns_mask_ = false;
    }
  }
};

static void compositor_modifier_init_data(StripModifierData *strip_modifier_data)
{
  SequencerCompositorModifierData *modifier_data =
      reinterpret_cast<SequencerCompositorModifierData *>(strip_modifier_data);
  modifier_data->node_group = nullptr;
}

static void compositor_modifier_apply(ModifierApplyContext &context,
                                      StripModifierData *strip_modifier_data)
{
  PRF_scope_with_name("SeqModCompositor", ProfileCategory::Draw);
  SequencerCompositorModifierData *modifier_data =
      reinterpret_cast<SequencerCompositorModifierData *>(strip_modifier_data);
  if (!modifier_data->node_group) {
    return;
  }

  CompositorCache &com_cache = context.render_data.scene->ed->runtime->ensure_compositor_cache();
  bke::ComputeContextCache compute_context_cache;
  CompositorModifierContext com_mod_context(
      context, com_cache.get_cache_manager(), compute_context_cache, modifier_data);

  GpuContextState gpu_state = GpuContextState::Unsupported;
  if (com_mod_context.use_gpu()) {
    gpu_state = render_begin_gpu(context.render_data);
    com_mod_context.set_gpu_supported(gpu_state != GpuContextState::Unsupported);
  }

  com_cache.recreate_if_needed(
      com_mod_context.use_gpu(), com_mod_context.get_precision(), context.render_data.gpu_context);
  com_mod_context.evaluate();
  com_mod_context.cache_manager().reset();
  com_mod_context.free_resources();
  render_end_gpu(context.render_data, gpu_state);

  context.result.translation += com_mod_context.get_result_translation();
}

static PointerRNA *modifier_panel_get_property_pointers(Panel *panel)
{
  PointerRNA *ptr = ui::panel_custom_data_get(panel);
  BLI_assert(*ptr);
  BLI_assert(RNA_struct_is_a(ptr->type, RNA_StripModifier));
  ui::panel_context_pointer_set(panel, "modifier", ptr);
  return ptr;
}

static void compositor_modifier_panel_draw(const bContext *C, Panel *panel)
{
  ui::Layout &layout = *panel->layout;
  PointerRNA *modifier_ptr = modifier_panel_get_property_pointers(panel);
  nodes::draw_compositor_nodes_modifier_ui(*C, modifier_ptr, layout);
}

static void compositor_modifier_register(ARegionType *region_type)
{
  modifier_panel_register(
      region_type, eSeqModifierType_Compositor, compositor_modifier_panel_draw);
}

StripModifierTypeInfo seqModifierType_Compositor = {
    /*idname*/ "Compositor",
    /*name*/ CTX_N_(BLT_I18NCONTEXT_ID_SEQUENCE, "Compositor"),
    /*struct_name*/ "SequencerCompositorModifierData",
    /*struct_size*/ sizeof(SequencerCompositorModifierData),
    /*init_data*/ compositor_modifier_init_data,
    /*free_data*/ nullptr,
    /*copy_data*/ nullptr,
    /*apply*/ compositor_modifier_apply,
    /*panel_register*/ compositor_modifier_register,
    /*blend_write*/ nullptr,
    /*blend_read*/ nullptr,
};

};  // namespace blender::seq
