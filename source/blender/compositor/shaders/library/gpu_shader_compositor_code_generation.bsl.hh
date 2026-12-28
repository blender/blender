/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* The file contains the implementation of functions inserted by the GPUMatrial code generator,
 * this mainly contains the [type]_from_[type] implicit conversion functions. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_type_conversion.bsl.hh"

float float_from_float4(float4 value, float3 luminance_coefficients)
{
  return color_to_float(value, luminance_coefficients);
}

float float_from_float3(float3 value)
{
  return float3_to_float(value);
}

float float_from_float2(float2 value)
{
  return float2_to_float(value);
}

float float_from_int3(int3 value)
{
  return int3_to_float(value);
}

float float_from_int2(int2 value)
{
  return int2_to_float(value);
}

float float_from_int(int value)
{
  return int_to_float(value);
}

float float_from_bool(bool value)
{
  return bool_to_float(value);
}

float2 float2_from_float4(float4 value)
{
  return color_to_float2(value);
}

float2 float2_from_float3(float3 value)
{
  return float3_to_float2(value);
}

float2 float2_from_float(float value)
{
  return float_to_float2(value);
}

float2 float2_from_int3(int3 value)
{
  return int3_to_float2(value);
}

float2 float2_from_int2(int2 value)
{
  return int2_to_float2(value);
}

float2 float2_from_int(int value)
{
  return int_to_float2(value);
}

float2 float2_from_bool(bool value)
{
  return bool_to_float2(value);
}

float3 float3_from_float4(float4 value)
{
  return color_to_float3(value);
}

float3 float3_from_float2(float2 value)
{
  return float2_to_float3(value);
}

float3 float3_from_float(float value)
{
  return float_to_float3(value);
}

float3 float3_from_int3(int3 value)
{
  return int3_to_float3(value);
}

float3 float3_from_int2(int2 value)
{
  return int2_to_float3(value);
}

float3 float3_from_int(int value)
{
  return int_to_float3(value);
}

float3 float3_from_bool(bool value)
{
  return bool_to_float3(value);
}

float4 float4_from_float3(float3 value)
{
  return float3_to_color(value);
}

float4 float4_from_float2(float2 value)
{
  return float2_to_color(value);
}

float4 float4_from_float(float value)
{
  return float_to_color(value);
}

float4 float4_from_int3(int3 value)
{
  return int3_to_color(value);
}

float4 float4_from_int2(int2 value)
{
  return int2_to_color(value);
}

float4 float4_from_int(int value)
{
  return int_to_color(value);
}

float4 float4_from_bool(bool value)
{
  return bool_to_color(value);
}

float4 float4_from_float4x4(float4x4 mat)
{
  return float4x4_to_quaternion(mat);
}

float4x4 float4x4_from_float4(float4 value)
{
  return quaternion_to_float4x4(value);
}

int int_from_float4(float4 value, float3 luminance_coefficients)
{
  return color_to_int(value, luminance_coefficients);
}

int int_from_float3(float3 value)
{
  return float3_to_int(value);
}

int int_from_float2(float2 value)
{
  return float2_to_int(value);
}

int int_from_float(float value)
{
  return float_to_int(value);
}

int int_from_int3(int3 value)
{
  return int3_to_int(value);
}

int int_from_int2(int2 value)
{
  return int2_to_int(value);
}

int int_from_bool(bool value)
{
  return bool_to_int(value);
}

int2 int2_from_float4(float4 value)
{
  return float4_to_int2(value);
}

int2 int2_from_float3(float3 value)
{
  return float3_to_int2(value);
}

int2 int2_from_float2(float2 value)
{
  return float2_to_int2(value);
}

int2 int2_from_float(float value)
{
  return float_to_int2(value);
}

int2 int2_from_int3(int3 value)
{
  return int3_to_int2(value);
}

int2 int2_from_int(int value)
{
  return int_to_int2(value);
}

int2 int2_from_bool(bool value)
{
  return bool_to_int2(value);
}

int3 int3_from_float4(float4 value)
{
  return float4_to_int3(value);
}

int3 int3_from_float3(float3 value)
{
  return float3_to_int3(value);
}

int3 int3_from_float2(float2 value)
{
  return float2_to_int3(value);
}

int3 int3_from_float(float value)
{
  return float_to_int3(value);
}

int3 int3_from_int2(int2 value)
{
  return int2_to_int3(value);
}

int3 int3_from_int(int value)
{
  return int_to_int3(value);
}

int3 int3_from_bool(bool value)
{
  return bool_to_int3(value);
}

bool bool_from_float4(float4 value, float3 luminance_coefficients)
{
  return color_to_bool(value, luminance_coefficients);
}

bool bool_from_float3(float3 value)
{
  return float3_to_bool(value);
}

bool bool_from_float2(float2 value)
{
  return float2_to_bool(value);
}

bool bool_from_float(float value)
{
  return float_to_bool(value);
}

bool bool_from_int3(int3 value)
{
  return int3_to_bool(value);
}

bool bool_from_int2(int2 value)
{
  return int2_to_bool(value);
}

bool bool_from_int(int value)
{
  return int_to_bool(value);
}
