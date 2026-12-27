/**************************************************************************/
/*  web_main.cpp                                                          */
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

#include "display_server_web.h"
#include "godot_js.h"
#include "gpu_frame_pacing.h"
#include "os_web.h"
#include "web_loop.h"

#include "core/config/engine.h"
#include "core/io/resource_loader.h"
#include "core/os/main_loop.h"
#include "core/os/os.h"
#include "core/profiling/profiling.h"
#include "main/main.h"

#ifdef TOOLS_ENABLED
#include "core/io/file_access.h"
#include "editor/editor_debugger_server_messageport.h"
#include "editor/editor_node.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h" // SceneTree only forward declares it.
#endif

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#include <cstdlib>

static OS_Web *os = nullptr;
// Next scheduled frame time in microseconds when Engine.max_fps > 0; 0 = uncapped/uninitialized.
static uint64_t target_ticks = 0;

static GpuFramePacing pacing;
static bool main_started = false;
static bool shutdown_complete = false;

// 2dog: ask the JS message-pump scheduler to invoke the next frame after the
// delay computed by the shared web_loop.h policy.
static void schedule_next_iteration(uint64_t p_now_usec, bool p_paced_skip) {
	const int max_fps = Engine::get_singleton()->get_max_fps();
	godot_js_web_loop_arm(godot_web_loop_delay_ms(max_fps, p_now_usec, target_ticks, p_paced_skip));
}

void exit_callback() {
	if (!shutdown_complete) {
		return; // Still waiting.
	}
	if (main_started) {
		Main::cleanup();
		main_started = false;
	}
	int exit_code = OS_Web::get_singleton()->get_exit_code();
	delete os; // We used a normal new, so it needs a normal delete.
	os = nullptr;
	godot_cleanup_profiler();
	emscripten_force_exit(exit_code); // Exit runtime.
}

void cleanup_after_sync() {
	shutdown_complete = true;
}

// One scheduler tick: applies pending canvas resizes, enforces the runtime
// Engine.max_fps cap, consults GPU frame pacing, iterates the engine, and arms the
// next wake. On quit it stops the JS scheduler, drops its keepalive, and hands
// teardown to Emscripten's main loop poller.
void main_loop_callback() {
	uint64_t current_ticks = os->get_ticks_usec();

	bool force_draw = DisplayServerWeb::get_singleton()->check_size_force_redraw();
	if (force_draw) {
		Main::force_redraw();
	}

	// 2dog: runtime Engine.MaxFps pacing for every web template build. The loop is
	// driven by the low-latency message-pump scheduler (see godot_js_web_loop_start)
	// so uncapped production iterates as fast as the work allows while presentation
	// stays display-bound; a positive Engine.MaxFps (URL switch, script, settings UI)
	// is enforced here per iteration, including under PROXY_TO_PTHREAD where Godot's
	// own max_fps skip is compiled out. Changing the cap at runtime therefore takes
	// effect immediately without re-registering the loop.
	const int max_fps = Engine::get_singleton()->get_max_fps();
	if (max_fps > 0) {
		if (target_ticks == 0) {
			target_ticks = current_ticks;
		} else if (!force_draw && current_ticks < target_ticks) {
			schedule_next_iteration(current_ticks, false);
			return; // Skip frame: frame cap.
		}
		if (current_ticks - target_ticks > 1000000) {
			// When the window loses focus, we stop getting updates and accumulate delay.
			// For this reason, if the difference is too big, we reset target ticks to the current ticks.
			target_ticks = current_ticks;
		}
		target_ticks += (uint64_t)(1000000 / max_fps);
	} else {
		target_ticks = 0;
	}

	if (!pacing.begin_frame(true)) {
		schedule_next_iteration(os->get_ticks_usec(), true);
		return; // Skip frame: pipelines are compiling or the GPU queue is full.
	}

	const bool quit = os->main_loop_iterate();
	pacing.end_frame();
	if (quit) {
		// 2dog: the frame grid is our own scheduler now; release its keepalive and
		// hand the final async teardown to emscripten's main loop poller.
		godot_js_web_loop_stop();
		emscripten_runtime_keepalive_pop();
		emscripten_set_main_loop(exit_callback, -1, false);
		godot_js_os_finish_async(cleanup_after_sync);
		return;
	}
	schedule_next_iteration(os->get_ticks_usec(), false);
}

void print_web_header() {
	// Emscripten.
	char *emscripten_version_char = godot_js_emscripten_get_version();
	String emscripten_version = vformat("Emscripten %s", emscripten_version_char);
	// `free()` is used here because it's not memory that was allocated by Godot.
	free(emscripten_version_char);

	// Build features.
	String thread_support = OS::get_singleton()->has_feature("threads")
			? "multi-threaded"
			: "single-threaded";
	String extensions_support = OS::get_singleton()->has_feature("web_extensions")
			? "GDExtension support"
			: "no GDExtension support";

	Vector<String> build_configuration = { emscripten_version, thread_support, extensions_support };
	print_line(vformat("Build configuration: %s.", String(", ").join(build_configuration)));
}

/// When calling main, it is assumed FS is setup and synced.
extern EMSCRIPTEN_KEEPALIVE int godot_web_main(int argc, char *argv[]) {
	godot_init_profiler();

	os = new OS_Web();

#ifdef TOOLS_ENABLED
	EditorNode::add_init_callback(&EditorDebuggerServerMessagePort::initialize);
#endif

	// We must override main when testing is enabled
	TEST_MAIN_OVERRIDE

	Error err = Main::setup(argv[0], argc - 1, &argv[1]);

	// Proper shutdown in case of setup failure.
	if (err != OK) {
		// Will only exit after sync.
		emscripten_set_main_loop(exit_callback, -1, false);
		godot_js_os_finish_async(cleanup_after_sync);
		if (err == ERR_HELP) { // Returned by --help and --version, so success.
			return EXIT_SUCCESS;
		}
		return EXIT_FAILURE;
	}

	print_web_header();

	main_started = true;

	// Ease up compatibility.
	ResourceLoader::set_abort_on_missing_resources(false);

	int ret = Main::start();
	os->set_exit_code(ret);
	os->get_main_loop()->initialize();
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_project_manager_hint() && FileAccess::exists("/tmp/preload.zip")) {
		PackedStringArray ps;
		ps.push_back("/tmp/preload.zip");
		SceneTree::get_singleton()->get_root()->emit_signal(SNAME("files_dropped"), ps);
	}
#endif
	// 2dog: low-latency message-pump main loop instead of requestAnimationFrame or
	// Emscripten's ~1 ms timer grid. Uncapped production iterates as fast as the work
	// allows (presentation stays display-bound) without the browser's ~4 ms nested
	// timer clamp; Engine.MaxFps is enforced per iteration in main_loop_callback for
	// live updates without re-registration. This is also the only place that reaches
	// the loop in a threaded template (main runs in the main pthread's worker global,
	// where page-level rAF overrides do not apply).
	godot_js_web_loop_start(main_loop_callback);
	emscripten_runtime_keepalive_push();
	// Immediately run the first iteration.
	// We are inside an animation frame, we want to immediately draw on the newly setup canvas.
	main_loop_callback();

	return os->get_exit_code();
}
