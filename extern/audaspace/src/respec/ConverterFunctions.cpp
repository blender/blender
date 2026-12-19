/*******************************************************************************
 * Copyright 2009-2016 Jörg Müller
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 ******************************************************************************/

#include "respec/ConverterFunctions.h"

#include <cmath>
#include <cstdint>

static constexpr int32_t U8_OFFSET = 0x80;

static constexpr int32_t S8_MAX = 0x7F;
static constexpr int32_t S8_MIN = -0x80;
static constexpr int32_t S16_MAX = 0x7FFF;
static constexpr int32_t S16_MIN = -0x8000;
static constexpr int32_t S24_MAX = 0x7FFFFF;
static constexpr int32_t S24_MIN = -0x800000;
static constexpr int32_t S32_MAX = INT32_MAX;
static constexpr int32_t S32_MIN = INT32_MIN;

static constexpr double S8_SCALE = 128.0;
static constexpr double S16_SCALE = 32768.0;
static constexpr double S24_SCALE = 8388608.0;
static constexpr double S32_SCALE = 2147483648.0;

AUD_NAMESPACE_BEGIN

static inline int32_t read_s24_be(const data_t* p)
{
	return ((int32_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8)) >> 8;
}

static inline int32_t read_s24_le(const data_t* p)
{
	return ((int32_t)((uint32_t)p[2] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 8)) >> 8;
}

static inline void write_s24_be(data_t* p, int32_t v)
{
	p[0] = (data_t)(v >> 16);
	p[1] = (data_t)(v >> 8);
	p[2] = (data_t)v;
}

static inline void write_s24_le(data_t* p, int32_t v)
{
	p[2] = (data_t)(v >> 16);
	p[1] = (data_t)(v >> 8);
	p[0] = (data_t)v;
}

template <typename T>
static inline int32_t quantize(T sample, T scale, int32_t min, int32_t max)
{
	T v = sample * scale;
	if(v >= (T)max)
		return max;
	if(v <= (T)min)
		return min;
	return (int32_t)std::lrint(v);
}

void convert_u8_s16(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = (int16_t)((source[i] - U8_OFFSET) * (1 << 8));
}

void convert_u8_s24_be(data_t* target, data_t* source, int length)
{
	for(int i = length - 1; i >= 0; i--)
	{
		data_t s = source[i];
		target[i*3] = s ^ U8_OFFSET;
		target[i*3+1] = 0;
		target[i*3+2] = 0;
	}
}

void convert_u8_s24_le(data_t* target, data_t* source, int length)
{
	for(int i = length - 1; i >= 0; i--)
	{
		data_t s = source[i];
		target[i*3+2] = s ^ U8_OFFSET;
		target[i*3+1] = 0;
		target[i*3] = 0;
	}
}

void convert_u8_s32(data_t* target, data_t* source, int length)
{
	int32_t* t = (int32_t*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = (source[i] - U8_OFFSET) * (1 << 24);
}

void convert_u8_float(data_t* target, data_t* source, int length)
{
	float* t = (float*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = (source[i] - U8_OFFSET) / (float)S8_SCALE;
}

void convert_u8_double(data_t* target, data_t* source, int length)
{
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = (source[i] - U8_OFFSET) / S8_SCALE;
}

void convert_s16_u8(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	for(int i = 0; i < length; i++)
		target[i] = (data_t)((s[i] >> 8) + U8_OFFSET);
}

void convert_s16_s24_be(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	for(int i = length - 1; i >= 0; i--)
		write_s24_be(target + i*3, s[i] * (1 << 8));
}

void convert_s16_s24_le(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	for(int i = length - 1; i >= 0; i--)
		write_s24_le(target + i*3, s[i] * (1 << 8));
}

void convert_s16_s32(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	int32_t* t = (int32_t*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = s[i] * (1 << 16);
}

void convert_s16_float(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	float* t = (float*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = s[i] / (float)S16_SCALE;
}

void convert_s16_double(data_t* target, data_t* source, int length)
{
	int16_t* s = (int16_t*) source;
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = s[i] / S16_SCALE;
}

void convert_s24_u8_be(data_t* target, data_t* source, int length)
{
	for(int i = 0; i < length; i++)
		target[i] = source[i*3] ^ U8_OFFSET;
}

void convert_s24_u8_le(data_t* target, data_t* source, int length)
{
	for(int i = 0; i < length; i++)
		target[i] = source[i*3+2] ^ U8_OFFSET;
}

void convert_s24_s16_be(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	for(int i = 0; i < length; i++)
		t[i] = (int16_t)(read_s24_be(source + i*3) >> 8);
}

void convert_s24_s16_le(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	for(int i = 0; i < length; i++)
		t[i] = (int16_t)(read_s24_le(source + i*3) >> 8);
}

void convert_s24_s24(data_t* target, data_t* source, int length)
{
	std::memmove(target, source, length * 3);
}

void convert_s24_s32_be(data_t* target, data_t* source, int length)
{
	int32_t* t = (int32_t*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_be(source + i*3) * (1 << 8);
}

void convert_s24_s32_le(data_t* target, data_t* source, int length)
{
	int32_t* t = (int32_t*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_le(source + i*3) * (1 << 8);
}

void convert_s24_float_be(data_t* target, data_t* source, int length)
{
	float* t = (float*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_be(source + i*3) / (float)S24_SCALE;
}

void convert_s24_float_le(data_t* target, data_t* source, int length)
{
	float* t = (float*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_le(source + i*3) / (float)S24_SCALE;
}

void convert_s24_double_be(data_t* target, data_t* source, int length)
{
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_be(source + i*3) / S24_SCALE;
}

void convert_s24_double_le(data_t* target, data_t* source, int length)
{
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = read_s24_le(source + i*3) / S24_SCALE;
}

void convert_s32_u8(data_t* target, data_t* source, int length)
{
	int32_t* s = (int32_t*) source;
	for(int i = 0; i < length; i++)
		target[i] = (data_t)((s[i] >> 24) + U8_OFFSET);
}

void convert_s32_s16(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	int32_t* s = (int32_t*) source;
	for(int i = 0; i < length; i++)
		t[i] = (int16_t)(s[i] >> 16);
}

void convert_s32_s24_be(data_t* target, data_t* source, int length)
{
	int32_t* s = (int32_t*) source;
	for(int i = 0; i < length; i++)
		write_s24_be(target + i*3, s[i] >> 8);
}

void convert_s32_s24_le(data_t* target, data_t* source, int length)
{
	int32_t* s = (int32_t*) source;
	for(int i = 0; i < length; i++)
		write_s24_le(target + i*3, s[i] >> 8);
}

void convert_s32_float(data_t* target, data_t* source, int length)
{
	int32_t* s = (int32_t*) source;
	float* t = (float*) target;
	for(int i = 0; i < length; i++)
		t[i] = (float)(s[i] / S32_SCALE);
}

void convert_s32_double(data_t* target, data_t* source, int length)
{
	int32_t* s = (int32_t*) source;
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = s[i] / S32_SCALE;
}

void convert_float_u8(data_t* target, data_t* source, int length)
{
	float* s = (float*) source;
	for(int i = 0; i < length; i++)
		target[i] = (data_t)(quantize<float>(s[i], S8_SCALE, S8_MIN, S8_MAX) + U8_OFFSET);
}

void convert_float_s16(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	float* s = (float*) source;
	for(int i = 0; i < length; i++)
		t[i] = (int16_t)quantize<float>(s[i], S16_SCALE, S16_MIN, S16_MAX);
}

void convert_float_s24_be(data_t* target, data_t* source, int length)
{
	float* s = (float*) source;
	for(int i = 0; i < length; i++)
		write_s24_be(target + i*3, quantize<float>(s[i], S24_SCALE, S24_MIN, S24_MAX));
}

void convert_float_s24_le(data_t* target, data_t* source, int length)
{
	float* s = (float*) source;
	for(int i = 0; i < length; i++)
		write_s24_le(target + i*3, quantize<float>(s[i], S24_SCALE, S24_MIN, S24_MAX));
}

void convert_float_s32(data_t* target, data_t* source, int length)
{
	int32_t* t = (int32_t*) target;
	float* s = (float*) source;
	for(int i = 0; i < length; i++)
		t[i] = quantize<double>(s[i], S32_SCALE, S32_MIN, S32_MAX);
}

void convert_float_double(data_t* target, data_t* source, int length)
{
	float* s = (float*) source;
	double* t = (double*) target;
	for(int i = length - 1; i >= 0; i--)
		t[i] = s[i];
}

void convert_double_u8(data_t* target, data_t* source, int length)
{
	double* s = (double*) source;
	for(int i = 0; i < length; i++)
		target[i] = (data_t)(quantize<double>(s[i], S8_SCALE, S8_MIN, S8_MAX) + U8_OFFSET);
}

void convert_double_s16(data_t* target, data_t* source, int length)
{
	int16_t* t = (int16_t*) target;
	double* s = (double*) source;
	for(int i = 0; i < length; i++)
		t[i] = (int16_t)quantize<double>(s[i], S16_SCALE, S16_MIN, S16_MAX);
}

void convert_double_s24_be(data_t* target, data_t* source, int length)
{
	double* s = (double*) source;
	for(int i = 0; i < length; i++)
		write_s24_be(target + i*3, quantize<double>(s[i], S24_SCALE, S24_MIN, S24_MAX));
}

void convert_double_s24_le(data_t* target, data_t* source, int length)
{
	double* s = (double*) source;
	for(int i = 0; i < length; i++)
		write_s24_le(target + i*3, quantize<double>(s[i], S24_SCALE, S24_MIN, S24_MAX));
}

void convert_double_s32(data_t* target, data_t* source, int length)
{
	int32_t* t = (int32_t*) target;
	double* s = (double*) source;
	for(int i = 0; i < length; i++)
		t[i] = quantize<double>(s[i], S32_SCALE, S32_MIN, S32_MAX);
}

void convert_double_float(data_t* target, data_t* source, int length)
{
	double* s = (double*) source;
	float* t = (float*) target;
	for(int i = 0; i < length; i++)
		t[i] = (float)s[i];
}

AUD_NAMESPACE_END
