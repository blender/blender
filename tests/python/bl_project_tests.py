# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Tests for projects, written to `project.toml` & read back.

# ./blender.bin -q -b -X -P tests/python/bl_project_tests.py -- --verbose

import os
import sys
import tempfile
import unittest

import bpy


class ProjectTestBase(unittest.TestCase):
    """Create a project to test, in a temporary directory."""

    def setUp(self):
        self._tempdir = tempfile.TemporaryDirectory(prefix="bl_project_")
        self.root = os.path.join(self._tempdir.name, "project")
        self.assertEqual(bpy.ops.project.new(directory=self.root), {'FINISHED'})

    def tearDown(self):
        if bpy.data.project:
            bpy.ops.project.close(use_factory_startup=True)
        self._tempdir.cleanup()

    def config_save(self):
        """Write the project config, returning its text."""
        self.assertEqual(bpy.ops.project.config_save(), {'FINISHED'})
        with open(os.path.join(self.root, ".blender_project", "project.toml"), "rb") as fh:
            # Raises an exception for invalid UTF8.
            return fh.read().decode("utf-8")

    def project_reopen(self):
        """Write the project config & load the project from it."""
        self.config_save()
        # Opening & closing reads the startup file, use the factory startup
        # so the tests don't depend on the user's startup file.
        self.assertEqual(bpy.ops.project.close(use_factory_startup=True), {'FINISHED'})
        self.assertEqual(
            bpy.ops.project.open(directory=self.root, skip_save_check=True, use_factory_startup=True),
            {'FINISHED'},
        )
        project = bpy.data.project
        self.assertIsNotNone(project)
        return project

    def variable_add(self, variable_type, value):
        """Add a project variable set to ``value``, returning it."""
        self.assertEqual(bpy.ops.project.variable_add(variable_type=variable_type), {'FINISHED'})
        var = bpy.data.project.variables[-1]
        var.value = value
        return var


class ProjectTest(ProjectTestBase):

    PATH = "/tmp/Caf\u00e9"

    def test_round_trip(self):
        """Values are written to ``project.toml`` & read back."""
        # NOTE: `ocio_config_path` needs a valid configuration, see `ProjectNonUTF8Test.test_ocio_config_path`.
        bpy.data.project.splash_image_path = self.PATH
        self.variable_add('STRING', self.PATH)
        self.variable_add('FILEPATH', self.PATH)

        project = self.project_reopen()
        self.assertEqual(project.splash_image_path, self.PATH)
        var_str, var_path = project.variables
        self.assertIsInstance(var_str, bpy.types.ProjectVariableString)
        self.assertIsInstance(var_path, bpy.types.ProjectVariableFilepath)
        self.assertEqual((var_str.value, var_path.value), (self.PATH, self.PATH))


@unittest.skipIf(os.name == 'nt', "WIN32 paths are converted from UTF16, so they're always valid UTF8")
class ProjectNonUTF8Test(ProjectTestBase):

    # Latin-1 "e-acute", not valid UTF8.
    PATH_BYTES = b"/tmp/Caf\xe9"
    # Python represents bytes which aren't valid UTF8 as surrogates (see `surrogateescape`).
    # Not `os.fsdecode` which raises an exception on WIN32 (the class body runs even when skipped).
    PATH = PATH_BYTES.decode("utf-8", "surrogateescape")

    def test_round_trip(self):
        """Paths which aren't valid UTF8 are written to ``project.toml`` (which must be valid UTF8) & read back."""
        bpy.data.project.splash_image_path = self.PATH
        self.variable_add('FILEPATH', self.PATH)

        # Bytes which aren't valid UTF8 are stored as numbers (the splash image & the variable).
        self.assertEqual(self.config_save().count('["/tmp/Caf", 233]'), 2)

        project = self.project_reopen()
        self.assertEqual(os.fsencode(project.splash_image_path), self.PATH_BYTES)
        (var,) = project.variables
        self.assertEqual(os.fsencode(var.value), self.PATH_BYTES)

    @unittest.skipIf(sys.platform == 'darwin', "macOS file names must be valid UTF8")
    def test_ocio_config_path(self):
        """An OCIO configuration path which isn't valid UTF8 is resolved when loading the project."""
        # Link Blender's own OCIO configuration directory under a name that isn't valid UTF8.
        config_dir_name = b"Caf\xe9"
        os.symlink(
            os.path.dirname(os.fsencode(bpy.data.colorspace.ocio_config_path)),
            os.path.join(os.fsencode(self.root), config_dir_name),
        )
        ocio_config_path = b"{project_root}/" + config_dir_name + b"/config.ocio"
        bpy.data.project.ocio_config_path = os.fsdecode(ocio_config_path)

        # Loading the project resolves the path (see `BKE_blender_project_path_resolve`).
        project = self.project_reopen()
        self.assertEqual(os.fsencode(project.ocio_config_path), ocio_config_path)
        colorspace = bpy.data.colorspace
        self.assertEqual(colorspace.ocio_config_source, 'PROJECT')
        self.assertFalse(colorspace.is_failed_opencolorio_config)

    def test_variable_string(self):
        """Plain string variables must be valid UTF8, switching from a path strips invalid bytes."""
        self.variable_add('FILEPATH', self.PATH).subtype = 'NONE'
        # Access again since the type changes with the sub-type.
        (var,) = bpy.data.project.variables
        self.assertIsInstance(var, bpy.types.ProjectVariableString)
        self.assertEqual(var.value, "/tmp/Caf")

        with self.assertRaises(TypeError):
            var.value = self.PATH


if __name__ == "__main__":
    sys.argv = [__file__] + (sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    unittest.main()
