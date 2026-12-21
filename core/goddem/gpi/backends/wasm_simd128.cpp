/**************************************************************************/
/*  wasm_simd128.cpp                                                      */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#if defined(GPI_COMPILED_WASM_SIMD128)

#include <wasm_simd128.h>

namespace GPI {
namespace Internal {

static inline v128_t _load4(const FloatArrayView &p_view, uint32_t p_index) {
	if (p_view.stride == 1) {
		return wasm_v128_load(p_view.data + p_index);
	}
	const float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	float values[4] = {
		p[0],
		p[p_view.stride],
		p[2 * p_view.stride],
		p[3 * p_view.stride],
	};
	return wasm_v128_load(values);
}

static inline void _store4(const FloatArrayWriter &p_view, uint32_t p_index, v128_t p_value) {
	if (p_view.stride == 1) {
		wasm_v128_store(p_view.data + p_index, p_value);
		return;
	}
	float values[4];
	wasm_v128_store(values, p_value);
	float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	p[0] = values[0];
	p[p_view.stride] = values[1];
	p[2 * p_view.stride] = values[2];
	p[3 * p_view.stride] = values[3];
}

static inline v128_t _select_lt(v128_t p_a, v128_t p_b, v128_t p_mask) {
	// p_mask comes from p_a < p_b; choose p_a where true, p_b otherwise.
	return wasm_v128_bitselect(p_a, p_b, p_mask);
}

void transform_positions_wasm_simd128(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const v128_t x = _load4(p_in.x, i);
		const v128_t y = _load4(p_in.y, i);
		const v128_t z = _load4(p_in.z, i);

		const v128_t ox = wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(_load4(p_transform.m00, i), x), wasm_f32x4_mul(_load4(p_transform.m01, i), y)), wasm_f32x4_mul(_load4(p_transform.m02, i), z)), _load4(p_transform.tx, i));
		const v128_t oy = wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(_load4(p_transform.m10, i), x), wasm_f32x4_mul(_load4(p_transform.m11, i), y)), wasm_f32x4_mul(_load4(p_transform.m12, i), z)), _load4(p_transform.ty, i));
		const v128_t oz = wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(_load4(p_transform.m20, i), x), wasm_f32x4_mul(_load4(p_transform.m21, i), y)), wasm_f32x4_mul(_load4(p_transform.m22, i), z)), _load4(p_transform.tz, i));

		_store4(r_out.x, i, ox);
		_store4(r_out.y, i, oy);
		_store4(r_out.z, i, oz);
	}
	if (i < p_count) {
		transform_positions_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

static inline void _accumulate_aabb_axis(v128_t &r_tmin, v128_t &r_tmax, const FloatArrayView &p_m0, const FloatArrayView &p_m1, const FloatArrayView &p_m2, const v128_t p_min[3], const v128_t p_max[3], uint32_t p_index) {
	const FloatArrayView *rows[3] = { &p_m0, &p_m1, &p_m2 };
	for (int j = 0; j < 3; j++) {
		const v128_t basis = _load4(*rows[j], p_index);
		const v128_t e = wasm_f32x4_mul(basis, p_min[j]);
		const v128_t f = wasm_f32x4_mul(basis, p_max[j]);
		const v128_t mask = wasm_f32x4_lt(e, f);
		r_tmin = wasm_f32x4_add(r_tmin, _select_lt(e, f, mask));
		r_tmax = wasm_f32x4_add(r_tmax, _select_lt(f, e, mask));
	}
}

void transform_aabbs_wasm_simd128(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const v128_t mins[3] = { _load4(p_in.min_x, i), _load4(p_in.min_y, i), _load4(p_in.min_z, i) };
		const v128_t maxs[3] = { _load4(p_in.max_x, i), _load4(p_in.max_y, i), _load4(p_in.max_z, i) };

		v128_t tmin_x = _load4(p_transform.tx, i);
		v128_t tmax_x = tmin_x;
		v128_t tmin_y = _load4(p_transform.ty, i);
		v128_t tmax_y = tmin_y;
		v128_t tmin_z = _load4(p_transform.tz, i);
		v128_t tmax_z = tmin_z;

		_accumulate_aabb_axis(tmin_x, tmax_x, p_transform.m00, p_transform.m01, p_transform.m02, mins, maxs, i);
		_accumulate_aabb_axis(tmin_y, tmax_y, p_transform.m10, p_transform.m11, p_transform.m12, mins, maxs, i);
		_accumulate_aabb_axis(tmin_z, tmax_z, p_transform.m20, p_transform.m21, p_transform.m22, mins, maxs, i);

		_store4(r_out.min_x, i, tmin_x);
		_store4(r_out.min_y, i, tmin_y);
		_store4(r_out.min_z, i, tmin_z);
		_store4(r_out.max_x, i, tmax_x);
		_store4(r_out.max_y, i, tmax_y);
		_store4(r_out.max_z, i, tmax_z);
	}
	if (i < p_count) {
		transform_aabbs_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

void compose_affines_wasm_simd128(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const v128_t a00 = _load4(p_a.m00, i), a01 = _load4(p_a.m01, i), a02 = _load4(p_a.m02, i), atx = _load4(p_a.tx, i);
		const v128_t a10 = _load4(p_a.m10, i), a11 = _load4(p_a.m11, i), a12 = _load4(p_a.m12, i), aty = _load4(p_a.ty, i);
		const v128_t a20 = _load4(p_a.m20, i), a21 = _load4(p_a.m21, i), a22 = _load4(p_a.m22, i), atz = _load4(p_a.tz, i);
		const v128_t b00 = _load4(p_b.m00, i), b01 = _load4(p_b.m01, i), b02 = _load4(p_b.m02, i), btx = _load4(p_b.tx, i);
		const v128_t b10 = _load4(p_b.m10, i), b11 = _load4(p_b.m11, i), b12 = _load4(p_b.m12, i), bty = _load4(p_b.ty, i);
		const v128_t b20 = _load4(p_b.m20, i), b21 = _load4(p_b.m21, i), b22 = _load4(p_b.m22, i), btz = _load4(p_b.tz, i);

#define GPI_AFFINE_ROW(am0, am1, am2, bm0, bm1, bm2) \
	wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(am0, bm0), wasm_f32x4_mul(am1, bm1)), wasm_f32x4_mul(am2, bm2))
#define GPI_AFFINE_ORIGIN(am0, am1, am2, bm0, bm1, bm2, atv) \
	wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(am0, bm0), wasm_f32x4_mul(am1, bm1)), wasm_f32x4_mul(am2, bm2)), atv)

		_store4(r_out.m00, i, GPI_AFFINE_ROW(a00, a01, a02, b00, b10, b20));
		_store4(r_out.m01, i, GPI_AFFINE_ROW(a00, a01, a02, b01, b11, b21));
		_store4(r_out.m02, i, GPI_AFFINE_ROW(a00, a01, a02, b02, b12, b22));
		_store4(r_out.tx, i, GPI_AFFINE_ORIGIN(a00, a01, a02, btx, bty, btz, atx));
		_store4(r_out.m10, i, GPI_AFFINE_ROW(a10, a11, a12, b00, b10, b20));
		_store4(r_out.m11, i, GPI_AFFINE_ROW(a10, a11, a12, b01, b11, b21));
		_store4(r_out.m12, i, GPI_AFFINE_ROW(a10, a11, a12, b02, b12, b22));
		_store4(r_out.ty, i, GPI_AFFINE_ORIGIN(a10, a11, a12, btx, bty, btz, aty));
		_store4(r_out.m20, i, GPI_AFFINE_ROW(a20, a21, a22, b00, b10, b20));
		_store4(r_out.m21, i, GPI_AFFINE_ROW(a20, a21, a22, b01, b11, b21));
		_store4(r_out.m22, i, GPI_AFFINE_ROW(a20, a21, a22, b02, b12, b22));
		_store4(r_out.tz, i, GPI_AFFINE_ORIGIN(a20, a21, a22, btx, bty, btz, atz));

#undef GPI_AFFINE_ROW
#undef GPI_AFFINE_ORIGIN
	}
	if (i < p_count) {
		compose_affines_scalar(p_a, p_b, r_out, i, p_count);
	}
}

void classify_aabbs_frustum_wasm_simd128(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count) {
	const v128_t zero = wasm_f32x4_splat(0.0f);
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const v128_t min_x = _load4(p_in.min_x, i);
		const v128_t min_y = _load4(p_in.min_y, i);
		const v128_t min_z = _load4(p_in.min_z, i);
		const v128_t max_x = _load4(p_in.max_x, i);
		const v128_t max_y = _load4(p_in.max_y, i);
		const v128_t max_z = _load4(p_in.max_z, i);

		v128_t rejected = wasm_i32x4_splat(0);
		for (uint32_t p = 0; p < p_frustum.plane_count; p++) {
			const v128_t x = p_frustum.choose_max[p][0] ? max_x : min_x;
			const v128_t y = p_frustum.choose_max[p][1] ? max_y : min_y;
			const v128_t z = p_frustum.choose_max[p][2] ? max_z : min_z;
			const v128_t dot = wasm_f32x4_add(wasm_f32x4_add(wasm_f32x4_mul(wasm_f32x4_splat(p_frustum.nx[p]), x), wasm_f32x4_mul(wasm_f32x4_splat(p_frustum.ny[p]), y)), wasm_f32x4_mul(wasm_f32x4_splat(p_frustum.nz[p]), z));
			const v128_t dist = wasm_f32x4_sub(dot, wasm_f32x4_splat(p_frustum.d[p]));
			rejected = wasm_v128_or(rejected, wasm_f32x4_ge(dist, zero));
		}
		r_visible[i + 0] = wasm_i32x4_extract_lane(rejected, 0) ? 0 : 1;
		r_visible[i + 1] = wasm_i32x4_extract_lane(rejected, 1) ? 0 : 1;
		r_visible[i + 2] = wasm_i32x4_extract_lane(rejected, 2) ? 0 : 1;
		r_visible[i + 3] = wasm_i32x4_extract_lane(rejected, 3) ? 0 : 1;
	}
	if (i < p_count) {
		classify_aabbs_frustum_scalar(p_in, p_frustum, r_visible, i, p_count);
	}
}

} // namespace Internal
} // namespace GPI

#endif // GPI_COMPILED_WASM_SIMD128
