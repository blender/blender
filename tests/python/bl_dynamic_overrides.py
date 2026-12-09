# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: Apache-2.0

# ./blender.bin --background --python tests/python/bl_dynamic_overrides.py -- --output-dir=/tmp/
import pathlib
import bpy
import sys
import os

sys.path.append(os.path.dirname(os.path.realpath(__file__)))
from bl_blendfile_utils import TestHelper


class TestDynamicOverrides(TestHelper):
    MESH_LIBRARY_PARENT = "LibMeshParent"
    OBJECT_LIBRARY_PARENT = "LibMeshParent"
    DYNAMIC_OVERRIDE_SCENE = "DynOverrideScene"

    def __init__(self, args):
        super().__init__(args)
        bpy.context.preferences.experimental.use_dynamic_overrides = True

        output_dir = pathlib.Path(self.args.output_dir)
        self.ensure_path(str(output_dir))
        self.output_path = output_dir / "dynamic_overrides_lib.blend"
        self.test_output_path = output_dir / "dynamic_overrides_test.blend"

        bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=True)
        mesh = bpy.data.meshes.new(TestDynamicOverrides.MESH_LIBRARY_PARENT)
        obj = bpy.data.objects.new(TestDynamicOverrides.OBJECT_LIBRARY_PARENT, object_data=mesh)
        bpy.context.collection.objects.link(obj)

        bpy.ops.wm.save_as_mainfile(filepath=str(self.output_path), check_existing=False, compress=False)

    def test_dynamic_override_local(self):
        bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=True)
        bpy.data.orphans_purge()

        link_dir = self.output_path / "Object"
        bpy.ops.wm.append(directory=str(link_dir), filename=TestDynamicOverrides.OBJECT_LIBRARY_PARENT)

        obj = bpy.data.objects[TestDynamicOverrides.OBJECT_LIBRARY_PARENT]
        self.assertIsNone(obj.override_library)

        dynoverride = bpy.data.dynamic_overrides.new(TestDynamicOverrides.DYNAMIC_OVERRIDE_SCENE)
        bpy.context.scene.dynamic_override = dynoverride

        obj_dynoverride_rule = dynoverride.rules.ensure_for_iddata(obj)
        # No properties defined yet in this rule, so it does not have any custom RuntimeRNA,
        # just the 'parent' empty type.
        self.assertEqual(obj_dynoverride_rule.override_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOverrideValues')
        self.assertEqual(obj_dynoverride_rule.original_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOriginalValues')
        # Only one property, `rna_type`.
        self.assertEqual(len(obj_dynoverride_rule.override_values.bl_rna.properties), 1)
        self.assertEqual(len(obj_dynoverride_rule.original_values.bl_rna.properties), 1)

        # This will generate a dedicated runtime RNA type (struct definition).
        obj_dynoverride_prop = obj_dynoverride_rule.properties.add_for_rnapath("location")

        self.assertEqual(obj_dynoverride_rule.override_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOverrideValuesRT')
        self.assertEqual(obj_dynoverride_rule.original_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOriginalValuesRT')
        # Now there is the standard `rna_type`, and a `location` property.
        self.assertEqual(len(obj_dynoverride_rule.override_values.bl_rna.properties), 2)
        self.assertEqual(len(obj_dynoverride_rule.original_values.bl_rna.properties), 2)

        obj_location = tuple(obj.location)
        self.assertEqual(tuple(obj_dynoverride_rule.override_values.location), obj_location)
        self.assertEqual(tuple(obj_dynoverride_rule.original_values.location), obj_location)

        obj_dynoverride_rule.override_values.location = (1, 2, 3)
        self.assertEqual(tuple(obj.location), obj_location)
        self.assertEqual(tuple(obj_dynoverride_rule.original_values.location), obj_location)

        bpy.context.view_layer.update()

        self.assertEqual(tuple(obj.location), obj_location)
        self.assertEqual(tuple(obj_dynoverride_rule.original_values.location), obj_location)

        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        self.assertEqual(tuple(obj_eval.location), tuple(obj_dynoverride_rule.override_values.location))

        # Attempt to add another rule property for the same RNA path will return None.
        obj_dynoverride_prop_duplicate = obj_dynoverride_rule.properties.add_for_rnapath("location")
        self.assertIsNone(obj_dynoverride_prop_duplicate)

        # Mute the rule and/or the property must undo evaluated changes.
        obj_dynoverride_rule.is_muted = True
        bpy.context.view_layer.update()
        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        self.assertEqual(tuple(obj_eval.location), obj_location)

        obj_dynoverride_rule.is_muted = False
        bpy.context.view_layer.update()
        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        self.assertEqual(tuple(obj_eval.location), tuple(obj_dynoverride_rule.override_values.location))

        # FIXME: Does not work???
        obj_dynoverride_prop.is_muted = True
        bpy.context.view_layer.update()
        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        self.assertEqual(tuple(obj_eval.location), obj_location)

        obj_dynoverride_prop.is_muted = False
        bpy.context.view_layer.update()
        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        self.assertEqual(tuple(obj_eval.location), tuple(obj_dynoverride_rule.override_values.location))

        # Reset replace current override value by the original one.
        obj_dynoverride_prop.reset()
        self.assertEqual(tuple(obj_dynoverride_rule.override_values.location), obj_location)

        # Apply applies the current override value to the target overridden data.
        obj_dynoverride_rule.override_values.location = (1, 2, 3)
        obj_dynoverride_prop.apply_to_target()
        self.assertEqual(tuple(obj.location), tuple(obj_dynoverride_rule.override_values.location))

        # Update copy the current target overriden data to the override value.
        obj_dynoverride_rule.override_values.location = (-1, -2, -3)
        obj_dynoverride_prop.update_from_target()
        self.assertEqual(tuple(obj.location), tuple(obj_dynoverride_rule.override_values.location))

    def test_dynamic_override_long_conflicting_rna_paths(self):
        """
        Test both cases where:
          - RNA path is longer than max idprop identifier size;
          - Where different RNA paths evaluate to the same 'safe' escaped identifier.
        """

        bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=True)
        bpy.data.orphans_purge()

        link_dir = self.output_path / "Object"
        bpy.ops.wm.append(directory=str(link_dir), filename=TestDynamicOverrides.OBJECT_LIBRARY_PARENT)

        obj = bpy.data.objects[TestDynamicOverrides.OBJECT_LIBRARY_PARENT]
        self.assertIsNone(obj.override_library)

        dynoverride = bpy.data.dynamic_overrides.new(TestDynamicOverrides.DYNAMIC_OVERRIDE_SCENE)
        bpy.context.scene.dynamic_override = dynoverride

        obj_dynoverride_rule = dynoverride.rules.ensure_for_iddata(obj)
        # No properties defined yet in this rule, so it does not have any custom RuntimeRNA,
        # just the 'parent' empty type.
        self.assertEqual(obj_dynoverride_rule.override_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOverrideValues')
        self.assertEqual(obj_dynoverride_rule.original_values.bl_rna.identifier,
                         'DynamicOverrideRuleIDDataOriginalValues')
        # Only one property, `rna_type`.
        self.assertEqual(len(obj_dynoverride_rule.override_values.bl_rna.properties), 1)
        self.assertEqual(len(obj_dynoverride_rule.original_values.bl_rna.properties), 1)

        mod1 = obj.modifiers.new("AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun_Test", 'SIMPLE_DEFORM')
        mod2 = obj.modifiers.new("AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun.Test", 'SIMPLE_DEFORM')

        # This will generate a dedicated runtime RNA type (struct definition).
        obj_dynoverride_prop_mod1 = obj_dynoverride_rule.properties.add_for_rnapath(
            "modifiers[\"AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun_Test\"].angle")
        obj_dynoverride_prop_mod2 = obj_dynoverride_rule.properties.add_for_rnapath(
            "modifiers[\"AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun.Test\"].angle")

        # Now there is the standard `rna_type`, and two hash-postfixed properties.
        self.assertEqual(len(obj_dynoverride_rule.override_values.bl_rna.properties), 3)
        self.assertEqual(len(obj_dynoverride_rule.original_values.bl_rna.properties), 3)

        mod1_angle_identifier = "modifiers__AVeryVeryVeryLongAndBoringNameThatIsJustVer_c15b8691"
        mod2_angle_identifier = "modifiers__AVeryVeryVeryLongAndBoringNameThatIsJustVer_02122dc9"
        self.assertTrue(hasattr(obj_dynoverride_rule.override_values, mod1_angle_identifier))
        self.assertTrue(hasattr(obj_dynoverride_rule.original_values, mod1_angle_identifier))
        self.assertTrue(hasattr(obj_dynoverride_rule.override_values, mod2_angle_identifier))
        self.assertTrue(hasattr(obj_dynoverride_rule.original_values, mod2_angle_identifier))

        mod1_angle = mod1.angle
        mod2_angle = mod2.angle
        self.assertEqual(getattr(obj_dynoverride_rule.override_values, mod1_angle_identifier), mod1_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod1_angle_identifier), mod1_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.override_values, mod2_angle_identifier), mod2_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod2_angle_identifier), mod2_angle)

        setattr(obj_dynoverride_rule.override_values, mod1_angle_identifier, mod1_angle + 1.0)
        mod1_angle_override = getattr(obj_dynoverride_rule.override_values, mod1_angle_identifier)
        self.assertNotEqual(mod1_angle_override, mod1_angle)
        self.assertEqual(mod1.angle, mod1_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod1_angle_identifier), mod1_angle)
        self.assertEqual(mod2.angle, mod2_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.override_values, mod2_angle_identifier), mod2_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod2_angle_identifier), mod2_angle)

        bpy.context.view_layer.update()

        self.assertEqual(mod1.angle, mod1_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.override_values, mod1_angle_identifier), mod1_angle_override)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod1_angle_identifier), mod1_angle)
        self.assertEqual(mod2.angle, mod2_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.override_values, mod2_angle_identifier), mod2_angle)
        self.assertEqual(getattr(obj_dynoverride_rule.original_values, mod2_angle_identifier), mod2_angle)

        obj_eval = bpy.context.view_layer.depsgraph.id_eval_get(obj)
        mod1_eval = obj_eval.modifiers["AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun_Test"]
        mod2_eval = obj_eval.modifiers["AVeryVeryVeryLongAndBoringNameThatIsJustVerboseForFun.Test"]
        self.assertEqual(mod1_eval.angle, mod1_angle_override)
        self.assertEqual(mod2_eval.angle, mod2_angle)


TESTS = (
    TestDynamicOverrides,
)


def argparse_create():
    import argparse

    # When --help or no args are given, print this help
    description = "Test library overrides of blend file."
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument(
        "--output-dir",
        dest="output_dir",
        help="Where to output temp saved blendfiles",
        required=True,
    )
    parser.add_argument(
        "--test-dir",
        dest="test_dir",
        default=".",
        help="Where are the test blendfiles",
        required=False,
    )

    return parser


def main():
    args = argparse_create().parse_args()

    # Don't write thumbnails into the home directory.
    bpy.context.preferences.filepaths.file_preview_type = 'NONE'

    for Test in TESTS:
        Test(args).run_all_tests()


if __name__ == '__main__':
    import sys
    sys.argv = [__file__] + \
        (sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    main()
