# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# blender -b --factory-startup --python tests/python/bl_pyapi_gpu.py

import unittest
import warnings

import gpu


class TestGpuInit(unittest.TestCase):
    def test_gpu_module_is_usable_after_init(self):
        gpu.init()

        # GPU module functions will raise SystemError if the GPU has not been initialized.
        gpu.platform.vendor_get()
        gpu.platform.renderer_get()
        gpu.platform.version_get()
        gpu.platform.device_type_get()
        gpu.types.GPUTexture(size=(1024, 1024), format="RGBA8")


class TestGpuFrameBuffer(unittest.TestCase):
    def test_read_color_bounds_check(self):
        gpu.init()

        # Setup a framebuffer.
        tex = gpu.types.GPUTexture(size=(16, 16), format="RGBA8")
        fb = gpu.types.GPUFrameBuffer(color_slots=[tex])

        with fb.bind():
            # Reading within bounds should succeed.
            buf = fb.read_color(0, 0, 1, 1, 4, 0, "UBYTE")

            # Reading outside bounds should raise ValueError.
            with self.assertRaises(ValueError):
                fb.read_color(-1, 0, 1, 1, 4, 0, "UBYTE")


class TestGpuStorageBuf(unittest.TestCase):
    def setUp(self):
        gpu.init()

        # Metal requires a GPU context with a render boundary in order to perform synchronization
        # inside ssbo.read(). Since we can't guarantee that here we bypass the test.
        if gpu.platform.backend_type_get() == "METAL":
            self.skipTest("SSBO read requires a render boundary on Metal")

    def test_create_update_read(self):
        import struct

        gpu.init()

        data = struct.pack("4f", 1.0, 2.0, 3.0, 4.0)
        ssbo = gpu.types.GPUStorageBuf(data)

        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (1.0, 2.0, 3.0, 4.0))

        new_data = struct.pack("4f", 10.0, 20.0, 30.0, 40.0)
        ssbo.update(new_data)
        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (10.0, 20.0, 30.0, 40.0))

        ssbo.clear_to_zero()
        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (0.0, 0.0, 0.0, 0.0))

    def test_padding(self):
        import struct

        gpu.init()

        # Padded to the size of a `vec4`.
        ssbo = gpu.types.GPUStorageBuf(struct.pack("3f", 1.0, 2.0, 3.0))
        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (1.0, 2.0, 3.0, 0.0))

        ssbo.update(struct.pack("4f", 7.0, 8.0, 9.0, 10.0))
        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (7.0, 8.0, 9.0, 10.0))
        ssbo.update(struct.pack("2f", 4.0, 5.0))
        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (4.0, 5.0, 0.0, 0.0))

        with self.assertRaises(ValueError):
            ssbo.update(struct.pack("5f", 1.0, 2.0, 3.0, 4.0, 5.0))

    def test_compute_shader_binding(self):
        import struct

        gpu.init()

        info = gpu.types.GPUShaderCreateInfo()
        # Default qualifiers allow both reading and writing.
        info.storage_buf(0, "float", "data[]")
        info.local_group_size(4)
        info.compute_source(
            """
            void main() {
              uint i = gl_GlobalInvocationID.x;
              data[i] = data[i] * 2.0;
            }
            """
        )

        shader = gpu.shader.create_from_info(info)
        ssbo = gpu.types.GPUStorageBuf(struct.pack("4f", 1.0, 2.0, 3.0, 4.0))

        shader.bind()
        shader.storage_block("data", ssbo)
        gpu.compute.dispatch(shader, 1, 1, 1)
        gpu.shader.unbind()

        self.assertEqual(struct.unpack("4f", bytes(ssbo.read())), (2.0, 4.0, 6.0, 8.0))

    def test_typedef_source_struct_array(self):
        import struct

        gpu.init()

        # std430 struct layout: `vec4` forces 16-byte alignment, so the struct's own
        # alignment (and therefore its array stride) is rounded up to a multiple of 16.
        # `vec4 pos` (16 bytes) + `float weight` (4 bytes) = 20 bytes, padded to 32.
        item_fmt = "<4ff12x"
        self.assertEqual(struct.calcsize(item_fmt), 32)

        items = [
            (1.0, 2.0, 3.0, 4.0, 10.0),
            (5.0, 6.0, 7.0, 8.0, 20.0),
        ]
        data = b"".join(struct.pack(item_fmt, *pos, weight) for *pos, weight in items)

        info = gpu.types.GPUShaderCreateInfo()
        info.typedef_source("struct Item { vec4 pos; float weight; };")
        info.storage_buf(0, "Item", "items[]", qualifiers={"READ", "WRITE"})
        info.local_group_size(len(items))
        info.compute_source(
            """
            void main() {
              uint i = gl_GlobalInvocationID.x;
              items[i].pos = items[i].pos * 2.0;
              items[i].weight = items[i].weight + 1.0;
            }
            """
        )

        shader = gpu.shader.create_from_info(info)
        ssbo = gpu.types.GPUStorageBuf(data)

        shader.bind()
        shader.storage_block("items", ssbo)
        gpu.compute.dispatch(shader, 1, 1, 1)
        gpu.shader.unbind()

        result = bytes(ssbo.read())
        for i, (x, y, z, w, weight) in enumerate(items):
            item = struct.unpack_from(item_fmt, result, i * 32)
            self.assertEqual(item[:4], (x * 2.0, y * 2.0, z * 2.0, w * 2.0))
            self.assertEqual(item[4], weight + 1.0)


class TestGpuPointSize(unittest.TestCase):
    """Point batches need a shader that writes `gl_PointSize` on Vulkan and Metal."""

    def setUp(self):
        gpu.init()

        # Clearing and reading the texture requires a render boundary on Metal, which can't be
        # guaranteed from Python.
        if gpu.platform.backend_type_get() == "METAL":
            self.skipTest("Texture clear and read require a render boundary on Metal")

        self.texture = gpu.types.GPUTexture(size=(8, 8), format='RGBA8')
        self.framebuffer = gpu.types.GPUFrameBuffer(color_slots=[self.texture])

    @staticmethod
    def _make_point_batch():
        fmt = gpu.types.GPUVertFormat()
        fmt.attr_add(id="pos", comp_type='F32', len=3, fetch_mode='FLOAT')
        vbo = gpu.types.GPUVertBuf(len=1, format=fmt)
        vbo.attr_fill("pos", [(0.0, 0.0, 0.0)])
        return gpu.types.GPUBatch(type='POINTS', buf=vbo)

    @staticmethod
    def _make_point_shader(write_point_size):
        info = gpu.types.GPUShaderCreateInfo()
        point_size = "gl_PointSize = 1.0;" if write_point_size else ""
        info.vertex_source(f"void main() {{ gl_Position = vec4(0.0, 0.0, 0.0, 1.0); {point_size} }}")
        info.fragment_source("void main() { fragColor = vec4(1.0, 0.0, 0.0, 1.0); }")
        info.fragment_out(0, 'VEC4', 'fragColor')
        return gpu.shader.create_from_info(info)

    def _draw_point(self, shader):
        """Draw a single point in the framebuffer.

        Returns the warnings raised by the draw call, and the number of pixels covered by the
        point. The latter is 0 when the draw call is skipped.
        """
        batch = self._make_point_batch()
        self.texture.clear(format='FLOAT', value=(0.0, 0.0, 0.0, 1.0))
        with warnings.catch_warnings(record=True) as caught:
            warnings.simplefilter("always")
            with self.framebuffer.bind():
                gpu.state.viewport_set(0, 0, 8, 8)
                batch.draw(shader)
                pixels = self.framebuffer.read_color(0, 0, 8, 8, 4, 0, 'FLOAT').to_list()
            gpu.shader.unbind()
        return caught, len([pixel for row in pixels for pixel in row if pixel[0] > 0.5])

    @staticmethod
    def _point_size_warnings(warnings_caught):
        return [
            warning for warning in warnings_caught
            if issubclass(warning.category, UserWarning)
            and "gl_PointSize" in str(warning.message)
        ]

    def test_shader_writes_point_size(self):
        """A shader that writes `gl_PointSize` is supported by every backend."""
        warnings_caught, drawn_pixels = self._draw_point(self._make_point_shader(True))
        self.assertEqual(warnings_caught, [])
        self.assertGreater(drawn_pixels, 0)

    def test_shader_without_point_size(self):
        """The shader is reported on every backend, but only Vulkan and Metal skip the draw."""
        warnings_caught, drawn_pixels = self._draw_point(self._make_point_shader(False))
        self.assertEqual(len(self._point_size_warnings(warnings_caught)), 1)
        # On OpenGL the draw is performed, but the point size is undefined as
        # `GL_PROGRAM_POINT_SIZE` is always enabled, so the drawn pixels depend on the driver.
        if gpu.platform.backend_type_get() in {"VULKAN", "METAL"}:
            # The draw call is skipped.
            self.assertEqual(drawn_pixels, 0)

    def test_deprecated_point_builtin(self):
        """Drawing points with a regular builtin still works on OpenGL."""
        warnings_caught, drawn_pixels = self._draw_point(gpu.shader.from_builtin('FLAT_COLOR'))
        self.assertTrue(any(issubclass(w.category, DeprecationWarning) for w in warnings_caught))
        self.assertEqual(len(self._point_size_warnings(warnings_caught)), 1)
        if gpu.platform.backend_type_get() in {"VULKAN", "METAL"}:
            self.assertEqual(drawn_pixels, 0)


class TestGpuTextureUpdate(unittest.TestCase):
    @staticmethod
    def _rgba8_payload(width, height):
        return [(index * 17 + 31) & 0xFF for index in range(width * height * 4)]

    def test_update_rgba8_ubyte_buffer(self):
        gpu.init()

        # Metal ties command-buffer lifetime to a render boundary. A texture read submits a
        # command buffer and asserts the boundary is open, which the cannot be guaranteed
        # from Python.
        if gpu.platform.backend_type_get() == "METAL":
            self.skipTest("Texture read requires a render boundary on Metal")

        payload = self._rgba8_payload(2, 2)
        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA8")

        tex.update(gpu.types.Buffer("UBYTE", len(payload), payload), format="UBYTE")

        self.assertEqual(memoryview(tex.read()).tobytes(), bytes(payload))

    def test_update_uses_ubyte_default_format(self):
        gpu.init()

        # See test_update_rgba8_ubyte_buffer: a texture read requires a render boundary on Metal.
        if gpu.platform.backend_type_get() == "METAL":
            self.skipTest("Texture read requires a render boundary on Metal")

        payload = self._rgba8_payload(2, 2)
        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA8")

        tex.update(gpu.types.Buffer("UBYTE", len(payload), payload))

        self.assertEqual(memoryview(tex.read()).tobytes(), bytes(payload))

    def test_update_rejects_float_buffer(self):
        gpu.init()

        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA8")
        data = gpu.types.Buffer("FLOAT", 16, [0.0] * 16)

        with self.assertRaises(ValueError):
            tex.update(data, format="UBYTE")

    def test_update_rejects_non_ubyte_format(self):
        gpu.init()

        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA8")
        data = gpu.types.Buffer("UBYTE", 16, [0] * 16)

        with self.assertRaises(ValueError):
            tex.update(data, format="FLOAT")

    def test_update_rejects_non_rgba8_texture(self):
        gpu.init()

        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA32F")
        data = gpu.types.Buffer("UBYTE", 16, [0] * 16)

        with self.assertRaises(ValueError):
            tex.update(data, format="UBYTE")

    def test_update_rejects_wrong_byte_count(self):
        gpu.init()

        tex = gpu.types.GPUTexture(size=(2, 2), format="RGBA8")
        data = gpu.types.Buffer("UBYTE", 15, [0] * 15)

        with self.assertRaises(ValueError):
            tex.update(data, format="UBYTE")

    def test_update_rejects_non_2d_texture(self):
        gpu.init()

        data = gpu.types.Buffer("UBYTE", 16, [0] * 16)
        for tex in (
            gpu.types.GPUTexture(size=4, format="RGBA8"),
            gpu.types.GPUTexture(size=(2, 2, 2), format="RGBA8"),
        ):
            with self.subTest(texture=repr(tex)):
                with self.assertRaises(ValueError):
                    tex.update(data, format="UBYTE")

    def test_update_rejects_array_and_cube_texture(self):
        gpu.init()

        data = gpu.types.Buffer("UBYTE", 16, [0] * 16)
        for tex in (
            gpu.types.GPUTexture(size=(2, 2), layers=2, format="RGBA8"),
            gpu.types.GPUTexture(size=2, is_cubemap=True, format="RGBA8"),
        ):
            with self.subTest(texture=repr(tex)):
                with self.assertRaises(ValueError):
                    tex.update(data, format="UBYTE")


if __name__ == "__main__":
    import sys

    sys.argv = [__file__] + (
        sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    )

    unittest.main()
