/**************************************************************************/
/*  test_gpi.cpp                                                          */
/**************************************************************************/
/* Project Goddem - GPI correctness tests.                                */
/**************************************************************************/

#include "core/goddem/gpi/gpi.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_gpi)

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace TestGPI {

using namespace GPI;

/**
 * Test fixture arrays for one GPI batch operation.
 *
 * Purpose: Stores packed SoA input/output buffers shared by kernel tests.
 * Thread safety: Test-thread only; buffers are not shared across workers.
 * Performance: Heap-allocates vectors on resize(); test-only.
 * Limitations: Only provides contiguous stride-1 views; AoS strided views are
 * built directly inside the layout test.
 */
struct Buffers {
	uint32_t count = 0;
	std::vector<float> min_x, min_y, min_z, max_x, max_y, max_z;
	std::vector<float> m00, m01, m02, tx, m10, m11, m12, ty, m20, m21, m22, tz;
	std::vector<float> pos_x, pos_y, pos_z;
	std::vector<float> out_min_x, out_min_y, out_min_z, out_max_x, out_max_y, out_max_z;
	std::vector<float> out_pos_x, out_pos_y, out_pos_z;

	/**
	 * Resizes every fixture stream to p_count elements.
	 * Purpose: Prepares input and output buffers before filling.
	 * Parameters: p_count - number of batch elements.
	 * Returns: Nothing.
	 * Side effects: Reallocates all vectors.
	 * Thread safety: Test-thread only.
	 * Performance: Test-only.
	 * Limitations: Does not initialise element values.
	 */
	void resize(uint32_t p_count) {
		count = p_count;
		min_x.resize(count);
		min_y.resize(count);
		min_z.resize(count);
		max_x.resize(count);
		max_y.resize(count);
		max_z.resize(count);
		m00.resize(count);
		m01.resize(count);
		m02.resize(count);
		tx.resize(count);
		m10.resize(count);
		m11.resize(count);
		m12.resize(count);
		ty.resize(count);
		m20.resize(count);
		m21.resize(count);
		m22.resize(count);
		tz.resize(count);
		pos_x.resize(count);
		pos_y.resize(count);
		pos_z.resize(count);
		out_min_x.resize(count);
		out_min_y.resize(count);
		out_min_z.resize(count);
		out_max_x.resize(count);
		out_max_y.resize(count);
		out_max_z.resize(count);
		out_pos_x.resize(count);
		out_pos_y.resize(count);
		out_pos_z.resize(count);
	}

	/**
	 * Fills fixture inputs with deterministic pseudo-random values.
	 * Purpose: Gives each test case reproducible geometry and transforms.
	 * Parameters: p_seed - seed for the local Mersenne Twister.
	 * Returns: Nothing.
	 * Side effects: Overwrites input streams; output streams untouched.
	 * Thread safety: Test-thread only.
	 * Performance: Test-only.
	 * Limitations: Coordinates and matrices are intentionally benign ranges.
	 */
	void fill(uint32_t p_seed) {
		std::mt19937 rng(p_seed);
		std::uniform_real_distribution<float> coord(-20.0f, 20.0f);
		std::uniform_real_distribution<float> extent(0.01f, 8.0f);
		std::uniform_real_distribution<float> matrix(-2.0f, 2.0f);
		for (uint32_t i = 0; i < count; i++) {
			min_x[i] = coord(rng);
			min_y[i] = coord(rng);
			min_z[i] = coord(rng);
			max_x[i] = min_x[i] + extent(rng);
			max_y[i] = min_y[i] + extent(rng);
			max_z[i] = min_z[i] + extent(rng);
			m00[i] = matrix(rng);
			m01[i] = matrix(rng);
			m02[i] = matrix(rng);
			m10[i] = matrix(rng);
			m11[i] = matrix(rng);
			m12[i] = matrix(rng);
			m20[i] = matrix(rng);
			m21[i] = matrix(rng);
			m22[i] = matrix(rng);
			tx[i] = coord(rng);
			ty[i] = coord(rng);
			tz[i] = coord(rng);
			pos_x[i] = coord(rng);
			pos_y[i] = coord(rng);
			pos_z[i] = coord(rng);
		}
	}

	/**
	 * Returns SoA input views for the fixture AABBs.
	 * Purpose: Supplies transform/classification inputs to GPI kernels.
	 * Parameters: None.
	 * Returns: Six stride-1 AabbBatchView streams.
	 * Side effects: None.
	 * Thread safety: Caller must keep the fixture alive.
	 * Performance: Test-only.
	 * Limitations: Views expire if the fixture is resized.
	 */
	AabbBatchView aabb_in() const {
		return { { min_x.data(), 1 }, { min_y.data(), 1 }, { min_z.data(), 1 }, { max_x.data(), 1 }, { max_y.data(), 1 }, { max_z.data(), 1 } };
	}

	/**
	 * Returns SoA output writers for transformed AABBs.
	 * Purpose: Supplies transform output storage to GPI kernels.
	 * Parameters: None.
	 * Returns: Six stride-1 AabbBatchWriter streams.
	 * Side effects: None.
	 * Thread safety: Test-thread only.
	 * Performance: Test-only.
	 * Limitations: Views expire if the fixture is resized.
	 */
	AabbBatchWriter aabb_out() {
		return { { out_min_x.data(), 1 }, { out_min_y.data(), 1 }, { out_min_z.data(), 1 }, { out_max_x.data(), 1 }, { out_max_y.data(), 1 }, { out_max_z.data(), 1 } };
	}

	/**
	 * Returns SoA output writers for transformed positions.
	 * Purpose: Supplies point-transform output storage to GPI kernels.
	 * Parameters: None.
	 * Returns: Three stride-1 PositionBatchWriter streams.
	 * Side effects: None.
	 * Thread safety: Test-thread only.
	 * Performance: Test-only.
	 * Limitations: Views expire if the fixture is resized.
	 */
	PositionBatchWriter pos_out() {
		return { { out_pos_x.data(), 1 }, { out_pos_y.data(), 1 }, { out_pos_z.data(), 1 } };
	}

	/**
	 * Returns SoA input views for fixture points.
	 * Purpose: Supplies point-transform inputs to GPI kernels.
	 * Parameters: None.
	 * Returns: Three stride-1 PositionBatchView streams.
	 * Side effects: None.
	 * Thread safety: Caller must keep the fixture alive.
	 * Performance: Test-only.
	 * Limitations: Views expire if the fixture is resized.
	 */
	PositionBatchView pos_in() const {
		return { { pos_x.data(), 1 }, { pos_y.data(), 1 }, { pos_z.data(), 1 } };
	}

	/**
	 * Returns SoA input views for fixture affine transforms.
	 * Purpose: Shares one transform batch across point/AABB/composition tests.
	 * Parameters: None.
	 * Returns: Twelve stride-1 TransformBatchView streams.
	 * Side effects: None.
	 * Thread safety: Caller must keep the fixture alive.
	 * Performance: Test-only.
	 * Limitations: Views expire if the fixture is resized.
	 */
	TransformBatchView transforms() const {
		return { { m00.data(), 1 }, { m01.data(), 1 }, { m02.data(), 1 }, { tx.data(), 1 }, { m10.data(), 1 }, { m11.data(), 1 }, { m12.data(), 1 }, { ty.data(), 1 }, { m20.data(), 1 }, { m21.data(), 1 }, { m22.data(), 1 }, { tz.data(), 1 } };
	}
};

/**
 * Returns the backends available on this build and CPU.
 * Purpose: Defines the equivalence-test iteration set.
 * Parameters: None.
 * Returns: Scalar plus every compiled/supported SIMD backend.
 * Side effects: Queries backend availability.
 * Thread safety: Safe from any thread.
 * Performance: Not a hot path; test-only.
 * Limitations: Never includes AUTO/COUNT.
 */
static std::vector<GPI::Backend> get_available_backends() {
	std::vector<GPI::Backend> backends;
	backends.push_back(GPI::Backend::SCALAR);
	if (GPI::is_backend_available(GPI::Backend::SSE2)) {
		backends.push_back(GPI::Backend::SSE2);
	}
	if (GPI::is_backend_available(GPI::Backend::AVX2)) {
		backends.push_back(GPI::Backend::AVX2);
	}
	return backends;
}

/**
 * Compares two floats by their raw bit patterns.
 * Purpose: Detects signed-zero and exact rounding differences in kernel tests.
 * Parameters: p_a - first value; p_b - second value.
 * Returns: true when both have identical 32-bit representations.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Treats different NaNs as unequal; use the edge test's semantic
 * equality helper for NaN cases.
 */
static bool float_bits_equal(float p_a, float p_b) {
	uint32_t a;
	uint32_t b;
	std::memcpy(&a, &p_a, sizeof(a));
	std::memcpy(&b, &p_b, sizeof(b));
	return a == b;
}

/**
 * Compares the leading p_count floats of two arrays bit-for-bit.
 * Purpose: Verifies SIMD kernels match scalar output exactly.
 * Parameters: p_a - first array; p_b - second array; p_count - prefix length.
 * Returns: true when every compared float has identical bits.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(p_count); test-only.
 * Limitations: Does not tolerate NaN payload differences.
 */
static bool arrays_bit_equal(const std::vector<float> &p_a, const std::vector<float> &p_b, uint32_t p_count) {
	for (uint32_t i = 0; i < p_count; i++) {
		if (!float_bits_equal(p_a[i], p_b[i])) {
			return false;
		}
	}
	return true;
}

/**
 * Builds a symmetric six-plane box frustum for classification tests.
 * Purpose: Provides a deterministic frustum shared by kernel comparisons.
 * Parameters: None.
 * Returns: FrustumPlanes with planes at +/-10 on each axis.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1); test-only.
 * Limitations: Only exercises axis-aligned planes.
 */
static GPI::FrustumPlanes make_frustum() {
	GPI::FrustumPlanes frustum;
	frustum.set_plane(0, 1.0f, 0.0f, 0.0f, 10.0f);
	frustum.set_plane(1, -1.0f, 0.0f, 0.0f, 10.0f);
	frustum.set_plane(2, 0.0f, 1.0f, 0.0f, 10.0f);
	frustum.set_plane(3, 0.0f, -1.0f, 0.0f, 10.0f);
	frustum.set_plane(4, 0.0f, 0.0f, 1.0f, 10.0f);
	frustum.set_plane(5, 0.0f, 0.0f, -1.0f, 10.0f);
	return frustum;
}

} // namespace TestGPI

TEST_CASE("[GPI] Backend dispatch reports available backends") {
	CHECK(GPI::is_backend_available(GPI::Backend::SCALAR));
	const GPI::Backend active = GPI::get_active_backend();
	CHECK(active != GPI::Backend::AUTO);
	CHECK(active != GPI::Backend::COUNT);
	CHECK(GPI::is_backend_available(active));

	// Not implemented yet: forcing an unavailable backend must fail cleanly.
	CHECK_FALSE(GPI::set_backend_override(GPI::Backend::AVX));
	CHECK(GPI::is_backend_available(GPI::Backend::SCALAR));
	CHECK(GPI::set_backend_override(GPI::Backend::AUTO));
}

TEST_CASE("[GPI] transform_positions matches scalar bit-for-bit") {
	using namespace TestGPI;
	const uint32_t counts[] = { 0, 1, 3, 4, 7, 8, 9, 15, 16, 17, 33 };
	for (uint32_t count : counts) {
		Buffers reference;
		reference.resize(count);
		reference.fill(100 + count);
		const GPI::TransformBatchView transforms = reference.transforms();
		REQUIRE(GPI::set_backend_override(GPI::Backend::SCALAR));
		GPI::transform_positions(reference.pos_in(), transforms, reference.pos_out(), count);

		for (GPI::Backend backend : get_available_backends()) {
			Buffers actual;
			actual.resize(count);
			actual.fill(100 + count);
			REQUIRE(GPI::set_backend_override(backend));
			GPI::transform_positions(actual.pos_in(), transforms, actual.pos_out(), count);
			CHECK(arrays_bit_equal(reference.out_pos_x, actual.out_pos_x, count));
			CHECK(arrays_bit_equal(reference.out_pos_y, actual.out_pos_y, count));
			CHECK(arrays_bit_equal(reference.out_pos_z, actual.out_pos_z, count));
		}
		REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
	}
}

TEST_CASE("[GPI] transform_aabbs matches scalar bit-for-bit in SoA and AoS layouts") {
	using namespace TestGPI;
	const uint32_t counts[] = { 0, 1, 3, 4, 7, 8, 9, 15, 16, 17, 33 };
	for (uint32_t count : counts) {
		Buffers reference;
		reference.resize(count);
		reference.fill(300 + count);
		const GPI::TransformBatchView transforms = reference.transforms();
		REQUIRE(GPI::set_backend_override(GPI::Backend::SCALAR));
		GPI::transform_aabbs(reference.aabb_in(), transforms, reference.aabb_out(), count);

		for (GPI::Backend backend : get_available_backends()) {
			Buffers actual;
			actual.resize(count);
			actual.fill(300 + count);
			REQUIRE(GPI::set_backend_override(backend));
			GPI::transform_aabbs(actual.aabb_in(), transforms, actual.aabb_out(), count);
			CHECK(arrays_bit_equal(reference.out_min_x, actual.out_min_x, count));
			CHECK(arrays_bit_equal(reference.out_min_y, actual.out_min_y, count));
			CHECK(arrays_bit_equal(reference.out_min_z, actual.out_min_z, count));
			CHECK(arrays_bit_equal(reference.out_max_x, actual.out_max_x, count));
			CHECK(arrays_bit_equal(reference.out_max_y, actual.out_max_y, count));
			CHECK(arrays_bit_equal(reference.out_max_z, actual.out_max_z, count));
		}

		// AoS views: bounds stride 6, transforms stride 12.
		if (count > 0) {
			std::vector<float> bounds(count * 6);
			std::vector<float> transform_data(count * 12);
			std::vector<float> out_bounds_ref(count * 6);
			std::vector<float> out_bounds_actual(count * 6);
			for (uint32_t i = 0; i < count; i++) {
				bounds[i * 6 + 0] = reference.min_x[i];
				bounds[i * 6 + 1] = reference.min_y[i];
				bounds[i * 6 + 2] = reference.min_z[i];
				bounds[i * 6 + 3] = reference.max_x[i];
				bounds[i * 6 + 4] = reference.max_y[i];
				bounds[i * 6 + 5] = reference.max_z[i];
				transform_data[i * 12 + 0] = reference.m00[i];
				transform_data[i * 12 + 1] = reference.m01[i];
				transform_data[i * 12 + 2] = reference.m02[i];
				transform_data[i * 12 + 3] = reference.tx[i];
				transform_data[i * 12 + 4] = reference.m10[i];
				transform_data[i * 12 + 5] = reference.m11[i];
				transform_data[i * 12 + 6] = reference.m12[i];
				transform_data[i * 12 + 7] = reference.ty[i];
				transform_data[i * 12 + 8] = reference.m20[i];
				transform_data[i * 12 + 9] = reference.m21[i];
				transform_data[i * 12 + 10] = reference.m22[i];
				transform_data[i * 12 + 11] = reference.tz[i];
			}
			GPI::AabbBatchView in_aos {
				{ bounds.data() + 0, 6 }, { bounds.data() + 1, 6 }, { bounds.data() + 2, 6 },
				{ bounds.data() + 3, 6 }, { bounds.data() + 4, 6 }, { bounds.data() + 5, 6 },
			};
			GPI::TransformBatchView transform_aos {
				{ transform_data.data() + 0, 12 }, { transform_data.data() + 1, 12 }, { transform_data.data() + 2, 12 }, { transform_data.data() + 3, 12 },
				{ transform_data.data() + 4, 12 }, { transform_data.data() + 5, 12 }, { transform_data.data() + 6, 12 }, { transform_data.data() + 7, 12 },
				{ transform_data.data() + 8, 12 }, { transform_data.data() + 9, 12 }, { transform_data.data() + 10, 12 }, { transform_data.data() + 11, 12 },
			};
			GPI::AabbBatchWriter out_aos_ref {
				{ out_bounds_ref.data() + 0, 6 }, { out_bounds_ref.data() + 1, 6 }, { out_bounds_ref.data() + 2, 6 },
				{ out_bounds_ref.data() + 3, 6 }, { out_bounds_ref.data() + 4, 6 }, { out_bounds_ref.data() + 5, 6 },
			};
			GPI::AabbBatchWriter out_aos_actual {
				{ out_bounds_actual.data() + 0, 6 }, { out_bounds_actual.data() + 1, 6 }, { out_bounds_actual.data() + 2, 6 },
				{ out_bounds_actual.data() + 3, 6 }, { out_bounds_actual.data() + 4, 6 }, { out_bounds_actual.data() + 5, 6 },
			};
			for (GPI::Backend backend : get_available_backends()) {
				REQUIRE(GPI::set_backend_override(backend));
				if (backend == GPI::Backend::SCALAR) {
					GPI::transform_aabbs(in_aos, transform_aos, out_aos_ref, count);
				} else {
					GPI::transform_aabbs(in_aos, transform_aos, out_aos_actual, count);
					CHECK(out_bounds_actual == out_bounds_ref);
				}
			}
		}
		REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
	}
}

TEST_CASE("[GPI] classify_aabbs_frustum matches scalar") {
	using namespace TestGPI;
	const GPI::FrustumPlanes frustum = make_frustum();
	const uint32_t counts[] = { 0, 1, 3, 4, 7, 8, 9, 15, 16, 17, 65 };
	for (uint32_t count : counts) {
		Buffers reference;
		reference.resize(count);
		reference.fill(700 + count);
		// Place half the AABBs inside the test box, half outside/borderline.
		for (uint32_t i = 0; i < count; i++) {
			if (i % 2 == 0) {
				reference.min_x[i] -= 30.0f;
			}
		}
		std::vector<uint8_t> ref_visible(count, 0);
		REQUIRE(GPI::set_backend_override(GPI::Backend::SCALAR));
		GPI::classify_aabbs_frustum(reference.aabb_in(), frustum, ref_visible.data(), count);

		for (GPI::Backend backend : get_available_backends()) {
			std::vector<uint8_t> visible(count, 0xAA);
			REQUIRE(GPI::set_backend_override(backend));
			GPI::classify_aabbs_frustum(reference.aabb_in(), frustum, visible.data(), count);
			CHECK(visible == ref_visible);
		}
		REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
	}
}

TEST_CASE("[GPI] edge values follow the scalar reference semantics") {
	using namespace TestGPI;
	const float nan_v = std::numeric_limits<float>::quiet_NaN();
	const float inf_v = std::numeric_limits<float>::infinity();
	const float values[13] = { 0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.25f, inf_v, -inf_v, nan_v, 1.0e-30f, 1.0e30f, -3.0f, 2.0f };

	auto semantic_equal = [](float p_a, float p_b) {
		if (std::isnan(p_a) || std::isnan(p_b)) {
			return std::isnan(p_a) && std::isnan(p_b);
		}
		return float_bits_equal(p_a, p_b);
	};

	Buffers ref;
	ref.resize(13);
	ref.fill(999);
	for (uint32_t i = 0; i < 13; i++) {
		ref.pos_x[i] = values[i];
		ref.pos_y[i] = values[(i + 3) % 13];
		ref.pos_z[i] = values[(i + 7) % 13];
		ref.min_x[i] = -std::fabs(values[i]);
		ref.min_y[i] = -std::fabs(values[(i + 2) % 13]);
		ref.min_z[i] = -std::fabs(values[(i + 4) % 13]);
		ref.max_x[i] = std::fabs(values[(i + 5) % 13]);
		ref.max_y[i] = std::fabs(values[(i + 6) % 13]);
		ref.max_z[i] = std::fabs(values[(i + 8) % 13]);
		// Signed-zero and negative transforms exercise the scalar e < f branch.
		ref.m00[i] = (i % 2) ? -1.0f : 1.0f;
		ref.m01[i] = values[(i + 9) % 13];
		ref.m02[i] = -0.0f;
		ref.m10[i] = 0.0f;
		ref.m11[i] = (i % 3 == 0) ? -1.0f : 1.0f;
		ref.m12[i] = values[(i + 10) % 13];
		ref.m20[i] = -0.0f;
		ref.m21[i] = 0.0f;
		ref.m22[i] = (i % 2) ? 0.5f : -0.5f;
		ref.tx[i] = values[(i + 11) % 13];
		ref.ty[i] = -0.0f;
		ref.tz[i] = inf_v * ((i % 2) ? 1.0f : -1.0f);
	}

	const GPI::TransformBatchView transforms = ref.transforms();
	const GPI::FrustumPlanes frustum = make_frustum();
	REQUIRE(GPI::set_backend_override(GPI::Backend::SCALAR));
	GPI::transform_positions(ref.pos_in(), transforms, ref.pos_out(), 13);
	GPI::transform_aabbs(ref.aabb_in(), transforms, ref.aabb_out(), 13);
	std::vector<uint8_t> ref_visible(13, 0);
	GPI::classify_aabbs_frustum(ref.aabb_in(), frustum, ref_visible.data(), 13);

	for (GPI::Backend backend : get_available_backends()) {
		if (backend == GPI::Backend::SCALAR) {
			continue;
		}
		Buffers actual;
		actual.resize(13);
		actual.fill(999);
		for (uint32_t i = 0; i < 13; i++) {
			actual.pos_x[i] = ref.pos_x[i];
			actual.pos_y[i] = ref.pos_y[i];
			actual.pos_z[i] = ref.pos_z[i];
			actual.min_x[i] = ref.min_x[i];
			actual.min_y[i] = ref.min_y[i];
			actual.min_z[i] = ref.min_z[i];
			actual.max_x[i] = ref.max_x[i];
			actual.max_y[i] = ref.max_y[i];
			actual.max_z[i] = ref.max_z[i];
			actual.m00[i] = ref.m00[i];
			actual.m01[i] = ref.m01[i];
			actual.m02[i] = ref.m02[i];
			actual.tx[i] = ref.tx[i];
			actual.m10[i] = ref.m10[i];
			actual.m11[i] = ref.m11[i];
			actual.m12[i] = ref.m12[i];
			actual.ty[i] = ref.ty[i];
			actual.m20[i] = ref.m20[i];
			actual.m21[i] = ref.m21[i];
			actual.m22[i] = ref.m22[i];
			actual.tz[i] = ref.tz[i];
		}
		REQUIRE(GPI::set_backend_override(backend));
		GPI::transform_positions(actual.pos_in(), transforms, actual.pos_out(), 13);
		GPI::transform_aabbs(actual.aabb_in(), transforms, actual.aabb_out(), 13);
		std::vector<uint8_t> visible(13, 0xAA);
		GPI::classify_aabbs_frustum(actual.aabb_in(), frustum, visible.data(), 13);
		for (uint32_t i = 0; i < 13; i++) {
			CHECK(semantic_equal(ref.out_pos_x[i], actual.out_pos_x[i]));
			CHECK(semantic_equal(ref.out_pos_y[i], actual.out_pos_y[i]));
			CHECK(semantic_equal(ref.out_pos_z[i], actual.out_pos_z[i]));
			CHECK(semantic_equal(ref.out_min_x[i], actual.out_min_x[i]));
			CHECK(semantic_equal(ref.out_min_y[i], actual.out_min_y[i]));
			CHECK(semantic_equal(ref.out_min_z[i], actual.out_min_z[i]));
			CHECK(semantic_equal(ref.out_max_x[i], actual.out_max_x[i]));
			CHECK(semantic_equal(ref.out_max_y[i], actual.out_max_y[i]));
			CHECK(semantic_equal(ref.out_max_z[i], actual.out_max_z[i]));
		}
		CHECK(visible == ref_visible);
	}
	REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
}

TEST_CASE("[GPI] runtime SIMD switch forces scalar and restores dispatch") {
	REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
	GPI::set_simd_enabled(true);
	CHECK(GPI::is_simd_enabled());
	const GPI::Backend original = GPI::get_active_backend();
	CHECK(original != GPI::Backend::SCALAR);

	// Even an explicit backend override must not run SIMD while the global
	// switch is off: this is the switch developers/testers/users toggle.
	if (GPI::is_backend_available(GPI::Backend::AVX2)) {
		REQUIRE(GPI::set_backend_override(GPI::Backend::AVX2));
		GPI::set_simd_enabled(false);
		CHECK_FALSE(GPI::is_simd_enabled());
		CHECK(GPI::get_active_backend() == GPI::Backend::SCALAR);
		GPI::set_simd_enabled(true);
		CHECK(GPI::is_simd_enabled());
		CHECK(GPI::get_active_backend() == GPI::Backend::AVX2);
	} else {
		GPI::set_simd_enabled(false);
		CHECK_FALSE(GPI::is_simd_enabled());
		CHECK(GPI::get_active_backend() == GPI::Backend::SCALAR);
		GPI::set_simd_enabled(true);
		CHECK(GPI::is_simd_enabled());
	}
	REQUIRE(GPI::set_backend_override(GPI::Backend::AUTO));
	CHECK(GPI::get_active_backend() == original);

	// Dispatch counters must prove which family actually ran.
	GPI::set_simd_enabled(true);
	GPI::reset_dispatch_stats();
	float min_x[8], min_y[8], min_z[8], max_x[8], max_y[8], max_z[8];
	for (int i = 0; i < 8; i++) {
		min_x[i] = min_y[i] = min_z[i] = 0.0f;
		max_x[i] = max_y[i] = max_z[i] = 1.0f;
	}
	GPI::AabbBatchView view{ { min_x, 1 }, { min_y, 1 }, { min_z, 1 }, { max_x, 1 }, { max_y, 1 }, { max_z, 1 } };
	GPI::FrustumPlanes planes;
	planes.set_plane(0, 1.0f, 0.0f, 0.0f, 10.0f);
	uint8_t visible[8];
	GPI::classify_aabbs_frustum(view, planes, visible, 8);
	GPI::DispatchStats stats = GPI::get_dispatch_stats();
	if (original == GPI::Backend::SCALAR) {
		CHECK(stats.scalar_calls == 1);
		CHECK(stats.scalar_elements == 8);
		CHECK(stats.simd_calls == 0);
	} else {
		CHECK(stats.simd_calls == 1);
		CHECK(stats.simd_elements == 8);
		CHECK(stats.scalar_calls == 0);
	}
	GPI::set_simd_enabled(false);
	GPI::reset_dispatch_stats();
	GPI::classify_aabbs_frustum(view, planes, visible, 8);
	stats = GPI::get_dispatch_stats();
	CHECK(stats.scalar_calls == 1);
	CHECK(stats.scalar_elements == 8);
	CHECK(stats.simd_calls == 0);
	GPI::set_simd_enabled(true);
	GPI::reset_dispatch_stats();
}
