/**************************************************************************/
/*  bonevat.h                                                             */
/**************************************************************************/
/* Project Goddem - Bone VAT runtime support.                             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"

#include <atomic>

/**
 * Bone VAT engine runtime support.
 *
 * Purpose: Provides the opt-in global animation backend switch, per-entity
 * resolver mode parsing and external baked VAT asset loading/validation shared
 * by the engine skeleton/animator integration.
 * Thread safety: Backend mode is atomic. Asset cache/loading is main-thread
 * only and returns ref-counted immutable data.
 * Limitations: Baking stays external; assets are validated/consumed as baked.
 */
namespace BoneVAT {

/** Selectable global animation backend. */
enum BackendMode {
	BACKEND_DEFAULT = 0, ///< Exact legacy AnimationPlayer/AnimationMixer path.
	BACKEND_VAT = 1, ///< Prefer VAT resolution where supported.
};

/** Per-entity resolver override relative to the global backend. */
enum ResolverMode {
	RESOLVER_INHERIT = 0, ///< Follow global backend.
	RESOLVER_LEGACY = 1, ///< Force legacy skeleton resolution.
	RESOLVER_VAT = 2, ///< Prefer VAT resolution for this entity.
};

/** One baked clip entry from bvat_animation_v1 metadata. */
struct Clip {
	StringName name;
	int row_offset = 0;
	int frame_count = 0;
	double source_duration = 0.0;
	double duration = 0.0;
	double sample_rate = 30.0;
	bool looping = true;
};

/**
 * Immutable baked animation asset loaded from .bvat.json + RGBA16F DDS.
 * Texture payload is converted to float32 RGBA texels for renderer upload.
 */
class BoneVatAsset : public RefCounted {
public:
	String source_path;
	String texture_path;
	String format;
	String skeleton_signature;
	String texture_format;
	int width = 0;
	int height = 0;
	int bone_count = 0;
	double sample_rate = 30.0;
	Vector<Clip> clips;
	Vector<float> texels;

	/** Returns clip index by exact name, or -1. */
	int find_clip(const StringName &p_name) const;
};

/** Initializes runtime backend mode from project settings. */
void initialize();

/** Returns active global backend mode. */
BackendMode get_backend_mode();

/** Returns display name for mode ("Default" or "VAT"). */
const char *get_backend_mode_name(BackendMode p_mode);

/** Parses backend mode name (default/legacy/off -> Default; vat/enabled -> VAT). */
bool parse_backend_mode(const String &p_name, BackendMode &r_mode);

/**
 * Sets global backend mode. Call at a frame boundary; main-thread API wrapper.
 * Returns true when changed/accepted.
 */
bool set_backend_mode(BackendMode p_mode);

/** Parses per-entity resolver mode ("inherit", "legacy", "vat"). */
bool parse_resolver_mode(const String &p_name, ResolverMode &r_mode);

/** Returns display name for resolver mode. */
const char *get_resolver_mode_name(ResolverMode p_mode);

/** Returns true when effective VAT resolution is requested for p_override. */
bool is_vat_requested(ResolverMode p_override);

/** Loads and caches a baked asset from p_json_path. Returns null on failure. */
Ref<BoneVatAsset> load_asset(const String &p_json_path, String &r_error);

/** Clears cached assets (tests/exit cleanup). Main thread only. */
void clear_asset_cache();

/** Computes the versioned compatibility signature from ordered names/parents. */
String compute_compatibility_signature(const Vector<String> &p_bone_names, const Vector<int> &p_parents);

} // namespace BoneVAT
