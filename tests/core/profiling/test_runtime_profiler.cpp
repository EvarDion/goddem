#include "tests/test_macros.h"

TEST_FORCE_LINK(test_runtime_profiler)

#ifdef RUNTIME_PROFILER_ENABLED
#include "core/os/os.h"
#include "main/runtime_profiler.h"
#include "scene/main/node.h"

namespace TestRuntimeProfiler {

static void spin_us(uint64_t p_us) {
	uint64_t start = OS::get_singleton()->get_ticks_usec();
	while (OS::get_singleton()->get_ticks_usec() - start < p_us) {
	}
}

static Dictionary find_subsystem_row(const Array &p_rows, const String &p_name) {
	for (int i = 0; i < p_rows.size(); i++) {
		Dictionary row = p_rows[i];
		if (String(row["name"]) == p_name) {
			return row;
		}
	}
	return Dictionary();
}

TEST_CASE("[RuntimeProfiler] Subsystem inclusive/exclusive accounting") {
	RuntimeProfiler *profiler = memnew(RuntimeProfiler);
	CHECK_FALSE(profiler->is_enabled());

	profiler->set_enabled(true);
	CHECK(profiler->is_enabled());

	profiler->begin_frame();
	{
		RuntimeProfileZone(RuntimeProfiler::SUB_FRAME);
		spin_us(100);
		{
			RuntimeProfileZone(RuntimeProfiler::SUB_SCENE_TREE_PROCESS);
			spin_us(300);
		}
		spin_us(100);
	}
	profiler->publish_frame(1000, 900, 0, 0, 0);

	Dictionary blob = profiler->get_frame_profile_blob();
	CHECK(int64_t(blob["frame"]) == 1);
	CHECK(int64_t(blob["frame_time_us"]) == 1000);
	CHECK(String(blob["gpu"]) == "unavailable");

	Dictionary frame_row = find_subsystem_row(blob["subsystems"], "frame");
	REQUIRE_FALSE(frame_row.is_empty());
	Dictionary scene_row = find_subsystem_row(blob["subsystems"], "scene_tree_process");
	REQUIRE_FALSE(scene_row.is_empty());

	int64_t frame_inclusive = int64_t(frame_row["inclusive_us"]);
	int64_t scene_inclusive = int64_t(scene_row["inclusive_us"]);
	int64_t frame_exclusive = int64_t(frame_row["exclusive_us"]);
	CHECK(frame_inclusive >= scene_inclusive);
	CHECK(scene_inclusive >= 300);
	CHECK(frame_exclusive <= frame_inclusive - scene_inclusive + 100);
	// Unattributed time is the frame scope's exclusive time.
	CHECK(int64_t(blob["unattributed_us"]) == frame_exclusive);

	memdelete(profiler);
}

TEST_CASE("[RuntimeProfiler] Node channels, hierarchy rollups and epoch zeroing") {
	RuntimeProfiler *profiler = memnew(RuntimeProfiler);
	profiler->set_enabled(true);

	Node *parent = memnew(Node);
	Node *child = memnew(Node);
	parent->add_child(child);

	profiler->begin_frame();
	{
		RuntimeNodeProfileZone(scope, child, RuntimeProfiler::CHANNEL_PROCESS);
		spin_us(300);
	}
	{
		RuntimeNodeProfileZone(scope, parent, RuntimeProfiler::CHANNEL_PROCESS);
		spin_us(50);
	}
	profiler->publish_frame(1000, 900, 0, 0, 0);

	Dictionary child_stats = profiler->get_node_stats(child);
	int64_t child_us = int64_t(child_stats["process_us"]);
	CHECK(child_us >= 300);
	CHECK(int64_t(child_stats["process_calls"]) == 1);

	Dictionary parent_stats = profiler->get_subtree_stats(parent);
	CHECK(int64_t(parent_stats["process_us"]) >= 50);
	CHECK(int64_t(parent_stats["subtree_process_us"]) >= child_us);
	// Subtree is exactly own + descendants; guard against uninitialized
	// accumulation producing garbage magnitudes.
	CHECK(int64_t(parent_stats["subtree_process_us"]) <= child_us + int64_t(parent_stats["process_us"]) + 500);
	CHECK(int64_t(parent_stats["descendant_count"]) == 1);

	Array top = profiler->get_top_nodes(1, StringName("process"));
	REQUIRE(top.size() == 1);
	CHECK(int64_t(Dictionary(top[0])["id"]) == int64_t(child_stats["id"]));

	// A new frame in which nothing was instrumented must read as zero,
	// not retain the previous frame's measurements.
	profiler->begin_frame();
	profiler->publish_frame(1000, 0, 0, 0, 0);
	Dictionary stale_stats = profiler->get_node_stats(child);
	CHECK(int64_t(stale_stats["process_us"]) == 0);
	CHECK(int64_t(stale_stats["process_calls"]) == 0);

	memdelete(child);
	memdelete(parent);
	memdelete(profiler);
}

TEST_CASE("[RuntimeProfiler] Disabled profiler records nothing") {
	RuntimeProfiler *profiler = memnew(RuntimeProfiler);
	CHECK_FALSE(profiler->is_enabled());

	profiler->begin_frame();
	{
		RuntimeProfileZone(RuntimeProfiler::SUB_FRAME);
		spin_us(100);
	}
	profiler->publish_frame(1000, 900, 0, 0, 0);

	Dictionary blob = profiler->get_frame_profile_blob();
	CHECK(blob["subsystems"].operator Array().is_empty());

	memdelete(profiler);
}

} // namespace TestRuntimeProfiler

#endif // RUNTIME_PROFILER_ENABLED
