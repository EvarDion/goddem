/**************************************************************************/
/*  bench_gpi.cpp                                                         */
/**************************************************************************/
/* Project Goddem - GPI bulk-operation benchmark (CPU only).              */
/* Run with: godot --headless --test gpi-bench                            */
/**************************************************************************/

#include "core/goddem/gpi/gpi.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(bench_gpi)

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

/**
 * Reusable benchmark buffers for all GPI batch operations.
 *
 * Purpose: Preallocates maximum-size SoA/AoS inputs and outputs so timing
 * loops measure kernel work rather than allocation.
 * Thread safety: Benchmark-thread only.
 * Performance: Allocates once in init(); not for production use.
 * Limitations: Views are valid until the next init()/resize.
 */
struct Views {
	uint32_t max_count = 0;
	std::vector<float> min_x, min_y, min_z, max_x, max_y, max_z;
	std::vector<float> m00, m01, m02, tx, m10, m11, m12, ty, m20, m21, m22, tz;
	std::vector<float> pos_x, pos_y, pos_z;
	std::vector<float> out_a, out_b, out_c, out_d, out_e, out_f;
	std::vector<float> aos_bounds_in;
	std::vector<float> aos_bounds_out;
	std::vector<float> aos_transforms;
	std::vector<uint8_t> visible;

	/**
	 * Allocates and fills all benchmark buffers up to p_max_count elements.
	 * Purpose: Prepares deterministic data for every benchmark size.
	 * Parameters: p_max_count - largest batch count measured.
	 * Returns: Nothing.
	 * Side effects: Resizes vectors and fills pseudo-random inputs with a
	 * fixed LCG seed.
	 * Thread safety: Benchmark-thread only.
	 * Performance: One-time test setup.
	 * Limitations: Fixed seed means benchmarks are reproducible but not random.
	 */
	void init(uint32_t p_max_count) {
		max_count = p_max_count;
		min_x.resize(max_count);
		min_y.resize(max_count);
		min_z.resize(max_count);
		max_x.resize(max_count);
		max_y.resize(max_count);
		max_z.resize(max_count);
		m00.resize(max_count);
		m01.resize(max_count);
		m02.resize(max_count);
		tx.resize(max_count);
		m10.resize(max_count);
		m11.resize(max_count);
		m12.resize(max_count);
		ty.resize(max_count);
		m20.resize(max_count);
		m21.resize(max_count);
		m22.resize(max_count);
		tz.resize(max_count);
		pos_x.resize(max_count);
		pos_y.resize(max_count);
		pos_z.resize(max_count);
		out_a.resize(max_count);
		out_b.resize(max_count);
		out_c.resize(max_count);
		out_d.resize(max_count);
		out_e.resize(max_count);
		out_f.resize(max_count);
		aos_bounds_in.resize((size_t)max_count * 6);
		aos_bounds_out.resize((size_t)max_count * 6);
		aos_transforms.resize((size_t)max_count * 12);
		visible.resize(max_count);

		uint32_t state = 0x12345678u;
		auto next = [&state]() -> float {
			state = state * 1664525u + 1013904223u;
			return ((float)(state >> 8) / 16777216.0f) * 2.0f - 1.0f;
		};
		for (uint32_t i = 0; i < max_count; i++) {
			const float cx = next() * 40.0f;
			const float cy = next() * 40.0f;
			const float cz = next() * 40.0f;
			const float ex = 0.05f + (next() + 1.0f) * 0.25f;
			const float ey = 0.05f + (next() + 1.0f) * 0.25f;
			const float ez = 0.05f + (next() + 1.0f) * 0.25f;
			min_x[i] = cx - ex;
			min_y[i] = cy - ey;
			min_z[i] = cz - ez;
			max_x[i] = cx + ex;
			max_y[i] = cy + ey;
			max_z[i] = cz + ez;
			m00[i] = 0.5f + next() * 0.5f;
			m01[i] = next() * 0.5f;
			m02[i] = next() * 0.5f;
			m10[i] = next() * 0.5f;
			m11[i] = 0.5f + next() * 0.5f;
			m12[i] = next() * 0.5f;
			m20[i] = next() * 0.5f;
			m21[i] = next() * 0.5f;
			m22[i] = 0.5f + next() * 0.5f;
			tx[i] = cx;
			ty[i] = cy;
			tz[i] = cz;
			pos_x[i] = cx;
			pos_y[i] = cy;
			pos_z[i] = cz;
		}
		for (uint32_t i = 0; i < max_count; i++) {
			float *b = &aos_bounds_in[(size_t)i * 6];
			b[0] = min_x[i];
			b[1] = min_y[i];
			b[2] = min_z[i];
			b[3] = max_x[i];
			b[4] = max_y[i];
			b[5] = max_z[i];
			float *t = &aos_transforms[(size_t)i * 12];
			t[0] = m00[i];
			t[1] = m01[i];
			t[2] = m02[i];
			t[3] = tx[i];
			t[4] = m10[i];
			t[5] = m11[i];
			t[6] = m12[i];
			t[7] = ty[i];
			t[8] = m20[i];
			t[9] = m21[i];
			t[10] = m22[i];
			t[11] = tz[i];
		}
	}

	/**
	 * Returns contiguous point input views.
	 * Purpose: Feeds transform_positions timing loops.
	 * Parameters: None.
	 * Returns: Three stride-1 position views.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: Views expire if the instance is re-initialised.
	 */
	GPI::PositionBatchView pos_in() const {
		return { { pos_x.data(), 1 }, { pos_y.data(), 1 }, { pos_z.data(), 1 } };
	}

	/**
	 * Returns contiguous point output writers.
	 * Purpose: Provides transform_positions output storage.
	 * Parameters: None.
	 * Returns: Three stride-1 position writers.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: Output buffers alias out_a/out_b/out_c.
	 */
	GPI::PositionBatchWriter pos_out() {
		return { { out_a.data(), 1 }, { out_b.data(), 1 }, { out_c.data(), 1 } };
	}

	/**
	 * Returns contiguous SoA affine transform views.
	 * Purpose: Feeds benchmark loops with the contiguous transform layout.
	 * Parameters: None.
	 * Returns: Twelve stride-1 transform views.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: View expires if the instance is re-initialised.
	 */
	GPI::TransformBatchView trans_soa() const {
		return { { m00.data(), 1 }, { m01.data(), 1 }, { m02.data(), 1 }, { tx.data(), 1 }, { m10.data(), 1 }, { m11.data(), 1 }, { m12.data(), 1 }, { ty.data(), 1 }, { m20.data(), 1 }, { m21.data(), 1 }, { m22.data(), 1 }, { tz.data(), 1 } };
	}

	/**
	 * Returns contiguous SoA AABB input views.
	 * Purpose: Feeds SoA transform and frustum benchmark cases.
	 * Parameters: None.
	 * Returns: Six stride-1 AABB views.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: View expires if the instance is re-initialised.
	 */
	GPI::AabbBatchView bounds_soa() const {
		return { { min_x.data(), 1 }, { min_y.data(), 1 }, { min_z.data(), 1 }, { max_x.data(), 1 }, { max_y.data(), 1 }, { max_z.data(), 1 } };
	}

	/**
	 * Returns contiguous SoA AABB output writers.
	 * Purpose: Provides transform_aabbs output storage.
	 * Parameters: None.
	 * Returns: Six stride-1 AABB writers.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: Writers alias out_a..out_f.
	 */
	GPI::AabbBatchWriter bounds_soa_out() {
		return { { out_a.data(), 1 }, { out_b.data(), 1 }, { out_c.data(), 1 }, { out_d.data(), 1 }, { out_e.data(), 1 }, { out_f.data(), 1 } };
	}

	/**
	 * Returns AoS-strided AABB input views.
	 * Purpose: Benchmarks the stride-6 gather path.
	 * Parameters: None.
	 * Returns: Six AABB views with stride 6.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: View expires if the instance is re-initialised.
	 */
	GPI::AabbBatchView bounds_aos() const {
		return { { aos_bounds_in.data() + 0, 6 }, { aos_bounds_in.data() + 1, 6 }, { aos_bounds_in.data() + 2, 6 }, { aos_bounds_in.data() + 3, 6 }, { aos_bounds_in.data() + 4, 6 }, { aos_bounds_in.data() + 5, 6 } };
	}

	/**
	 * Returns AoS-strided affine transform views.
	 * Purpose: Benchmarks the stride-12 gather path.
	 * Parameters: None.
	 * Returns: Twelve transform views with stride 12.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: View expires if the instance is re-initialised.
	 */
	GPI::TransformBatchView trans_aos() const {
		return { { aos_transforms.data() + 0, 12 }, { aos_transforms.data() + 1, 12 }, { aos_transforms.data() + 2, 12 }, { aos_transforms.data() + 3, 12 }, { aos_transforms.data() + 4, 12 }, { aos_transforms.data() + 5, 12 }, { aos_transforms.data() + 6, 12 }, { aos_transforms.data() + 7, 12 }, { aos_transforms.data() + 8, 12 }, { aos_transforms.data() + 9, 12 }, { aos_transforms.data() + 10, 12 }, { aos_transforms.data() + 11, 12 } };
	}

	/**
	 * Returns AoS-strided AABB output writers.
	 * Purpose: Benchmarks the stride-6 scatter output path.
	 * Parameters: None.
	 * Returns: Six AABB writers with stride 6.
	 * Side effects: None.
	 * Thread safety: Benchmark-thread only.
	 * Performance: O(1).
	 * Limitations: Writers alias aos_bounds_out.
	 */
	GPI::AabbBatchWriter bounds_aos_out() {
		return { { aos_bounds_out.data() + 0, 6 }, { aos_bounds_out.data() + 1, 6 }, { aos_bounds_out.data() + 2, 6 }, { aos_bounds_out.data() + 3, 6 }, { aos_bounds_out.data() + 4, 6 }, { aos_bounds_out.data() + 5, 6 } };
	}
};

template <typename F>
/**
 * Measures the median nanoseconds per element of a benchmark callable.
 * Purpose: Warms up then takes five samples and reports the median to reduce
 * noise from scheduler/clock jitter.
 * Parameters: p_fn - callable taking a repetition count; p_count - elements
 * processed per repetition.
 * Returns: Median nanoseconds per element.
 * Side effects: Invokes p_fn repeatedly; benchmark-only.
 * Thread safety: Benchmark-thread only; uses steady_clock.
 * Performance: Scales repetition count to roughly 2M elements per sample.
 * Limitations: No statistical significance testing; intended for A/B runs.
 */
double measure_ns_per_element(F &&p_fn, uint32_t p_count) {
	uint64_t reps = (2000000ull + p_count - 1) / p_count;
	reps = std::clamp<uint64_t>(reps, 1, 1000000);
	for (uint32_t w = 0; w < 2; w++) {
		p_fn(reps);
	}
	double samples[5];
	for (int s = 0; s < 5; s++) {
		const auto start = std::chrono::steady_clock::now();
		p_fn(reps);
		const auto end = std::chrono::steady_clock::now();
		const double ns = std::chrono::duration<double, std::nano>(end - start).count();
		samples[s] = ns / ((double)reps * p_count);
	}
	std::sort(samples, samples + 5);
	return samples[2];
}

/**
 * Builds the symmetric six-plane benchmark frustum.
 * Purpose: Gives classification benchmarks a fixed workload.
 * Parameters: None.
 * Returns: FrustumPlanes with +/-100 bounds on all axes.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Axis-aligned planes only.
 */
static GPI::FrustumPlanes make_bench_frustum() {
	GPI::FrustumPlanes frustum;
	frustum.set_plane(0, 1.0f, 0.0f, 0.0f, 100.0f);
	frustum.set_plane(1, -1.0f, 0.0f, 0.0f, 100.0f);
	frustum.set_plane(2, 0.0f, 1.0f, 0.0f, 100.0f);
	frustum.set_plane(3, 0.0f, -1.0f, 0.0f, 100.0f);
	frustum.set_plane(4, 0.0f, 0.0f, 1.0f, 100.0f);
	frustum.set_plane(5, 0.0f, 0.0f, -1.0f, 100.0f);
	return frustum;
}

/**
 * Runs the GPI benchmark matrix and prints machine-readable result lines.
 * Purpose: Measures every operation/layout/backend/count combination and
 * prints ns_per_elem for benchmark capture.
 * Parameters: None.
 * Returns: Process exit code (0 on success).
 * Side effects: Temporarily overrides the GPI backend and writes stdout;
 * restores AUTO dispatch before returning.
 * Thread safety: Benchmark-thread only.
 * Performance: Intentionally CPU-heavy; run single-threaded under gpu-lock.
 * Limitations: Timing only; no correctness assertions (covered by tests).
 */
int run_gpi_bench() {
	Views views;
	views.init(100000);
	const GPI::FrustumPlanes frustum = make_bench_frustum();
	const uint32_t counts[] = { 1, 4, 16, 64, 256, 1024, 10000, 100000 };

	std::vector<GPI::Backend> backends;
	backends.push_back(GPI::Backend::AUTO);
	backends.push_back(GPI::Backend::SCALAR);
	if (GPI::is_backend_available(GPI::Backend::SSE2)) {
		backends.push_back(GPI::Backend::SSE2);
	}
	if (GPI::is_backend_available(GPI::Backend::AVX2)) {
		backends.push_back(GPI::Backend::AVX2);
	}

	printf("GPI_BENCH active_default=%s features=sse2:%d,avx2:%d,fma:%d\n", GPI::get_backend_name(GPI::get_active_backend()), (int)GPI::get_cpu_features().sse2, (int)GPI::get_cpu_features().avx2, (int)GPI::get_cpu_features().fma);
	printf("GPI_BENCH_HEADER op layout backend count ns_per_elem\n");

	for (GPI::Backend backend : backends) {
		if (!GPI::set_backend_override(backend)) {
			continue;
		}
		const char *backend_name = backend == GPI::Backend::AUTO ? "auto" : GPI::get_backend_name(backend);
		for (uint32_t count : counts) {
			{
				const GPI::PositionBatchView in = views.pos_in();
				const GPI::TransformBatchView trans = views.trans_soa();
				const GPI::PositionBatchWriter out = views.pos_out();
				auto fn = [&](uint64_t reps) {
					for (uint64_t r = 0; r < reps; r++) {
						GPI::transform_positions(in, trans, out, count);
					}
				};
				printf("GPI_BENCH op=transform_positions layout=soa backend=%s count=%u ns_per_elem=%.4f\n", backend_name, count, measure_ns_per_element(fn, count));
			}
			{
				const GPI::AabbBatchView in = views.bounds_soa();
				const GPI::TransformBatchView trans = views.trans_soa();
				const GPI::AabbBatchWriter out = views.bounds_soa_out();
				auto fn = [&](uint64_t reps) {
					for (uint64_t r = 0; r < reps; r++) {
						GPI::transform_aabbs(in, trans, out, count);
					}
				};
				printf("GPI_BENCH op=transform_aabbs layout=soa backend=%s count=%u ns_per_elem=%.4f\n", backend_name, count, measure_ns_per_element(fn, count));
			}
			{
				const GPI::AabbBatchView in = views.bounds_aos();
				const GPI::TransformBatchView trans = views.trans_aos();
				const GPI::AabbBatchWriter out = views.bounds_aos_out();
				auto fn = [&](uint64_t reps) {
					for (uint64_t r = 0; r < reps; r++) {
						GPI::transform_aabbs(in, trans, out, count);
					}
				};
				printf("GPI_BENCH op=transform_aabbs layout=aos backend=%s count=%u ns_per_elem=%.4f\n", backend_name, count, measure_ns_per_element(fn, count));
			}
			{
				const GPI::AabbBatchView in = views.bounds_soa();
				uint8_t *visible = views.visible.data();
				auto fn = [&](uint64_t reps) {
					for (uint64_t r = 0; r < reps; r++) {
						GPI::classify_aabbs_frustum(in, frustum, visible, count);
					}
				};
				printf("GPI_BENCH op=classify_frustum layout=soa backend=%s count=%u ns_per_elem=%.4f\n", backend_name, count, measure_ns_per_element(fn, count));
			}
			{
				const GPI::AabbBatchView in = views.bounds_aos();
				uint8_t *visible = views.visible.data();
				auto fn = [&](uint64_t reps) {
					for (uint64_t r = 0; r < reps; r++) {
						GPI::classify_aabbs_frustum(in, frustum, visible, count);
					}
				};
				printf("GPI_BENCH op=classify_frustum layout=aos backend=%s count=%u ns_per_elem=%.4f\n", backend_name, count, measure_ns_per_element(fn, count));
			}
		}
	}
	GPI::set_backend_override(GPI::Backend::AUTO);
	return 0;
}

} // namespace

REGISTER_TEST_COMMAND("gpi-bench", run_gpi_bench);
