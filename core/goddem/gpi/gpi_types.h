/**************************************************************************/
/*  gpi_types.h                                                           */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include <cstdint>

namespace GPI {

enum class Backend : uint32_t {
	AUTO = 0,
	SCALAR,
	SSE2,
	SSE41,
	AVX,
	AVX2,
	NEON,
	WASM_SIMD128,
	COUNT,
};

struct CpuFeatures {
	bool scalar = true;
	bool sse2 = false;
	bool sse41 = false;
	bool avx = false;
	bool avx2 = false;
	bool fma = false;
	bool neon = false;
	bool wasm_simd128 = false;
};

struct DispatchStats {
	uint64_t simd_calls = 0;
	uint64_t scalar_calls = 0;
	uint64_t simd_elements = 0;
	uint64_t scalar_elements = 0;
};

// Strided views let the same bulk API read contiguous SoA arrays (stride 1)
// or extract one field from an AoS struct (for example stride 6 for an AABB).
// Strides are measured in floats.
struct FloatArrayView {
	const float *data = nullptr;
	uint32_t stride = 1;
};

struct FloatArrayWriter {
	float *data = nullptr;
	uint32_t stride = 1;
};

struct PositionBatchView {
	FloatArrayView x;
	FloatArrayView y;
	FloatArrayView z;
};

struct PositionBatchWriter {
	FloatArrayWriter x;
	FloatArrayWriter y;
	FloatArrayWriter z;
};

// Affine row-major layout: m00 m01 m02 tx / m10 m11 m12 ty / m20 m21 m22 tz.
struct TransformBatchView {
	FloatArrayView m00, m01, m02, tx;
	FloatArrayView m10, m11, m12, ty;
	FloatArrayView m20, m21, m22, tz;
};

// Writable form of TransformBatchView for batch composition outputs.
struct TransformBatchWriter {
	FloatArrayWriter m00, m01, m02, tx;
	FloatArrayWriter m10, m11, m12, ty;
	FloatArrayWriter m20, m21, m22, tz;
};

// Bounds are stored as separate min/max corners.
struct AabbBatchView {
	FloatArrayView min_x, min_y, min_z;
	FloatArrayView max_x, max_y, max_z;
};

struct AabbBatchWriter {
	FloatArrayWriter min_x, min_y, min_z;
	FloatArrayWriter max_x, max_y, max_z;
};

// Six frustum planes in SoA form. choose_max[plane][axis] selects the AABB
// corner furthest along the plane normal (the same rule as Godot's
// InstanceBounds::in_frustum: normal component > 0 picks min, otherwise max).
struct FrustumPlanes {
	uint32_t plane_count = 0;
	float nx[6] = {};
	float ny[6] = {};
	float nz[6] = {};
	float d[6] = {};
	uint8_t choose_max[6][3] = {};

	void clear() {
		plane_count = 0;
	}

	void set_plane(uint32_t p_index, float p_nx, float p_ny, float p_nz, float p_d) {
		if (p_index >= 6) {
			return;
		}
		nx[p_index] = p_nx;
		ny[p_index] = p_ny;
		nz[p_index] = p_nz;
		d[p_index] = p_d;
		choose_max[p_index][0] = p_nx > 0.0f ? 0 : 1;
		choose_max[p_index][1] = p_ny > 0.0f ? 0 : 1;
		choose_max[p_index][2] = p_nz > 0.0f ? 0 : 1;
		if (p_index + 1 > plane_count) {
			plane_count = p_index + 1;
		}
	}
};

} // namespace GPI
