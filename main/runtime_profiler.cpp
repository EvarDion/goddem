#include "runtime_profiler.h"

#ifdef GPU_TRANSACTION_PROFILER_ENABLED
#include "gpu_transaction_profiler.h"
#endif

#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/thread.h"
#include "core/templates/hash_map.h"
#include "scene/main/node.h"
#include "servers/rendering/rendering_server.h"

#include <algorithm>

RuntimeProfiler *RuntimeProfiler::singleton = nullptr;

static const char *subsystem_names[RuntimeProfiler::SUB_MAX] = {
	"frame",
	"prepare",
	"physics_loop",
	"physics_server_3d_sync",
	"physics_server_2d_sync",
	"physics_server_3d_step",
	"physics_server_2d_step",
	"navigation",
	"scene_tree_physics",
	"scene_tree_process",
	"timers_tweens",
	"message_queue",
	"rendering_sync",
	"rendering_draw_submit",
	"rendering_thread",
	"animation_mixer",
	"worker_tasks",
	"worker_wait",
	"script_frame",
	"audio",
	"rendering_rasterizer_begin",
	"rendering_scene_update",
	"rendering_canvas_update",
	"rendering_particles",
	"rendering_probes",
	"rendering_viewport_draw",
	"rendering_canvas_render_update",
	"rendering_rasterizer_end",
	"rendering_visibility_notifiers",
	"rendering_post_draw",
	"rendering_gpu_wait",
	"rendering_upload",
	"rendering_present",
	"rendering_skinning",
	"rendering_skeleton_upload",
	"rendering_commit",
	"rendering_dirty_instances",
	"rendering_indexer_optimize",
	"rendering_instance_aabb",
	"rendering_update_instance",
	"rendering_update_instance_bvh",
	"rendering_update_instance_pair",
	"rendering_fill_render_list",
	"rendering_fill_instance_data",
	"rendering_render_list",
	"rendering_draw_list_end",
	"rendering_graph_execute",
	"rendering_dirty_dependencies",
	"rendering_skeleton_mirror",
	"rendering_skeleton_gpu_upload",
	"rendering_skeleton_uniform_set",
	"rendering_update_instance_transform",
	"rendering_update_instance_aabb",
	"rendering_update_instance_geometry",
	"rendering_update_instance_quantize",
	"rendering_update_instance_data",
	"rendering_dirty_instance_remove",
	"rendering_dirty_instance_flags",
	"scene_tree_process_groups",
	"scene_tree_flush_transforms",
	"scene_tree_skeleton_update",
	"animation_blend_init",
	"animation_blend_pre_process",
	"animation_blend_capture",
	"animation_blend_total_weight",
	"animation_blend_process",
	"animation_blend_apply",
	"animation_blend_post_process",
	"skeleton_global_pose",
	"skeleton_modifiers",
	"skeleton_skin_write",
	"skeleton_emit_updated",
	"gles3_draw_iteration",
	"gles3_draw_vertex_setup",
	"gles3_draw_material_bind",
	"gles3_draw_shader_bind",
	"gles3_draw_uniforms",
	"gles3_draw_submit",
	"gles3_uniform_light_data",
	"gles3_uniform_world_transform",
	"gles3_uniform_compressed_aabb",
	"gles3_uniform_instance_data",
	"rendering_dirty_loop",
	"rendering_dirty_resources",
	"rendering_dirty_parallel",
	"rendering_scene_cull",
	"script_callbacks",
	"animation_passive_vat",
	"bonevat_queue_gpu",
	"bonevat_sync_skeleton",
	"bonevat_batch_flush",
};

// Static display hierarchy. Runtime exclusive accounting always uses the
// actual scope stack, not this table.
static const int32_t subsystem_parents[RuntimeProfiler::SUB_MAX] = {
	-1, // frame
	RuntimeProfiler::SUB_FRAME, // prepare
	RuntimeProfiler::SUB_FRAME, // physics_loop
	RuntimeProfiler::SUB_PHYSICS_LOOP, // physics_server_3d_sync
	RuntimeProfiler::SUB_PHYSICS_LOOP, // physics_server_2d_sync
	RuntimeProfiler::SUB_PHYSICS_LOOP, // physics_server_3d_step
	RuntimeProfiler::SUB_PHYSICS_LOOP, // physics_server_2d_step
	RuntimeProfiler::SUB_FRAME, // navigation
	RuntimeProfiler::SUB_PHYSICS_LOOP, // scene_tree_physics
	RuntimeProfiler::SUB_FRAME, // scene_tree_process
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // timers_tweens
	RuntimeProfiler::SUB_FRAME, // message_queue
	RuntimeProfiler::SUB_FRAME, // rendering_sync
	RuntimeProfiler::SUB_FRAME, // rendering_draw_submit
	RuntimeProfiler::SUB_FRAME, // rendering_thread
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // animation_mixer
	-1, // worker_tasks
	-1, // worker_wait
	RuntimeProfiler::SUB_FRAME, // script_frame
	RuntimeProfiler::SUB_FRAME, // audio
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_rasterizer_begin
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_scene_update
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_canvas_update
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_particles
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_probes
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_viewport_draw
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_canvas_render_update
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_rasterizer_end
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_visibility_notifiers
	RuntimeProfiler::SUB_RENDERING_THREAD, // rendering_post_draw
	RuntimeProfiler::SUB_RENDERING_RASTERIZER_BEGIN, // rendering_gpu_wait
	RuntimeProfiler::SUB_RENDERING_RASTERIZER_END, // rendering_upload
	RuntimeProfiler::SUB_RENDERING_RASTERIZER_END, // rendering_present
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // rendering_skinning
	RuntimeProfiler::SUB_RENDERING_SCENE_UPDATE, // rendering_skeleton_upload
	RuntimeProfiler::SUB_RENDERING_RASTERIZER_END, // rendering_commit
	RuntimeProfiler::SUB_RENDERING_SCENE_UPDATE, // rendering_dirty_instances
	RuntimeProfiler::SUB_RENDERING_SCENE_UPDATE, // rendering_indexer_optimize
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_instance_aabb
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_update_instance
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_bvh
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_pair
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // rendering_fill_render_list
	RuntimeProfiler::SUB_RENDERING_FILL_RENDER_LIST, // rendering_fill_instance_data
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // rendering_render_list
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // rendering_draw_list_end
	RuntimeProfiler::SUB_RENDERING_RASTERIZER_END, // rendering_graph_execute
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_dependencies
	RuntimeProfiler::SUB_RENDERING_SKELETON_UPLOAD, // rendering_skeleton_mirror
	RuntimeProfiler::SUB_RENDERING_SKELETON_UPLOAD, // rendering_skeleton_gpu_upload
	RuntimeProfiler::SUB_RENDERING_SKELETON_UPLOAD, // rendering_skeleton_uniform_set
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_transform
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_aabb
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_geometry
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_quantize
	RuntimeProfiler::SUB_RENDERING_UPDATE_INSTANCE, // rendering_update_instance_data
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_instance_remove
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_instance_flags
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // scene_tree_process_groups
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // scene_tree_flush_transforms
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // scene_tree_skeleton_update
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_init
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_pre_process
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_capture
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_total_weight
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_process
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_apply
	RuntimeProfiler::SUB_ANIMATION_MIXER, // animation_blend_post_process
	RuntimeProfiler::SUB_SCENE_TREE_SKELETON_UPDATE, // skeleton_global_pose
	RuntimeProfiler::SUB_SCENE_TREE_SKELETON_UPDATE, // skeleton_modifiers
	RuntimeProfiler::SUB_SCENE_TREE_SKELETON_UPDATE, // skeleton_skin_write
	RuntimeProfiler::SUB_SCENE_TREE_SKELETON_UPDATE, // skeleton_emit_updated
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // gles3_draw_iteration
	RuntimeProfiler::SUB_GLES3_DRAW_ITERATION, // gles3_draw_vertex_setup
	RuntimeProfiler::SUB_GLES3_DRAW_ITERATION, // gles3_draw_material_bind
	RuntimeProfiler::SUB_GLES3_DRAW_ITERATION, // gles3_draw_shader_bind
	RuntimeProfiler::SUB_GLES3_DRAW_ITERATION, // gles3_draw_uniforms
	RuntimeProfiler::SUB_GLES3_DRAW_ITERATION, // gles3_draw_submit
	RuntimeProfiler::SUB_GLES3_DRAW_UNIFORMS, // gles3_uniform_light_data
	RuntimeProfiler::SUB_GLES3_DRAW_UNIFORMS, // gles3_uniform_world_transform
	RuntimeProfiler::SUB_GLES3_DRAW_UNIFORMS, // gles3_uniform_compressed_aabb
	RuntimeProfiler::SUB_GLES3_DRAW_UNIFORMS, // gles3_uniform_instance_data
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_loop
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_resources
	RuntimeProfiler::SUB_RENDERING_DIRTY_INSTANCES, // rendering_dirty_parallel
	RuntimeProfiler::SUB_RENDERING_VIEWPORT_DRAW, // rendering_scene_cull
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // script_callbacks
	RuntimeProfiler::SUB_SCENE_TREE_PROCESS, // animation_passive_vat
	RuntimeProfiler::SUB_ANIMATION_PASSIVE_VAT, // bonevat_queue_gpu
	RuntimeProfiler::SUB_BONEVAT_QUEUE_GPU, // bonevat_sync_skeleton
	RuntimeProfiler::SUB_RENDERING_DRAW_SUBMIT, // bonevat_batch_flush
};

void RuntimeProfiler::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_frame_profile_blob", "min_total_us", "max_nodes", "include_path"), &RuntimeProfiler::get_frame_profile_blob, DEFVAL(0.0), DEFVAL(0), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_node_stats", "node"), &RuntimeProfiler::get_node_stats);
	ClassDB::bind_method(D_METHOD("get_children_stats", "node"), &RuntimeProfiler::get_children_stats);
	ClassDB::bind_method(D_METHOD("get_subtree_stats", "node"), &RuntimeProfiler::get_subtree_stats);
	ClassDB::bind_method(D_METHOD("get_top_nodes", "count", "channel"), &RuntimeProfiler::get_top_nodes, DEFVAL(20), DEFVAL(StringName("all")));
	ClassDB::bind_method(D_METHOD("get_subsystem_stats"), &RuntimeProfiler::get_subsystem_stats);
	ClassDB::bind_method(D_METHOD("get_thread_stats"), &RuntimeProfiler::get_thread_stats);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &RuntimeProfiler::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &RuntimeProfiler::is_enabled);
#ifdef GPU_TRANSACTION_PROFILER_ENABLED
	ClassDB::bind_method(D_METHOD("gpu_txn_available"), &RuntimeProfiler::gpu_txn_available);
	ClassDB::bind_method(D_METHOD("gpu_txn_set_enabled", "enabled"), &RuntimeProfiler::gpu_txn_set_enabled);
	ClassDB::bind_method(D_METHOD("gpu_txn_is_enabled"), &RuntimeProfiler::gpu_txn_is_enabled);
	ClassDB::bind_method(D_METHOD("gpu_txn_capture_next_frame"), &RuntimeProfiler::gpu_txn_capture_next_frame);
	ClassDB::bind_method(D_METHOD("gpu_txn_clear_frozen"), &RuntimeProfiler::gpu_txn_clear_frozen);
	ClassDB::bind_method(D_METHOD("gpu_txn_get_frame_summary"), &RuntimeProfiler::gpu_txn_get_frame_summary);
	ClassDB::bind_method(D_METHOD("gpu_txn_get_events", "category", "max_count"), &RuntimeProfiler::gpu_txn_get_events, DEFVAL(1024));
	ClassDB::bind_method(D_METHOD("gpu_txn_get_resource_details", "resource_id"), &RuntimeProfiler::gpu_txn_get_resource_details);
	ClassDB::bind_method(D_METHOD("gpu_txn_get_snapshot_json", "max_events_per_category"), &RuntimeProfiler::gpu_txn_get_snapshot_json, DEFVAL(256));
#endif
}

#ifdef GPU_TRANSACTION_PROFILER_ENABLED
bool RuntimeProfiler::gpu_txn_available() const {
	return GPUTxnProfiler::get_singleton() != nullptr;
}

void RuntimeProfiler::gpu_txn_set_enabled(bool p_enabled) {
	if (GPUTxnProfiler *p = GPUTxnProfiler::get_singleton()) {
		p->set_enabled(p_enabled);
	}
}

bool RuntimeProfiler::gpu_txn_is_enabled() const {
	GPUTxnProfiler *p = GPUTxnProfiler::get_singleton();
	return p != nullptr && p->is_enabled();
}

void RuntimeProfiler::gpu_txn_capture_next_frame() {
	if (GPUTxnProfiler *p = GPUTxnProfiler::get_singleton()) {
		p->capture_next_frame();
	}
}

void RuntimeProfiler::gpu_txn_clear_frozen() {
	if (GPUTxnProfiler *p = GPUTxnProfiler::get_singleton()) {
		p->clear_frozen();
	}
}

Dictionary RuntimeProfiler::gpu_txn_get_frame_summary() {
	GPUTxnProfiler *p = GPUTxnProfiler::get_singleton();
	return p != nullptr ? p->get_frame_summary() : Dictionary();
}

Array RuntimeProfiler::gpu_txn_get_events(const StringName &p_category, int32_t p_max_count) {
	GPUTxnProfiler *p = GPUTxnProfiler::get_singleton();
	return p != nullptr ? p->get_events(p_category, p_max_count) : Array();
}

Dictionary RuntimeProfiler::gpu_txn_get_resource_details(uint64_t p_resource_id) {
	GPUTxnProfiler *p = GPUTxnProfiler::get_singleton();
	return p != nullptr ? p->get_resource_details(p_resource_id) : Dictionary();
}

String RuntimeProfiler::gpu_txn_get_snapshot_json(int32_t p_max_events_per_category) {
	GPUTxnProfiler *p = GPUTxnProfiler::get_singleton();
	return p != nullptr ? p->get_frame_snapshot_json(p_max_events_per_category) : String();
}
#endif

bool RuntimeProfiler::_subsystem_uses_physics_epoch(int32_t p_subsystem) const {
	return p_subsystem == SUB_PHYSICS_LOOP || p_subsystem == SUB_PHYSICS_3D_SYNC || p_subsystem == SUB_PHYSICS_2D_SYNC || p_subsystem == SUB_PHYSICS_3D_STEP || p_subsystem == SUB_PHYSICS_2D_STEP || p_subsystem == SUB_SCENE_TREE_PHYSICS;
}

uint64_t RuntimeProfiler::_current_epoch_for_subsystem(int32_t p_subsystem) const {
	return _subsystem_uses_physics_epoch(p_subsystem) ? _current_physics_epoch : _current_process_epoch;
}

uint64_t RuntimeProfiler::_published_epoch_for_subsystem(int32_t p_subsystem) const {
	return _subsystem_uses_physics_epoch(p_subsystem) ? _published_physics_epoch : _published_process_epoch;
}

uint64_t RuntimeProfiler::_current_epoch_for_channel(int32_t p_channel) const {
	return (p_channel == CHANNEL_PHYSICS_PROCESS || p_channel == CHANNEL_INTERNAL_PHYSICS_PROCESS) ? _current_physics_epoch : _current_process_epoch;
}

uint64_t RuntimeProfiler::_published_epoch_for_channel(int32_t p_channel) const {
	return (p_channel == CHANNEL_PHYSICS_PROCESS || p_channel == CHANNEL_INTERNAL_PHYSICS_PROCESS) ? _published_physics_epoch : _published_process_epoch;
}

RuntimeProfiler::ThreadState &RuntimeProfiler::_get_thread_state() {
	static thread_local ThreadState state;
	if (state.slot == -1 && singleton != nullptr) {
		state.slot = singleton->_assign_thread_slot();
	}
	return state;
}

int32_t RuntimeProfiler::_assign_thread_slot() {
	int32_t slot = _next_thread_slot.postincrement();
	if (slot < 0 || slot >= MAX_THREAD_SLOTS) {
		return -1;
	}
	_thread_ids[slot] = Thread::get_caller_id();
	return slot;
}

void RuntimeProfiler::set_enabled(bool p_enabled) {
	_enabled.set_to(p_enabled);
	// Frame-profile timestamps (RENDER_TIMESTAMP areas with CPU+GPU times)
	// are the only source of GPU-phase data, so capture follows this flag.
	// The RenderingServer may not exist yet (initial project-setting enable
	// happens during Main setup); begin_frame() applies it lazily then.
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		rs->set_frame_profiling_enabled(p_enabled);
		_render_frame_profiling_applied = p_enabled;
	}
}

bool RuntimeProfiler::enter_subsystem(int32_t p_subsystem) {
	if (p_subsystem < 0 || p_subsystem >= SUB_MAX) {
		return false;
	}
	ThreadState &state = _get_thread_state();
	if (state.slot < 0 || state.depth >= MAX_SCOPE_DEPTH) {
		return false;
	}
	ScopeFrame &frame = state.stack[state.depth++];
	frame.kind = 0;
	frame.id = p_subsystem;
	frame.channel = 0;
	frame.generation = 0;
	frame.start_us = OS::get_singleton()->get_ticks_usec();
	frame.child_us = 0;
	return true;
}

bool RuntimeProfiler::enter_node(int32_t p_id, int32_t p_channel, uint32_t &r_generation) {
	if (p_id < 0 || p_id >= (int32_t)_node_records.size() || p_channel < 0 || p_channel >= CHANNEL_MAX) {
		return false;
	}
	const NodeRecord &record = _node_records[p_id];
	if (!record.alive) {
		return false;
	}
	r_generation = record.generation;
	ThreadState &state = _get_thread_state();
	if (state.slot < 0 || state.depth >= MAX_SCOPE_DEPTH) {
		return false;
	}
	ScopeFrame &frame = state.stack[state.depth++];
	frame.kind = 1;
	frame.id = p_id;
	frame.channel = p_channel;
	frame.generation = r_generation;
	frame.start_us = OS::get_singleton()->get_ticks_usec();
	frame.child_us = 0;
	return true;
}

void RuntimeProfiler::exit_scope() {
	ThreadState &state = _get_thread_state();
	if (state.depth <= 0) {
		return;
	}
	ScopeFrame frame = state.stack[--state.depth];
	uint64_t duration = OS::get_singleton()->get_ticks_usec() - frame.start_us;
	if (state.depth > 0) {
		state.stack[state.depth - 1].child_us += duration;
	}
	if (state.slot < 0) {
		return;
	}
	if (frame.kind == 0) {
		SubsystemAccum &accum = _subsystem_accums[state.slot][frame.id];
		uint64_t epoch = _current_epoch_for_subsystem(frame.id);
		if (accum.epoch != epoch) {
			accum = SubsystemAccum();
			accum.epoch = epoch;
		}
		accum.inclusive_us += duration;
		accum.exclusive_us += duration >= frame.child_us ? duration - frame.child_us : 0;
		accum.invocations++;
	} else {
		if (frame.id < 0 || frame.id >= (int32_t)_node_records.size()) {
			return;
		}
		NodeRecord &record = _node_records[frame.id];
		if (!record.alive || record.generation != frame.generation) {
			return;
		}
		NodeChannelData &channel = record.channels[frame.channel];
		uint64_t epoch = _current_epoch_for_channel(frame.channel);
		if (channel.epoch != epoch) {
			channel = NodeChannelData();
			channel.epoch = epoch;
		}
		channel.total_us += duration;
		channel.last_us = duration;
		channel.invocations++;
		record.thread_slot = state.slot;
	}
}

int32_t RuntimeProfiler::ensure_node_record(Node *p_node) {
	if (p_node == nullptr) {
		return -1;
	}
	int32_t existing = p_node->get_runtime_profile_id();
	if (existing >= 0 && existing < (int32_t)_node_records.size() && _node_records[existing].alive && _node_records[existing].node == p_node) {
		return existing;
	}
	MutexLock lock(_registry_mutex);
	existing = p_node->get_runtime_profile_id();
	if (existing >= 0 && existing < (int32_t)_node_records.size() && _node_records[existing].alive && _node_records[existing].node == p_node) {
		return existing;
	}
	int32_t id;
	if (!_free_slots.is_empty()) {
		id = _free_slots[_free_slots.size() - 1];
		_free_slots.resize(_free_slots.size() - 1);
	} else {
		id = (int32_t)_node_records.size();
		_node_records.push_back(NodeRecord());
	}
	NodeRecord &record = _node_records[id];
	uint32_t generation = record.generation; // Bumped on release; preserved so stale scopes cannot match a reused slot.
	record = NodeRecord();
	record.generation = generation;
	record.instance_id = p_node->get_instance_id();
	record.node = p_node;
	record.thread_slot = _get_thread_state().slot;
	record.alive = true;
	p_node->set_runtime_profile_id(id);
	return id;
}

void RuntimeProfiler::release_node_record(int32_t p_id, Node *p_expected_node) {
	if (p_id < 0) {
		return;
	}
	MutexLock lock(_registry_mutex);
	if (p_id >= (int32_t)_node_records.size()) {
		return;
	}
	NodeRecord &record = _node_records[p_id];
	if (!record.alive || (p_expected_node != nullptr && record.node != p_expected_node)) {
		return;
	}
	record.alive = false;
	record.node = nullptr;
	record.instance_id = ObjectID();
	record.parent_id = -1;
	record.thread_slot = -1;
	record.generation++;
	_free_slots.push_back(p_id);
}

void RuntimeProfiler::record_frame_counter(int32_t p_counter, uint32_t p_amount) {
	if (p_counter < 0 || p_counter >= COUNTER_MAX) {
		return;
	}
	_frame_counters[p_counter] += p_amount;
}

void RuntimeProfiler::begin_frame() {
	_current_process_epoch++;
	for (int i = 0; i < COUNTER_MAX; i++) {
		_frame_counters[i] = 0;
	}
	if (_enabled.is_set() && !_render_frame_profiling_applied) {
		RenderingServer *rs = RenderingServer::get_singleton();
		if (rs != nullptr) {
			rs->set_frame_profiling_enabled(true);
			_render_frame_profiling_applied = true;
		}
	}
}

void RuntimeProfiler::begin_physics_step() {
	_current_physics_epoch++;
}

void RuntimeProfiler::publish_physics_step() {
	_published_physics_epoch = _current_physics_epoch;
}

void RuntimeProfiler::publish_frame(uint64_t p_frame_time_us, uint64_t p_process_us, uint64_t p_physics_us, uint64_t p_navigation_us, int64_t p_physics_steps) {
	_last_frame_time_us = p_frame_time_us;
	_last_process_us = p_process_us;
	_last_physics_us = p_physics_us;
	_last_navigation_us = p_navigation_us;
	_last_physics_steps = p_physics_steps;
	// Snapshot script callback time now: the accumulators are reset by the next frame's
	// script callbacks before the blob for this frame is read.
	uint64_t script_us = 0;
	for (int32_t slot = 0; slot < MAX_THREAD_SLOTS; slot++) {
		const SubsystemAccum &accum = _subsystem_accums[slot][SUB_SCRIPT_CALLBACKS];
		if (accum.epoch == _current_process_epoch) {
			script_us += accum.inclusive_us;
		}
	}
	_last_script_us = script_us;
	for (int i = 0; i < COUNTER_MAX; i++) {
		_published_counters[i] = _frame_counters[i];
	}
	// Publish a complete subsystem snapshot before the next frame starts
	// overwriting the live per-scope accumulators.
	for (int32_t slot = 0; slot < MAX_THREAD_SLOTS; slot++) {
		for (int32_t sub = 0; sub < SUB_MAX; sub++) {
			_published_subsystem_accums[slot][sub] = _subsystem_accums[slot][sub];
		}
	}
	_published_process_epoch = _current_process_epoch;
}

int32_t RuntimeProfiler::_resolve_parent_id(int32_t p_id) const {
	if (p_id < 0 || p_id >= (int32_t)_node_records.size()) {
		return -1;
	}
	const NodeRecord &record = _node_records[p_id];
	if (!record.alive || record.node == nullptr) {
		return -1;
	}
	Node *parent = record.node->get_parent();
	if (parent == nullptr) {
		return -1;
	}
	int32_t parent_id = parent->get_runtime_profile_id();
	if (parent_id < 0 || parent_id == p_id || parent_id >= (int32_t)_node_records.size()) {
		return -1;
	}
	if (!_node_records[parent_id].alive || _node_records[parent_id].node != parent) {
		return -1;
	}
	return parent_id;
}

uint64_t RuntimeProfiler::_channel_value(int32_t p_id, int32_t p_channel, bool p_last) const {
	if (p_id < 0 || p_id >= (int32_t)_node_records.size() || p_channel < 0 || p_channel >= CHANNEL_MAX) {
		return 0;
	}
	const NodeRecord &record = _node_records[p_id];
	if (!record.alive) {
		return 0;
	}
	const NodeChannelData &channel = record.channels[p_channel];
	if (channel.epoch != _published_epoch_for_channel(p_channel)) {
		return 0;
	}
	return p_last ? channel.last_us : channel.total_us;
}

void RuntimeProfiler::_compute_subtree_rollups(LocalVector<uint64_t> &r_subtree_process, LocalVector<uint64_t> &r_subtree_physics) const {
	int32_t count = (int32_t)_node_records.size();
	r_subtree_process.clear();
	r_subtree_physics.clear();
	// NOTE: LocalVector::resize() leaves trivially-constructible elements
	// uninitialized; resize_initialized() value-initializes them to zero.
	r_subtree_process.resize_initialized(count);
	r_subtree_physics.resize_initialized(count);
	for (int32_t i = 0; i < count; i++) {
		if (!_node_records[i].alive) {
			continue;
		}
		uint64_t own_process = _channel_value(i, CHANNEL_PROCESS, false) + _channel_value(i, CHANNEL_INTERNAL_PROCESS, false);
		uint64_t own_physics = _channel_value(i, CHANNEL_PHYSICS_PROCESS, false) + _channel_value(i, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
		int32_t current = i;
		int32_t steps = 0;
		while (current >= 0 && steps < 1024) {
			r_subtree_process[current] += own_process;
			r_subtree_physics[current] += own_physics;
			current = _resolve_parent_id(current);
			steps++;
		}
	}
}

Dictionary RuntimeProfiler::_make_node_dict(int32_t p_id, bool p_include_path, const LocalVector<uint64_t> *p_subtree_process, const LocalVector<uint64_t> *p_subtree_physics) const {
	Dictionary dict;
	if (p_id < 0 || p_id >= (int32_t)_node_records.size() || !_node_records[p_id].alive || _node_records[p_id].node == nullptr) {
		dict["id"] = -1;
		dict["parent_id"] = -1;
		dict["name"] = "";
		dict["class"] = "";
		dict["thread_slot"] = -1;
		dict["process_us"] = 0;
		dict["process_last_us"] = 0;
		dict["process_calls"] = 0;
		dict["physics_us"] = 0;
		dict["physics_last_us"] = 0;
		dict["physics_calls"] = 0;
		dict["internal_process_us"] = 0;
		dict["internal_process_calls"] = 0;
		dict["internal_physics_us"] = 0;
		dict["internal_physics_calls"] = 0;
		dict["subtree_process_us"] = 0;
		dict["subtree_physics_us"] = 0;
		return dict;
	}
	Node *node = _node_records[p_id].node;
	dict["id"] = p_id;
	dict["parent_id"] = _resolve_parent_id(p_id);
	dict["name"] = String(node->get_name());
	dict["class"] = String(node->get_class());
	if (p_include_path) {
		dict["path"] = String(node->get_path());
	}
	dict["thread_slot"] = _node_records[p_id].thread_slot;
	dict["process_us"] = (int64_t)_channel_value(p_id, CHANNEL_PROCESS, false);
	dict["process_last_us"] = (int64_t)_channel_value(p_id, CHANNEL_PROCESS, true);
	dict["process_calls"] = _node_records[p_id].channels[CHANNEL_PROCESS].epoch == _published_epoch_for_channel(CHANNEL_PROCESS) ? (int64_t)_node_records[p_id].channels[CHANNEL_PROCESS].invocations : 0;
	dict["physics_us"] = (int64_t)_channel_value(p_id, CHANNEL_PHYSICS_PROCESS, false);
	dict["physics_last_us"] = (int64_t)_channel_value(p_id, CHANNEL_PHYSICS_PROCESS, true);
	dict["physics_calls"] = _node_records[p_id].channels[CHANNEL_PHYSICS_PROCESS].epoch == _published_epoch_for_channel(CHANNEL_PHYSICS_PROCESS) ? (int64_t)_node_records[p_id].channels[CHANNEL_PHYSICS_PROCESS].invocations : 0;
	dict["internal_process_us"] = (int64_t)_channel_value(p_id, CHANNEL_INTERNAL_PROCESS, false);
	dict["internal_process_calls"] = _node_records[p_id].channels[CHANNEL_INTERNAL_PROCESS].epoch == _published_epoch_for_channel(CHANNEL_INTERNAL_PROCESS) ? (int64_t)_node_records[p_id].channels[CHANNEL_INTERNAL_PROCESS].invocations : 0;
	dict["internal_physics_us"] = (int64_t)_channel_value(p_id, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
	dict["internal_physics_calls"] = _node_records[p_id].channels[CHANNEL_INTERNAL_PHYSICS_PROCESS].epoch == _published_epoch_for_channel(CHANNEL_INTERNAL_PHYSICS_PROCESS) ? (int64_t)_node_records[p_id].channels[CHANNEL_INTERNAL_PHYSICS_PROCESS].invocations : 0;
	dict["subtree_process_us"] = (p_subtree_process != nullptr && p_id < (int32_t)p_subtree_process->size()) ? (int64_t)(*p_subtree_process)[p_id] : (int64_t)_channel_value(p_id, CHANNEL_PROCESS, false) + (int64_t)_channel_value(p_id, CHANNEL_INTERNAL_PROCESS, false);
	dict["subtree_physics_us"] = (p_subtree_physics != nullptr && p_id < (int32_t)p_subtree_physics->size()) ? (int64_t)(*p_subtree_physics)[p_id] : (int64_t)_channel_value(p_id, CHANNEL_PHYSICS_PROCESS, false) + (int64_t)_channel_value(p_id, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
	return dict;
}

// Appends GPU/render frame profile data to r_blob.
//
// Source: the engine's RENDER_TIMESTAMP capture (RSG::utilities->
// capturing_timestamps, enabled together with this profiler). Areas are
// cumulative points; rows report the delta to the NEXT point, i.e.
// cpu_us = CPU submission time spent after this marker, gpu_us = GPU time from
// this marker to the next (execution + starvation). Results lag the CPU blob
// frame by the renderer's in-flight frame count, so the profile carries its own
// frame number. On dummy/headless drivers (or drivers without timestamp
// queries) the profile is empty and gpu stays "unavailable" explicitly - never
// synthesized as zero times.
void RuntimeProfiler::_append_gpu_profile(Dictionary &r_blob) const {
	Dictionary gpu_info;
	Array render_profile;
	Dictionary render_counts;
	bool gpu_available = false;
	int64_t render_profile_frame = 0;

	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		gpu_info["adapter_name"] = "";
		gpu_info["adapter_vendor"] = "";
		gpu_info["adapter_api"] = "";
		gpu_info["adapter_type"] = (int64_t)0;
	} else {
		gpu_info["adapter_name"] = rs->get_video_adapter_name();
		gpu_info["adapter_vendor"] = rs->get_video_adapter_vendor();
		gpu_info["adapter_api"] = rs->get_video_adapter_api_version();
		gpu_info["adapter_type"] = (int64_t)rs->get_video_adapter_type();

		Vector<RenderingServerTypes::FrameProfileArea> profile;
		if (is_enabled() && _render_frame_profiling_applied) {
			profile = rs->get_frame_profile();
			render_profile_frame = (int64_t)rs->get_frame_profile_frame();
			for (int i = 0; i + 1 < profile.size(); i++) {
				double cpu_delta_us = (profile[i + 1].cpu_msec - profile[i].cpu_msec) * 1000.0;
				double gpu_delta_us = (profile[i + 1].gpu_msec - profile[i].gpu_msec) * 1000.0;
				Dictionary row;
				row["index"] = i;
				row["name"] = profile[i].name;
				row["cpu_us"] = (int64_t)(cpu_delta_us > 0.0 ? cpu_delta_us : 0.0);
				row["gpu_us"] = (int64_t)(gpu_delta_us > 0.0 ? gpu_delta_us : 0.0);
				render_profile.push_back(row);
			}
			gpu_available = profile.size() > 1 && profile[profile.size() - 1].gpu_msec > 0.0;
		}

		render_counts["objects_in_frame"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME);
		render_counts["primitives_in_frame"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME);
		render_counts["draw_calls_in_frame"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME);
		render_counts["pipeline_compilations_canvas"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_PIPELINE_COMPILATIONS_CANVAS);
		render_counts["pipeline_compilations_mesh"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_PIPELINE_COMPILATIONS_MESH);
		render_counts["pipeline_compilations_surface"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_PIPELINE_COMPILATIONS_SURFACE);
		render_counts["pipeline_compilations_draw"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW);
		render_counts["pipeline_compilations_specialization"] = (int64_t)rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_PIPELINE_COMPILATIONS_SPECIALIZATION);
	}

	gpu_info["available"] = gpu_available;
	gpu_info["frame"] = render_profile_frame;
	r_blob["gpu"] = gpu_available ? "available" : "unavailable";
	r_blob["gpu_info"] = gpu_info;
	r_blob["render_profile_frame"] = render_profile_frame;
	r_blob["render_profile"] = render_profile;
	r_blob["render_counts"] = render_counts;

	// Whole-frame GPU total and main-thread CPU submission total from the render
	// timestamp capture (lag the CPU blob frame like render_profile).
	double render_gpu_frame_us = 0.0;
	double render_cpu_submit_us = 0.0;
	if ((gpu_available || render_profile.size() > 0) && rs != nullptr) {
		Vector<RenderingServerTypes::FrameProfileArea> areas = rs->get_frame_profile();
		if (areas.size() > 0) {
			render_gpu_frame_us = MAX(0.0, areas[areas.size() - 1].gpu_msec * 1000.0);
			render_cpu_submit_us = MAX(0.0, areas[areas.size() - 1].cpu_msec * 1000.0);
		}
	}
	r_blob["render_gpu_us"] = (int64_t)render_gpu_frame_us;
	r_blob["render_cpu_submit_us"] = (int64_t)render_cpu_submit_us;
}

// Collects per-node snapshots and per-class aggregates for the profile blob.
//
// by_class aggregates every active node above p_min_total, regardless of the
// r_nodes size limit. p_subtree_process/p_subtree_physics must match the
// current _node_records size (produced by _compute_subtree_rollups()).
void RuntimeProfiler::_collect_node_snapshots(int64_t p_max_nodes, uint64_t p_min_total, bool p_include_path, const LocalVector<uint64_t> &p_subtree_process, const LocalVector<uint64_t> &p_subtree_physics, Array &r_nodes, Dictionary &r_by_class) const {
	int64_t written = 0;
	for (int32_t i = 0; i < (int32_t)_node_records.size(); i++) {
		if (!_node_records[i].alive) {
			continue;
		}
		const uint64_t total = _channel_value(i, CHANNEL_PROCESS, false) + _channel_value(i, CHANNEL_PHYSICS_PROCESS, false) + _channel_value(i, CHANNEL_INTERNAL_PROCESS, false) + _channel_value(i, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
		if (total < p_min_total) {
			continue;
		}
		if (total > 0 && _node_records[i].node != nullptr) {
			const String class_name = String(_node_records[i].node->get_class());
			Dictionary entry;
			if (r_by_class.has(class_name)) {
				entry = r_by_class[class_name];
			} else {
				entry["class"] = class_name;
				entry["count"] = 0;
				entry["process_us"] = (int64_t)0;
				entry["physics_us"] = (int64_t)0;
			}
			const int64_t proc = (int64_t)_channel_value(i, CHANNEL_PROCESS, false) + (int64_t)_channel_value(i, CHANNEL_INTERNAL_PROCESS, false);
			const int64_t phys = (int64_t)_channel_value(i, CHANNEL_PHYSICS_PROCESS, false) + (int64_t)_channel_value(i, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
			entry["count"] = (int64_t)entry["count"] + 1;
			entry["process_us"] = (int64_t)entry["process_us"] + proc;
			entry["physics_us"] = (int64_t)entry["physics_us"] + phys;
			r_by_class[class_name] = entry;
		}
		if (p_max_nodes > 0 && written >= p_max_nodes) {
			continue;
		}
		r_nodes.push_back(_make_node_dict(i, p_include_path, &p_subtree_process, &p_subtree_physics));
		written++;
	}
}

/**
 * Builds a snapshot dictionary of the last published frame.
 * Purpose: Primary profiling export used by logging, tooling and C# wrappers.
 * Parameters: p_min_total_us - skip nodes below this total time; p_max_nodes -
 * cap serialized nodes when > 0 (by_class still aggregates all); p_include_path
 * - include NodePath strings when true.
 * Returns: Dictionary with frame timing, GPU profile, counters, subsystem rows,
 * thread rows, node rows and per-class aggregates.
 * Side effects: Allocates snapshot data; must be called on the main thread.
 * Thread safety: Main thread only; reads published epoch data without locking
 * the recording hot path.
 * Performance: O(node records + thread slots * subsystems); call on demand.
 * Limitations: Only the most recently published frame is available.
 */
Dictionary RuntimeProfiler::get_frame_profile_blob(double p_min_total_us, int64_t p_max_nodes, bool p_include_path) {
	ERR_FAIL_COND_V_MSG(!Thread::is_main_thread(), Dictionary(), "RuntimeProfiler snapshots must be called from the main thread.");
	LocalVector<uint64_t> subtree_process;
	LocalVector<uint64_t> subtree_physics;
	_compute_subtree_rollups(subtree_process, subtree_physics);

	Dictionary blob;
	blob["version"] = 2;
	blob["enabled"] = is_enabled();
	blob["frame"] = (int64_t)_published_process_epoch;
	blob["physics_frame"] = (int64_t)_published_physics_epoch;
	blob["frame_time_us"] = (int64_t)_last_frame_time_us;
	blob["process_us"] = (int64_t)_last_process_us;
	blob["physics_us"] = (int64_t)_last_physics_us;
	blob["navigation_us"] = (int64_t)_last_navigation_us;
	blob["physics_steps"] = _last_physics_steps;

	_append_gpu_profile(blob);

	Dictionary counters;
	counters["skinned_mesh_instances"] = (int64_t)_published_counters[COUNTER_SKINNED_MESH_INSTANCES];
	counters["skeleton_uploads"] = (int64_t)_published_counters[COUNTER_SKELETON_UPLOADS];
	counters["skinning_dispatches"] = (int64_t)_published_counters[COUNTER_SKINNING_DISPATCHES];
	blob["counters"] = counters;

	// Unattributed time: the frame scope's exclusive time on the main
	// thread (frame wall time not inside any instrumented child scope).
	uint64_t unattributed = 0;
	if (_published_subsystem_accums[0][SUB_FRAME].epoch == _published_process_epoch) {
		unattributed = _published_subsystem_accums[0][SUB_FRAME].exclusive_us;
	}
	blob["unattributed_us"] = (int64_t)unattributed;

	// Frame time split. process_us is the main-thread process step (scene tree process +
	// rendering draw submit); script_us is the inclusive time inside script callbacks
	// (CSharpInstance::callp: _process, _physics_process, signals, ...) snapshotted in
	// publish_frame; engine_cpu_us is the rest of the process step in engine C++.
	const uint64_t script_us = _last_script_us;
	blob["script_us"] = (int64_t)script_us;
	blob["engine_cpu_us"] = (int64_t)(_last_process_us > script_us ? _last_process_us - script_us : 0);

	blob["subsystems"] = get_subsystem_stats();
	blob["threads"] = get_thread_stats();

	Array nodes;
	Dictionary by_class;
	const uint64_t min_total = p_min_total_us > 0.0 ? (uint64_t)p_min_total_us : 0;
	_collect_node_snapshots(p_max_nodes, min_total, p_include_path, subtree_process, subtree_physics, nodes, by_class);
	blob["nodes"] = nodes;
	blob["by_class"] = by_class;
	return blob;
}

Dictionary RuntimeProfiler::get_node_stats(Node *p_node) {
	if (p_node == nullptr) {
		return _make_node_dict(-1, false, nullptr, nullptr);
	}
	LocalVector<uint64_t> subtree_process;
	LocalVector<uint64_t> subtree_physics;
	_compute_subtree_rollups(subtree_process, subtree_physics);
	return _make_node_dict(p_node->get_runtime_profile_id(), false, &subtree_process, &subtree_physics);
}

Dictionary RuntimeProfiler::get_subtree_stats(Node *p_node) {
	Dictionary dict = get_node_stats(p_node);
	int32_t root_id = p_node != nullptr ? p_node->get_runtime_profile_id() : -1;
	int64_t descendants = 0;
	if (root_id >= 0) {
		for (int32_t i = 0; i < (int32_t)_node_records.size(); i++) {
			if (i == root_id || !_node_records[i].alive) {
				continue;
			}
			int32_t current = _resolve_parent_id(i);
			int32_t steps = 0;
			while (current >= 0 && steps < 1024) {
				if (current == root_id) {
					descendants++;
					break;
				}
				current = _resolve_parent_id(current);
				steps++;
			}
		}
	}
	dict["descendant_count"] = descendants;
	return dict;
}

Array RuntimeProfiler::get_children_stats(Node *p_node) {
	Array result;
	if (p_node == nullptr) {
		return result;
	}
	LocalVector<uint64_t> subtree_process;
	LocalVector<uint64_t> subtree_physics;
	_compute_subtree_rollups(subtree_process, subtree_physics);
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *child = p_node->get_child(i);
		int32_t id = child != nullptr ? child->get_runtime_profile_id() : -1;
		Dictionary dict = _make_node_dict(id, false, &subtree_process, &subtree_physics);
		if (id < 0 && child != nullptr) {
			dict["name"] = String(child->get_name());
			dict["class"] = String(child->get_class());
		}
		result.push_back(dict);
	}
	return result;
}

Array RuntimeProfiler::get_top_nodes(int64_t p_count, const String &p_channel) {
	Array result;
	if (p_count <= 0) {
		return result;
	}
	int32_t channel = -1; // -1 = all channels.
	if (p_channel == "process") {
		channel = CHANNEL_PROCESS;
	} else if (p_channel == "physics_process" || p_channel == "physics") {
		channel = CHANNEL_PHYSICS_PROCESS;
	} else if (p_channel == "internal_process") {
		channel = CHANNEL_INTERNAL_PROCESS;
	} else if (p_channel == "internal_physics_process" || p_channel == "internal_physics") {
		channel = CHANNEL_INTERNAL_PHYSICS_PROCESS;
	}
	auto score_of = [this, channel](int32_t p_id) -> uint64_t {
		if (channel >= 0) {
			return _channel_value(p_id, channel, false);
		}
		return _channel_value(p_id, CHANNEL_PROCESS, false) + _channel_value(p_id, CHANNEL_PHYSICS_PROCESS, false) + _channel_value(p_id, CHANNEL_INTERNAL_PROCESS, false) + _channel_value(p_id, CHANNEL_INTERNAL_PHYSICS_PROCESS, false);
	};
	LocalVector<int32_t> ids;
	for (int32_t i = 0; i < (int32_t)_node_records.size(); i++) {
		if (_node_records[i].alive && score_of(i) > 0) {
			ids.push_back(i);
		}
	}
	std::sort(ids.ptr(), ids.ptr() + ids.size(), [&score_of](int32_t p_a, int32_t p_b) { return score_of(p_a) > score_of(p_b); });
	LocalVector<uint64_t> subtree_process;
	LocalVector<uint64_t> subtree_physics;
	_compute_subtree_rollups(subtree_process, subtree_physics);
	int64_t take = MIN(p_count, (int64_t)ids.size());
	for (int64_t i = 0; i < take; i++) {
		result.push_back(_make_node_dict(ids[i], false, &subtree_process, &subtree_physics));
	}
	return result;
}

Array RuntimeProfiler::get_subsystem_stats() {
	Array result;
	for (int32_t slot = 0; slot < MAX_THREAD_SLOTS; slot++) {
		if (_thread_ids[slot] == 0) {
			continue;
		}
		for (int32_t sub = 0; sub < SUB_MAX; sub++) {
			const SubsystemAccum &accum = _published_subsystem_accums[slot][sub];
			if (accum.epoch != _published_epoch_for_subsystem(sub) || accum.invocations == 0) {
				continue;
			}
			Dictionary row;
			row["name"] = subsystem_names[sub];
			row["id"] = sub;
			row["parent"] = subsystem_parents[sub] >= 0 ? subsystem_names[subsystem_parents[sub]] : "";
			row["parent_id"] = subsystem_parents[sub];
			row["thread_slot"] = slot;
			row["inclusive_us"] = (int64_t)accum.inclusive_us;
			row["exclusive_us"] = (int64_t)accum.exclusive_us;
			row["invocations"] = (int64_t)accum.invocations;
			result.push_back(row);
		}
	}
	return result;
}

Array RuntimeProfiler::get_thread_stats() {
	Array result;
	for (int32_t slot = 0; slot < MAX_THREAD_SLOTS; slot++) {
		if (_thread_ids[slot] == 0) {
			continue;
		}
		uint64_t busy_us = 0;
		uint64_t invocations = 0;
		for (int32_t sub = 0; sub < SUB_MAX; sub++) {
			if (_subsystem_uses_physics_epoch(sub)) {
				continue;
			}
			const SubsystemAccum &accum = _published_subsystem_accums[slot][sub];
			if (accum.epoch == _published_process_epoch) {
				busy_us += accum.inclusive_us;
				invocations += accum.invocations;
			}
		}
		Dictionary row;
		row["thread_slot"] = slot;
		row["thread_id"] = (int64_t)_thread_ids[slot];
		row["busy_us"] = (int64_t)busy_us;
		row["invocations"] = (int64_t)invocations;
		result.push_back(row);
	}
	return result;
}

RuntimeProfiler::RuntimeProfiler() {
	ERR_FAIL_COND_MSG(singleton != nullptr, "RuntimeProfiler singleton already exists.");
	singleton = this;
	// Reserve up front so hot-path exits indexing _node_records do not race
	// a reallocation in the common case. Growth beyond this is a cold,
	// startup-time event and still guarded at registration.
	_node_records.reserve(16384);
	// Claim slot 0 for the main thread, which constructs the singleton.
	ThreadState &state = _get_thread_state();
	if (state.slot < 0) {
		state.slot = _assign_thread_slot();
	} else {
		_thread_ids[state.slot] = Thread::get_caller_id();
	}
}

RuntimeProfiler::~RuntimeProfiler() {
	if (singleton == this) {
		singleton = nullptr;
	}
}
