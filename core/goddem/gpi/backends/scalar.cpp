/**************************************************************************/
/*  scalar.cpp                                                            */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

/**
 * @file scalar.cpp
 * Portable scalar reference kernels for GPI.
 *
 * Purpose: Implements every GPI batch operation without SIMD intrinsics so
 * unsupported CPUs, small batches and tails have a bit-identical reference
 * path.
 * Thread safety: Reentrant for disjoint buffers; callers must not overlap
 * input and output views.
 * Performance: Plain loops; used for tails and tiny batches where SIMD setup
 * would dominate.
 * Limitations: Not vectorized; latency-sensitive callers should use SIMD for
 * large batches.
 */

#include "core/goddem/gpi/gpi_internal.h"

namespace GPI {
namespace Internal {

/**
 * Loads one float from a read-only strided view.
 * Purpose: Abstracts SoA/AoS addressing for the scalar reference kernels.
 * Parameters: p_view - source view; p_index - logical element index.
 * Returns: float value at p_view.data[p_index * p_view.stride].
 * Side effects: None.
 * Thread safety: Pure read; caller must keep the backing array alive.
 * Performance: O(1); inlined into reference loops.
 * Limitations: No bounds checking.
 */
static inline float _load(const FloatArrayView &p_view, uint32_t p_index) {
	return p_view.data[(uint64_t)p_index * p_view.stride];
}

/**
 * Loads one float through a writer view (read-back helper).
 * Purpose: Lets shared helpers read from a writer view without exposing the
 * pointer layout.
 * Parameters: p_view - source writer view; p_index - logical element index.
 * Returns: float value at p_view.data[p_index * p_view.stride].
 * Side effects: None.
 * Thread safety: Pure read; caller owns the backing array.
 * Performance: O(1); inlined.
 * Limitations: No bounds checking; semantically only valid when the writer's
 * storage was initialised by the caller.
 */
static inline float _load(const FloatArrayWriter &p_view, uint32_t p_index) {
	return p_view.data[(uint64_t)p_index * p_view.stride];
}

/**
 * Stores one float into a strided writer view.
 * Purpose: Abstracts SoA/AoS output addressing for scalar kernels.
 * Parameters: p_view - destination writer; p_index - logical element index;
 * p_value - value to store.
 * Returns: Nothing.
 * Side effects: Writes p_view.data[p_index * p_view.stride].
 * Thread safety: Not safe for overlapping writes across threads.
 * Performance: O(1); inlined.
 * Limitations: No bounds checking.
 */
static inline void _store(const FloatArrayWriter &p_view, uint32_t p_index, float p_value) {
	p_view.data[(uint64_t)p_index * p_view.stride] = p_value;
}

/**
 * See gpi_internal.h: scalar reference point transform for [p_from, p_to).
 * Purpose: Reference implementation matching the SIMD kernels' operation
 * order exactly.
 * Parameters: p_in - input point components; p_transform - per-element
 * affines; r_out - output components; p_from/p_to - element range.
 * Returns: Nothing.
 * Side effects: Writes r_out[p_from..p_to).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_to - p_from) with strided loads/stores.
 * Limitations: No aliasing checks; p_from must be <= p_to.
 */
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

/**
 * Transforms one AABB with Godot-compatible min/max component ordering.
 * Purpose: Shared per-element helper for transform_aabbs_scalar().
 * Parameters: p_in - input bounds; p_transform - per-element affine;
 * r_out - transformed bounds; i - element index.
 * Returns: Nothing.
 * Side effects: Writes the transformed min/max streams at index i.
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(1) with 18 multiply-adds.
 * Limitations: If the basis product comparison is false (including NaN), the
 * scalar branch follows the upstream in_frustum ordering.
 */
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

/**
 * See gpi_internal.h: scalar reference AABB transform for [p_from, p_to).
 * Purpose: Applies _transform_aabb_scalar() to each element in the range.
 * Parameters: p_in - input bounds; p_transform - per-element affines;
 * r_out - output bounds; p_from/p_to - element range.
 * Returns: Nothing.
 * Side effects: Writes r_out[p_from..p_to).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_to - p_from).
 * Limitations: No aliasing checks; p_from must be <= p_to.
 */
void transform_aabbs_scalar(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		_transform_aabb_scalar(p_in, p_transform, r_out, i);
	}
}

/**
 * Tests one AABB against all frustum planes.
 * Purpose: Shared per-element helper for classify_aabbs_frustum_scalar().
 * Parameters: p_in - input bounds; p_frustum - plane set; i - element index.
 * Returns: true when the AABB is not rejected by any plane.
 * Side effects: None.
 * Thread safety: Pure read.
 * Performance: At most six plane evaluations.
 * Limitations: An AABB touching a plane (dist == 0) is treated as outside,
 * matching InstanceBounds::in_frustum.
 */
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

/**
 * See gpi_internal.h: scalar reference affine composition for [p_from, p_to).
 * Purpose: Reference implementation matching Transform3D::operator* operation
 * order for r_out = p_a * p_b.
 * Parameters: p_a - left transforms; p_b - right transforms; r_out - output
 * transforms; p_from/p_to - element range.
 * Returns: Nothing.
 * Side effects: Writes r_out[p_from..p_to).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_to - p_from) with 36 multiply-adds per element.
 * Limitations: No aliasing checks; p_from must be <= p_to.
 */
void compose_affines_scalar(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		const float a00 = _load(p_a.m00, i), a01 = _load(p_a.m01, i), a02 = _load(p_a.m02, i), atx = _load(p_a.tx, i);
		const float a10 = _load(p_a.m10, i), a11 = _load(p_a.m11, i), a12 = _load(p_a.m12, i), aty = _load(p_a.ty, i);
		const float a20 = _load(p_a.m20, i), a21 = _load(p_a.m21, i), a22 = _load(p_a.m22, i), atz = _load(p_a.tz, i);
		const float b00 = _load(p_b.m00, i), b01 = _load(p_b.m01, i), b02 = _load(p_b.m02, i), btx = _load(p_b.tx, i);
		const float b10 = _load(p_b.m10, i), b11 = _load(p_b.m11, i), b12 = _load(p_b.m12, i), bty = _load(p_b.ty, i);
		const float b20 = _load(p_b.m20, i), b21 = _load(p_b.m21, i), b22 = _load(p_b.m22, i), btz = _load(p_b.tz, i);

		_store(r_out.m00, i, ((a00 * b00 + a01 * b10) + a02 * b20));
		_store(r_out.m01, i, ((a00 * b01 + a01 * b11) + a02 * b21));
		_store(r_out.m02, i, ((a00 * b02 + a01 * b12) + a02 * b22));
		_store(r_out.tx, i, (((a00 * btx + a01 * bty) + a02 * btz) + atx));
		_store(r_out.m10, i, ((a10 * b00 + a11 * b10) + a12 * b20));
		_store(r_out.m11, i, ((a10 * b01 + a11 * b11) + a12 * b21));
		_store(r_out.m12, i, ((a10 * b02 + a11 * b12) + a12 * b22));
		_store(r_out.ty, i, (((a10 * btx + a11 * bty) + a12 * btz) + aty));
		_store(r_out.m20, i, ((a20 * b00 + a21 * b10) + a22 * b20));
		_store(r_out.m21, i, ((a20 * b01 + a21 * b11) + a22 * b21));
		_store(r_out.m22, i, ((a20 * b02 + a21 * b12) + a22 * b22));
		_store(r_out.tz, i, (((a20 * btx + a21 * bty) + a22 * btz) + atz));
	}
}

/**
 * See gpi_internal.h: scalar reference frustum classification.
 * Purpose: Writes 1/0 visibility flags for [p_from, p_to).
 * Parameters: p_in - input bounds; p_frustum - plane set; r_visible - output
 * flags; p_from/p_to - element range.
 * Returns: Nothing.
 * Side effects: Writes r_visible[p_from..p_to).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O((p_to - p_from) * plane_count).
 * Limitations: Supports at most six planes; flags are bytes.
 */
void classify_aabbs_frustum_scalar(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_from, uint32_t p_to) {
	for (uint32_t i = p_from; i < p_to; i++) {
		r_visible[i] = _classify_aabb_frustum_scalar(p_in, p_frustum, i) ? 1 : 0;
	}
}

} // namespace Internal
} // namespace GPI
