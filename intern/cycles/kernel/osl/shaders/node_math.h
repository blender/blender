/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "vector2.h"
#include "vector4.h"

#define vector3 point

float safe_divide(float a, float b)
{
  return (b != 0.0) ? a / b : 0.0;
}

vector safe_divide(vector a, vector b)
{
  return vector((b[0] != 0.0) ? a[0] / b[0] : 0.0,
                (b[1] != 0.0) ? a[1] / b[1] : 0.0,
                (b[2] != 0.0) ? a[2] / b[2] : 0.0);
}

float safe_modulo(float a, float b)
{
  return (b != 0.0) ? fmod(a, b) : 0.0;
}

float safe_floored_modulo(float a, float b)
{
  return (b != 0.0) ? a - floor(a / b) * b : 0.0;
}

float sqr(float a)
{
  return a * a;
}

/* There are two common ways of implementing a linear interpolation: result = a + t * (b - a) and
 * result = (1 - t) * a + t * b. The former variant is called "mix" in our code and it ensures that
 * result always changes monotonically when t increases monotonically. This comes at the cost of
 * the fact that generally result != b when t == 1, which becomes particularly noticeable when the
 * magnitudes of a and b are vastly different. The latter variant is called
 * "endvalue_preserving_mix" in our code ensures that result == b when t == 1. This comes at the
 * cost of an additional multiplication step compared to the former version and the fact that
 * result may not change monotonically when a and b have different signs and t increases
 * monotonically, which however isn't noticeable in most cases as long as monotony isn't explicitly
 * required. In general, "endvalue_preserving_mix" should be preferred over "mix" when it is
 * important that result == b when t == 1 or when a and b may have vastly different magnitudes.
 *
 * The mix formula needs to be (1 - t) * a + t * b for consistency with SVM and EEVEE. However
 * the OSL optimizer specifically optimizes mix() to skip evaluating one side when the factor is
 * 0 or 1. Luckily it implements the same formula, so we can just use it. */
float endvalue_preserving_mix(float a, float b, float t)
{
  return mix(a, b, t);
}

vector2 endvalue_preserving_mix(vector2 a, vector2 b, float t)
{
  return (1.0 - t) * a + t * b;
}

vector2 endvalue_preserving_mix(vector2 a, vector2 b, vector2 t)
{
  return (vector2(1.0, 1.0) - t) * a + t * b;
}

vector3 endvalue_preserving_mix(vector3 a, vector3 b, float t)
{
  return mix(a, b, t);
}

vector3 endvalue_preserving_mix(vector3 a, vector3 b, vector3 t)
{
  return mix(a, b, t);
}

vector4 endvalue_preserving_mix(vector4 a, vector4 b, float t)
{
  return (1.0 - t) * a + t * b;
}

vector4 endvalue_preserving_mix(vector4 a, vector4 b, vector4 t)
{
  return (vector4(1.0, 1.0, 1.0, 1.0) - t) * a + t * b;
}

/* The float and vector3 overloads are already defined in stdosl.h.
 *
 * float round(float a)
 * {
 *   return floor(a + 0.5);
 * }
 *
 * vector3 round(vector3 a)
 * {
 *   return vector3(floor(a.x + 0.5), floor(a.y + 0.5), floor(a.z + 0.5));
 * } */

vector2 round(vector2 a)
{
  return vector2(floor(a.x + 0.5), floor(a.y + 0.5));
}

vector4 round(vector4 a)
{
  return vector4(floor(a.x + 0.5), floor(a.y + 0.5), floor(a.z + 0.5), floor(a.w + 0.5));
}

float fract(float a)
{
  return a - floor(a);
}

/* See: https://www.iquilezles.org/www/articles/smin/smin.htm. */
float smoothmin(float a, float b, float c)
{
  if (c != 0.0) {
    float h = max(c - abs(a - b), 0.0) / c;
    return min(a, b) - h * h * h * c * (1.0 / 6.0);
  }
  else {
    return min(a, b);
  }
}

float pingpong(float a, float b)
{
  return (b != 0.0) ? abs(fract((a - b) / (b * 2.0)) * b * 2.0 - b) : 0.0;
}

float safe_sqrt(float a)
{
  return (a > 0.0) ? sqrt(a) : 0.0;
}

float safe_log(float a, float b)
{
  return (a > 0.0 && b > 0.0) ? log(a) / log(b) : 0.0;
}

vector project(vector v, vector v_proj)
{
  float lenSquared = dot(v_proj, v_proj);
  return (lenSquared != 0.0) ? (dot(v, v_proj) / lenSquared) * v_proj : vector(0.0);
}

vector snap(vector a, vector b)
{
  return floor(safe_divide(a, b)) * b;
}

/* Adapted from GODOT-engine math_funcs.h. */
float wrap(float value, float max, float min)
{
  float range = max - min;
  return (range != 0.0) ? value - (range * floor((value - min) / range)) : min;
}

point wrap(point value, point max, point min)
{
  return point(wrap(value[0], max[0], min[0]),
               wrap(value[1], max[1], min[1]),
               wrap(value[2], max[2], min[2]));
}

/* Built in OSL faceforward is `(dot(I, Nref) > 0) ? -N : N;` which is different to
 * GLSL `dot(Nref, I) < 0 ? N : -N` for zero values. */
point compatible_faceforward(point vec, point incident, point reference)
{
  return dot(reference, incident) < 0.0 ? vec : -vec;
}

matrix euler_to_mat(point euler)
{
  float cx = cos(euler[0]);
  float cy = cos(euler[1]);
  float cz = cos(euler[2]);
  float sx = sin(euler[0]);
  float sy = sin(euler[1]);
  float sz = sin(euler[2]);
  matrix mat = matrix(1.0);
  mat[0][0] = cy * cz;
  mat[0][1] = cy * sz;
  mat[0][2] = -sy;
  mat[1][0] = sy * sx * cz - cx * sz;
  mat[1][1] = sy * sx * sz + cx * cz;
  mat[1][2] = cy * sx;
  +mat[2][0] = sy * cx * cz + sx * sz;
  mat[2][1] = sy * cx * sz - sx * cz;
  mat[2][2] = cy * cx;
  return mat;
}

float average(point a)
{
  return (a[0] + a[1] + a[2]) * (1.0 / 3.0);
}

float saturate(float f)
{
  return clamp(f, 0.0, 1.0);
}

color saturate(color c)
{
  return clamp(c, color(0.0), color(1.0));
}

float reduce_min(vector v)
{
  return min(min(v[0], v[1]), v[2]);
}
