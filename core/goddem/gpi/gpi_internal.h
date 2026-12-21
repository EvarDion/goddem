/**************************************************************************/
/*  gpi_internal.h                                                        */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/goddem/gpi/gpi.h"
#include "gpi_config.h"

namespace GPI {
namespace Internal {

// Scalar reference backend.
void transform_positions_scalar(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
void transform_aabbs_scalar(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
void compose_affines_scalar(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_from, uint32_t p_to);
void classify_aabbs_frustum_scalar(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_from, uint32_t p_to);

#if defined(GPI_COMPILED_SSE2)
void transform_positions_sse2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
void transform_aabbs_sse2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
void compose_affines_sse2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
void classify_aabbs_frustum_sse2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_AVX2)
void transform_positions_avx2(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
void transform_aabbs_avx2(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
void compose_affines_avx2(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
void classify_aabbs_frustum_avx2(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_NEON)
void transform_positions_neon(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
void transform_aabbs_neon(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
void compose_affines_neon(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
void classify_aabbs_frustum_neon(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

#if defined(GPI_COMPILED_WASM_SIMD128)
void transform_positions_wasm_simd128(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count);
void transform_aabbs_wasm_simd128(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count);
void compose_affines_wasm_simd128(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count);
void classify_aabbs_frustum_wasm_simd128(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count);
#endif

} // namespace Internal
} // namespace GPI
