/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_sound_types.h"

#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_input_sound_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Sound>("Sound"_ustr).custom_draw([](CustomSocketDrawParams &params) {
    params.layout.alignment_set(ui::LayoutAlign::Expand);
    ui::template_id(
        &params.layout, &params.C, &params.node_ptr, "sound", nullptr, "SOUND_OT_open", nullptr);
  });
}

static void node_geo_exec(GeoNodeExecParams params)
{
  bSound *sound = id_cast<bSound *>(params.node().id);
  params.set_output("Sound"_ustr, sound);
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeInputSound"_ustr);
  ntype.ui_name = "Sound";
  ntype.ui_description = "Output a sound";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_input_sound_cc
