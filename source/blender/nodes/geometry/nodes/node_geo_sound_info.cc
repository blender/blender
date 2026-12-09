/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_sound.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_sound_info_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Sound>("Sound"_ustr)
      .optional_label()
      .description("Sound file to collect information from");
  b.add_output<decl::Float>("Duration"_ustr)
      .subtype(PROP_TIME_ABSOLUTE)
      .description("The duration of the sound file in seconds");
  b.add_output<decl::Int>("Sample Rate"_ustr).description("The sample rate of the sound file");
}

static void node_geo_exec(GeoNodeExecParams params)
{
  bSound *sound = params.extract_input<bSound *>("Sound"_ustr);
  if (!sound) {
    params.set_default_remaining_outputs();
    return;
  }

  const std::optional<SoundInfo> sound_info = bke::sound_info_get_cached(*sound);

  if (!sound_info) {
    params.set_default_remaining_outputs();
    return;
  }

  const float duration = sound_info->length < 0.0f ? 0.0f : sound_info->length;

  params.set_output("Duration"_ustr, duration);
  params.set_output("Sample Rate"_ustr, sound_info->specs.samplerate);
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(&ntype, "GeometryNodeSoundInfo"_ustr);
  ntype.ui_name = "Sound Info";
  ntype.ui_description = "Retrieve information about a sound file";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.default_width = bke::NodeWidth::_180;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_sound_info_cc
