/**************************************************************************/
/*  parallel_execution.h                                                  */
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

#include "core/object/worker_thread_pool.h"
#include "core/string/string_name.h"
#include "core/variant/variant.h"

namespace ParallelExecution {

// Small batches stay serial so worker wakeup/wait never regresses trivial work.
constexpr uint32_t MIN_BATCH_ITEMS = 64;

// Rendering modules with a serial and a worker-pool path. IDs are stable and
// script-visible; each one maps to a `threading/rendering/<name>` project setting
// and can also be toggled at runtime through RenderingServer.
enum Module {
	MODULE_DIRTY_AABB,
	MODULE_SCENE_CULL,
	MODULE_VISIBILITY_CULL,
	MODULE_FILL_INSTANCE_DATA,
	MODULE_DRAW_RECORDING,
	MODULE_MAX
};

bool is_threading_available();
int get_worker_thread_count();

// Applies the project settings to the cached module flags. Called once by
// RenderingServer::init(), after the WorkerThreadPool exists and the settings
// are registered.
void initialize();

bool is_enabled(Module p_module);
void set_enabled(Module p_module, bool p_enabled);

StringName get_module_id(Module p_module);
bool get_module_index(const StringName &p_id, Module &r_module);
PackedStringArray get_module_ids();

// Legacy helper: true when the build and pool can run work on workers.
_FORCE_INLINE_ bool is_enabled() { return is_threading_available(); }

} // namespace ParallelExecution
