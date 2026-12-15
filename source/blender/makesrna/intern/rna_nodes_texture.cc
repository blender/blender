/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_types.hh"

#include "rna_internal.hh"
#include "rna_nodetree_common.hh"

#ifdef RNA_RUNTIME

#  include "BKE_image.hh"

namespace blender {

static void rna_TextureNodeImage_image_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bNode *node = ptr->data_as<bNode>();
  BKE_image_signal(bmain,
                   id_cast<Image *>(node->id),
                   static_cast<ImageUser *>(node->storage),
                   IMA_SIGNAL_USER_NEW_IMAGE);
  rna_Node_update(bmain, scene, ptr);
}

}  // namespace blender

#else

namespace blender {

static void def_texture(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("texture")
      .sdna("id")
      .struct_type("Texture")
      .editable()
      .overridable_library()
      .label("Texture")
      .update(NC_NODE | NA_EDITED, "rna_Node_update_relations");

  srna.add_int("node_output")
      .sdna("custom1")
      .label("Node Output")
      .description("For node-based textures, which output node to use")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_tex_combsep_color(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_enum("mode")
      .sdna("custom1")
      .items(rna_enum_node_combsep_color_items)
      .label("Mode")
      .description("Mode of color processing")
      .update(NC_NODE | NA_EDITED, "rna_Node_socket_update");
}

static void def_tex_output(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.sdna_from("TexNodeOutput", "storage");

  srna.add_string("filepath")
      .sdna("name")
      .label("Output Name")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_tex_image(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_pointer("image")
      .sdna("id")
      .struct_type("Image")
      .editable()
      .overridable_library()
      .label("Image")
      .update(NC_NODE | NA_EDITED, "rna_TextureNodeImage_image_update")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  srna.add_pointer("image_user")
      .sdna("storage")
      .struct_type("ImageUser")
      .label("Image User")
      .description("Parameters defining the image duration, offset and related settings")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

static void def_tex_bricks(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  srna.add_float("offset")
      .sdna("custom3")
      .range(0.0f, 1.0f)
      .default_value(0.5f)
      .label("Offset Amount")
      .description("Determines the brick offset of the various rows")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("offset_frequency")
      .sdna("custom1")
      .range(2, 99)
      .label("Offset Frequency")
      .description("Offset every N rows")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_float("squash")
      .sdna("custom4")
      .range(0.0f, 99.0f)
      .default_value(1.0f)
      .label("Squash Amount")
      .description(
          "Factor to adjust the brick's width for particular rows determined by the Offset "
          "Frequency")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");

  srna.add_int("squash_frequency")
      .sdna("custom2")
      .range(2, 99)
      .label("Squash Frequency")
      .description("Squash every N rows")
      .update(NC_NODE | NA_EDITED, "rna_Node_update");
}

void RNA_def_nodes_texture(BlenderRNA *brna)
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

  define("TextureNode", "TextureNodeAt");
  define("TextureNode", "TextureNodeBricks", def_tex_bricks);
  define("TextureNode", "TextureNodeChecker");
  define("TextureNode", "TextureNodeCombineColor", def_tex_combsep_color);
  define("TextureNode", "TextureNodeCompose");
  define("TextureNode", "TextureNodeCoordinates");
  define("TextureNode", "TextureNodeCurveRGB", def_rgb_curve);
  define("TextureNode", "TextureNodeCurveTime", def_time);
  define("TextureNode", "TextureNodeDecompose");
  define("TextureNode", "TextureNodeDistance");
  define("TextureNode", "TextureNodeHueSaturation");
  define("TextureNode", "TextureNodeImage", def_tex_image);
  define("TextureNode", "TextureNodeInvert");
  define("TextureNode", "TextureNodeMath", def_math);
  define("TextureNode", "TextureNodeMixRGB", def_mix_rgb);
  define("TextureNode", "TextureNodeOutput", def_tex_output);
  define("TextureNode", "TextureNodeRGBToBW");
  define("TextureNode", "TextureNodeRotate");
  define("TextureNode", "TextureNodeScale");
  define("TextureNode", "TextureNodeSeparateColor", def_tex_combsep_color);
  define("TextureNode", "TextureNodeTexBlend");
  define("TextureNode", "TextureNodeTexClouds");
  define("TextureNode", "TextureNodeTexDistNoise");
  define("TextureNode", "TextureNodeTexMagic");
  define("TextureNode", "TextureNodeTexMarble");
  define("TextureNode", "TextureNodeTexMusgrave");
  define("TextureNode", "TextureNodeTexNoise");
  define("TextureNode", "TextureNodeTexStucci");
  define("TextureNode", "TextureNodeTexture", def_texture);
  define("TextureNode", "TextureNodeTexVoronoi");
  define("TextureNode", "TextureNodeTexWood");
  define("TextureNode", "TextureNodeTranslate");
  define("TextureNode", "TextureNodeValToNor");
  define("TextureNode", "TextureNodeValToRGB", def_colorramp);
  define("TextureNode", "TextureNodeViewer");
  define("TextureNode", "TextureNodeGroup", def_group);

  /* clang-format on */
}

}  // namespace blender

#endif
