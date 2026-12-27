/**************************************************************************/
/*  library_godot_web_loop.js                                             */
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

// 2dog: low-latency frame scheduler for the web main loop.
//
// Emscripten's fps > 0 main loop posts itself with setTimeout(0). Browsers clamp
// nested timers below 4 ms, so an uncapped loop pays ~4 ms per frame even when
// the frame itself already took ~27 ms. Instead, this scheduler runs the frame
// callback from a MessageChannel posted task, which has no timer clamp. Positive
// delays are armed with setTimeout from inside the message task, so the timer
// nesting level is reset and short waits keep sub-4 ms precision.
//
// The functions are intentionally not proxied to the page main thread: they run
// on the event loop of the JS global that owns the engine main loop (the page
// window for plain templates, the main pthread worker for proxy-to-pthread
// hosts).

const GodotWebLoop = {
	$GodotWebLoop__deps: ['$GodotRuntime'],
	$GodotWebLoop: {
		callback: null,
		token: 0,
		timer: 0,
		port: null,
	},

	// Registers p_callback and posts the first zero-delay message task.
	// Restarting replaces the callback and invalidates any pending timer via token.
	godot_js_web_loop_start__sig: 'vi',
	godot_js_web_loop_start: function (p_callback) {
		const loop = GodotWebLoop;
		loop.callback = GodotRuntime.get_func(p_callback);
		if (!loop.port) {
			// Posted message tasks are not timers, so the browser timer nesting
			// clamp does not apply to the frame grid.
			const channel = new MessageChannel();
			loop.port = channel.port1;
			channel.port2.onmessage = function (event) {
				const message = event.data;
				if (message[0] !== loop.token || !loop.callback) {
					return;
				}
				const delay = message[1];
				if (delay > 0) {
					loop.timer = setTimeout(function () {
						loop.timer = 0;
						if (message[0] === loop.token && loop.callback) {
							loop.callback();
						}
					}, delay);
					return;
				}
				loop.callback();
			};
		}
		loop.token++;
		if (loop.timer) {
			clearTimeout(loop.timer);
			loop.timer = 0;
		}
		loop.port.postMessage([loop.token, 0]);
	},

	// Schedules the next callback wake. Non-positive delays run from a message task;
	// positive delays arm a fresh setTimeout so browser timer clamping is reset.
	godot_js_web_loop_arm__sig: 'vd',
	godot_js_web_loop_arm: function (p_delay_ms) {
		const loop = GodotWebLoop;
		loop.token++;
		if (loop.timer) {
			clearTimeout(loop.timer);
			loop.timer = 0;
		}
		if (!loop.callback || !loop.port) {
			return;
		}
		loop.port.postMessage([loop.token, p_delay_ms > 0 ? p_delay_ms : 0]);
	},

	// Cancels pending wakes and drops the callback; the MessageChannel port is kept for reuse.
	godot_js_web_loop_stop__sig: 'v',
	godot_js_web_loop_stop: function () {
		const loop = GodotWebLoop;
		loop.token++;
		loop.callback = null;
		if (loop.timer) {
			clearTimeout(loop.timer);
			loop.timer = 0;
		}
	},
};

autoAddDeps(GodotWebLoop, '$GodotWebLoop');
mergeInto(LibraryManager.library, GodotWebLoop);
