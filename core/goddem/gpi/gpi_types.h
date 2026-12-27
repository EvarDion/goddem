/**************************************************************************/
/*  gpi_types.h                                                           */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

/**
 * @file gpi_types.h
 * Shared value types and strided buffer views for the GPI batch API.
 *
 * Purpose: Keeps the public kernel signatures dependency-free and usable on
 * all supported platforms.
 * Thread safety: Plain value types; safe to copy between threads when no
 * thread mutates the referenced buffers concurrently.
 * Performance: Views are small trivially copyable structs.
 */

#pragma once

#include <cstdint>

namespace GPI {

/**
 * Identifies a GPI backend.
 *
 * Purpose: Selects or reports the kernel implementation used for dispatch.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: SSE41 and AVX are reserved names and have no backend
 * implementation yet.
 */
enum class Backend : uint32_t {
	AUTO = 0, ///< Resolve to the fastest supported compiled backend.
	SCALAR, ///< Portable reference backend.
	SSE2, ///< x86-64 SSE2 4-wide backend.
	SSE41, ///< Reserved; no backend yet.
	AVX, ///< Reserved; no backend yet.
	AVX2, ///< x86-64 AVX2 8-wide backend.
	NEON, ///< AArch64 NEON 4-wide backend.
	WASM_SIMD128, ///< WebAssembly 128-bit SIMD 4-wide backend.
	COUNT, ///< Sentinel upper bound for backend indexing.
};

/**
 * CPU SIMD feature flags detected at runtime.
 *
 * Purpose: Drives backend availability checks and automatic dispatch.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: Small trivially copyable struct.
 * Limitations: Only features relevant to compiled backends are queried.
 */
struct CpuFeatures {
	bool scalar = true; ///< Scalar fallback is always available.
	bool sse2 = false; ///< CPU supports SSE2.
	bool sse41 = false; ///< CPU supports SSE4.1.
	bool avx = false; ///< CPU supports AVX state and OS XSAVE enablement.
	bool avx2 = false; ///< CPU supports AVX2 and AVX state is enabled.
	bool fma = false; ///< CPU supports FMA and AVX state is enabled.
	bool neon = false; ///< CPU supports AArch64 NEON.
	bool wasm_simd128 = false; ///< Build/CPU supports WASM SIMD128.
};

/**
 * Accumulated dispatch counters.
 *
 * Purpose: Records how many bulk calls and elements ran through SIMD versus
 * scalar kernels for diagnostics and benchmarks.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Returned as a snapshot; safe to copy.
 * Performance: Four 64-bit counters.
 * Limitations: Counts calls through the GPI frontend only.
 */
struct DispatchStats {
	uint64_t simd_calls = 0; ///< Bulk calls dispatched to a SIMD backend.
	uint64_t scalar_calls = 0; ///< Bulk calls dispatched to SCALAR.
	uint64_t simd_elements = 0; ///< Elements processed by SIMD calls.
	uint64_t scalar_elements = 0; ///< Elements processed by scalar calls.
};

/**
 * Read-only strided view of a float array.
 *
 * Purpose: Lets the same bulk API read contiguous SoA arrays (stride 1) or one
 * field from an AoS struct (for example stride 6 for an AABB).
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning view; the caller must keep data alive and stable.
 * Performance: Passed by const reference to kernels.
 * Limitations: Stride is measured in floats; no bounds checking is performed.
 */
struct FloatArrayView {
	const float *data = nullptr; ///< Non-owning base pointer.
	uint32_t stride = 1; ///< Distance between consecutive elements in floats.
};

/**
 * Writable strided view of a float array.
 *
 * Purpose: Describes one output field stream for GPI kernels.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning view; the caller must keep data alive and avoid
 * overlapping reads/writes.
 * Performance: Passed by const reference to kernels.
 * Limitations: Stride is measured in floats; no bounds checking is performed.
 */
struct FloatArrayWriter {
	float *data = nullptr; ///< Non-owning base pointer.
	uint32_t stride = 1; ///< Distance between consecutive elements in floats.
};

/**
 * Input views for a batch of XYZ positions.
 *
 * Purpose: Groups the three coordinate streams passed to transform_positions.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller owns lifetime.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct PositionBatchView {
	FloatArrayView x; ///< X coordinate stream.
	FloatArrayView y; ///< Y coordinate stream.
	FloatArrayView z; ///< Z coordinate stream.
};

/**
 * Output views for a batch of XYZ positions.
 *
 * Purpose: Groups the three coordinate streams written by transform_positions.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller must ensure they do not overlap
 * inputs.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct PositionBatchWriter {
	FloatArrayWriter x; ///< X coordinate stream.
	FloatArrayWriter y; ///< Y coordinate stream.
	FloatArrayWriter z; ///< Z coordinate stream.
};

/**
 * Input views for a batch of row-major affine transforms.
 *
 * Purpose: Exposes Transform3D-compatible affine rows in SoA form:
 * m00 m01 m02 tx / m10 m11 m12 ty / m20 m21 m22 tz.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller owns lifetime.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct TransformBatchView {
	FloatArrayView m00, m01, m02, tx; ///< Row 0 basis columns and X translation.
	FloatArrayView m10, m11, m12, ty; ///< Row 1 basis columns and Y translation.
	FloatArrayView m20, m21, m22, tz; ///< Row 2 basis columns and Z translation.
};

/**
 * Output views for a batch of row-major affine transforms.
 *
 * Purpose: Writable form of TransformBatchView for batch composition outputs.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller must ensure they do not overlap
 * inputs.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct TransformBatchWriter {
	FloatArrayWriter m00, m01, m02, tx; ///< Row 0 basis columns and X translation.
	FloatArrayWriter m10, m11, m12, ty; ///< Row 1 basis columns and Y translation.
	FloatArrayWriter m20, m21, m22, tz; ///< Row 2 basis columns and Z translation.
};

/**
 * Input views for a batch of AABBs stored as separate min/max corners.
 *
 * Purpose: Describes the six bound streams read by transform_aabbs and
 * classify_aabbs_frustum.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller owns lifetime.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct AabbBatchView {
	FloatArrayView min_x, min_y, min_z; ///< Minimum corner component streams.
	FloatArrayView max_x, max_y, max_z; ///< Maximum corner component streams.
};

/**
 * Output views for a batch of AABBs stored as separate min/max corners.
 *
 * Purpose: Describes the six bound streams written by transform_aabbs.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Non-owning views; caller must ensure they do not overlap
 * inputs.
 * Performance: Small trivially copyable struct.
 * Limitations: No bounds or aliasing checks.
 */
struct AabbBatchWriter {
	FloatArrayWriter min_x, min_y, min_z; ///< Minimum corner component streams.
	FloatArrayWriter max_x, max_y, max_z; ///< Maximum corner component streams.
};

/**
 * Six frustum planes in SoA form for batch AABB classification.
 *
 * Purpose: Stores plane normals, plane offsets and precomputed AABB corner
 * selection masks compatible with InstanceBounds::in_frustum.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: Mutated by clear() and set_plane().
 * Thread safety: Value type; configure on one thread before sharing.
 * Performance: Contiguous fixed-size arrays; O(1) plane insertion.
 * Limitations: At most six planes; planes beyond index 5 are ignored.
 */
struct FrustumPlanes {
	uint32_t plane_count = 0; ///< Number of active planes (0..6).
	float nx[6] = {}; ///< Plane normal X components.
	float ny[6] = {}; ///< Plane normal Y components.
	float nz[6] = {}; ///< Plane normal Z components.
	float d[6] = {}; ///< Plane offsets.
	uint8_t choose_max[6][3] = {}; ///< Per-plane corner selector: 0 = min, 1 = max.

	/**
	 * Resets the frustum to contain no planes.
	 * Purpose: Lets callers reuse a FrustumPlanes instance.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Sets plane_count to 0; plane arrays are left unchanged.
	 * Thread safety: Not thread-safe on a shared instance.
	 * Performance: O(1).
	 * Limitations: Does not clear plane coefficients; set_plane overwrites them.
	 */
	void clear() {
		plane_count = 0;
	}

	/**
	 * Sets one frustum plane and updates the AABB corner selector.
	 * Purpose: Stores a plane as nx*x + ny*y + nz*z - d >= 0 outside and
	 * precomputes which AABB corner is furthest along the normal.
	 * Parameters: p_index - plane slot (0..5; out-of-range values are ignored);
	 * p_nx, p_ny, p_nz - plane normal; p_d - plane offset.
	 * Returns: Nothing.
	 * Side effects: Writes the plane slot and grows plane_count to at least
	 * p_index + 1.
	 * Thread safety: Not thread-safe on a shared instance.
	 * Performance: O(1).
	 * Limitations: Indices >= 6 are silently ignored; no validation of the
	 * normal length or d is performed.
	 */
	void set_plane(uint32_t p_index, float p_nx, float p_ny, float p_nz, float p_d) {
		if (p_index >= 6) {
			return;
		}
		nx[p_index] = p_nx;
		ny[p_index] = p_ny;
		nz[p_index] = p_nz;
		d[p_index] = p_d;
		choose_max[p_index][0] = p_nx > 0.0f ? 0 : 1;
		choose_max[p_index][1] = p_ny > 0.0f ? 0 : 1;
		choose_max[p_index][2] = p_nz > 0.0f ? 0 : 1;
		if (p_index + 1 > plane_count) {
			plane_count = p_index + 1;
		}
	}
};

} // namespace GPI
