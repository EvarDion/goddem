/**************************************************************************/
/*  sse2.cpp                                                              */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#if defined(GPI_COMPILED_SSE2)

#include <emmintrin.h>

namespace GPI {
namespace Internal {

static inline __m128 _load4(const FloatArrayView &p_view, uint32_t p_index) {
	if (p_view.stride == 1) {
		return _mm_loadu_ps(p_view.data + p_index);
	}
	const float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	return _mm_set_ps(p[3 * p_view.stride], p[2 * p_view.stride], p[p_view.stride], p[0]);
}

static inline void _store4(const FloatArrayWriter &p_view, uint32_t p_index, __m128 p_value) {
	if (p_view.stride == 1) {
		_mm_storeu_ps(p_view.data + p_index, p_value);
		return;
	}
	alignas(16) float values[4];
	_mm_store_ps(values, p_value);
	float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	p[0] = values[0];
	p[p_view.stride] = values[1];
	p[2 * p_view.stride] = values[2];
	p[3 * p_view.stride] = values[3];
}

static inline __m128 _select_lt(__m128 p_a, __m128 p_b, __m128 p_mask) {
	// p_mask comes from p_a < p_b; choose p_a where true, p_b otherwise.
	return _mm_or_ps(_mm_and_ps(p_mask, p_a), _mm_andnot_ps(p_mask, p_b));
}

void transform_positions_sse2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const __m128 x = _load4(p_in.x, i);
		const __m128 y = _load4(p_in.y, i);
		const __m128 z = _load4(p_in.z, i);

		const __m128 ox = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_load4(p_transform.m00, i), x), _mm_mul_ps(_load4(p_transform.m01, i), y)), _mm_mul_ps(_load4(p_transform.m02, i), z)), _load4(p_transform.tx, i));
		const __m128 oy = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_load4(p_transform.m10, i), x), _mm_mul_ps(_load4(p_transform.m11, i), y)), _mm_mul_ps(_load4(p_transform.m12, i), z)), _load4(p_transform.ty, i));
		const __m128 oz = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_load4(p_transform.m20, i), x), _mm_mul_ps(_load4(p_transform.m21, i), y)), _mm_mul_ps(_load4(p_transform.m22, i), z)), _load4(p_transform.tz, i));

		_store4(r_out.x, i, ox);
		_store4(r_out.y, i, oy);
		_store4(r_out.z, i, oz);
	}
	if (i < p_count) {
		transform_positions_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

static inline void _accumulate_aabb_axis(__m128 &r_tmin, __m128 &r_tmax, const FloatArrayView &p_m0, const FloatArrayView &p_m1, const FloatArrayView &p_m2, const __m128 p_min[3], const __m128 p_max[3], uint32_t p_index) {
	const FloatArrayView *rows[3] = { &p_m0, &p_m1, &p_m2 };
	for (int j = 0; j < 3; j++) {
		const __m128 basis = _load4(*rows[j], p_index);
		const __m128 e = _mm_mul_ps(basis, p_min[j]);
		const __m128 f = _mm_mul_ps(basis, p_max[j]);
		const __m128 mask = _mm_cmplt_ps(e, f);
		const __m128 lo = _select_lt(e, f, mask);
		const __m128 hi = _select_lt(f, e, mask);
		r_tmin = _mm_add_ps(r_tmin, lo);
		r_tmax = _mm_add_ps(r_tmax, hi);
	}
}

void transform_aabbs_sse2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const __m128 mins[3] = { _load4(p_in.min_x, i), _load4(p_in.min_y, i), _load4(p_in.min_z, i) };
		const __m128 maxs[3] = { _load4(p_in.max_x, i), _load4(p_in.max_y, i), _load4(p_in.max_z, i) };

		__m128 tmin_x = _load4(p_transform.tx, i);
		__m128 tmax_x = tmin_x;
		__m128 tmin_y = _load4(p_transform.ty, i);
		__m128 tmax_y = tmin_y;
		__m128 tmin_z = _load4(p_transform.tz, i);
		__m128 tmax_z = tmin_z;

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

void classify_aabbs_frustum_sse2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count) {
	const __m128 zero = _mm_setzero_ps();
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const __m128 min_x = _load4(p_in.min_x, i);
		const __m128 min_y = _load4(p_in.min_y, i);
		const __m128 min_z = _load4(p_in.min_z, i);
		const __m128 max_x = _load4(p_in.max_x, i);
		const __m128 max_y = _load4(p_in.max_y, i);
		const __m128 max_z = _load4(p_in.max_z, i);

		__m128 rejected = zero;
		for (uint32_t p = 0; p < p_frustum.plane_count; p++) {
			const __m128 x = p_frustum.choose_max[p][0] ? max_x : min_x;
			const __m128 y = p_frustum.choose_max[p][1] ? max_y : min_y;
			const __m128 z = p_frustum.choose_max[p][2] ? max_z : min_z;
			const __m128 dot = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(p_frustum.nx[p]), x), _mm_mul_ps(_mm_set1_ps(p_frustum.ny[p]), y)), _mm_mul_ps(_mm_set1_ps(p_frustum.nz[p]), z));
			const __m128 dist = _mm_sub_ps(dot, _mm_set1_ps(p_frustum.d[p]));
			rejected = _mm_or_ps(rejected, _mm_cmpge_ps(dist, zero));
		}
		const int mask = _mm_movemask_ps(rejected);
		r_visible[i + 0] = (mask & 1) ? 0 : 1;
		r_visible[i + 1] = (mask & 2) ? 0 : 1;
		r_visible[i + 2] = (mask & 4) ? 0 : 1;
		r_visible[i + 3] = (mask & 8) ? 0 : 1;
	}
	if (i < p_count) {
		classify_aabbs_frustum_scalar(p_in, p_frustum, r_visible, i, p_count);
	}
}

} // namespace Internal
} // namespace GPI

#endif // GPI_COMPILED_SSE2
