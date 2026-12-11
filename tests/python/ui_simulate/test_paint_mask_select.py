# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""
This file does not run anything, its methods are accessed for tests by ``run_blender_setup.py``.
"""
import modules.ui_test_utils as ui


# -----------------------------------------------------------------------------
# Utilities


def _view3d_area(window):
    return ui.get_window_area_by_type(window, 'VIEW_3D')


def _view3d_region(window):
    area = _view3d_area(window)
    return next(region for region in area.regions if region.type == 'WINDOW')


def _view3d_context_override(window):
    import bpy
    return bpy.context.temp_override(
        window=window, area=_view3d_area(window), region=_view3d_region(window))


def _get_region_point(window, factor_x, factor_y):
    """A region-space point at a fraction of the region size."""
    region = _view3d_region(window)
    return (int(region.width * factor_x), int(region.height * factor_y))


def _project_to_region(window, co_local):
    """Where a point of the active object lands in region space."""
    from bpy_extras.view3d_utils import location_3d_to_region_2d

    region = _view3d_region(window)
    ob = window.view_layer.objects.active
    point = location_3d_to_region_2d(region, region.data, ob.matrix_world @ co_local)
    return (int(point[0]), int(point[1]))


def _towards_viewer(window):
    from mathutils import Vector
    return _view3d_region(window).data.view_rotation @ Vector((0.0, 0.0, 1.0))


def _get_front_faces(window, count):
    """The faces whose centers are nearest to the viewer, in that order."""
    ob = window.view_layer.objects.active
    towards_viewer = _towards_viewer(window)
    order = sorted(ob.data.polygons,
                   key=lambda f: (ob.matrix_world @ f.center).dot(towards_viewer),
                   reverse=True)
    return [f.index for f in order[:count]]


def _get_front_verts(window, count):
    """The vertices nearest to the viewer, in that order."""
    ob = window.view_layer.objects.active
    towards_viewer = _towards_viewer(window)
    order = sorted(ob.data.vertices,
                   key=lambda v: (ob.matrix_world @ v.co).dot(towards_viewer),
                   reverse=True)
    return [v.index for v in order[:count]]


def _setup_cube_weight_paint(e, window, mask, use_xray):
    """A single cube in weight paint mode with \a mask selection masking and nothing selected."""
    import bpy

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    with _view3d_context_override(window):
        bpy.ops.mesh.primitive_cube_add(size=2.0)
        bpy.ops.object.mode_set(mode='WEIGHT_PAINT')

    mesh = window.view_layer.objects.active.data
    if mask == 'FACE':
        mesh.use_paint_mask = True
    else:
        mesh.use_paint_mask_vertex = True
    _view3d_area(window).spaces.active.shading.show_xray = use_xray

    with _view3d_context_override(window):
        if mask == 'FACE':
            bpy.ops.paint.face_select_all(action='DESELECT')
        else:
            bpy.ops.paint.vert_select_all(action='DESELECT')
    yield


def _get_selection_counts(window):
    """Selected vertex, edge and face counts."""
    mesh = window.view_layer.objects.active.data
    return (
        sum(v.select for v in mesh.vertices),
        sum(e.select for e in mesh.edges),
        sum(f.select for f in mesh.polygons),
    )


def _select_pick(window, location, **params):
    import bpy
    with _view3d_context_override(window):
        bpy.ops.view3d.select(location=location, **params)
    yield


def _box_select(window, min_point, max_point, mode='SET'):
    import bpy
    with _view3d_context_override(window):
        bpy.ops.view3d.select_box(
            xmin=min_point[0], xmax=max_point[0], ymin=min_point[1], ymax=max_point[1],
            wait_for_input=False, mode=mode,
        )
    yield


# -----------------------------------------------------------------------------
# Tests


def view3d_paint_face_mask_select_pick():
    """Picking a face replaces the selection, and picking nothing clears it."""
    e, t, window = ui.test_window()

    yield from _setup_cube_weight_paint(e, window, 'FACE', use_xray=False)
    mesh = window.view_layer.objects.active.data
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "setup left something selected")

    face_a, face_b = _get_front_faces(window, 2)
    yield from _select_pick(window, _project_to_region(window, mesh.polygons[face_a].center))
    t.assertEqual([f.index for f in mesh.polygons if f.select], [face_a])
    t.assertEqual(_get_selection_counts(window), (4, 4, 1), "face selection did not flush down")

    yield from _select_pick(window, _project_to_region(window, mesh.polygons[face_b].center))
    t.assertEqual([f.index for f in mesh.polygons if f.select], [face_b],
                  "picking another face should replace the selection")

    yield from _select_pick(window, _project_to_region(window, mesh.polygons[face_a].center),
                            extend=True)
    t.assertEqual(sorted(f.index for f in mesh.polygons if f.select), sorted([face_a, face_b]))

    yield from _select_pick(window, _get_region_point(window, 0.02, 0.02), deselect_all=True)
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "picking nothing should deselect")


def view3d_paint_vert_mask_select_pick():
    """Picking a vertex replaces the selection, and picking nothing clears it."""
    e, t, window = ui.test_window()

    # Without X-ray, since picking then finds the nearest vertex at any distance.
    yield from _setup_cube_weight_paint(e, window, 'VERT', use_xray=False)
    mesh = window.view_layer.objects.active.data
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "setup left something selected")

    vert_a, vert_b = _get_front_verts(window, 2)
    yield from _select_pick(window, _project_to_region(window, mesh.vertices[vert_a].co))
    t.assertEqual([v.index for v in mesh.vertices if v.select], [vert_a])

    yield from _select_pick(window, _project_to_region(window, mesh.vertices[vert_b].co))
    t.assertEqual([v.index for v in mesh.vertices if v.select], [vert_b],
                  "picking another vertex should replace the selection")

    yield from _select_pick(window, _project_to_region(window, mesh.vertices[vert_a].co),
                            toggle=True)
    t.assertEqual(sorted(v.index for v in mesh.vertices if v.select), sorted([vert_a, vert_b]))
    t.assertEqual(_get_selection_counts(window)[1], 1, "the edge between them should be selected")

    yield from _select_pick(window, _get_region_point(window, 0.02, 0.02), deselect_all=True)
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "picking nothing should deselect")


def view3d_paint_mask_box_select():
    """Box select replaces the selection in both masking modes, and an empty box clears it."""
    e, t, window = ui.test_window()

    whole = (_get_region_point(window, 0.0, 0.0), _get_region_point(window, 1.0, 1.0))
    empty = (_get_region_point(window, 0.0, 0.0), _get_region_point(window, 0.02, 0.02))

    yield from _setup_cube_weight_paint(e, window, 'FACE', use_xray=True)
    yield from _box_select(window, *whole)
    # Only the faces facing the viewer, the select buffer ignores X-ray here.
    t.assertGreater(_get_selection_counts(window)[2], 0)
    yield from _box_select(window, *empty)
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "an empty box should deselect faces")

    yield from _setup_cube_weight_paint(e, window, 'VERT', use_xray=True)
    yield from _box_select(window, *whole)
    t.assertGreater(_get_selection_counts(window)[0], 0)
    yield from _box_select(window, *empty)
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "an empty box should deselect vertices")


def _get_selected(window, mask):
    mesh = window.view_layer.objects.active.data
    elems = mesh.polygons if mask == 'FACE' else mesh.vertices
    return {elem.index for elem in elems if elem.select}


def _circle_select(window, center, radius, mode='SET'):
    import bpy
    with _view3d_context_override(window):
        bpy.ops.view3d.select_circle(
            x=center[0], y=center[1], radius=radius, wait_for_input=False, mode=mode)
    yield


def _lasso_select(window, points, mode='SET'):
    import bpy
    path = [{"name": "", "loc": point, "time": 0.0} for point in points]
    with _view3d_context_override(window):
        bpy.ops.view3d.select_lasso(path=path, mode=mode)
    yield


def _check_box_select_ops(e, t, window, mask):
    """Every box select mode, compared against set operations on single-box selections."""
    yield from _setup_cube_weight_paint(e, window, mask, use_xray=False)

    left = (_get_region_point(window, 0.0, 0.0), _get_region_point(window, 0.5, 1.0))
    right = (_get_region_point(window, 0.5, 0.0), _get_region_point(window, 1.0, 1.0))
    whole = (_get_region_point(window, 0.0, 0.0), _get_region_point(window, 1.0, 1.0))

    yield from _box_select(window, *left)
    in_left = _get_selected(window, mask)
    yield from _box_select(window, *right)
    in_right = _get_selected(window, mask)
    yield from _box_select(window, *whole)
    in_whole = _get_selected(window, mask)
    t.assertTrue(in_left and in_right, "each half should select something")
    t.assertEqual(in_left | in_right, in_whole)

    yield from _box_select(window, *left)
    yield from _box_select(window, *right, mode='ADD')
    expected = in_left | in_right
    t.assertEqual(_get_selected(window, mask), expected, "ADD")

    yield from _box_select(window, *left, mode='SUB')
    expected -= in_left
    t.assertEqual(_get_selected(window, mask), expected, "SUB")

    yield from _box_select(window, *whole, mode='XOR')
    expected ^= in_whole
    t.assertEqual(_get_selected(window, mask), expected, "XOR")

    yield from _box_select(window, *right, mode='AND')
    expected &= in_right
    t.assertEqual(_get_selected(window, mask), expected, "AND")
    return in_whole


def view3d_paint_mask_box_select_ops():
    """Box select modes in both masking modes, using the select buffer."""
    e, t, window = ui.test_window()
    yield from _check_box_select_ops(e, t, window, 'FACE')
    yield from _check_box_select_ops(e, t, window, 'VERT')


def view3d_paint_mask_circle_lasso_select():
    """Circle and lasso select covering the whole region match a box doing the same."""
    e, t, window = ui.test_window()

    region = _view3d_region(window)
    center = (region.width // 2, region.height // 2)
    radius = max(region.width, region.height)
    corners = [_get_region_point(window, x, y) for x, y in ((0, 0), (1, 0), (1, 1), (0, 1))]
    whole = (corners[0], corners[2])

    for mask in ('FACE', 'VERT'):
        yield from _setup_cube_weight_paint(e, window, mask, use_xray=False)
        yield from _box_select(window, *whole)
        in_whole = _get_selected(window, mask)
        t.assertTrue(in_whole)

        # An empty box clears the selection.
        yield from _box_select(window, corners[0], _get_region_point(window, 0.02, 0.02))
        yield from _circle_select(window, center, radius, mode='SET')
        t.assertEqual(_get_selected(window, mask), in_whole, f"{mask} circle select")
        yield from _circle_select(window, center, radius, mode='SUB')
        t.assertEqual(_get_selected(window, mask), set(), f"{mask} circle deselect")

        yield from _lasso_select(window, corners, mode='SET')
        t.assertEqual(_get_selected(window, mask), in_whole, f"{mask} lasso select")
        yield from _lasso_select(window, corners, mode='SUB')
        t.assertEqual(_get_selected(window, mask), set(), f"{mask} lasso deselect")


def view3d_paint_vert_mask_select_pick_xray():
    """With X-ray, picking reaches occluded vertices, and picking nothing still clears."""
    e, t, window = ui.test_window()

    yield from _setup_cube_weight_paint(e, window, 'VERT', use_xray=True)
    mesh = window.view_layer.objects.active.data

    order = _get_front_verts(window, len(mesh.vertices))
    vert_front, vert_back = order[0], order[-1]
    yield from _select_pick(window, _project_to_region(window, mesh.vertices[vert_back].co))
    t.assertEqual(_get_selected(window, 'VERT'), {vert_back}, "X-ray should reach the back")

    yield from _select_pick(window, _project_to_region(window, mesh.vertices[vert_front].co),
                            toggle=True)
    t.assertEqual(_get_selected(window, 'VERT'), {vert_back, vert_front})

    yield from _select_pick(window, _get_region_point(window, 0.02, 0.02), deselect_all=True)
    t.assertEqual(_get_selection_counts(window), (0, 0, 0), "picking nothing should deselect")
