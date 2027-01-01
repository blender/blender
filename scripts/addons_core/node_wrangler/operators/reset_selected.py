# SPDX-FileCopyrightText: 2025 Blender Foundation
#
# SPDX-License-Identifier: GPL-2.0-or-later

from bpy.types import Operator
from bpy.app.translations import pgettext_rpt as rpt_


from ..utils.nodes import (
    nw_check,
    nw_check_selected,
    partition,
    transfer_links,
)

#### ------------------------------ OPERATORS ------------------------------ ####


class NODE_OT_reset_selected(Operator):
    """Revert nodes back to the default state, but keep connections"""
    bl_idname = "node.nw_reset_nodes"
    bl_label = "Reset Nodes"
    bl_options = {'REGISTER', 'UNDO'}

    @classmethod
    def poll(cls, context):
        return (nw_check(cls, context)
                and nw_check_selected(cls, context))

    @staticmethod
    def is_frame_node(node):
        return node.bl_idname == "NodeFrame"

    group_node_types = {"CompositorNodeGroup", "GeometryNodeGroup", "ShaderNodeGroup"}
    # TODO All zone nodes are ignored here for now, because replacing one of the input/output pair breaks the zone.
    # It's possible to handle zones by using the `paired_output` function of an input node
    # and reconstruct the zone using the `pair_with_output` function.
    zone_node_types = {
        "GeometryNodeRepeatInput", "GeometryNodeRepeatOutput", "NodeClosureInput",
        "NodeClosureOutput", "GeometryNodeSimulationInput", "GeometryNodeSimulationOutput",
        "GeometryNodeForeachGeometryElementInput", "GeometryNodeForeachGeometryElementOutput",
    }
    node_ignore = group_node_types | zone_node_types | {"NodeFrame", "NodeReroute"}

    @classmethod
    def is_valid_node(cls, node):
        return node.bl_idname not in cls.node_ignore

    def execute(self, context):
        active_node = context.active_node
        tree = context.space_data.edit_tree
        props_to_copy = ("location", "height", "width", "select", "location_absolute", "parent")

        valid_nodes, invalid_nodes = partition(context.selected_nodes, self.is_valid_node)

        # Check if valid nodes in selection
        if len(valid_nodes) < 1:
            self.report({'ERROR'}, "No valid node(s) in selection")
            return {'CANCELLED'}

        # Report nodes that are not valid
        if invalid_nodes:
            message = rpt_("Ignored {}").format(", ".join(n.name for n in invalid_nodes))
            self.report({'INFO'}, message)

        # Run through all valid nodes
        for node in valid_nodes:
            new_node = tree.nodes.new(node.bl_idname)

            if node == active_node:
                tree.nodes.active = node

            transfer_links(tree, node, new_node)
            for prop in props_to_copy:
                setattr(new_node, prop, getattr(node, prop))

            node_name = node.name
            tree.nodes.remove(node)
            new_node.name = node_name

        message = rpt_("Successfully reset {}").format(", ".join(n.name for n in valid_nodes))
        self.report({'INFO'}, message)
        return {'FINISHED'}
