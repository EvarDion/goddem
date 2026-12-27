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

// Recorded GPU transaction kinds. Used as aggregate/event indices; append new
// categories before COUNT so existing ids stay stable.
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

// Logical render pass attribution pushed/popped by rendering code on the
// recording thread (thread-local stack, see GpuTxnPassScope).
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

// Coarse driver-side recording cost buckets sampled by backends.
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

// One optional detail-ring event record (fixed layout, no timestamps). See
// GpuTxnEvent field comments for category-specific meaning of a/b/c.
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

// Top-N buffer upload aggregate entry (largest cumulative requested bytes).
struct GpuTxnTopEntry {
	uint64_t resource_id = 0;
	uint64_t bytes = 0;
	uint64_t count = 0;
};

// Per-pass aggregate counters for one frame.
struct GpuTxnPassAgg {
	uint64_t draws = 0;
	uint64_t dispatches = 0;
	uint64_t uploads = 0;
	uint64_t upload_bytes = 0;
	uint64_t binds = 0;
};

// Always-complete per-frame aggregate block mirrored in each of the two frame
// slots; see the class documentation for overflow/limitation semantics.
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

// One complete frame slot (preallocated; never heap-allocated per frame).
struct GpuTxnFrame {
	uint64_t frame_id = 0;
	uint32_t generation = 0;
	bool complete = false;
	GpuTxnAggregates agg;
	GpuTxnEvent events[GPU_TXN_EVENT_CAPACITY];
	uint32_t event_count = 0;
};

// Bounded best-effort live-resource registry entry used by
// get_resource_details().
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

	// Adds/updates p_resource_id in the frame's top-buffer-upload table,
	// replacing the smallest entry when full and p_bytes is larger.
	void _top_buffer_add(uint64_t p_resource_id, uint64_t p_bytes);

public:
	static GPUTxnProfiler *get_singleton() { return singleton; }

	// Pass stack (thread-local). Recording thread only.
	static uint8_t current_pass();
	static void push_pass(uint8_t p_pass);
	static void pop_pass();

	/**
	 * Records one GPU transaction event.
	 * Purpose: Hot-path single entry point for all GPU_TXN_* macros. Updates
	 * aggregates unconditionally (when enabled) and appends an event if detail
	 * recording is enabled and the ring has room.
	 * Parameters: p_category - transaction kind; p_id1/p_id2 - resource ids
	 * (low 32 bits of RID or backend id); p_bytes - requested transfer bytes;
	 * p_offset - transfer offset; p_a/p_b/p_c - category-specific geometry or
	 * binding values (see GpuTxnEvent).
	 * Side effects: Mutates the current frame slot; no locks or allocation.
	 * Thread safety: Recording thread only (single render thread).
	 * Performance: O(1) branch/switch; top-N update is O(GPU_TXN_TOPK).
	 * Limitations: Detail events drop past _event_limit and increment dropped.
	 */
	void record(GpuTxnCategory p_category, uint32_t p_id1 = 0, uint32_t p_id2 = 0, uint64_t p_bytes = 0, uint64_t p_offset = 0, uint32_t p_a = 0, uint32_t p_b = 0, uint32_t p_c = 0);

	/**
	 * Records a resource allocation and registers it for lookup.
	 * Parameters: p_type - 1 = buffer, 2 = texture; p_rid - full RID id (0 is
	 * recorded but not registered); p_size - requested bytes.
	 * Side effects: Also emits the corresponding ALLOC transaction event.
	 * Thread safety: Recording thread only.
	 * Performance: O(1) with bounded open-addressing/ring replacement.
	 */
	void record_allocation(uint32_t p_type, uint64_t p_rid, uint64_t p_size);

	/**
	 * Records a resource free and removes it from the lookup registry.
	 * Thread safety: Recording thread only.
	 * Performance: O(GPU_TXN_REGISTRY_CAPACITY) scan.
	 */
	void record_free(uint32_t p_type, uint64_t p_rid);

	/**
	 * Records a skeleton atlas/xform upload summary for the current frame.
	 * Thread safety: Recording thread only. Performance: O(1).
	 */
	void record_skeleton_upload(uint64_t p_bytes, uint32_t p_skeleton_count);

	/**
	 * Accumulates one sampled driver-side cost estimate into its bucket.
	 * Parameters: p_bucket - driver bucket; p_usec - sampled microseconds;
	 * p_scale - number of unobserved calls represented by the sample.
	 * Thread safety: Recording thread only. Performance: O(1).
	 */
	void record_driver_sample(GpuTxnDriverBucket p_bucket, uint64_t p_usec, uint64_t p_scale = 1);

	// Begins a new frame slot, preserving a just-captured frozen frame; must be
	// called at frame start on the recording thread.
	void begin_frame();
	// Marks the current frame complete and bumps its generation; must be called
	// at frame end on the recording thread.
	void end_frame();

	/**
	 * Enables/disables recording. When disabled, record() and the other record_*
	 * helpers return immediately and leave aggregates untouched.
	 */
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return _enabled; }
	// Enables/disables detail-ring event capture; aggregates are always recorded.
	void set_detail_enabled(bool p_enabled);
	// Requests that the next complete frame be preserved in the frozen slot.
	void capture_next_frame();
	// Releases the frozen-frame slot and resumes normal two-slot rotation.
	void clear_frozen();
	// Clamps the per-frame detail event cap to [0, GPU_TXN_EVENT_CAPACITY].
	void set_event_limit(int32_t p_limit);
	// Sets the backend/config labels exported in summaries (empty values ignored).
	void set_backend_name(const String &p_name);
	void set_config_label(const String &p_label);

	/**
	 * Returns a Dictionary summary of the last completed (or frozen) frame.
	 * Returns: Aggregates, counts, bytes, dropped/overflow totals, pass rows,
	 * top buffer updates, skeleton upload totals, driver buckets and explicit
	 * limitation strings. Allocates; intended for on-demand tooling.
	 * Thread safety: Call from the main/recording thread with frame updates
	 * quiesced; uses a best-effort generation check.
	 * Limitations: GPU execution timestamps are not wired in this build;
	 * `complete` is false when the detail ring overflowed.
	 */
	Dictionary get_frame_summary();

	/**
	 * Returns detail events for one category (or all when p_category is
	 * "all"/empty), up to p_max_count entries.
	 * Side effects: Allocates an Array of Dictionaries; invalid categories
	 * return an empty array. Thread safety: Snapshot API, same rules as
	 * get_frame_summary().
	 */
	Array get_events(const StringName &p_category, int32_t p_max_count);

	/**
	 * Looks up a live resource in the bounded allocation registry.
	 * Returns: Dictionary with found/type/size/alloc_frame fields (found=false
	 * when the RID was freed, evicted or never recorded).
	 */
	Dictionary get_resource_details(uint64_t p_resource_id);

	/**
	 * Serializes get_frame_summary() plus per-category detail events into JSON.
	 * Parameters: p_max_events_per_category - per-category event cap (default
	 * 256 when <= 0). Allocates; on-demand tooling path.
	 */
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
