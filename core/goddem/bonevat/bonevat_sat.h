/**************************************************************************/
/*  bonevat_sat.h                                                         */
/**************************************************************************/
/* Project Goddem - Bone VAT shared timeline and SAT asset runtime.       */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/object/ref_counted.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"

namespace BoneVAT {

/** One SAT elevation band entry (angles in degrees, radius in model space). */
struct SatBand {
	float lo = 0.0f;
	float hi = 0.0f;
	float rep = 0.0f;
	float radius = 0.0f;
};

/** One pixel-space atlas cell rectangle [x, y, width, height]. */
struct SatRect {
	float x = 0.0f;
	float y = 0.0f;
	float w = 0.0f;
	float h = 0.0f;
};

/**
 * Shared animation/shadow timeline state for one skeleton.
 * Mirrors twodog.bonevat.BoneVatAnimationState so VAT playback and SAT
 * shadow sampling evaluate the same clip/time/phase.
 */
struct TimelineState {
	StringName clip;
	int clip_index = -1;
	double time = 0.0;
	double duration = 0.0;
	double playback_speed = 1.0;
	bool looping = true;
	bool playing = true;
	int blend_state = 0;
	bool procedural = false;
};

/** Result of mapping a timeline state onto temporal SAT sample indices. */
struct TimelineSample {
	bool valid = false;
	StringName clip;
	double phase = 0.0;
	double time = 0.0;
	double alpha = 0.0;
	int index0 = 0;
	int index1 = 0;
	int sample_count = 0;
};

/** Immutable external SAT single96 packed SDF atlas asset. */
class SatSdfAsset : public RefCounted {
public:
	String source_path;
	String texture_path;
	String image_format;
	String model;
	String stem;
	String clip;
	String layout;
	String representation;
	int frames = 0;
	int orientations = 0;
	int tile = 0;
	int atlas_w = 0;
	int atlas_h = 0;
	int rows = 0;
	int lod = 0;
	double duration = 0.0;
	float pixel_range = 0.0f;
	float resolution_scale = 1.0f;
	bool looping = true;
	Vector<SatBand> bands;
	Vector<SatRect> rects;
	Vector<SatRect> atlas_rects;
	Ref<Image> image;
	int image_width = 0;
	int image_height = 0;
};

/** Immutable external bvat_temporal_sdf_v1 atlas asset. */
class TemporalSdfAsset : public RefCounted {
public:
	String source_path;
	String texture_path;
	String format;
	String kind;
	String model;
	String stem;
	String clip;
	String layout;
	String interpolation;
	double duration = 0.0;
	bool looping = true;
	int frames = 0;
	int orientations = 0;
	int tile = 0;
	float pixel_range = 0.0f;
	int supersample = 0;
	int atlas_w = 0;
	int atlas_h = 0;
	int rows = 0;
	Vector<double> sample_phases;
	Vector<SatBand> bands;
	Ref<Image> image;
	int image_width = 0;
	int image_height = 0;
};

/** Wraps a value into [0, 1), treating exact integers as 0. */
double timeline_wrap01(double p_value);

/** Returns normalized phase for clip time/duration (wrap or clamp). */
double timeline_phase_from_time(double p_time, double p_duration, bool p_looping);

/** Computes the normalized phase for a timeline state. */
double get_timeline_phase(const TimelineState &p_state);

/** Sets state.time from a normalized phase (matches C# SetPhase). */
void set_timeline_phase(TimelineState &r_state, double p_phase);

/**
 * Maps a timeline state onto temporal SAT sample indices and alpha.
 * Matches BoneVatAnimationTimeline.ComputeSample (looping/non-looping).
 */
TimelineSample compute_timeline_sample(const TimelineState &p_state, int p_sample_count);

/** Loads and caches a SAT packed_v1 SDF metadata/atlas asset. */
Ref<SatSdfAsset> load_sat_sdf_asset(const String &p_json_path, String &r_error);

/** Loads and caches a bvat_temporal_sdf_v1 metadata/PNG atlas asset. */
Ref<TemporalSdfAsset> load_temporal_sdf_asset(const String &p_json_path, String &r_error);

/** Clears cached SAT/temporal assets (tests/exit cleanup). Main thread only. */
void clear_sat_asset_cache();

/** Returns a GDScript-friendly metadata dictionary for diagnostics. */
Dictionary sat_asset_to_dictionary(const Ref<SatSdfAsset> &p_asset);

/** Returns a GDScript-friendly metadata dictionary for diagnostics. */
Dictionary temporal_asset_to_dictionary(const Ref<TemporalSdfAsset> &p_asset);

} // namespace BoneVAT
