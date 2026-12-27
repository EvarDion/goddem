/**************************************************************************/
/*  avx2.cpp                                                              */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#if defined(GPI_COMPILED_AVX2)

#include <immintrin.h>

/**
 * @file avx2.cpp
 * x86-64 AVX2 8-wide kernels for GPI.
 *
 * Purpose: Vectorizes GPI batch operations across 8 lanes, falling back to the
 * scalar kernels for tails. Automatic dispatch restricts AVX2 to contiguous
 * SoA batches of at least 8 elements; explicit overrides may benchmark the
 * gather/scatter path too.
 * Thread safety: Reentrant for disjoint buffers; callers must not overlap
 * input and output views.
 * Performance: 8 elements per vector iteration; contiguous views use direct
 * loads/stores, strided views use gathers and scalar scatters.
 * Limitations: Compiled only when GPI_ENABLE_X86_AVX2 is enabled; FMA is not
 * used so results stay bit-identical to scalar.
 */

namespace GPI {
namespace Internal {

/**
 * Builds the eight element offsets used by the strided gather path.
 * Purpose: Supplies index offsets to _mm256_i32gather_ps for AoS input views.
 * Parameters: p_stride - element stride in floats.
 * Returns: __m256i with lanes {0, stride, 2*stride, ..., 7*stride}.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1) vector construction.
 * Limitations: Stride must fit in a signed 32-bit element offset for the
 * gather intrinsic; GPI callers use small AoS strides.
 */
static inline __m256i _gather_offsets(uint32_t p_stride) {
	return _mm256_setr_epi32(0, p_stride, 2 * (int)p_stride, 3 * (int)p_stride, 4 * (int)p_stride, 5 * (int)p_stride, 6 * (int)p_stride, 7 * (int)p_stride);
}

/**
 * Loads eight logical floats into an AVX2 vector.
 * Purpose: Abstracts contiguous loads vs strided gathers for AVX2 kernels.
 * Parameters: p_view - source view; p_index - first logical element index.
 * Returns: __m256 with lanes 0..7 holding elements p_index..p_index+7.
 * Side effects: None.
 * Thread safety: Pure read; caller must keep storage alive.
 * Performance: One unaligned load when contiguous; one gather when strided.
 * Limitations: No bounds checking; requires eight elements from p_index.
 */
static inline __m256 _load8(const FloatArrayView &p_view, uint32_t p_index) {
	if (p_view.stride == 1) {
		return _mm256_loadu_ps(p_view.data + p_index);
	}
	return _mm256_i32gather_ps(p_view.data + (uint64_t)p_index * p_view.stride, _gather_offsets(p_view.stride), 4);
}

/**
 * Stores eight logical floats from an AVX2 vector.
 * Purpose: Abstracts contiguous stores vs strided scatters for AVX2 kernels.
 * Parameters: p_view - destination writer; p_index - first logical index;
 * p_value - vector whose lanes 0..7 are stored at p_index..p_index+7.
 * Returns: Nothing.
 * Side effects: Writes eight elements.
 * Thread safety: Safe for disjoint output ranges.
 * Performance: One unaligned store when contiguous; eight scalar stores when
 * strided.
 * Limitations: No bounds checking.
 */
static inline void _store8(const FloatArrayWriter &p_view, uint32_t p_index, __m256 p_value) {
	if (p_view.stride == 1) {
		_mm256_storeu_ps(p_view.data + p_index, p_value);
		return;
	}
	alignas(32) float values[8];
	_mm256_store_ps(values, p_value);
	float *p = p_view.data + (uint64_t)p_index * p_view.stride;
	for (uint32_t lane = 0; lane < 8; lane++) {
		p[(uint64_t)lane * p_view.stride] = values[lane];
	}
}

/**
 * See gpi_internal.h: AVX2 point transform with scalar tail.
 * Purpose: Processes 8 points per iteration and hands leftovers to the scalar
 * reference.
 * Parameters: p_in - input points; p_transform - per-element affines;
 * r_out - output points; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 8 lanes per iteration.
 * Limitations: No aliasing checks; operation order matches scalar.
 */
void transform_positions_avx2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 8 <= p_count; i += 8) {
		const __m256 x = _load8(p_in.x, i);
		const __m256 y = _load8(p_in.y, i);
		const __m256 z = _load8(p_in.z, i);

		const __m256 ox = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_load8(p_transform.m00, i), x), _mm256_mul_ps(_load8(p_transform.m01, i), y)), _mm256_mul_ps(_load8(p_transform.m02, i), z)), _load8(p_transform.tx, i));
		const __m256 oy = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_load8(p_transform.m10, i), x), _mm256_mul_ps(_load8(p_transform.m11, i), y)), _mm256_mul_ps(_load8(p_transform.m12, i), z)), _load8(p_transform.ty, i));
		const __m256 oz = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_load8(p_transform.m20, i), x), _mm256_mul_ps(_load8(p_transform.m21, i), y)), _mm256_mul_ps(_load8(p_transform.m22, i), z)), _load8(p_transform.tz, i));

		_store8(r_out.x, i, ox);
		_store8(r_out.y, i, oy);
		_store8(r_out.z, i, oz);
	}
	if (i < p_count) {
		transform_positions_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

/**
 * Accumulates one AABB output axis across the three transform basis columns.
 * Purpose: Shared helper for AVX2 AABB transform reproducing Godot's min/max
 * product ordering.
 * Parameters: r_tmin - in/out minimum accumulator; r_tmax - in/out maximum
 * accumulator; p_m0/p_m1/p_m2 - basis column streams for the axis; p_min/p_max
 * - input bounds per component; p_index - first logical element.
 * Returns: Nothing.
 * Side effects: Adds the per-axis contributions into r_tmin and r_tmax.
 * Thread safety: Safe for disjoint buffers.
 * Performance: Three iterations of vector multiply/compare/blend/add.
 * Limitations: Comparison semantics match scalar `e < f`; no FMA fusion.
 */
static inline void _accumulate_aabb_axis(__m256 &r_tmin, __m256 &r_tmax, const FloatArrayView &p_m0, const FloatArrayView &p_m1, const FloatArrayView &p_m2, const __m256 p_min[3], const __m256 p_max[3], uint32_t p_index) {
	const FloatArrayView *rows[3] = { &p_m0, &p_m1, &p_m2 };
	for (int j = 0; j < 3; j++) {
		const __m256 basis = _load8(*rows[j], p_index);
		const __m256 e = _mm256_mul_ps(basis, p_min[j]);
		const __m256 f = _mm256_mul_ps(basis, p_max[j]);
		const __m256 mask = _mm256_cmp_ps(e, f, _CMP_LT_OQ);
		const __m256 lo = _mm256_blendv_ps(f, e, mask);
		const __m256 hi = _mm256_blendv_ps(e, f, mask);
		r_tmin = _mm256_add_ps(r_tmin, lo);
		r_tmax = _mm256_add_ps(r_tmax, hi);
	}
}

/**
 * See gpi_internal.h: AVX2 AABB transform with scalar tail.
 * Purpose: Processes 8 AABBs per iteration and hands leftovers to the scalar
 * reference.
 * Parameters: p_in - input bounds; p_transform - per-element affines;
 * r_out - output bounds; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 8 lanes per iteration.
 * Limitations: No aliasing checks; min/max ordering matches scalar.
 */
void transform_aabbs_avx2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 8 <= p_count; i += 8) {
		const __m256 mins[3] = {
			_load8(p_in.min_x, i),
			_load8(p_in.min_y, i),
			_load8(p_in.min_z, i),
		};
		const __m256 maxs[3] = {
			_load8(p_in.max_x, i),
			_load8(p_in.max_y, i),
			_load8(p_in.max_z, i),
		};

		__m256 tmin_x = _load8(p_transform.tx, i);
		__m256 tmax_x = tmin_x;
		__m256 tmin_y = _load8(p_transform.ty, i);
		__m256 tmax_y = tmin_y;
		__m256 tmin_z = _load8(p_transform.tz, i);
		__m256 tmax_z = tmin_z;

		_accumulate_aabb_axis(tmin_x, tmax_x, p_transform.m00, p_transform.m01, p_transform.m02, mins, maxs, i);
		_accumulate_aabb_axis(tmin_y, tmax_y, p_transform.m10, p_transform.m11, p_transform.m12, mins, maxs, i);
		_accumulate_aabb_axis(tmin_z, tmax_z, p_transform.m20, p_transform.m21, p_transform.m22, mins, maxs, i);

		_store8(r_out.min_x, i, tmin_x);
		_store8(r_out.min_y, i, tmin_y);
		_store8(r_out.min_z, i, tmin_z);
		_store8(r_out.max_x, i, tmax_x);
		_store8(r_out.max_y, i, tmax_y);
		_store8(r_out.max_z, i, tmax_z);
	}
	if (i < p_count) {
		transform_aabbs_scalar(p_in, p_transform, r_out, i, p_count);
	}
}

/**
 * See gpi_internal.h: AVX2 affine composition with scalar tail.
 * Purpose: Processes 8 transform pairs per iteration matching
 * Transform3D::operator* operation order.
 * Parameters: p_a - left transforms; p_b - right transforms; r_out - output
 * transforms; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count), 8 lanes per iteration.
 * Limitations: No aliasing checks; no FMA fusion so results stay
 * bit-identical to scalar.
 */
void compose_affines_avx2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count) {
	uint32_t i = 0;
	for (; i + 8 <= p_count; i += 8) {
		const __m256 a00 = _load8(p_a.m00, i), a01 = _load8(p_a.m01, i), a02 = _load8(p_a.m02, i), atx = _load8(p_a.tx, i);
		const __m256 a10 = _load8(p_a.m10, i), a11 = _load8(p_a.m11, i), a12 = _load8(p_a.m12, i), aty = _load8(p_a.ty, i);
		const __m256 a20 = _load8(p_a.m20, i), a21 = _load8(p_a.m21, i), a22 = _load8(p_a.m22, i), atz = _load8(p_a.tz, i);
		const __m256 b00 = _load8(p_b.m00, i), b01 = _load8(p_b.m01, i), b02 = _load8(p_b.m02, i), btx = _load8(p_b.tx, i);
		const __m256 b10 = _load8(p_b.m10, i), b11 = _load8(p_b.m11, i), b12 = _load8(p_b.m12, i), bty = _load8(p_b.ty, i);
		const __m256 b20 = _load8(p_b.m20, i), b21 = _load8(p_b.m21, i), b22 = _load8(p_b.m22, i), btz = _load8(p_b.tz, i);

#define GPI_AFFINE_ROW(am0, am1, am2, bm0, bm1, bm2) \
	_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(am0, bm0), _mm256_mul_ps(am1, bm1)), _mm256_mul_ps(am2, bm2))
#define GPI_AFFINE_ORIGIN(am0, am1, am2, bm0, bm1, bm2, atv) \
	_mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(am0, bm0), _mm256_mul_ps(am1, bm1)), _mm256_mul_ps(am2, bm2)), atv)

		_store8(r_out.m00, i, GPI_AFFINE_ROW(a00, a01, a02, b00, b10, b20));
		_store8(r_out.m01, i, GPI_AFFINE_ROW(a00, a01, a02, b01, b11, b21));
		_store8(r_out.m02, i, GPI_AFFINE_ROW(a00, a01, a02, b02, b12, b22));
		_store8(r_out.tx, i, GPI_AFFINE_ORIGIN(a00, a01, a02, btx, bty, btz, atx));
		_store8(r_out.m10, i, GPI_AFFINE_ROW(a10, a11, a12, b00, b10, b20));
		_store8(r_out.m11, i, GPI_AFFINE_ROW(a10, a11, a12, b01, b11, b21));
		_store8(r_out.m12, i, GPI_AFFINE_ROW(a10, a11, a12, b02, b12, b22));
		_store8(r_out.ty, i, GPI_AFFINE_ORIGIN(a10, a11, a12, btx, bty, btz, aty));
		_store8(r_out.m20, i, GPI_AFFINE_ROW(a20, a21, a22, b00, b10, b20));
		_store8(r_out.m21, i, GPI_AFFINE_ROW(a20, a21, a22, b01, b11, b21));
		_store8(r_out.m22, i, GPI_AFFINE_ROW(a20, a21, a22, b02, b12, b22));
		_store8(r_out.tz, i, GPI_AFFINE_ORIGIN(a20, a21, a22, btx, bty, btz, atz));

#undef GPI_AFFINE_ROW
#undef GPI_AFFINE_ORIGIN
	}
	if (i < p_count) {
		compose_affines_scalar(p_a, p_b, r_out, i, p_count);
	}
}

/**
 * See gpi_internal.h: AVX2 frustum classification with scalar tail.
 * Purpose: Rejects 8 AABBs per iteration against up to six planes, then hands
 * leftovers to the scalar reference.
 * Parameters: p_in - input bounds; p_frustum - plane set; r_visible - output
 * flags; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_visible[0..p_count).
 * Thread safety: Safe for disjoint buffers.
 * Performance: O(p_count * plane_count), 8 lanes per iteration.
 * Limitations: Plane-count zero is short-circuited by the frontend; dist == 0
 * is treated as outside matching scalar.
 */
void classify_aabbs_frustum_avx2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count) {
	const __m256 zero = _mm256_setzero_ps();
	uint32_t i = 0;
	for (; i + 8 <= p_count; i += 8) {
		const __m256 min_x = _load8(p_in.min_x, i);
		const __m256 min_y = _load8(p_in.min_y, i);
		const __m256 min_z = _load8(p_in.min_z, i);
		const __m256 max_x = _load8(p_in.max_x, i);
		const __m256 max_y = _load8(p_in.max_y, i);
		const __m256 max_z = _load8(p_in.max_z, i);

		__m256 rejected = zero;
		for (uint32_t p = 0; p < p_frustum.plane_count; p++) {
			const __m256 x = p_frustum.choose_max[p][0] ? max_x : min_x;
			const __m256 y = p_frustum.choose_max[p][1] ? max_y : min_y;
			const __m256 z = p_frustum.choose_max[p][2] ? max_z : min_z;
			const __m256 dot = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_mm256_set1_ps(p_frustum.nx[p]), x), _mm256_mul_ps(_mm256_set1_ps(p_frustum.ny[p]), y)), _mm256_mul_ps(_mm256_set1_ps(p_frustum.nz[p]), z));
			const __m256 dist = _mm256_sub_ps(dot, _mm256_set1_ps(p_frustum.d[p]));
			rejected = _mm256_or_ps(rejected, _mm256_cmp_ps(dist, zero, _CMP_GE_OQ));
		}
		const int mask = _mm256_movemask_ps(rejected);
		for (uint32_t lane = 0; lane < 8; lane++) {
			r_visible[i + lane] = ((mask >> lane) & 1) ? 0 : 1;
		}
	}
	if (i < p_count) {
		classify_aabbs_frustum_scalar(p_in, p_frustum, r_visible, i, p_count);
	}
}

} // namespace Internal
} // namespace GPI

#endif // GPI_COMPILED_AVX2
