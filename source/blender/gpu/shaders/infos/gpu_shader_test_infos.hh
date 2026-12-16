/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#ifdef GPU_SHADER
#  pragma once
#  include "gpu_shader_compat.hh"

#  include "GPU_shader_shared.hh"
#endif

#include "gpu_shader_create_info.hh"

GPU_SHADER_CREATE_INFO(gpu_compute_1d_test)
LOCAL_GROUP_SIZE(1)
IMAGE(1, SFLOAT_32_32_32_32, write, image1D, img_output)
COMPUTE_SOURCE("gpu_compute_1d_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_2d_test)
LOCAL_GROUP_SIZE(1, 1)
IMAGE(1, SFLOAT_32_32_32_32, write, image2D, img_output)
COMPUTE_SOURCE("gpu_compute_2d_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_ibo_test)
LOCAL_GROUP_SIZE(1)
STORAGE_BUF(0, write, uint, out_indices[])
COMPUTE_SOURCE("gpu_compute_ibo_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_vbo_test)
LOCAL_GROUP_SIZE(1)
STORAGE_BUF(0, write, float4, out_positions[])
COMPUTE_SOURCE("gpu_compute_vbo_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_ssbo_test)
LOCAL_GROUP_SIZE(1)
STORAGE_BUF(0, write, int, data_out[])
COMPUTE_SOURCE("gpu_compute_ssbo_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_ssbo_binding_test)
LOCAL_GROUP_SIZE(1)
STORAGE_BUF(0, write, int, data0[])
STORAGE_BUF(1, write, int, data1[])
COMPUTE_SOURCE("gpu_compute_dummy_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Push constants. */
GPU_SHADER_CREATE_INFO(gpu_push_constants_base_test)
LOCAL_GROUP_SIZE(1)
STORAGE_BUF(0, write, float, data_out[])
COMPUTE_SOURCE("gpu_push_constants_test.glsl")
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_push_constants_test)
ADDITIONAL_INFO(gpu_push_constants_base_test)
PUSH_CONSTANT(float, float_in)
PUSH_CONSTANT(float2, vec2_in)
PUSH_CONSTANT(float3, vec3_in)
PUSH_CONSTANT(float4, vec4_in)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Push constants size test. */
GPU_SHADER_CREATE_INFO(gpu_push_constants_128bytes_test)
ADDITIONAL_INFO(gpu_push_constants_test)
PUSH_CONSTANT_ARRAY(float, filler, 20)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_push_constants_256bytes_test)
ADDITIONAL_INFO(gpu_push_constants_128bytes_test)
PUSH_CONSTANT_ARRAY(float, filler2, 32)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_push_constants_512bytes_test)
ADDITIONAL_INFO(gpu_push_constants_256bytes_test)
PUSH_CONSTANT_ARRAY(float, filler3, 64)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_push_constants_8192bytes_test)
ADDITIONAL_INFO(gpu_push_constants_512bytes_test)
PUSH_CONSTANT_ARRAY(float, filler4, 1920)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_buffer_texture_test)
LOCAL_GROUP_SIZE(1)
SAMPLER(0, samplerBuffer, bufferTexture)
STORAGE_BUF(0, write, float, data_out[])
COMPUTE_SOURCE("gpu_buffer_texture_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_sampler_arg_buf_test)
/* Leave sampler 0 empty to cover the case of empty slot. */
SAMPLER(1, sampler2D, tex_1)
SAMPLER(2, sampler2D, tex_2)
SAMPLER(3, sampler2D, tex_3)
SAMPLER(4, sampler2D, tex_4)
SAMPLER(5, sampler2D, tex_5)
SAMPLER(6, sampler2D, tex_6)
SAMPLER(7, sampler2D, tex_7)
SAMPLER(8, sampler2D, tex_8)
SAMPLER(9, sampler2D, tex_9)
SAMPLER(10, sampler2D, tex_10)
SAMPLER(11, sampler2D, tex_11)
SAMPLER(12, sampler2D, tex_12)
SAMPLER(13, sampler2D, tex_13)
SAMPLER(14, sampler2D, tex_14)
SAMPLER(15, sampler2D, tex_15)
SAMPLER(16, sampler2D, tex_16)
SAMPLER(17, sampler2D, tex_17)
SAMPLER(18, sampler2D, tex_18)
STORAGE_BUF(0, write, float4, data_out[])
VERTEX_SOURCE("gpu_texture_test.glsl")
FRAGMENT_SOURCE("gpu_texture_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_texture_atomic_test)
LOCAL_GROUP_SIZE(32)
BUILTINS(BuiltinBits::TEXTURE_ATOMIC)
IMAGE(1, UINT_32, read_write, uimage2DAtomic, img_atomic_2D)
IMAGE(3, UINT_32, read_write, uimage2DArrayAtomic, img_atomic_2D_array)
IMAGE(5, UINT_32, read_write, uimage3DAtomic, img_atomic_3D)
STORAGE_BUF(0, write, int, data_out[])
PUSH_CONSTANT(bool, write_phase)
COMPUTE_SOURCE("gpu_texture_atomic_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Specialization constants. */

GPU_SHADER_CREATE_INFO(gpu_specialization_constants_base_test)
STORAGE_BUF(0, write, int, data_out[])
SPECIALIZATION_CONSTANT(float, float_in, 2)
SPECIALIZATION_CONSTANT(uint, uint_in, 3)
SPECIALIZATION_CONSTANT(int, int_in, 4)
SPECIALIZATION_CONSTANT(bool, bool_in, true)
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_compute_specialization_test)
LOCAL_GROUP_SIZE(1)
ADDITIONAL_INFO(gpu_specialization_constants_base_test)
COMPUTE_SOURCE("gpu_specialization_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_graphic_specialization_test)
ADDITIONAL_INFO(gpu_specialization_constants_base_test)
BUILTINS(BuiltinBits::POINT_SIZE)
VERTEX_SOURCE("gpu_specialization_test.glsl")
FRAGMENT_SOURCE("gpu_specialization_test.glsl")
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Runtime create info. */
GPU_SHADER_CREATE_INFO(gpu_framebuffer_subpass_input_test)
FRAGMENT_OUT(0, int, out_value)
GPU_SHADER_CREATE_END()

/* Runtime create info. */
GPU_SHADER_CREATE_INFO(gpu_framebuffer_layer_viewport_test)
FRAGMENT_OUT(0, int2, out_value)
GPU_SHADER_CREATE_END()

/* Ray tracing */
GPU_SHADER_CREATE_INFO(gpu_ray_query_test)
COMPUTE_SOURCE("gpu_ray_query_test.glsl")
LOCAL_GROUP_SIZE(1, 1, 1)
SPECIALIZATION_CONSTANT(uint, intersection_mask_in, 0u)
STORAGE_BUF(0, read, float4, ray_pos_in[])
STORAGE_BUF(1, read, float4, ray_dir_in[])
STORAGE_BUF(2, write, uint, hit_out[])
ACCELERATION_STRUCTURE(0, scene_as)
BUILTINS(BuiltinBits::RAY_QUERY)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Ray query from a fragment shader (one ray per fragment). */
GPU_SHADER_CREATE_INFO(gpu_ray_query_raster_test)
VERTEX_SOURCE("gpu_ray_query_raster_test.glsl")
FRAGMENT_SOURCE("gpu_ray_query_raster_test.glsl")
FRAGMENT_OUT(0, int, hit_out)
STORAGE_BUF(0, read, float4, ray_pos_in[])
STORAGE_BUF(1, read, float4, ray_dir_in[])
ACCELERATION_STRUCTURE(0, scene_as)
BUILTINS(BuiltinBits::RAY_QUERY | BuiltinBits::VERTEX_ID)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

/* Read the per-instance custom index (Metal userID) at the committed hit. */
GPU_SHADER_CREATE_INFO(gpu_ray_query_custom_index_test)
COMPUTE_SOURCE("gpu_ray_query_custom_index_test.glsl")
LOCAL_GROUP_SIZE(1, 1, 1)
STORAGE_BUF(0, read, float4, ray_pos_in[])
STORAGE_BUF(1, read, float4, ray_dir_in[])
STORAGE_BUF(2, write, uint, custom_index_out[])
ACCELERATION_STRUCTURE(0, scene_as)
BUILTINS(BuiltinBits::RAY_QUERY)
DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()

GPU_SHADER_CREATE_INFO(gpu_buffer_binding_array_test)
BUFFER_BINDING_ARRAY(0, read, float4, in_buffers)
BUFFER_BINDING_ARRAY(1, write, float4, out_buffers)
/* Runtime-only. Buffer binding arrays are Vulkan-only for now. */
/* TODO: Enable static compilation when Metal support is added and OpenGL backend is removed. */
// DO_STATIC_COMPILATION()
GPU_SHADER_CREATE_END()
