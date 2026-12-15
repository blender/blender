/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_assert.hh"
#include "BLI_listbase.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_memory_utils.hh"
#include "BLI_set.hh"
#include "BLI_string.hh"
#include "BLI_string_ref.hh"

#include "BKE_image.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "DNA_image_types.h"
#include "DNA_node_types.h"
#include "DNA_scene_types.h"

#include "COM_algorithm_extract_alpha.hh"
#include "COM_node_operation.hh"
#include "COM_utilities.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_image_cc {

/** Default declaration for contextless static declarations and when the image is not assigned. */
static void declare_default(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Color>("Image"_ustr).structure_type(StructureType::Dynamic);
  b.add_output<decl::Float>("Alpha"_ustr).structure_type(StructureType::Dynamic);
}

/* Declaration for simple single layer images. */
static void declare_single_layer(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Color>("Image"_ustr).structure_type(StructureType::Dynamic);
  b.add_output<decl::Float>("Alpha"_ustr).structure_type(StructureType::Dynamic);
}

/* Declares an already existing output. */
static BaseSocketDeclarationBuilder &declare_existing_output(NodeDeclarationBuilder &b,
                                                             const bNodeSocket *output)
{
  if (output->type == SOCK_VECTOR) {
    const int dimensions = output->default_value_typed<bNodeSocketValueVector>()->dimensions;
    return b.add_output<decl::Vector>(UString(output->name))
        .dimensions(dimensions)
        .structure_type(StructureType::Dynamic)
        .available(output->is_available());
  }
  return b.add_output(output->type, UString(output->name))
      .structure_type(StructureType::Dynamic)
      .available(output->is_available());
}

/* Declares the already existing outputs. This is done in cases where the passes can not be read
 * due to an invalid image to retain the links and give the user the opportunity to update the
 * image such that becomes valid again. */
static void declare_existing(NodeDeclarationBuilder &b)
{
  const bNode *node = b.node_or_null();
  for (const bNodeSocket &output : node->outputs) {
    declare_existing_output(b, &output);
  }
}

/* Declares an output that matches the type of the given pass. */
static void declare_pass(NodeDeclarationBuilder &b, const RenderPass &pass)
{
  const UString name(pass.name);
  switch (pass.channels) {
    case 1:
      b.add_output<decl::Float>(name).structure_type(StructureType::Dynamic);
      return;
    case 2:
      b.add_output<decl::Vector>(name).dimensions(2).structure_type(StructureType::Dynamic);
      return;
    case 3:
      if (STR_ELEM(pass.chan_id, "RGB", "rgb")) {
        b.add_output<decl::Color>(name).structure_type(StructureType::Dynamic);
        return;
      }
      b.add_output<decl::Vector>(name).dimensions(3).structure_type(StructureType::Dynamic);
      return;
    case 4:
      if (STR_ELEM(pass.chan_id, "RGBA", "rgba")) {
        b.add_output<decl::Color>(name).structure_type(StructureType::Dynamic);
        return;
      }
      b.add_output<decl::Vector>(name).dimensions(4).structure_type(StructureType::Dynamic);
      return;
  }

  BLI_assert_unreachable();
}

static void node_declare_multi_layer(NodeDeclarationBuilder &b,
                                     Image *image,
                                     const ImageUser *image_user)
{
  RenderResult *render_result = BKE_image_acquire_renderresult(nullptr, image);
  BLI_SCOPED_DEFER([&]() { BKE_image_release_renderresult(nullptr, image, render_result); });

  if (!render_result) {
    declare_existing(b);
    return;
  }

  RenderLayer *render_layer = static_cast<RenderLayer *>(
      BLI_findlink(&render_result->layers, image_user->layer));
  if (!render_layer) {
    declare_existing(b);
    return;
  }

  bool has_alpha_pass = false;
  for (RenderPass &pass : render_layer->passes) {
    if (StringRef(pass.name) == "Alpha") {
      has_alpha_pass = true;
      break;
    }
  }

  /* The special 0 view in the image user denotes the view currently being composited, but since
   * this is not known at declaration time, we add all passes regardless of their view. */
  const bool should_add_all_views = image_user->view == 0;
  /* If the special 0 value is not chosen, the selected view will be the image user view minus 1,
   * to offset for the special value. */
  const int selected_view = image_user->view - 1;

  Set<StringRef> added_passes;
  for (RenderPass &pass : render_layer->passes) {
    if (should_add_all_views) {
      /* Pass already added from another view. */
      if (added_passes.contains(pass.name)) {
        continue;
      }
      added_passes.add_new(pass.name);
    }
    else {
      if (pass.view_id != selected_view) {
        continue;
      }
    }

    declare_pass(b, pass);

    /* If the image does not have an alpha pass add an extra alpha pass that is generated based on
     * the combined pass, if the combined pass is an RGBA pass. */
    if (!has_alpha_pass && StringRef(pass.name) == RE_PASSNAME_COMBINED && pass.channels == 4 &&
        StringRef(pass.chan_id) == "RGBA")
    {
      b.add_output<decl::Float>("Alpha"_ustr).structure_type(StructureType::Dynamic);
    }
  }
}

/* The image may not necessary have its type initialized correctly yet, so we can't identify if it
 * is multi-layer or not. Further, the render result structure for multi-layer images may also not
 * be initialized yet, so we can't retrieve the passes. So this function prepares the image by
 * acquiring a dummy image buffer since it initializes the necessary data we need as a side effect.
 * This image buffer can be immediately released. Since it carries no important information. */
static void prepare_image(Image *image, const ImageUser *image_user)
{
  /* Create a copy of image user that represents the structure of the image at the first frame. We
   * do not support a temporally changing image structure, since that changes the topology of the
   * node tree. */
  const int image_start_frame_offset = BKE_image_sequence_guess_offset(image);
  ImageUser initial_frame_image_user = *image_user;
  initial_frame_image_user.framenr = image_start_frame_offset;

  ImBuf *initial_image_buffer = BKE_image_acquire_ibuf(image, &initial_frame_image_user, nullptr);
  BKE_image_release_ibuf(image, initial_image_buffer, nullptr);
}

/* Declares outputs that are linked and existed in the previous state of the node but no longer
 * exist in the new state. The outputs are set as unavailable, so they are not accessible to the
 * user. This is useful to retain links if the user accidentally changed the image or the image was
 * changed through some external factor without an explicit action from the user. */
static void declare_old_linked_outputs(NodeDeclarationBuilder &b)
{
  Set<UString> added_outputs_identifiers;
  for (const SocketDeclaration *output_declaration : b.declaration().sockets(SOCK_OUT)) {
    added_outputs_identifiers.add_new(output_declaration->identifier);
  }

  const bNodeTree *node_tree = b.tree_or_null();
  const bNode *node = b.node_or_null();
  node_tree->ensure_topology_cache();
  for (const bNodeSocket *output : node->output_sockets()) {
    if (added_outputs_identifiers.contains(output->identifier_ustr())) {
      continue;
    }
    if (!output->is_directly_linked()) {
      continue;
    }
    declare_existing_output(b, output).available(false);
  }
}

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNode *node = b.node_or_null();
  if (!node) {
    declare_default(b);
    return;
  }

  const bNodeTree *node_tree = b.tree_or_null();
  if (!node_tree) {
    declare_default(b);
    return;
  }

  BLI_SCOPED_DEFER([&]() { declare_old_linked_outputs(b); });

  Image *image = reinterpret_cast<Image *>(node->id);
  const ImageUser *image_user = static_cast<ImageUser *>(node->storage);
  if (!image || !image_user) {
    declare_default(b);
    return;
  }

  /* Avoid unnecessary updates, only changes to the Image/Image User data are of interest. */
  if (!(node->runtime->update & NODE_UPDATE_ID)) {
    declare_existing(b);
    return;
  }

  prepare_image(image, image_user);

  if (!BKE_image_is_multilayer(image)) {
    declare_single_layer(b);
    return;
  }

  node_declare_multi_layer(b, image, image_user);
}

static void node_init(bNodeTree * /*node_tree*/, bNode *node)
{
  node->flag |= NODE_PREVIEW;

  ImageUser *iuser = MEM_new<ImageUser>(__func__);
  node->storage = iuser;
  iuser->frames = 1;
  iuser->sfra = 1;
  iuser->flag |= IMA_ANIM_ALWAYS;
}

using namespace blender::compositor;

class ImageOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    if (!this->get_image() || !this->get_image_user()) {
      this->allocate_default_remaining_outputs();
      return;
    }

    for (const bNodeSocket *output : this->node().output_sockets()) {
      if (!is_socket_available(output)) {
        continue;
      }

      this->compute_output(output->identifier_ustr());
    }
  }

  void compute_output(const UString identifier)
  {
    Result &result = this->get_result(identifier);
    if (!result.should_compute()) {
      return;
    }

    if (identifier == "Alpha") {
      this->compute_alpha();
      this->set_output_pixel_size(result);
      return;
    }

    const Result &cached_image = this->context().cache_manager().cached_images.get(
        this->context(), *this->get_image(), *this->get_image_user(), identifier.c_str());
    if (!cached_image.is_allocated()) {
      result.allocate_invalid();
      return;
    }

    result.set_type(cached_image.type());
    result.set_precision(cached_image.precision());
    result.share_data(cached_image);
    this->set_output_pixel_size(result);
  }

  void compute_alpha()
  {
    Result &result = this->get_result("Alpha"_ustr);
    const Result &cached_alpha = this->context().cache_manager().cached_images.get(
        this->context(), *this->get_image(), *this->get_image_user(), "Alpha");

    /* For single layer images, the returned cached alpha is actually just the image, and we just
     * extract the alpha from it. */
    if (!BKE_image_is_multilayer(this->get_image())) {
      if (!cached_alpha.is_allocated()) {
        result.allocate_invalid();
        return;
      }

      extract_alpha(this->context(), cached_alpha, result);
      return;
    }

    /* For multi-layer images, if the returned cached alpha is allocated, that means that an actual
     * pass called Alpha exists, and we just return it as is. */
    if (cached_alpha.is_allocated()) {
      result.set_type(cached_alpha.type());
      result.set_precision(cached_alpha.precision());
      result.share_data(cached_alpha);
      return;
    }

    /* Otherwise, we try to extract the alpha from the combined pass if it exists. */
    const Result &cached_combined_image = this->context().cache_manager().cached_images.get(
        this->context(), *this->get_image(), *this->get_image_user(), RE_PASSNAME_COMBINED);
    if (!cached_combined_image.is_allocated()) {
      result.allocate_invalid();
      return;
    }
    extract_alpha(this->context(), cached_combined_image, result);
  }

  void set_output_pixel_size(Result &output)
  {
    if (!output.is_allocated() || output.is_single_value()) {
      return;
    }

    const float2 pixel_size = this->context().get_compositing_domain().pixel_size;
    output.domain().transformation = math::from_scale<float3x3>(pixel_size) *
                                     output.domain().transformation;
    output.domain().pixel_size = pixel_size;
  }

  Image *get_image()
  {
    return reinterpret_cast<Image *>(node().id);
  }

  ImageUser *get_image_user()
  {
    return static_cast<ImageUser *>(node().storage);
  }

  bool uses_asynchronous_execution() const override
  {
    const bNodeSocket *alpha_output = this->node().output_by_identifier("Alpha"_ustr);
    if (!alpha_output || !is_socket_available(alpha_output)) {
      return false;
    }
    const Result &result = this->get_result(alpha_output->identifier_ustr());
    return result.should_compute();
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new ImageOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeImage"_ustr, CMP_NODE_IMAGE);
  ntype.ui_name = "Image";
  ntype.ui_description = "Input image or movie file";
  ntype.enum_name_legacy = "IMAGE";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.initfunc = node_init;
  bke::node_type_storage(ntype,
                         "ImageUser",
                         node_free_standard_storage<ImageUser>,
                         node_copy_standard_storage<ImageUser>);
  ntype.get_compositor_operation = get_compositor_operation;
  ntype.labelfunc = node_image_label;
  ntype.flag |= NODE_PREVIEW;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_image_cc
