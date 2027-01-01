# SPDX-FileCopyrightText: 2025 Blender Foundation
#
# SPDX-License-Identifier: GPL-2.0-or-later

from bpy.types import Operator

from ..utils.nodes import (
    NWBase,
    nw_check,
    nw_check_selected,
    get_left,
    get_right,
    get_top,
    get_bottom,
)


#### ------------------------------ OPERATORS ------------------------------ ####

class NODE_OT_center_selected(Operator, NWBase):
    """Move selected nodes to the center of the node editor"""
    bl_idname = "node.nw_center_nodes"
    bl_label = "Center Nodes"
    bl_options = {'REGISTER', 'UNDO'}

    @classmethod
    def poll(cls, context):
        return nw_check(cls, context) and nw_check_selected(cls, context)

    def execute(self, context):
        selection = context.selected_nodes

        # Pick outermost selected nodes
        nodes = []
        for node in selection:
            if node.parent and node.parent.select:
                continue
            nodes.append(node)

        left_coords = map(get_left, nodes)
        right_coords = map(get_right, nodes)
        top_coords = map(get_top, nodes)
        bottom_coords = map(get_bottom, nodes)

        mid_x = (min(left_coords) + max(right_coords)) / 2
        mid_y = (max(top_coords) + min(bottom_coords)) / 2

        for node in nodes:
            node.location.x -= mid_x
            node.location.y -= mid_y

        return {'FINISHED'}
