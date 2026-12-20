# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""
Tests for multi-layer images.

./blender.bin --background --factory-startup --python tests/python/bl_image_multilayer.py -- --verbose
"""

__all__ = (
    "main",
)

import argparse
import os
import sys
import tempfile
import unittest

import numpy as np
import OpenImageIO as oiio

import bpy

SIZE = 4

# Directory with multi-layer EXR files from bug reports, see `generate.sh` there.
TEST_DIR = None


def exr_spec(name, channel_names, view=None, metadata=None, pixel_format="float"):
    spec = oiio.ImageSpec(SIZE, SIZE, len(channel_names), pixel_format)
    spec.channelnames = channel_names
    spec.attribute("compression", "zip")
    spec.attribute("oiio:subimagename", name)
    if view:
        # Views stored in separate parts, like Blender writes them.
        spec.attribute("view", view)
    for key, value in (metadata or {}).items():
        spec.attribute(key, value)
    return spec


def write_exr(filepath, passes, single_part=False, metadata=None, half_passes=()):
    """
    Write an EXR file with constant pixel values.

    :arg passes: Tuples of (layer, pass, channel_ids, values) or
       (layer, pass, channel_ids, values, view), in file order.
    :arg single_part: Write all channels interleaved in one part, instead of a part for each pass.
    :arg metadata: String attributes to add to the header of every part.
    :arg half_passes: Names like `A.Combined` of passes to write as half float.
    """
    specs = []
    pixels = []
    for layer, pass_name, channel_ids, values, *view in passes:
        name = (layer + "." + pass_name) if layer else pass_name
        channel_names = tuple(name + "." + channel_id for channel_id in channel_ids)
        pixel_format = "half" if name in half_passes else "float"
        if view:
            name += "." + view[0]
        specs.append(exr_spec(name, channel_names, *view, metadata=metadata, pixel_format=pixel_format))
        pixels.append(np.tile(np.array(values, dtype=np.float32), (SIZE, SIZE, 1)))

    if single_part:
        channel_names = sum((spec.channelnames for spec in specs), ())
        specs = [exr_spec("", channel_names, metadata=metadata)]
        pixels = [np.concatenate(pixels, axis=2)]

    output = oiio.ImageOutput.create(filepath)
    if not output.open(filepath, specs):
        raise IOError(oiio.geterror())
    for i, (spec, part_pixels) in enumerate(zip(specs, pixels)):
        if i > 0 and not output.open(filepath, spec, "AppendSubimage"):
            raise IOError(output.geterror())
        if not output.write_image(part_pixels):
            raise IOError(output.geterror())
    output.close()


def write_image(filepath, values):
    """Write a single layer RGBA image with constant pixel values."""
    output = oiio.ImageOutput.create(filepath)
    if not output.open(filepath, oiio.ImageSpec(SIZE, SIZE, len(values), "float")):
        raise IOError(oiio.geterror())
    output.write_image(np.tile(np.array(values, dtype=np.float32), (SIZE, SIZE, 1)))
    output.close()


def read_exr(filepath):
    """
    Map of channel name to its first pixel value, for all parts of an image file. Channels of
    parts with a view are prefixed with it, e.g. `left/A.Combined.R`.
    """
    result = {}
    image_input = oiio.ImageInput.open(filepath)
    subimage = 0
    while image_input.seek_subimage(subimage, 0):
        spec = image_input.spec()
        view = spec.getattribute("view")
        pixels = image_input.read_image(subimage, 0, 0, spec.nchannels, "float")
        for channel, name in enumerate(spec.channelnames):
            result[(view + "/" + name) if view else name] = float(pixels[0, 0, channel])
        subimage += 1
    image_input.close()
    return result


def read_exr_formats(filepath):
    """Map of channel name to its pixel format, like "half" or "float"."""
    result = {}
    image_input = oiio.ImageInput.open(filepath)
    subimage = 0
    while image_input.seek_subimage(subimage, 0):
        spec = image_input.spec()
        for channel, name in enumerate(spec.channelnames):
            result[name] = str(spec.channelformat(channel))
        subimage += 1
    image_input.close()
    return result


def read_pixels(filepath):
    """Pixels of the first part of an image file, as array of rows top to bottom."""
    image_input = oiio.ImageInput.open(filepath)
    pixels = image_input.read_image("float")
    image_input.close()
    return pixels


def srgb_from_linear(value):
    if value <= 0.0031308:
        return value * 12.92
    return 1.055 * value ** (1.0 / 2.4) - 0.055


def image_layers(image):
    return [(layer.name, [(p.name, p.channels, p.channel_ids) for p in layer.passes])
            for layer in image.layers]


class MultilayerTest(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.temp_dir = tempfile.TemporaryDirectory()

    def tearDown(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.temp_dir.cleanup()

    def filepath(self, name):
        return os.path.join(self.temp_dir.name, name)

    def texture(self, image):
        texture = bpy.data.textures.new("Texture", 'IMAGE')
        texture.image = image
        return texture

    def assertPixel(self, texture, expected):
        # Image textures evaluate to RGBA, passes with fewer channels are expanded.
        value = tuple(texture.evaluate((0.0, 0.0, 0.0)))
        for channel, expected_value in enumerate(expected):
            self.assertAlmostEqual(value[channel], expected_value, places=5, msg=str(value))


TWO_LAYERS = (
    ("A", "Combined", "RGBA", (0.1, 0.2, 0.3, 1.0)),
    ("A", "Normal", "XYZ", (0.4, 0.5, 0.6)),
    ("B", "Combined", "RGBA", (0.7, 0.8, 0.9, 1.0)),
    ("B", "Depth", "Z", (3.0,)),
)

# RGBA pixels for modifying the default pass of #TWO_LAYERS.
MODIFIED_PIXELS = (0.25, 0.5, 0.75, 1.0) * (SIZE * SIZE)


class ImageLayersTest(MultilayerTest):
    def test_layers_from_header(self):
        filepath = self.filepath("layers.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)

        self.assertEqual(image_layers(image), [
            ("A", [("Combined", 4, "RGBA"), ("Normal", 3, "XYZ")]),
            ("B", [("Combined", 4, "RGBA"), ("Depth", 1, "Z")]),
        ])
        self.assertEqual(image.type, 'MULTILAYER')
        # Only the header was read.
        self.assertFalse(image.has_data)

    def test_pass_order(self):
        # Combined goes first, other passes follow the file order rather than render pass order.
        filepath = self.filepath("order.exr")
        write_exr(filepath, (
            ("A", "Normal", "XYZ", (0.4, 0.5, 0.6)),
            ("A", "Depth", "Z", (3.0,)),
            ("A", "Combined", "RGBA", (0.1, 0.2, 0.3, 1.0)),
        ))
        image = bpy.data.images.load(filepath)

        self.assertEqual([p.name for p in image.layers["A"].passes], ["Combined", "Normal", "Depth"])

    def test_pass_pixels(self):
        for single_part in (False, True):
            with self.subTest(single_part=single_part):
                filepath = self.filepath("pixels_{:d}.exr".format(single_part))
                write_exr(filepath, TWO_LAYERS, single_part=single_part)
                image = bpy.data.images.load(filepath)
                texture = self.texture(image)

                for layer, pass_name, _channel_ids, values in TWO_LAYERS:
                    if len(values) == 1:
                        continue
                    texture.image_user.layer_name = layer
                    texture.image_user.pass_name = pass_name
                    self.assertPixel(texture, values)

                # The image itself shows the default pass.
                self.assertEqual(tuple(round(v, 5) for v in image.pixels[:4]), TWO_LAYERS[0][3])

    def test_assign_without_loading(self):
        filepath = self.filepath("assign.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)
        texture = self.texture(image)

        self.assertEqual(texture.image_user.layer_name, "A")
        self.assertEqual(texture.image_user.pass_name, "Combined")
        self.assertFalse(image.has_data)

    def test_assign_default_pass(self):
        # Without Combined, the default pass is the first in render pass order.
        filepath = self.filepath("default.exr")
        write_exr(filepath, (
            ("A", "Normal", "XYZ", (0.4, 0.5, 0.6)),
            ("A", "Depth", "Z", (3.0,)),
        ))
        texture = self.texture(bpy.data.images.load(filepath))

        self.assertEqual(texture.image_user.pass_name, "Depth")

    def test_missing_pass_name(self):
        filepath = self.filepath("missing.exr")
        write_exr(filepath, TWO_LAYERS)
        texture = self.texture(bpy.data.images.load(filepath))

        texture.image_user.layer_name = "B"
        texture.image_user.pass_name = "Missing"
        self.assertPixel(texture, TWO_LAYERS[2][3])

        texture.image_user.layer_name = "Missing"
        texture.image_user.pass_name = "Combined"
        self.assertPixel(texture, TWO_LAYERS[0][3])

    def test_select_by_name_after_reload(self):
        # Passes added and reordered in the file still select the same pass by name.
        filepath = self.filepath("reload.exr")
        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.1, 0.2, 0.3, 1.0)),
            ("A", "Diffuse", "RGB", (0.3, 0.3, 0.3)),
            ("A", "Glossy", "RGB", (0.6, 0.6, 0.6)),
        ))
        image = bpy.data.images.load(filepath)
        texture = self.texture(image)
        texture.image_user.pass_name = "Glossy"
        self.assertPixel(texture, (0.6, 0.6, 0.6))

        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.1, 0.2, 0.3, 1.0)),
            ("A", "Emit", "RGB", (0.2, 0.2, 0.2)),
            ("A", "Glossy", "RGB", (0.7, 0.7, 0.7)),
            ("A", "Diffuse", "RGB", (0.3, 0.3, 0.3)),
        ))
        image.reload()

        self.assertEqual([p.name for p in image.layers["A"].passes],
                         ["Combined", "Emit", "Glossy", "Diffuse"])
        self.assertEqual(texture.image_user.pass_name, "Glossy")
        self.assertPixel(texture, (0.7, 0.7, 0.7))


class ImageFilesTest(MultilayerTest):
    """Layers and passes of files with channel naming from other software."""

    def setUp(self):
        if TEST_DIR is None:
            self.skipTest("--testdir not specified")
        super().setUp()

    def load(self, name):
        image = bpy.data.images.load(os.path.join(TEST_DIR, name))
        layers = image_layers(image)
        self.assertEqual(image.type, 'MULTILAYER')
        return layers

    def test_part_names(self):
        # Part names without layer are used as pass names, lowercase "xyz" channels as XYZ.
        self.assertEqual(self.load("101227.exr"), [("", [
            ("C", 4, "RGBA"),
            ("albedo", 3, "RGB"),
            ("depth", 1, "Z"),
            ("N", 3, "XYZ"),
        ])])

    def test_two_channels(self):
        self.assertEqual(self.load("xy.exr"), [("", [("Pass", 2, "XY")])])

    def test_unnamed_layer(self):
        # Channels without layer, with RGBA channels as Combined.
        self.assertEqual(self.load("124217.exr"), [("", [
            ("Combined", 4, "RGBA"),
            ("AO", 4, "RGBA"),
            ("ID", 1, "X"),
            ("Depth", 1, "Z"),
            ("crypto_material", 3, "RGB"),
            *[("crypto_material{:02d}".format(i), 4, "RGBA") for i in range(7)],
            ("crypto_object", 3, "RGB"),
            *[("crypto_object{:02d}".format(i), 4, "RGBA") for i in range(7)],
            ("diffuse", 3, "RGB"),
            ("opacity", 3, "RGB"),
            ("specular", 3, "RGB"),
            ("v", 3, "XYZ"),
        ])])


class ImageColorSpaceTest(MultilayerTest):
    def test_load_color_space(self):
        # Color passes are converted from the image color space like single layer images, data
        # passes are not.
        values = (0.2, 0.4, 0.6, 1.0)
        filepath = self.filepath("colorspace.exr")
        write_exr(filepath, (
            ("A", "Combined", "RGBA", values),
            ("A", "Diffuse", "RGB", values[:3]),
            ("A", "Normal", "XYZ", values[:3]),
        ))
        single_filepath = self.filepath("colorspace_single.exr")
        write_image(single_filepath, values)

        single_image = bpy.data.images.load(single_filepath)
        single_image.colorspace_settings.name = "Linear Rec.2020"
        converted = tuple(single_image.pixels[:4])
        self.assertNotAlmostEqual(converted[0], values[0], places=3)

        image = bpy.data.images.load(filepath)
        image.colorspace_settings.name = "Linear Rec.2020"
        texture = self.texture(image)
        for pass_name, expected in (("Combined", converted), ("Diffuse", converted[:3]),
                                    ("Normal", values[:3])):
            with self.subTest(pass_name=pass_name):
                texture.image_user.pass_name = pass_name
                self.assertPixel(texture, expected)


class ImageMultiViewTest(MultilayerTest):
    def write_stereo(self, filepath):
        # Right view first, to test that stereo views are ordered left to right.
        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.9, 0.9, 0.9, 1.0), "right"),
            ("A", "Normal", "XYZ", (0.8, 0.8, 0.8), "right"),
            ("A", "Combined", "RGBA", (0.1, 0.1, 0.1, 1.0), "left"),
            ("A", "Normal", "XYZ", (0.2, 0.2, 0.2), "left"),
        ))
        image = bpy.data.images.load(filepath)
        # Views are read along with the layers.
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA"),
                                                      ("Normal", 3, "XYZ")])])
        return image

    def test_stereo_views(self):
        image = self.write_stereo(self.filepath("stereo.exr"))
        self.assertTrue(image.is_multiview)
        self.assertTrue(image.is_stereo_3d)
        # The image shows the left view.
        self.assertAlmostEqual(image.pixels[0], 0.1, places=5)

    def test_non_stereo_views(self):
        filepath = self.filepath("views.exr")
        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.3, 0.3, 0.3, 1.0), "front"),
            ("A", "Combined", "RGBA", (0.6, 0.6, 0.6, 1.0), "back"),
        ))
        image = bpy.data.images.load(filepath)
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA")])])
        self.assertTrue(image.is_multiview)
        self.assertFalse(image.is_stereo_3d)
        self.assertAlmostEqual(image.pixels[0], 0.3, places=5)

    def test_individual_view_files(self):
        # Views in individual files without view names, as written by Blender renders.
        for suffix, combined, normal in (("_L", 0.1, 0.2), ("_R", 0.9, 0.8)):
            write_exr(self.filepath("views" + suffix + ".exr"), (
                ("A", "Combined", "RGBA", (combined, combined, combined, 1.0)),
                ("A", "Normal", "XYZ", (normal, normal, normal)),
            ))
        scene = bpy.context.scene
        scene.render.use_multiview = True
        image = bpy.data.images.load(self.filepath("views_L.exr"))
        image.use_multiview = True
        image.views_format = 'INDIVIDUAL'
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA"),
                                                      ("Normal", 3, "XYZ")])])
        self.assertTrue(image.is_stereo_3d)

        # Each view reads its own file.
        settings = scene.render.image_settings
        settings.media_type = 'MULTI_LAYER_IMAGE'
        settings.views_format = 'MULTIVIEW'
        saved_filepath = self.filepath("saved.exr")
        image.save_render(saved_filepath, scene=scene)

        saved = read_exr(saved_filepath)
        for view, combined, normal in (("left", 0.1, 0.2), ("right", 0.9, 0.8)):
            self.assertAlmostEqual(saved[view + "/A.Combined.R"], combined, places=5)
            self.assertAlmostEqual(saved[view + "/A.Normal.X"], normal, places=5)

    def test_save(self):
        # All views are saved in one file.
        image = self.write_stereo(self.filepath("stereo.exr"))
        saved_filepath = self.filepath("saved.exr")
        image.save(filepath=saved_filepath, save_copy=True)

        saved = read_exr(saved_filepath)
        for view, combined, normal in (("left", 0.1, 0.2), ("right", 0.9, 0.8)):
            self.assertAlmostEqual(saved[view + "/A.Combined.R"], combined, places=5)
            self.assertAlmostEqual(saved[view + "/A.Normal.X"], normal, places=5)

    def test_save_render_individual_views(self):
        image = self.write_stereo(self.filepath("stereo.exr"))
        scene = bpy.context.scene
        scene.render.use_multiview = True
        settings = scene.render.image_settings
        settings.media_type = 'MULTI_LAYER_IMAGE'
        settings.file_format = 'OPEN_EXR_MULTILAYER'
        settings.views_format = 'INDIVIDUAL'
        image.save_render(self.filepath("views.exr"), scene=scene)

        for suffix, combined, normal in (("_L", 0.1, 0.2), ("_R", 0.9, 0.8)):
            saved = read_exr(self.filepath("views" + suffix + ".exr"))
            self.assertAlmostEqual(saved["A.Combined.R"], combined, places=5)
            self.assertAlmostEqual(saved["A.Normal.X"], normal, places=5)

    def test_save_render_individual_views_png(self):
        image = self.write_stereo(self.filepath("stereo.exr"))
        scene = bpy.context.scene
        scene.render.use_multiview = True
        scene.view_settings.view_transform = 'Standard'
        settings = scene.render.image_settings
        settings.file_format = 'PNG'
        settings.views_format = 'INDIVIDUAL'
        image.save_render(self.filepath("views.png"), scene=scene)

        for suffix, combined in (("_L", 0.1), ("_R", 0.9)):
            pixel = read_pixels(self.filepath("views" + suffix + ".png"))[0, 0]
            self.assertAlmostEqual(pixel[0], srgb_from_linear(combined), delta=1.0 / 255.0)

    def test_save_render_stereo_3d(self):
        image = self.write_stereo(self.filepath("stereo.exr"))
        scene = bpy.context.scene
        scene.render.use_multiview = True
        scene.view_settings.view_transform = 'Standard'
        settings = scene.render.image_settings
        settings.file_format = 'PNG'
        settings.views_format = 'STEREO_3D'
        settings.stereo_3d_format.display_mode = 'SIDEBYSIDE'
        saved_filepath = self.filepath("side_by_side.png")
        image.save_render(saved_filepath, scene=scene)

        # Left view on the left half, right view on the right half.
        pixels = read_pixels(saved_filepath)
        self.assertEqual(pixels.shape[:2], (SIZE, SIZE * 2))
        self.assertAlmostEqual(pixels[0, 0, 0], srgb_from_linear(0.1), delta=1.0 / 255.0)
        self.assertAlmostEqual(pixels[0, -1, 0], srgb_from_linear(0.9), delta=1.0 / 255.0)


class ImageTiledTest(MultilayerTest):
    def test_udim_save(self):
        for tile, value in ((1001, 0.25), (1002, 0.75)):
            write_exr(self.filepath("udim.{:d}.exr".format(tile)), (
                ("A", "Combined", "RGBA", (value, value, value, 1.0)),
                ("A", "Normal", "XYZ", (value, value, value)),
            ))
        bpy.ops.image.open(filepath=self.filepath("udim.1001.exr"),
                           use_udim_detecting=True, relative_path=False)
        image = bpy.data.images[0]
        self.assertEqual(image.source, 'TILED')
        self.assertEqual([tile.number for tile in image.tiles], [1001, 1002])
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA"),
                                                      ("Normal", 3, "XYZ")])])

        # Every tile is saved with all its passes.
        image.save(filepath=self.filepath("saved.<UDIM>.exr"), save_copy=True)
        for tile, value in ((1001, 0.25), (1002, 0.75)):
            saved = read_exr(self.filepath("saved.{:d}.exr".format(tile)))
            self.assertAlmostEqual(saved["A.Combined.R"], value, places=5)
            self.assertAlmostEqual(saved["A.Normal.X"], value, places=5)

        # Also after changing the file path, with passes and tiles not loaded yet read from the
        # original files.
        image.reload()
        self.assertAlmostEqual(image.pixels[0], 0.25, places=5)
        image.filepath_raw = self.filepath("moved.<UDIM>.exr")
        image.save()
        for tile, value in ((1001, 0.25), (1002, 0.75)):
            saved = read_exr(self.filepath("moved.{:d}.exr".format(tile)))
            self.assertAlmostEqual(saved["A.Combined.R"], value, places=5)
            self.assertAlmostEqual(saved["A.Normal.X"], value, places=5)


class ImageSequenceTest(MultilayerTest):
    def test_sequence_frames(self):
        # Layers are built from the first frame, the Normal pass of frame 2 has fewer channels.
        for frame, normal in ((1, (0.5, 0.5, 0.5)), (2, (0.5, 0.5))):
            write_exr(self.filepath("seq_{:04d}.exr".format(frame)), (
                ("A", "Combined", "RGBA", (0.1 * frame, 0.1 * frame, 0.1 * frame, 1.0)),
                ("A", "Normal", "XYZ"[:len(normal)], normal),
            ))
        image = bpy.data.images.load(self.filepath("seq_0001.exr"))
        image.source = 'SEQUENCE'
        texture = self.texture(image)
        texture.image_user.frame_duration = 2

        texture.image_user.frame_current = 1
        texture.image_user.pass_name = "Combined"
        self.assertPixel(texture, (0.1, 0.1, 0.1, 1.0))
        texture.image_user.pass_name = "Normal"
        self.assertPixel(texture, (0.5, 0.5, 0.5))

        texture.image_user.frame_current = 2
        texture.image_user.pass_name = "Combined"
        self.assertPixel(texture, (0.2, 0.2, 0.2, 1.0))
        texture.image_user.pass_name = "Normal"
        self.assertPixel(texture, (0.0, 0.0, 0.0, 0.0))

        self.assertEqual(image_layers(image), [
            ("A", [("Combined", 4, "RGBA"), ("Normal", 3, "XYZ")]),
        ])


class ImageSaveTest(MultilayerTest):
    def test_save(self):
        filepath = self.filepath("save.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)
        self.assertEqual(image.file_format, 'OPEN_EXR_MULTILAYER')

        # Modify the default pass.
        image.pixels.foreach_set(MODIFIED_PIXELS)
        self.assertTrue(image.is_dirty)

        saved_filepath = self.filepath("saved.exr")
        with bpy.context.temp_override(edit_image=image):
            bpy.ops.image.save_as(filepath=saved_filepath, relative_path=False)
        self.assertEqual(image.filepath, saved_filepath)
        self.assertFalse(image.is_dirty)

        saved = read_exr(saved_filepath)
        self.assertEqual(sorted(saved.keys()), sorted(read_exr(filepath).keys()))
        self.assertAlmostEqual(saved["A.Combined.R"], 0.25, places=5)
        self.assertAlmostEqual(saved["A.Normal.X"], 0.4, places=5)
        self.assertAlmostEqual(saved["B.Combined.R"], 0.7, places=5)
        self.assertAlmostEqual(saved["B.Depth.Z"], 3.0, places=5)

    def test_save_color_space(self):
        # Color passes are converted back to the image color space, data passes are not.
        filepath = self.filepath("colorspace.exr")
        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.2, 0.4, 0.6, 1.0)),
            ("A", "Normal", "XYZ", (0.2, 0.4, 0.6)),
        ))
        image = bpy.data.images.load(filepath)
        image.colorspace_settings.name = "Linear Rec.2020"
        # Loaded in scene linear Rec.709.
        self.assertNotAlmostEqual(image.pixels[0], 0.2, places=3)

        saved_filepath = self.filepath("colorspace_saved.exr")
        image.save(filepath=saved_filepath)

        for name, value in read_exr(filepath).items():
            self.assertAlmostEqual(read_exr(saved_filepath)[name], value, places=5, msg=name)

    def test_save_after_filepath_change(self):
        # Passes that were not loaded yet are still read from the original file.
        filepath = self.filepath("original.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)
        self.assertAlmostEqual(image.pixels[0], TWO_LAYERS[0][3][0], places=5)

        saved_filepath = self.filepath("saved.exr")
        image.filepath_raw = saved_filepath
        image.save()

        saved = read_exr(saved_filepath)
        for name, value in read_exr(filepath).items():
            self.assertAlmostEqual(saved[name], value, places=5, msg=name)

    def test_save_half_float(self):
        # Full float color passes are not truncated to half because the default pass is half.
        filepath = self.filepath("half.exr")
        write_exr(filepath, TWO_LAYERS, half_passes=("A.Combined",))
        image = bpy.data.images.load(filepath)

        saved_filepath = self.filepath("half_saved.exr")
        with bpy.context.temp_override(edit_image=image):
            bpy.ops.image.save_as(filepath=saved_filepath, relative_path=False)

        self.assertEqual(read_exr_formats(saved_filepath)["B.Combined.R"], "float")

    def test_save_render_png(self):
        # The default pass is saved with the view transform.
        filepath = self.filepath("png.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)

        scene = bpy.context.scene
        scene.view_settings.view_transform = 'Standard'
        scene.render.image_settings.file_format = 'PNG'
        saved_filepath = self.filepath("saved.png")
        image.save_render(saved_filepath, scene=scene)

        pixel = read_pixels(saved_filepath)[0, 0]
        for channel, value in enumerate(TWO_LAYERS[0][3][:3]):
            self.assertAlmostEqual(pixel[channel], srgb_from_linear(value), delta=1.0 / 255.0)

    def test_save_render_single_layer_exr(self):
        # Only the default pass is saved, as plain RGBA channels.
        filepath = self.filepath("single.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)

        scene = bpy.context.scene
        settings = scene.render.image_settings
        settings.file_format = 'OPEN_EXR'
        settings.color_depth = '32'
        saved_filepath = self.filepath("saved.exr")
        image.save_render(saved_filepath, scene=scene)

        saved = read_exr(saved_filepath)
        self.assertEqual(sorted(saved.keys()), ["A", "B", "G", "R"])
        for channel, value in zip("RGBA", TWO_LAYERS[0][3]):
            self.assertAlmostEqual(saved[channel], value, places=5)


class ImagePackTest(MultilayerTest):
    def test_pack_multiview(self):
        # Packed multi-view EXR is used after reloading the blend file, without the original file.
        filepath = self.filepath("multiview.exr")
        write_exr(filepath, (
            ("A", "Combined", "RGBA", (0.1, 0.1, 0.1, 1.0), "left"),
            ("A", "Combined", "RGBA", (0.9, 0.9, 0.9, 1.0), "right"),
        ))
        image = bpy.data.images.load(filepath)
        image.use_fake_user = True
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA")])])
        self.assertTrue(image.is_multiview)
        image.pack()
        self.assertEqual(len(image.packed_files), 1)

        blend_filepath = self.filepath("multiview.blend")
        bpy.ops.wm.save_as_mainfile(filepath=blend_filepath)
        os.remove(filepath)
        bpy.ops.wm.open_mainfile(filepath=blend_filepath)

        image = bpy.data.images["multiview.exr"]
        self.assertEqual(image_layers(image), [("A", [("Combined", 4, "RGBA")])])
        self.assertAlmostEqual(image.pixels[0], 0.1, places=5)
        self.assertEqual(len(image.packed_files), 1)

    def test_pack_modified(self):
        # Packing modified multi-layer images from memory is not supported, and must keep the
        # existing packed file.
        filepath = self.filepath("modified.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)
        image.pack()
        packed_size = image.packed_file.size

        image.pixels.foreach_set(MODIFIED_PIXELS)
        with self.assertRaises(RuntimeError):
            image.pack()

        self.assertEqual(len(image.packed_files), 1)
        self.assertEqual(image.packed_file.size, packed_size)


class CompositorImageNodeTest(MultilayerTest):
    def test_layer_outputs(self):
        filepath = self.filepath("node.exr")
        write_exr(filepath, TWO_LAYERS)
        image = bpy.data.images.load(filepath)

        tree = bpy.data.node_groups.new("Compositor", "CompositorNodeTree")
        node = tree.nodes.new("CompositorNodeImage")
        node.image = image

        def outputs():
            return [output.name for output in node.outputs if output.enabled]

        self.assertEqual(node.layer, "A")
        self.assertEqual(outputs(), ["Combined", "Alpha", "Normal"])

        node.layer = "B"
        self.assertEqual(node.layer, "B")
        self.assertEqual(outputs(), ["Combined", "Alpha", "Depth"])

    def test_cryptomatte_layers(self):
        # Cryptomatte layer names come from the image metadata.
        filepath = self.filepath("cryptomatte.exr")
        write_exr(filepath, (
            ("ViewLayer", "Combined", "RGBA", (0.1, 0.2, 0.3, 1.0)),
            ("ViewLayer", "CryptoObject00", "RGBA", (0.5, 0.5, 0.5, 0.5)),
        ), metadata={
            "cryptomatte/f834d0a/name": "ViewLayer.CryptoObject",
            "cryptomatte/f834d0a/hash": "MurmurHash3_32",
            "cryptomatte/f834d0a/conversion": "uint32_to_float32",
            "cryptomatte/f834d0a/manifest": '{"Cube":"3f800000"}',
        })
        image = bpy.data.images.load(filepath)

        tree = bpy.data.node_groups.new("Compositor", "CompositorNodeTree")
        node = tree.nodes.new("CompositorNodeCryptomatteV2")
        node.source = 'IMAGE'
        node.image = image

        self.assertEqual(node.layer_name, "ViewLayer.CryptoObject")


@unittest.skipUnless(bpy.app.build_options.cycles, "Cycles not available")
class RenderResultTest(MultilayerTest):
    def setUp(self):
        super().setUp()
        scene = bpy.context.scene
        scene.camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
        scene.collection.objects.link(scene.camera)
        scene.render.engine = 'CYCLES'
        scene.cycles.device = 'CPU'
        scene.cycles.samples = 1
        scene.cycles.use_denoising = False
        scene.render.resolution_x = 8
        scene.render.resolution_y = 8
        scene.render.resolution_percentage = 100

    def render_result_passes(self):
        bpy.ops.render.render()
        return image_layers(bpy.data.images["Render Result"])

    def test_render_result_layers(self):
        view_layer = bpy.context.scene.view_layers[0]
        view_layer.use_pass_z = True
        view_layer.use_pass_normal = True

        self.assertEqual(self.render_result_passes(), [(view_layer.name, [
            ("Combined", 4, "RGBA"),
            ("Depth", 1, "Z"),
            ("Normal", 3, "XYZ"),
        ])])

        # Layers follow the passes of the latest render.
        view_layer.use_pass_normal = False
        view_layer.use_pass_mist = True
        self.assertEqual(self.render_result_passes(), [(view_layer.name, [
            ("Combined", 4, "RGBA"),
            ("Depth", 1, "Z"),
            ("Mist", 1, "Z"),
        ])])

    def test_save_stereo_render(self):
        # Save a stereo render as multi-view, multi-layer EXR and load it again.
        scene = bpy.context.scene
        scene.render.use_multiview = True
        view_layer = scene.view_layers[0]
        view_layer.use_pass_z = True
        expected_layers = [(view_layer.name, [("Combined", 4, "RGBA"), ("Depth", 1, "Z")])]

        render_result = bpy.data.images["Render Result"]
        self.assertEqual(self.render_result_passes(), expected_layers)
        self.assertTrue(render_result.is_stereo_3d)

        settings = scene.render.image_settings
        settings.media_type = 'MULTI_LAYER_IMAGE'
        settings.file_format = 'OPEN_EXR_MULTILAYER'
        settings.views_format = 'MULTIVIEW'
        filepath = self.filepath("render.exr")
        render_result.save_render(filepath, scene=scene)

        self.assertEqual(sorted(read_exr(filepath).keys()), sorted(
            view + "/" + view_layer.name + "." + channel
            for view in ("left", "right")
            for channel in ("Combined.R", "Combined.G", "Combined.B", "Combined.A", "Depth.Z")
        ))

        image = bpy.data.images.load(filepath)
        self.assertEqual(image_layers(image), expected_layers)
        self.assertTrue(image.is_stereo_3d)


def main():
    global TEST_DIR

    # Run unit-tests without the Blender arguments.
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser()
    parser.add_argument("--testdir", help="Directory with multi-layer EXR test files")
    args, argv = parser.parse_known_args(argv)
    TEST_DIR = args.testdir

    unittest.main(argv=[sys.argv[0]] + argv)


if __name__ == "__main__":
    main()
