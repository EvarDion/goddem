#ifndef GPU_TRANSACTION_PROFILER_H
#define GPU_TRANSACTION_PROFILER_H

// GPU Transaction Profiler.
//
// Frame-level visibility into what the engine submits to the GPU: draws,
// dispatches, buffer/texture uploads, copies, bindings, allocations,
// submissions, barriers, and sampled driver-side recording costs.
//
// Design constraints (see docs/gpu-transaction-profiler.md):
// - Compiled in ONLY when GPU_TRANSACTION_PROFILER_ENABLED is defined
//   (SCons option gpu_profiler=auto|yes|no; auto = on for editor/debug
//   targets, off for release templates unless explicitly forced on).
//   When the macro is absent this header is empty and every GPU_TXN_*
//   macro below expands to nothing: no code, no data, no branches.
// - Bounded memory: two preallocated frame slots (current + last
//   completed). Nothing accumulates across frames; no heap allocation
//   happens on the recording path after construction.
// - Aggregates are always complete; the per-event ring may overflow, in
//   which case per-category dropped counters say so. Callers must check
//   `complete` / overflow fields before trusting detail.
// - No per-event timestamps (clock calls dominate at our event rates).
//   Events carry an implicit sequence number (ring index); coarse
//   timings live in the aggregate driver buckets.
// - Requested bytes are what the RD API was asked to transfer, never
//   claimed PCIe/bus traffic.

#ifdef GPU_TRANSACTION_PROFILER_ENABLED

#include "core/object/object.h"
#include "core/string/string_name.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"

enum class GpuTxnCategory : uint8_t {
	DRAW = 0,
	DRAW_INDEXED,
	DRAW_INDIRECT,
	DRAW_INDEXED_INDIRECT,
	DISPATCH,
	DISPATCH_INDIRECT,
	BUFFER_UPDATE,
	BUFFER_UPDATE_DIRECT,
	TEXTURE_UPDATE,
	BUFFER_ALLOC,
	TEXTURE_ALLOC,
	BUFFER_FREE,
	TEXTURE_FREE,
	COPY_BUFFER,
	COPY_TEXTURE,
	READBACK,
	BIND_PIPELINE,
	BIND_UNIFORM_SETS,
	BIND_VERTEX_BUFFERS,
	BIND_INDEX_BUFFER,
	PUSH_CONSTANTS,
	STATE_CHANGE,
	SUBMIT,
	PRESENT,
	BARRIER,
	SYNC_WAIT,
	COUNT
};

enum class GpuTxnPass : uint8_t {
	UNKNOWN = 0,
	SCENE_UPDATE,
	SKINNING,
	SHADOW,
	MAIN,
	COMPUTE,
	UPLOAD,
	PRESENT,
	COUNT
};

enum class GpuTxnDriverBucket : uint8_t {
	DISPATCH = 0,
	DRAW,
	BUFFER_WRITE,
	SUBMIT,
	GRAPH_EXECUTE,
	BIND_COMPUTE_UNIFORM_SETS,
	BIND_RENDER_UNIFORM_SETS,
	FLUSH_PUSH_CONSTANTS,
	COUNT
};

struct GpuTxnEvent {
	uint32_t seq = 0;
	uint32_t id1 = 0; // Primary resource id (low 32 bits of RID or backend id).
	uint32_t id2 = 0; // Secondary resource id.
	uint32_t a = 0; // Category-specific (vertices/groups x, layer, ...).
	uint32_t b = 0; // Category-specific (instances/groups y, ...).
	uint32_t c = 0; // Category-specific (first index/groups z, ...).
	uint64_t bytes = 0; // Requested bytes for transfer categories.
	uint64_t offset = 0;
	uint8_t category = 0;
	uint8_t pass = 0;
	uint16_t reserved = 0;
};

static constexpr uint32_t GPU_TXN_EVENT_CAPACITY = 8192;
static constexpr uint32_t GPU_TXN_REGISTRY_CAPACITY = 4096;
static constexpr uint32_t GPU_TXN_TOPK = 16;

struct GpuTxnTopEntry {
	uint64_t resource_id = 0;
	uint64_t bytes = 0;
	uint64_t count = 0;
};

struct GpuTxnPassAgg {
	uint64_t draws = 0;
	uint64_t dispatches = 0;
	uint64_t uploads = 0;
	uint64_t upload_bytes = 0;
	uint64_t binds = 0;
};

struct GpuTxnAggregates {
	uint64_t counts[(uint32_t)GpuTxnCategory::COUNT] = {};
	uint64_t bytes[(uint32_t)GpuTxnCategory::COUNT] = {};
	uint64_t dropped[(uint32_t)GpuTxnCategory::COUNT] = {};
	uint64_t vertices = 0;
	uint64_t indices = 0;
	uint64_t instances = 0;
	uint64_t workgroups = 0;
	GpuTxnPassAgg passes[(uint32_t)GpuTxnPass::COUNT] = {};
	GpuTxnTopEntry top_buffer[GPU_TXN_TOPK] = {};
	uint32_t top_buffer_count = 0;
	uint64_t skeleton_upload_calls = 0;
	uint64_t skeleton_upload_bytes = 0;
	uint64_t skeleton_upload_skeletons = 0;
	uint64_t driver_us_est[(uint32_t)GpuTxnDriverBucket::COUNT] = {};
	uint64_t driver_calls_est[(uint32_t)GpuTxnDriverBucket::COUNT] = {};
	uint64_t driver_samples[(uint32_t)GpuTxnDriverBucket::COUNT] = {};
};

struct GpuTxnFrame {
	uint64_t frame_id = 0;
	uint32_t generation = 0;
	bool complete = false;
	GpuTxnAggregates agg;
	GpuTxnEvent events[GPU_TXN_EVENT_CAPACITY];
	uint32_t event_count = 0;
};

struct GpuTxnRegistryEntry {
	uint64_t id = 0; // Full RID id.
	uint32_t type = 0; // 1 = buffer, 2 = texture.
	uint64_t size = 0;
	uint64_t alloc_frame = 0;
};

class GPUTxnProfiler : public Object {
	GDCLASS(GPUTxnProfiler, Object);

	static GPUTxnProfiler *singleton;

	bool _enabled = true;
	bool _detail_enabled = true;
	bool _frozen = false;
	bool _freeze_pending = false;
	uint32_t _event_limit = GPU_TXN_EVENT_CAPACITY;

	GpuTxnFrame _frames[2];
	// Dedicated frozen-frame slot: a captured frame is copied here on the
	// next frame boundary so it stays readable until consumed/cleared,
	// instead of rotating away with the normal two-slot cycle.
	GpuTxnFrame _frozen_frame;
	bool _has_frozen = false;
	int _current = 0;
	int _last = 1;
	uint64_t _frame_counter = 0;
	uint32_t _generation = 0;

	GpuTxnRegistryEntry _registry[GPU_TXN_REGISTRY_CAPACITY];
	uint32_t _registry_cursor = 0;

	String _backend_name = "unknown";
	String _config_label = "unknown";

	static void _bind_methods();

	void _top_buffer_add(uint64_t p_resource_id, uint64_t p_bytes);

public:
	static GPUTxnProfiler *get_singleton() { return singleton; }

	// Pass stack (thread-local). Recording thread only.
	static uint8_t current_pass();
	static void push_pass(uint8_t p_pass);
	static void pop_pass();

	void record(GpuTxnCategory p_category, uint32_t p_id1 = 0, uint32_t p_id2 = 0, uint64_t p_bytes = 0, uint64_t p_offset = 0, uint32_t p_a = 0, uint32_t p_b = 0, uint32_t p_c = 0);
	void record_allocation(uint32_t p_type, uint64_t p_rid, uint64_t p_size);
	void record_free(uint32_t p_type, uint64_t p_rid);
	void record_skeleton_upload(uint64_t p_bytes, uint32_t p_skeleton_count);
	void record_driver_sample(GpuTxnDriverBucket p_bucket, uint64_t p_usec, uint64_t p_scale = 1);

	void begin_frame();
	void end_frame();

	void set_enabled(bool p_enabled);
	bool is_enabled() const { return _enabled; }
	void set_detail_enabled(bool p_enabled);
	void capture_next_frame();
	void clear_frozen();
	void set_event_limit(int32_t p_limit);
	void set_backend_name(const String &p_name);
	void set_config_label(const String &p_label);

	Dictionary get_frame_summary();
	Array get_events(const StringName &p_category, int32_t p_max_count);
	Dictionary get_resource_details(uint64_t p_resource_id);
	String get_frame_snapshot_json(int32_t p_max_events_per_category);

	GPUTxnProfiler();
	~GPUTxnProfiler();
};

struct GpuTxnPassScope {
	GpuTxnPassScope(GpuTxnPass p_pass) { GPUTxnProfiler::push_pass((uint8_t)p_pass); }
	~GpuTxnPassScope() { GPUTxnProfiler::pop_pass(); }
};

// Hot-path macros. When the profiler is compiled out these expand to
// nothing, so hook sites stay clean.
#define GPU_TXN_RECORD(p_cat, p_id1, p_id2, p_bytes, p_off, p_a, p_b, p_c) \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->record(p_cat, p_id1, p_id2, p_bytes, p_off, p_a, p_b, p_c); \
		} \
	} while (0)

#define GPU_TXN_BEGIN_FRAME() \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->begin_frame(); \
		} \
	} while (0)

#define GPU_TXN_END_FRAME() \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->end_frame(); \
		} \
	} while (0)

#define GPU_TXN_ALLOC(p_type, p_rid, p_size) \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->record_allocation(p_type, p_rid, p_size); \
		} \
	} while (0)

#define GPU_TXN_FREE(p_type, p_rid) \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->record_free(p_type, p_rid); \
		} \
	} while (0)

#define GPU_TXN_SKELETON_UPLOAD(p_bytes, p_count) \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->record_skeleton_upload(p_bytes, p_count); \
		} \
	} while (0)

#define GPU_TXN_DRIVER_SAMPLE(p_bucket, p_usec, p_scale) \
	do { \
		GPUTxnProfiler *gpu_txn_p = GPUTxnProfiler::get_singleton(); \
		if (gpu_txn_p) { \
			gpu_txn_p->record_driver_sample(p_bucket, p_usec, p_scale); \
		} \
	} while (0)

#else // GPU_TRANSACTION_PROFILER_ENABLED

#define GPU_TXN_RECORD(p_cat, p_id1, p_id2, p_bytes, p_off, p_a, p_b, p_c)
#define GPU_TXN_BEGIN_FRAME()
#define GPU_TXN_END_FRAME()
#define GPU_TXN_ALLOC(p_type, p_rid, p_size)
#define GPU_TXN_FREE(p_type, p_rid)
#define GPU_TXN_SKELETON_UPLOAD(p_bytes, p_count)
#define GPU_TXN_DRIVER_SAMPLE(p_bucket, p_usec, p_scale)

#endif // GPU_TRANSACTION_PROFILER_ENABLED

#endif // GPU_TRANSACTION_PROFILER_H
