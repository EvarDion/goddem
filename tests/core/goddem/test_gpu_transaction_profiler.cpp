/**************************************************************************/
/*  test_gpu_transaction_profiler.cpp                                     */
/**************************************************************************/
/* Project Goddem - GPU transaction profiler tests.                        */
/**************************************************************************/

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_gpu_transaction_profiler)

#ifdef GPU_TRANSACTION_PROFILER_ENABLED

#include "core/os/memory.h"
#include "core/string/ustring.h"
#include "main/gpu_transaction_profiler.h"

TEST_CASE("[GoddemCore] GPUTxnProfiler records aggregates, events and frozen frames") {
	GPUTxnProfiler *profiler = GPUTxnProfiler::get_singleton();
	bool owned = false;
	if (profiler == nullptr) {
		profiler = memnew(GPUTxnProfiler);
		owned = true;
	}

	profiler->set_enabled(true);
	profiler->set_detail_enabled(true);
	profiler->clear_frozen();
	profiler->set_event_limit(32);
	profiler->set_backend_name("test-backend");
	profiler->set_config_label("unit");
	profiler->capture_next_frame();

	profiler->begin_frame();
	profiler->push_pass((uint8_t)GpuTxnPass::MAIN);
	CHECK(GPUTxnProfiler::current_pass() == (uint8_t)GpuTxnPass::MAIN);
	profiler->record(GpuTxnCategory::DRAW, 7, 0, 0, 0, 3, 1, 0);
	profiler->record(GpuTxnCategory::BUFFER_UPDATE, 11, 0, 128, 64, 0, 0, 0);
	profiler->record_allocation(1, 0x1234, 256);
	profiler->record_skeleton_upload(512, 2);
	profiler->record_driver_sample(GpuTxnDriverBucket::DISPATCH, 10, 2);
	profiler->pop_pass();
	CHECK(GPUTxnProfiler::current_pass() == (uint8_t)GpuTxnPass::UNKNOWN);
	profiler->end_frame();
	// Advance one boundary so the completed frame is published into the frozen slot.
	profiler->begin_frame();

	const Dictionary summary = profiler->get_frame_summary();
	CHECK(bool(summary["enabled"]));
	CHECK(bool(summary["frozen"]));
	CHECK(String(summary["backend"]) == "test-backend");
	CHECK(String(summary["config"]) == "unit");
	CHECK((int64_t)summary["event_count"] == 3);
	CHECK((int64_t)summary["instances"] == 1);
	CHECK((int64_t)summary["skeleton_upload_calls"] == 1);
	CHECK((int64_t)summary["skeleton_upload_bytes"] == 512);
	CHECK((int64_t)summary["skeleton_upload_skeletons"] == 2);

	const Dictionary counts = summary["counts"];
	CHECK((int64_t)counts["draw"] == 1);
	CHECK((int64_t)counts["buffer_update"] == 1);
	CHECK((int64_t)counts["buffer_alloc"] == 1);
	const Dictionary bytes = summary["bytes"];
	CHECK((int64_t)bytes["buffer_update"] == 128);
	CHECK((int64_t)bytes["buffer_alloc"] == 256);

	const Array events = profiler->get_events(StringName("draw"), 8);
	REQUIRE(events.size() == 1);
	const Dictionary event = events[0];
	CHECK((int64_t)event["a"] == 3);
	CHECK((int64_t)event["b"] == 1);
	CHECK(String(event["pass"]) == "main");

	const Dictionary details = profiler->get_resource_details(0x1234);
	CHECK(bool(details["found"]));
	CHECK(String(details["type"]) == "buffer");
	CHECK((int64_t)details["size"] == 256);

	const String json = profiler->get_frame_snapshot_json(4);
	CHECK(json.find("test-backend") != -1);
	CHECK(json.find("events") != -1);

	// Disabled profiling drops record/event traffic without affecting the frozen frame.
	profiler->set_enabled(false);
	profiler->begin_frame();
	profiler->record(GpuTxnCategory::DRAW, 1, 1, 0, 0, 1, 1, 0);
	profiler->end_frame();
	const Dictionary preserved = profiler->get_frame_summary();
	CHECK(bool(preserved["frozen"]));
	CHECK((int64_t)preserved["event_count"] == 3);

	profiler->set_enabled(true);
	profiler->clear_frozen();
	profiler->set_event_limit(-5);
	profiler->begin_frame();
	profiler->record(GpuTxnCategory::DISPATCH, 1, 0, 0, 0, 2, 3, 4);
	profiler->end_frame();
	profiler->begin_frame();
	const Dictionary next = profiler->get_frame_summary();
	CHECK_FALSE(bool(next["frozen"]));
	CHECK((int64_t)next["workgroups"] == 24);
	CHECK((int64_t)next["event_limit"] == 0);

	if (owned) {
		memdelete(profiler);
	}
}

#else

TEST_CASE("[GoddemCore] GPUTxnProfiler is compiled out in this configuration") {
	// Nothing to test: the profiler macro expands to nothing when gated off.
	CHECK(true);
}

#endif // GPU_TRANSACTION_PROFILER_ENABLED
