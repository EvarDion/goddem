// SPDX-License-Identifier: MIT
// 2dog: this file is part of https://2dog.dev

#include "display_server_web.h"
#include "godot_js.h"
#include "gpu_frame_pacing.h"
#include "os_web.h"
#include "web_loop.h"

#include "core/core_globals.h"
#include "core/profiling/profiling.h"

#include "core/config/engine.h"
#include "core/extension/godot_instance.h"
#include "core/extension/libgodot.h"
#include "core/io/resource_loader.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "core/variant/variant.h"
#include "main/main.h"
#include "servers/rendering/rendering_server_globals.h"

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#include <cstdlib>

// Web implementation of the libgodot host API.
//
// A single engine lifetime is represented by `instance`/`os`. Hosts drive the
// engine either by polling libgodot_web_iteration* or by registering a callback
// with libgodot_web_start_main_loop, which is then driven by the low-latency JS
// message-pump scheduler (platform/web/js/libs/library_godot_web_loop.js).
//
// Thread safety: all entry points must be called on the thread that owns the
// engine instance (normally the main browser/worker thread); no locking is
// performed. The message-pump scheduler runs on that same thread's event loop.

static OS_Web *os = nullptr;

static GodotInstance *instance = nullptr;
static GpuFramePacing pacing;
// Timestamp of the previous iterated frame, used only for verbose slow-frame diagnostics.
static uint64_t last_frame_usec = 0;
// Next scheduled frame time in microseconds when Engine.max_fps > 0; 0 = uncapped/uninitialized.
uint64_t target_ticks = 0;
static bool main_loop_active = false;
// True while this host holds an Emscripten runtime keepalive for the main loop.
static bool main_loop_keepalive = false;

extern "C" LIBGODOT_API void libgodot_web_start_main_loop(void (*p_callback)());
extern "C" LIBGODOT_API void libgodot_web_cancel_main_loop();

// Prints the runtime build configuration banner to the JavaScript console.
static void print_web_header() {
	char *emscripten_version_char = godot_js_emscripten_get_version();
	String emscripten_version = vformat("Emscripten %s", emscripten_version_char);
	// 2dog: this value is allocated outside Godot's memory API.
	free(emscripten_version_char);

	String thread_support = OS::get_singleton()->has_feature("threads")
			? "multi-threaded"
			: "single-threaded";
	String extensions_support = OS::get_singleton()->has_feature("web_extensions")
			? "GDExtension support"
			: "no GDExtension support";

	Vector<String> build_configuration = { emscripten_version, thread_support, extensions_support };
	print_line(vformat("Build configuration: %s.", String(", ").join(build_configuration)));
}

// Creates and initializes the single web engine instance.
// p_argv[0] must be the program name; p_init_func is retained across engine
// restarts as the host's libgodot initialization callback.
// Returns the new instance or nullptr on failure (no instance stays alive).
GDExtensionObjectPtr libgodot_create_godot_instance(int p_argc, char *p_argv[], GDExtensionInitializationFunction p_init_func) {
	ERR_FAIL_COND_V_MSG(instance != nullptr, nullptr, "Only one Godot instance may be created at a time.");
	ERR_FAIL_COND_V_MSG(p_argc < 1 || p_argv == nullptr || p_argv[0] == nullptr, nullptr, "libgodot_create_godot_instance needs at least the program name in argv.");

	godot_init_profiler();

	// 2dog: retain process metadata across restarts; each engine lifetime needs a fresh canvas.
	CoreGlobals::global_init_func_libgodot = p_init_func;
	CoreGlobals::engine_reinit_enabled = true;
	CoreGlobals::libgodot_host_instance = true;
	pacing = GpuFramePacing();
	last_frame_usec = 0;
#ifndef PROXY_TO_PTHREAD_ENABLED
	target_ticks = 0;
#endif

	os = new OS_Web();

	if (Main::setup(p_argv[0], p_argc - 1, &p_argv[1], false) == OK) {
		instance = memnew(GodotInstance);
		if (instance->initialize()) {
			print_web_header();

			// 2dog: embedded web hosts may provide resources outside the project pack.
			ResourceLoader::set_abort_on_missing_resources(false);

			return static_cast<GDExtensionObjectPtr>(instance);
		}
		memdelete(instance);
		instance = nullptr;
		Main::cleanup();
	}

	delete os;
	os = nullptr;
	CoreGlobals::global_init_func_libgodot = nullptr;
	CoreGlobals::libgodot_host_instance = false;
	godot_cleanup_profiler();
	return nullptr;
}

// Stops and destroys the instance returned by libgodot_create_godot_instance.
// Cancels any active web main loop first so a stale wake cannot reach freed
// memory. Rejects bogus handles without touching the live instance.
void libgodot_destroy_godot_instance(GDExtensionObjectPtr p_godot_instance) {
	ERR_FAIL_COND_MSG(instance == nullptr || instance != static_cast<GodotInstance *>(p_godot_instance),
			"libgodot_destroy_godot_instance needs the instance returned by libgodot_create_godot_instance.");

	// 2dog: hosts should cancel the loop first; make sure a stale wake cannot reach a freed instance.
	libgodot_web_cancel_main_loop();
	instance->stop();
	memdelete(instance);
	instance = nullptr;
	Main::cleanup();
	delete os;
	os = nullptr;
	CoreGlobals::global_init_func_libgodot = nullptr;
	CoreGlobals::libgodot_host_instance = false;
	godot_cleanup_profiler();
#ifndef PROXY_TO_PTHREAD_ENABLED
	target_ticks = 0;
#endif
}

// Runs one engine frame.
// p_delta_seconds < 0 selects automatic (scheduler-driven) pacing: runtime
// Engine.max_fps is enforced here for every web template, including
// proxy-to-pthread builds where Godot's own guard is compiled out, and frame
// pacing may skip frames while pipelines compile or the GPU queue is full.
// A non-negative delta is host-driven and bypasses fps/pacing skips.
// Returns true when the engine requested shutdown.
static GDExtensionBool web_iteration(double p_delta_seconds) {
	ERR_FAIL_NULL_V(instance, true);
	ERR_FAIL_NULL_V(os, true);
	ERR_FAIL_NULL_V(DisplayServerWeb::get_singleton(), true);
	[[maybe_unused]] const bool automatic = p_delta_seconds < 0.0;
	const uint64_t current_ticks = os->get_ticks_usec();

	bool force_draw = DisplayServerWeb::get_singleton()->check_size_force_redraw();
	if (force_draw) {
		Main::force_redraw();
	}

	// 2dog: runtime Engine.MaxFps pacing on every web build, including proxy-to-pthread.
	// The threaded host registers one message-pump loop and the cap can change live from
	// the settings UI / URL, so the skip has to live here: Godot's own max_fps guard is
	// compiled out under PROXY_TO_PTHREAD_ENABLED. When max_fps is 0 (default, uncapped)
	// every tick iterates, i.e. production-bound like native vsync-off (presentation
	// stays display-bound). A positive cap skips ticks until the elapsed target is reached.
	if (automatic) {
		const int max_fps = Engine::get_singleton()->get_max_fps();
		if (max_fps > 0) {
			if (target_ticks == 0) {
				target_ticks = current_ticks;
			} else if (!force_draw && current_ticks < target_ticks) {
				if (main_loop_active) {
					godot_js_web_loop_arm(godot_web_loop_delay_ms(max_fps, current_ticks, target_ticks, false));
				}
				return false;
			}
			if (current_ticks - target_ticks > 1000000) {
				// 2dog: reset accumulated delay after focus loss.
				target_ticks = current_ticks;
			}
			target_ticks += (uint64_t)(1000000 / max_fps);
		} else {
			target_ticks = 0;
		}
	}

	if (!pacing.begin_frame(automatic)) {
		if (automatic && main_loop_active) {
			godot_js_web_loop_arm(godot_web_loop_delay_ms(Engine::get_singleton()->get_max_fps(), os->get_ticks_usec(), target_ticks, true));
		}
		return false;
	}

	const uint64_t iter_start = is_print_verbose_enabled() ? os->get_ticks_usec() : 0;
	const uint64_t phys_before = is_print_verbose_enabled() ? Engine::get_singleton()->get_physics_frames() : 0;
	const bool exit = os->main_loop_iterate(p_delta_seconds);

	if (is_print_verbose_enabled()) {
		const uint64_t iter_end = os->get_ticks_usec();
		if (pacing.complete_frames >= GpuFramePacing::BOOT_FRAMES && last_frame_usec > 0) {
			const uint64_t wall_usec = iter_end - last_frame_usec;
			const uint64_t cpu_usec = iter_end - iter_start;
			const uint64_t phys_steps = Engine::get_singleton()->get_physics_frames() - phys_before;
			const uint64_t pipe_skips = RSG::pipeline_skipped_draws - pacing.skipped_draws;
			if (wall_usec >= 40000 || cpu_usec >= 25000 || pipe_skips > 0) {
				const Main::FrameTimings &t = Main::last_frame_timings;
				print_line(vformat("WebGPU: slow frame #%d: wall=%.1fms cpu=%.1fms (phys=%d: script=%.1fms jolt=%.1fms, proc=%.1fms, render=%.1fms, tail=%.1fms) gpu_waits=%d pipe_skips=%d",
						(int)Engine::get_singleton()->get_process_frames(), wall_usec / 1000.0, cpu_usec / 1000.0,
						(int)phys_steps, t.phys_script_usec / 1000.0, t.phys_jolt_usec / 1000.0,
						t.process_usec / 1000.0, t.render_usec / 1000.0, t.tail_usec / 1000.0,
						(int)pacing.gpu_queue_skips, (int)pipe_skips));
			}
		}
		last_frame_usec = iter_end;
		pacing.gpu_queue_skips = 0;
	}

	// 2dog: the page's loading screen stays over the first complete frames, which still stall on shader compilation.
	if (pacing.end_frame()) {
		MAIN_THREAD_ASYNC_EM_ASM({ dispatchEvent(new CustomEvent('2dog:frame', { detail : $0 })); }, pacing.complete_frames);
	}
	if (automatic && !exit && main_loop_active) {
		godot_js_web_loop_arm(godot_web_loop_delay_ms(Engine::get_singleton()->get_max_fps(), os->get_ticks_usec(), target_ticks, false));
	}
	return exit;
}

// Automatic frame tick; returns true when the engine requested shutdown.
extern "C" LIBGODOT_API GDExtensionBool libgodot_web_iteration() {
	return web_iteration(-1.0);
}

// Host-driven frame tick with an explicit non-negative delta.
// Invalid deltas (negative, NaN, infinite) are logged and ignored (returns false).
extern "C" LIBGODOT_API GDExtensionBool libgodot_web_iteration_with_delta(double p_delta_seconds) {
	ERR_FAIL_COND_V_MSG(!Math::is_finite(p_delta_seconds) || p_delta_seconds < 0.0, false, "Iteration delta must be finite and nonnegative.");
	return web_iteration(p_delta_seconds);
}

// 2dog: drives p_callback from the low-latency web message-pump scheduler
// (library_godot_web_loop.js). The callback runs one host frame (which calls
// libgodot_web_iteration to iterate) and the automatic iteration below arms the
// next wake, enforcing Engine.MaxFps live without the browser timer clamp.
// Registers p_callback as the repeating web main-loop callback and arms it.
// The Emscripten runtime keepalive is pushed once and released by
// libgodot_web_cancel_main_loop (or the host lifetime teardown).
extern "C" LIBGODOT_API void libgodot_web_start_main_loop(void (*p_callback)()) {
	if (p_callback == nullptr || os == nullptr) {
		return;
	}
	main_loop_active = true;
	if (!main_loop_keepalive) {
		main_loop_keepalive = true;
		emscripten_runtime_keepalive_push();
	}
	godot_js_web_loop_start(p_callback);
}

// Stops scheduler callbacks and releases the keepalive taken by start_main_loop.
extern "C" LIBGODOT_API void libgodot_web_cancel_main_loop() {
	main_loop_active = false;
	godot_js_web_loop_stop();
	if (main_loop_keepalive) {
		main_loop_keepalive = false;
		emscripten_runtime_keepalive_pop();
	}
}
