/**************************************************************************/
/*  parallel_execution.cpp                                                */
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

#include "parallel_execution.h"

#include <atomic>

#include "core/config/project_settings.h"

namespace ParallelExecution {

// Immutable mapping between an enum entry, its script-visible id and its
// project setting path. Indexed by Module.
struct ModuleInfo {
	const char *id;
	const char *setting;
};

static const ModuleInfo module_info[MODULE_MAX] = {
	{ "rendering.dirty_aabb", "threading/rendering/dirty_aabb" },
	{ "rendering.scene_cull", "threading/rendering/scene_cull" },
	{ "rendering.visibility_cull", "threading/rendering/visibility_cull" },
	{ "rendering.draw_recording", "threading/rendering/draw_recording" },
};

// Performance first: every module is on by default and only a project/script
// override turns it off. Atomic so the render thread can read a module flag
// while the main thread toggles it at runtime.
static std::atomic<bool> module_enabled[MODULE_MAX] = { true, true, true, true };

int get_worker_thread_count() {
#ifdef THREADS_ENABLED
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (pool == nullptr) {
		return 0;
	}
	return pool->get_thread_count();
#else
	return 0;
#endif
}

bool is_threading_available() {
#ifdef THREADS_ENABLED
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (pool == nullptr) {
		return false;
	}
	return pool->get_thread_count() > 1;
#else
	return false;
#endif
}

void initialize() {
	for (int i = 0; i < MODULE_MAX; i++) {
		GLOBAL_DEF(module_info[i].setting, true);
		module_enabled[i].store(GLOBAL_GET(module_info[i].setting), std::memory_order_relaxed);
	}
}

bool is_enabled(Module p_module) {
	ERR_FAIL_INDEX_V(p_module, MODULE_MAX, false);
	if (!is_threading_available()) {
		return false;
	}
	return module_enabled[p_module].load(std::memory_order_relaxed);
}

void set_enabled(Module p_module, bool p_enabled) {
	ERR_FAIL_INDEX(p_module, MODULE_MAX);
	module_enabled[p_module].store(p_enabled, std::memory_order_relaxed);
}

StringName get_module_id(Module p_module) {
	ERR_FAIL_INDEX_V(p_module, MODULE_MAX, StringName());
	return StringName(module_info[p_module].id);
}

bool get_module_index(const StringName &p_id, Module &r_module) {
	for (int i = 0; i < MODULE_MAX; i++) {
		if (p_id == StringName(module_info[i].id)) {
			r_module = (Module)i;
			return true;
		}
	}
	return false;
}

PackedStringArray get_module_ids() {
	PackedStringArray ids;
	for (int i = 0; i < MODULE_MAX; i++) {
		ids.push_back(module_info[i].id);
	}
	return ids;
}

} // namespace ParallelExecution
