/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "NOD_rna_define.hh"

#include "BKE_curves.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_instances.hh"

#include "DNA_mesh_types.h"
#include "DNA_pointcloud_types.h"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "RNA_enum_types.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_attribute_domain_size_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Geometry>("Geometry"_ustr)
      .description(
          "Geometry to get the domain sizes of. Only the root geometry is considered, not nested "
          "instances");
  auto &total_points = b.add_output<decl::Int>("Point Count"_ustr)
                           .make_available([](bNode &node) {
                             node.custom1 = int16_t(GeometryComponent::Type::Mesh);
                           })
                           .available(false);
  auto &total_edges = b.add_output<decl::Int>("Edge Count"_ustr)
                          .make_available([](bNode &node) {
                            node.custom1 = int16_t(GeometryComponent::Type::Mesh);
                          })
                          .available(false);
  auto &total_faces = b.add_output<decl::Int>("Face Count"_ustr)
                          .make_available([](bNode &node) {
                            node.custom1 = int16_t(GeometryComponent::Type::Mesh);
                          })
                          .available(false);
  auto &total_corners = b.add_output<decl::Int>("Face Corner Count"_ustr)
                            .make_available([](bNode &node) {
                              node.custom1 = int16_t(GeometryComponent::Type::Mesh);
                            })
                            .available(false);
  auto &total_curves = b.add_output<decl::Int>("Spline Count"_ustr)
                           .make_available([](bNode &node) {
                             node.custom1 = int16_t(GeometryComponent::Type::Curve);
                           })
                           .available(false);
  auto &total_instances = b.add_output<decl::Int>("Instance Count"_ustr)
                              .make_available([](bNode &node) {
                                node.custom1 = int16_t(GeometryComponent::Type::Instance);
                              })
                              .available(false);
  auto &total_layers = b.add_output<decl::Int>("Layer Count"_ustr)
                           .make_available([](bNode &node) {
                             node.custom1 = int16_t(GeometryComponent::Type::GreasePencil);
                           })
                           .available(false);

  const bNode *node = b.node_or_null();
  if (node != nullptr) {
    switch (GeometryComponent::Type(node->custom1)) {
      case GeometryComponent::Type::Mesh:
        total_points.available(true);
        total_edges.available(true);
        total_faces.available(true);
        total_corners.available(true);
        break;
      case GeometryComponent::Type::Curve:
        total_points.available(true);
        total_curves.available(true);
        break;
      case GeometryComponent::Type::PointCloud:
        total_points.available(true);
        break;
      case GeometryComponent::Type::Instance:
        total_instances.available(true);
        break;
      case GeometryComponent::Type::GreasePencil:
        total_layers.available(true);
        break;
      default:
        break;
    }
  }
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "component", UI_ITEM_NONE, "", ICON_NONE);
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  node->custom1 = int16_t(GeometryComponent::Type::Mesh);
}

static void node_geo_exec(GeoNodeExecParams params)
{
  const GeometryComponent::Type component = GeometryComponent::Type(params.node().custom1);
  const GeometrySet geometry_set = params.extract_input<GeometrySet>("Geometry"_ustr);

  switch (component) {
    case GeometryComponent::Type::Mesh: {
      if (const Mesh *mesh = geometry_set.get_mesh()) {
        const AttributeAccessor attributes = mesh->attributes();
        params.set_output("Point Count"_ustr, attributes.domain_size(AttrDomain::Point));
        params.set_output("Edge Count"_ustr, attributes.domain_size(AttrDomain::Edge));
        params.set_output("Face Count"_ustr, attributes.domain_size(AttrDomain::Face));
        params.set_output("Face Corner Count"_ustr, attributes.domain_size(AttrDomain::Corner));
      }
      else {
        params.set_default_remaining_outputs();
      }
      break;
    }
    case GeometryComponent::Type::Curve: {
      if (const Curves *curves_id = geometry_set.get_curves()) {
        const AttributeAccessor attributes = curves_id->geometry.wrap().attributes();
        params.set_output("Point Count"_ustr, attributes.domain_size(AttrDomain::Point));
        params.set_output("Spline Count"_ustr, attributes.domain_size(AttrDomain::Curve));
      }
      else {
        params.set_default_remaining_outputs();
      }
      break;
    }
    case GeometryComponent::Type::PointCloud: {
      if (const PointCloud *pointcloud = geometry_set.get_pointcloud()) {
        const AttributeAccessor attributes = pointcloud->attributes();
        params.set_output("Point Count"_ustr, attributes.domain_size(AttrDomain::Point));
      }
      else {
        params.set_default_remaining_outputs();
      }
      break;
    }
    case GeometryComponent::Type::Instance: {
      if (const bke::Instances *instances = geometry_set.get_instances()) {
        const AttributeAccessor attributes = instances->attributes();
        params.set_output("Instance Count"_ustr, attributes.domain_size(AttrDomain::Instance));
      }
      else {
        params.set_default_remaining_outputs();
      }
      break;
    }
    case GeometryComponent::Type::GreasePencil: {
      if (const GreasePencil *grease_pencil = geometry_set.get_grease_pencil()) {
        const AttributeAccessor attributes = grease_pencil->attributes();
        params.set_output("Layer Count"_ustr, attributes.domain_size(AttrDomain::Layer));
      }
      else {
        params.set_default_remaining_outputs();
      }
      break;
    }
    default:
      params.set_default_remaining_outputs();
      break;
  }
}

static void node_rna(StructRNA *srna)
{
  RNA_def_node_enum(srna,
                    "component",
                    "Component",
                    "",
                    rna_enum_geometry_component_type_items,
                    NOD_inline_enum_accessors(custom1),
                    int(bke::GeometryComponent::Type::Mesh),
                    [](bContext * /*C*/,
                       PointerRNA * /*ptr*/,
                       PropertyRNA * /*prop*/,
                       Vector<EnumPropertyItem> &r_items) -> Span<EnumPropertyItem> {
                      return enum_items_filter(
                          rna_enum_geometry_component_type_items,
                          [](const EnumPropertyItem &item) -> bool {
                            return ELEM(item.value,
                                        int(GeometryComponent::Type::Mesh),
                                        int(GeometryComponent::Type::Curve),
                                        int(GeometryComponent::Type::PointCloud),
                                        int(GeometryComponent::Type::Instance),
                                        int(GeometryComponent::Type::GreasePencil));
                          },
                          r_items);
                    });
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(
      &ntype, "GeometryNodeAttributeDomainSize"_ustr, GEO_NODE_ATTRIBUTE_DOMAIN_SIZE);
  ntype.ui_name = "Domain Size";
  ntype.ui_description = "Retrieve the number of elements in a geometry for each attribute domain";
  ntype.enum_name_legacy = "ATTRIBUTE_DOMAIN_SIZE";
  ntype.nclass = NODE_CLASS_ATTRIBUTE;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  ntype.draw_buttons = node_layout;
  ntype.initfunc = node_init;

  bke::node_register_type(ntype);

  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_attribute_domain_size_cc
