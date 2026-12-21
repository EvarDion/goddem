/**************************************************************************/
/*  scalar.cpp                                                            */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

namespace GPI {
namespace Internal {

static inline float _load(const FloatArrayView &p_view, uint32_t p_index) {
	return p_view.data[(uint64_t)p_index * p_view.stride];
}

static inline float _load(const FloatArrayWriter &p_view, uint32_t p_index) {
	return p_view.data[(uint64_t)p_index * p_view.stride];
}

static inline void _store(const FloatArrayWriter &p_view, uint32_t p_index, float p_value) {
	p_view.data[(uint64_t)p_index * p_view.stride] = p_value;
}

void transform_positions_scalar(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		const float x = _load(p_in.x, i);
		const float y = _load(p_in.y, i);
		const float z = _load(p_in.z, i);

		const float ox = ((_load(p_transform.m00, i) * x + _load(p_transform.m01, i) * y) + _load(p_transform.m02, i) * z) + _load(p_transform.tx, i);
		const float oy = ((_load(p_transform.m10, i) * x + _load(p_transform.m11, i) * y) + _load(p_transform.m12, i) * z) + _load(p_transform.ty, i);
		const float oz = ((_load(p_transform.m20, i) * x + _load(p_transform.m21, i) * y) + _load(p_transform.m22, i) * z) + _load(p_transform.tz, i);

		_store(r_out.x, i, ox);
		_store(r_out.y, i, oy);
		_store(r_out.z, i, oz);
	}
}

static inline void _transform_aabb_scalar(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t i) {
	const float min_x = _load(p_in.min_x, i);
	const float min_y = _load(p_in.min_y, i);
	const float min_z = _load(p_in.min_z, i);
	const float max_x = _load(p_in.max_x, i);
	const float max_y = _load(p_in.max_y, i);
	const float max_z = _load(p_in.max_z, i);

	float tmin_x = _load(p_transform.tx, i);
	float tmax_x = tmin_x;
	float tmin_y = _load(p_transform.ty, i);
	float tmax_y = tmin_y;
	float tmin_z = _load(p_transform.tz, i);
	float tmax_z = tmin_z;

	const float mins[3] = { min_x, min_y, min_z };
	const float maxs[3] = { max_x, max_y, max_z };
	float *tmins[3] = { &tmin_x, &tmin_y, &tmin_z };
	float *tmaxs[3] = { &tmax_x, &tmax_y, &tmax_z };

	for (int axis = 0; axis < 3; axis++) {
		const FloatArrayView &m0 = axis == 0 ? p_transform.m00 : (axis == 1 ? p_transform.m10 : p_transform.m20);
		const FloatArrayView &m1 = axis == 0 ? p_transform.m01 : (axis == 1 ? p_transform.m11 : p_transform.m21);
		const FloatArrayView &m2 = axis == 0 ? p_transform.m02 : (axis == 1 ? p_transform.m12 : p_transform.m22);
		const FloatArrayView *rows[3] = { &m0, &m1, &m2 };
		for (int j = 0; j < 3; j++) {
			const float basis = _load(*rows[j], i);
			const float e = basis * mins[j];
			const float f = basis * maxs[j];
			if (e < f) {
				*tmins[axis] += e;
				*tmaxs[axis] += f;
			} else {
				*tmins[axis] += f;
				*tmaxs[axis] += e;
			}
		}
	}

	_store(r_out.min_x, i, tmin_x);
	_store(r_out.min_y, i, tmin_y);
	_store(r_out.min_z, i, tmin_z);
	_store(r_out.max_x, i, tmax_x);
	_store(r_out.max_y, i, tmax_y);
	_store(r_out.max_z, i, tmax_z);
}

void transform_aabbs_scalar(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		_transform_aabb_scalar(p_in, p_transform, r_out, i);
	}
}

static inline bool _classify_aabb_frustum_scalar(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint32_t i) {
	const float min_x = _load(p_in.min_x, i);
	const float min_y = _load(p_in.min_y, i);
	const float min_z = _load(p_in.min_z, i);
	const float max_x = _load(p_in.max_x, i);
	const float max_y = _load(p_in.max_y, i);
	const float max_z = _load(p_in.max_z, i);

	for (uint32_t p = 0; p < p_frustum.plane_count; p++) {
		const float x = p_frustum.choose_max[p][0] ? max_x : min_x;
		const float y = p_frustum.choose_max[p][1] ? max_y : min_y;
		const float z = p_frustum.choose_max[p][2] ? max_z : min_z;
		const float dist = ((p_frustum.nx[p] * x + p_frustum.ny[p] * y) + p_frustum.nz[p] * z) - p_frustum.d[p];
		if (dist >= 0.0f) {
			return false;
		}
	}
	return true;
}

void classify_aabbs_frustum_scalar(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		r_visible[i] = _classify_aabb_frustum_scalar(p_in, p_frustum, i) ? 1 : 0;
	}
}

} // namespace Internal
} // namespace GPI
