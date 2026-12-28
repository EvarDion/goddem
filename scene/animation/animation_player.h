/**************************************************************************/
/*  animation_player.h                                                    */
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

#include "scene/animation/animation_mixer.h"
#include "scene/resources/animation.h"

namespace GDR {
struct AnimationScheduleState;
struct AnimationSkipSkeletonToken;
}

class Skeleton3D;

class AnimationPlayer : public AnimationMixer {
	GDCLASS(AnimationPlayer, AnimationMixer);

#ifndef DISABLE_DEPRECATED
public:
	enum AnimationProcessCallback {
		ANIMATION_PROCESS_PHYSICS,
		ANIMATION_PROCESS_IDLE,
		ANIMATION_PROCESS_MANUAL,
	};
	enum AnimationMethodCallMode {
		ANIMATION_METHOD_CALL_DEFERRED,
		ANIMATION_METHOD_CALL_IMMEDIATE,
	};
#endif // DISABLE_DEPRECATED

private:
	AHashMap<StringName, StringName> animation_next_set; // For auto advance.

	StringName finished_anim;

	float speed_scale = 1.0;
	ObjectID vat_timeline_skeleton_id;
	double default_blend_time = 0.0;

	bool auto_capture = true;
	double auto_capture_duration = -1.0;
	Tween::TransitionType auto_capture_transition_type = Tween::TRANS_LINEAR;
	Tween::EaseType auto_capture_ease_type = Tween::EASE_IN;

	struct PlaybackData {
		bool is_enabled = false;
		StringName animation_name;
		Animation::LoopMode loop_mode = Animation::LOOP_NONE;
		double animation_length = 0.0;
		double pos = 0.0;
		float speed_scale = 1.0;
		double start_time = 0.0;
		double end_time = 0.0;
		double get_start_time() const {
			if (is_enabled && (Animation::is_less_approx(start_time, 0) || Animation::is_greater_approx(start_time, animation_length))) {
				return 0;
			}
			return start_time;
		}
		double get_end_time() const {
			if (is_enabled && (Animation::is_less_approx(end_time, 0) || Animation::is_greater_approx(end_time, animation_length))) {
				return animation_length;
			}
			return end_time;
		}
	};

	struct Blend {
		PlaybackData data;
		double blend_time = 0.0;
		double blend_left = 0.0;
	};

	struct Playback {
		PlaybackData current;
		StringName assigned;
		bool seeked = false;
		bool internal_seeked = false;
		bool started = false;
		LocalVector<Blend> blend;
	} playback;

	// Cached direct animation-track-cache lookup for the GDR animation LOD
	// early-skip path. Invalidated by animation_track_cache_generation and the
	// animation name, avoiding two hash lookups per skipped callback.
	StringName gdr_fast_track_cache_name;
	uint64_t gdr_fast_track_cache_generation = 0;
	AnimationMixer::AnimationTrackCache *gdr_fast_track_cache = nullptr;
	/** Animation resource matching gdr_fast_track_cache for due-path reuse. */
	const Animation *gdr_fast_animation = nullptr;
	// Stable lifetime token caching the fast-single-animation skeleton pointer
	// so skipped callbacks avoid ObjectDB::get_instance() spinlock + cast.
	const GDR::AnimationSkipSkeletonToken *gdr_fast_skeleton_token = nullptr;

	struct BlendKey {
		StringName from;
		StringName to;
		static uint32_t hash(const BlendKey &p_key) {
			return hash_one_uint64((uint64_t(p_key.from.hash()) << 32) | uint32_t(p_key.to.hash()));
		}
		bool operator==(const BlendKey &bk) const {
			return from == bk.from && to == bk.to;
		}
		bool operator<(const BlendKey &bk) const {
			if (from == bk.from) {
				return StringName::AlphCompare()(to, bk.to);
			} else {
				return StringName::AlphCompare()(from, bk.from);
			}
		}
	};

	HashMap<BlendKey, double, BlendKey> blend_times;

	List<StringName> playback_queue;
	ObjectID tmp_from;
	bool end_reached = false;
	bool end_notify = false;

	StringName autoplay;

	bool movie_quit_on_finish = false;
	bool clear_cache_on_stop = true;

	void _play(const StringName &p_name, double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false);
	void _capture(const StringName &p_name, bool p_from_end = false, double p_duration = -1.0, Tween::TransitionType p_trans_type = Tween::TRANS_LINEAR, Tween::EaseType p_ease_type = Tween::EASE_IN);
	void _process_playback_data(PlaybackData &cd, double p_delta, float p_blend, bool p_seeked, bool p_internal_seeked, bool p_started, bool p_is_current = false);
	void _blend_playback_data(double p_delta, bool p_started);
	void _stop_internal(bool p_reset, bool p_keep_state);
	void _check_immediately_after_start();

	float get_current_blend_amount();

	bool playing = false;
	bool passive_vat_driven = false;

	bool _try_register_passive_vat(AnimationMixer::AnimationTrackCache *p_track_cache, Skeleton3D *p_skeleton, const StringName &p_clip_name, double p_start, double p_end);
	void _wake_passive_vat(bool p_resume_process, uint8_t p_reason = GDR::PASSIVE_VAT_WAKE_API);
	void _apply_synced_passive_playback(double p_pos, double p_duration, double p_speed, Skeleton3D *p_skeleton, const GDR::AnimationScheduleState *p_schedule);
	void _notify_passive_animation_state_changed() override;

protected:
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_ret) const;
	virtual void _validate_property(PropertyInfo &p_property) const override;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	void _notification(int p_what);

	static void _bind_methods();

	// Make animation instances.
	virtual bool _blend_pre_process(double p_delta, int p_track_count, const AHashMap<NodePath, int> &p_track_map) override;
	virtual void _blend_capture(double p_delta) override;
	virtual void _blend_post_process() override;

	/**
	 * Resolves and caches the track-cache view for a playback animation.
	 *
	 * Purpose: Supplies the GDR early-skip path with the single-animation
	 * cache entry needed for scheduler eligibility without repeating the
	 * animation-set and animation-track-cache hash lookups every callback.
	 * Parameters: p_animation_name - current playback animation name.
	 * Returns: Cached AnimationTrackCache pointer, or nullptr when the name is
	 * not present in the animation set or has no track cache.
	 * Side effects: Updates the cached name, generation and pointer on a hit;
	 * leaves them untouched on a miss.
	 * Thread safety: Main thread only.
	 * Performance: One generation/name compare on a hit; two hash lookups on a
	 * miss.
	 * Limitations: Cached pointer must be revalidated whenever
	 * animation_track_cache_generation changes.
	 */
	AnimationTrackCache *_gdr_resolve_fast_track_cache(const StringName &p_animation_name);

	/**
	 * Advances cheap looping playback and tries the GDR animation LOD skip.
	 *
	 * Purpose: Avoids building playback blend instances and running capture,
	 * fast-path setup, cleanup and post-process for animation callbacks the
	 * scheduler will skip, while still advancing playback time and querying
	 * the scheduler exactly once.
	 * Parameters: p_delta - current idle process delta in seconds.
	 * Returns: true when the callback was fully handled by the early skip path;
	 * false to continue through the normal mixer pipeline.
	 * Side effects: On skip advances playback.current.pos and clears transient
	 * playback finish/seek bookkeeping; on a due decision stores the prechecked
	 * scheduler result for _try_fast_single_animation().
	 * Thread safety: Main thread only.
	 * Performance: O(1) with no allocations; validates only linear-loop
	 * single-animation state before touching animation caches.
	 * Limitations: Only applies to idle-process callbacks with an enabled,
	 * blending-free, signal-free, non-capturing linear-loop single animation
	 * whose skeleton is GPU-animation eligible; everything else uses the
	 * exact original path.
	 */
	virtual bool _try_gdr_animation_lod_skip(double p_delta) override;
	StringName _get_vat_clip_name() const override;
	double _get_vat_playback_speed() const override;
	bool _get_vat_playing() const override;
	double _get_vat_clip_duration() const override;
	bool _get_vat_clip_looping() const override;
	void _on_vat_timeline_skeleton(Skeleton3D *p_skeleton) override;
	void _sync_vat_timeline();

	virtual void _animation_changed(const StringName &p_name) override;
	virtual void _animation_removed(const StringName &p_name, const StringName &p_library) override;
	virtual void _rename_animation(const StringName &p_from_name, const StringName &p_to_name) override;

#ifndef DISABLE_DEPRECATED
	void _set_process_callback_bind_compat_80813(AnimationProcessCallback p_mode);
	AnimationProcessCallback _get_process_callback_bind_compat_80813() const;
	void _set_method_call_mode_bind_compat_80813(AnimationMethodCallMode p_mode);
	AnimationMethodCallMode _get_method_call_mode_bind_compat_80813() const;
	void _set_root_bind_compat_80813(const NodePath &p_root);
	NodePath _get_root_bind_compat_80813() const;
	void _seek_bind_compat_80813(double p_time, bool p_update = false);
	void _play_bind_compat_84906(const StringName &p_name = StringName(), double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false);
	void _play_backwards_bind_compat_84906(const StringName &p_name = StringName(), double p_custom_blend = -1);

	Vector<String> _get_queue_bind_compat_110767();
	String _get_current_animation_bind_compat_110767() const;
	void _set_current_animation_bind_compat_110767(const String &p_animation);
	String _get_assigned_animation_bind_compat_110767() const;
	void _set_assigned_animation_bind_compat_110767(const String &p_animation);
	String _get_autoplay_bind_compat_110767() const;
	void _set_autoplay_bind_compat_110767(const String &p_name);

	static void _bind_compatibility_methods();
#endif // DISABLE_DEPRECATED

public:
	void animation_set_next(const StringName &p_animation, const StringName &p_next);
	StringName animation_get_next(const StringName &p_animation) const;

	void set_blend_time(const StringName &p_animation1, const StringName &p_animation2, double p_time);
	double get_blend_time(const StringName &p_animation1, const StringName &p_animation2) const;

	void set_default_blend_time(double p_default);
	double get_default_blend_time() const;

	void set_auto_capture(bool p_auto_capture);
	bool is_auto_capture() const;
	void set_auto_capture_duration(double p_auto_capture_duration);
	double get_auto_capture_duration() const;
	void set_auto_capture_transition_type(Tween::TransitionType p_auto_capture_transition_type);
	Tween::TransitionType get_auto_capture_transition_type() const;
	void set_auto_capture_ease_type(Tween::EaseType p_auto_capture_ease_type);
	Tween::EaseType get_auto_capture_ease_type() const;

#ifdef TOOLS_ENABLED
	void get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const override;
#endif

	void play(const StringName &p_name = StringName(), double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false);
	void play_section_with_markers(const StringName &p_name = StringName(), const StringName &p_start_marker = StringName(), const StringName &p_end_marker = StringName(), double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false);
	void play_section(const StringName &p_name = StringName(), double p_start_time = -1, double p_end_time = -1, double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false);
	void play_backwards(const StringName &p_name = StringName(), double p_custom_blend = -1);
	void play_section_with_markers_backwards(const StringName &p_name = StringName(), const StringName &p_start_marker = StringName(), const StringName &p_end_marker = StringName(), double p_custom_blend = -1);
	void play_section_backwards(const StringName &p_name = StringName(), double p_start_time = -1, double p_end_time = -1, double p_custom_blend = -1);
	void play_with_capture(const StringName &p_name = StringName(), double p_duration = -1.0, double p_custom_blend = -1, float p_custom_scale = 1.0, bool p_from_end = false, Tween::TransitionType p_trans_type = Tween::TRANS_LINEAR, Tween::EaseType p_ease_type = Tween::EASE_IN);
	void queue(const StringName &p_name);
	TypedArray<StringName> get_queue();
	void clear_queue();
	void pause();
	void stop(bool p_keep_state = false);
	bool is_playing() const;
	StringName get_current_animation() const;
	void set_current_animation(const StringName &p_animation);
	StringName get_assigned_animation() const;
	void set_assigned_animation(const StringName &p_animation);
	bool is_valid() const;

	void set_speed_scale(float p_speed);
	float get_speed_scale() const;
	float get_playing_speed() const;

	void set_autoplay(const StringName &p_name);
	StringName get_autoplay() const;

	void set_movie_quit_on_finish_enabled(bool p_enabled);
	bool is_movie_quit_on_finish_enabled() const;

	void set_clear_cache_on_stop_enabled(bool p_enabled);
	bool is_clear_cache_on_stop_enabled() const;

	void seek_internal(double p_time, bool p_update = false, bool p_update_only = false, bool p_is_internal_seek = false);
	void seek(double p_time, bool p_update = false, bool p_update_only = false);

	double get_current_animation_position() const;
	double get_current_animation_length() const;

	void set_section_with_markers(const StringName &p_start_marker = StringName(), const StringName &p_end_marker = StringName());
	void set_section(double p_start_time = -1, double p_end_time = -1);
	void reset_section();

	double get_section_start_time() const;
	double get_section_end_time() const;
	bool has_section() const;

	virtual void advance(double p_time) override;

	/**
	 * Advances engine-batched passive VAT AnimationPlayers once per idle frame.
	 * Purpose: Removes eligible linear-loop VAT players from per-node SceneTree
	 * internal processing while preserving playback timing, shared VAT/SAT
	 * timelines and GDR animation-LOD schedule/due GPU queueing.
	 */
	static void advance_passive_vat_players(double p_delta);
	/** Wakes any passive VAT player bound to a skeleton leaving the tree. */
	static void wake_passive_vat_for_skeleton(Skeleton3D *p_skeleton);
	/** Synchronizes lazy dense driver playback state into a skeleton's timeline for queries. */
	static void sync_passive_vat_for_skeleton(Skeleton3D *p_skeleton);

	AnimationPlayer();
	~AnimationPlayer();
};

#ifndef DISABLE_DEPRECATED
VARIANT_ENUM_CAST(AnimationPlayer::AnimationProcessCallback);
VARIANT_ENUM_CAST(AnimationPlayer::AnimationMethodCallMode);
#endif // DISABLE_DEPRECATED
