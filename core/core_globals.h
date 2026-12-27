/**************************************************************************/
/*  core_globals.h                                                        */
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

#include "core/extension/gdextension_interface.gen.h"

/**
 * Process-global state that cannot live in Engine or OS due to circular includes.
 *
 * Purpose: Holds engine-wide flags and callback pointers used during startup,
 * libgodot embedding and supported engine restarts.
 * Parameters: N/A (static-only class).
 * Returns: N/A.
 * Side effects: Fields are mutated during engine startup, shutdown and
 * libgodot lifecycle transitions.
 * Thread safety: Startup/shutdown state only; libgodot init/teardown must be
 * serialised by the host. Per-frame flags are not safe to toggle concurrently
 * with engine initialisation.
 * Performance: Direct static access, O(1).
 * Limitations: Pointers are non-owning; the embedder must keep callbacks alive
 * for the engine lifetime.
 */
class CoreGlobals {
public:
	static inline bool leak_reporting_enabled = true;
	static inline bool print_line_enabled = true;
	static inline bool print_error_enabled = true;
	static inline bool print_ready = false;

	/** Optional libgodot callback that loads host project settings; non-owning, may be null. */
	static inline GDExtensionLibGodotProjectSettingsCallback global_project_settings_function = nullptr;
	/** Optional libgodot callback invoked once the world is initialised; non-owning, may be null. */
	static inline GDExtensionLibGodotWorldInitCallback global_world_init_function = nullptr;

	/**
	 * Invokes the registered libgodot project-settings callback when present.
	 * Purpose: Centralises the null check for the optional embedder hook.
	 * Parameters: None.
	 * Returns: Callback result, or false when no callback is registered.
	 * Side effects: Invokes host code.
	 * Thread safety: Startup-only; requires the callback pointer to remain stable.
	 * Performance: O(1) plus the callback.
	 * Limitations: The callback is non-owning and must not re-enter engine startup.
	 */
	static inline bool run_global_project_settings_function() {
		if (global_project_settings_function == nullptr) {
			return false;
		}
		return global_project_settings_function();
	}

	/**
	 * Invokes the registered libgodot world-init callback when present.
	 * Purpose: Centralises the null check for the optional embedder hook.
	 * Parameters: None.
	 * Returns: true when a callback ran; false when none is registered.
	 * Side effects: Invokes host code.
	 * Thread safety: Startup-only; requires the callback pointer to remain stable.
	 * Performance: O(1) plus the callback.
	 * Limitations: The callback is non-owning and must not re-enter engine startup.
	 */
	static inline bool run_global_world_init_function() {
		if (global_world_init_function == nullptr) {
			return false;
		}
		global_world_init_function();
		return true;
	}

	/** Entry point supplied by a libgodot host for the last loaded GDExtension; non-owning. */
	static inline GDExtensionInitializationFunction global_init_func_libgodot = nullptr;
	/** Last GDExtension load status observed by libgodot (0 = success). */
	static inline int32_t global_load_status_libgodot = 0;

	/** Preserves process-lifetime metadata across libgodot engine restarts. */
	static inline bool engine_reinit_enabled = false;

	/** True when the engine was created by libgodot_create_godot_instance. */
	static inline bool libgodot_host_instance = false;
};
