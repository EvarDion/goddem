#pragma once

#include "core/object/object.h"
#include "core/os/mutex.h"
#include "core/templates/local_vector.h"
#include "core/templates/safe_refcount.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"

class Node;

// Lightweight always-on-capable runtime profiler.
//
// Measurements are stored per node instance (channels below) and per engine
// subsystem, stamped with a frame epoch. Only the last completed frame is
// retained: records whose epoch does not match the published epoch read as
// zero, so no per-frame sweep or history buffer is needed. The hot path
// (scope enter/exit) takes no locks and performs no allocation; allocation
// happens only when a snapshot Dictionary is explicitly requested, and when
// a node is registered for the first time.
//
// Instrumentation is opt-in at runtime (ProjectSettings
// "debug/runtime_profiler/enabled") and can be compiled out entirely with
// `scons runtime_profiler=no`, in which case all scope macros are no-ops.
class RuntimeProfiler : public Object {
	GDCLASS(RuntimeProfiler, Object);

	static RuntimeProfiler *singleton;
	static void _bind_methods();

	SafeFlag _enabled{ false };

public:
	enum Channel {
		CHANNEL_PROCESS = 0,
		CHANNEL_PHYSICS_PROCESS,
		CHANNEL_INTERNAL_PROCESS,
		CHANNEL_INTERNAL_PHYSICS_PROCESS,
		CHANNEL_MAX,
	};

	// Subsystem rows. The first entries form the static parent tree used
	// for inclusive/exclusive accounting on the main thread frame.
	enum Subsystem {
		SUB_FRAME = 0,
		SUB_PREPARE,
		SUB_PHYSICS_LOOP,
		SUB_PHYSICS_3D_SYNC,
		SUB_PHYSICS_2D_SYNC,
		SUB_PHYSICS_3D_STEP,
		SUB_PHYSICS_2D_STEP,
		SUB_NAVIGATION,
		SUB_SCENE_TREE_PHYSICS,
		SUB_SCENE_TREE_PROCESS,
		SUB_TIMERS_TWEENS,
		SUB_MESSAGE_QUEUE,
		SUB_RENDERING_SYNC,
		SUB_RENDERING_DRAW_SUBMIT,
		SUB_RENDERING_THREAD,
		SUB_ANIMATION_MIXER,
		SUB_WORKER_TASKS,
		SUB_WORKER_WAIT,
		SUB_SCRIPT_FRAME,
		SUB_AUDIO,
		// Rendering pipeline phases. Appended after SUB_AUDIO on purpose:
		// existing subsystem IDs/names must not shift.
		SUB_RENDERING_RASTERIZER_BEGIN,
		SUB_RENDERING_SCENE_UPDATE,
		SUB_RENDERING_CANVAS_UPDATE,
		SUB_RENDERING_PARTICLES,
		SUB_RENDERING_PROBES,
		SUB_RENDERING_VIEWPORT_DRAW,
		SUB_RENDERING_CANVAS_RENDER_UPDATE,
		SUB_RENDERING_RASTERIZER_END,
		SUB_RENDERING_VISIBILITY_NOTIFIERS,
		SUB_RENDERING_POST_DRAW,
		SUB_RENDERING_GPU_WAIT,
		SUB_RENDERING_UPLOAD,
		SUB_RENDERING_PRESENT,
		// GLES3 skeletal pipeline phases. On web these are the expensive part of
		// viewport draw: transform-feedback skinning and the frame commit.
		SUB_RENDERING_SKINNING,
		SUB_RENDERING_SKELETON_UPLOAD,
		SUB_RENDERING_COMMIT,
		SUB_RENDERING_DIRTY_INSTANCES,
		SUB_RENDERING_INDEXER_OPTIMIZE,
		SUB_RENDERING_INSTANCE_AABB,
		SUB_RENDERING_UPDATE_INSTANCE,
		SUB_RENDERING_UPDATE_INSTANCE_BVH,
		SUB_RENDERING_UPDATE_INSTANCE_PAIR,
		// Fine-grained draw-path attribution (appended; existing IDs unchanged).
		SUB_RENDERING_FILL_RENDER_LIST,
		SUB_RENDERING_FILL_INSTANCE_DATA,
		SUB_RENDERING_RENDER_LIST,
		SUB_RENDERING_DRAW_LIST_END,
		SUB_RENDERING_GRAPH_EXECUTE,
		// Round-2 attribution (appended; existing IDs unchanged).
		SUB_RENDERING_DIRTY_DEPENDENCIES,
		SUB_RENDERING_SKELETON_MIRROR,
		SUB_RENDERING_SKELETON_GPU_UPLOAD,
		SUB_RENDERING_SKELETON_UNIFORM_SET,
		// R5 dirty-instance attribution (appended; existing IDs unchanged).
		SUB_RENDERING_UPDATE_INSTANCE_TRANSFORM,
		SUB_RENDERING_UPDATE_INSTANCE_AABB,
		SUB_RENDERING_UPDATE_INSTANCE_GEOMETRY,
		SUB_RENDERING_UPDATE_INSTANCE_QUANTIZE,
		SUB_RENDERING_UPDATE_INSTANCE_DATA,
		SUB_RENDERING_DIRTY_INSTANCE_REMOVE,
		SUB_RENDERING_DIRTY_INSTANCE_FLAGS,
		// R9 scene-tree process attribution (appended; existing IDs unchanged).
		SUB_SCENE_TREE_PROCESS_GROUPS,
		SUB_SCENE_TREE_FLUSH_TRANSFORMS,
		SUB_SCENE_TREE_SKELETON_UPDATE,
		// R7 animation attribution (appended; existing IDs unchanged).
		SUB_ANIMATION_BLEND_INIT,
		SUB_ANIMATION_BLEND_PRE_PROCESS,
		SUB_ANIMATION_BLEND_CAPTURE,
		SUB_ANIMATION_BLEND_TOTAL_WEIGHT,
		SUB_ANIMATION_BLEND_PROCESS,
		SUB_ANIMATION_BLEND_APPLY,
		SUB_ANIMATION_BLEND_POST_PROCESS,
		// Skeleton update attribution.
		SUB_SKELETON_GLOBAL_POSE,
		SUB_SKELETON_MODIFIERS,
		SUB_SKELETON_SKIN_WRITE,
		SUB_SKELETON_EMIT_UPDATED,
		// GLES3 scene draw loop attribution.
		SUB_GLES3_DRAW_ITERATION,
		SUB_GLES3_DRAW_VERTEX_SETUP,
		SUB_GLES3_DRAW_MATERIAL_BIND,
		SUB_GLES3_DRAW_SHADER_BIND,
		SUB_GLES3_DRAW_UNIFORMS,
		SUB_GLES3_DRAW_SUBMIT,
		SUB_GLES3_UNIFORM_LIGHT_DATA,
		SUB_GLES3_UNIFORM_WORLD_TRANSFORM,
		SUB_GLES3_UNIFORM_COMPRESSED_AABB,
		SUB_GLES3_UNIFORM_INSTANCE_DATA,
		// GDR dirty-instance / scene-cull attribution (appended; existing IDs unchanged).
		SUB_RENDERING_DIRTY_LOOP,
		SUB_RENDERING_DIRTY_RESOURCES,
		SUB_RENDERING_DIRTY_PARALLEL,
		SUB_RENDERING_SCENE_CULL,
		// Script callbacks (C# / GDScript callp): _process, _physics_process, signals, etc.
		// Appended so existing subsystem IDs never shift.
		SUB_SCRIPT_CALLBACKS,
		// VAT passive driver / batch sync attribution (appended; existing IDs unchanged).
		SUB_ANIMATION_PASSIVE_VAT,
		SUB_BONEVAT_QUEUE_GPU,
		SUB_BONEVAT_SYNC_SKELETON,
		SUB_BONEVAT_BATCH_FLUSH,
		SUB_MAX,
	};

	// Per-frame counters (durations alone cannot distinguish "many cheap skinning
	// passes" from "few expensive ones"). Main-thread writes only.
	enum FrameCounter {
		COUNTER_SKINNED_MESH_INSTANCES = 0,
		COUNTER_SKELETON_UPLOADS,
		COUNTER_SKINNING_DISPATCHES,
		COUNTER_MAX,
	};

	static constexpr int MAX_THREAD_SLOTS = 128;
	static constexpr int MAX_SCOPE_DEPTH = 64;

private:
	struct NodeChannelData {
		uint64_t epoch = 0;
		uint64_t total_us = 0;
		uint64_t last_us = 0;
		uint32_t invocations = 0;
	};

	struct NodeRecord {
		int32_t parent_id = -1; // Cached scene-parent profile id, refreshed at snapshot.
		ObjectID instance_id;
		Node *node = nullptr; // Valid only while `alive`.
		int32_t thread_slot = -1;
		uint32_t generation = 1;
		bool alive = false;
		NodeChannelData channels[CHANNEL_MAX];
	};

	struct SubsystemAccum {
		uint64_t epoch = 0;
		uint64_t inclusive_us = 0;
		uint64_t exclusive_us = 0;
		uint32_t invocations = 0;
	};

	struct ScopeFrame {
		int32_t kind = 0; // 0 = subsystem, 1 = node.
		int32_t id = -1;
		int32_t channel = 0;
		uint32_t generation = 0;
		uint64_t start_us = 0;
		uint64_t child_us = 0;
	};

	struct ThreadState {
		ScopeFrame stack[MAX_SCOPE_DEPTH];
		int depth = 0;
		int32_t slot = -1;
	};

	LocalVector<NodeRecord> _node_records;
	LocalVector<int32_t> _free_slots;
	Mutex _registry_mutex;

	SubsystemAccum _subsystem_accums[MAX_THREAD_SLOTS][SUB_MAX];
	// Complete snapshot of the last published frame. The live accumulators are
	// reset lazily when a scope first runs in the next frame, which otherwise
	// hides process-side rows before a script can query the blob mid-frame.
	SubsystemAccum _published_subsystem_accums[MAX_THREAD_SLOTS][SUB_MAX];
	SafeNumeric<int32_t> _next_thread_slot{ 0 };
	uint64_t _thread_ids[MAX_THREAD_SLOTS] = {};

	uint64_t _current_process_epoch = 0;
	uint64_t _published_process_epoch = 0;
	uint64_t _current_physics_epoch = 0;
	uint64_t _published_physics_epoch = 0;

	// True once set_frame_profiling_enabled(true) has been applied to the
	// RenderingServer. Applied lazily from begin_frame() because the
	// RenderingServer may not exist yet when set_enabled() is first called
	// (the singleton is created during Main setup, before the server).
	bool _render_frame_profiling_applied = false;

	uint64_t _last_frame_time_us = 0;
	uint64_t _last_process_us = 0;
	uint64_t _last_physics_us = 0;
	uint64_t _last_navigation_us = 0;
	// Snapshot of SUB_SCRIPT_CALLBACKS inclusive time, taken in publish_frame() while the
	// frame's epoch accumulators are still current (a later frame's script callbacks reset them).
	uint64_t _last_script_us = 0;
	int64_t _last_physics_steps = 0;
	uint32_t _frame_counters[COUNTER_MAX] = {};
	uint32_t _published_counters[COUNTER_MAX] = {};

	bool _subsystem_uses_physics_epoch(int32_t p_subsystem) const;
	uint64_t _current_epoch_for_subsystem(int32_t p_subsystem) const;
	uint64_t _published_epoch_for_subsystem(int32_t p_subsystem) const;
	uint64_t _current_epoch_for_channel(int32_t p_channel) const;
	uint64_t _published_epoch_for_channel(int32_t p_channel) const;

	static ThreadState &_get_thread_state();
	int32_t _assign_thread_slot();

	// Snapshot helpers (main thread, may allocate; never called from hot paths).
	Dictionary _make_node_dict(int32_t p_id, bool p_include_path, const LocalVector<uint64_t> *p_subtree_process, const LocalVector<uint64_t> *p_subtree_physics) const;
	void _compute_subtree_rollups(LocalVector<uint64_t> &r_subtree_process, LocalVector<uint64_t> &r_subtree_physics) const;
	void _collect_node_snapshots(int64_t p_max_nodes, uint64_t p_min_total, bool p_include_path, const LocalVector<uint64_t> &p_subtree_process, const LocalVector<uint64_t> &p_subtree_physics, Array &r_nodes, Dictionary &r_by_class) const;
	void _append_gpu_profile(Dictionary &r_blob) const;
	int32_t _resolve_parent_id(int32_t p_id) const;
	uint64_t _channel_value(int32_t p_id, int32_t p_channel, bool p_last) const;

public:
	static RuntimeProfiler *get_singleton() { return singleton; }

	_FORCE_INLINE_ bool is_enabled() const {
#ifdef RUNTIME_PROFILER_ENABLED
		return _enabled.is_set();
#else
		return false;
#endif
	}
	/// Enables or disables recording and syncs RenderingServer frame profiling
	/// timestamps so GPU-phase data is captured only while enabled.
	/// Side effects: Sets _enabled, updates RenderingServer when available.
	/// Thread safety: Main thread only.
	void set_enabled(bool p_enabled);

	// Hot path. Return false when the scope must not be recorded
	// (disabled, unknown thread slot, or stack overflow).
	bool enter_subsystem(int32_t p_subsystem);
	bool enter_node(int32_t p_id, int32_t p_channel, uint32_t &r_generation);
	void exit_scope();

	// Node registration (cold path, first processed frame only).
	int32_t ensure_node_record(Node *p_node);
	void release_node_record(int32_t p_id, Node *p_expected_node);

	// Per-frame counter, e.g. how many mesh instances went through GLES3
	// transform-feedback skinning this frame. Main thread only.
	void record_frame_counter(int32_t p_counter, uint32_t p_amount = 1);

	// Frame lifecycle, driven from Main::iteration().
	void begin_frame();
	void begin_physics_step();
	void publish_physics_step();
	void publish_frame(uint64_t p_frame_time_us, uint64_t p_process_us, uint64_t p_physics_us, uint64_t p_navigation_us, int64_t p_physics_steps);

	// Snapshot API (allocates; intended to be called on demand, e.g. once
	// per second for logging). Must be called from the main thread.
	/// Builds the full last-frame snapshot dictionary (see implementation for
	/// field layout). Allocates; main thread only.
	Dictionary get_frame_profile_blob(double p_min_total_us = 0.0, int64_t p_max_nodes = 0, bool p_include_path = false);
	/// Returns timing/statistics for one node (or an empty record for null/unregistered nodes).
	Dictionary get_node_stats(Node *p_node);
	/// Returns direct children statistics for p_node.
	Array get_children_stats(Node *p_node);
	/// Returns node statistics plus descendant count.
	Dictionary get_subtree_stats(Node *p_node);
	/// Returns up to p_count nodes ordered by total time in p_channel ("all",
	/// "process", "physics_process", "internal_process", "internal_physics_process").
	Array get_top_nodes(int64_t p_count = 20, const String &p_channel = StringName("all"));
	/// Returns one row per (thread slot, subsystem) with inclusive/exclusive time and invocations.
	Array get_subsystem_stats();
	/// Returns one row per registered thread slot with busy time and invocation totals.
	Array get_thread_stats();

#ifdef GPU_TRANSACTION_PROFILER_ENABLED
	// GPU Transaction Profiler bridge. The profiler has its own singleton
	// (GpuTransactionProfiler), but GodotSharp can only wrap classes present
	// in its generated glue; RuntimeProfiler is in that glue in both forks,
	// so C# reaches the GPU profiler through these forwarding methods.
	// Compiled out with the profiler: in a default release build these
	// methods do not exist at all.
	bool gpu_txn_available() const;
	void gpu_txn_set_enabled(bool p_enabled);
	bool gpu_txn_is_enabled() const;
	void gpu_txn_capture_next_frame();
	void gpu_txn_clear_frozen();
	Dictionary gpu_txn_get_frame_summary();
	Array gpu_txn_get_events(const StringName &p_category, int32_t p_max_count = 1024);
	Dictionary gpu_txn_get_resource_details(uint64_t p_resource_id);
	String gpu_txn_get_snapshot_json(int32_t p_max_events_per_category = 256);
#endif

	RuntimeProfiler();
	~RuntimeProfiler();
};

// RAII scope objects. The constructors are deliberately tiny: when the
// profiler is disabled they only test one atomic flag and never read the
// clock. Include this header in .cpp files only.
class RuntimeProfileScope {
	bool _active = false;

public:
	_FORCE_INLINE_ RuntimeProfileScope(RuntimeProfiler::Subsystem p_subsystem) {
#ifdef RUNTIME_PROFILER_ENABLED
		RuntimeProfiler *profiler = RuntimeProfiler::get_singleton();
		if (profiler != nullptr && profiler->is_enabled()) {
			_active = profiler->enter_subsystem((int32_t)p_subsystem);
		}
#endif
	}
	_FORCE_INLINE_ ~RuntimeProfileScope() {
#ifdef RUNTIME_PROFILER_ENABLED
		if (_active) {
			RuntimeProfiler::get_singleton()->exit_scope();
		}
#endif
	}
	RuntimeProfileScope(const RuntimeProfileScope &) = delete;
	RuntimeProfileScope &operator=(const RuntimeProfileScope &) = delete;
};

// Sequential zones within one function scope, mirroring GodotProfileZoneGrouped:
// begin_subsystem() starts the first zone, switch_to() ends the current zone
// and starts the next, and destruction ends the last one.
class RuntimeProfileGroupedScope {
	bool _active = false;

public:
	_FORCE_INLINE_ RuntimeProfileGroupedScope() = default;
	_FORCE_INLINE_ ~RuntimeProfileGroupedScope() {
		end_now();
	}
	RuntimeProfileGroupedScope(const RuntimeProfileGroupedScope &) = delete;
	RuntimeProfileGroupedScope &operator=(const RuntimeProfileGroupedScope &) = delete;

	_FORCE_INLINE_ void end_now() {
#ifdef RUNTIME_PROFILER_ENABLED
		if (_active) {
			_active = false;
			RuntimeProfiler::get_singleton()->exit_scope();
		}
#endif
	}

	/// Starts the first sequential zone, ending any previously active one.
	_FORCE_INLINE_ void begin_subsystem(RuntimeProfiler::Subsystem p_subsystem) {
#ifdef RUNTIME_PROFILER_ENABLED
		end_now();
		RuntimeProfiler *profiler = RuntimeProfiler::get_singleton();
		if (profiler != nullptr && profiler->is_enabled()) {
			_active = profiler->enter_subsystem((int32_t)p_subsystem);
		}
#endif
	}

	/// Ends the current zone and starts p_subsystem in one step.
	_FORCE_INLINE_ void switch_to(RuntimeProfiler::Subsystem p_subsystem) {
		begin_subsystem(p_subsystem);
	}
};

class RuntimeNodeProfileScope {
	bool _active = false;

public:
	_FORCE_INLINE_ RuntimeNodeProfileScope() = default;
	_FORCE_INLINE_ ~RuntimeNodeProfileScope() {
#ifdef RUNTIME_PROFILER_ENABLED
		if (_active) {
			RuntimeProfiler::get_singleton()->exit_scope();
		}
#endif
	}
	RuntimeNodeProfileScope(const RuntimeNodeProfileScope &) = delete;
	RuntimeNodeProfileScope &operator=(const RuntimeNodeProfileScope &) = delete;

	_FORCE_INLINE_ void begin(Node *p_node, RuntimeProfiler::Channel p_channel) {
#ifdef RUNTIME_PROFILER_ENABLED
		RuntimeProfiler *profiler = RuntimeProfiler::get_singleton();
		if (profiler == nullptr || !profiler->is_enabled()) {
			return;
		}
		int32_t id = profiler->ensure_node_record(p_node);
		if (id < 0) {
			return;
		}
		uint32_t generation = 0;
		_active = profiler->enter_node(id, (int32_t)p_channel, generation);
		(void)generation;
#endif
	}
};

#ifdef RUNTIME_PROFILER_ENABLED
#define RuntimeProfileZone(subsystem) RuntimeProfileScope GD_UNIQUE_NAME(runtime_profile_scope_)(subsystem)
#define RuntimeNodeProfileZone(varname, node, channel) \
	RuntimeNodeProfileScope varname; \
	varname.begin(node, channel)
#else
#define RuntimeProfileZone(subsystem) RuntimeProfileScope GD_UNIQUE_NAME(runtime_profile_scope_)(subsystem)
#define RuntimeNodeProfileZone(varname, node, channel) RuntimeNodeProfileScope varname
#endif
