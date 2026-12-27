/**************************************************************************/
/*  gpi.h                                                                 */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

/**
 * @file gpi.h
 * Public frontend for the GPI CPU-SIMD batch kernels.
 *
 * Purpose: Declares the portable batch API, runtime SIMD switch, backend
 * selection and dispatch diagnostics used by engine hot paths.
 * Thread safety: Configuration accessors use atomics; bulk operations are
 * reentrant as long as callers keep input/output views non-overlapping.
 * Performance: The is_simd_enabled() fast path is an inline relaxed atomic load.
 */

#pragma once

#include "gpi_types.h"

#include <atomic>

namespace GPI {

namespace Detail {
/**
 * Process-wide GPI SIMD enable flag.
 *
 * Purpose: Backs is_simd_enabled() so call sites can skip SIMD marshaling
 * when SIMD execution is disabled.
 * Thread safety: Relaxed atomic; toggled between frames, not concurrently with
 * a single in-flight kernel.
 */
extern std::atomic<bool> runtime_simd_enabled;
} // namespace Detail

/**
 * Returns whether GPI SIMD execution is currently enabled.
 *
 * Purpose: Inline fast-path check for call sites that can skip SIMD-specific
 * data marshaling entirely when SIMD is switched off.
 * Parameters: None.
 * Returns: true when SIMD dispatch is enabled.
 * Side effects: None.
 * Thread safety: Safe from any thread (relaxed atomic load).
 * Performance: Single relaxed atomic load; suitable for hot paths.
 * Limitations: Toggling is expected between frames or benchmark runs, not
 * concurrently with a single in-flight kernel.
 */
inline bool is_simd_enabled() {
	return Detail::runtime_simd_enabled.load(std::memory_order_relaxed);
}

/**
 * Enables or disables all GPI SIMD kernels.
 *
 * Purpose: Runtime switch exposed as project setting "goddem/gpi/simd" and
 * Engine.gpi_simd_enabled; false forces scalar dispatch everywhere.
 * Parameters: p_enabled - true enables SIMD; false forces scalar.
 * Returns: Nothing.
 * Side effects: Atomically updates runtime_simd_enabled.
 * Thread safety: Safe from any thread (atomic store).
 * Performance: O(1).
 * Limitations: Does not change compiled backends or CPU feature detection.
 */
void set_simd_enabled(bool p_enabled);

/**
 * Detects the CPU SIMD features available on this machine.
 *
 * Purpose: Supplies the capability flags used for backend availability checks
 * and automatic backend selection.
 * Parameters: None.
 * Returns: CpuFeatures snapshot with scalar always set.
 * Side effects: Executes CPUID/XGETBV on x86; no state is cached here.
 * Thread safety: Pure query; safe from any thread.
 * Performance: A few CPUID instructions on x86; avoid per-element calls.
 * Limitations: Only reports features compiled into this build where relevant;
 * ARM32, AVX-512 and SVE are not detected.
 */
CpuFeatures get_cpu_features();

/**
 * Returns the backend currently selected for dispatch.
 *
 * Purpose: Resolves AUTO once to the fastest supported compiled backend and
 * reports SCALAR whenever SIMD is disabled.
 * Parameters: None.
 * Returns: Selected backend (never AUTO).
 * Side effects: Caches the AUTO resolution in an atomic.
 * Thread safety: Safe from any thread (atomic acquire/release).
 * Performance: O(1) after the first resolution.
 * Limitations: Forced overrides bypass automatic layout/size heuristics.
 */
Backend get_active_backend();

/**
 * Reports whether a backend is compiled in and supported by the CPU.
 *
 * Purpose: Validates backend overrides and test expectations.
 * Parameters: p_backend - backend to test.
 * Returns: true when the backend can execute on this build and CPU.
 * Side effects: May query CPU features.
 * Thread safety: Safe from any thread.
 * Performance: Switch plus cached feature query; not for hot paths.
 * Limitations: AUTO and unimplemented backends (SSE4.1, AVX) return false.
 */
bool is_backend_available(Backend p_backend);

/**
 * Returns a snapshot of the GPI dispatch counters.
 *
 * Purpose: Lets tests and benchmarks prove whether SIMD or scalar kernels ran.
 * Parameters: None.
 * Returns: Relaxed snapshot of call and element counters.
 * Side effects: None.
 * Thread safety: Safe from any thread; counters may advance concurrently.
 * Performance: Four relaxed atomic loads.
 * Limitations: Only counts calls that went through GPI.
 */
DispatchStats get_dispatch_stats();

/**
 * Resets all GPI dispatch counters to zero.
 *
 * Purpose: Starts a fresh measurement window for benchmarks/tests.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Atomically stores zero into all counters.
 * Thread safety: Safe from any thread; concurrent calls race benignly.
 * Performance: Four relaxed atomic stores.
 * Limitations: Does not reset backend selection or the SIMD switch.
 */
void reset_dispatch_stats();

/**
 * Returns the stable display name for a backend.
 *
 * Purpose: Provides consistent backend names for diagnostics and logs.
 * Parameters: p_backend - backend value to name.
 * Returns: Static string such as "avx2", "sse2" or "scalar".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Unknown values return "unknown".
 */
const char *get_backend_name(Backend p_backend);

/**
 * Forces a specific backend or restores automatic dispatch.
 *
 * Purpose: Diagnostics and test hook for A/B benchmarking individual
 * backends; pass AUTO to restore normal selection.
 * Parameters: p_backend - backend to force, or AUTO to clear the override.
 * Returns: true on success; false when the backend is unavailable.
 * Side effects: Updates the process-global override and active backend.
 * Thread safety: Not synchronized with concurrent bulk calls; use during
 * startup, tests or single-threaded sweeps only.
 * Performance: O(1).
 * Limitations: Even a forced backend still requires SIMD to be enabled.
 */
bool set_backend_override(Backend p_backend);

/**
 * Transforms a batch of points by per-element affine transforms.
 *
 * Purpose: Vectorized hot-path point transform used by skinning and bounds
 * updates. Processes elements [0, p_count) in order.
 * Parameters: p_in - input point components; p_transform - per-element affine
 * rows; r_out - output point components; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers; caller must provide
 * non-overlapping input/output views.
 * Performance: Selects SIMD for large batches and scalar for small/strided
 * cases; one atomic counter update per call.
 * Limitations: Views may be strided but not overlapping; no aliasing checks.
 */
void transform_positions(
		const PositionBatchView &p_in,
		const TransformBatchView &p_transform,
		const PositionBatchWriter &r_out,
		uint32_t p_count);

/**
 * Transforms a batch of AABBs with Godot-compatible min/max ordering.
 *
 * Purpose: Vectorized bounds transform used by culling and spatial updates.
 * Processes elements [0, p_count) in order.
 * Parameters: p_in - input bounds; p_transform - per-element affine rows;
 * r_out - transformed bounds; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers; caller must provide
 * non-overlapping input/output views.
 * Performance: Selects SIMD for large batches and scalar tails; one atomic
 * counter update per call.
 * Limitations: Views may be strided but not overlapping; NaN ordering follows
 * the scalar reference comparison.
 */
void transform_aabbs(
		const AabbBatchView &p_in,
		const TransformBatchView &p_transform,
		const AabbBatchWriter &r_out,
		uint32_t p_count);

/**
 * Composes batches of affine transforms.
 *
 * Purpose: Computes r_out[i] = p_a[i] * p_b[i] in the same row-major layout as
 * Transform3D (r_out = a followed by b, matching Transform3D::operator*).
 * Parameters: p_a - left-hand transforms; p_b - right-hand transforms;
 * r_out - composed transforms; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count).
 * Thread safety: Safe for disjoint buffers; caller must provide
 * non-overlapping input/output views.
 * Performance: SIMD across contiguous SoA batches, scalar tails.
 * Limitations: Scalar fallback matches Transform3D's floating-point operation
 * order; SIMD backends preserve that order deliberately (no FMA fusion).
 */
void compose_affines(
		const TransformBatchView &p_a,
		const TransformBatchView &p_b,
		const TransformBatchWriter &r_out,
		uint32_t p_count);

/**
 * Classifies a batch of AABBs against frustum planes.
 *
 * Purpose: Vectorized frustum culling; writes 1 for every AABB not rejected by
 * any plane and 0 otherwise.
 * Parameters: p_in - input bounds; p_frustum - up to six planes in SoA form;
 * r_visible - output visibility flags; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_visible[0..p_count). An empty frustum marks all
 * elements visible and is counted as a scalar call.
 * Thread safety: Safe for disjoint buffers; caller must provide non-overlapping
 * views.
 * Performance: SIMD for large contiguous batches, scalar tails.
 * Limitations: Supports at most six frustum planes.
 */
void classify_aabbs_frustum(
		const AabbBatchView &p_in,
		const FrustumPlanes &p_frustum,
		uint8_t *r_visible,
		uint32_t p_count);

} // namespace GPI
