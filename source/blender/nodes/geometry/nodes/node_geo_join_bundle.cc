/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <fmt/format.h>
#include <fmt/ranges.h>

#include "BKE_list.hh"

#include "NOD_geometry_nodes_bundle.hh"

#include "node_geometry_util.hh"
#include "shader/node_shader_util.hh"

namespace blender::nodes::node_geo_join_bundle {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();
  b.add_input<decl::Bundle>("Bundle"_ustr)
      .multi_input()
      .description(
          "Bundles to join together on the top level for each bundle. When there are duplicates, "
          "only "
          "the first occurrence is used");
  b.add_output<decl::Bundle>("Bundle"_ustr).align_with_previous().propagate_all();
}

static void node_geo_exec(GeoNodeExecParams params)
{
  List<BundlePtr> bundles_list = params.extract_input<List<BundlePtr>>("Bundle"_ustr);

  if (bundles_list.is_empty()) {
    params.set_default_remaining_outputs();
    return;
  }

  MutableSpan<BundlePtr> bundles = bundles_list.ensure_span_for_write();

  BundlePtr output_bundle;
  int bundle_i = 0;
  for (; bundle_i < bundles.size(); bundle_i++) {
    BundlePtr &bundle = bundles[bundle_i];
    if (bundle) {
      output_bundle = std::move(bundle);
      bundle_i++;
      break;
    }
  }
  if (!output_bundle) {
    output_bundle = Bundle::create();
  }
  Bundle &mutable_output_bundle = output_bundle.ensure_mutable_inplace();

  VectorSet<BundleKey> overridden_keys;
  for (; bundle_i < bundles.size(); bundle_i++) {
    BundlePtr &bundle = bundles[bundle_i];
    if (!bundle) {
      continue;
    }
    for (const auto &item : bundle->items()) {
      if (!mutable_output_bundle.add(item.key, item.value)) {
        overridden_keys.add(item.key);
      }
    }
  }

  if (!overridden_keys.is_empty()) {
    std::string message = fmt::format(
        "{}: {}", TIP_("Duplicate keys"), fmt::join(overridden_keys, ", "));
    params.error_message_add(NodeWarningType::Info, std::move(message));
  }

  params.set_output("Bundle"_ustr, output_bundle);
}

static void node_register()
{
  static bke::bNodeType ntype;
  sh_geo_node_type_base(&ntype, "NodeJoinBundle"_ustr);
  ntype.ui_name = "Join Bundle";
  ntype.ui_description = "Join multiple bundles together";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_join_bundle
