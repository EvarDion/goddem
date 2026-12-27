/**************************************************************************/
/*  gpu_frame_pacing.h                                                    */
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

#include <cstdint>

// Web-only frame pacing state for the RenderingDevice (WebGPU) path.
//
// During startup the browser compiles pipelines asynchronously, so automatic
// frames are skipped while pipelines are still pending. After the boot phase,
// automatic frames are also skipped when the GPU queue is full; host-driven
// frames (explicit delta) always run. Keeps the loading overlay on screen until
// BOOT_FRAMES complete frames have rendered without skipped draws.
//
// Thread safety: owned and used only by the engine main loop (main thread).
struct GpuFramePacing {
	// Number of complete frames after which the page loading overlay may be dismissed.
	static constexpr uint32_t BOOT_FRAMES = 8;
	// True while waiting for pipelines that were pending on the last skipped frame.
	bool waiting_for_pipelines = false;
	// Automatic frames skipped because the GPU queue was full in the current frame (diagnostics).
	uint32_t gpu_queue_skips = 0;
	// Count of frames that rendered without skipped draws (saturates at BOOT_FRAMES).
	uint32_t complete_frames = 0;
	// RSG::pipeline_skipped_draws sampled at the start of the current frame.
	uint64_t skipped_draws = 0;

	// Queries the live RenderingDevice state and applies the pacing policy.
	// Returns true if the caller should run the frame, false to skip it.
	bool begin_frame(bool p_automatic);
	// Samples whether this frame skipped draws and updates the boot completion
	// state. Returns true for each of the first BOOT_FRAMES complete frames.
	bool end_frame();

	// Pure policy helper, exposed for callers that already gathered device state.
	// p_automatic: frame triggered by the scheduler (not an explicit host delta).
	// p_pending: pipelines are still compiling. p_full: GPU queue is full.
	// p_skipped_draws: current RSG::pipeline_skipped_draws counter.
	// Returns true if the frame should run; otherwise increments gpu_queue_skips
	// when the skip was caused by a full queue.
	bool begin_frame(bool p_automatic, bool p_pending, bool p_full, uint64_t p_skipped_draws) {
		waiting_for_pipelines = waiting_for_pipelines && p_pending;
		if (p_automatic && waiting_for_pipelines) {
			return false;
		}
		if (p_automatic && p_full) {
			gpu_queue_skips++;
			return false;
		}
		skipped_draws = p_skipped_draws;
		return true;
	}

	// Pure state helper: marks the frame complete when the skipped-draw counter
	// did not advance, otherwise records whether pipelines remain pending.
	// Returns true when a frame completes during the boot phase (complete_frames < BOOT_FRAMES).
	bool end_frame(uint64_t p_skipped_draws, bool p_pending) {
		if (complete_frames >= BOOT_FRAMES) {
			return false;
		}
		if (skipped_draws == p_skipped_draws) {
			complete_frames++;
			return true;
		}
		waiting_for_pipelines = p_pending;
		return false;
	}
};
