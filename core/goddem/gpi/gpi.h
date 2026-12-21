/**************************************************************************/
/*  gpi.h                                                                 */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "gpi_types.h"

#include <atomic>

namespace GPI {

namespace Detail {
// Single process-wide runtime switch. Atomic so worker threads and the main
// thread can toggle/read it safely between frames.
extern std::atomic<bool> runtime_simd_enabled;
} // namespace Detail

// Inline fast path for call sites that can skip SIMD-specific data marshaling
// entirely when SIMD is switched off. Storage is relaxed atomic: toggling is
// expected between frames or between benchmark runs, not concurrently with a
// single in-flight kernel.
inline bool is_simd_enabled() {
	return Detail::runtime_simd_enabled.load(std::memory_order_relaxed);
}

// Runtime switch for all GPI SIMD kernels. false forces scalar execution and
// makes call sites using is_simd_enabled() take their scalar path. This is the
// single toggle exposed as project setting "goddem/gpi/simd" and
// Engine.gpi_simd_enabled.
void set_simd_enabled(bool p_enabled);

// Backend selection. AUTO uses the fastest supported compiled backend when SIMD
// is enabled; otherwise get_active_backend() returns SCALAR.
CpuFeatures get_cpu_features();
Backend get_active_backend();
bool is_backend_available(Backend p_backend);

// Dispatch verification/diagnostics (relaxed atomic counters, one update per
// bulk call). Proves whether SIMD or scalar kernels actually executed.
DispatchStats get_dispatch_stats();
void reset_dispatch_stats();
const char *get_backend_name(Backend p_backend);

// Diagnostics/testing hook. Pass AUTO to restore normal dispatch. Forcing a
// backend is process-global and not synchronized with concurrent calls; use it
// during startup, tests or single-threaded benchmark sweeps only.
bool set_backend_override(Backend p_backend);

// Bulk operations. Every operation uses the selected backend, processes arrays
// in order and leaves elements [0, count) in the output views. Callers own all
// buffers and must keep input/output views non-overlapping.
void transform_positions(
		const PositionBatchView &p_in,
		const TransformBatchView &p_transform,
		const PositionBatchWriter &r_out,
		uint32_t p_count);

void transform_aabbs(
		const AabbBatchView &p_in,
		const TransformBatchView &p_transform,
		const AabbBatchWriter &r_out,
		uint32_t p_count);

// Computes r_out[i] = p_a[i] * p_b[i] for affine transforms in the same
// row-major layout as Transform3D (r_out = a followed by b, matching
// Transform3D::operator*). Scalar fallback matches its floating-point
// operation order; SIMD backends run across contiguous SoA batches.
// Input and output buffers must not overlap.
void compose_affines(
		const TransformBatchView &p_a,
		const TransformBatchView &p_b,
		const TransformBatchWriter &r_out,
		uint32_t p_count);

// Writes 1 for every AABB not rejected by any plane, 0 otherwise.
void classify_aabbs_frustum(
		const AabbBatchView &p_in,
		const FrustumPlanes &p_frustum,
		uint8_t *r_visible,
		uint32_t p_count);

} // namespace GPI
