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

namespace GPI {

namespace Detail {
std::atomic<bool> runtime_simd_enabled { true };
} // namespace Detail

static std::atomic<uint32_t> active_backend { (uint32_t)Backend::AUTO };
static std::atomic<bool> backend_forced { false };
static std::atomic<uint64_t> stat_simd_calls { 0 };
static std::atomic<uint64_t> stat_scalar_calls { 0 };
static std::atomic<uint64_t> stat_simd_elements { 0 };
static std::atomic<uint64_t> stat_scalar_elements { 0 };

void set_simd_enabled(bool p_enabled) {
	Detail::runtime_simd_enabled.store(p_enabled, std::memory_order_relaxed);
}

static inline void _record_dispatch(Backend p_backend, uint32_t p_count) {
	if (p_backend != Backend::SCALAR) {
		stat_simd_calls.fetch_add(1, std::memory_order_relaxed);
		stat_simd_elements.fetch_add(p_count, std::memory_order_relaxed);
	} else {
		stat_scalar_calls.fetch_add(1, std::memory_order_relaxed);
		stat_scalar_elements.fetch_add(p_count, std::memory_order_relaxed);
	}
}

DispatchStats get_dispatch_stats() {
	DispatchStats stats;
	stats.simd_calls = stat_simd_calls.load(std::memory_order_relaxed);
	stats.scalar_calls = stat_scalar_calls.load(std::memory_order_relaxed);
	stats.simd_elements = stat_simd_elements.load(std::memory_order_relaxed);
	stats.scalar_elements = stat_scalar_elements.load(std::memory_order_relaxed);
	return stats;
}

void reset_dispatch_stats() {
	stat_simd_calls.store(0, std::memory_order_relaxed);
	stat_scalar_calls.store(0, std::memory_order_relaxed);
	stat_simd_elements.store(0, std::memory_order_relaxed);
	stat_scalar_elements.store(0, std::memory_order_relaxed);
}

static inline bool _contiguous(const FloatArrayView &p_view) {
	return p_view.stride == 1;
}

static inline bool _contiguous(const FloatArrayWriter &p_view) {
	return p_view.stride == 1;
}

static inline bool _contiguous(const PositionBatchView &p_view) {
	return _contiguous(p_view.x) && _contiguous(p_view.y) && _contiguous(p_view.z);
}

static inline bool _contiguous(const PositionBatchWriter &p_view) {
	return _contiguous(p_view.x) && _contiguous(p_view.y) && _contiguous(p_view.z);
}

static inline bool _contiguous(const TransformBatchView &p_view) {
	return _contiguous(p_view.m00) && _contiguous(p_view.m01) && _contiguous(p_view.m02) && _contiguous(p_view.tx) &&
			_contiguous(p_view.m10) && _contiguous(p_view.m11) && _contiguous(p_view.m12) && _contiguous(p_view.ty) &&
			_contiguous(p_view.m20) && _contiguous(p_view.m21) && _contiguous(p_view.m22) && _contiguous(p_view.tz);
}

static inline bool _contiguous(const TransformBatchWriter &p_view) {
	return _contiguous(p_view.m00) && _contiguous(p_view.m01) && _contiguous(p_view.m02) && _contiguous(p_view.tx) &&
			_contiguous(p_view.m10) && _contiguous(p_view.m11) && _contiguous(p_view.m12) && _contiguous(p_view.ty) &&
			_contiguous(p_view.m20) && _contiguous(p_view.m21) && _contiguous(p_view.m22) && _contiguous(p_view.tz);
}

static inline bool _contiguous(const AabbBatchView &p_view) {
	return _contiguous(p_view.min_x) && _contiguous(p_view.min_y) && _contiguous(p_view.min_z) &&
			_contiguous(p_view.max_x) && _contiguous(p_view.max_y) && _contiguous(p_view.max_z);
}

static inline bool _contiguous(const AabbBatchWriter &p_view) {
	return _contiguous(p_view.min_x) && _contiguous(p_view.min_y) && _contiguous(p_view.min_z) &&
			_contiguous(p_view.max_x) && _contiguous(p_view.max_y) && _contiguous(p_view.max_z);
}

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
