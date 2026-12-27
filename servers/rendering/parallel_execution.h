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

/**
 * Runtime-tunable worker-pool switches for rendering subsystems.
 *
 * Purpose: Each rendering phase that has both a serial and a worker-pool path
 * can be enabled or disabled independently via project settings or through
 * RenderingServer. Flags are cached atomics so the render thread can read them
 * without locking while the main thread toggles them.
 * Thread safety: Module flags are atomic; initialize() must run on the main
 * thread once the WorkerThreadPool exists. Module ids are immutable tables.
 * Performance: is_enabled() performs one relaxed atomic load and one pool
 * check; it is safe to call from hot paths.
 * Limitations: Requires a build with THREADS_ENABLED and a pool with more than
 * one worker thread; otherwise every module reports disabled.
 */
namespace ParallelExecution {

// Small batches stay serial so worker wakeup/wait never regresses trivial work.
constexpr uint32_t MIN_BATCH_ITEMS = 64;

// Rendering modules with a serial and a worker-pool path. IDs are stable and
// script-visible; each one maps to a `threading/rendering/<name>` project setting
// and can also be toggled at runtime through RenderingServer.
enum Module {
	MODULE_DIRTY_AABB, // Worker-pool dirty-mesh AABB evaluation.
	MODULE_SCENE_CULL, // Worker-pool scene culling.
	MODULE_VISIBILITY_CULL, // Worker-pool visibility culling.
	MODULE_DRAW_RECORDING, // Worker-pool draw command recording.
	MODULE_MAX
};

/**
 * Returns true when threading support is compiled in and at least one worker
 * thread is available.
 * Thread safety: Safe from any thread after WorkerThreadPool initialization.
 */
bool is_threading_available();

/**
 * Returns the number of worker threads in the global WorkerThreadPool, or 0
 * when threading is unavailable.
 * Thread safety: Safe from any thread after WorkerThreadPool initialization.
 */
int get_worker_thread_count();

/**
 * Registers the per-module project settings and loads their initial values
 * into the cached module flags.
 * Side effects: Registers `threading/rendering/*` project settings.
 * Thread safety: Call once on the main thread from RenderingServer::init(),
 * after the WorkerThreadPool exists and the settings are registered.
 */
void initialize();

/**
 * Returns true when p_module is valid, threading is available, and the module
 * flag is enabled.
 * Thread safety: Safe from any thread (relaxed atomic load).
 */
bool is_enabled(Module p_module);

/**
 * Sets the runtime enable flag for p_module.
 * Side effects: Updates the global module flag; does not touch project
 * settings, so the override lasts until the process exits or is changed again.
 * Thread safety: Safe from any thread (relaxed atomic store).
 */
void set_enabled(Module p_module, bool p_enabled);

/**
 * Returns the stable script-facing id for p_module (for example
 * "rendering.dirty_aabb"), or an empty StringName for an invalid index.
 */
StringName get_module_id(Module p_module);

/**
 * Maps a script-facing module id to its enum value.
 * Returns: True and writes r_module on success; false when p_id is unknown,
 * leaving r_module untouched.
 */
bool get_module_index(const StringName &p_id, Module &r_module);

/**
 * Returns all stable module ids in enum order.
 * Side effects: Allocates a PackedStringArray (cold path, used by bindings).
 */
PackedStringArray get_module_ids();

// Legacy helper: true when the build and pool can run work on workers.
_FORCE_INLINE_ bool is_enabled() { return is_threading_available(); }

} // namespace ParallelExecution
