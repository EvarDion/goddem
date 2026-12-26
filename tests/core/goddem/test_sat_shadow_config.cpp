/**************************************************************************/
/*  test_sat_shadow_config.cpp                                            */
/**************************************************************************/
/* Project Goddem - SAT shadow LOD configuration tests.                    */
/**************************************************************************/

#include "core/goddem/sat/sat_shadow_config.h"
#include "tests/test_macros.h"

#include <initializer_list>
#include <limits>

TEST_FORCE_LINK(test_sat_shadow_config)

namespace {

/**
 * Builds a distance array from an initializer list for test fixtures.
 *
 * Purpose: Keeps tests readable without repeating push_back boilerplate.
 * Parameters: p_values - initializer list of boundary distances.
 * Returns: PackedFloat32Array containing the values in order.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Allocates small array; test-only.
 * Limitations: None.
 */
PackedFloat32Array make_distances(std::initializer_list<float> p_values) {
	PackedFloat32Array result;
	for (float value : p_values) {
		result.push_back(value);
	}
	return result;
}

/**
 * Builds an atlas mapping array from an initializer list for test fixtures.
 *
 * Purpose: Keeps mapping fixtures readable.
 * Parameters: p_values - initializer list of -1 (native) or atlas indices.
 * Returns: PackedInt32Array containing the values in order.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Allocates small array; test-only.
 * Limitations: None.
 */
PackedInt32Array make_map(std::initializer_list<int32_t> p_values) {
	PackedInt32Array result;
	for (int32_t value : p_values) {
		result.push_back(value);
	}
	return result;
}

/**
 * Builds a tint array from an initializer list for test fixtures.
 *
 * Purpose: Keeps debug tint fixtures readable.
 * Parameters: p_values - initializer list of colours.
 * Returns: PackedColorArray containing the values in order.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Allocates small array; test-only.
 * Limitations: None.
 */
PackedColorArray make_tints(std::initializer_list<Color> p_values) {
	PackedColorArray result;
	for (const Color &value : p_values) {
		result.push_back(value);
	}
	return result;
}

/**
 * Restores the built-in shadow LOD configuration after a test case.
 *
 * Purpose: Keeps process-wide config deterministic across test cases.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Resets configuration and tint-enabled state to defaults.
 * Thread safety: Main test thread only.
 * Performance: O(level_count).
 * Limitations: Test-only helper.
 */
void restore_defaults() {
	const SAT::ShadowLodConfig defaults = SAT::make_default_config();
	SAT::set_config(defaults.lod_distances, defaults.lod_atlas_map, defaults.lod_tints, defaults.hysteresis);
	SAT::set_tint_enabled(defaults.tint_enabled);
	SAT::set_opacity(defaults.opacity);
}

} // namespace

TEST_CASE("[SAT] Shadow LOD defaults expose intuitive mapping and tint palette") {
	restore_defaults();
	REQUIRE(SAT::get_lod_count() == 4);
	CHECK(SAT::get_lod_distances() == make_distances({ 6.0f, 18.0f, 45.0f }));
	CHECK(SAT::get_lod_atlas_map() == make_map({ -1, -1, 0, 1 }));
	CHECK(SAT::get_lod_atlas_index(0) == -1);
	CHECK(SAT::get_lod_atlas_index(1) == -1);
	CHECK(SAT::get_lod_atlas_index(2) == 0);
	CHECK(SAT::get_lod_atlas_index(3) == 1);
	// Debug palette: Black=0, Red=1, Green=2, Blue=3, Yellow=4, Magenta=5, Cyan=6, Orange=7.
	CHECK(not SAT::is_tint_enabled());
	CHECK(SAT::get_opacity() == 0.9f);
	CHECK_FALSE(SAT::set_opacity(1.5f));
	CHECK_FALSE(SAT::set_opacity(-0.1f));
	CHECK(SAT::set_opacity(0.75f));
	CHECK(SAT::get_opacity() == 0.75f);
	CHECK(SAT::set_opacity(0.9f));
	CHECK(SAT::get_lod_shadow_color(2) == Color(0.0f, 0.0f, 0.0f, 1.0f));
	CHECK(SAT::get_lod_tint(0).is_equal_approx(Color(0.0f, 0.0f, 0.0f)));
	CHECK(SAT::get_lod_tint(1).is_equal_approx(Color(1.0f, 0.0f, 0.0f)));
	CHECK(SAT::get_lod_tint(2).is_equal_approx(Color(0.0f, 1.0f, 0.0f)));
	CHECK(SAT::get_lod_tint(3).is_equal_approx(Color(0.0f, 0.0f, 1.0f)));
	CHECK(SAT::get_lod_tint(4).is_equal_approx(Color(1.0f, 1.0f, 0.0f)));
	restore_defaults();
}

TEST_CASE("[SAT] resolve_lod selects distance bands and applies boundary hysteresis") {
	restore_defaults();
	CHECK(SAT::resolve_lod(0.0f, -1) == 0);
	CHECK(SAT::resolve_lod(6.0f, -1) == 1);
	CHECK(SAT::resolve_lod(18.0f, -1) == 2);
	CHECK(SAT::resolve_lod(45.0f, -1) == 3);
	CHECK(SAT::resolve_lod(100.0f, 1) == 3);
	// Boundary 6.0 with 15% hysteresis: 5.1 / 6.9.
	CHECK(SAT::resolve_lod(6.5f, 0) == 0);
	CHECK(SAT::resolve_lod(6.95f, 0) == 1);
	CHECK(SAT::resolve_lod(5.5f, 1) == 1);
	CHECK(SAT::resolve_lod(5.0f, 1) == 0);
	CHECK(SAT::resolve_lod(-3.0f, -1) == 0);
	restore_defaults();
}

TEST_CASE("[SAT] resolve_lod_batch matches scalar resolution and handles partial inputs") {
	restore_defaults();
	PackedFloat32Array distances;
	for (float d : { -2.0f, 0.0f, 5.0f, 5.1f, 6.0f, 6.5f, 6.9f, 6.95f, 18.0f, 23.0f, 45.0f, 100.0f }) {
		distances.push_back(d);
	}
	distances.push_back(std::numeric_limits<float>::quiet_NaN());
	distances.push_back(std::numeric_limits<float>::infinity());
	PackedInt32Array previous = make_map({ -1, 0, 0, 1, 1, 0, 2, 1, 2, 2, 3, 99, -5, 0 });
	PackedInt32Array batch = SAT::resolve_lod_batch(distances, previous);
	REQUIRE(batch.size() == distances.size());
	for (int i = 0; i < distances.size(); i++) {
		CHECK(batch[i] == SAT::resolve_lod(distances[i], previous[i]));
	}

	// Empty previous array disables hysteresis for every element.
	PackedInt32Array raw = SAT::resolve_lod_batch(distances, PackedInt32Array());
	REQUIRE(raw.size() == distances.size());
	for (int i = 0; i < distances.size(); i++) {
		CHECK(raw[i] == SAT::resolve_lod(distances[i], -1));
	}

	// Shorter previous array disables hysteresis only for the missing tail.
	PackedInt32Array short_previous = make_map({ 0, 1 });
	PackedInt32Array mixed = SAT::resolve_lod_batch(distances, short_previous);
	REQUIRE(mixed.size() == distances.size());
	for (int i = 0; i < distances.size(); i++) {
		const int expected_previous = i < short_previous.size() ? short_previous[i] : -1;
		CHECK(mixed[i] == SAT::resolve_lod(distances[i], expected_previous));
	}

	CHECK(SAT::resolve_lod_batch(PackedFloat32Array(), PackedInt32Array()).is_empty());
	restore_defaults();
}

TEST_CASE("[SAT] set_config validates input and supports native/atlas mapping changes") {
	restore_defaults();
	REQUIRE(SAT::set_config(make_distances({ 10.0f, 30.0f }), make_map({ -1, 0, 1 }), make_tints({ Color(1, 0, 0), Color(0, 1, 0), Color(0, 0, 1) }), 0.2f));
	CHECK(SAT::get_lod_count() == 3);
	CHECK(SAT::get_lod_atlas_index(0) == -1);
	CHECK(SAT::get_lod_atlas_index(1) == 0);
	CHECK(SAT::get_lod_atlas_index(2) == 1);
	CHECK(SAT::resolve_lod(35.0f, -1) == 2);
	SAT::set_tint_enabled(true);
	CHECK(SAT::get_lod_shadow_color(1) == Color(0, 1, 0));
	CHECK(SAT::get_lod_shadow_color(2) == Color(0, 0, 1));

	// Invalid inputs must leave the previously valid config untouched.
	CHECK_FALSE(SAT::set_config(make_distances({ 10.0f }), make_map({ -1, 0, 1 }), PackedColorArray(), 0.2f));
	CHECK_FALSE(SAT::set_config(make_distances({ 30.0f, 10.0f }), make_map({ -1, 0, 1 }), PackedColorArray(), 0.2f));
	CHECK_FALSE(SAT::set_config(make_distances({ 10.0f, 30.0f }), make_map({ -1, -2, 0 }), PackedColorArray(), 0.2f));
	CHECK_FALSE(SAT::set_config(make_distances({ 10.0f, 30.0f }), make_map({ -1, 0, 1 }), PackedColorArray(), 0.6f));
	CHECK_FALSE(SAT::set_config(PackedFloat32Array(), PackedInt32Array(), PackedColorArray(), 0.2f));
	CHECK(SAT::get_lod_count() == 3);
	CHECK(SAT::resolve_lod(35.0f, -1) == 2);

	// Individual setters work on the current level count and normalize tints.
	CHECK(SAT::set_lod_distances(make_distances({ 12.0f, 35.0f })));
	CHECK(SAT::get_lod_distances() == make_distances({ 12.0f, 35.0f }));
	CHECK_FALSE(SAT::set_lod_distances(make_distances({ 12.0f })));
	CHECK(SAT::set_lod_atlas_map(make_map({ 0, 0, 1 })));
	CHECK(SAT::get_lod_atlas_index(0) == 0);
	CHECK_FALSE(SAT::set_lod_atlas_map(make_map({ 0, 1 })));
	CHECK(SAT::set_lod_tints(make_tints({ Color(0.5f, 0.5f, 0.5f) })));
	const PackedColorArray normalized = SAT::get_lod_tints();
	CHECK(normalized.size() == 3);
	CHECK(normalized[0] == Color(0.5f, 0.5f, 0.5f));
	CHECK(normalized[1].is_equal_approx(SAT::get_default_tint(1)));
	CHECK(SAT::set_hysteresis(0.25f));
	CHECK_FALSE(SAT::set_hysteresis(0.6f));
	CHECK_FALSE(SAT::set_hysteresis(-0.1f));
	restore_defaults();
}

TEST_CASE("[SAT] CLI parsers accept distances, maps and hex tints") {
	PackedFloat32Array distances;
	CHECK(SAT::parse_lod_distances("6, 18,45", distances));
	CHECK(distances == make_distances({ 6.0f, 18.0f, 45.0f }));
	CHECK_FALSE(SAT::parse_lod_distances("6,abc", distances));
	CHECK_FALSE(SAT::parse_lod_distances("6,0", distances));
	CHECK(distances == make_distances({ 6.0f, 18.0f, 45.0f }));

	PackedInt32Array atlas_map;
	CHECK(SAT::parse_lod_atlas_map("native,-1,0,1", atlas_map));
	CHECK(atlas_map == make_map({ -1, -1, 0, 1 }));
	CHECK_FALSE(SAT::parse_lod_atlas_map("native,-2,0", atlas_map));
	CHECK_FALSE(SAT::parse_lod_atlas_map("native,", atlas_map));
	CHECK(atlas_map == make_map({ -1, -1, 0, 1 }));

	PackedColorArray tints;
	CHECK(SAT::parse_lod_tints("ff0000,#00ff00,0a84ff", tints));
	REQUIRE(tints.size() == 3);
	CHECK(tints[0].is_equal_approx(Color(1, 0, 0)));
	CHECK(tints[1].is_equal_approx(Color(0, 1, 0)));
	CHECK_FALSE(SAT::parse_lod_tints("zzzz", tints));
	CHECK(tints.size() == 3);
}
