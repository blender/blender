/* SPDX-FileCopyrightText: 2011 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_base.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string_utf8.hh"

#include "DNA_movieclip_types.h"
#include "DNA_node_types.h"
#include "DNA_tracking_types.h"

#include "BKE_context.hh"
#include "BKE_lib_id.hh"
#include "BKE_movieclip.hh"
#include "BKE_tracking.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "COM_keying_screen.hh"
#include "COM_node_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_keying_screen_cc {

NODE_STORAGE_FUNCS(NodeKeyingScreenData)

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Float>("Smoothness"_ustr)
      .default_value(0.0f)
      .subtype(PROP_FACTOR)
      .min(0.0f)
      .max(1.0f)
      .description("Specifies the smoothness of the keying screen");

  b.add_output<decl::Color>("Screen"_ustr)
      .translation_context(BLT_I18NCONTEXT_ID_SCREEN)
      .structure_type(StructureType::Dynamic);
}

static void node_init(bNodeTree * /*node_tree*/, bNode *node)
{
  NodeKeyingScreenData *data = MEM_new<NodeKeyingScreenData>(__func__);
  node->storage = data;
}

static void node_init_api(const bContext *C, PointerRNA *node_ptr)
{
  const Scene *scene = CTX_data_scene(C);
  MovieClip *movie_clip = scene->clip;
  if (!movie_clip) {
    return;
  }

  bNode *node = node_ptr->data_as<bNode>();
  node->id = &movie_clip->id;
  id_us_plus(&movie_clip->id);

  const MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(
      &movie_clip->tracking);
  NodeKeyingScreenData &data = node_storage(*node);
  STRNCPY_UTF8(data.tracking_object, tracking_object->name);
}

static void node_draw_buttons(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  bNode *node = static_cast<bNode *>(ptr->data);

  template_id(&layout, C, ptr, "clip", nullptr, "CLIP_OT_open", nullptr);

  if (node->id) {
    MovieClip *clip = id_cast<MovieClip *>(node->id);
    PointerRNA tracking_ptr = RNA_pointer_create_discrete(
        &clip->id, RNA_MovieTracking, &clip->tracking);

    ui::Layout &col = layout.column(true);
    col.prop_search(ptr, "tracking_object", &tracking_ptr, "objects", "", ICON_OBJECT_DATA);
  }
}

using namespace blender::compositor;

class KeyingScreenOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    MovieTrackingObject *movie_tracking_object = get_movie_tracking_object();
    if (!movie_tracking_object) {
      this->allocate_default_remaining_outputs();
      return;
    }

    const Domain domain = this->compute_domain();
    Result &cached_keying_screen = context().cache_manager().keying_screens.get(
        context(), get_movie_clip(), movie_tracking_object, get_smoothness(), domain.pixel_size);

    if (!cached_keying_screen.is_allocated()) {
      this->allocate_default_remaining_outputs();
      return;
    }

    Result &keying_screen = get_result("Screen"_ustr);
    keying_screen.share_data(cached_keying_screen);
  }

  Domain compute_domain() override
  {
    const float2 pixel_size = this->context().get_compositing_domain().pixel_size;
    Domain domain = Domain(this->get_size());
    domain.pixel_size = pixel_size;
    return domain;
  }

  MovieTrackingObject *get_movie_tracking_object()
  {
    MovieClip *movie_clip = get_movie_clip();
    if (!movie_clip) {
      return nullptr;
    }

    MovieTracking *movie_tracking = &movie_clip->tracking;

    MovieTrackingObject *movie_tracking_object = BKE_tracking_object_get_named(
        movie_tracking, node_storage(node()).tracking_object);
    if (movie_tracking_object) {
      return movie_tracking_object;
    }

    return BKE_tracking_object_get_active(movie_tracking);
  }

  int2 get_size()
  {
    MovieClip *movie_clip = this->get_movie_clip();
    if (!this->get_movie_clip()) {
      return int2(1);
    }

    MovieClipUser movie_clip_user = {};
    const int scene_frame = context().get_frame_number();
    const int clip_frame = BKE_movieclip_remap_scene_to_clip_frame(movie_clip, scene_frame);
    BKE_movieclip_user_set_frame(&movie_clip_user, clip_frame);

    int2 size;
    BKE_movieclip_get_size(movie_clip, &movie_clip_user, &size.x, &size.y);
    return size;
  }

  /* The reciprocal of the smoothness is used as a shaping parameter for the radial basis function
   * used in the RBF interpolation. The exponential nature of the function can cause numerical
   * instability for low smoothness values, so we empirically choose 0.15 as a lower limit. */
  float get_smoothness()
  {
    return math::interpolate(
        0.15f,
        1.0f,
        math::clamp(
            this->get_input("Smoothness"_ustr).get_single_value_default<float>(), 0.0f, 1.0f));
  }

  MovieClip *get_movie_clip()
  {
    return reinterpret_cast<MovieClip *>(node().id);
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new KeyingScreenOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeKeyingScreen"_ustr, CMP_NODE_KEYINGSCREEN);
  ntype.ui_name = "Keying Screen";
  ntype.ui_description = "Create plates for use as a color reference for keying nodes";
  ntype.enum_name_legacy = "KEYINGSCREEN";
  ntype.nclass = NODE_CLASS_MATTE;
  ntype.declare = node_declare;
  ntype.draw_buttons = node_draw_buttons;
  ntype.initfunc = node_init;
  ntype.initfunc_api = node_init_api;
  bke::node_type_storage(ntype,
                         "NodeKeyingScreenData",
                         node_free_standard_storage<NodeKeyingScreenData>,
                         node_copy_standard_storage<NodeKeyingScreenData>);
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_keying_screen_cc
