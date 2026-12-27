/**************************************************************************/
/*  godot_instance.h                                                      */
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
#include "core/object/object.h"

/**
 * In-process Godot engine instance exposed to libgodot hosts.
 *
 * Purpose: Wraps one embedded engine lifetime (Main::setup/start/iteration/
 * cleanup) behind a GDExtension-visible object so a host application can
 * create, step and destroy Godot without a separate process.
 * Thread safety: All methods must be called on the thread that created the
 * instance (normally the host main thread); Main and DisplayServer are not
 * thread-safe.
 * Limitations: Only one instance can exist per process; start() may be
 * attempted once per object. Errors are reported through the engine error
 * handler / libgodot error callback.
 */
class GodotInstance : public Object {
	GDCLASS(GodotInstance, Object);

	bool started = false; // True between successful start() and stop().
	bool start_attempted = false; // Enforces single-shot start().
	bool _iteration(double p_delta_seconds);

protected:
	static void _bind_methods();

public:
	GodotInstance();
	~GodotInstance();

	/**
	 * Checks whether the embedded host extension loaded successfully during
	 * libgodot instance creation.
	 * Returns: True when the embedded GDExtension initialized without error.
	 * Thread safety: Main thread only.
	 */
	bool initialize();

	/**
	 * Runs Main::setup2()/Main::start() for the embedded instance and
	 * registers hidden-window output presentation when applicable.
	 * Returns: True on success; false on setup/start failure or a repeated call.
	 * Side effects: Starts the engine and main loop; must be followed by stop()
	 * and instance destruction to release engine state.
	 * Thread safety: Call once on the host main thread.
	 */
	bool start();
	bool is_started();

	/**
	 * Executes one engine iteration using the wall-clock delta.
	 * Returns: True when the engine requests another iteration; true as a safe
	 * no-op when iteration() is called before start().
	 * Side effects: Processes OS/display events and advances the main loop.
	 * Thread safety: Host main thread, after start().
	 * Limitations: Uses the engine timer-derived delta; use
	 * iteration_with_delta() when the host owns the fixed/variable step.
	 */
	bool iteration();

	/**
	 * Executes one engine iteration with a host-supplied delta in seconds.
	 * Parameters: p_delta_seconds - finite, nonnegative frame delta.
	 * Returns: True when the engine requests another iteration; false on
	 * invalid input or engine exit request.
	 * Side effects: Processes events and advances the main loop by the given
	 * delta; updates the engine timer sync for the supplied frame time.
	 * Thread safety: Host main thread, after start().
	 * Limitations: Invalid negative/non-finite deltas fail and return false.
	 */
	bool iteration_with_delta(double p_delta_seconds);

	/**
	 * Finalizes the main loop (when started) and unregisters hidden-window
	 * output presentation. Safe to call more than once.
	 * Side effects: Main loop finalize; clears started state.
	 * Thread safety: Host main thread.
	 */
	void stop();

	void focus_out();
	void focus_in();
	void pause();
	void resume();
};

#if defined(LIBGODOT_ENABLED) && (defined(WINDOWS_ENABLED) || defined(LINUXBSD_ENABLED) || defined(MACOS_ENABLED))
class OS;

// 2dog: shared bodies of the desktop libgodot entry points; each platform only supplies how to create its OS
// and how to run one headless editor task.
typedef OS *(*LibGodotCreateOS)(int p_argc, char *p_argv[]);
typedef int (*LibGodotRunTask)(int p_argc, char *p_argv[]);

/**
 * Creates and initializes an embedded desktop Godot instance.
 * Purpose: Shared implementation behind libgodot_create_godot_instance() on
 * desktop platforms; validates arguments, stores the host extension init
 * function, creates the platform OS and runs Main setup.
 * Parameters: p_argc / p_argv - validated process arguments; p_init_func -
 * host GDExtension initialization function; p_create_os - platform factory for
 * the OS singleton.
 * Returns: The new GodotInstance as a GDExtension object pointer, or nullptr
 * on validation/setup/extension-load failure (fully cleaned up).
 * Side effects: Installs the process-wide embedded global state, profilers,
 * OS singleton and engine singletons.
 * Thread safety: Host main thread; only one instance may exist at a time.
 */
GDExtensionObjectPtr libgodot_desktop_create(int p_argc, char *p_argv[], GDExtensionInitializationFunction p_init_func, LibGodotCreateOS p_create_os);

/**
 * Destroys the embedded desktop instance after stopping it and runs engine
 * cleanup.
 * Parameters: p_godot_instance - instance previously returned by
 * libgodot_desktop_create(); any other pointer logs an error and is ignored.
 * Side effects: Deletes the OS singleton and clears embedded global state.
 * Thread safety: Host main thread.
 */
void libgodot_desktop_destroy(GDExtensionObjectPtr p_godot_instance);

/**
 * Runs the headless editor import task for a project in a single-use OS
 * lifetime. Returns -1 in template builds. See libgodot_import_project() in
 * libgodot.h for the public contract.
 * Thread safety: Must not run while an instance exists.
 */
int libgodot_desktop_import_project(const char *p_project_path, int p_extra_argc, const char *p_extra_argv[], LibGodotRunTask p_run);

/**
 * Runs the headless editor pack export task in a single-use OS lifetime.
 * Returns -1 in template builds. See libgodot_export_pack() in libgodot.h for
 * the public contract.
 * Thread safety: Must not run while an instance exists.
 */
int libgodot_desktop_export_pack(const char *p_project_path, const char *p_preset, const char *p_output_path, int p_extra_argc, const char *p_extra_argv[], LibGodotRunTask p_run);
#endif
