/**************************************************************************/
/*  gpi_internal.h                                                        */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

/**
 * @file gpi_internal.h
 * Internal scalar and SIMD kernel declarations shared by GPI backends.
 *
 * Purpose: Lets gpi.cpp dispatch to the compiled backends and lets SIMD
 * backends call the scalar reference for tails.
 * Thread safety: Kernel functions are safe for disjoint buffers; callers must
 * not overlap input and output views.
 * Performance: Internal ABI; direct calls only.
 * Limitations: Backend declarations are conditional on compile-time macros.
 */

#pragma once

#include "core/goddem/gpi/gpi.h"
#include "gpi_config.h"

namespace GPI {
namespace Internal {

// Scalar reference backend.

/** Scalar reference: transforms [p_from, p_to) points by per-element affines. */
void transform_positions_scalar(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
/** Scalar reference: transforms [p_from, p_to) AABBs with min/max ordering. */
void transform_aabbs_scalar(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
/** Scalar reference: composes [p_from, p_to) affine transform pairs. */
void compose_affines_scalar(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
/** Scalar reference: classifies [p_from, p_to) AABBs against frustum planes. */
void classify_aabbs_frustum_scalar(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_from, uint32_t p_to);

#if defined(GPI_COMPILED_SSE2)
/** SSE2 4-wide kernel: transforms [0, p_count) points with scalar tail. */
void transform_positions_sse2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
/** SSE2 4-wide kernel: transforms [0, p_count) AABBs with scalar tail. */
void transform_aabbs_sse2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
/** SSE2 4-wide kernel: composes [0, p_count) affine pairs with scalar tail. */
void compose_affines_sse2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
/** SSE2 4-wide kernel: classifies [0, p_count) AABBs with scalar tail. */
void classify_aabbs_frustum_sse2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_AVX2)
/** AVX2 8-wide kernel: transforms [0, p_count) points with scalar tail. */
void transform_positions_avx2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
/** AVX2 8-wide kernel: transforms [0, p_count) AABBs with scalar tail. */
void transform_aabbs_avx2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
/** AVX2 8-wide kernel: composes [0, p_count) affine pairs with scalar tail. */
void compose_affines_avx2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
/** AVX2 8-wide kernel: classifies [0, p_count) AABBs with scalar tail. */
void classify_aabbs_frustum_avx2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_NEON)
/** NEON 4-wide kernel: transforms [0, p_count) points with scalar tail. */
void transform_positions_neon(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
/** NEON 4-wide kernel: transforms [0, p_count) AABBs with scalar tail. */
void transform_aabbs_neon(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
/** NEON 4-wide kernel: composes [0, p_count) affine pairs with scalar tail. */
void compose_affines_neon(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
/** NEON 4-wide kernel: classifies [0, p_count) AABBs with scalar tail. */
void classify_aabbs_frustum_neon(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_WASM_SIMD128)
/** WASM SIMD128 4-wide kernel: transforms [0, p_count) points with scalar tail. */
void transform_positions_wasm_simd128(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
/** WASM SIMD128 4-wide kernel: transforms [0, p_count) AABBs with scalar tail. */
void transform_aabbs_wasm_simd128(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
/** WASM SIMD128 4-wide kernel: composes [0, p_count) affine pairs with scalar tail. */
void compose_affines_wasm_simd128(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
/** WASM SIMD128 4-wide kernel: classifies [0, p_count) AABBs with scalar tail. */
void classify_aabbs_frustum_wasm_simd128(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

} // namespace Internal
} // namespace GPI
