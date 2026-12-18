# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later */
"""
blender -b --factory-startup --python tests/python/sculpt_paint/texture_paint_brushes_test.py -- --testdir tests/files/mesh_paint/
"""

__all__ = (
    "main",
)

import enum
import math
import os
import pathlib
import unittest
import sys

import bpy

sys.path.append(os.path.dirname(os.path.realpath(__file__)))
from modules.test_helpers import set_view3d_context_override, generate_stroke, generate_monkey, BackendType

args = None


@enum.unique
class DataType(enum.Enum):
    BYTE = 0
    FLOAT = 1


def get_image_data(image_name):
    return list(bpy.data.images[image_name].pixels)


class ExperimentalBrushTests(unittest.TestCase):
    """
    Test that none of the included brushes create NaN or inf valued pixels
    """

    def _initialize(self, data_type: DataType, generated_type='BLANK'):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.context.preferences.experimental.use_3d_texture_paint = True
        bpy.ops.ed.undo_push()
        generate_monkey(BackendType.MESH)
        bpy.ops.paint.texture_paint_toggle()

        bpy.ops.paint.add_texture_paint_slot(
            type='BASE_COLOR',
            slot_type='IMAGE',
            name="Base_Color",
            color=(
                1.0,
                1.0,
                1.0,
                1.0),
            width=512,
            height=512,
            alpha=True,
            generated_type=generated_type,
            float=data_type == DataType.FLOAT)

    def _activate_brush(self, brush):
        result = bpy.ops.brush.asset_activate(
            asset_library_type='ESSENTIALS',
            relative_asset_identifier='brushes/essentials_brushes-mesh_texture.blend/Brush/{}'.format(brush))
        self.assertEqual({'FINISHED'}, result)

    def _check_paint_stroke(self, image_name="Base_Color"):
        initial_data = get_image_data(image_name=image_name)

        context_override = bpy.context.copy()
        set_view3d_context_override(context_override)
        with bpy.context.temp_override(**context_override):
            bpy.ops.paint.image_paint(stroke=generate_stroke(context_override), override_location=True)

        new_data = get_image_data(image_name=image_name)

        # Note, depending on if the tests are run with asserts enabled or not, the test may fail before this point
        # inside blender itself.
        all_valid = all([not math.isinf(channel) and not math.isnan(channel) for channel in new_data])
        any_different = any([orig != new for (orig, new) in zip(initial_data, new_data)])
        self.assertTrue(all_valid, "All color components should be rational values")
        self.assertTrue(any_different, "At least one color component should be different from its original value")

    @unittest.skipIf(bpy.app.version_cycle != 'alpha', "Experimental features are only testable in alpha")
    def test_paint_hard_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

    @unittest.skipIf(bpy.app.version_cycle != 'alpha', "Experimental features are only testable in alpha")
    def test_smear_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Smear")
                self._check_paint_stroke()

    @unittest.skipIf(bpy.app.version_cycle != 'alpha', "Experimental features are only testable in alpha")
    def test_mask_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                mask_image = bpy.data.images.new("Mask", 512, 512, float_buffer=data_type == DataType.FLOAT)
                bpy.context.scene.tool_settings.image_paint.stencil_image = mask_image
                self._activate_brush("Mask")
                self._check_paint_stroke(image_name="Mask")

    @unittest.skipIf(bpy.app.version_cycle != 'alpha', "Experimental features are only testable in alpha")
    def test_clone_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, generated_type='COLOR_GRID')
                self._activate_brush("Clone")
                self._check_paint_stroke()


# TODO: Rename this once the 3d texture paint project goes out of experimental.
class ExperimentalDrawAccumulateTests(unittest.TestCase):
    """
    Test the Draw brush with and without "Accumulate". Without it, the brush strength limits the
    opacity of a whole stroke. Paints white over a black image.
    """

    STRENGTH = 0.5
    TOLERANCE = 0.01
    WHITE = (1.0, 1.0, 1.0)

    def _initialize(
            self,
            data_type: DataType,
            use_accumulate: bool,
            color: tuple = WHITE,
            blend_mode: str = 'MIX',
            strength: float = STRENGTH):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.context.preferences.experimental.use_3d_texture_paint = True
        bpy.ops.ed.undo_push()
        generate_monkey(BackendType.MESH)
        bpy.ops.paint.texture_paint_toggle()

        bpy.ops.paint.add_texture_paint_slot(
            type='BASE_COLOR',
            slot_type='IMAGE',
            name="Base_Color",
            color=(0.0, 0.0, 0.0, 1.0),
            width=512,
            height=512,
            alpha=True,
            generated_type='BLANK',
            float=data_type == DataType.FLOAT)

        self.data_type = data_type

        result = bpy.ops.brush.asset_activate(
            asset_library_type='ESSENTIALS',
            relative_asset_identifier='brushes/essentials_brushes-mesh_texture.blend/Brush/Paint Hard')
        self.assertEqual({'FINISHED'}, result)

        paint_settings = bpy.context.tool_settings.image_paint
        brush = paint_settings.brush
        brush.use_accumulate = use_accumulate
        brush.blend = blend_mode
        brush.use_pressure_strength = False
        brush.use_unified_strength = False
        brush.strength = strength
        brush.use_unified_color = False
        brush.color = color
        paint_settings.unified_paint_settings.color = color

    def _get_rgb(self):
        # Get the scene linear RGB values of the image as a flat array.
        import numpy as np
        image = bpy.data.images["Base_Color"]
        pixels = np.empty(len(image.pixels), dtype=np.float32)
        image.pixels.foreach_get(pixels)
        rgb = pixels.reshape(-1, 4)[:, :3].ravel()
        if self.data_type == DataType.BYTE:
            # Convert from srgb to linear
            rgb = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
        return rgb

    def _paint(self, stroke_fn=None):
        context_override = bpy.context.copy()
        set_view3d_context_override(context_override)
        with bpy.context.temp_override(**context_override):
            stroke = stroke_fn(context_override) if stroke_fn else generate_stroke(context_override)
            result = bpy.ops.paint.image_paint(stroke=stroke, override_location=True)
        self.assertEqual({'FINISHED'}, result)
        return self._get_rgb()

    def _assert_limited_by_strength(self, rgb):
        self.assertLessEqual(rgb.max(), self.STRENGTH + self.TOLERANCE,
                             "No pixel value should exceed the brush strength")
        self.assertGreaterEqual(rgb.max(), self.STRENGTH - self.TOLERANCE,
                                "The stroke should reach the brush strength")

    def _assert_exceeds_strength(self, rgb):
        self.assertGreater(rgb.max(), self.STRENGTH + 0.1,
                           "Overlapping dabs should paint values above the brush strength")

    def test_draw_non_accumulate_limits_stroke_opacity(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, use_accumulate=False)
                self._assert_limited_by_strength(self._paint())

    def test_draw_accumulate_exceeds_strength(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, use_accumulate=True)
                self._assert_exceeds_strength(self._paint())

    def test_non_accumulate_add_mode_caps_color_value(self):
        import numpy as np
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, use_accumulate=False, color=(0.5, 0.5, 0.5), blend_mode='ADD')
                bpy.context.tool_settings.image_paint.brush.curve_distance_falloff_preset = 'CONSTANT'
                results = self._paint()
                self.assertTrue(np.all(results <= 0.5), "No pixel should exceed color value")

    def test_accumulate_add_mode_exceeds_color_value(self):
        import numpy as np
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, use_accumulate=True, color=(0.5, 0.5, 0.5), blend_mode='ADD')
                bpy.context.tool_settings.image_paint.brush.curve_distance_falloff_preset = 'CONSTANT'
                results = self._paint()
                self.assertTrue(np.any(results == 1.0), "Some pixels should reach full color values")

    def test_draw_non_accumulate_separate_strokes_stack(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type, use_accumulate=False)
                self._assert_limited_by_strength(self._paint())
                self._assert_exceeds_strength(self._paint())

    def test_draw_full_strength_matches_accumulate(self):
        import numpy as np
        for data_type in DataType:
            with self.subTest(data_type):
                results = {}
                for use_accumulate in (True, False):
                    self._initialize(data_type, use_accumulate=use_accumulate, strength=1.0)
                    # Constant falloff, so every painted pixel is fully painted in both modes.
                    bpy.context.tool_settings.image_paint.brush.curve_distance_falloff_preset = 'CONSTANT'
                    results[use_accumulate] = self._paint()

                self.assertGreater(results[True].max(), 1.0 - self.TOLERANCE, "The stroke should paint pixels")
                self.assertTrue(np.allclose(results[True], results[False], atol=self.TOLERANCE),
                                "With full strength, both modes should paint the same values")


class BrushTests(unittest.TestCase):
    """
    Test that none of the included brushes create NaN or inf valued pixels
    """

    def _initialize(self, data_type: DataType):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.context.preferences.experimental.use_3d_texture_paint = False
        bpy.ops.ed.undo_push()
        generate_monkey(BackendType.MESH)
        bpy.ops.paint.texture_paint_toggle()

        bpy.ops.paint.add_texture_paint_slot(
            type='BASE_COLOR',
            slot_type='IMAGE',
            name="Base_Color",
            color=(
                1.0,
                1.0,
                1.0,
                1.0),
            width=512,
            height=512,
            alpha=True,
            generated_type='BLANK',
            float=data_type == DataType.FLOAT)

    def _activate_brush(self, brush):
        result = bpy.ops.brush.asset_activate(
            asset_library_type='ESSENTIALS',
            relative_asset_identifier='brushes/essentials_brushes-mesh_texture.blend/Brush/{}'.format(brush))
        self.assertEqual({'FINISHED'}, result)

    def _check_paint_stroke(self, image_name="Base_Color"):
        initial_data = get_image_data(image_name=image_name)

        context_override = bpy.context.copy()
        set_view3d_context_override(context_override)
        with bpy.context.temp_override(**context_override):
            bpy.ops.paint.image_paint(stroke=generate_stroke(context_override))

        new_data = get_image_data(image_name=image_name)

        # Note, depending on if the tests are run with asserts enabled or not, the test may fail before this point
        # inside blender itself.
        all_valid = all([not math.isinf(channel) and not math.isnan(channel) for channel in new_data])
        any_different = any([orig != new for (orig, new) in zip(initial_data, new_data)])
        self.assertTrue(all_valid, "All color components should be rational values")
        self.assertTrue(any_different, "At least one color component should be different from its original value")

    def test_airbrush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Airbrush")
                self._check_paint_stroke()

    def test_blur_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Blur")
                self._check_paint_stroke()

    def test_paint_hard_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

    def test_paint_hard_pressure_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard Pressure")
                self._check_paint_stroke()

    def test_paint_soft_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Soft")
                self._check_paint_stroke()

    def test_paint_soft_pressure_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Soft Pressure")
                self._check_paint_stroke()

    def test_smear_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Smear")
                self._check_paint_stroke()

    def test_erase_hard_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Erase Hard")
                self._check_paint_stroke()

    def test_erase_hard_pressure_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Erase Hard Pressure")
                self._check_paint_stroke()

    def test_erase_soft_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Erase Soft")
                self._check_paint_stroke()

    def test_fill_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Fill")
                self._check_paint_stroke()

    def test_mask_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                mask_image = bpy.data.images.new("Mask", 512, 512, float_buffer=data_type == DataType.FLOAT)
                bpy.context.scene.tool_settings.image_paint.stencil_image = mask_image
                self._activate_brush("Mask")
                self._check_paint_stroke(image_name="Mask")

    def test_clone_brush_creates_valid_data(self):
        for data_type in DataType:
            with self.subTest(data_type):
                self._initialize(data_type)
                self._activate_brush("Paint Hard")
                self._check_paint_stroke()

                self._activate_brush("Clone")
                self._check_paint_stroke()


def main():
    global args
    import argparse

    argv = [sys.argv[0]]
    if '--' in sys.argv:
        argv += sys.argv[sys.argv.index('--') + 1:]

    parser = argparse.ArgumentParser()
    parser.add_argument('--testdir', required=True, type=pathlib.Path)

    args, remaining = parser.parse_known_args(argv)

    unittest.main(argv=remaining, verbosity=2)


if __name__ == "__main__":
    main()
