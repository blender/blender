# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""
This file does not run anything, its methods are accessed for tests by ``run_blender_setup.py``.
"""
import modules.ui_test_utils as ui


# -----------------------------------------------------------------------------
# Utilities


def _view3d_region(window):
    area = ui.get_window_area_by_type(window, 'VIEW_3D')
    return next(region for region in area.regions if region.type == 'WINDOW')


def _view3d_calc_screen_space_location(window, co_world):
    """Window coordinates of a world-space location, for positioning the cursor."""
    from bpy_extras.view3d_utils import location_3d_to_region_2d

    region = _view3d_region(window)
    co = location_3d_to_region_2d(region, region.data, co_world)
    return int(region.x + co[0]), int(region.y + co[1])


def _view3d_context_override(window):
    import bpy
    area = ui.get_window_area_by_type(window, 'VIEW_3D')
    return bpy.context.temp_override(window=window, area=area, region=_view3d_region(window))


def _snapping_setup(e, window):
    """Empty scene holding a single plane, with vertex snapping to edited geometry enabled."""
    import bpy

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    with _view3d_context_override(window):
        bpy.ops.mesh.primitive_plane_add(size=2.0)

    tool_settings = bpy.context.scene.tool_settings
    tool_settings.use_snap = True
    tool_settings.snap_elements = {'VERTEX'}
    tool_settings.snap_target = 'CLOSEST'
    # Snapping to the mesh being edited is what exercises the edit-mode snap path.
    tool_settings.use_snap_edit = True
    yield


def _mesh_edit_verts(window):
    import bmesh
    ob = window.view_layer.objects.active
    bm = bmesh.from_edit_mesh(ob.data)
    bm.verts.ensure_lookup_table()
    return ob, bm


def _mesh_edit_select_single_vert(window, index):
    """Leave only the vertex at the index selected, returning its world-space location."""
    import bmesh

    ob, bm = _mesh_edit_verts(window)
    for vert in bm.verts:
        vert.select = False
    bm.verts[index].select = True
    bm.select_history.add(bm.verts[index])
    bm.select_flush(False)
    bmesh.update_edit_mesh(ob.data)
    return ob.matrix_world @ bm.verts[index].co


def _snap_vert_onto_location(e, window, vert_index, co_world_target):
    """Drag the indexed vertex with the mouse over co_world_target, letting snapping take over."""
    location_src = _mesh_edit_select_single_vert(window, vert_index)
    yield

    src_co = _view3d_calc_screen_space_location(window, location_src)
    dst_co = _view3d_calc_screen_space_location(window, co_world_target)

    e.cursor_position_set(*src_co, move=True)
    yield
    yield e.g()
    # Move in steps. A single jump doesn't give the modal operator a chance to find a snap target,
    # and the transform would then complete unsnapped.
    steps = 8
    for i in range(1, steps + 1):
        factor = i / steps
        e.cursor_position_set(
            int(src_co[0] + (dst_co[0] - src_co[0]) * factor),
            int(src_co[1] + (dst_co[1] - src_co[1]) * factor),
            move=True,
        )
        yield
    yield e.ret()


def _assert_snapped_onto_other_vert(t, window, vert_index):
    """
    The moved vertex must sit exactly on top of another vertex of the same mesh.

    Which one it picks depends on the path the cursor took, so this doesn't assume a particular
    target. Without snapping the vertex moves in the view plane and lands on none of them.
    """
    _ob, bm = _mesh_edit_verts(window)
    moved = bm.verts[vert_index].co.copy()
    others = [vert.co.copy() for i, vert in enumerate(bm.verts) if i != vert_index]
    t.assertTrue(
        any((moved - co).length < 1e-4 for co in others),
        "vertex {:d} at {!r} snapped onto none of {!r}".format(
            vert_index, moved[:], [co[:] for co in others],
        ),
    )
    return moved


# -----------------------------------------------------------------------------
# Tests


def view3d_mesh_edit_snap_to_self():
    """Snap a vertex onto another vertex of the same mesh being edited."""
    from mathutils import Vector
    e, t, window = ui.test_window()

    yield from _snapping_setup(e, window)
    yield e.tab()                       # Edit mode.
    yield

    # The plane's corners are at (+/-1, +/-1, 0), aim at the opposite one.
    yield from _snap_vert_onto_location(e, window, 0, Vector((1.0, 1.0, 0.0)))
    co = _assert_snapped_onto_other_vert(t, window, 0)
    t.assertAlmostEqual(co.z, 0.0, places=4)

    yield e.tab()                       # Object mode.

    # Snapping builds its own copy of the mesh to find the elements that can be snapped to.
    # None of that may reach the mesh being edited.
    mesh = window.view_layer.objects.active.data
    t.assertFalse(any(vert.hide for vert in mesh.vertices))
    t.assertFalse(any(edge.hide for edge in mesh.edges))
    t.assertFalse(any(face.hide for face in mesh.polygons))


def view3d_mesh_edit_snap_to_self_shape_key():
    """As above, but snapping must use the shape being edited rather than the basis."""
    import bpy
    from mathutils import Vector
    e, t, window = ui.test_window()

    yield from _snapping_setup(e, window)

    ob = window.view_layer.objects.active
    with _view3d_context_override(window):
        bpy.ops.object.shape_key_add(from_mix=False)   # Basis.
        bpy.ops.object.shape_key_add(from_mix=False)   # Key 1.
    key_block = ob.data.shape_keys.key_blocks[1]
    # Raise the active shape key values.
    for point in key_block.data:
        point.co = point.co + Vector((0.0, 0.0, 2.0))
    key_block.value = 1.0
    ob.active_shape_key_index = 1
    yield

    yield e.tab()                       # Edit mode.
    yield

    yield from _snap_vert_onto_location(e, window, 0, Vector((1.0, 1.0, 2.0)))
    co = _assert_snapped_onto_other_vert(t, window, 0)
    # The basis is at zero, so this is what tells the two shapes apart.
    t.assertAlmostEqual(co.z, 2.0, places=4)

    yield e.tab()                       # Object mode.


def view3d_mesh_edit_snap_skips_hidden():
    """Hidden geometry must never be a snap target, even when the cursor is right over it."""
    import bmesh
    from mathutils import Vector
    e, t, window = ui.test_window()

    yield from _snapping_setup(e, window)
    yield e.tab()                       # Edit mode.
    yield

    # Hide everything but the vertex that is about to be moved, so the only thing the cursor
    # passes over on its way is hidden and nothing is left to snap to.
    ob, bm = _mesh_edit_verts(window)
    for vert in bm.verts:
        vert.hide_set(vert.index != 0)
    bmesh.update_edit_mesh(ob.data)
    yield

    target = Vector((1.0, 1.0, 0.0))
    yield from _snap_vert_onto_location(e, window, 0, target)

    _ob, bm = _mesh_edit_verts(window)
    moved = bm.verts[0].co.copy()
    t.assertGreater((moved - target).length, 1e-4,
                    "vertex 0 snapped onto the hidden vertex at {!r}".format(target[:]))

    yield e.tab()                       # Object mode.


def view3d_mesh_edit_snap_skips_selection():
    """
    The selection is what's being transformed, so it must not be a snap target.

    If it were a target, nudging a vertex a few pixels would snap it straight back onto
    its own original location and the transform would do nothing at all.
    """
    e, t, window = ui.test_window()

    yield from _snapping_setup(e, window)
    yield e.tab()                       # Edit mode.
    yield

    location_src = _mesh_edit_select_single_vert(window, 0)
    _ob, bm = _mesh_edit_verts(window)
    co_orig = bm.verts[0].co.copy()
    yield

    src_co = _view3d_calc_screen_space_location(window, location_src)
    e.cursor_position_set(*src_co, move=True)
    yield
    yield e.g()
    # Stay close, so the vertex's own original location is well within snapping range while the
    # other three corners of the plane are far outside it.
    for offset in range(1, 9):
        e.cursor_position_set(src_co[0] + offset, src_co[1] + offset, move=True)
        yield
    yield e.ret()

    _ob, bm = _mesh_edit_verts(window)
    moved = bm.verts[0].co.copy()
    t.assertGreater((moved - co_orig).length, 1e-4,
                    "vertex 0 snapped back onto its own original location {!r}".format(
                        co_orig[:]))

    yield e.tab()                       # Object mode.


def view3d_object_snap_skips_child():
    """Translating a parent object should not snap it to the child object."""
    import bpy
    e, t, window = ui.test_window()

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    with _view3d_context_override(window):
        bpy.ops.mesh.primitive_cube_add(size=2.0, location=(0.0, 0.0, 0.0))
        ob_parent = window.view_layer.objects.active

        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0.0, 0.0, 1.0))
        ob_child = window.view_layer.objects.active
        ob_child.parent = ob_parent
        ob_child.select_set(False)

        ob_parent.select_set(True)
        window.view_layer.objects.active = ob_parent

    tool_settings = bpy.context.scene.tool_settings
    tool_settings.use_snap = True
    tool_settings.snap_elements = {'FACE'}
    tool_settings.snap_target = 'CLOSEST'
    yield

    src_co = _view3d_calc_screen_space_location(window, ob_child.matrix_world.translation)
    e.cursor_position_set(*src_co, move=True)
    yield
    yield e.g()
    for offset in range(1, 9):
        e.cursor_position_set(src_co[0] + offset, src_co[1] + offset, move=True)
        yield
    yield e.ret()

    t.assertLess(ob_parent.location.length, 0.5,
                 "Parent object snapped to its child")


def view3d_mesh_edit_snap_to_curve_mesh():
    """Snap a mesh vertex onto a curve object that has a mesh data via Geometry Nodes."""
    import bpy
    from mathutils import Vector
    e, t, window = ui.test_window()

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    with _view3d_context_override(window):
        bpy.ops.curve.primitive_bezier_circle_add(radius=2.0, location=(0.0, 0.0, 0.0))
        ob_curve = window.view_layer.objects.active
        node_group = bpy.data.node_groups.new("FillCurve", 'GeometryNodeTree')
        node_group.interface.new_socket("Geometry", in_out='INPUT', socket_type='NodeSocketGeometry')
        node_group.interface.new_socket("Geometry", in_out='OUTPUT', socket_type='NodeSocketGeometry')
        group_input = node_group.nodes.new('NodeGroupInput')
        group_output = node_group.nodes.new('NodeGroupOutput')
        fill_curve = node_group.nodes.new('GeometryNodeFillCurve')
        node_group.links.new(group_input.outputs["Geometry"], fill_curve.inputs["Curve"])
        node_group.links.new(fill_curve.outputs["Mesh"], group_output.inputs["Geometry"])
        ob_curve.modifiers.new("GeometryNodes", 'NODES').node_group = node_group

        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0.0, 0.0, 0.0))

    tool_settings = bpy.context.scene.tool_settings
    tool_settings.use_snap = True
    tool_settings.snap_elements = {'VERTEX'}
    tool_settings.snap_target = 'CLOSEST'
    yield

    yield e.tab()
    yield

    target_co = Vector((-1.414094, 1.414094, 0.0))
    yield from _snap_vert_onto_location(e, window, 0, target_co)

    _ob, bm = _mesh_edit_verts(window)
    moved = bm.verts[0].co.copy()
    t.assertLess((moved - target_co).length, 1e-4,
                 "Cube vertex did not snap onto the curve vertex")


def view3d_mesh_edit_extrude_rotate_snap_active():
    """
    Test that switching transform modes with the snap target set to active aligns
    the rotated vertex with the target vertex when snapping around the 3D cursor
    See #152542.
    """
    import bpy
    e, t, window = ui.test_window()

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    bpy.ops.mesh.primitive_circle_add(vertices=24, radius=1.0, location=(0.0, 0.0, 0.0))

    tool_settings = bpy.context.scene.tool_settings
    tool_settings.use_snap = False
    tool_settings.snap_elements = {'VERTEX'}
    tool_settings.snap_target = 'ACTIVE'
    tool_settings.transform_pivot_point = 'CURSOR'

    tool_settings.use_snap_rotate = True

    yield e.tab()                       # Edit mode.
    yield

    _mesh_edit_select_single_vert(window, 12)  # Select the 12th vertex
    yield

    # Duplicate the bottom vertex and move it inward toward the center.
    yield e.shift.d()
    yield e.y()
    yield e.text("0.5")
    yield e.ret()
    yield

    _ob, bm = _mesh_edit_verts(window)
    active_vert_index = len(bm.verts) - 1
    src_co = _view3d_calc_screen_space_location(window, bm.verts[active_vert_index].co)

    target_co = bm.verts[0].co.copy()
    dst_co = _view3d_calc_screen_space_location(window, target_co)

    # Start the mouse at the duplicated vertex, extrude it, and switch to Z rotation.
    e.cursor_position_set(*src_co, move=True)
    yield

    yield e.e()
    yield e.r()
    yield e.z()

    # Drag the cursor toward the target vertex at the top of the circle,
    # while holding Ctrl to temporarily enable snapping.
    steps = 8
    for i in range(1, steps + 1):
        factor = i / steps

        if i == steps // 2:
            e.ctrl.press()
            yield

        e.cursor_position_set(
            int(src_co[0] + (dst_co[0] - src_co[0]) * factor),
            int(src_co[1] + (dst_co[1] - src_co[1]) * factor),
            move=True,
        )
        yield

    # Confirm the rotation and release Ctrl.
    yield e.ret()
    e.ctrl.release()
    yield

    # Verify the extruded vertex aligns with the target vertex direction around the cursor.
    _ob, bm = _mesh_edit_verts(window)
    selected_vert = [v for v in bm.verts if v.select]
    moved = selected_vert[0].co.copy()

    moved_dir = moved.normalized()
    target_dir = target_co.normalized()

    t.assertLess((moved_dir - target_dir).length, 1e-4,
                 "Extruded vertex did not align with the target vertex")


def _curves_edit_setup(window):
    """
    Three curves: one partially selected, one unselected and one fully selected.
    Returns the curves and their point positions.
    """
    import bpy

    curves = bpy.data.hair_curves.new("Curves")
    curves.add_curves([3, 2, 2])
    positions = (
        (0.0, 0.0, 0.0), (2.0, 0.0, 0.0), (4.0, 0.0, 0.0),
        (0.0, 2.0, 0.0), (0.0, 4.0, 0.0),
        (4.0, 4.0, 0.0), (6.0, 4.0, 0.0),
    )
    selection = (True, True, False, False, False, True, True)
    curves.attributes.new(".selection", 'BOOLEAN', 'POINT').data.foreach_set("value", selection)

    ob = bpy.data.objects.new("Curves", curves)
    window.scene.collection.objects.link(ob)
    for other in window.view_layer.objects:
        other.select_set(False)
    ob.select_set(True)
    window.view_layer.objects.active = ob
    return curves, positions


def _curves_transform_test(t, window, curves, positions, operator, expected):
    """Run the operator on the original positions and compare the result with the expected results."""
    for point, position in zip(curves.points, positions):
        point.position = position
    with _view3d_context_override(window):
        operator()
    result = [tuple(round(value, 4) for value in point.position) for point in curves.points]
    t.assertEqual(result, list(expected))


def view3d_curves_edit_transform_per_curve():
    """Transforms that depend on which curve each point belongs to."""
    import bpy
    e, t, window = ui.test_window()

    curves, positions = _curves_edit_setup(window)
    with _view3d_context_override(window):
        bpy.ops.object.mode_set(mode='EDIT')
    yield

    # Selected points scale around the mean of the selected points in their curve.
    window.scene.tool_settings.transform_pivot_point = 'INDIVIDUAL_ORIGINS'
    _curves_transform_test(
        t, window, curves, positions,
        lambda: bpy.ops.transform.resize(value=(2.0, 2.0, 2.0)),
        (
            (-1.0, 0.0, 0.0), (3.0, 0.0, 0.0), (4.0, 0.0, 0.0),
            (0.0, 2.0, 0.0), (0.0, 4.0, 0.0),
            (3.0, 4.0, 0.0), (7.0, 4.0, 0.0),
        ),
    )
    yield

    # All points of curves with a selection move, other curves stay in place.
    window.scene.tool_settings.transform_pivot_point = 'MEDIAN_POINT'
    _curves_transform_test(
        t, window, curves, positions,
        lambda: bpy.ops.transform.translate(
            value=(0.0, 0.0, 1.0),
            use_proportional_edit=True,
            use_proportional_connected=True,
            proportional_edit_falloff='CONSTANT',
            proportional_size=100.0,
        ),
        (
            (0.0, 0.0, 1.0), (2.0, 0.0, 1.0), (4.0, 0.0, 1.0),
            (0.0, 2.0, 0.0), (0.0, 4.0, 0.0),
            (4.0, 4.0, 1.0), (6.0, 4.0, 1.0),
        ),
    )
    yield

    with _view3d_context_override(window):
        bpy.ops.object.mode_set(mode='OBJECT')
