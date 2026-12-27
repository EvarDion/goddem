/**************************************************************************/
/*  test_gdr.cpp                                                          */
/**************************************************************************/
/* Project Goddem - GDR stage switch and animation scheduler tests.       */
/**************************************************************************/

#include "core/goddem/gdr/animation_scheduler.h"
#include "core/goddem/gdr/gdr.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_gdr)

namespace {

/**
 * Saves and restores process-wide GDR and scheduler state around a test.
 *
 * Purpose: Keeps stage switches, scheduler settings and diagnostics
 * deterministic across test cases that share global runtime atomics.
 * Parameters: N/A (constructor snapshots the current values).
 * Returns: N/A.
 * Side effects: Restores saved values in the destructor and recomputes the
 * enabled-stage mask.
 * Thread safety: Main test thread only.
 * Performance: O(STAGE_MAX) snapshot/restore; test-only.
 * Limitations: Does not save published animation LOD slots or skeleton
 * schedule state.
 */
struct GdrStateGuard {
	GDR::Mode mode = GDR::get_mode();
	GDR::StageOverride overrides[GDR::STAGE_MAX];
	bool supported[GDR::STAGE_MAX];
	bool debug_validation = GDR::is_debug_validation_enabled();
	bool directional_update = GDR::directional_shadow_update_enabled();
	int directional_interval = GDR::directional_shadow_update_interval();
	bool gpu_animation_ready = GDR::is_gpu_animation_ready();
	GDR::AnimationLodProfile lod_profile = GDR::get_animation_lod_profile();
	GDR::AnimationSchedulerMode scheduler_mode = GDR::get_animation_scheduler_mode();
	int bucket_request = GDR::get_animation_lod_buckets_request();
	GDR::AnimationLod0Policy lod0_policy = GDR::get_animation_lod0_policy();
	double budget_ms = GDR::get_animation_lod_budget_ms();
	double min_pose_hz = GDR::get_animation_lod_min_pose_hz();
	bool diagnostics = GDR::is_animation_lod_diagnostics_enabled();

	GdrStateGuard() {
		for (int i = 0; i < GDR::STAGE_MAX; i++) {
			overrides[i] = GDR::get_stage_override(GDR::Stage(i));
			supported[i] = GDR::is_stage_supported(GDR::Stage(i));
		}
	}

	~GdrStateGuard() {
		for (int i = 0; i < GDR::STAGE_MAX; i++) {
			GDR::set_stage_capability(GDR::Stage(i), supported[i]);
			GDR::set_stage_override(GDR::Stage(i), overrides[i]);
		}
		GDR::set_debug_validation_enabled(debug_validation);
		GDR::set_directional_shadow_update_enabled(directional_update);
		GDR::set_directional_shadow_update_interval(directional_interval);
		GDR::set_gpu_animation_ready(gpu_animation_ready);
		GDR::set_animation_lod_profile(lod_profile);
		GDR::set_animation_scheduler_mode(scheduler_mode);
		GDR::set_animation_lod_buckets_request(bucket_request);
		GDR::set_animation_lod0_policy(lod0_policy);
		GDR::set_animation_lod_budget_ms(budget_ms);
		GDR::set_animation_lod_min_pose_hz(min_pose_hz);
		GDR::set_animation_lod_diagnostics_enabled(diagnostics);
		GDR::set_mode(mode);
	}
};

} // namespace

TEST_CASE("[GDR] Mode, stage and profile names parse and round-trip") {
	GdrStateGuard guard;

	GDR::Mode mode = GDR::MODE_DISABLED;
	CHECK(GDR::parse_mode("disabled", mode));
	CHECK(mode == GDR::MODE_DISABLED);
	CHECK(GDR::parse_mode("AUTO", mode));
	CHECK(mode == GDR::MODE_AUTO);
	CHECK(GDR::parse_mode("enabled", mode));
	CHECK(mode == GDR::MODE_ENABLED);
	CHECK_FALSE(GDR::parse_mode("unknown", mode));
	CHECK(mode == GDR::MODE_ENABLED);
	CHECK(String(GDR::get_mode_name(GDR::MODE_DISABLED)) == "Disabled");
	CHECK(String(GDR::get_mode_name(GDR::MODE_ENABLED)) == "Enabled");
	CHECK(String(GDR::get_mode_name((GDR::Mode)99)) == "Unknown");

	GDR::StageOverride override_value = GDR::STAGE_INHERIT;
	CHECK(GDR::parse_stage_override("inherit", override_value));
	CHECK(GDR::parse_stage_override("OFF", override_value));
	CHECK(override_value == GDR::STAGE_DISABLED);
	CHECK(GDR::parse_stage_override("enabled", override_value));
	CHECK(override_value == GDR::STAGE_ENABLED);
	CHECK_FALSE(GDR::parse_stage_override("bogus", override_value));
	CHECK(override_value == GDR::STAGE_ENABLED);
	CHECK(String(GDR::get_stage_override_name(GDR::STAGE_DISABLED)) == "Disabled");
	CHECK(String(GDR::get_stage_override_name((GDR::StageOverride)99)) == "Unknown");

	for (int i = 0; i < GDR::STAGE_MAX; i++) {
		const GDR::Stage stage = GDR::Stage(i);
		const String key = GDR::get_stage_key(stage);
		CHECK_FALSE(key.is_empty());
		GDR::Stage parsed = GDR::STAGE_MAX;
		CHECK(GDR::find_stage(key.to_upper(), parsed));
		CHECK(parsed == stage);
	}
	GDR::Stage invalid_stage = GDR::STAGE_MAX;
	CHECK_FALSE(GDR::find_stage("not_a_stage", invalid_stage));
	CHECK(String(GDR::get_stage_key((GDR::Stage)99)).is_empty());
	CHECK(GDR::get_stage_override((GDR::Stage)99) == GDR::STAGE_INHERIT);
	CHECK_FALSE(GDR::is_stage_supported((GDR::Stage)99));
	CHECK_FALSE(GDR::is_stage_enabled((GDR::Stage)99));

	GDR::AnimationLodProfile profile = GDR::ANIMATION_LOD_BALANCED;
	CHECK(GDR::parse_animation_lod_profile("AGGRESSIVE", profile));
	CHECK(profile == GDR::ANIMATION_LOD_AGGRESSIVE);
	CHECK_FALSE(GDR::parse_animation_lod_profile("nope", profile));
	CHECK(String(GDR::get_animation_lod_profile_name(GDR::ANIMATION_LOD_BALANCED)) == "Balanced");
	CHECK(String(GDR::get_animation_lod_profile_name((GDR::AnimationLodProfile)99)) == "Unknown");

	GDR::AnimationSchedulerMode scheduler_mode = GDR::ANIMATION_SCHEDULER_DISABLED;
	CHECK(GDR::parse_animation_scheduler_mode("phase-buckets", scheduler_mode));
	CHECK(scheduler_mode == GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS);
	CHECK(GDR::parse_animation_scheduler_mode("off", scheduler_mode));
	CHECK(scheduler_mode == GDR::ANIMATION_SCHEDULER_DISABLED);
	CHECK_FALSE(GDR::parse_animation_scheduler_mode("nope", scheduler_mode));
	CHECK(String(GDR::get_animation_scheduler_mode_name(GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS)) == "PhaseBuckets");
	CHECK(String(GDR::get_animation_scheduler_mode_name((GDR::AnimationSchedulerMode)99)) == "Unknown");

	int bucket_count = -1;
	CHECK(GDR::parse_animation_lod_buckets("auto", bucket_count));
	CHECK(bucket_count == 0);
	CHECK(GDR::parse_animation_lod_buckets("16", bucket_count));
	CHECK(bucket_count == 16);
	CHECK_FALSE(GDR::parse_animation_lod_buckets("3", bucket_count));
	CHECK(bucket_count == 16);

	GDR::AnimationLod0Policy policy = GDR::ANIMATION_LOD0_BUCKET;
	CHECK(GDR::parse_animation_lod0_policy("PRESERVE", policy));
	CHECK(policy == GDR::ANIMATION_LOD0_PRESERVE);
	CHECK_FALSE(GDR::parse_animation_lod0_policy("nope", policy));
	CHECK(String(GDR::get_animation_lod0_policy_name(GDR::ANIMATION_LOD0_BUCKET)) == "Bucket");
	CHECK(String(GDR::get_animation_lod0_policy_name((GDR::AnimationLod0Policy)99)) == "Unknown");
}

TEST_CASE("[GDR] Mode, overrides and capabilities drive the enabled stage mask") {
	GdrStateGuard guard;

	const GDR::Stage stage = GDR::STAGE_GPU_CULLING;
	GDR::set_stage_capability(stage, true);
	GDR::set_stage_override(stage, GDR::STAGE_INHERIT);
	GDR::set_mode(GDR::MODE_DISABLED);
	CHECK_FALSE(GDR::is_stage_enabled(stage));

	GDR::set_mode(GDR::MODE_ENABLED);
	CHECK(GDR::is_stage_enabled(stage));
	CHECK((GDR::get_enabled_stage_mask() & (1u << int(stage))) != 0);

	GDR::set_stage_override(stage, GDR::STAGE_DISABLED);
	CHECK_FALSE(GDR::is_stage_enabled(stage));

	GDR::set_stage_override(stage, GDR::STAGE_ENABLED);
	CHECK(GDR::is_stage_enabled(stage));

	GDR::set_stage_capability(stage, false);
	CHECK_FALSE(GDR::is_stage_supported(stage));
	CHECK_FALSE(GDR::is_stage_enabled(stage));

	GDR::set_stage_capability(stage, true);
	GDR::set_stage_override(stage, GDR::STAGE_INHERIT);
	GDR::set_mode(GDR::MODE_AUTO);
	CHECK(GDR::is_stage_enabled(stage));

	const Dictionary stages = GDR::get_effective_stages();
	CHECK(String(stages["mode"]) == "Auto");
	CHECK(stages.has(GDR::get_stage_key(stage)));
	CHECK(stages.has("debug_validation"));

	GDR::set_debug_validation_enabled(false);
	CHECK_FALSE(GDR::is_debug_validation_enabled());
	GDR::set_debug_validation_enabled(true);
	CHECK(GDR::is_debug_validation_enabled());

	GDR::set_gpu_animation_ready(true);
	CHECK(GDR::is_gpu_animation_ready());
	GDR::set_gpu_animation_ready(false);
	CHECK_FALSE(GDR::is_gpu_animation_ready());
}

TEST_CASE("[GDR] Directional shadow interval sanitizes known defect and non-positive values") {
	GdrStateGuard guard;

	GDR::set_directional_shadow_update_enabled(false);
	CHECK_FALSE(GDR::directional_shadow_update_enabled());
	GDR::set_directional_shadow_update_enabled(true);
	CHECK(GDR::directional_shadow_update_enabled());

	GDR::set_directional_shadow_update_interval(2);
	CHECK(GDR::directional_shadow_update_interval() == 1);
	GDR::set_directional_shadow_update_interval(0);
	CHECK(GDR::directional_shadow_update_interval() == 1);
	GDR::set_directional_shadow_update_interval(-4);
	CHECK(GDR::directional_shadow_update_interval() == 1);
	GDR::set_directional_shadow_update_interval(3);
	CHECK(GDR::directional_shadow_update_interval() == 3);
	GDR::set_directional_shadow_update_interval(8);
	CHECK(GDR::directional_shadow_update_interval() == 8);
}

TEST_CASE("[GDR] Scheduler options validate and clamp values") {
	GdrStateGuard guard;

	GDR::set_animation_scheduler_mode(GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS);
	CHECK(GDR::animation_scheduler_is_enabled());
	CHECK(GDR::get_animation_scheduler_mode() == GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS);
	GDR::set_animation_scheduler_mode((GDR::AnimationSchedulerMode)99);
	CHECK(GDR::get_animation_scheduler_mode() == GDR::ANIMATION_SCHEDULER_DISABLED);
	CHECK_FALSE(GDR::animation_scheduler_is_enabled());

	GDR::set_animation_lod_buckets_request(4);
	CHECK(GDR::get_animation_lod_buckets_request() == 4);
	CHECK(GDR::get_animation_lod_buckets_name() == "4");
	GDR::set_animation_lod_buckets_request(3);
	CHECK(GDR::get_animation_lod_buckets_request() == 0);
	CHECK(GDR::get_animation_lod_buckets_name() == "Auto");

	GDR::set_animation_lod0_policy(GDR::ANIMATION_LOD0_PRESERVE);
	CHECK(GDR::get_animation_lod0_policy() == GDR::ANIMATION_LOD0_PRESERVE);
	GDR::set_animation_lod0_policy((GDR::AnimationLod0Policy)99);
	CHECK(GDR::get_animation_lod0_policy() == GDR::ANIMATION_LOD0_BUCKET);

	GDR::set_animation_lod_budget_ms(12.5);
	CHECK(GDR::get_animation_lod_budget_ms() == 12.5);
	GDR::set_animation_lod_budget_ms(0.0);
	CHECK(GDR::get_animation_lod_budget_ms() == 12.5);

	GDR::set_animation_lod_min_pose_hz(6.0);
	CHECK(GDR::get_animation_lod_min_pose_hz() == 6.0);
	GDR::set_animation_lod_min_pose_hz(-1.0);
	CHECK(GDR::get_animation_lod_min_pose_hz() == 6.0);

	GDR::set_animation_lod_diagnostics_enabled(true);
	CHECK(GDR::is_animation_lod_diagnostics_enabled());
	GDR::set_animation_lod_diagnostics_enabled(false);
	CHECK_FALSE(GDR::is_animation_lod_diagnostics_enabled());

	GDR::set_animation_lod_profile(GDR::ANIMATION_LOD_BALANCED);
	CHECK(GDR::get_animation_lod_max_level() == GDR::ANIMATION_LOD_MAX_LEVEL);
	CHECK(GDR::get_animation_lod_update_hz(0) == 0.0);
	CHECK(GDR::get_animation_lod_update_hz(1) == 30.0);
	CHECK(GDR::get_animation_lod_update_hz(99) == 2.0);
	GDR::set_animation_lod_profile(GDR::ANIMATION_LOD_AGGRESSIVE);
	CHECK(GDR::get_animation_lod_update_hz(1) == 15.0);
	GDR::set_animation_lod_profile((GDR::AnimationLodProfile)99);
	CHECK(GDR::get_animation_lod_profile() == GDR::ANIMATION_LOD_BALANCED);
}

TEST_CASE("[GDR] Animation scheduler chooses force, bucket and interval decisions") {
	GdrStateGuard guard;

	GDR::set_mode(GDR::MODE_ENABLED);
	GDR::set_stage_capability(GDR::STAGE_GPU_ANIMATION_LOD, true);
	GDR::set_stage_override(GDR::STAGE_GPU_ANIMATION_LOD, GDR::STAGE_ENABLED);
	GDR::animation_scheduler_initialize();
	GDR::set_animation_scheduler_mode(GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS);
	GDR::set_animation_lod_buckets_request(16);
	GDR::set_animation_lod0_policy(GDR::ANIMATION_LOD0_BUCKET);
	GDR::set_animation_lod_diagnostics_enabled(true);
	GDR::reset_animation_lod_stats();
	GDR::animation_scheduler_reset_controller();
	GDR::animation_scheduler_begin_frame();

	GDR::AnimationScheduleState state;
	GDR::AnimationSchedulerRequest request;
	request.stable_id = 12345;
	request.playback_time = 1.0;
	request.lod_interval = 0.0;
	request.level = 2;
	request.profile = GDR::ANIMATION_LOD_BALANCED;
	request.clip = RID::from_uint64(4242);
	request.clip_revision = 1;

	// First callback is forced because the schedule is uninitialized.
	CHECK(GDR::animation_scheduler_should_skip(state, request) == GDR::ANIMATION_SCHEDULER_EVALUATE);
	request.playback_time += 0.01;

	// With 16 buckets the skeleton's phase (slot 0 -> phase 0) does not match
	// frame bucket 1, so the same frame skips unless externally forced.
	const GDR::AnimationSchedulerDecision bucket_decision = GDR::animation_scheduler_should_skip(state, request);
	CHECK(bucket_decision == GDR::ANIMATION_SCHEDULER_SKIP_BUCKET);
	state.force_update = true;
	CHECK(GDR::animation_scheduler_should_skip(state, request) == GDR::ANIMATION_SCHEDULER_EVALUATE);

	// With one bucket there is no bucket gate; the LOD interval gate skips
	// callbacks that arrive before the requested interval has elapsed.
	GDR::set_animation_lod_buckets_request(1);
	GDR::animation_scheduler_begin_frame();
	GDR::AnimationScheduleState interval_state;
	request.lod_interval = 0.5;
	request.playback_time = 2.0;
	CHECK(GDR::animation_scheduler_should_skip(interval_state, request) == GDR::ANIMATION_SCHEDULER_EVALUATE);
	request.playback_time = 2.01;
	CHECK(GDR::animation_scheduler_should_skip(interval_state, request) == GDR::ANIMATION_SCHEDULER_SKIP_INTERVAL);

	// Disabling the scheduler bypasses decisions and clears schedule fields.
	GDR::set_animation_scheduler_mode(GDR::ANIMATION_SCHEDULER_DISABLED);
	GDR::animation_scheduler_begin_frame();
	CHECK(GDR::animation_scheduler_should_skip(interval_state, request) == GDR::ANIMATION_SCHEDULER_EVALUATE);

	GDR::record_animation_skinning_dispatches(3);
	GDR::record_animation_skinning_tasks(5);
	Dictionary stats;
	GDR::animation_scheduler_append_stats(stats);
	CHECK((int64_t)stats["m4_skinning_dispatches_last"] == 3);
	CHECK((int64_t)stats["m4_skinning_dispatches_total"] == 3);
	CHECK((int64_t)stats["m4_skinning_tasks_last"] == 5);
	CHECK((int64_t)stats["m4_skinning_tasks_total"] == 5);
	CHECK(stats.has("diagnostics_enabled"));

	GDR::reset_animation_lod_stats();
	stats.clear();
	GDR::animation_scheduler_append_stats(stats);
	CHECK((int64_t)stats["m4_skinning_dispatches_total"] == 0);
	CHECK((int64_t)stats["m4_skinning_tasks_total"] == 0);
}

TEST_CASE("[GDR] Animation LOD snapshot slots publish visibility and release cleanly") {
	GdrStateGuard guard;

	const RID skeleton = RID::from_uint64(0x5A17C0DEULL);
	const RID other_skeleton = RID::from_uint64(0x5A17C0DFULL);
	const uint32_t slot = GDR::animation_lod_get_or_create_slot(skeleton);
	REQUIRE(slot != UINT32_MAX);
	CHECK(GDR::animation_lod_get_or_create_slot(skeleton) == slot);
	CHECK(GDR::animation_lod_get_slot_handle(slot) != nullptr);
	CHECK(GDR::animation_lod_get_slot_handle(UINT32_MAX) == nullptr);

	uint8_t level = 0;
	CHECK(GDR::get_animation_lod_visibility(slot, level) == GDR::ANIMATION_LOD_VISIBILITY_UNKNOWN);

	const uint32_t slots[2] = { slot, UINT32_MAX };
	const uint8_t levels[2] = { 3, 0 };
	GDR::animation_lod_publish_snapshot(slots, levels, 1, 100);
	CHECK(GDR::get_animation_lod_visibility(slot, level) == GDR::ANIMATION_LOD_VISIBILITY_VISIBLE);
	CHECK(level == 3);

	const uint64_t epoch = GDR::animation_lod_snapshot_epoch();
	CHECK(epoch != 0);
	const void *handle = GDR::animation_lod_get_slot_handle(slot);
	uint8_t snapshot_level = 0;
	CHECK(GDR::animation_lod_read_slot_snapshot(handle, epoch, snapshot_level) == GDR::ANIMATION_LOD_VISIBILITY_VISIBLE);
	CHECK(snapshot_level == 3);
	CHECK(GDR::animation_lod_read_slot_snapshot(nullptr, epoch, snapshot_level) == GDR::ANIMATION_LOD_VISIBILITY_UNKNOWN);

	// A new render frame that does not touch the slot makes it off-screen.
	const uint32_t untouched_frames[1] = { UINT32_MAX };
	GDR::animation_lod_publish_snapshot(untouched_frames, levels, 1, 101);
	CHECK(GDR::get_animation_lod_visibility(slot, level) == GDR::ANIMATION_LOD_VISIBILITY_OFFSCREEN);

	// The invalid slot is ignored; releasing removes the registry entry.
	const uint32_t other_slot = GDR::animation_lod_get_or_create_slot(other_skeleton);
	REQUIRE(other_slot != UINT32_MAX);
	CHECK(other_slot != slot);
	GDR::animation_lod_unregister_skeleton(other_skeleton);
	CHECK(GDR::get_animation_lod_visibility(other_slot, level) == GDR::ANIMATION_LOD_VISIBILITY_UNKNOWN);
	GDR::animation_lod_unregister_skeleton(skeleton);

	GDR::set_animation_lod_diagnostics_enabled(true);
	GDR::reset_animation_lod_stats();
	GDR::record_animation_lod_check();
	GDR::record_animation_lod_fallback(1);
	GDR::record_animation_lod_fallback(3);
	GDR::record_animation_lod_fallback(4);
	GDR::record_animation_lod_due_reason(5);
	GDR::record_gpu_animation_ready_inputs(false, true, 2);
	GDR::record_gpu_lod_reuse_outcome(0);
	GDR::record_gpu_lod_signature_outcome(2);
	const Dictionary stats = GDR::get_animation_lod_stats();
	CHECK(stats.has("checks"));
	CHECK(stats.has("skeleton_known_count"));
	CHECK((int64_t)stats["checks"] == 1);
	CHECK((int64_t)stats["fallback_ineligible"] == 1);
	CHECK((int64_t)stats["fallback_binding"] == 1);
	CHECK((int64_t)stats["fallback_not_ready"] == 1);
	CHECK((int64_t)stats["due_interval"] == 1);
	CHECK((int64_t)stats["gpu_anim_ready_frames"] == 1);
	CHECK((int64_t)stats["gpu_anim_ready_false"] == 1);
	CHECK((int64_t)stats["gpu_lod_reuse_ok"] == 1);
	CHECK((int64_t)stats["gpu_lod_signature_fail_hash"] == 1);
}
