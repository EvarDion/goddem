/**************************************************************************/
/*  web_loop.h                                                            */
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

// 2dog: shared scheduling policy for the web frame loop (web_main.cpp template
// entries and libgodot_web.cpp host entries). The JS side
// (library_godot_web_loop.js) invokes the next frame from a posted message task;
// this computes how long that task should wait before running the callback.
// - Uncapped (p_max_fps <= 0): run again immediately on the next posted task;
//   GPU/pipeline-paced skipped frames wait a short timer interval instead of
//   spinning on the message port.
// - Capped (p_max_fps > 0): wake at p_target_ticks, at most 8 ms at a time so
//   force-redraw (canvas resize) stays responsive while sleeping.
static inline double godot_web_loop_delay_ms(int p_max_fps, uint64_t p_now_usec, uint64_t p_target_ticks, bool p_paced_skip) {
	if (p_max_fps <= 0) {
		return p_paced_skip ? 4.0 : 0.0;
	}
	if (p_target_ticks > p_now_usec) {
		const double delay_ms = double(p_target_ticks - p_now_usec) / 1000.0;
		return delay_ms > 8.0 ? 8.0 : delay_ms;
	}
	return 0.0;
}
