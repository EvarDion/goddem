## Hidden-window foreground and pointer regression test for libgodot host.
##
## On X11, spawns the observer helper passed as the first command-line user
## argument, verifies it attaches to the engine's native window, requests the
## foreground through `DisplayServer.window_move_to_foreground()`, and checks
## that the resulting window state matches the second user argument
## ("hidden" vs. mapped). On macOS, verifies that hidden mouse modes preserve
## the logical pointer position and that changing window modes followed by a
## foreground request neither shows the hidden window nor steals focus.
##
## Prints `HIDDEN_WINDOW_TEST_PASSED` and exits with code 0 on success; reports
## an error and exits with code 1 on any failure.
extends Node


## Starts the asynchronous test run once the node is ready.
func _ready() -> void:
	_run.call_deferred()


## Runs the platform-specific hidden-window foreground checks and quits the
## scene tree with the appropriate exit code.
func _run() -> void:
	if DisplayServer.get_name() == "X11":
		var hidden := OS.get_cmdline_user_args()[1] == "hidden"
		var window := DisplayServer.window_get_native_handle(DisplayServer.WINDOW_HANDLE)
		var observer := OS.execute_with_pipe(OS.get_cmdline_user_args()[0], [str(window)])
		if observer.is_empty() or observer.stdio.get_line() != "ready":
			push_error("X11 observer failed to attach")
			get_tree().quit(1)
			return
		DisplayServer.window_move_to_foreground()
		# Complete the foreground request on the engine's X11 connection before checking the observer.
		DisplayServer.mouse_get_position()
		observer.stdio.store_line("check")
		var actual: String = observer.stdio.get_line()
		var expected := "hidden quiet" if hidden else "mapped requested"
		if actual != expected:
			push_error("Expected '%s' after foreground request, got '%s'" % [expected, actual])
			get_tree().quit(1)
			return
	elif DisplayServer.get_name() == "macOS":
		var pointer := DisplayServer.mouse_get_position()
		for mode in [DisplayServer.MOUSE_MODE_CAPTURED, DisplayServer.MOUSE_MODE_CONFINED, DisplayServer.MOUSE_MODE_VISIBLE]:
			DisplayServer.mouse_set_mode(mode)
			DisplayServer.warp_mouse(Vector2i(16, 16))
			if DisplayServer.mouse_get_mode() != mode or DisplayServer.mouse_get_position() != pointer:
				push_error("Hidden mouse mode %d changed the OS pointer or lost its logical mode" % mode)
				get_tree().quit(1)
				return
		for mode in [Window.MODE_MAXIMIZED, Window.MODE_FULLSCREEN, Window.MODE_EXCLUSIVE_FULLSCREEN, Window.MODE_MINIMIZED, Window.MODE_WINDOWED]:
			get_window().mode = mode
			DisplayServer.window_move_to_foreground()
			await get_tree().process_frame
			var window_point := DisplayServer.window_get_position() + Vector2i(16, 16)
			var visible := DisplayServer.get_window_at_screen_position(window_point) == DisplayServer.MAIN_WINDOW_ID
			if DisplayServer.window_get_mode() != mode or get_window().mode != mode or DisplayServer.window_is_focused() or visible:
				push_error("Hidden main window lost mode %d, was shown, or took focus" % mode)
				get_tree().quit(1)
				return
	else:
		push_error("Expected an X11 or macOS display server")
		get_tree().quit(1)
		return
	print("HIDDEN_WINDOW_TEST_PASSED")
	get_tree().quit()
