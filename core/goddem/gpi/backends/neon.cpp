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

/**
 * @file neon.cpp
 * AArch64 NEON 4-wide kernels for GPI.
 *
 * Purpose: Implements all GPI batch operations with 4-lane NEON vectors,
 * falling back to the scalar kernels for tails. Selected automatically on
 * AArch64 builds when NEON is enabled.
 * Thread safety: Reentrant for disjoint buffers; callers must not overlap
 * input and output views.
 * Performance: 4 elements per vector iteration; contiguous views use direct
 * loads/stores, strided views assemble lanes individually.
 * Limitations: Compiled only when GPI_ENABLE_ARM_NEON is enabled; not yet
 * hardware-validated in this workspace; results match scalar operation order.
 */

namespace GPI {
namespace Internal {

/**
 * Loads four consecutive logical floats into a NEON vector.
 * Purpose: Abstracts contiguous vs strided gather for NEON kernels.
 * Parameters: p_view - source view; p_index - first logical element index.
 * Returns: float32x4_t with lanes 0..3 holding elements p_index..p_index+3.
 * Side effects: None.
 * Thread safety: Pure read; caller must keep storage alive.
 * Performance: One vector load when contiguous; four scalar loads when
 * strided.
 * Limitations: No bounds checking; requires four elements from p_index.
 */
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

/**
 * Stores four logical floats from a NEON vector.
 * Purpose: Abstracts contiguous vs strided scatter for NEON kernels.
 * Parameters: p_view - destination writer; p_index - first logical index;
 * p_value - vector whose lanes 0..3 are stored at p_index..p_index+3.
 * Returns: Nothing.
 * Side effects: Writes four elements.
 * Thread safety: Safe for disjoint output ranges.
 * Performance: One vector store when contiguous; four scalar stores when
 * strided.
 * Limitations: No bounds checking.
 */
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

/**
 * See gpi_internal.h: NEON point transform with scalar tail.
 * Purpose: Processes 4 points per iteration and hands leftovers to the scalar
 * reference.
 * Parameters: p_in - input points; p_transform - per-element affines;
 * r_out - output points; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 4 lanes per iteration.
 * Limitations: No aliasing checks; operation order matches scalar.
 */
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

/**
 * Accumulates one AABB output axis across the three transform basis columns.
 * Purpose: Shared helper for NEON AABB transform reproducing Godot's min/max
 * product ordering.
 * Parameters: r_tmin - in/out minimum accumulator; r_tmax - in/out maximum
 * accumulator; p_m0/p_m1/p_m2 - basis column streams for the axis; p_min/p_max
 * - input bounds per component; p_index - first logical element.
 * Returns: Nothing.
 * Side effects: Adds the per-axis contributions into r_tmin and r_tmax.
 * Thread safety: Safe for disjoint buffers.
 * Performance: Three iterations of vector multiply/compare/select/add.
 * Limitations: Comparison semantics match scalar `e < f` (false selects f for
 * tmin and e for tmax; NaN behaviour preserved).
 */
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

/**
 * See gpi_internal.h: NEON AABB transform with scalar tail.
 * Purpose: Processes 4 AABBs per iteration and hands leftovers to the scalar
 * reference.
 * Parameters: p_in - input bounds; p_transform - per-element affines;
 * r_out - output bounds; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 4 lanes per iteration.
 * Limitations: No aliasing checks; min/max ordering matches scalar.
 */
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

/**
 * See gpi_internal.h: NEON affine composition with scalar tail.
 * Purpose: Processes 4 transform pairs per iteration matching
 * Transform3D::operator* operation order.
 * Parameters: p_a - left transforms; p_b - right transforms; r_out - output
 * transforms; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 4 lanes per iteration.
 * Limitations: No aliasing checks; no FMA fusion so results stay
 * bit-identical to scalar.
 */
void compose_affines_neon(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const float32x4_t a00 = _load4(p_a.m00, i), a01 = _load4(p_a.m01, i), a02 = _load4(p_a.m02, i), atx = _load4(p_a.tx, i);
		const float32x4_t a10 = _load4(p_a.m10, i), a11 = _load4(p_a.m11, i), a12 = _load4(p_a.m12, i), aty = _load4(p_a.ty, i);
		const float32x4_t a20 = _load4(p_a.m20, i), a21 = _load4(p_a.m21, i), a22 = _load4(p_a.m22, i), atz = _load4(p_a.tz, i);
		const float32x4_t b00 = _load4(p_b.m00, i), b01 = _load4(p_b.m01, i), b02 = _load4(p_b.m02, i), btx = _load4(p_b.tx, i);
		const float32x4_t b10 = _load4(p_b.m10, i), b11 = _load4(p_b.m11, i), b12 = _load4(p_b.m12, i), bty = _load4(p_b.ty, i);
		const float32x4_t b20 = _load4(p_b.m20, i), b21 = _load4(p_b.m21, i), b22 = _load4(p_b.m22, i), btz = _load4(p_b.tz, i);

#define GPI_AFFINE_ROW(am0, am1, am2, bm0, bm1, bm2) \
	vaddq_f32(vaddq_f32(vmulq_f32(am0, bm0), vmulq_f32(am1, bm1)), vmulq_f32(am2, bm2))
#define GPI_AFFINE_ORIGIN(am0, am1, am2, bm0, bm1, bm2, atv) \
	vaddq_f32(vaddq_f32(vaddq_f32(vmulq_f32(am0, bm0), vmulq_f32(am1, bm1)), vmulq_f32(am2, bm2)), atv)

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

/**
 * See gpi_internal.h: NEON frustum classification with scalar tail.
 * Purpose: Rejects 4 AABBs per iteration against up to six planes, then hands
 * leftovers to the scalar reference.
 * Parameters: p_in - input bounds; p_frustum - plane set; r_visible - output
 * flags; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_visible[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count * plane_count), 4 lanes per iteration.
 * Limitations: Plane-count zero is short-circuited by the frontend; dist == 0
 * is treated as outside matching scalar.
 */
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
