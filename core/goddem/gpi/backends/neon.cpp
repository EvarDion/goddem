/**************************************************************************/
/*  neon.cpp                                                              */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#if defined(GPI_COMPILED_NEON)

#include <arm_neon.h>

namespace GPI {
namespace Internal {

static inline float32x4_t _load4(const FloatArrayView &p_view, uint32_t p_index) {
	if (p_view.stride == 1) {
		return vld1q_f32(p_view.data + p_index);
	}
	const float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	float values[4] = {
		p[0],
		p[p_view.stride],
		p[2 * p_view.stride],
		p[3 * p_view.stride],
	};
	return vld1q_f32(values);
}

static inline void _store4(const FloatArrayWriter &p_view, uint32_t p_index, float32x4_t p_value) {
	if (p_view.stride == 1) {
		vst1q_f32(p_view.data + p_index, p_value);
		return;
	}
	float values[4];
	vst1q_f32(values, p_value);
	float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	p[0] = values[0];
	p[p_view.stride] = values[1];
	p[2 * p_view.stride] = values[2];
	p[3 * p_view.stride] = values[3];
}

void transform_positions_neon(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const float32x4_t x = _load4(p_in.x, i);
		const float32x4_t y = _load4(p_in.y, i);
		const float32x4_t z = _load4(p_in.z, i);

		const float32x4_t ox = vaddq_f32(vaddq_f32(vaddq_f32(vmulq_f32(_load4(p_transform.m00, i), x), vmulq_f32(_load4(p_transform.m01, i), y)), vmulq_f32(_load4(p_transform.m02, i), z)), _load4(p_transform.tx, i));
		const float32x4_t oy = vaddq_f32(vaddq_f32(vaddq_f32(vmulq_f32(_load4(p_transform.m10, i), x), vmulq_f32(_load4(p_transform.m11, i), y)), vmulq_f32(_load4(p_transform.m12, i), z)), _load4(p_transform.ty, i));
		const float32x4_t oz = vaddq_f32(vaddq_f32(vaddq_f32(vmulq_f32(_load4(p_transform.m20, i), x), vmulq_f32(_load4(p_transform.m21, i), y)), vmulq_f32(_load4(p_transform.m22, i), z)), _load4(p_transform.tz, i));

		_store4(r_out.x, i, ox);
		_store4(r_out.y, i, oy);
		_store4(r_out.z, i, oz);
	}
	if (i < p_count) {
		transform_positions_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

static inline void _accumulate_aabb_axis(float32x4_t &r_tmin, float32x4_t &r_tmax, const FloatArrayView &p_m0, const FloatArrayView &p_m1, const FloatArrayView &p_m2, const float32x4_t p_min[3], const float32x4_t p_max[3], uint32_t p_index) {
	const FloatArrayView *rows[3] = { &p_m0, &p_m1, &p_m2 };
	for (int j = 0; j < 3; j++) {
		const float32x4_t basis = _load4(*rows[j], p_index);
		const float32x4_t e = vmulq_f32(basis, p_min[j]);
		const float32x4_t f = vmulq_f32(basis, p_max[j]);
		// Scalar branch is `e < f`; false (including NaN) selects f for tmin and e for tmax.
		const uint32x4_t mask = vcgtq_f32(f, e);
		r_tmin = vaddq_f32(r_tmin, vbslq_f32(mask, e, f));
		r_tmax = vaddq_f32(r_tmax, vbslq_f32(mask, f, e));
	}
}

void transform_aabbs_neon(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const float32x4_t mins[3] = { _load4(p_in.min_x, i), _load4(p_in.min_y, i), _load4(p_in.min_z, i) };
		const float32x4_t maxs[3] = { _load4(p_in.max_x, i), _load4(p_in.max_y, i), _load4(p_in.max_z, i) };

		float32x4_t tmin_x = _load4(p_transform.tx, i);
		float32x4_t tmax_x = tmin_x;
		float32x4_t tmin_y = _load4(p_transform.ty, i);
		float32x4_t tmax_y = tmin_y;
		float32x4_t tmin_z = _load4(p_transform.tz, i);
		float32x4_t tmax_z = tmin_z;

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

void classify_aabbs_frustum_neon(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count) {
	const float32x4_t zero = vdupq_n_f32(0.0f);
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const float32x4_t min_x = _load4(p_in.min_x, i);
		const float32x4_t min_y = _load4(p_in.min_y, i);
		const float32x4_t min_z = _load4(p_in.min_z, i);
		const float32x4_t max_x = _load4(p_in.max_x, i);
		const float32x4_t max_y = _load4(p_in.max_y, i);
		const float32x4_t max_z = _load4(p_in.max_z, i);

		uint32x4_t rejected = vdupq_n_u32(0);
		for (uint32_t p = 0; p < p_frustum.plane_count; p++) {
			const float32x4_t x = p_frustum.choose_max[p][0] ? max_x : min_x;
			const float32x4_t y = p_frustum.choose_max[p][1] ? max_y : min_y;
			const float32x4_t z = p_frustum.choose_max[p][2] ? max_z : min_z;
			const float32x4_t dot = vaddq_f32(vaddq_f32(vmulq_f32(vdupq_n_f32(p_frustum.nx[p]), x), vmulq_f32(vdupq_n_f32(p_frustum.ny[p]), y)), vmulq_f32(vdupq_n_f32(p_frustum.nz[p]), z));
			const float32x4_t dist = vsubq_f32(dot, vdupq_n_f32(p_frustum.d[p]));
			rejected = vorrq_u32(rejected, vcgeq_f32(dist, zero));
		}
		uint32_t mask[4];
		vst1q_u32(mask, rejected);
		r_visible[i + 0] = mask[0] ? 0 : 1;
		r_visible[i + 1] = mask[1] ? 0 : 1;
		r_visible[i + 2] = mask[2] ? 0 : 1;
		r_visible[i + 3] = mask[3] ? 0 : 1;
	}
	if (i < p_count) {
		classify_aabbs_frustum_scalar(p_in, p_frustum, r_visible, i, p_count);
	}
}

} // namespace Internal
} // namespace GPI

#endif // GPI_COMPILED_NEON
