/**************************************************************************/
/*  animation_mixer.h                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "core/goddem/gdr/gdr.h"
#include "core/templates/a_hash_map.h"
#include "scene/animation/tween.h"
#include "scene/main/node.h"
#include "scene/resources/animation.h"
#include "scene/resources/animation_library.h"
#include "scene/resources/audio/audio_stream_polyphonic.h"

class AnimatedValuesBackup;
class Skeleton3D;

class AnimationMixer : public Node {
	GDCLASS(AnimationMixer, Node);
	friend AnimatedValuesBackup;
#ifdef TOOLS_ENABLED
	bool editing = false;
	bool dummy = false;
#endif // TOOLS_ENABLED

	bool reset_on_save = true;
	bool is_GDVIRTUAL_CALL_post_process_key_value = true;

public:
	enum AnimationCallbackModeProcess {
		ANIMATION_CALLBACK_MODE_PROCESS_PHYSICS,
		ANIMATION_CALLBACK_MODE_PROCESS_IDLE,
		ANIMATION_CALLBACK_MODE_PROCESS_MANUAL,
	};

	enum AnimationCallbackModeMethod {
		ANIMATION_CALLBACK_MODE_METHOD_DEFERRED,
		ANIMATION_CALLBACK_MODE_METHOD_IMMEDIATE,
	};

	enum AnimationCallbackModeDiscrete {
		ANIMATION_CALLBACK_MODE_DISCRETE_DOMINANT,
		ANIMATION_CALLBACK_MODE_DISCRETE_RECESSIVE,
		ANIMATION_CALLBACK_MODE_DISCRETE_FORCE_CONTINUOUS,
	};

	/* ---- Data ---- */
	struct AnimationLibraryData {
		StringName name;
		Ref<AnimationLibrary> library;
		bool operator<(const AnimationLibraryData &p_data) const { return name.string() < p_data.name.string(); }
	};

	struct AnimationData {
		Ref<Animation> animation;
		StringName animation_library;
		uint64_t last_update = 0;
	};

	struct PlaybackInfo {
		double time = 0.0;
		double delta = 0.0;
		double start = 0.0;
		double end = 0.0;
		bool seeked = false;
		bool is_external_seeking = false;
		Animation::LoopedFlag looped_flag = Animation::LOOPED_FLAG_NONE;
		real_t weight = 0.0;
		Vector<real_t> track_weights;
	};

	struct AnimationInstance {
		Ref<Animation> animation;
		PlaybackInfo playback_info;
	};

protected:
	/* ---- Data lists ---- */
	LocalVector<AnimationLibraryData> animation_libraries;
	AHashMap<StringName, AnimationData> animation_set; // HashMap<Library name + Animation name, AnimationData>

	TypedArray<StringName> _get_animation_library_list() const;
	// TODO: This needs to be a TypedArray<StringName> see this PR for rationale https://github.com/godotengine/godot/pull/110767/
	Vector<String> _get_animation_list() const {
		Vector<String> ret;
		LocalVector<StringName> animations = get_sorted_animation_list();
		ret.resize(animations.size());
		for (uint32_t i = 0; i < animations.size(); ++i) {
			ret.write[i] = animations[i];
		}
		return ret;
	}

	// For caches.
	uint64_t animation_set_update_pass = 1;
	void _animation_set_cache_update();

	// Signals.
	virtual void _animation_added(const StringName &p_name, const StringName &p_library);
	virtual void _animation_removed(const StringName &p_name, const StringName &p_library);
	virtual void _animation_renamed(const StringName &p_name, const StringName &p_to_name, const StringName &p_library);
	virtual void _animation_changed(const StringName &p_name);

	/* ---- General settings for animation ---- */
	AnimationCallbackModeProcess callback_mode_process = ANIMATION_CALLBACK_MODE_PROCESS_IDLE;
	AnimationCallbackModeMethod callback_mode_method = ANIMATION_CALLBACK_MODE_METHOD_DEFERRED;
	AnimationCallbackModeDiscrete callback_mode_discrete = ANIMATION_CALLBACK_MODE_DISCRETE_RECESSIVE;
	int audio_max_polyphony = 32;
	NodePath root_node;

	bool processing = false;
	bool active = true;

	void _set_process(bool p_process, bool p_force = false);

	/* ---- Caches for blending ---- */
	bool cache_valid = false;
	uint64_t setup_pass = 1;

	struct TrackCache {
		bool root_motion = false;
		uint64_t setup_pass = 0;
		Animation::TrackType type = Animation::TrackType::TYPE_ANIMATION;
		NodePath path;
		int blend_idx = -1;
		ObjectID object_id;
		real_t total_weight = 0.0;
		uint64_t animation_instance_weight_applied_at = 0;

		TrackCache() = default;
		TrackCache(const TrackCache &p_other) :
				root_motion(p_other.root_motion),
				setup_pass(p_other.setup_pass),
				type(p_other.type),
				object_id(p_other.object_id),
				total_weight(p_other.total_weight),
				animation_instance_weight_applied_at(p_other.animation_instance_weight_applied_at) {}

		virtual ~TrackCache() {}
	};

	struct TrackCacheTransform : public TrackCache {
#ifndef _3D_DISABLED
		ObjectID skeleton_id;
#endif // _3D_DISABLED
		int bone_idx = -1;
		bool loc_used = false;
		bool rot_used = false;
		bool scale_used = false;
		Vector3 init_loc = Vector3(0, 0, 0);
		Quaternion init_rot = Quaternion(0, 0, 0, 1);
		Vector3 init_scale = Vector3(1, 1, 1);
		Vector3 loc;
		Quaternion rot;
		Vector3 scale;
		int last_pos_key = -1;
		int last_rot_key = -1;
		int last_scale_key = -1;

		TrackCacheTransform(const TrackCacheTransform &p_other) :
				TrackCache(p_other),
#ifndef _3D_DISABLED
				skeleton_id(p_other.skeleton_id),
#endif
				bone_idx(p_other.bone_idx),
				loc_used(p_other.loc_used),
				rot_used(p_other.rot_used),
				scale_used(p_other.scale_used),
				init_loc(p_other.init_loc),
				init_rot(p_other.init_rot),
				init_scale(p_other.init_scale),
				loc(p_other.loc),
				rot(p_other.rot),
				scale(p_other.scale) {
		}

		TrackCacheTransform() {
			type = Animation::TYPE_POSITION_3D;
		}
	};

	struct RootMotionCache {
		Vector3 loc = Vector3(0, 0, 0);
		Quaternion rot = Quaternion(0, 0, 0, 1);
		Vector3 scale = Vector3(1, 1, 1);
	};

	struct TrackCacheBlendShape : public TrackCache {
		float init_value = 0;
		float value = 0;
		int shape_index = -1;

		TrackCacheBlendShape(const TrackCacheBlendShape &p_other) :
				TrackCache(p_other),
				init_value(p_other.init_value),
				value(p_other.value),
				shape_index(p_other.shape_index) {}

		TrackCacheBlendShape() { type = Animation::TYPE_BLEND_SHAPE; }
	};

	struct TrackCacheValue : public TrackCache {
		Variant init_value;
		Variant value;
		Vector<StringName> subpath;

		// TODO: There are many boolean, can be packed into one integer.
		bool is_init = false;
		bool use_continuous = false;
		bool use_discrete = false;
		bool is_using_angle = false;
		bool is_variant_interpolatable = true;

		Variant element_size;

		TrackCacheValue(const TrackCacheValue &p_other) :
				TrackCache(p_other),
				init_value(p_other.init_value),
				value(p_other.value),
				subpath(p_other.subpath),
				is_init(p_other.is_init),
				use_continuous(p_other.use_continuous),
				use_discrete(p_other.use_discrete),
				is_using_angle(p_other.is_using_angle),
				is_variant_interpolatable(p_other.is_variant_interpolatable),
				element_size(p_other.element_size) {}

		TrackCacheValue() { type = Animation::TYPE_VALUE; }
		~TrackCacheValue() {
			// Clear ref to avoid leaking.
			init_value = Variant();
			value = Variant();
		}
	};

	struct TrackCacheMethod : public TrackCache {
		TrackCacheMethod() { type = Animation::TYPE_METHOD; }
	};

	// Audio stream information for each audio stream placed on the track.
	struct PlayingAudioStreamInfo {
		AudioStreamPlaybackPolyphonic::ID index = -1; // ID retrieved from AudioStreamPlaybackPolyphonic.
		double start = 0.0;
		double len = 0.0;
	};

	// Audio track information for mixng and ending.
	struct PlayingAudioTrackInfo {
		AHashMap<int, PlayingAudioStreamInfo> stream_info;
		double length = 0.0;
		double time = 0.0;
		real_t volume = 0.0;
		bool loop = false;
		bool backward = false;
		bool use_blend = false;
	};

	struct TrackCacheAudio : public TrackCache {
		Ref<AudioStreamPolyphonic> audio_stream;
		Ref<AudioStreamPlaybackPolyphonic> audio_stream_playback;
		HashMap<ObjectID, PlayingAudioTrackInfo> playing_streams; // Key is Animation resource ObjectID.
		AuSE::PlaybackType playback_type;
		StringName bus;

		TrackCacheAudio(const TrackCacheAudio &p_other) :
				TrackCache(p_other),
				audio_stream(p_other.audio_stream),
				audio_stream_playback(p_other.audio_stream_playback),
				playing_streams(p_other.playing_streams),
				playback_type(p_other.playback_type) {}

		TrackCacheAudio() {
			type = Animation::TYPE_AUDIO;
		}
	};

	struct TrackCacheAnimation : public TrackCache {
		bool playing = false;

		TrackCacheAnimation() {
			type = Animation::TYPE_ANIMATION;
		}
	};

	RootMotionCache root_motion_cache;
	AHashMap<Animation::TrackCacheID, TrackCache *, HashHasher> track_cache;
	// Dense iteration order over track_cache for the per-frame blend passes. Rebuilt
	// only when the cache changes (not per frame).
	LocalVector<TrackCache *> track_cache_list;
	// Rebuilds the dense iteration order over track_cache after cache mutations.
	void _rebuild_track_cache_list();
	// Dense per-animation track cache view. all_transform is true when every
	// track is a 3D transform track, enabling the compact single-animation
	// blend fast path in _blend_process().
	using FastTransformEntry = GDR::AnimationBoneTrack;
	/**
	 * Per-animation cached view used by the compact single-animation fast path
	 * and GDR GPU animation clip sharing. Rebuilt only in _update_caches().
	 * Thread safety: Main thread only; borrowed pointers require validating
	 * animation_track_cache_generation before use.
	 */
	struct AnimationTrackCache {
		LocalVector<TrackCache *> track_num_to_track_cache;
		bool all_transform = false;
		// True when the animation targets a single Skeleton3D and covers every
		// track cache entry of this mixer with transform tracks. Enables the
		// compact sample-to-pose fast path.
		bool fast_single_skeleton = false;
		ObjectID fast_skeleton_id;
		LocalVector<FastTransformEntry> fast_entries;
		RID gdr_clip; ///< Shared GPU animation clip for this Animation resource.
		uint64_t gdr_clip_revision = 0; ///< Content revision matching gdr_clip.
		// Cached subset of fast_entries whose bones are in the skeleton's CPU
		// attachment-chain mask, rebuilt only when the skeleton or mask serial
		// changes. Lets the GPU-animated fast path sample only required bones
		// instead of scanning every animation track every frame.
		LocalVector<const FastTransformEntry *> gdr_cpu_entries;
		ObjectID gdr_cpu_entries_skeleton_id;
		uint32_t gdr_cpu_entries_mask_serial = 0;
		bool gdr_cpu_entries_valid = false;
	};
	AHashMap<Ref<Animation>, AnimationTrackCache> animation_track_num_to_track_cache;
	/**
	 * Monotonic generation for animation_track_num_to_track_cache mutations.
	 *
	 * Purpose: Lets AnimationPlayer safely cache a direct AnimationTrackCache
	 * pointer across callbacks without repeating hash lookups on the GDR
	 * animation LOD fast path. Bumped whenever the map is cleared, inserted
	 * into, erased from or the cache is rebuilt.
	 * Side effects: Updated only by _bump_animation_track_cache_generation().
	 * Thread safety: Main thread only.
	 * Limitations: Cached pointers must validate this generation before use.
	 */
	uint64_t animation_track_cache_generation = 1;
	/**
	 * Warns that the animation track-cache map changed.
	 *
	 * Purpose: Invalidates borrowed AnimationTrackCache pointers cached by
	 * derived mixers without coupling them to map implementation details.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Increments animation_track_cache_generation, skipping 0.
	 * Thread safety: Main thread only.
	 * Performance: One increment plus branch on wraparound.
	 * Limitations: Callers must invoke it after every map mutation that can
	 * rehash, clear or replace entries.
	 */
	void _bump_animation_track_cache_generation();
	/**
	 * Optional early skip hook for the animation LOD scheduler.
	 *
	 * Purpose: Lets a derived mixer advance cheap playback state and consult
	 * the animation LOD scheduler before the generic pre-process, capture,
	 * animation-instance construction and post-process work. Returning true
	 * means the callback completed exactly; false continues the normal path.
	 * Parameters: p_delta - current process delta in seconds.
	 * Returns: true when the callback was fully handled by the fast skip path.
	 * Side effects: A successful skip advances playback state and scheduler
	 * timers; a due decision may record a prechecked scheduler result so the
	 * normal path does not query the scheduler twice.
	 * Thread safety: Main thread only.
	 * Performance: Designed to avoid allocations and extra hash lookups on
	 * skipped callbacks; disabled stage/eligibility checks return immediately.
	 * Limitations: Default implementation never skips; only derived mixers with
	 * single-animation playback state can opt in while preserving exact output.
	 */
	virtual bool _try_gdr_animation_lod_skip(double p_delta);
	/** True when _try_gdr_animation_lod_skip() already queried the scheduler. */
	bool gdr_lod_precheck_valid = false;
	/** Cached scheduler decision for the current callback when prechecked. */
	bool gdr_lod_precheck_skip = false;
	/**
	 * Early-skip resolved targets forwarded to the due callback fast path.
	 *
	 * Purpose: The GDR early-skip hook already resolves the single-animation
	 * track cache, its skeleton and the GPU-animation eligibility decision to
	 * make the scheduler query. Reusing those results inside the same callback
	 * avoids an AHashMap lookup, ObjectDB lookup and duplicate eligibility
	 * checks on every due evaluation. Hints are cleared at the start of every
	 * animation callback and never outlive the callback that produced them.
	 * Side effects: Written by _try_gdr_animation_lod_skip(); read only by
	 * _can_fast_single_animation_blend() and _try_fast_single_animation().
	 * Thread safety: Main thread only.
	 * Performance: Avoids repeated lookups on due callbacks.
	 * Limitations: Track-cache hint requires matching generation and animation;
	 * skeleton hint requires matching ObjectID; eligibility hint only valid when
	 * the same callback produced the scheduler precheck.
	 */
	AnimationTrackCache *gdr_precheck_track_cache = nullptr;
	uint64_t gdr_precheck_track_cache_generation = 0;
	const Animation *gdr_precheck_animation = nullptr;
	Skeleton3D *gdr_precheck_skeleton = nullptr;
	ObjectID gdr_precheck_skeleton_id;
	bool gdr_precheck_gpu_eligible = false;
	// True only during the idle NOTIFICATION_INTERNAL_PROCESS callback; kept so
	// the animation LOD scheduler can exclude manual/advance/physics paths.
	bool idle_process_active = false;
	// Per-track interpolation key hints for the compact single-animation fast path,
	// indexed by animation track index.
	LocalVector<int> fast_key_hints;
	HashSet<TrackCache *> playing_caches;
	Vector<Node *> playing_audio_stream_players;

	/**
	 * Hook for subclasses with a lazily synchronized passive animation driver.
	 *
	 * Purpose: Lets AnimationPlayer wake its compact passive VAT entry before
	 * state mutations that would invalidate the normal callback assumptions
	 * (cache clears, root-motion setup, capture, animation library edits).
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: None in the base mixer; AnimationPlayer overrides it.
	 * Thread safety: Main thread only.
	 * Performance: Inline no-op in base path; called only on state transitions.
	 * Limitations: Derived overrides must keep the hook cheap when inactive.
	 */
	virtual void _notify_passive_animation_state_changed() {}

	// Helpers.
	void _clear_caches(bool p_clear_track_cache = true);
	void _clear_audio_streams();
	void _clear_playing_caches();
	void _init_root_motion_cache();
	bool _update_caches();
	void _create_track_num_to_track_cache_for_animation(const Ref<Animation> &p_animation);

	/* ---- Audio ---- */
	AuSE::PlaybackType playback_type;

	/* ---- Blending processor ---- */
	LocalVector<AnimationInstance> animation_instances;
	uint64_t animation_instance_weight_pass_counter = 0;
	AHashMap<NodePath, int> track_map;
	uint64_t track_map_version = 1;
	int track_count = 0;
	bool deterministic = false;

	/* ---- Root motion accumulator for Skeleton3D ---- */
	NodePath root_motion_track;
	bool root_motion_local = false;
	Vector3 root_motion_position = Vector3(0, 0, 0);
	Quaternion root_motion_rotation = Quaternion(0, 0, 0, 1);
	Vector3 root_motion_scale = Vector3(0, 0, 0);
	Vector3 root_motion_position_accumulator = Vector3(0, 0, 0);
	Quaternion root_motion_rotation_accumulator = Quaternion(0, 0, 0, 1);
	Vector3 root_motion_scale_accumulator = Vector3(1, 1, 1);
	/**
	 * True when root-motion outputs differ from their reset defaults.
	 *
	 * Purpose: Lets skipped animation-LOD callbacks avoid rewriting six output
	 * fields that are already at their defaults, while preserving the exact
	 * per-callback reset semantics whenever _blend_apply() wrote root motion.
	 * Side effects: Set by _blend_apply() on root-motion output writes; cleared
	 * by _reset_root_motion_outputs() and _init_root_motion_cache().
	 */
	bool root_motion_outputs_dirty = false;

	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_ret) const;
	virtual uint32_t _get_libraries_property_usage() const;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	void _notification(int p_what);
	/**
	 * Direct idle internal-process entry bypassing Object notification dispatch.
	 *
	 * Purpose: SceneTree invokes this for nodes with internal processing. When
	 * no script/extension needs generic notification forwarding, runs the idle
	 * animation callback directly (AnimationPlayer/AnimationTree _notification
	 * handles only enter/ready notifications, not internal process), skipping
	 * the Object forward chain and per-class _notification calls for every
	 * animation mixer callback. Falls back to notification() otherwise.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Same as NOTIFICATION_INTERNAL_PROCESS delivery.
	 * Thread safety: Main thread only.
	 * Performance: One virtual dispatch instead of the generic forward chain.
	 * Limitations: Must stay in sync if a derived mixer adds internal-process
	 * handling in _notification or generic notification semantics change.
	 */
	virtual void _notification_internal_process_fast() override;
	/**
	 * Runs one idle internal-process animation callback when active.
	 *
	 * Purpose: Shared implementation for the fast internal-process entry and
	 * NOTIFICATION_INTERNAL_PROCESS in _notification(), preserving the exact
	 * idle mode gate, profile/cost scopes, root-motion reset and early-skip hook
	 * before continuing through the shared post-precheck body.
	 * Parameters: None (uses get_process_delta_time()).
	 * Returns: Nothing.
	 * Side effects: Runs or skips the mixer callback and toggles
	 * idle_process_active around it.
	 * Thread safety: Main thread only.
	 * Performance: Same work as the original notification case; skipped
	 * callbacks bypass the outer _process_animation() call.
	 * Limitations: Only handles idle callback mode; physics/manual modes use
	 * other notification cases/paths unchanged.
	 */
	void _process_idle_animation_callback();
	virtual void _validate_property(PropertyInfo &p_property) const;

#ifdef TOOLS_ENABLED
	virtual void get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const override;
#endif

	static void _bind_methods();
	void _node_removed(Node *p_node);

	// Helper for extended class.
	virtual void _set_active(bool p_active);
	virtual void _remove_animation(const StringName &p_name);
	virtual void _rename_animation(const StringName &p_from_name, const StringName &p_to_name);

	/* ---- Blending processor ---- */
	virtual void _process_animation(double p_delta, bool p_update_only = false);

	// For post process with retrieved key value during blending.
	virtual Variant _post_process_key_value(const Ref<Animation> &p_anim, int p_track, Variant &p_value, ObjectID p_object_id, int p_object_sub_idx = -1);
	Variant post_process_key_value(const Ref<Animation> &p_anim, int p_track, Variant p_value, ObjectID p_object_id, int p_object_sub_idx = -1);
	GDVIRTUAL5RC(Variant, _post_process_key_value, Ref<Animation>, int, Variant, ObjectID, int);

	void _blend_init();
	virtual bool _blend_pre_process(double p_delta, int p_track_count, const AHashMap<NodePath, int> &p_track_map);
	virtual void _blend_capture(double p_delta);
	void _blend_calc_total_weight(); // For indeterministic blending.
	void _reset_root_motion_outputs();
	/**
	 * Clears per-callback GDR precheck hints before a new mixer callback.
	 *
	 * Purpose: Guarantees cached track-cache, skeleton and GPU-eligibility
	 * hints from the previous callback can never be reused by a later one.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Resets the precheck validity flag and hint fields.
	 * Thread safety: Main thread only.
	 * Performance: Six scalar stores per callback; only meaningful for the GDR
	 * early-skip path.
	 * Limitations: Must run before _try_gdr_animation_lod_skip().
	 */
	void _clear_gdr_callback_hints();
	/**
	 * Runs the body of one animation callback after the early-skip hook.
	 *
	 * Purpose: Shared continuation for callers that already created the
	 * profile/cost scope, reset root motion and ran the early-skip hook
	 * (including the idle notification fast path that bypasses the outer
	 * _process_animation wrapper for skipped callbacks).
	 * Parameters: p_delta - callback delta in seconds; p_update_only - true when
	 * only cached values are updated.
	 * Returns: Nothing.
	 * Side effects: Runs caches/pre-process/capture/blend/apply/post-process and
	 * may emit `mixer_applied`.
	 * Thread safety: Main thread only.
	 * Performance: Skips the wrapper call and scope setup on skipped callbacks.
	 * Limitations: Caller must have run the early-skip hook and returned early
	 * when it reported a completed skip.
	 */
	void _process_animation_after_precheck(double p_delta, bool p_update_only);
	// Returns true when the current animation set can use the compact
	// single-animation blend fast path; writes its track cache view.
	bool _can_fast_single_animation_blend(AnimationTrackCache *&r_t_cache);
	// Returns the active animation name for VAT resolution, or empty when the
	// mixer does not expose one (base AnimationMixer default).
	virtual StringName _get_vat_clip_name() const { return StringName(); }
	// Shared timeline metadata for VAT/SAT phase queries (base defaults).
	virtual double _get_vat_playback_speed() const { return 1.0; }
	virtual bool _get_vat_playing() const { return true; }
	virtual double _get_vat_clip_duration() const { return 0.0; }
	virtual bool _get_vat_clip_looping() const { return true; }
	virtual void _on_vat_timeline_skeleton(Skeleton3D *p_skeleton) { (void)p_skeleton; }
	// Runs the compact single-animation sample/apply path (CPU or GPU-driven).
	// Returns false to continue with the generic blend pipeline.
	bool _try_fast_single_animation(AnimationTrackCache *p_t_cache, double p_delta, bool p_allow_animation_lod);

	/**
	 * Samples and applies the fast single-animation transform tracks on CPU.
	 * When p_gpu_queued is true only bones in the skeleton attachment-chain mask
	 * are sampled; otherwise every fast track is applied.
	 */
	void _apply_fast_single_animation_cpu_tracks(AnimationTrackCache *p_t_cache, Skeleton3D *p_skeleton, const Ref<Animation> &p_animation, double p_time, bool p_gpu_queued);
	// Generic blend pass; p_fast_single_animation skips redundant per-track
	// accumulation when the single-animation fast path already computed weights.
	void _blend_process(double p_delta, bool p_update_only = false, bool p_fast_single_animation = false);
	void _blend_apply();
	virtual void _blend_post_process();
	void _call_object(ObjectID p_object_id, const StringName &p_method, const Vector<Variant> &p_params, bool p_deferred);

	/* ---- Capture feature ---- */
	struct CaptureCache {
		Ref<Animation> animation;
		double remain = 0.0;
		double step = 0.0;
		Tween::TransitionType trans_type = Tween::TRANS_LINEAR;
		Tween::EaseType ease_type = Tween::EASE_IN;

		void clear() {
			animation.unref();
			remain = 0.0;
			step = 0.0;
		}

		~CaptureCache() {
			clear();
		}
	} capture_cache;
	void blend_capture(double p_delta); // To blend capture track with all other animations.

#ifndef DISABLE_DEPRECATED
	virtual Variant _post_process_key_value_bind_compat_86687(const Ref<Animation> &p_anim, int p_track, Variant p_value, Object *p_object, int p_object_idx = -1);
	static void _bind_compatibility_methods();
#endif // DISABLE_DEPRECATED

public:
	/* ---- Data lists ---- */
	void get_animation_library_list(LocalVector<StringName> *p_animations) const;
	Ref<AnimationLibrary> get_animation_library(const StringName &p_name) const;
	bool has_animation_library(const StringName &p_name) const;
	const StringName &find_animation_library(const Ref<Animation> &p_animation) const;
	Error add_animation_library(const StringName &p_name, const Ref<AnimationLibrary> &p_animation_library);
	void remove_animation_library(const StringName &p_name);
	void rename_animation_library(const StringName &p_name, const StringName &p_new_name);

	LocalVector<StringName> get_sorted_animation_list() const;
	void get_animation_list(LocalVector<StringName> *p_animations) const;
	const Ref<Animation> &get_animation(const StringName &p_name) const;
	const Ref<Animation> &get_animation_or_null(const StringName &p_name) const;
	bool has_animation(const StringName &p_name) const;
	StringName find_animation(const Ref<Animation> &p_animation) const;

	/* ---- General settings for animation ---- */
	void set_active(bool p_active);
	bool is_active() const;

	void set_deterministic(bool p_deterministic);
	bool is_deterministic() const;

	void set_root_node(const NodePath &p_path);
	NodePath get_root_node() const;

	void set_callback_mode_process(AnimationCallbackModeProcess p_mode);
	AnimationCallbackModeProcess get_callback_mode_process() const;

	void set_callback_mode_method(AnimationCallbackModeMethod p_mode);
	AnimationCallbackModeMethod get_callback_mode_method() const;

	void set_callback_mode_discrete(AnimationCallbackModeDiscrete p_mode);
	AnimationCallbackModeDiscrete get_callback_mode_discrete() const;

	/* ---- Audio ---- */
	void set_audio_max_polyphony(int p_audio_max_polyphony);
	int get_audio_max_polyphony() const;

	/* ---- Root motion accumulator for Skeleton3D ---- */
	void set_root_motion_track(const NodePath &p_track);
	NodePath get_root_motion_track() const;

	void set_root_motion_local(bool p_enabled);
	bool is_root_motion_local() const;

	Vector3 get_root_motion_position() const;
	Quaternion get_root_motion_rotation() const;
	Vector3 get_root_motion_scale() const;

	Vector3 get_root_motion_position_accumulator() const;
	Quaternion get_root_motion_rotation_accumulator() const;
	Vector3 get_root_motion_scale_accumulator() const;

	/* ---- Blending processor ---- */
	void make_animation_instance(const StringName &p_name, const PlaybackInfo &p_playback_info);
	void clear_animation_instances();
	virtual void advance(double p_time);
	virtual void clear_caches(); // Must be called by hand if an animation was modified after added.

	/* ---- Capture feature ---- */
	void capture(const StringName &p_name, double p_duration, Tween::TransitionType p_trans_type = Tween::TRANS_LINEAR, Tween::EaseType p_ease_type = Tween::EASE_IN);

	/* ---- Reset on save ---- */
	void set_reset_on_save_enabled(bool p_enabled);
	bool is_reset_on_save_enabled() const;
	bool can_apply_reset() const;
	void _build_backup_track_cache();
	Ref<AnimatedValuesBackup> make_backup();
	void restore(const Ref<AnimatedValuesBackup> &p_backup);
	void reset();

#ifdef TOOLS_ENABLED
	Ref<AnimatedValuesBackup> apply_reset(bool p_user_initiated = false);

	void set_editing(bool p_editing);
	bool is_editing() const;

	void set_dummy(bool p_dummy);
	bool is_dummy() const;
#endif // TOOLS_ENABLED

	AnimationMixer();
	~AnimationMixer();
};

class AnimatedValuesBackup : public RefCounted {
	GDCLASS(AnimatedValuesBackup, RefCounted);

	AHashMap<Animation::TrackCacheID, AnimationMixer::TrackCache *, HashHasher> data;

public:
	void set_data(const AHashMap<Animation::TrackCacheID, AnimationMixer::TrackCache *, HashHasher> &p_data);
	AHashMap<Animation::TrackCacheID, AnimationMixer::TrackCache *, HashHasher> get_data() const;

	void clear_data();

	AnimationMixer::TrackCache *get_cache_copy(AnimationMixer::TrackCache *p_cache) const;

	~AnimatedValuesBackup() { clear_data(); }
};

VARIANT_ENUM_CAST(AnimationMixer::AnimationCallbackModeProcess);
VARIANT_ENUM_CAST(AnimationMixer::AnimationCallbackModeMethod);
VARIANT_ENUM_CAST(AnimationMixer::AnimationCallbackModeDiscrete);
