/**************************************************************************/
/*  gpi.cpp                                                               */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi.h"
#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#include <atomic>

/**
 * @file gpi.cpp
 * Runtime dispatch, configuration and diagnostics for GPI batch kernels.
 *
 * Purpose: Implements backend selection, the SIMD switch, relaxed dispatch
 * counters and the frontend switch that routes each bulk operation to the
 * selected backend.
 * Thread safety: Configuration state uses atomics; bulk operations are
 * reentrant for disjoint buffers.
 * Performance: Dispatch adds one backend decision and one atomic counter update
 * per bulk call, never per element.
 */

namespace GPI {

namespace Detail {
/** Process-wide SIMD enable flag; see gpi.h. */
std::atomic<bool> runtime_simd_enabled { true };
} // namespace Detail

/** Cached active backend; AUTO means not yet resolved. */
static std::atomic<uint32_t> active_backend { (uint32_t)Backend::AUTO };
/** True when set_backend_override() forced a backend; disables auto heuristics. */
static std::atomic<bool> backend_forced { false };
/** Relaxed counter of bulk calls executed by a SIMD backend. */
static std::atomic<uint64_t> stat_simd_calls { 0 };
/** Relaxed counter of bulk calls executed by the scalar backend. */
static std::atomic<uint64_t> stat_scalar_calls { 0 };
/** Relaxed counter of elements processed by SIMD backends. */
static std::atomic<uint64_t> stat_simd_elements { 0 };
/** Relaxed counter of elements processed by the scalar backend. */
static std::atomic<uint64_t> stat_scalar_elements { 0 };

/**
 * See gpi.h: enables or disables all GPI SIMD kernels.
 * Purpose: Runtime master switch for SIMD dispatch.
 * Parameters: p_enabled - true enables SIMD; false forces scalar.
 * Returns: Nothing.
 * Side effects: Relaxed atomic store to runtime_simd_enabled.
 * Thread safety: Safe from any thread.
 * Performance: O(1).
 * Limitations: Does not change compiled backends or CPU detection.
 */
void set_simd_enabled(bool p_enabled) {
	Detail::runtime_simd_enabled.store(p_enabled, std::memory_order_relaxed);
}

/**
 * Records one bulk dispatch in the relaxed statistics counters.
 * Purpose: Accounts for calls and elements without adding per-element cost.
 * Parameters: p_backend - backend that executed the call; p_count - elements.
 * Returns: Nothing.
 * Side effects: Increments the matching call and element counters.
 * Thread safety: Safe from any thread via relaxed atomics.
 * Performance: Two relaxed atomic read-modify-writes.
 * Limitations: Counters are approximate diagnostics, not a linearisable log.
 */
static inline void _record_dispatch(Backend p_backend, uint32_t p_count) {
	if (p_backend != Backend::SCALAR) {
		stat_simd_calls.fetch_add(1, std::memory_order_relaxed);
		stat_simd_elements.fetch_add(p_count, std::memory_order_relaxed);
	} else {
		stat_scalar_calls.fetch_add(1, std::memory_order_relaxed);
		stat_scalar_elements.fetch_add(p_count, std::memory_order_relaxed);
	}
}

/**
 * See gpi.h: returns a snapshot of the dispatch counters.
 * Purpose: Lets tests/benchmarks verify which path executed.
 * Parameters: None.
 * Returns: Relaxed snapshot of all four counters.
 * Side effects: None.
 * Thread safety: Safe from any thread.
 * Performance: Four relaxed loads.
 * Limitations: Snapshot is not atomic across counters.
 */
DispatchStats get_dispatch_stats() {
	DispatchStats stats;
	stats.simd_calls = stat_simd_calls.load(std::memory_order_relaxed);
	stats.scalar_calls = stat_scalar_calls.load(std::memory_order_relaxed);
	stats.simd_elements = stat_simd_elements.load(std::memory_order_relaxed);
	stats.scalar_elements = stat_scalar_elements.load(std::memory_order_relaxed);
	return stats;
}

/**
 * See gpi.h: resets all dispatch counters.
 * Purpose: Starts a fresh measurement window.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Relaxed atomic stores of zero to each counter.
 * Thread safety: Safe from any thread.
 * Performance: Four relaxed stores.
 * Limitations: Concurrent dispatches may be counted before or after reset.
 */
void reset_dispatch_stats() {
	stat_simd_calls.store(0, std::memory_order_relaxed);
	stat_scalar_calls.store(0, std::memory_order_relaxed);
	stat_simd_elements.store(0, std::memory_order_relaxed);
	stat_scalar_elements.store(0, std::memory_order_relaxed);
}

/**
 * Returns whether a float view is contiguous (stride 1).
 * Purpose: Feeds the contiguous-batch heuristics for AVX2 selection.
 * Parameters: p_view - view to test.
 * Returns: true when consecutive elements are adjacent floats.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Only stride == 1 is considered contiguous.
 */
static inline bool _contiguous(const FloatArrayView &p_view) {
	return p_view.stride == 1;
}

/**
 * Returns whether a float writer is contiguous (stride 1).
 * Purpose: Feeds the contiguous-batch heuristics for AVX2 selection.
 * Parameters: p_view - writer to test.
 * Returns: true when consecutive elements are adjacent floats.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Only stride == 1 is considered contiguous.
 */
static inline bool _contiguous(const FloatArrayWriter &p_view) {
	return p_view.stride == 1;
}

/**
 * Returns whether all position input streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch view to test.
 * Returns: true when X, Y and Z streams all have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Three stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const PositionBatchView &p_view) {
	return _contiguous(p_view.x) && _contiguous(p_view.y) && _contiguous(p_view.z);
}

/**
 * Returns whether all position output streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch writer to test.
 * Returns: true when X, Y and Z streams all have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Three stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const PositionBatchWriter &p_view) {
	return _contiguous(p_view.x) && _contiguous(p_view.y) && _contiguous(p_view.z);
}

/**
 * Returns whether all affine input streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch view to test.
 * Returns: true when all 12 streams have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Twelve stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const TransformBatchView &p_view) {
	return _contiguous(p_view.m00) && _contiguous(p_view.m01) && _contiguous(p_view.m02) && _contiguous(p_view.tx) &&
			_contiguous(p_view.m10) && _contiguous(p_view.m11) && _contiguous(p_view.m12) && _contiguous(p_view.ty) &&
			_contiguous(p_view.m20) && _contiguous(p_view.m21) && _contiguous(p_view.m22) && _contiguous(p_view.tz);
}

/**
 * Returns whether all affine output streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch writer to test.
 * Returns: true when all 12 streams have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Twelve stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const TransformBatchWriter &p_view) {
	return _contiguous(p_view.m00) && _contiguous(p_view.m01) && _contiguous(p_view.m02) && _contiguous(p_view.tx) &&
			_contiguous(p_view.m10) && _contiguous(p_view.m11) && _contiguous(p_view.m12) && _contiguous(p_view.ty) &&
			_contiguous(p_view.m20) && _contiguous(p_view.m21) && _contiguous(p_view.m22) && _contiguous(p_view.tz);
}

/**
 * Returns whether all AABB input streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch view to test.
 * Returns: true when all six streams have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Six stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const AabbBatchView &p_view) {
	return _contiguous(p_view.min_x) && _contiguous(p_view.min_y) && _contiguous(p_view.min_z) &&
			_contiguous(p_view.max_x) && _contiguous(p_view.max_y) && _contiguous(p_view.max_z);
}

/**
 * Returns whether all AABB output streams are contiguous.
 * Purpose: Feeds the contiguous-batch heuristic.
 * Parameters: p_view - batch writer to test.
 * Returns: true when all six streams have stride 1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Six stride checks.
 * Limitations: Does not verify pointer alignment.
 */
static inline bool _contiguous(const AabbBatchWriter &p_view) {
	return _contiguous(p_view.min_x) && _contiguous(p_view.min_y) && _contiguous(p_view.min_z) &&
			_contiguous(p_view.max_x) && _contiguous(p_view.max_y) && _contiguous(p_view.max_z);
}

/**
 * See gpi.h: returns the stable display name for a backend.
 * Purpose: Provides consistent names for diagnostics and logs.
 * Parameters: p_backend - backend value to name.
 * Returns: Static string name.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Unknown values return "unknown".
 */
const char *get_backend_name(Backend p_backend) {
	switch (p_backend) {
		case Backend::AUTO:
			return "auto";
		case Backend::SCALAR:
			return "scalar";
		case Backend::SSE2:
			return "sse2";
		case Backend::SSE41:
			return "sse41";
		case Backend::AVX:
			return "avx";
		case Backend::AVX2:
			return "avx2";
		case Backend::NEON:
			return "neon";
		case Backend::WASM_SIMD128:
			return "wasm_simd128";
		default:
			return "unknown";
	}
}

/**
 * See gpi.h: reports whether a backend is compiled in and CPU-supported.
 * Purpose: Validates override requests and availability queries.
 * Parameters: p_backend - backend to test.
 * Returns: true when the backend can execute here.
 * Side effects: May query CPU features.
 * Thread safety: Safe from any thread.
 * Performance: Switch plus cached feature query.
 * Limitations: AUTO, SSE41 and AVX are never available.
 */
bool is_backend_available(Backend p_backend) {
	switch (p_backend) {
		case Backend::SCALAR:
			return true;
#if defined(GPI_COMPILED_SSE2)
		case Backend::SSE2:
			return get_cpu_features().sse2;
#endif
#if defined(GPI_COMPILED_AVX2)
		case Backend::AVX2:
			return get_cpu_features().avx2;
#endif
#if defined(GPI_COMPILED_NEON)
		case Backend::NEON:
			return get_cpu_features().neon;
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
		case Backend::WASM_SIMD128:
			return get_cpu_features().wasm_simd128;
#endif
		default:
			return false;
	}
}

/**
 * Picks the fastest compiled backend supported by the CPU.
 * Purpose: Implements the AUTO resolution order AVX2 > SSE2 > NEON > WASM
 * SIMD128 > scalar.
 * Parameters: None.
 * Returns: Backend to use for AUTO dispatch.
 * Side effects: Queries CPU features.
 * Thread safety: Pure query with respect to GPI state.
 * Performance: Called once per process after AUTO resolution.
 * Limitations: Does not consider batch layout or size; _backend_for_batch()
 * applies those heuristics afterwards.
 */
static Backend _select_default_backend() {
	const CpuFeatures features = get_cpu_features();
#if defined(GPI_COMPILED_AVX2)
	if (features.avx2) {
		return Backend::AVX2;
	}
#endif
#if defined(GPI_COMPILED_SSE2)
	if (features.sse2) {
		return Backend::SSE2;
	}
#endif
#if defined(GPI_COMPILED_NEON)
	if (features.neon) {
		return Backend::NEON;
	}
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
	if (features.wasm_simd128) {
		return Backend::WASM_SIMD128;
	}
#endif
	return Backend::SCALAR;
}

/**
 * See gpi.h: returns the active backend, resolving AUTO on first use.
 * Purpose: Central backend query that honours the SIMD master switch.
 * Parameters: None.
 * Returns: Selected backend; SCALAR when SIMD is disabled.
 * Side effects: Caches the AUTO resolution atomically.
 * Thread safety: Safe from any thread.
 * Performance: O(1) after first resolution.
 * Limitations: Forced overrides bypass layout/size heuristics later.
 */
Backend get_active_backend() {
	if (!is_simd_enabled()) {
		return Backend::SCALAR;
	}
	const Backend current = (Backend)active_backend.load(std::memory_order_acquire);
	if (current != Backend::AUTO) {
		return current;
	}
	const Backend selected = _select_default_backend();
	active_backend.store((uint32_t)selected, std::memory_order_release);
	return selected;
}

/**
 * See gpi.h: forces a backend or restores AUTO dispatch.
 * Purpose: Diagnostic/test hook for backend A/B runs.
 * Parameters: p_backend - backend to force, or AUTO to clear.
 * Returns: true on success; false when unavailable.
 * Side effects: Updates backend_forced and active_backend atomically.
 * Thread safety: Not synchronized with concurrent bulk calls.
 * Performance: O(1).
 * Limitations: SIMD master switch still gates execution.
 */
bool set_backend_override(Backend p_backend) {
	if (p_backend == Backend::AUTO) {
		backend_forced.store(false, std::memory_order_release);
		active_backend.store((uint32_t)Backend::AUTO, std::memory_order_release);
		return true;
	}
	if (!is_backend_available(p_backend)) {
		return false;
	}
	backend_forced.store(true, std::memory_order_release);
	active_backend.store((uint32_t)p_backend, std::memory_order_release);
	return true;
}

/**
 * Applies batch-size and layout heuristics to the selected backend.
 * Purpose: Avoids SIMD overhead on tiny batches and avoids slow AVX2
 * gather/scatter on strided/AoS batches.
 * Parameters: p_backend - currently active backend; p_count - element count;
 * p_all_contiguous - true when all input/output streams have stride 1.
 * Returns: Backend that should actually execute the batch.
 * Side effects: None.
 * Thread safety: Reads the atomic force flag; safe from any thread.
 * Performance: O(1).
 * Limitations: Heuristics do not apply when a backend was explicitly forced.
 */
static inline Backend _backend_for_batch(Backend p_backend, uint32_t p_count, bool p_all_contiguous) {
	if (!backend_forced.load(std::memory_order_acquire) && p_count < 4) {
		// Too little work to amortize a SIMD call; the scalar path wins.
		return Backend::SCALAR;
	}
#if defined(GPI_COMPILED_SSE2) && defined(GPI_COMPILED_AVX2)
	if (!backend_forced.load(std::memory_order_acquire) && p_backend == Backend::AVX2) {
		// Avoid sending narrow batches through an 8-wide kernel with only a
		// scalar tail. 4-wide SSE2 wins until there is at least one AVX2 block.
		if (p_count < 8) {
			return Backend::SSE2;
		}
		// AVX2 gathers/scatters lose to contiguous SSE2 loads/stores on the
		// engine's current AoS layouts. Automatic dispatch therefore uses AVX2
		// only for fully contiguous SoA batches; explicit overrides can still
		// benchmark the gather path.
		if (!p_all_contiguous) {
			return Backend::SSE2;
		}
	}
#else
	(void)p_count;
	(void)p_all_contiguous;
#endif
	return p_backend;
}

/**
 * See gpi.h: transforms a batch of points by per-element affines.
 * Purpose: Frontend dispatch for point transforms.
 * Parameters: p_in - input points; p_transform - per-element affines;
 * r_out - output points; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count) and updates dispatch counters.
 * Thread safety: Safe for disjoint buffers.
 * Performance: One backend decision and one counter update per call.
 * Limitations: No aliasing checks; empty batches are ignored.
 */
void transform_positions(const PositionBatchView &p_in, const TransformBatchView &p_transform, const PositionBatchWriter &r_out, uint32_t p_count) {
	if (p_count == 0) {
		return;
	}
	const Backend selected = _backend_for_batch(get_active_backend(), p_count, _contiguous(p_in) && _contiguous(p_transform) && _contiguous(r_out));
	_record_dispatch(selected, p_count);
	switch (selected) {
#if defined(GPI_COMPILED_SSE2)
		case Backend::SSE2:
			Internal::transform_positions_sse2(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_AVX2)
		case Backend::AVX2:
			Internal::transform_positions_avx2(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_NEON)
		case Backend::NEON:
			Internal::transform_positions_neon(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
		case Backend::WASM_SIMD128:
			Internal::transform_positions_wasm_simd128(p_in, p_transform, r_out, p_count);
			return;
#endif
		default:
			Internal::transform_positions_scalar(p_in, p_transform, r_out, 0, p_count);
			return;
	}
}

/**
 * See gpi.h: transforms a batch of AABBs with Godot-compatible ordering.
 * Purpose: Frontend dispatch for AABB transforms.
 * Parameters: p_in - input bounds; p_transform - per-element affines;
 * r_out - output bounds; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count) and updates dispatch counters.
 * Thread safety: Safe for disjoint buffers.
 * Performance: One backend decision and one counter update per call.
 * Limitations: No aliasing checks; empty batches are ignored.
 */
void transform_aabbs(const AabbBatchView &p_in, const TransformBatchView &p_transform, const AabbBatchWriter &r_out, uint32_t p_count) {
	if (p_count == 0) {
		return;
	}
	const Backend selected = _backend_for_batch(get_active_backend(), p_count, _contiguous(p_in) && _contiguous(p_transform) && _contiguous(r_out));
	_record_dispatch(selected, p_count);
	switch (selected) {
#if defined(GPI_COMPILED_SSE2)
		case Backend::SSE2:
			Internal::transform_aabbs_sse2(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_AVX2)
		case Backend::AVX2:
			Internal::transform_aabbs_avx2(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_NEON)
		case Backend::NEON:
			Internal::transform_aabbs_neon(p_in, p_transform, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
		case Backend::WASM_SIMD128:
			Internal::transform_aabbs_wasm_simd128(p_in, p_transform, r_out, p_count);
			return;
#endif
		default:
			Internal::transform_aabbs_scalar(p_in, p_transform, r_out, 0, p_count);
			return;
	}
}

/**
 * See gpi.h: composes batches of affine transforms.
 * Purpose: Frontend dispatch for Transform3D-compatible affine composition.
 * Parameters: p_a - left transforms; p_b - right transforms; r_out - output
 * transforms; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_out[0..p_count) and updates dispatch counters.
 * Thread safety: Safe for disjoint buffers.
 * Performance: One backend decision and one counter update per call.
 * Limitations: No aliasing checks; empty batches are ignored.
 */
void compose_affines(const TransformBatchView &p_a, const TransformBatchView &p_b, const TransformBatchWriter &r_out, uint32_t p_count) {
	if (p_count == 0) {
		return;
	}
	const Backend selected = _backend_for_batch(get_active_backend(), p_count, _contiguous(p_a) && _contiguous(p_b) && _contiguous(r_out));
	_record_dispatch(selected, p_count);
	switch (selected) {
#if defined(GPI_COMPILED_SSE2)
		case Backend::SSE2:
			Internal::compose_affines_sse2(p_a, p_b, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_AVX2)
		case Backend::AVX2:
			Internal::compose_affines_avx2(p_a, p_b, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_NEON)
		case Backend::NEON:
			Internal::compose_affines_neon(p_a, p_b, r_out, p_count);
			return;
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
		case Backend::WASM_SIMD128:
			Internal::compose_affines_wasm_simd128(p_a, p_b, r_out, p_count);
			return;
#endif
		default:
			Internal::compose_affines_scalar(p_a, p_b, r_out, 0, p_count);
			return;
	}
}

/**
 * See gpi.h: classifies a batch of AABBs against frustum planes.
 * Purpose: Frontend dispatch for frustum culling.
 * Parameters: p_in - input bounds; p_frustum - planes; r_visible - output
 * flags; p_count - element count.
 * Returns: Nothing.
 * Side effects: Writes r_visible[0..p_count) and updates dispatch counters.
 * Thread safety: Safe for disjoint buffers.
 * Performance: One backend decision and one counter update per call.
 * Limitations: An empty frustum short-circuits to all-visible scalar
 * accounting; no aliasing checks.
 */
void classify_aabbs_frustum(const AabbBatchView &p_in, const FrustumPlanes &p_frustum, uint8_t *r_visible, uint32_t p_count) {
	if (p_count == 0) {
		return;
	}
	if (p_frustum.plane_count == 0) {
		_record_dispatch(Backend::SCALAR, p_count);
		for (uint32_t i = 0; i < p_count; i++) {
			r_visible[i] = 1;
		}
		return;
	}
	const Backend selected = _backend_for_batch(get_active_backend(), p_count, _contiguous(p_in));
	_record_dispatch(selected, p_count);
	switch (selected) {
#if defined(GPI_COMPILED_SSE2)
		case Backend::SSE2:
			Internal::classify_aabbs_frustum_sse2(p_in, p_frustum, r_visible, p_count);
			return;
#endif
#if defined(GPI_COMPILED_AVX2)
		case Backend::AVX2:
			Internal::classify_aabbs_frustum_avx2(p_in, p_frustum, r_visible, p_count);
			return;
#endif
#if defined(GPI_COMPILED_NEON)
		case Backend::NEON:
			Internal::classify_aabbs_frustum_neon(p_in, p_frustum, r_visible, p_count);
			return;
#endif
#if defined(GPI_COMPILED_WASM_SIMD128)
		case Backend::WASM_SIMD128:
			Internal::classify_aabbs_frustum_wasm_simd128(p_in, p_frustum, r_visible, p_count);
			return;
#endif
		default:
			Internal::classify_aabbs_frustum_scalar(p_in, p_frustum, r_visible, 0, p_count);
			return;
	}
}

} // namespace GPI
