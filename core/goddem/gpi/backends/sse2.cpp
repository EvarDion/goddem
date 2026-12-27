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

/**
 * @file sse2.cpp
 * x86-64 SSE2 4-wide reference SIMD kernels for GPI.
 *
 * Purpose: Implements all GPI batch operations with 4-lane SSE2 vectors,
 * falling back to the scalar kernels for tails. Used as the safe baseline for
 * x86-64 and as the automatic target for narrow/strided batches.
 * Thread safety: Reentrant for disjoint buffers; callers must not overlap
 * input and output views.
 * Performance: 4 elements per vector iteration; contiguous views use direct
 * loads/stores, strided views assemble lanes individually.
 * Limitations: Compiled only when GPI_ENABLE_X86_SSE2 is enabled; results match
 * the scalar reference operation order.
 */

namespace GPI {
namespace Internal {

/**
 * Loads four consecutive logical floats into an SSE vector.
 * Purpose: Abstracts contiguous vs strided gather for SSE2 kernels.
 * Parameters: p_view - source view; p_index - first logical element index.
 * Returns: __m128 with lanes 0..3 holding elements p_index..p_index+3.
 * Side effects: None.
 * Thread safety: Pure read; caller must keep storage alive.
 * Performance: One unaligned load when contiguous; four scalar gathers when
 * strided.
 * Limitations: No bounds checking; requires at least four logical elements
 * available from p_index.
 */
static inline __m128 _load4(const FloatArrayView &p_view, uint32_t p_index) {
	if (p_view.stride == 1) {
		return _mm_loadu_ps(p_view.data + p_index);
	}
	const float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	return _mm_set_ps(p[3 * p_view.stride], p[2 * p_view.stride], p[p_view.stride], p[0]);
}

/**
 * Stores four logical floats from an SSE vector.
 * Purpose: Abstracts contiguous vs strided scatter for SSE2 kernels.
 * Parameters: p_view - destination writer; p_index - first logical index;
 * p_value - vector whose lanes 0..3 are stored at p_index..p_index+3.
 * Returns: Nothing.
 * Side effects: Writes four elements.
 * Thread safety: Safe for disjoint output ranges.
 * Performance: One unaligned store when contiguous; four scalar stores when
 * strided.
 * Limitations: No bounds checking.
 */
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

/**
 * Selects lane-wise between two vectors using a comparison mask.
 * Purpose: Emulates a masked select for AABB min/max accumulation.
 * Parameters: p_a - value selected where the mask bit is set; p_b - value
 * selected where clear; p_mask - all-ones/zero lane mask from a comparison.
 * Returns: Lane-wise blend of p_a and p_b.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Two bitwise ops per lane group.
 * Limitations: p_mask must be a full-width all-ones/all-zeros vector.
 */
static inline __m128 _select_lt(__m128 p_a, __m128 p_b, __m128 p_mask) {
	// p_mask comes from p_a < p_b; choose p_a where true, p_b otherwise.
	return _mm_or_ps(_mm_and_ps(p_mask, p_a), _mm_andnot_ps(p_mask, p_b));
}

/**
 * See gpi_internal.h: SSE2 point transform with scalar tail.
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

/**
 * Accumulates one AABB output axis across the three transform basis columns.
 * Purpose: Shared helper for SSE2 AABB transform that reproduces Godot's
 * min/max product ordering for each basis element.
 * Parameters: r_tmin - in/out minimum accumulator; r_tmax - in/out maximum
 * accumulator; p_m0/p_m1/p_m2 - basis column streams for the axis; p_min/p_max
 * - input bounds per component; p_index - first logical element.
 * Returns: Nothing.
 * Side effects: Adds the per-axis contributions into r_tmin and r_tmax.
 * Thread safety: Safe for disjoint buffers.
 * Performance: Three iterations of vector multiply/compare/blend/add.
 * Limitations: Comparison semantics match scalar `e < f` (false chooses the
 * swapped ordering; NaN behaviour preserved).
 */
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

/**
 * See gpi_internal.h: SSE2 AABB transform with scalar tail.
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

/**
 * See gpi_internal.h: SSE2 affine composition with scalar tail.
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
void compose_affines_sse2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 4 <= p_count; i += 4) {
		const __m128 a00 = _load4(p_a.m00, i), a01 = _load4(p_a.m01, i), a02 = _load4(p_a.m02, i), atx = _load4(p_a.tx, i);
		const __m128 a10 = _load4(p_a.m10, i), a11 = _load4(p_a.m11, i), a12 = _load4(p_a.m12, i), aty = _load4(p_a.ty, i);
		const __m128 a20 = _load4(p_a.m20, i), a21 = _load4(p_a.m21, i), a22 = _load4(p_a.m22, i), atz = _load4(p_a.tz, i);
		const __m128 b00 = _load4(p_b.m00, i), b01 = _load4(p_b.m01, i), b02 = _load4(p_b.m02, i), btx = _load4(p_b.tx, i);
		const __m128 b10 = _load4(p_b.m10, i), b11 = _load4(p_b.m11, i), b12 = _load4(p_b.m12, i), bty = _load4(p_b.ty, i);
		const __m128 b20 = _load4(p_b.m20, i), b21 = _load4(p_b.m21, i), b22 = _load4(p_b.m22, i), btz = _load4(p_b.tz, i);

#define GPI_AFFINE_ROW(am0, am1, am2, bm0, bm1, bm2) \
	_mm_add_ps(_mm_add_ps(_mm_mul_ps(am0, bm0), _mm_mul_ps(am1, bm1)), _mm_mul_ps(am2, bm2))
#define GPI_AFFINE_ORIGIN(am0, am1, am2, bm0, bm1, bm2, atv) \
	_mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(am0, bm0), _mm_mul_ps(am1, bm1)), _mm_mul_ps(am2, bm2)), atv)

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
 * See gpi_internal.h: SSE2 frustum classification with scalar tail.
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
