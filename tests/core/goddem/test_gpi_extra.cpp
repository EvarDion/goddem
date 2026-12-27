/**************************************************************************/
/*  test_gpi_extra.cpp                                                    */
/**************************************************************************/
/* Project Goddem - additional GPI kernel and API coverage tests.          */
/**************************************************************************/

#include "core/goddem/gpi/gpi.h"
#include "core/string/ustring.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_gpi_extra)

#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>


namespace {

using namespace GPI;

/**
 * Returns all backends available on this build and CPU.
 * Purpose: Shared iteration set for kernel equivalence tests.
 * Parameters: None.
 * Returns: Scalar plus each compiled/CPU-supported backend.
 * Side effects: Queries backend availability.
 * Thread safety: Safe from any thread.
 * Performance: Not a hot path; test-only.
 * Limitations: Never includes AUTO/COUNT.
 */
std::vector<Backend> available_backends() {
	std::vector<Backend> backends;
	backends.push_back(Backend::SCALAR);
	if (is_backend_available(Backend::SSE2)) {
		backends.push_back(Backend::SSE2);
	}
	if (is_backend_available(Backend::AVX2)) {
		backends.push_back(Backend::AVX2);
	}
	if (is_backend_available(Backend::NEON)) {
		backends.push_back(Backend::NEON);
	}
	if (is_backend_available(Backend::WASM_SIMD128)) {
		backends.push_back(Backend::WASM_SIMD128);
	}
	return backends;
}

/**
 * Compares float arrays bit-for-bit, treating NaN payloads as equivalent.
 * Purpose: Verifies SIMD kernels match the scalar reference without allowing
 * sign-of-zero or NaN differences to hide behind approximate comparisons.
 * Parameters: p_a - first array; p_b - second array; p_count - elements.
 * Returns: true when every element matches bit-for-bit (or is NaN vs NaN).
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(p_count); test-only.
 * Limitations: NaN payload differences are intentionally ignored.
 */
bool arrays_bit_equal(const std::vector<float> &p_a, const std::vector<float> &p_b, uint32_t p_count) {
	for (uint32_t i = 0; i < p_count; i++) {
		if (std::isnan(p_a[i]) && std::isnan(p_b[i])) {
			continue;
		}
		uint32_t a = 0;
		uint32_t b = 0;
		std::memcpy(&a, &p_a[i], sizeof(a));
		std::memcpy(&b, &p_b[i], sizeof(b));
		if (a != b) {
			return false;
		}
	}
	return true;
}

/**
 * Randomised affine batch storage for GPI equivalence tests.
 * Purpose: Generates independent transforms for composition/transform inputs.
 * Parameters: N/A (helper struct).
 * Returns: N/A.
 * Side effects: Allocates vectors on resize().
 * Thread safety: Test thread only.
 * Performance: Test-only.
 * Limitations: Uses one deterministic seed per instance.
 */
struct AffineBatch {
	uint32_t count = 0;
	std::vector<float> m00, m01, m02, tx;
	std::vector<float> m10, m11, m12, ty;
	std::vector<float> m20, m21, m22, tz;
	std::vector<float> out_m00, out_m01, out_m02, out_tx;
	std::vector<float> out_m10, out_m11, out_m12, out_ty;
	std::vector<float> out_m20, out_m21, out_m22, out_tz;
	std::vector<float> pos_x, pos_y, pos_z;
	std::vector<float> out_pos_x, out_pos_y, out_pos_z;

	void resize(uint32_t p_count) {
		count = p_count;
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
		out_m00.resize(count);
		out_m01.resize(count);
		out_m02.resize(count);
		out_tx.resize(count);
		out_m10.resize(count);
		out_m11.resize(count);
		out_m12.resize(count);
		out_ty.resize(count);
		out_m20.resize(count);
		out_m21.resize(count);
		out_m22.resize(count);
		out_tz.resize(count);
		pos_x.resize(count);
		pos_y.resize(count);
		pos_z.resize(count);
		out_pos_x.resize(count);
		out_pos_y.resize(count);
		out_pos_z.resize(count);
	}

	void fill(uint32_t p_seed) {
		std::mt19937 rng(p_seed);
		std::uniform_real_distribution<float> matrix(-2.0f, 2.0f);
		std::uniform_real_distribution<float> coord(-20.0f, 20.0f);
		for (uint32_t i = 0; i < count; i++) {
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

	TransformBatchView transforms() const {
		return { { m00.data(), 1 }, { m01.data(), 1 }, { m02.data(), 1 }, { tx.data(), 1 },
			{ m10.data(), 1 }, { m11.data(), 1 }, { m12.data(), 1 }, { ty.data(), 1 },
			{ m20.data(), 1 }, { m21.data(), 1 }, { m22.data(), 1 }, { tz.data(), 1 } };
	}

	TransformBatchWriter transforms_out() {
		return { { out_m00.data(), 1 }, { out_m01.data(), 1 }, { out_m02.data(), 1 }, { out_tx.data(), 1 },
			{ out_m10.data(), 1 }, { out_m11.data(), 1 }, { out_m12.data(), 1 }, { out_ty.data(), 1 },
			{ out_m20.data(), 1 }, { out_m21.data(), 1 }, { out_m22.data(), 1 }, { out_tz.data(), 1 } };
	}
};

} // namespace

TEST_CASE("[GPI] compose_affines matches scalar bit-for-bit for all backends") {
	const uint32_t counts[] = { 0, 1, 3, 4, 7, 8, 9, 15, 16, 17, 33 };
	for (uint32_t count : counts) {
		AffineBatch left;
		left.resize(count);
		left.fill(1100 + count);
		AffineBatch right;
		right.resize(count);
		right.fill(2200 + count);

		REQUIRE(set_backend_override(Backend::SCALAR));
		compose_affines(left.transforms(), right.transforms(), left.transforms_out(), count);

		for (Backend backend : available_backends()) {
			AffineBatch actual;
			actual.resize(count);
			actual.fill(1100 + count);
			REQUIRE(set_backend_override(backend));
			compose_affines(actual.transforms(), right.transforms(), actual.transforms_out(), count);
			CHECK(arrays_bit_equal(left.out_m00, actual.out_m00, count));
			CHECK(arrays_bit_equal(left.out_m01, actual.out_m01, count));
			CHECK(arrays_bit_equal(left.out_m02, actual.out_m02, count));
			CHECK(arrays_bit_equal(left.out_tx, actual.out_tx, count));
			CHECK(arrays_bit_equal(left.out_m10, actual.out_m10, count));
			CHECK(arrays_bit_equal(left.out_m11, actual.out_m11, count));
			CHECK(arrays_bit_equal(left.out_m12, actual.out_m12, count));
			CHECK(arrays_bit_equal(left.out_ty, actual.out_ty, count));
			CHECK(arrays_bit_equal(left.out_m20, actual.out_m20, count));
			CHECK(arrays_bit_equal(left.out_m21, actual.out_m21, count));
			CHECK(arrays_bit_equal(left.out_m22, actual.out_m22, count));
			CHECK(arrays_bit_equal(left.out_tz, actual.out_tz, count));
		}
		REQUIRE(set_backend_override(Backend::AUTO));
	}
}

TEST_CASE("[GPI] transform_positions matches scalar for strided AoS views") {
	const uint32_t count = 17;
	AffineBatch source;
	source.resize(count);
	source.fill(3300);

	std::vector<float> positions(count * 3);
	std::vector<float> transforms(count * 12);
	for (uint32_t i = 0; i < count; i++) {
		positions[i * 3 + 0] = source.pos_x[i];
		positions[i * 3 + 1] = source.pos_y[i];
		positions[i * 3 + 2] = source.pos_z[i];
		transforms[i * 12 + 0] = source.m00[i];
		transforms[i * 12 + 1] = source.m01[i];
		transforms[i * 12 + 2] = source.m02[i];
		transforms[i * 12 + 3] = source.tx[i];
		transforms[i * 12 + 4] = source.m10[i];
		transforms[i * 12 + 5] = source.m11[i];
		transforms[i * 12 + 6] = source.m12[i];
		transforms[i * 12 + 7] = source.ty[i];
		transforms[i * 12 + 8] = source.m20[i];
		transforms[i * 12 + 9] = source.m21[i];
		transforms[i * 12 + 10] = source.m22[i];
		transforms[i * 12 + 11] = source.tz[i];
	}

	const PositionBatchView in_view { { positions.data() + 0, 3 }, { positions.data() + 1, 3 }, { positions.data() + 2, 3 } };
	const TransformBatchView transform_view {
		{ transforms.data() + 0, 12 }, { transforms.data() + 1, 12 }, { transforms.data() + 2, 12 }, { transforms.data() + 3, 12 },
		{ transforms.data() + 4, 12 }, { transforms.data() + 5, 12 }, { transforms.data() + 6, 12 }, { transforms.data() + 7, 12 },
		{ transforms.data() + 8, 12 }, { transforms.data() + 9, 12 }, { transforms.data() + 10, 12 }, { transforms.data() + 11, 12 },
	};

	std::vector<float> reference(count * 3, 0.0f);
	PositionBatchWriter reference_out { { reference.data() + 0, 3 }, { reference.data() + 1, 3 }, { reference.data() + 2, 3 } };
	REQUIRE(set_backend_override(Backend::SCALAR));
	transform_positions(in_view, transform_view, reference_out, count);

	for (Backend backend : available_backends()) {
		std::vector<float> actual(count * 3, 0.0f);
		PositionBatchWriter actual_out { { actual.data() + 0, 3 }, { actual.data() + 1, 3 }, { actual.data() + 2, 3 } };
		REQUIRE(set_backend_override(backend));
		transform_positions(in_view, transform_view, actual_out, count);
		CHECK(arrays_bit_equal(reference, actual, count * 3));
	}
	REQUIRE(set_backend_override(Backend::AUTO));
}

TEST_CASE("[GPI] classify_aabbs_frustum treats an empty frustum as all-visible") {
	const uint32_t count = 9;
	std::vector<float> min_x(count, 0.0f), min_y(count, 0.0f), min_z(count, 0.0f);
	std::vector<float> max_x(count, 1.0f), max_y(count, 1.0f), max_z(count, 1.0f);
	AabbBatchView view { { min_x.data(), 1 }, { min_y.data(), 1 }, { min_z.data(), 1 },
		{ max_x.data(), 1 }, { max_y.data(), 1 }, { max_z.data(), 1 } };
	FrustumPlanes frustum;
	frustum.clear();
	REQUIRE(frustum.plane_count == 0);
	std::vector<uint8_t> visible(count, 0);

	reset_dispatch_stats();
	classify_aabbs_frustum(view, frustum, visible.data(), count);
	for (uint8_t flag : visible) {
		CHECK(flag == 1);
	}
	const DispatchStats stats = get_dispatch_stats();
	CHECK(stats.scalar_calls == 1);
	CHECK(stats.scalar_elements == count);
	CHECK(stats.simd_calls == 0);
	reset_dispatch_stats();
}

TEST_CASE("[GPI] FrustumPlanes bounds and backend names are stable") {
	FrustumPlanes frustum;
	frustum.clear();
	frustum.set_plane(6, 1.0f, 0.0f, 0.0f, 1.0f);
	CHECK(frustum.plane_count == 0);
	frustum.set_plane(2, 1.0f, 0.0f, 0.0f, 1.0f);
	CHECK(frustum.plane_count == 3);
	CHECK(frustum.choose_max[2][0] == 0);
	CHECK(frustum.choose_max[2][1] == 1);
	frustum.clear();
	CHECK(frustum.plane_count == 0);

	CHECK(String(get_backend_name(Backend::AUTO)) == "auto");
	CHECK(String(get_backend_name(Backend::SCALAR)) == "scalar");
	CHECK(String(get_backend_name(Backend::SSE2)) == "sse2");
	CHECK(String(get_backend_name(Backend::AVX2)) == "avx2");
	CHECK(String(get_backend_name(Backend::NEON)) == "neon");
	CHECK(String(get_backend_name(Backend::WASM_SIMD128)) == "wasm_simd128");
	CHECK(String(get_backend_name((Backend)999)) == "unknown");
	CHECK(get_cpu_features().scalar);
}
