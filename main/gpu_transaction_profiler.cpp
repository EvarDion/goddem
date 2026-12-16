#include "gpu_transaction_profiler.h"

#ifdef GPU_TRANSACTION_PROFILER_ENABLED

#include "core/io/json.h"
#include "core/object/class_db.h"
#include "core/string/ustring.h"

GPUTxnProfiler *GPUTxnProfiler::singleton = nullptr;

static const char *gpu_txn_category_names[(uint32_t)GpuTxnCategory::COUNT] = {
	"draw",
	"draw_indexed",
	"draw_indirect",
	"draw_indexed_indirect",
	"dispatch",
	"dispatch_indirect",
	"buffer_update",
	"buffer_update_direct",
	"texture_update",
	"buffer_alloc",
	"texture_alloc",
	"buffer_free",
	"texture_free",
	"copy_buffer",
	"copy_texture",
	"readback",
	"bind_pipeline",
	"bind_uniform_sets",
	"bind_vertex_buffers",
	"bind_index_buffer",
	"push_constants",
	"state_change",
	"submit",
	"present",
	"barrier",
	"sync_wait",
};

static const char *gpu_txn_pass_names[(uint32_t)GpuTxnPass::COUNT] = {
	"unknown",
	"scene_update",
	"skinning",
	"shadow",
	"main",
	"compute",
	"upload",
	"present",
};

static const char *gpu_txn_bucket_names[(uint32_t)GpuTxnDriverBucket::COUNT] = {
	"dispatch",
	"draw",
	"buffer_write",
	"submit",
	"graph_execute",
	"bind_compute_uniform_sets",
	"bind_render_uniform_sets",
	"flush_push_constants",
};

static thread_local uint8_t _gpu_txn_pass_stack[16] = { 0 };
static thread_local int _gpu_txn_pass_depth = 0;

uint8_t GPUTxnProfiler::current_pass() {
	return _gpu_txn_pass_depth > 0 ? _gpu_txn_pass_stack[_gpu_txn_pass_depth - 1] : (uint8_t)GpuTxnPass::UNKNOWN;
}

void GPUTxnProfiler::push_pass(uint8_t p_pass) {
	if (_gpu_txn_pass_depth < 16) {
		_gpu_txn_pass_stack[_gpu_txn_pass_depth++] = p_pass;
	}
}

void GPUTxnProfiler::pop_pass() {
	if (_gpu_txn_pass_depth > 0) {
		_gpu_txn_pass_depth--;
	}
}

static bool gpu_txn_is_bind(GpuTxnCategory p_cat) {
	switch (p_cat) {
		case GpuTxnCategory::BIND_PIPELINE:
		case GpuTxnCategory::BIND_UNIFORM_SETS:
		case GpuTxnCategory::BIND_VERTEX_BUFFERS:
		case GpuTxnCategory::BIND_INDEX_BUFFER:
		case GpuTxnCategory::PUSH_CONSTANTS:
		case GpuTxnCategory::STATE_CHANGE:
			return true;
		default:
			return false;
	}
}

void GPUTxnProfiler::_top_buffer_add(uint64_t p_resource_id, uint64_t p_bytes) {
	GpuTxnAggregates &agg = _frames[_current].agg;
	for (uint32_t i = 0; i < agg.top_buffer_count; i++) {
		if (agg.top_buffer[i].resource_id == p_resource_id) {
			agg.top_buffer[i].bytes += p_bytes;
			agg.top_buffer[i].count++;
			return;
		}
	}
	if (agg.top_buffer_count < GPU_TXN_TOPK) {
		GpuTxnTopEntry &e = agg.top_buffer[agg.top_buffer_count++];
		e.resource_id = p_resource_id;
		e.bytes = p_bytes;
		e.count = 1;
		return;
	}
	// Replace the smallest entry only if this one is larger.
	uint32_t min_idx = 0;
	for (uint32_t i = 1; i < GPU_TXN_TOPK; i++) {
		if (agg.top_buffer[i].bytes < agg.top_buffer[min_idx].bytes) {
			min_idx = i;
		}
	}
	if (p_bytes > agg.top_buffer[min_idx].bytes) {
		agg.top_buffer[min_idx].resource_id = p_resource_id;
		agg.top_buffer[min_idx].bytes = p_bytes;
		agg.top_buffer[min_idx].count = 1;
	}
}

void GPUTxnProfiler::record(GpuTxnCategory p_category, uint32_t p_id1, uint32_t p_id2, uint64_t p_bytes, uint64_t p_offset, uint32_t p_a, uint32_t p_b, uint32_t p_c) {
	if (!_enabled) {
		return;
	}
	GpuTxnFrame &frame = _frames[_current];
	GpuTxnAggregates &agg = frame.agg;
	uint32_t cat = (uint32_t)p_category;
	agg.counts[cat]++;
	agg.bytes[cat] += p_bytes;

	uint8_t pass = current_pass();
	GpuTxnPassAgg &pagg = agg.passes[pass];
	switch (p_category) {
		case GpuTxnCategory::DRAW:
			pagg.draws++;
			agg.vertices += p_a;
			agg.instances += p_b;
			break;
		case GpuTxnCategory::DRAW_INDEXED:
			pagg.draws++;
			agg.indices += p_a;
			agg.instances += p_b;
			break;
		case GpuTxnCategory::DRAW_INDIRECT:
		case GpuTxnCategory::DRAW_INDEXED_INDIRECT:
			pagg.draws++;
			agg.instances += p_a;
			break;
		case GpuTxnCategory::DISPATCH:
			pagg.dispatches++;
			agg.workgroups += (uint64_t)p_a * (uint64_t)p_b * (uint64_t)p_c;
			break;
		case GpuTxnCategory::DISPATCH_INDIRECT:
			pagg.dispatches++;
			break;
		case GpuTxnCategory::BUFFER_UPDATE:
		case GpuTxnCategory::BUFFER_UPDATE_DIRECT:
			pagg.uploads++;
			pagg.upload_bytes += p_bytes;
			if (p_id1 != 0) {
				_top_buffer_add(p_id1, p_bytes);
			}
			break;
		case GpuTxnCategory::TEXTURE_UPDATE:
			pagg.uploads++;
			pagg.upload_bytes += p_bytes;
			break;
		default:
			if (gpu_txn_is_bind(p_category)) {
				pagg.binds++;
			}
			break;
	}

	if (_detail_enabled) {
		if (frame.event_count < _event_limit) {
			GpuTxnEvent &e = frame.events[frame.event_count];
			e.seq = frame.event_count;
			e.id1 = p_id1;
			e.id2 = p_id2;
			e.a = p_a;
			e.b = p_b;
			e.c = p_c;
			e.bytes = p_bytes;
			e.offset = p_offset;
			e.category = (uint8_t)p_category;
			e.pass = pass;
			e.reserved = 0;
			frame.event_count++;
		} else {
			agg.dropped[cat]++;
		}
	}
}

void GPUTxnProfiler::record_allocation(uint32_t p_type, uint64_t p_rid, uint64_t p_size) {
	if (!_enabled) {
		return;
	}
	GpuTxnCategory cat = p_type == 1 ? GpuTxnCategory::BUFFER_ALLOC : GpuTxnCategory::TEXTURE_ALLOC;
	record(cat, (uint32_t)p_rid, 0, p_size, 0, p_type, 0, 0);

	if (p_rid == 0) {
		return;
	}
	uint32_t idx = (uint32_t)(((p_rid * 2654435761ull) >> 32) & (GPU_TXN_REGISTRY_CAPACITY - 1));
	for (uint32_t probe = 0; probe < 8; probe++) {
		GpuTxnRegistryEntry &e = _registry[(idx + probe) & (GPU_TXN_REGISTRY_CAPACITY - 1)];
		if (e.id == p_rid || e.id == 0) {
			e.id = p_rid;
			e.type = p_type;
			e.size = p_size;
			e.alloc_frame = _frames[_current].frame_id;
			return;
		}
	}
	GpuTxnRegistryEntry &e = _registry[_registry_cursor];
	_registry_cursor = (_registry_cursor + 1) & (GPU_TXN_REGISTRY_CAPACITY - 1);
	e.id = p_rid;
	e.type = p_type;
	e.size = p_size;
	e.alloc_frame = _frames[_current].frame_id;
}

void GPUTxnProfiler::record_free(uint32_t p_type, uint64_t p_rid) {
	if (!_enabled) {
		return;
	}
	GpuTxnCategory cat = p_type == 1 ? GpuTxnCategory::BUFFER_FREE : GpuTxnCategory::TEXTURE_FREE;
	record(cat, (uint32_t)p_rid, 0, 0, 0, p_type, 0, 0);

	if (p_rid == 0) {
		return;
	}
	for (uint32_t i = 0; i < GPU_TXN_REGISTRY_CAPACITY; i++) {
		if (_registry[i].id == p_rid) {
			_registry[i].id = 0;
			_registry[i].size = 0;
			return;
		}
	}
}

void GPUTxnProfiler::record_skeleton_upload(uint64_t p_bytes, uint32_t p_skeleton_count) {
	if (!_enabled) {
		return;
	}
	GpuTxnAggregates &agg = _frames[_current].agg;
	agg.skeleton_upload_calls++;
	agg.skeleton_upload_bytes += p_bytes;
	agg.skeleton_upload_skeletons += p_skeleton_count;
}

void GPUTxnProfiler::record_driver_sample(GpuTxnDriverBucket p_bucket, uint64_t p_usec, uint64_t p_scale) {
	if (!_enabled) {
		return;
	}
	GpuTxnAggregates &agg = _frames[_current].agg;
	uint32_t b = (uint32_t)p_bucket;
	agg.driver_us_est[b] += p_usec * p_scale;
	agg.driver_calls_est[b] += p_scale;
	agg.driver_samples[b]++;
}

void GPUTxnProfiler::begin_frame() {
	// A just-completed frozen frame is preserved into the dedicated slot
	// (one ~400 KB copy per capture, never per frame) so it survives the
	// normal slot rotation until it is read and cleared.
	if (_frozen && !_has_frozen) {
		_frozen_frame = _frames[_current];
		_has_frozen = true;
	}
	_last = _current;
	_current = 1 - _current;
	GpuTxnFrame &frame = _frames[_current];
	memset(&frame.agg, 0, sizeof(frame.agg));
	frame.event_count = 0;
	frame.complete = false;
	frame.frame_id = ++_frame_counter;
	if (_freeze_pending) {
		_frozen = true;
		_freeze_pending = false;
		_has_frozen = false;
		_detail_enabled = true;
	}
}

void GPUTxnProfiler::end_frame() {
	GpuTxnFrame &frame = _frames[_current];
	frame.complete = true;
	frame.generation = ++_generation;
	if (_frozen) {
		_detail_enabled = false;
	}
}

void GPUTxnProfiler::set_enabled(bool p_enabled) {
	_enabled = p_enabled;
}

void GPUTxnProfiler::set_detail_enabled(bool p_enabled) {
	_detail_enabled = p_enabled;
}

void GPUTxnProfiler::capture_next_frame() {
	_freeze_pending = true;
	_has_frozen = false;
	_detail_enabled = true;
}

void GPUTxnProfiler::clear_frozen() {
	_frozen = false;
	_freeze_pending = false;
	_has_frozen = false;
	_detail_enabled = true;
}

void GPUTxnProfiler::set_event_limit(int32_t p_limit) {
	if (p_limit < 0) {
		p_limit = 0;
	}
	if ((uint32_t)p_limit > GPU_TXN_EVENT_CAPACITY) {
		p_limit = (int32_t)GPU_TXN_EVENT_CAPACITY;
	}
	_event_limit = (uint32_t)p_limit;
}

void GPUTxnProfiler::set_backend_name(const String &p_name) {
	if (!p_name.is_empty()) {
		_backend_name = p_name;
	}
}

void GPUTxnProfiler::set_config_label(const String &p_label) {
	if (!p_label.is_empty()) {
		_config_label = p_label;
	}
}

Dictionary GPUTxnProfiler::get_frame_summary() {
	Dictionary out;
	// Best-effort consistent read of the last completed frame: the
	// generation is bumped at publish (end_frame); retry if it moved.
	uint32_t gen_before = 0;
	GpuTxnFrame *frame = nullptr;
	for (int attempt = 0; attempt < 4; attempt++) {
		// A preserved frozen frame takes precedence: it is the frame the
		// caller explicitly captured and has not consumed yet.
		frame = _has_frozen ? &_frozen_frame : &_frames[_last];
		gen_before = frame->generation;
		if (gen_before == frame->generation) {
			break;
		}
	}

	Dictionary counts;
	Dictionary bytes;
	Dictionary dropped;
	uint64_t overflow_total = 0;
	for (uint32_t i = 0; i < (uint32_t)GpuTxnCategory::COUNT; i++) {
		String name = gpu_txn_category_names[i];
		counts[name] = (int64_t)frame->agg.counts[i];
		bytes[name] = (int64_t)frame->agg.bytes[i];
		dropped[name] = (int64_t)frame->agg.dropped[i];
		overflow_total += frame->agg.dropped[i];
	}

	Array passes;
	for (uint32_t i = 0; i < (uint32_t)GpuTxnPass::COUNT; i++) {
		Dictionary p;
		p["name"] = gpu_txn_pass_names[i];
		p["draws"] = (int64_t)frame->agg.passes[i].draws;
		p["dispatches"] = (int64_t)frame->agg.passes[i].dispatches;
		p["uploads"] = (int64_t)frame->agg.passes[i].uploads;
		p["upload_bytes"] = (int64_t)frame->agg.passes[i].upload_bytes;
		p["binds"] = (int64_t)frame->agg.passes[i].binds;
		passes.push_back(p);
	}

	Array top;
	for (uint32_t i = 0; i < frame->agg.top_buffer_count; i++) {
		Dictionary t;
		t["resource_id"] = (int64_t)(uint32_t)frame->agg.top_buffer[i].resource_id;
		t["bytes"] = (int64_t)frame->agg.top_buffer[i].bytes;
		t["count"] = (int64_t)frame->agg.top_buffer[i].count;
		top.push_back(t);
	}

	Dictionary driver_timings;
	for (uint32_t i = 0; i < (uint32_t)GpuTxnDriverBucket::COUNT; i++) {
		Dictionary b;
		b["est_us"] = (int64_t)frame->agg.driver_us_est[i];
		b["est_calls"] = (int64_t)frame->agg.driver_calls_est[i];
		b["samples"] = (int64_t)frame->agg.driver_samples[i];
		driver_timings[gpu_txn_bucket_names[i]] = b;
	}

	Array limitations;
	limitations.push_back("gpu_execution_timestamps: unavailable in this build (no backend timestamp queries wired)");
	limitations.push_back("bytes: requested RD transfer sizes, not measured bus/PCIe traffic");
	limitations.push_back("event_detail: ring may overflow; check overflow fields before trusting detail completeness");

	out["frame_id"] = (int64_t)frame->frame_id;
	out["frozen"] = _has_frozen;
	out["generation"] = (int64_t)gen_before;
	out["complete"] = frame->complete && overflow_total == 0;
	out["backend"] = _backend_name;
	out["config"] = _config_label;
	out["enabled"] = _enabled;
	out["event_count"] = (int64_t)frame->event_count;
	out["event_limit"] = (int64_t)_event_limit;
	out["overflow_total"] = (int64_t)overflow_total;
	out["counts"] = counts;
	out["bytes"] = bytes;
	out["dropped"] = dropped;
	out["vertices"] = (int64_t)frame->agg.vertices;
	out["indices"] = (int64_t)frame->agg.indices;
	out["instances"] = (int64_t)frame->agg.instances;
	out["workgroups"] = (int64_t)frame->agg.workgroups;
	out["passes"] = passes;
	out["top_buffer_updates"] = top;
	out["skeleton_upload_calls"] = (int64_t)frame->agg.skeleton_upload_calls;
	out["skeleton_upload_bytes"] = (int64_t)frame->agg.skeleton_upload_bytes;
	out["skeleton_upload_skeletons"] = (int64_t)frame->agg.skeleton_upload_skeletons;
	out["driver_timings"] = driver_timings;
	out["limitations"] = limitations;
	return out;
}

Array GPUTxnProfiler::get_events(const StringName &p_category, int32_t p_max_count) {
	Array out;
	if (p_max_count <= 0) {
		p_max_count = 1024;
	}
	if (p_max_count > (int32_t)GPU_TXN_EVENT_CAPACITY) {
		p_max_count = (int32_t)GPU_TXN_EVENT_CAPACITY;
	}
	int wanted = -1; // -1 = all categories.
	String cat_name = (String)p_category;
	if (!cat_name.is_empty() && cat_name != "all") {
		for (uint32_t i = 0; i < (uint32_t)GpuTxnCategory::COUNT; i++) {
			if (cat_name == gpu_txn_category_names[i]) {
				wanted = (int)i;
				break;
			}
		}
		if (wanted < 0) {
			return out;
		}
	}
	GpuTxnFrame &frame = _has_frozen ? _frozen_frame : _frames[_last];
	for (uint32_t i = 0; i < frame.event_count && (int32_t)out.size() < p_max_count; i++) {
		const GpuTxnEvent &e = frame.events[i];
		if (wanted >= 0 && e.category != (uint8_t)wanted) {
			continue;
		}
		Dictionary d;
		d["seq"] = (int64_t)e.seq;
		d["category"] = gpu_txn_category_names[e.category];
		d["pass"] = gpu_txn_pass_names[e.pass < (uint32_t)GpuTxnPass::COUNT ? e.pass : 0];
		d["id1"] = (int64_t)e.id1;
		d["id2"] = (int64_t)e.id2;
		d["a"] = (int64_t)e.a;
		d["b"] = (int64_t)e.b;
		d["c"] = (int64_t)e.c;
		d["bytes"] = (int64_t)e.bytes;
		d["offset"] = (int64_t)e.offset;
		out.push_back(d);
	}
	return out;
}

Dictionary GPUTxnProfiler::get_resource_details(uint64_t p_resource_id) {
	Dictionary out;
	out["found"] = false;
	for (uint32_t i = 0; i < GPU_TXN_REGISTRY_CAPACITY; i++) {
		if (_registry[i].id == p_resource_id && _registry[i].id != 0) {
			out["found"] = true;
			out["type"] = _registry[i].type == 1 ? "buffer" : (_registry[i].type == 2 ? "texture" : "unknown");
			out["size"] = (int64_t)_registry[i].size;
			out["alloc_frame"] = (int64_t)_registry[i].alloc_frame;
			return out;
		}
	}
	return out;
}

String GPUTxnProfiler::get_frame_snapshot_json(int32_t p_max_events_per_category) {
	if (p_max_events_per_category <= 0) {
		p_max_events_per_category = 256;
	}
	Dictionary root = get_frame_summary();
	Dictionary events_by_cat;
	for (uint32_t i = 0; i < (uint32_t)GpuTxnCategory::COUNT; i++) {
		events_by_cat[gpu_txn_category_names[i]] = get_events(gpu_txn_category_names[i], p_max_events_per_category);
	}
	root["events"] = events_by_cat;
	return JSON::stringify(root);
}

void GPUTxnProfiler::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &GPUTxnProfiler::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &GPUTxnProfiler::is_enabled);
	ClassDB::bind_method(D_METHOD("set_detail_enabled", "enabled"), &GPUTxnProfiler::set_detail_enabled);
	ClassDB::bind_method(D_METHOD("capture_next_frame"), &GPUTxnProfiler::capture_next_frame);
	ClassDB::bind_method(D_METHOD("clear_frozen"), &GPUTxnProfiler::clear_frozen);
	ClassDB::bind_method(D_METHOD("set_event_limit", "limit"), &GPUTxnProfiler::set_event_limit);
	ClassDB::bind_method(D_METHOD("set_backend_name", "name"), &GPUTxnProfiler::set_backend_name);
	ClassDB::bind_method(D_METHOD("set_config_label", "label"), &GPUTxnProfiler::set_config_label);
	ClassDB::bind_method(D_METHOD("get_frame_summary"), &GPUTxnProfiler::get_frame_summary);
	ClassDB::bind_method(D_METHOD("get_events", "category", "max_count"), &GPUTxnProfiler::get_events, DEFVAL(1024));
	ClassDB::bind_method(D_METHOD("get_resource_details", "resource_id"), &GPUTxnProfiler::get_resource_details);
	ClassDB::bind_method(D_METHOD("get_frame_snapshot_json", "max_events_per_category"), &GPUTxnProfiler::get_frame_snapshot_json, DEFVAL(256));
}

GPUTxnProfiler::GPUTxnProfiler() {
	ERR_FAIL_COND_MSG(singleton != nullptr, "GPUTxnProfiler singleton already exists.");
	singleton = this;
#ifndef NDEBUG
	_config_label = "debug";
#else
	_config_label = "release-instrumented";
#endif
}

GPUTxnProfiler::~GPUTxnProfiler() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

#endif // GPU_TRANSACTION_PROFILER_ENABLED
