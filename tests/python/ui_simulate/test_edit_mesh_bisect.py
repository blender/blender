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


def _window_point(window, factor_x, factor_y):
    """A window-space point at a fraction of the 3D viewport region size."""
    region = _view3d_region(window)
    return (region.x + int(region.width * factor_x), region.y + int(region.height * factor_y))


def _setup_cube_edit_mode(e, window):
    """A single cube in edit mode with everything selected, viewed from the front."""
    import bpy

    yield e.shift.f5()                  # 3D Viewport.
    yield e.ctrl.alt.space()            # Full-screen.
    yield e.a()                         # Select all.
    yield e.delete().ret()              # Delete all.

    with _view3d_context_override(window):
        bpy.ops.mesh.primitive_cube_add(size=2.0)
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='SELECT')
        bpy.ops.view3d.view_axis(type='FRONT')
        bpy.ops.view3d.view_all()
    yield


def _bisect_invoke(e, window):
    """Start the interactive bisect, with the cursor in the middle of the viewport."""
    import bpy

    e.cursor_position_set(*_window_point(window, 0.5, 0.5), move=True)
    yield
    with _view3d_context_override(window):
        bpy.ops.mesh.bisect('INVOKE_DEFAULT')
    yield


def _bisect_drag_horizontal_line(e, window, release):
    """Draw a horizontal cut line through the middle of the viewport."""
    e.cursor_position_set(*_window_point(window, 0.1, 0.5), move=True)
    yield
    e.leftmouse.press()
    yield
    for step in range(1, 9):
        e.cursor_position_set(*_window_point(window, 0.1 + 0.1 * step, 0.5), move=True)
        yield
    if release:
        e.leftmouse.release()
        yield


def _vert_count(window):
    ob = window.view_layer.objects.active
    ob.update_from_editmode()
    return len(ob.data.vertices)


# -----------------------------------------------------------------------------
# Tests


def view3d_mesh_edit_bisect_finish():
    e, t, window = ui.test_window()
    yield from _setup_cube_edit_mode(e, window)
    t.assertEqual(_vert_count(window), 8)

    yield from _bisect_invoke(e, window)
    yield from _bisect_drag_horizontal_line(e, window, release=True)

    t.assertEqual(_vert_count(window), 12, "Bisect should cut the four vertical edges")


def view3d_mesh_edit_bisect_escape():
    e, t, window = ui.test_window()
    yield from _setup_cube_edit_mode(e, window)

    yield from _bisect_invoke(e, window)
    yield from _bisect_drag_horizontal_line(e, window, release=False)
    yield e.esc()
    e.leftmouse.release()
    yield


def view3d_mesh_edit_bisect_reload_while_active():
    """Discard the running gesture without it finishing, through the operator's cancel callback."""
    import bpy

    e, t, window = ui.test_window()
    yield from _setup_cube_edit_mode(e, window)

    yield from _bisect_invoke(e, window)
    yield from _bisect_drag_horizontal_line(e, window, release=False)
    # The window is freed when reading the file, so no more events can be sent through it.
    bpy.ops.wm.read_homefile()
    yield
