/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLT_translation.hh"

#include "BKE_node.hh"
#include "BKE_node_legacy_types.hh"

#include "IMB_colormanagement.hh"

#include "RNA_enum_types.hh"

#include "UI_interface_c.hh"

#include "rna_internal.hh"
#include "rna_nodetree_common.hh"

namespace blender {

static const EnumPropertyItem node_cryptomatte_layer_name_items[] = {
    {0, "CryptoObject", 0, "Object", "Use Object layer"},
    {1, "CryptoMaterial", 0, "Material", "Use Material layer"},
    {2, "CryptoAsset", 0, "Asset", "Use Asset layer"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "BKE_cryptomatte.hh"
#  include "BKE_image.hh"
#  include "BKE_layer.hh"

#  include "NOD_composite.hh"
#  include "NOD_compositor_file_output.hh"

#  include "RE_engine.h"

namespace blender {

using nodes::FileOutputItemsAccessor;

static void rna_Node_scene_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  bNode *node = ptr->data_as<bNode>();

  if (node->id) {
    id_us_min(node->id);
    node->id = nullptr;
  }

  node->id = static_cast<ID *>(value.data);

  id_us_plus(node->id);
}

static void rna_Node_image_layer_view_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  Image *ima = reinterpret_cast<Image *>(node->id);
  ImageUser *iuser = static_cast<ImageUser *>(node->storage);

  if (node->type_legacy == CMP_NODE_CRYPTOMATTE &&
      node->custom1 != CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE)
  {
    return;
  }

  BKE_image_multilayer_index(ima->rr, iuser);
  BKE_image_signal(bmain, ima, iuser, IMA_SIGNAL_SRC_CHANGE);

  rna_Node_update(bmain, scene, ptr);
}

static const EnumPropertyItem *rna_Node_image_layer_itemf(bContext * /*C*/,
                                                          PointerRNA *ptr,
                                                          PropertyRNA * /*prop*/,
                                                          bool *r_free)
{
  bNode *node = ptr->data_as<bNode>();
  Image *ima = reinterpret_cast<Image *>(node->id);
  const EnumPropertyItem *item = nullptr;

  if (node->type_legacy == CMP_NODE_CRYPTOMATTE &&
      node->custom1 != CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE)
  {
    return rna_enum_dummy_NULL_items;
  }

  if (ima == nullptr || ima->rr == nullptr) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }

  const auto &item_from_render_layer = [&](const RenderLayer &rl,
                                           const int index) -> EnumPropertyItem {
    EnumPropertyItem tmp = {0};
    tmp.identifier = rl.name;
    /* Little trick: using space char instead empty string
     * makes the item selectable in the drop-down. */
    if (rl.name[0] == '\0') {
      tmp.name = " ";
    }
    else {
      tmp.name = rl.name;
    }
    tmp.value = index;
    return tmp;
  };
  item = rna_enum_property_items_from_listbase(ima->rr->layers, item_from_render_layer);

  *r_free = true;

  return item;
}

static bool rna_Node_image_has_layers_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  Image *ima = reinterpret_cast<Image *>(node->id);

  if (node->type_legacy == CMP_NODE_CRYPTOMATTE &&
      node->custom1 != CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE)
  {
    return false;
  }

  if (!ima || !(ima->rr)) {
    return false;
  }

  return RE_layers_have_name(ima->rr);
}

static bool rna_Node_image_has_views_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  Image *ima = reinterpret_cast<Image *>(node->id);

  if (node->type_legacy == CMP_NODE_CRYPTOMATTE &&
      node->custom1 != CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE)
  {
    return false;
  }

  if (!ima || !(ima->rr)) {
    return false;
  }

  return BLI_listbase_count_at_most(&ima->rr->views, 2) > 1;
}

static const EnumPropertyItem *renderresult_views_add_enum(RenderView *rv)
{
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "ALL", 0, "All", ""};
  int i = 1, totitem = 0;

  /* option to use all views */
  RNA_enum_item_add(&item, &totitem, &tmp);

  while (rv) {
    tmp.identifier = rv->name;
    /* Little trick: using space char instead empty string
     * makes the item selectable in the drop-down. */
    if (rv->name[0] == '\0') {
      tmp.name = " ";
    }
    else {
      tmp.name = rv->name;
    }
    tmp.value = i++;
    RNA_enum_item_add(&item, &totitem, &tmp);
    rv = rv->next;
  }

  RNA_enum_item_end(&item, &totitem);

  return item;
}

static const EnumPropertyItem *rna_Node_image_view_itemf(bContext * /*C*/,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool *r_free)
{
  bNode *node = ptr->data_as<bNode>();
  Image *ima = reinterpret_cast<Image *>(node->id);
  const EnumPropertyItem *item = nullptr;
  RenderView *rv;

  if (node->type_legacy == CMP_NODE_CRYPTOMATTE &&
      node->custom1 != CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE)
  {
    return rna_enum_dummy_NULL_items;
  }

  if (ima == nullptr || ima->rr == nullptr) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }

  rv = ima->rr->views.first();
  item = renderresult_views_add_enum(rv);

  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_Node_view_layer_itemf(bContext * /*C*/,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool *r_free)
{
  bNode *node = ptr->data_as<bNode>();
  Scene *sce = reinterpret_cast<Scene *>(node->id);
  const EnumPropertyItem *item = nullptr;

  if (sce == nullptr) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }

  const auto &item_from_view_layer = [&](const ViewLayer &vl,
                                         const int index) -> EnumPropertyItem {
    EnumPropertyItem tmp = {0};
    tmp.identifier = vl.name;
    /* Little trick: using space char instead empty string
     * makes the item selectable in the drop-down. */
    if (vl.name[0] == '\0') {
      tmp.name = " ";
    }
    else {
      tmp.name = vl.name;
    }
    tmp.value = index;
    return tmp;
  };
  item = rna_enum_property_items_from_listbase(sce->view_layers, item_from_view_layer);

  *r_free = true;

  return item;
}

static void rna_Image_Node_update_id(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();

  bke::node_tag_update_id(*node);
  rna_Node_update_relations(bmain, scene, ptr);
}

/* --------------------------------------------------------------------
 * White Balance Node.
 */

static void rna_NodeColorBalance_input_whitepoint_get(PointerRNA *ptr, float value[3])
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *temperature_input = bke::node_find_socket(*node, SOCK_IN, "Input Temperature"_ustr);
  bNodeSocket *tint_input = bke::node_find_socket(*node, SOCK_IN, "Input Tint"_ustr);
  IMB_colormanagement_get_whitepoint(
      temperature_input->default_value_typed<bNodeSocketValueFloat>()->value,
      tint_input->default_value_typed<bNodeSocketValueFloat>()->value,
      value);
}

static void rna_NodeColorBalance_input_whitepoint_set(PointerRNA *ptr, const float value[3])
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *temperature_input = bke::node_find_socket(*node, SOCK_IN, "Input Temperature"_ustr);
  bNodeSocket *tint_input = bke::node_find_socket(*node, SOCK_IN, "Input Tint"_ustr);
  IMB_colormanagement_set_whitepoint(
      value,
      temperature_input->default_value_typed<bNodeSocketValueFloat>()->value,
      tint_input->default_value_typed<bNodeSocketValueFloat>()->value);
}

static void rna_NodeColorBalance_output_whitepoint_get(PointerRNA *ptr, float value[3])
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *temperature_input = bke::node_find_socket(
      *node, SOCK_IN, "Output Temperature"_ustr);
  bNodeSocket *tint_input = bke::node_find_socket(*node, SOCK_IN, "Output Tint"_ustr);
  IMB_colormanagement_get_whitepoint(
      temperature_input->default_value_typed<bNodeSocketValueFloat>()->value,
      tint_input->default_value_typed<bNodeSocketValueFloat>()->value,
      value);
}

static void rna_NodeColorBalance_output_whitepoint_set(PointerRNA *ptr, const float value[3])
{
  bNode *node = ptr->data_as<bNode>();
  bNodeSocket *temperature_input = bke::node_find_socket(
      *node, SOCK_IN, "Output Temperature"_ustr);
  bNodeSocket *tint_input = bke::node_find_socket(*node, SOCK_IN, "Output Tint"_ustr);
  IMB_colormanagement_set_whitepoint(
      value,
      temperature_input->default_value_typed<bNodeSocketValueFloat>()->value,
      tint_input->default_value_typed<bNodeSocketValueFloat>()->value);
}

static void rna_NodeCryptomatte_source_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  if (node->id && node->custom1 != value) {
    id_us_min(node->id);
    node->id = nullptr;
  }
  node->custom1 = value;
}

static int rna_NodeCryptomatte_layer_name_get(PointerRNA *ptr)
{

  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *storage = static_cast<NodeCryptomatte *>(node->storage);
  for (const auto [index, layer] : storage->runtime.layers.enumerate()) {
    if (STREQLEN(storage->layer_name, layer.name, sizeof(storage->layer_name))) {
      return index;
    }
  }
  return 0;
}

static void rna_NodeCryptomatte_layer_name_set(PointerRNA *ptr, int new_value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *storage = static_cast<NodeCryptomatte *>(node->storage);

  CryptomatteLayer *layer = static_cast<CryptomatteLayer *>(
      BLI_findlink(&storage->runtime.layers, new_value));
  if (layer) {
    STRNCPY(storage->layer_name, layer->name);
  }
}

static const EnumPropertyItem *rna_NodeCryptomatte_layer_name_itemf(bContext * /*C*/,
                                                                    PointerRNA *ptr,
                                                                    PropertyRNA * /*prop*/,
                                                                    bool *r_free)
{
  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *storage = static_cast<NodeCryptomatte *>(node->storage);
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem temp = {0, "", 0, "", ""};
  int totitem = 0;

  for (const auto [layer_index, layer] : storage->runtime.layers.enumerate()) {
    temp.value = layer_index;
    temp.identifier = layer.name;
    temp.name = layer.name;
    RNA_enum_item_add(&item, &totitem, &temp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static PointerRNA rna_NodeCryptomatte_scene_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();

  ID *scene = (node->custom1 == CMP_NODE_CRYPTOMATTE_SOURCE_RENDER) ? node->id : nullptr;
  return RNA_id_pointer_create(scene);
}

static void rna_NodeCryptomatte_scene_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  bNode *node = ptr->data_as<bNode>();

  if (node->custom1 == CMP_NODE_CRYPTOMATTE_SOURCE_RENDER) {
    rna_Node_scene_set(ptr, value, reports);
  }
}

static PointerRNA rna_NodeCryptomatte_image_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();

  ID *image = (node->custom1 == CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE) ? node->id : nullptr;
  return RNA_id_pointer_create(image);
}

static void rna_NodeCryptomatte_image_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          ReportList * /*reports*/)
{
  bNode *node = ptr->data_as<bNode>();

  if (node->custom1 == CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE) {
    if (node->id) {
      id_us_min(node->id);
    }
    if (value) {
      id_us_plus(static_cast<ID *>(value.data));
    }
    node->id = static_cast<ID *>(value.data);
  }
}

static bool rna_NodeCryptomatte_image_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  Image *image = reinterpret_cast<Image *>(value.owner_id);
  return image->type == IMA_TYPE_MULTILAYER;
}

static void rna_NodeCryptomatte_matte_get(PointerRNA *ptr, char *value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *nc = static_cast<NodeCryptomatte *>(node->storage);
  char *matte_id = BKE_cryptomatte_entries_to_matte_id(nc);
  strcpy(value, matte_id);
  MEM_delete(matte_id);
}

static int rna_NodeCryptomatte_matte_length(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *nc = static_cast<NodeCryptomatte *>(node->storage);
  char *matte_id = BKE_cryptomatte_entries_to_matte_id(nc);
  int result = strlen(matte_id);
  MEM_delete(matte_id);
  return result;
}

static void rna_NodeCryptomatte_matte_set(PointerRNA *ptr, const char *value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeCryptomatte *nc = static_cast<NodeCryptomatte *>(node->storage);
  BKE_cryptomatte_matte_id_to_entries(nc, value);
}

static void rna_NodeCryptomatte_update_add(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BKE_main_view_layers_synced_ensure(bmain);
  ntreeCompositCryptomatteSyncFromAdd(ptr->data_as<bNode>());
  rna_Node_update(bmain, scene, ptr);
}

static void rna_NodeCryptomatte_update_remove(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ntreeCompositCryptomatteSyncFromRemove(ptr->data_as<bNode>());
  rna_Node_update(bmain, scene, ptr);
}

static int rna_NodeConvertColorSpace_from_color_space_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  return IMB_colormanagement_colorspace_get_named_index(node_storage->from_color_space);
}

static void rna_NodeConvertColorSpace_from_color_space_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  const char *name = IMB_colormanagement_colorspace_get_indexed_name(value);

  if (name && name[0]) {
    IMB_colormanagement_colorspace_name_set(
        node_storage->from_color_space, node_storage->from_interop_id, name);
  }
}

static int rna_NodeConvertColorSpace_from_interop_id_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  return IMB_colormanagement_colorspace_get_interop_id_index(node_storage->from_color_space,
                                                             node_storage->from_interop_id);
}

static void rna_NodeConvertColorSpace_from_interop_id_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  IMB_colormanagement_colorspace_interop_id_set(
      node_storage->from_color_space, node_storage->from_interop_id, value);
}

static int rna_NodeConvertColorSpace_to_color_space_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  return IMB_colormanagement_colorspace_get_named_index(node_storage->to_color_space);
}

static void rna_NodeConvertColorSpace_to_color_space_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  const char *name = IMB_colormanagement_colorspace_get_indexed_name(value);

  if (name && name[0]) {
    IMB_colormanagement_colorspace_name_set(
        node_storage->to_color_space, node_storage->to_interop_id, name);
  }
}

static int rna_NodeConvertColorSpace_to_interop_id_get(PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  return IMB_colormanagement_colorspace_get_interop_id_index(node_storage->to_color_space,
                                                             node_storage->to_interop_id);
}

static void rna_NodeConvertColorSpace_to_interop_id_set(PointerRNA *ptr, int value)
{
  bNode *node = ptr->data_as<bNode>();
  NodeConvertColorSpace *node_storage = static_cast<NodeConvertColorSpace *>(node->storage);
  IMB_colormanagement_colorspace_interop_id_set(
      node_storage->to_color_space, node_storage->to_interop_id, value);
}

static const EnumPropertyItem *rna_NodeConvertColorSpace_interop_id_itemf(bContext * /*C*/,
                                                                          PointerRNA * /*ptr*/,
                                                                          PropertyRNA * /*prop*/,
                                                                          bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  RNA_enum_items_add(&items, &totitem, rna_enum_color_space_interop_id_default_items);
  IMB_colormanagement_interop_id_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

static const EnumPropertyItem *rna_NodeConvertColorSpace_color_space_itemf(bContext * /*C*/,
                                                                           PointerRNA * /*ptr*/,
                                                                           PropertyRNA * /*prop*/,
                                                                           bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_colorspace_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem prop_image_layer_items[] = {
    {0, "PLACEHOLDER", 0, "Placeholder", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem prop_image_view_items[] = {
    {0, "ALL", 0, "All", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem prop_view_layer_items[] = {
    {0, "PLACEHOLDER", 0, "Placeholder", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem node_ycc_items[] = {
    {0, "ITUBT601", 0, "ITU 601", ""},
    {1, "ITUBT709", 0, "ITU 709", ""},
    {2, "JFIF", 0, "JPEG", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static void def_node_image_user(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_int("frame_duration")
      .sdna("frames")
      .range(0, MAXFRAMEF)
      .label("Frames")
      .description("Number of images of a movie to use") /* copied from the rna_image.cc */
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("frame_start")
      .sdna("sfra")
      .range(MINAFRAMEF, MAXFRAMEF)
      /* copied from the rna_image.cc */
      .label("Start Frame")
      .description("Global starting frame of the movie/sequence, assuming first picture has a #1")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("frame_offset")
      .sdna("offset")
      .range(MINAFRAMEF, MAXFRAMEF)
      /* copied from the rna_image.cc */
      .label("Offset")
      .description("Offset the number of the frame to use in the animation")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("use_cyclic")
      .sdna("cycl", 1)
      .label("Cyclic")
      .description("Cycle the images in the movie") /* copied from the rna_image.cc */
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("use_auto_refresh")
      .sdna("flag", IMA_ANIM_ALWAYS)
      /* copied from the rna_image.cc */
      .label("Auto-Refresh")
      .description("Always refresh image on frame changes")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_enum("layer")
      .sdna("layer")
      .items(prop_image_layer_items)
      .funcs(nullptr, nullptr, "rna_Node_image_layer_itemf")
      .enum_no_translate()
      .label("Layer")
      .update(NC_NODE | NA_EDITED, "rna_Node_image_layer_view_update");

  srna.add_bool("has_layers")
      .funcs("rna_Node_image_has_layers_get")
      .editable(false)
      .label("Has Layers")
      .description("True if this image has any named layer");

  srna.add_enum("view")
      .sdna("view")
      .items(prop_image_view_items)
      .funcs(nullptr, nullptr, "rna_Node_image_view_itemf")
      .enum_no_translate()
      .label("View")
      .update(NC_NODE | NA_EDITED, "rna_Node_image_layer_view_update");

  srna.add_bool("has_views")
      .funcs("rna_Node_image_has_views_get")
      .editable(false)
      .label("Has View")
      .description("True if this image has multiple views");
}

static void def_cmp_image(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.add_pointer("image")
      .sdna("id")
      .struct_type("Image")
      .editable()
      .overridable_library()
      .label("Image")
      .update(NC_NODE | NA_EDITED, "rna_Image_Node_update_id")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  /* NOTE: Image user properties used in the UI are redefined in def_node_image_user,
   * to trigger correct updates of the node editor. RNA design problem that prevents
   * updates from nested structs. */
  srna.sdna_from("ImageUser", "storage");
  def_node_image_user(brna, srna);
}

static void def_cmp_render_layers(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("scene")
      .sdna("id")
      .funcs(nullptr, "rna_Node_scene_set")
      .struct_type("Scene")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Scene")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.add_enum("layer")
      .sdna("custom1")
      .items(prop_view_layer_items)
      .funcs(nullptr, nullptr, "rna_Node_view_layer_itemf")
      .enum_no_translate()
      .label("Layer")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");
}

static void rna_def_cmp_file_output_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeCompositorFileOutputItem");
  srna.label("File Output Item");

  rna_def_node_item_array_socket_item_common(srna, "FileOutputItemsAccessor", true, true);

  srna.add_bool("override_node_format")
      .sdna("override_node_format", 1)
      .label("Override Node Format")
      .description("Use a different format instead of the node format for this file")
      .update(NC_NODE | NA_EDITED);

  srna.add_bool("save_as_render")
      .sdna("save_as_render", 1)
      .label("Save as Render")
      .description("Apply render part of display transform when saving byte image")
      .update(NC_NODE | NA_EDITED);

  srna.add_pointer("format").never_null().struct_type("ImageFormatSettings");
}

static void rna_def_cmp_file_output_items(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeCompositorFileOutputItems");
  srna.sdna("bNode").label("Items").description("Collection of file output items");

  rna_def_node_item_array_new_with_socket_and_name(
      srna, "NodeCompositorFileOutputItem", "FileOutputItemsAccessor");
  rna_def_node_item_array_common_functions(
      srna, "NodeCompositorFileOutputItem", "FileOutputItemsAccessor");
}

static void def_cmp_file_output(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_cmp_file_output_item(brna);
  rna_def_cmp_file_output_items(brna);

  srna.sdna_from("NodeCompositorFileOutput", "storage");

  srna.add_collection("file_output_items")
      .sdna("items", "items_count")
      .struct_type("NodeCompositorFileOutputItem")
      .label("Items")
      .srna("NodeCompositorFileOutputItems");

  srna.add_int("active_item_index", PROP_UNSIGNED)
      .sdna("active_item_index")
      .label("Active Item Index")
      .description("Index of the active item")
      .animatable(false)
      .no_deg_update()
      .update(NC_NODE | NA_EDITED);

  srna.add_string("directory", PROP_DIRPATH)
      .sdna("directory")
      .label("Directory")
      .description("The directory where the image will be written")
      .path_output()
      .path_supports_blend_relative()
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_RENDER_OUTPUT)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_string("file_name", PROP_FILEPATH)
      .sdna("file_name")
      .label("File Name")
      .description(
          "The base name of the file. Other information might be included in the "
          "final file name depending on the node options")
      .path_output()
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_RENDER_OUTPUT)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_pointer("format").never_null().struct_type("ImageFormatSettings");

  srna.add_bool("save_as_render")
      .sdna("save_as_render", 1)
      .default_value(true)
      .label("Save as Render")
      .description("Apply render part of display transform when saving byte image")
      .update(NC_NODE | NA_EDITED);

  srna.add_bool("use_file_extension")
      .sdna("use_file_extension", 1)
      .default_value(true)
      .label("File Extensions")
      .description("Add the file format extensions to the saved file name (eg: filename + .jpg)")
      .update(NC_NODE | NA_EDITED);
}

static void def_cmp_convert_color_space(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeConvertColorSpace", "storage");

  srna.add_enum("from_color_space")
      .enum_no_context()
      .items(rna_enum_color_space_convert_default_items)
      .funcs("rna_NodeConvertColorSpace_from_color_space_get",
             "rna_NodeConvertColorSpace_from_color_space_set",
             "rna_NodeConvertColorSpace_color_space_itemf")
      .label("From")
      .description("Color space of the input image")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_enum("from_interop_id")
      .enum_no_context()
      .items(rna_enum_color_space_interop_id_default_items)
      .funcs("rna_NodeConvertColorSpace_from_interop_id_get",
             "rna_NodeConvertColorSpace_from_interop_id_set",
             "rna_NodeConvertColorSpace_interop_id_itemf")
      .label("From Interop ID")
      .description("Interop ID of the input color space")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_enum("to_color_space")
      .enum_no_context()
      .items(rna_enum_color_space_convert_default_items)
      .funcs("rna_NodeConvertColorSpace_to_color_space_get",
             "rna_NodeConvertColorSpace_to_color_space_set",
             "rna_NodeConvertColorSpace_color_space_itemf")
      .label("To")
      .description("Color space of the output image")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_enum("to_interop_id")
      .enum_no_context()
      .items(rna_enum_color_space_interop_id_default_items)
      .funcs("rna_NodeConvertColorSpace_to_interop_id_get",
             "rna_NodeConvertColorSpace_to_interop_id_set",
             "rna_NodeConvertColorSpace_interop_id_itemf")
      .label("To Interop ID")
      .description("Interop ID of the output color space")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_convert_to_display(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("NodeConvertToDisplay", "storage");

  srna.add_pointer("view_settings")
      .never_null()
      .sdna("view_settings")
      .struct_type("ColorManagedViewSettings")
      .label("View Settings")
      .description("Color management view transform settings");

  srna.add_pointer("display_settings")
      .never_null()
      .sdna("display_settings")
      .struct_type("ColorManagedDisplaySettings")
      .label("Display Settings")
      .description("Color management display device settings");
}

static void def_cmp_defocus(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem bokeh_items[] = {
      {8, "OCTAGON", 0, "Octagonal", "8 sides"},
      {7, "HEPTAGON", 0, "Heptagonal", "7 sides"},
      {6, "HEXAGON", 0, "Hexagonal", "6 sides"},
      {5, "PENTAGON", 0, "Pentagonal", "5 sides"},
      {4, "SQUARE", 0, "Square", "4 sides"},
      {3, "TRIANGLE", 0, "Triangular", "3 sides"},
      {0, "CIRCLE", 0, "Circular", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_pointer("scene")
      .sdna("id")
      .funcs(nullptr, "rna_Node_scene_set")
      .struct_type("Scene")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Scene")
      .description("Scene from which to select the active camera (render scene if undefined)")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("NodeDefocus", "storage");

  srna.add_enum("bokeh")
      .sdna("bktype")
      .items(bokeh_items)
      .label("Bokeh Type")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("rotation")
      .range(0.0f, DEG2RADF(90.0f))
      .label("Angle")
      .description("Bokeh shape rotation offset")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float("f_stop")
      .sdna("fstop")
      .range(0.0f, 128.0f)
      .default_value(128.0f)
      .label("F-Stop")
      .description(
          "Amount of focal blur, 128 (infinity) is perfect focus, half the value doubles "
          "the blur radius")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float("blur_max", PROP_PIXEL)
      .sdna("maxblur")
      .range(0.0f, 10000.0f)
      .default_value(16.0f)
      .label("Max Blur")
      .description("Blur limit, maximum CoC radius")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_bool("use_zbuffer")
      .sdna_negative("no_zbuf", 1)
      .label("Use Z-Buffer")
      .description(
          "Disable when using an image as input instead of actual z-buffer "
          "(auto enabled if node not image based, eg. time node)")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float("z_scale")
      .sdna("scale")
      .range(0.0f, 1000.0f)
      .default_value(1.0f)
      .label("Z-Scale")
      .description(
          "Scale the Z input when not using a z-buffer, controls maximum blur designated "
          "by the color white or input value 1")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_colorbalance(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_float_array("input_whitepoint", 3, PROP_COLOR)
      .funcs("rna_NodeColorBalance_input_whitepoint_get",
             "rna_NodeColorBalance_input_whitepoint_set")
      .label("Input White Point")
      .description(
          "The color which gets mapped to white "
          "(automatically converted to/from temperature and tint)")
      .update(NC_WINDOW, "rna_Node_update");

  srna.add_float_array("output_whitepoint", 3, PROP_COLOR)
      .funcs("rna_NodeColorBalance_output_whitepoint_get",
             "rna_NodeColorBalance_output_whitepoint_set")
      .label("Output White Point")
      .description(
          "The color which gets white gets mapped to "
          "(automatically converted to/from temperature and tint)")
      .update(NC_WINDOW, "rna_Node_update");
}

static void def_cmp_huecorrect(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("mapping")
      .sdna("storage")
      .struct_type("CurveMapping")
      .label("Mapping")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_combsep_color(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem mode_items[] = {
      {CMP_NODE_COMBSEP_COLOR_RGB,
       "RGB",
       ICON_NONE,
       "RGB",
       "Use RGB (Red, Green, Blue) color processing"},
      {CMP_NODE_COMBSEP_COLOR_HSV,
       "HSV",
       ICON_NONE,
       "HSV",
       "Use HSV (Hue, Saturation, Value) color processing"},
      {CMP_NODE_COMBSEP_COLOR_HSL,
       "HSL",
       ICON_NONE,
       "HSL",
       "Use HSL (Hue, Saturation, Lightness) color processing"},
      {CMP_NODE_COMBSEP_COLOR_YCC,
       "YCC",
       ICON_NONE,
       "YCbCr",
       "Use YCbCr (Y - luma, Cb - blue-difference chroma, Cr - red-difference chroma) color "
       "processing"},
      {CMP_NODE_COMBSEP_COLOR_YUV,
       "YUV",
       ICON_NONE,
       "YUV",
       "Use YUV (Y - luma, U V - chroma) color processing"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.sdna_from("NodeCMPCombSepColor", "storage");

  srna.add_enum("mode")
      .items(mode_items)
      .label("Mode")
      .description("Mode of color processing")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");

  srna.add_enum("ycc_mode")
      .items(node_ycc_items)
      .default_value(1) /* ITU BT.709 */
      .label("Color Space")
      .description("Color space used for YCbCrA processing")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_movieclip(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("MovieClipUser", "storage");
}

static void def_cmp_stabilize2d(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");
}

static void def_cmp_moviedistortion(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");
}

static void def_cmp_mask(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("mask")
      .sdna("id")
      .struct_type("Mask")
      .editable()
      .overridable_library()
      .label("Mask")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");
}

static void def_cmp_viewer(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_int("ui_shortcut")
      .sdna("custom1")
      .funcs(nullptr, "rna_Node_Viewer_shortcut_node_set")
      .animatable(false)
      .override_ignore()
      .default_value(NODE_VIEWER_SHORTCUT_NONE)
      .update(NC_NODE | ND_DISPLAY);
}

static void def_cmp_keyingscreen(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("NodeKeyingScreenData", "storage");

  srna.add_string("tracking_object")
      .sdna("tracking_object")
      .label("Tracking Object")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_trackpos(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("NodeTrackPosData", "storage");

  srna.add_string("tracking_object")
      .sdna("tracking_object")
      .label("Tracking Object")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_string("track_name")
      .sdna("track_name")
      .label("Track")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_planetrackdeform(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("clip")
      .sdna("id")
      .struct_type("MovieClip")
      .editable()
      .overridable_library()
      .label("Movie Clip")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("NodePlaneTrackDeformData", "storage");

  srna.add_string("tracking_object")
      .sdna("tracking_object")
      .label("Tracking Object")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_string("plane_track_name")
      .sdna("plane_track_name")
      .label("Plane Track")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_cmp_cryptomatte_common(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_string("matte_id")
      .funcs("rna_NodeCryptomatte_matte_get",
             "rna_NodeCryptomatte_matte_length",
             "rna_NodeCryptomatte_matte_set")
      .label("Matte Objects")
      .description("List of object and material crypto IDs to include in matte")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float_array("add", 3, PROP_COLOR)
      .sdna("runtime.add")
      .range(-FLT_MAX, FLT_MAX)
      .label("Add")
      .description("Add object or material to matte, by picking a color from the Pick output")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update(NC_NODE | NA_EDITED, "rna_NodeCryptomatte_update_add");

  srna.add_float_array("remove", 3, PROP_COLOR)
      .sdna("runtime.remove")
      .range(-FLT_MAX, FLT_MAX)
      .label("Remove")
      .description("Remove object or material from matte, by picking a color from the Pick output")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update(NC_NODE | NA_EDITED, "rna_NodeCryptomatte_update_remove");
}

static void def_cmp_cryptomatte_legacy(BlenderRNA *brna, rna::StructBuilder srna)
{
  srna.sdna_from("NodeCryptomatte", "storage");
  def_cmp_cryptomatte_common(brna, srna);
}

static void def_cmp_cryptomatte(BlenderRNA *brna, rna::StructBuilder srna)
{
  static const EnumPropertyItem cryptomatte_source_items[] = {
      {CMP_NODE_CRYPTOMATTE_SOURCE_RENDER,
       "RENDER",
       0,
       "Render",
       "Use Cryptomatte passes from a render"},
      {CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE,
       "IMAGE",
       0,
       "Image",
       "Use Cryptomatte passes from an image"},
      {0, nullptr, 0, nullptr, nullptr}};

  srna.add_enum("source")
      .sdna("custom1")
      .items(cryptomatte_source_items)
      .funcs(nullptr, "rna_NodeCryptomatte_source_set")
      .label("Source")
      .description("Where the Cryptomatte passes are loaded from")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.add_pointer("scene")
      .funcs("rna_NodeCryptomatte_scene_get", "rna_NodeCryptomatte_scene_set")
      .struct_type("Scene")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Scene")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.add_pointer("image")
      .funcs("rna_NodeCryptomatte_image_get",
             "rna_NodeCryptomatte_image_set",
             nullptr,
             "rna_NodeCryptomatte_image_poll")
      .struct_type("Image")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Image")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.sdna_from("NodeCryptomatte", "storage");
  def_cmp_cryptomatte_common(brna, srna);

  srna.add_enum("layer_name")
      .items(node_cryptomatte_layer_name_items)
      .funcs("rna_NodeCryptomatte_layer_name_get",
             "rna_NodeCryptomatte_layer_name_set",
             "rna_NodeCryptomatte_layer_name_itemf")
      .label("Cryptomatte Layer")
      .description("What Cryptomatte layer is used")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_collection("entries")
      .sdna("entries")
      .struct_type("CryptomatteEntry")
      .label("Mattes")
      .editable(false);

  /* Included here instead of defining image_user as a property of the node,
   * see def_cmp_image for details.
   * As mentioned in DNA_node_types.h, iuser is the first member of the Cryptomatte
   * storage type, so we can cast node->storage to ImageUser.
   * That is required since we can't define the properties from storage->iuser directly... */
  srna.sdna_from("ImageUser", "storage");
  def_node_image_user(brna, srna);
}

void RNA_def_nodes_compositor(BlenderRNA *brna)
{
  const auto define = [&](const char *base_name,
                          const char *struct_name,
                          void (*func)(BlenderRNA *, rna::StructBuilder) = nullptr) {
    StructRNA *srna = define_specific_node(brna, struct_name, base_name);
    if (func) {
      func(brna, srna);
    }
  };

  /* clang-format off */

  define("CompositorNode", "CompositorNodeAlphaOver");
  define("CompositorNode", "CompositorNodeAntiAliasing");
  define("CompositorNode", "CompositorNodeBilateralblur");
  define("CompositorNode", "CompositorNodeBlankImage");
  define("CompositorNode", "CompositorNodeBlur");
  define("CompositorNode", "CompositorNodeBokehBlur");
  define("CompositorNode", "CompositorNodeBokehImage");
  define("CompositorNode", "CompositorNodeBoxMask");
  define("CompositorNode", "CompositorNodeBrightContrast");
  define("CompositorNode", "CompositorNodeChannelMatte");
  define("CompositorNode", "CompositorNodeChromaMatte");
  define("CompositorNode", "CompositorNodeColorBalance", def_cmp_colorbalance);
  define("CompositorNode", "CompositorNodeColorCorrection");
  define("CompositorNode", "CompositorNodeColorMatte");
  define("CompositorNode", "CompositorNodeColorSpill");
  define("CompositorNode", "CompositorNodeConvolve");
  define("CompositorNode", "CompositorNodeCombineColor", def_cmp_combsep_color);
  define("CompositorNode", "CompositorNodeConvertColorSpace", def_cmp_convert_color_space);
  define("CompositorNode", "CompositorNodeConvertToDisplay", def_cmp_convert_to_display);
  define("CompositorNode", "CompositorNodeCornerPin");
  define("CompositorNode", "CompositorNodeCrop");
  define("CompositorNode", "CompositorNodeCryptomatte", def_cmp_cryptomatte_legacy);
  define("CompositorNode", "CompositorNodeCryptomatteV2", def_cmp_cryptomatte);
  define("CompositorNode", "CompositorNodeCurveRGB", def_rgb_curve);
  define("CompositorNode", "CompositorNodeDBlur");
  define("CompositorNode", "CompositorNodeDefocus", def_cmp_defocus);
  define("CompositorNode", "CompositorNodeDenoise");
  define("CompositorNode", "CompositorNodeDespeckle");
  define("CompositorNode", "CompositorNodeDiffMatte");
  define("CompositorNode", "CompositorNodeDilateErode");
  define("CompositorNode", "CompositorNodeDisplace");
  define("CompositorNode", "CompositorNodeDistanceMatte");
  define("CompositorNode", "CompositorNodeDoubleEdgeMask");
  define("CompositorNode", "CompositorNodeEllipseMask");
  define("CompositorNode", "CompositorNodeExposure");
  define("CompositorNode", "CompositorNodeFilter");
  define("CompositorNode", "CompositorNodeFlip");
  define("CompositorNode", "CompositorNodeGamma");
  define("CompositorNode", "CompositorNodeGlare");
  define("CompositorNode", "CompositorNodeHueCorrect", def_cmp_huecorrect);
  define("CompositorNode", "CompositorNodeHueSat");
  define("CompositorNode", "CompositorNodeIDMask");
  define("CompositorNode", "CompositorNodeImage", def_cmp_image);
  define("CompositorNode", "CompositorNodeImageCoordinates");
  define("CompositorNode", "CompositorNodeImageInfo");
  define("CompositorNode", "CompositorNodeInpaint");
  define("CompositorNode", "CompositorNodeInvert");
  define("CompositorNode", "CompositorNodeKeying");
  define("CompositorNode", "CompositorNodeKeyingScreen", def_cmp_keyingscreen);
  define("CompositorNode", "CompositorNodeKuwahara");
  define("CompositorNode", "CompositorNodeLensdist");
  define("CompositorNode", "CompositorNodeLevels");
  define("CompositorNode", "CompositorNodeLumaMatte");
  define("CompositorNode", "CompositorNodeMapUV");
  define("CompositorNode", "CompositorNodeMask", def_cmp_mask);
  define("CompositorNode", "CompositorNodeMovieClip", def_cmp_movieclip);
  define("CompositorNode", "CompositorNodeMovieDistortion", def_cmp_moviedistortion);
  define("CompositorNode", "CompositorNodeNormal");
  define("CompositorNode", "CompositorNodeNormalize");
  define("CompositorNode", "CompositorNodeOutputFile", def_cmp_file_output);
  define("CompositorNode", "CompositorNodePixelate");
  define("CompositorNode", "CompositorNodePlaneTrackDeform", def_cmp_planetrackdeform);
  define("CompositorNode", "CompositorNodePosterize");
  define("CompositorNode", "CompositorNodePremulKey");
  define("CompositorNode", "CompositorNodeRelativeToPixel");
  define("CompositorNode", "CompositorNodeRGB");
  define("CompositorNode", "CompositorNodeRGBToBW");
  define("CompositorNode", "CompositorNodeRLayers", def_cmp_render_layers);
  define("CompositorNode", "CompositorNodeRotate");
  define("CompositorNode", "CompositorNodeScale");
  define("CompositorNode", "CompositorNodeSceneTime");
  define("CompositorNode", "CompositorNodeSeparateColor", def_cmp_combsep_color);
  define("CompositorNode", "CompositorNodeSetAlpha");
  define("CompositorNode", "CompositorNodeMaskToSDF");
  define("CompositorNode", "CompositorNodeSplit");
  define("CompositorNode", "CompositorNodeStabilize", def_cmp_stabilize2d);
  define("CompositorNode", "CompositorNodeSequencerStripInfo");
  define("CompositorNode", "CompositorNodeStringToImage");
  define("CompositorNode", "CompositorNodeSwitch");
  define("CompositorNode", "CompositorNodeSwitchView");
  define("CompositorNode", "CompositorNodeTime", def_time);
  define("CompositorNode", "CompositorNodeTonemap");
  define("CompositorNode", "CompositorNodeTrackPos", def_cmp_trackpos);
  define("CompositorNode", "CompositorNodeTransform");
  define("CompositorNode", "CompositorNodeTranslate");
  define("CompositorNode", "CompositorNodeVecBlur");
  define("CompositorNode", "CompositorNodeViewer", def_cmp_viewer);
  define("CompositorNode", "CompositorNodeZcombine");
  define("CompositorNode", "CompositorNodeGroup", def_group);

  /* clang-format on */
}

}  // namespace blender

#endif
