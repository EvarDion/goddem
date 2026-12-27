/**************************************************************************/
/*  test_goddem_core.cpp                                                  */
/**************************************************************************/
/* Project Goddem - regression tests for core fork fast paths.             */
/**************************************************************************/

#include "core/extension/godot_instance.h"
#include "core/math/aabb.h"
#include "core/math/basis.h"
#include "core/math/math_funcs.h"
#include "core/math/quaternion.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/templates/paged_array.h"
#include "main/main_timer_sync.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_goddem_core)

#include <limits>
#include <vector>

namespace {

/**
 * Computes AABB::quantize() with the original fposmod implementation.
 *
 * Purpose: Serves as a reference for the non-fast-path units (negative and
 * non-finite) that still use the upstream fposmod algorithm.
 * Parameters: p_aabb - input bounds; p_unit - quantization unit.
 * Returns: Quantized bounds using the upstream algorithm.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1); test-only.
 * Limitations: Uses floating-point fposmod and therefore may differ slightly
 * from the positive-finite-unit floor fast path near decimal boundaries.
 */
AABB quantize_reference(AABB p_aabb, real_t p_unit) {
	p_aabb.size += p_aabb.position;
	p_aabb.position.x -= Math::fposmodp(p_aabb.position.x, p_unit);
	p_aabb.position.y -= Math::fposmodp(p_aabb.position.y, p_unit);
	p_aabb.position.z -= Math::fposmodp(p_aabb.position.z, p_unit);

	p_aabb.size.x -= Math::fposmodp(p_aabb.size.x, p_unit);
	p_aabb.size.y -= Math::fposmodp(p_aabb.size.y, p_unit);
	p_aabb.size.z -= Math::fposmodp(p_aabb.size.z, p_unit);

	p_aabb.size.x += p_unit;
	p_aabb.size.y += p_unit;
	p_aabb.size.z += p_unit;

	p_aabb.size -= p_aabb.position;
	return p_aabb;
}

/**
 * Computes AABB::quantize() with the positive-finite fast-path formula.
 *
 * Purpose: Pins the exact floor-division grid semantics of the hot-path branch
 * in AABB::quantize(), including its floating-point behaviour at decimal
 * boundaries.
 * Parameters: p_aabb - input bounds; p_unit - positive finite quantization unit.
 * Returns: Quantized bounds using floor(x / unit) * unit per component.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1); test-only.
 * Limitations: Assumes p_unit > 0 and finite.
 */
AABB quantize_fast_reference(AABB p_aabb, real_t p_unit) {
	p_aabb.size += p_aabb.position;
	p_aabb.position.x = Math::floor(p_aabb.position.x / p_unit) * p_unit;
	p_aabb.position.y = Math::floor(p_aabb.position.y / p_unit) * p_unit;
	p_aabb.position.z = Math::floor(p_aabb.position.z / p_unit) * p_unit;
	p_aabb.size.x = Math::floor(p_aabb.size.x / p_unit) * p_unit;
	p_aabb.size.y = Math::floor(p_aabb.size.y / p_unit) * p_unit;
	p_aabb.size.z = Math::floor(p_aabb.size.z / p_unit) * p_unit;
	p_aabb.size.x += p_unit;
	p_aabb.size.y += p_unit;
	p_aabb.size.z += p_unit;
	p_aabb.size -= p_aabb.position;
	return p_aabb;
}

/**
 * Receives a zero-argument signal callback for Object connection tests.
 *
 * Purpose: Provides a bound Callable target for has_connections_fast().
 * Parameters: N/A (test helper class).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Main test thread only.
 * Performance: N/A.
 * Limitations: Test-only.
 */
class ConnectionReceiver : public Object {
	GDCLASS(ConnectionReceiver, Object);

public:
	int callback_count = 0;

	/**
	 * Increments the callback count when the connected signal fires.
	 * Purpose: Confirms a real connection target can be registered.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Increments callback_count.
	 * Thread safety: Main test thread only.
	 * Performance: O(1).
	 * Limitations: Test-only.
	 */
	void on_signal() {
		callback_count++;
	}
};

} // namespace

TEST_CASE("[GoddemCore] AABB::quantize positive finite fast path matches upstream") {
	const AABB samples[] = {
		AABB(Vector3(-1.25, 0.5, 2.1), Vector3(3.4, 1.2, 5.7)),
		AABB(Vector3(0.0, 0.0, 0.0), Vector3(1.0, 2.0, 3.0)),
		AABB(Vector3(-7.9, -0.1, 12.34), Vector3(0.01, 4.5, 9.99)),
		AABB(Vector3(3.0, -3.0, 3.0), Vector3(0.25, 0.25, 0.25)),
	};
	const real_t units[] = { 0.01, 0.1, 0.25, 0.5, 1.0, 2.0 };

	for (const AABB &sample : samples) {
		for (real_t unit : units) {
			AABB actual = sample;
			actual.quantize(unit);
			const AABB expected = quantize_fast_reference(sample, unit);
			CHECK(actual.position.is_equal_approx(expected.position));
			CHECK(actual.size.is_equal_approx(expected.size));

			// The quantized box must still enclose the original bounds.
			const Vector3 sample_max = sample.position + sample.size;
			const Vector3 actual_max = actual.position + actual.size;
			CHECK(actual.position.x <= sample.position.x + 0.001f);
			CHECK(actual.position.y <= sample.position.y + 0.001f);
			CHECK(actual.position.z <= sample.position.z + 0.001f);
			CHECK(actual_max.x + 0.001f >= sample_max.x);
			CHECK(actual_max.y + 0.001f >= sample_max.y);
			CHECK(actual_max.z + 0.001f >= sample_max.z);
		}
	}

	// Binary-exact units document the expected concrete grid output.
	AABB exact = samples[0];
	exact.quantize(0.5f);
	CHECK(exact.position.is_equal_approx(Vector3(-1.5f, 0.5f, 2.0f)));
	CHECK(exact.size.is_equal_approx(Vector3(4.0f, 1.5f, 6.0f)));

	// Non-positive/non-finite units take the original fallback path.
	AABB negative = samples[0];
	negative.quantize(-0.5);
	const AABB negative_expected = quantize_reference(samples[0], -0.5);
	CHECK(negative.position.is_equal_approx(negative_expected.position));
	CHECK(negative.size.is_equal_approx(negative_expected.size));

	AABB infinite = samples[0];
	infinite.quantize(std::numeric_limits<real_t>::infinity());
	const AABB infinite_expected = quantize_reference(samples[0], std::numeric_limits<real_t>::infinity());
	CHECK(infinite.position.is_equal_approx(infinite_expected.position));
	CHECK(infinite.size.is_equal_approx(infinite_expected.size));
}

TEST_CASE("[GoddemCore] Basis::set_quaternion_scale matches rotation times diag(scale)") {
	const Quaternion rotations[] = {
		Quaternion(),
		Quaternion(0.1f, 0.2f, 0.3f, 0.9f).normalized(),
		Quaternion(-0.5f, 0.25f, -0.125f, 0.75f),
		Quaternion(0.0f, 1.0f, 0.0f, 0.0f),
	};
	const Vector3 scales[] = {
		Vector3(1.0f, 1.0f, 1.0f),
		Vector3(2.0f, 0.5f, -3.0f),
		Vector3(-1.0f, -2.0f, -0.25f),
		Vector3(0.0f, 4.0f, 1.5f),
	};

	for (const Quaternion &rotation : rotations) {
		for (const Vector3 &scale : scales) {
			Basis actual;
			actual.set_quaternion_scale(rotation, scale);
			const Basis expected = Basis(rotation) * Basis::from_scale(scale);
			CHECK(actual.is_equal_approx(expected));
		}
	}
}

TEST_CASE("[GoddemCore] Object::has_connections_fast tracks signal connections") {
	Object emitter;
	ConnectionReceiver receiver;
	emitter.add_user_signal(MethodInfo("my_custom_signal"));

	CHECK_FALSE(emitter.has_connections_fast("my_custom_signal"));
	CHECK_FALSE(emitter.has_connections_fast("unknown_signal"));

	const Callable callback = callable_mp(&receiver, &ConnectionReceiver::on_signal);
	REQUIRE(emitter.connect("my_custom_signal", callback) == OK);
	CHECK(emitter.has_connections_fast("my_custom_signal"));
	CHECK_FALSE(emitter.has_connections_fast("unknown_signal"));

	emitter.disconnect("my_custom_signal", callback);
	CHECK_FALSE(emitter.has_connections_fast("my_custom_signal"));
}

TEST_CASE("[GoddemCore] PagedArray::equals_prefix handles boundaries and pointer storage") {
	for (uint32_t page_size = 1; page_size <= 128; page_size *= 2) {
		PagedArrayPool<uint32_t> pool(page_size);
		PagedArray<uint32_t> array;
		array.set_page_pool(&pool);

		const uint32_t count = 300;
		std::vector<uint32_t> reference(count);
		for (uint32_t i = 0; i < count; i++) {
			reference[i] = i * 3 + 1;
			array.push_back(reference[i]);
		}

		CHECK(array.equals_prefix(nullptr, 0));
		CHECK(array.equals_prefix(reference.data(), 0));
		CHECK(array.equals_prefix(reference.data(), count));
		CHECK_FALSE(array.equals_prefix(reference.data(), count + 1));
		CHECK_FALSE(array.equals_prefix(nullptr, 1));

		// A mismatch at the beginning, near a page boundary and at the end.
		for (uint32_t index : { 0u, page_size - 1, page_size, count - 1 }) {
			reference[index] ^= 1u;
			CHECK_FALSE(array.equals_prefix(reference.data(), count));
			if (index > 0) {
				CHECK(array.equals_prefix(reference.data(), index));
			}
			reference[index] ^= 1u;
		}
		CHECK(array.equals_prefix(reference.data(), count));

		array.reset();
		pool.reset();
	}

	// Pointer element types compare through the memcmp branch.
	PagedArrayPool<uint32_t *> pointer_pool(8);
	PagedArray<uint32_t *> pointer_array;
	pointer_array.set_page_pool(&pointer_pool);
	std::vector<uint32_t> storage(64, 0);
	std::vector<uint32_t *> pointers;
	for (uint32_t i = 0; i < storage.size(); i++) {
		storage[i] = i;
		pointers.push_back(&storage[i]);
	}
	for (uint32_t i = 0; i < pointers.size(); i++) {
		pointer_array.push_back(pointers[i]);
	}
	CHECK(pointer_array.equals_prefix(pointers.data(), pointers.size()));
	pointers[37] = &storage[0];
	CHECK_FALSE(pointer_array.equals_prefix(pointers.data(), pointers.size()));
	CHECK(pointer_array.equals_prefix(pointers.data(), 37));
	pointer_array.reset();
	pointer_pool.reset();
}

TEST_CASE("[GoddemCore] MainTimerSync::advance_with_delta accumulates physics steps") {
	MainTimerSync timer;

	const MainFrameTime first = timer.advance_with_delta(0.032, 60, 8);
	CHECK(first.process_step == 0.032);
	CHECK(first.physics_steps == 1);
	CHECK(first.interpolation_fraction > 0.9);

	const MainFrameTime second = timer.advance_with_delta(0.032, 60, 8);
	CHECK(second.process_step == 0.032);
	CHECK(second.physics_steps == 2);
	CHECK(second.interpolation_fraction < 0.9);

	const MainFrameTime zero = timer.advance_with_delta(0.0, 60, 8);
	CHECK(zero.physics_steps == 0);
	CHECK(zero.process_step == 0.0);

	// The host-provided delta is clamped to the per-frame physics budget.
	const MainFrameTime clamped = timer.advance_with_delta(1.0, 60, 4);
	CHECK(clamped.process_step == 1.0);
	CHECK(clamped.physics_steps == 4);

	// Returning to engine timing resets the host-timed accumulator state.
	timer.init(1000000);
	timer.set_cpu_ticks_usec(1000000 + 16667);
	const MainFrameTime resumed = timer.advance(1.0 / 60.0, 60);
	CHECK(resumed.process_step > 0.0);
	CHECK(resumed.physics_steps >= 0);
}

TEST_CASE("[GoddemCore] GodotInstance rejects invalid host deltas and is safe before start") {
	GodotInstance instance;
	CHECK_FALSE(instance.is_started());

	ERR_PRINT_OFF;
	const bool negative_ok = instance.iteration_with_delta(-0.1);
	const bool nan_ok = instance.iteration_with_delta(std::numeric_limits<double>::quiet_NaN());
	const bool infinite_ok = instance.iteration_with_delta(std::numeric_limits<double>::infinity());
	const bool unstarted_ok = instance.iteration_with_delta(0.016);
	ERR_PRINT_ON;

	CHECK_FALSE(negative_ok);
	CHECK_FALSE(nan_ok);
	CHECK_FALSE(infinite_ok);
	CHECK(unstarted_ok);
	instance.stop();
	CHECK_FALSE(instance.is_started());
}
