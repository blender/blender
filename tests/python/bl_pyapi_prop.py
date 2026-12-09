# SPDX-FileCopyrightText: 2020-2023 Blender Authors
#
# SPDX-License-Identifier: Apache-2.0

# NOTE: See also `bl_pyapi_prop_array.py` for the `Vector` bpy.props similar tests,
# and `bl_pyapi_idprop.py` for some deeper testing of the consistency between
# the underlying IDProperty storage, and the property data exposed in Python.

# ./blender.bin --background --python tests/python/bl_pyapi_prop.py -- --verbose
import bpy
from bpy.props import (
    BoolProperty,
    IntProperty,
    FloatProperty,
    EnumProperty,
    StringProperty,
    PointerProperty,
    CollectionProperty,
)

import os
import sys
import unittest
import functools

id_inst = bpy.context.scene
id_type = bpy.types.Scene


# -----------------------------------------------------------------------------
# Utility Types

class TestPropertyGroup(bpy.types.PropertyGroup):
    test_prop: IntProperty()


# -----------------------------------------------------------------------------
# Tests

class TestPropNumerical(unittest.TestCase):
    default_value = 0
    custom_value = 1
    min_value = -1
    max_value = 5

    def setUp(self):
        id_type.test_bool = BoolProperty(default=bool(self.default_value))
        id_type.test_int = IntProperty(
            default=int(self.default_value),
            min=int(self.min_value),
            max=int(self.max_value),
        )
        id_type.test_float = FloatProperty(
            default=float(self.default_value),
            min=float(self.min_value),
            max=float(self.max_value),
        )

        self.test_bool_storage = bool(self.custom_value)
        self.test_int_storage = int(self.custom_value)
        self.test_float_storage = float(self.custom_value)

        def bool_set_(s, v):
            self.test_bool_storage = v

        def int_set_(s, v):
            self.test_int_storage = v

        def float_set_(s, v):
            self.test_float_storage = v

        id_type.test_bool_getset = BoolProperty(
            default=bool(self.default_value),
            get=lambda s: self.test_bool_storage,
            set=bool_set_,
        )
        id_type.test_int_getset = IntProperty(
            default=int(self.default_value),
            min=int(self.min_value),
            max=int(self.max_value),
            get=lambda s: self.test_int_storage,
            set=int_set_,
        )
        id_type.test_float_getset = FloatProperty(
            default=float(self.default_value),
            min=float(self.min_value),
            max=float(self.max_value),
            get=lambda s: self.test_float_storage,
            set=float_set_,
        )

        id_type.test_bool_transform = BoolProperty(
            default=bool(self.default_value),
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )
        id_type.test_int_transform = IntProperty(
            default=int(self.default_value),
            min=int(self.min_value),
            max=int(self.max_value),
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )
        id_type.test_float_transform = FloatProperty(
            default=float(self.default_value),
            min=float(self.min_value),
            max=float(self.max_value),
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )

        id_type.test_bool_getset_transform = BoolProperty(
            default=bool(self.default_value),
            get=lambda s: self.test_bool_storage,
            set=bool_set_,
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )
        id_type.test_int_getset_transform = IntProperty(
            default=int(self.default_value),
            min=int(self.min_value),
            max=int(self.max_value),
            get=lambda s: self.test_int_storage,
            set=int_set_,
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )
        id_type.test_float_getset_transform = FloatProperty(
            default=float(self.default_value),
            min=float(self.min_value),
            max=float(self.max_value),
            get=lambda s: self.test_float_storage,
            set=float_set_,
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )

    def tearDown(self):
        del id_type.test_float
        del id_type.test_int
        del id_type.test_bool

        del id_type.test_float_getset
        del id_type.test_int_getset
        del id_type.test_bool_getset

        del id_type.test_float_transform
        del id_type.test_int_transform
        del id_type.test_bool_transform

        del id_type.test_float_getset_transform
        del id_type.test_int_getset_transform
        del id_type.test_bool_getset_transform

    def do_min_max_expect_success(self, prop_name, py_type):
        # This property is expected to properly clamp set values within required range.
        setattr(id_inst, prop_name, py_type(self.min_value - 1))
        self.assertEqual(getattr(id_inst, prop_name), py_type(self.min_value))
        setattr(id_inst, prop_name, py_type(self.max_value + 1))
        self.assertEqual(getattr(id_inst, prop_name), py_type(self.max_value))

    def do_min_max_expect_failure(self, prop_name, py_type):
        # This property is not expected to properly clamp set values within required range.
        # This happens when using custom setters.
        setattr(id_inst, prop_name, py_type(self.min_value - 1))
        self.assertNotEqual(getattr(id_inst, prop_name), py_type(self.min_value))
        setattr(id_inst, prop_name, py_type(self.max_value + 1))
        self.assertNotEqual(getattr(id_inst, prop_name), py_type(self.max_value))

    def do_test_access(self, prop_name, py_type, expected_value, do_min_max=None):
        v = getattr(id_inst, prop_name)
        self.assertIsInstance(v, py_type)
        self.assertEqual(v, expected_value)
        setattr(id_inst, prop_name, v)
        self.assertEqual(getattr(id_inst, prop_name), expected_value)
        setattr(id_inst, prop_name, py_type(self.custom_value))
        self.assertEqual(getattr(id_inst, prop_name), py_type(self.custom_value))
        if do_min_max:
            do_min_max(prop_name, py_type)

    def test_access_bool(self):
        self.do_test_access("test_bool", bool, bool(self.default_value))

    def test_access_int(self):
        self.do_test_access(
            "test_int",
            int,
            int(self.default_value),
            do_min_max=self.do_min_max_expect_success,
        )

    def test_access_float(self):
        self.do_test_access(
            "test_float",
            float,
            float(self.default_value),
            do_min_max=self.do_min_max_expect_success,
        )

    def test_access_bool_getset(self):
        self.do_test_access("test_bool_getset", bool, bool(self.custom_value))

    def test_access_int_getset(self):
        self.do_test_access(
            "test_int_getset",
            int,
            int(self.custom_value),
            do_min_max=self.do_min_max_expect_failure,
        )

    def test_access_float_getset(self):
        self.do_test_access(
            "test_float_getset",
            float,
            float(self.custom_value),
            do_min_max=self.do_min_max_expect_failure,
        )

    def test_access_bool_transform(self):
        self.do_test_access("test_bool_transform", bool, bool(self.default_value))

    def test_access_int_transform(self):
        self.do_test_access(
            "test_int_transform",
            int,
            int(self.default_value),
            do_min_max=self.do_min_max_expect_success,
        )

    def test_access_float_transform(self):
        self.do_test_access(
            "test_float_transform",
            float,
            float(self.default_value),
            do_min_max=self.do_min_max_expect_success,
        )

    def test_access_bool_getset_transform(self):
        self.do_test_access("test_bool_getset_transform", bool, bool(self.custom_value))

    def test_access_int_getset_transform(self):
        self.do_test_access(
            "test_int_getset_transform",
            int,
            int(self.custom_value),
            do_min_max=self.do_min_max_expect_failure,
        )

    def test_access_float_getset_transform(self):
        self.do_test_access(
            "test_float_getset_transform",
            float,
            float(self.custom_value),
            do_min_max=self.do_min_max_expect_failure,
        )

    # TODO: Add expected failure cases (e.g. handling of out-of range values).


class TestPropString(unittest.TestCase):
    default_value = ""
    custom_value = "Blender"
    custom_non_utf8_value = b"caf\xc3\xa9_\xff\xfe".decode("utf-8", "surrogateescape")

    def setUp(self):
        id_type.test_string = StringProperty(default=self.default_value)

        self.test_string_storage = self.custom_value

        def set_(s, v):
            self.test_string_storage = v
        id_type.test_string_getset = StringProperty(
            default=self.default_value,
            get=lambda s: self.test_string_storage,
            set=set_,
        )

    def tearDown(self):
        del id_type.test_string
        del id_type.test_string_getset

    def do_test_access(self, prop_name, py_type, expected_value):
        v = getattr(id_inst, prop_name)
        self.assertIsInstance(v, py_type)
        self.assertEqual(v, expected_value)
        setattr(id_inst, prop_name, v)

    def test_access_string(self):
        self.do_test_access("test_string", str, self.default_value)

    def test_access_string_getset(self):
        self.do_test_access("test_string_getset", str, self.custom_value)

    def test_access_string_non_utf8(self):
        # Unlike path sub-types (see `TestPropFilePath`), surrogate-escaped values are rejected.
        with self.assertRaises(TypeError):
            id_inst.test_string = self.custom_non_utf8_value
        self.assertEqual(id_inst.test_string, self.default_value)
        # The `get` error is reported, then an empty string is used instead.
        self.test_string_storage = self.custom_non_utf8_value
        self.assertEqual(id_inst.test_string_getset, "")

    def test_default_non_utf8(self):
        # Unlike path sub-types (see `TestPropFilePath`), surrogate-escaped defaults are rejected.
        with self.assertRaises(ValueError):
            id_type.test_string_default = StringProperty(default=self.custom_non_utf8_value)

    # TODO: Add expected failure cases (e.g. handling of too long values, etc.).


class TestPropByteString(unittest.TestCase):
    default_value = b""
    custom_value = b"Blender"
    custom_nullbyte_value = b"Blen\0der"

    def setUp(self):
        id_type.test_byte_string = StringProperty(default=self.default_value, subtype="BYTE_STRING")

        self.test_byte_string_storage = self.custom_value

        def set_(s, v):
            self.test_byte_string_storage = v
        id_type.test_byte_string_getset = StringProperty(
            default=self.default_value,
            subtype="BYTE_STRING",
            get=lambda s: self.test_byte_string_storage,
            set=set_,
        )

        # Doubles the value, so the stored value is longer than the one assigned.
        id_type.test_byte_string_transform = StringProperty(
            default=self.default_value,
            subtype="BYTE_STRING",
            set_transform=lambda s, n_v, c_v, isset: n_v * 2,
        )

        # Reverses the stored value on read.
        id_type.test_byte_string_get_transform = StringProperty(
            default=self.default_value,
            subtype="BYTE_STRING",
            get_transform=lambda s, c_v, isset: c_v[::-1],
        )

    def tearDown(self):
        del id_type.test_byte_string
        del id_type.test_byte_string_getset
        del id_type.test_byte_string_transform
        del id_type.test_byte_string_get_transform

    def do_test_access(self, prop_name, py_type, expected_value):
        v = getattr(id_inst, prop_name)
        self.assertIsInstance(v, py_type)
        self.assertEqual(v, expected_value)
        # Test with nullbyte in the value.
        setattr(id_inst, prop_name, self.custom_nullbyte_value)
        v = getattr(id_inst, prop_name)
        self.assertIsInstance(v, py_type)
        self.assertEqual(v, self.custom_nullbyte_value)

    def test_access_byte_string(self):
        self.do_test_access("test_byte_string", bytes, self.default_value)

    def test_access_byte_string_transform(self):
        # The first assignment creates the property, the second updates the existing one.
        id_inst.test_byte_string_transform = b"ab"
        self.assertEqual(id_inst.test_byte_string_transform, b"abab")
        id_inst.test_byte_string_transform = b"cdef"
        self.assertEqual(id_inst.test_byte_string_transform, b"cdefcdef")

    def test_access_byte_string_getset(self):
        self.do_test_access("test_byte_string_getset", bytes, self.custom_value)

    def test_access_byte_string_get_transform(self):
        id_inst.test_byte_string_get_transform = b"abc"
        self.assertEqual(id_inst.test_byte_string_get_transform, b"cba")

    def test_access_byte_string_non_utf8(self):
        # Byte strings can contain invalid UTF8 just fine.
        value = b"\xff\xfe\x00\x80"
        id_inst.test_byte_string_getset = value
        self.assertEqual(id_inst.test_byte_string_getset, value)
        id_inst.test_byte_string_transform = value
        self.assertEqual(id_inst.test_byte_string_transform, value * 2)

    def test_default(self):
        # Non-UTF8 defaults are preserved.
        id_type.test_byte_string_default = StringProperty(default=b"a\xff", subtype="BYTE_STRING")
        try:
            self.assertEqual(id_inst.test_byte_string_default, b"a\xff")
            prop = id_type.bl_rna.properties["test_byte_string_default"]
            self.assertEqual(prop.path_resolve("default", False).as_bytes(), b"a\xff")
        finally:
            del id_type.test_byte_string_default

    def test_redefine_subtype(self):
        # A UTF8 value is kept when changing to a byte string, but byte values
        # (possibly invalid UTF8) are not reused when changing back.
        id_type.test_redefine_string = StringProperty()
        try:
            id_inst.test_redefine_string = "abc"
            id_type.test_redefine_string = StringProperty(subtype="BYTE_STRING")
            self.assertEqual(id_inst.test_redefine_string, b"abc")
            id_inst.test_redefine_string = b"a\0\xff"
            self.assertEqual(id_inst.test_redefine_string, b"a\0\xff")
            id_type.test_redefine_string = StringProperty()
            self.assertEqual(id_inst.test_redefine_string, "")
        finally:
            del id_type.test_redefine_string

    # TODO: Add expected failure cases (e.g. handling of too long values, etc.).


class TestPropFilePath(unittest.TestCase):
    # Path sub-types may contain bytes which aren't valid UTF8, these are exposed to Python
    # using the file-system encoding (see `os.fsdecode`) which represents them as lone surrogates.
    # Callbacks are expected to exchange values the same way as regular attribute access.
    subtypes = ("FILE_PATH", "DIR_PATH", "FILE_NAME")
    default_value = ""
    # Mix valid multi-byte UTF8 with lone surrogates, both must be preserved.
    # These are escaped bytes on POSIX & unpaired UTF16 on MS-Windows,
    # so the bytes Blender stores are platform dependent (see `os.fsencode`).
    custom_value = "caf\u00e9_\udcff\udcfe.blend"
    custom_default_value = "default_\u00e9_\udcfd.blend"
    # A surrogate outside the range used by `surrogateescape`, this can't be encoded on POSIX.
    invalid_value = "invalid_\ud800"

    def do_test_subtypes(self, test_fn, **kwargs):
        # Run `test_fn` with `test_file_path` registered for each path sub-type.
        for subtype in self.subtypes:
            with self.subTest(subtype=subtype):
                id_type.test_file_path = StringProperty(subtype=subtype, **kwargs)
                try:
                    test_fn()
                finally:
                    # Don't leak the stored value into the next sub-type.
                    id_inst.property_unset("test_file_path")
                    del id_type.test_file_path

    def do_test_value_bytes(self, expected_value):
        # Matching strings don't ensure the bytes are correct (using the wrong error handler for e.g.),
        # so compare the bytes Blender uses too.
        self.assertEqual(
            id_inst.path_resolve("test_file_path", False).as_bytes(),
            os.fsencode(expected_value),
        )

    def do_test_value(self, expected_value):
        v = id_inst.test_file_path
        self.assertIsInstance(v, str)
        self.assertEqual(v, expected_value)
        self.do_test_value_bytes(expected_value)

    def do_test_access(self, expected_value, *, assign=True, **kwargs):
        def test_fn():
            if assign:
                # The first assignment creates the property, the second updates the existing one.
                id_inst.test_file_path = self.custom_value
                id_inst.test_file_path = self.custom_value
            self.do_test_value(expected_value)
        self.do_test_subtypes(test_fn, default=self.default_value, **kwargs)

    def test_access_file_path(self):
        self.do_test_access(self.custom_value)

    def test_access_file_path_get(self):
        # Read-only (`get` without `set`).
        self.do_test_access(self.custom_value, assign=False, get=lambda s: self.custom_value)

    def test_access_file_path_get_maxlen(self):
        # The maximum length applies to the bytes, not the number of characters.
        length = len(os.fsencode(self.custom_value))
        self.do_test_access(self.custom_value, assign=False, maxlen=length, get=lambda s: self.custom_value)
        # The `get` error is reported, then an empty string is used instead.
        self.do_test_access("", assign=False, maxlen=length - 1, get=lambda s: self.custom_value)

    def test_access_file_path_getset(self):
        received = []

        def set_(s, v):
            received.append(v)
        self.do_test_access(
            self.custom_value,
            get=lambda s: received[-1] if received else self.default_value,
            set=set_,
        )
        # Called for both assignments made by `do_test_access`.
        self.assertEqual(received, [self.custom_value] * 2 * len(self.subtypes))

    # NOTE: the transform callbacks don't return their input unchanged. A return value which can't
    # be converted is reported, then the stored value is used instead. Returning the input would
    # then hide the error, as the stored value would be read back as expected.

    def test_access_file_path_get_transform(self):
        received = []

        def get_transform(s, c_v, isset):
            received.append((c_v, isset))
            return c_v[::-1]
        self.do_test_access(self.custom_value[::-1], get_transform=get_transform)
        self.assertEqual(set(received), {(self.custom_value, True)})

    def test_access_file_path_set_transform(self):
        received = []

        def set_transform(s, n_v, c_v, isset):
            received.append((n_v, c_v, isset))
            return n_v * 2
        self.do_test_access(self.custom_value * 2, set_transform=set_transform)
        # The second assignment passes the stored (non UTF8) value as `c_v`.
        self.assertEqual(
            received,
            [
                (self.custom_value, self.default_value, False),
                (self.custom_value, self.custom_value * 2, True),
            ] * len(self.subtypes),
        )

    # MS-Windows encodes any lone surrogate (as `surrogatepass` is used), so there is no invalid value.
    @unittest.skipIf(sys.platform == "win32", "")
    def test_access_file_path_invalid(self):
        # Assigning a value which can't be encoded raises, leaving the stored value as-is.
        def test_fn():
            id_inst.test_file_path = self.custom_value
            with self.assertRaises(TypeError):
                id_inst.test_file_path = self.invalid_value
            self.do_test_value(self.custom_value)
        self.do_test_subtypes(test_fn)

        # Returning a value which can't be encoded is reported, then a fallback is used:
        # an empty string for `get`, the stored value for the transform callbacks.
        self.do_test_access("", assign=False, get=lambda s: self.invalid_value)
        self.do_test_access(self.default_value, set_transform=lambda s, n_v, c_v, isset: self.invalid_value)
        self.do_test_access(self.custom_value, get_transform=lambda s, c_v, isset: self.invalid_value)

    def test_access_file_path_as_string_transform(self):
        # Re-registering as a plain string keeps the stored value, which can't be converted into a `str`
        # for the transform callbacks. These aren't called, the error is reported as if they failed,
        # then the stored value is used instead.
        received = []

        def get_transform(s, c_v, isset):
            received.append(c_v)
            return c_v

        def set_transform(s, n_v, c_v, isset):
            received.append(c_v)
            return n_v

        def test_fn():
            id_inst.test_file_path = self.custom_value
            id_type.test_file_path = StringProperty(get_transform=get_transform, set_transform=set_transform)
            id_inst.test_file_path = self.default_value
            self.do_test_value_bytes(self.custom_value)
        self.do_test_subtypes(test_fn)
        self.assertEqual(received, [])

    def test_default(self):
        # Non-UTF8 defaults are preserved, also after the property has been set & unset.
        def test_fn():
            prop = id_type.bl_rna.properties["test_file_path"]
            self.assertEqual(
                prop.path_resolve("default", False).as_bytes(),
                os.fsencode(self.custom_default_value),
            )
            self.do_test_value(self.custom_default_value)
            id_inst.test_file_path = self.custom_value
            self.do_test_value(self.custom_value)
            id_inst.property_unset("test_file_path")
            self.do_test_value(self.custom_default_value)
        self.do_test_subtypes(test_fn, default=self.custom_default_value)

    def test_default_get_transform(self):
        # The default is passed to `get_transform` while the property isn't set.
        received = []

        def get_transform(s, c_v, isset):
            received.append((c_v, isset))
            return c_v[::-1]
        self.do_test_subtypes(
            lambda: self.do_test_value(self.custom_default_value[::-1]),
            default=self.custom_default_value,
            get_transform=get_transform,
        )
        self.assertEqual(set(received), {(self.custom_default_value, False)})

    def test_default_set_transform(self):
        # The default is passed to `set_transform` while the property isn't set.
        received = []

        def set_transform(s, n_v, c_v, isset):
            received.append((n_v, c_v, isset))
            return n_v * 2

        def test_fn():
            id_inst.test_file_path = self.custom_value
            self.do_test_value(self.custom_value * 2)
        self.do_test_subtypes(test_fn, default=self.custom_default_value, set_transform=set_transform)
        self.assertEqual(received, [(self.custom_value, self.custom_default_value, False)] * len(self.subtypes))


class TestPropPointerInvalid(unittest.TestCase):
    def test_pointer_invalid_type(self):
        with self.assertRaises(ValueError):
            id_type.test_pointer_invalid = PointerProperty(type=int)


class TestPropEnum(unittest.TestCase):
    # FIXME: Auto-generated enum values do not play well with partially specifying some values.
    # This won't work, generating (1, 1, 2, 16):
    #   enum_items = (("1", "1", "", 1), ("2", "2", ""), ("3", "3", ""), ("16", "16", "", 16),)
    enum_items = (("1", "1", ""), ("2", "2", ""), ("3", "3", ""), ("16", "16", "", 16),)
    enum_expected_values = {"1": 0, "2": 1, "3": 2, "16": 16}
    enum_expected_bitflag_values = {"1": 2**0, "2": 2**1, "3": 2**2, "16": 2**4}

    default_value = "1"
    custom_value = "2"
    default_bitflag_value = {"1", "3"}
    custom_bitflag_value = {"16", "3"}

    def setUp(self):
        id_type.test_enum = EnumProperty(items=self.enum_items, default=self.default_value)
        id_type.test_enum_bitflag = EnumProperty(
            items=self.enum_items,
            default=self.default_bitflag_value,
            options={"ENUM_FLAG"},
        )

        self.test_enum_storage = self.enum_expected_values[self.custom_value]
        self.test_enum_bitflag_storage = functools.reduce(
            lambda a, b: a | b,
            (self.enum_expected_bitflag_values[bf] for bf in self.custom_bitflag_value))

        def enum_set_(s, v):
            self.test_enum_storage = v

        def bitflag_set_(s, v):
            self.test_enum_bitflag_storage = v

        id_type.test_enum_getset = EnumProperty(
            items=self.enum_items,
            default=self.default_value,
            get=lambda s: self.test_enum_storage,
            set=enum_set_,
        )

        id_type.test_enum_bitflag_getset = EnumProperty(
            items=self.enum_items,
            default=self.default_bitflag_value,
            options={"ENUM_FLAG"},
            get=lambda s: self.test_enum_bitflag_storage,
            set=bitflag_set_,
        )

        id_type.test_enum_transform = EnumProperty(
            items=self.enum_items,
            default=self.default_value,
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )

        id_type.test_enum_bitflag_transform = EnumProperty(
            items=self.enum_items,
            default=self.default_bitflag_value,
            options={"ENUM_FLAG"},
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )

        id_type.test_enum_getset_transform = EnumProperty(
            items=self.enum_items,
            default=self.default_value,
            get=lambda s: self.test_enum_storage,
            set=enum_set_,
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
        )

        id_type.test_enum_bitflag_getset_transform = EnumProperty(
            items=self.enum_items,
            default=self.default_bitflag_value,
            options={"ENUM_FLAG"},
            get_transform=lambda s, c_v, isset: c_v,
            set_transform=lambda s, n_v, c_v, isset: n_v,
            get=lambda s: self.test_enum_bitflag_storage,
            set=bitflag_set_,
        )

    def tearDown(self):
        del id_type.test_enum
        del id_type.test_enum_bitflag
        del id_type.test_enum_getset
        del id_type.test_enum_bitflag_getset
        del id_type.test_enum_transform
        del id_type.test_enum_bitflag_transform
        del id_type.test_enum_getset_transform
        del id_type.test_enum_bitflag_getset_transform

    # Test expected generated values for enum items.
    def do_test_enum_values(self, prop_name, expected_item_values):
        enum_items = id_inst.bl_rna.properties[prop_name].enum_items
        self.assertEqual(len(expected_item_values), len(enum_items))
        for (expected_identifier, expected_value), item in zip(expected_item_values.items(), enum_items):
            self.assertEqual(expected_identifier, item.identifier)
            self.assertEqual(expected_value, item.value)

    def test_enum_item_values(self):
        self.do_test_enum_values("test_enum", self.enum_expected_values)

    def test_enum_bitflag_item_values(self):
        self.do_test_enum_values("test_enum_bitflag", self.enum_expected_bitflag_values)

    def test_enum_getset_item_values(self):
        self.do_test_enum_values("test_enum_getset", self.enum_expected_values)

    def test_enum_bitflag_getset_item_values(self):
        self.do_test_enum_values("test_enum_bitflag_getset", self.enum_expected_bitflag_values)

    def test_enum_transform_item_values(self):
        self.do_test_enum_values("test_enum_transform", self.enum_expected_values)

    def test_enum_bitflag_transform_item_values(self):
        self.do_test_enum_values("test_enum_bitflag_transform", self.enum_expected_bitflag_values)

    def test_enum_getset_transform_item_values(self):
        self.do_test_enum_values("test_enum_getset_transform", self.enum_expected_values)

    def test_enum_bitflag_getset_transform_item_values(self):
        self.do_test_enum_values("test_enum_bitflag_getset_transform", self.enum_expected_bitflag_values)

    # Test basic access to enum values.
    def do_test_access(self, prop_name, py_type, expected_value):
        v = getattr(id_inst, prop_name)
        self.assertIsInstance(v, py_type)
        self.assertEqual(v, expected_value)
        setattr(id_inst, prop_name, v)

    def test_access_enum(self):
        self.do_test_access("test_enum", str, self.default_value)

    def test_access_enum_bitflag(self):
        self.do_test_access("test_enum_bitflag", set, self.default_bitflag_value)

    def test_access_enum_getset(self):
        self.do_test_access("test_enum_getset", str, self.custom_value)

    def test_access_enum_bitflag_getset(self):
        self.do_test_access("test_enum_bitflag_getset", set, self.custom_bitflag_value)

    def test_access_enum_transform(self):
        self.do_test_access("test_enum_transform", str, self.default_value)

    def test_access_enum_bitflag_transform(self):
        self.do_test_access("test_enum_bitflag_transform", set, self.default_bitflag_value)

    def test_access_enum_getset_transform(self):
        self.do_test_access("test_enum_getset_transform", str, self.custom_value)

    def test_access_enum_bitflag_getset_transform(self):
        self.do_test_access("test_enum_bitflag_getset_transform", set, self.custom_bitflag_value)

    # TODO: Add expected failure cases (e.g. handling of invalid items identifiers).


class TestPropCollectionAndPointer(unittest.TestCase):

    def setUp(self):
        bpy.utils.register_class(TestPropertyGroup)

        id_type.test_pointer = PointerProperty(type=TestPropertyGroup)
        id_type.test_pointer_ID = PointerProperty(type=bpy.types.ID)
        id_type.test_pointer_ID_poll = PointerProperty(type=bpy.types.ID, poll=lambda s, v: v.id_type == 'OBJECT')
        id_type.test_collection = CollectionProperty(type=TestPropertyGroup)
        id_type.test_collection_move = CollectionProperty(type=TestPropertyGroup)

    def tearDown(self):
        del id_type.test_pointer
        del id_type.test_pointer_ID
        del id_type.test_pointer_ID_poll
        del id_type.test_collection
        del id_type.test_collection_move

        bpy.utils.unregister_class(TestPropertyGroup)

    def test_access_pointer(self):
        v = id_inst.test_pointer
        self.assertIsInstance(v, TestPropertyGroup)
        self.assertTrue(hasattr(v, "test_prop"))
        self.assertEqual(v.test_prop, 0)
        v.test_prop = 42
        self.assertEqual(id_inst.test_pointer.test_prop, 42)

    def test_access_pointer_ID(self):
        self.assertEqual(id_inst.test_pointer_ID, None)

        # Non-refcounting ID type
        win_man = bpy.data.window_managers[0]
        win_man_users = win_man.users
        id_inst.test_pointer_ID = win_man
        self.assertEqual(id_inst.test_pointer_ID, win_man)
        self.assertEqual(win_man.users, win_man_users)
        id_inst.test_pointer_ID = None
        self.assertEqual(id_inst.test_pointer_ID, None)
        self.assertEqual(win_man.users, win_man_users)

        # Refcounting ID type
        ma = bpy.data.materials[0]
        ma_users = ma.users
        id_inst.test_pointer_ID = ma
        self.assertEqual(id_inst.test_pointer_ID, ma)
        self.assertEqual(win_man.users, ma_users + 1)
        id_inst.test_pointer_ID = None
        self.assertEqual(id_inst.test_pointer_ID, None)
        self.assertEqual(ma.users, ma_users)

    def test_access_pointer_ID_poll(self):
        # Poll callback is only used for UI, in scripts it's still possible to assign an 'invalid' ID.
        self.assertEqual(id_inst.test_pointer_ID_poll, None)
        win_man = bpy.data.window_managers[0]
        id_inst.test_pointer_ID_poll = win_man
        self.assertEqual(id_inst.test_pointer_ID_poll, win_man)
        id_inst.test_pointer_ID_poll = None
        self.assertEqual(id_inst.test_pointer_ID_poll, None)

    def test_access_collection(self):
        self.assertEqual(len(id_inst.test_collection), 0)

        test_item = id_inst.test_collection.add()
        self.assertEqual(len(id_inst.test_collection), 1)
        self.assertIsInstance(test_item, TestPropertyGroup)
        self.assertTrue(hasattr(test_item, "test_prop"))
        self.assertEqual(test_item.test_prop, 0)
        self.assertEqual(id_inst.test_collection[0], test_item)
        test_item.test_prop = 42
        self.assertEqual(test_item.test_prop, 42)
        self.assertEqual(id_inst.test_collection[0].test_prop, 42)

        test_item_2 = id_inst.test_collection.add()
        test_item_3 = id_inst.test_collection.add()
        test_item_3.test_prop = 24
        self.assertEqual(len(id_inst.test_collection), 3)
        self.assertEqual(id_inst.test_collection[0], test_item)
        self.assertEqual(id_inst.test_collection[1], test_item_2)
        self.assertEqual(id_inst.test_collection[2], test_item_3)

        id_inst.test_collection.remove(1)
        self.assertEqual(len(id_inst.test_collection), 2)
        self.assertEqual(id_inst.test_collection[0], test_item)
        # Removing the second item re-allocates the third one, so no equality anymore.
        self.assertNotEqual(id_inst.test_collection[1], test_item_3)
        self.assertEqual(id_inst.test_collection[1].test_prop, 24)

    def test_access_collection_move(self):
        self.assertEqual(len(id_inst.test_collection_move), 0)

        # Out of range in no-init empty collection.
        with self.assertRaises(IndexError) as context:
            id_inst.test_collection_move.move(0, 0)
        self.assertEqual(str(context.exception), "bpy_prop_collection.move: index out of range")

        # Out of range in init empty collection.
        id_inst.test_collection_move.add()
        id_inst.test_collection_move.clear()
        with self.assertRaises(IndexError) as context:
            id_inst.test_collection_move.move(0, 0)
        self.assertEqual(str(context.exception), "bpy_prop_collection.move: index out of range")

        # Fill.
        for i in range(4):
            id_inst.test_collection_move.add().test_prop = i

        # Out of range.
        with self.assertRaises(IndexError) as context:
            id_inst.test_collection_move.move(0, 4)
        self.assertEqual(str(context.exception), "bpy_prop_collection.move: index out of range")

        # Negative index.
        with self.assertRaises(IndexError) as context:
            id_inst.test_collection_move.move(-1, 0)
        self.assertEqual(str(context.exception), "bpy_prop_collection.move: index out of range")

        # Regular move case.
        id_inst.test_collection_move.move(0, 3)
        self.assertEqual([i.test_prop for i in id_inst.test_collection_move], [1, 2, 3, 0])

        # Single element move.
        id_inst.test_collection_move.clear()
        test_item = id_inst.test_collection_move.add()
        id_inst.test_collection_move.move(0, 0)
        self.assertEqual(id_inst.test_collection_move[0], test_item)

    # TODO: Add expected failure cases (e.g. assigning propertygroup to a Pointer property, etc.).


if __name__ == '__main__':
    sys.argv = [__file__] + (sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    unittest.main()
