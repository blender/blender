/* SPDX-FileCopyrightText: 2011 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_array.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_vector_types.hh"

#include "IMB_imbuf.hh"

#include "BKE_context.hh"
#include "BKE_lib_id.hh"
#include "BKE_movieclip.hh"
#include "BKE_tracking.hh"

#include "RNA_access.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"

#include "GPU_texture.hh"

#include "COM_node_operation.hh"
#include "COM_utilities.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_movie_clip_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Color>("Image"_ustr).structure_type(StructureType::Dynamic);
  b.add_output<decl::Float>("Alpha"_ustr).structure_type(StructureType::Dynamic);
  b.add_output<decl::Float>("Offset X"_ustr);
  b.add_output<decl::Float>("Offset Y"_ustr);
  b.add_output<decl::Float>("Scale"_ustr);
  b.add_output<decl::Float>("Angle"_ustr);
}

static void node_init(bNodeTree * /*node_tree*/, bNode *node)
{
  MovieClipUser *user = MEM_new<MovieClipUser>(__func__);
  node->storage = user;
  user->framenr = 1;

  node->flag |= NODE_PREVIEW;
}

static void node_init_api(const bContext *C, PointerRNA *node_ptr)
{
  bNode *node = node_ptr->data_as<bNode>();
  Scene *scene = CTX_data_scene(C);
  node->id = id_cast<ID *>(scene->clip);
  id_us_plus(node->id);
}

static void node_draw_buttons(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  template_id(&layout, C, ptr, "clip", nullptr, "CLIP_OT_open", nullptr);
}

static void node_draw_buttons_extended(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);
  uiTemplateMovieClip(&layout, C, ptr, "clip", false);
}

using namespace blender::compositor;

class MovieClipOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    ImBuf *movie_clip_buffer = get_movie_clip_buffer();

    const float2 pixel_size = this->context().get_compositing_domain().pixel_size;
    compute_image(movie_clip_buffer, pixel_size);
    compute_alpha(movie_clip_buffer, pixel_size);
    compute_stabilization_data(movie_clip_buffer);

    IMB_freeImBuf(movie_clip_buffer);
  }

  void compute_image(ImBuf *movie_clip_buffer, const float2 &pixel_size)
  {
    if (!this->is_result_needed("Image"_ustr)) {
      return;
    }

    Result &result = this->get_result("Image"_ustr);

    if (!movie_clip_buffer) {
      result.allocate_invalid();
      return;
    }

    const int2 size = int2(movie_clip_buffer->x, movie_clip_buffer->y);
    result.allocate_texture(Domain(size));

    if (context().use_gpu()) {
      GPU_texture_update(result, GPU_DATA_FLOAT, movie_clip_buffer->float_data());
    }
    else {
      const float *src = movie_clip_buffer->float_data();
      parallel_for(size, [&](const int2 texel) {
        int64_t pixel_index = (int64_t(texel.y) * size.x + texel.x) * 4;
        result.store_pixel(texel, Color(src + pixel_index));
      });
    }

    result.domain().transformation = math::from_scale<float3x3>(pixel_size) *
                                     result.domain().transformation;
    result.domain().pixel_size = pixel_size;
  }

  void compute_alpha(ImBuf *movie_clip_buffer, const float2 &pixel_size)
  {
    if (!this->is_result_needed("Alpha"_ustr)) {
      return;
    }

    Result &result = get_result("Alpha"_ustr);

    if (!movie_clip_buffer) {
      result.allocate_single_value();
      result.set_single_value(1.0f);
      return;
    }

    const int2 size = int2(movie_clip_buffer->x, movie_clip_buffer->y);
    result.allocate_texture(Domain(size));

    if (context().use_gpu()) {
      Array<float> alpha_values(size.x * size.y);
      const float *src = movie_clip_buffer->float_data();
      parallel_for(size, [&](const int2 texel) {
        int64_t pixel_index = int64_t(texel.y) * size.x + texel.x;
        int64_t input_pixel_index = pixel_index * 4;
        alpha_values[pixel_index] = src[input_pixel_index + 3];
      });
      GPU_texture_update(result, GPU_DATA_FLOAT, alpha_values.data());
    }
    else {
      const float *src = movie_clip_buffer->float_data();
      parallel_for(size, [&](const int2 texel) {
        int64_t pixel_index = (int64_t(texel.y) * size.x + texel.x) * 4;
        result.store_pixel(texel, src[pixel_index + 3]);
      });
    }

    result.domain().transformation = math::from_scale<float3x3>(pixel_size) *
                                     result.domain().transformation;
    result.domain().pixel_size = pixel_size;
  }

  void compute_stabilization_data(ImBuf *movie_clip_buffer)
  {
    /* The movie clip buffer is invalid or missing, set appropriate fallback values. */
    if (!movie_clip_buffer) {
      if (this->is_result_needed("Offset X"_ustr)) {
        Result &x_offset_result = this->get_result("Offset X"_ustr);
        x_offset_result.allocate_single_value();
        x_offset_result.set_single_value(0.0f);
      }
      if (this->is_result_needed("Offset Y"_ustr)) {
        Result &y_offset_result = this->get_result("Offset Y"_ustr);
        y_offset_result.allocate_single_value();
        y_offset_result.set_single_value(0.0f);
      }
      if (this->is_result_needed("Scale"_ustr)) {
        Result &scale_result = this->get_result("Scale"_ustr);
        scale_result.allocate_single_value();
        scale_result.set_single_value(1.0f);
      }
      if (this->is_result_needed("Angle"_ustr)) {
        Result &angle_result = this->get_result("Angle"_ustr);
        angle_result.allocate_single_value();
        angle_result.set_single_value(0.0f);
      }
      return;
    }

    MovieClip *movie_clip = get_movie_clip();
    const int frame_number = BKE_movieclip_remap_scene_to_clip_frame(movie_clip,
                                                                     context().get_frame_number());
    const int width = movie_clip_buffer->x;
    const int height = movie_clip_buffer->y;

    /* If the movie clip has no stabilization data, it will initialize the given values with
     * fallback values regardless, so no need to handle that case. */
    float2 offset;
    float scale, angle;
    BKE_tracking_stabilization_data_get(
        movie_clip, frame_number, width, height, offset, &scale, &angle);

    if (this->is_result_needed("Offset X"_ustr)) {
      Result &x_offset_result = this->get_result("Offset X"_ustr);
      x_offset_result.allocate_single_value();
      x_offset_result.set_single_value(offset.x);
    }
    if (this->is_result_needed("Offset Y"_ustr)) {
      Result &y_offset_result = this->get_result("Offset Y"_ustr);
      y_offset_result.allocate_single_value();
      y_offset_result.set_single_value(offset.y);
    }
    if (this->is_result_needed("Scale"_ustr)) {
      Result &scale_result = this->get_result("Scale"_ustr);
      scale_result.allocate_single_value();
      scale_result.set_single_value(scale);
    }
    if (this->is_result_needed("Angle"_ustr)) {
      Result &angle_result = this->get_result("Angle"_ustr);
      angle_result.allocate_single_value();
      angle_result.set_single_value(angle);
    }
  }

  /* Get a float image buffer contacting the movie content at the current frame. If the movie clip
   * does not exist or is invalid, return nullptr. */
  ImBuf *get_movie_clip_buffer()
  {
    MovieClip *movie_clip = get_movie_clip();
    if (!movie_clip) {
      return nullptr;
    }

    MovieClipUser *movie_clip_user = get_movie_clip_user();
    BKE_movieclip_user_set_frame(movie_clip_user, context().get_frame_number());

    ImBuf *movie_clip_buffer = BKE_movieclip_get_ibuf(movie_clip, movie_clip_user);
    if (!movie_clip_buffer) {
      return nullptr;
    }

    if (movie_clip_buffer->float_data()) {
      return movie_clip_buffer;
    }

    /* Create a float buffer from the byte buffer if it exists, if not, return nullptr. */
    IMB_float_from_byte(movie_clip_buffer);
    if (!movie_clip_buffer->float_data()) {
      return nullptr;
    }

    return movie_clip_buffer;
  }

  MovieClip *get_movie_clip()
  {
    return reinterpret_cast<MovieClip *>(node().id);
  }

  MovieClipUser *get_movie_clip_user()
  {
    return static_cast<MovieClipUser *>(node().storage);
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new MovieClipOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeMovieClip"_ustr, CMP_NODE_MOVIECLIP);
  ntype.ui_name = "Movie Clip";
  ntype.ui_description =
      "Input image or movie from a movie clip data-block, typically used for motion tracking";
  ntype.enum_name_legacy = "MOVIECLIP";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.draw_buttons = node_draw_buttons;
  ntype.draw_buttons_ex = node_draw_buttons_extended;
  ntype.get_compositor_operation = get_compositor_operation;
  ntype.initfunc = node_init;
  ntype.initfunc_api = node_init_api;
  ntype.flag |= NODE_PREVIEW;
  bke::node_type_storage(ntype,
                         "MovieClipUser",
                         node_free_standard_storage<MovieClipUser>,
                         node_copy_standard_storage<MovieClipUser>);

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_movie_clip_cc
