/**************************************************************************/
/*  core_bind.h                                                           */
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

#include "core/debugger/engine_profiler.h"
#include "core/io/logger.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/class_db.h"
#include "core/object/script_backtrace.h"
#include "core/os/semaphore.h"
#include "core/os/thread.h"
#include "core/templates/safe_refcount.h"
#include "core/variant/typed_array.h"

class MainLoop;

namespace CoreBind {

class ResourceLoader : public Object {
	GDCLASS(ResourceLoader, Object);

protected:
	static void _bind_methods();
	static inline ResourceLoader *singleton = nullptr;

public:
	enum ThreadLoadStatus {
		THREAD_LOAD_INVALID_RESOURCE,
		THREAD_LOAD_IN_PROGRESS,
		THREAD_LOAD_FAILED,
		THREAD_LOAD_LOADED
	};

	enum CacheMode {
		CACHE_MODE_IGNORE,
		CACHE_MODE_REUSE,
		CACHE_MODE_REPLACE,
		CACHE_MODE_IGNORE_DEEP,
		CACHE_MODE_REPLACE_DEEP,
	};

	static ResourceLoader *get_singleton() { return singleton; }

	Error load_threaded_request(const String &p_path, const String &p_type_hint = "", bool p_use_sub_threads = false, CacheMode p_cache_mode = CACHE_MODE_REUSE);
	ThreadLoadStatus load_threaded_get_status(const String &p_path, Array r_progress = ClassDB::default_array_arg);
	Ref<Resource> load_threaded_get(const String &p_path);

	Ref<Resource> load(const String &p_path, const String &p_type_hint = "", CacheMode p_cache_mode = CACHE_MODE_REUSE);
	Vector<String> get_recognized_extensions_for_type(const String &p_type);
	void add_resource_format_loader(RequiredParam<ResourceFormatLoader> p_format_loader, bool p_at_front);
	void remove_resource_format_loader(RequiredParam<ResourceFormatLoader> p_format_loader);
	void set_abort_on_missing_resources(bool p_abort);
	PackedStringArray get_dependencies(const String &p_path);
	bool has_cached(const String &p_path);
	Ref<Resource> get_cached_ref(const String &p_path);
	bool exists(const String &p_path, const String &p_type_hint = "");
	ResourceUID::ID get_resource_uid(const String &p_path);
	String get_resource_type(const String &p_path);

	Vector<String> list_directory(const String &p_directory);

	ResourceLoader() { singleton = this; }
};

class ResourceSaver : public Object {
	GDCLASS(ResourceSaver, Object);

protected:
	static void _bind_methods();
	static inline ResourceSaver *singleton = nullptr;

public:
	enum SaverFlags {
		FLAG_NONE = 0,
		FLAG_RELATIVE_PATHS = 1,
		FLAG_BUNDLE_RESOURCES = 2,
		FLAG_CHANGE_PATH = 4,
		FLAG_OMIT_EDITOR_PROPERTIES = 8,
		FLAG_SAVE_BIG_ENDIAN = 16,
		FLAG_COMPRESS = 32,
		FLAG_REPLACE_SUBRESOURCE_PATHS = 64,
	};

	static ResourceSaver *get_singleton() { return singleton; }

	Error save(RequiredParam<Resource> p_resource, const String &p_path, BitField<SaverFlags> p_flags);
	Error set_uid(const String &p_path, ResourceUID::ID p_uid);
	Vector<String> get_recognized_extensions(RequiredParam<Resource> p_resource);
	void add_resource_format_saver(RequiredParam<ResourceFormatSaver> p_format_saver, bool p_at_front);
	void remove_resource_format_saver(RequiredParam<ResourceFormatSaver> p_format_saver);

	ResourceUID::ID get_resource_id_for_path(const String &p_path, bool p_generate = false);

	ResourceSaver() { singleton = this; }
};

class Logger : public RefCounted {
	GDCLASS(Logger, RefCounted);

public:
	enum ErrorType {
		ERROR_TYPE_ERROR,
		ERROR_TYPE_WARNING,
		ERROR_TYPE_SCRIPT,
		ERROR_TYPE_SHADER,
	};

protected:
	GDVIRTUAL2(_log_message, String, bool);
	GDVIRTUAL8(_log_error, String, String, int, String, String, bool, int, TypedArray<ScriptBacktrace>);
	static void _bind_methods();

public:
	virtual void log_error(const char *p_function, const char *p_file, int p_line, const char *p_code, const char *p_rationale, bool p_editor_notify = false, ErrorType p_type = ERROR_TYPE_ERROR, const TypedArray<ScriptBacktrace> &p_script_backtraces = {});
	virtual void log_message(const String &p_text, bool p_error);
};

class OS : public Object {
	GDCLASS(OS, Object);

	mutable HashMap<String, bool> feature_cache;

	class LoggerBind : public ::Logger {
	public:
		LocalVector<Ref<CoreBind::Logger>> loggers;

		virtual void logv(const char *p_format, va_list p_list, bool p_err) override _PRINTF_FORMAT_ATTRIBUTE_2_0;
		virtual void log_error(const char *p_function, const char *p_file, int p_line, const char *p_code, const char *p_rationale, bool p_editor_notify = false, ErrorType p_type = ERR_ERROR, const Vector<Ref<ScriptBacktrace>> &p_script_backtraces = {}) override;

		void clear() { loggers.clear(); }
	};

	LoggerBind *logger_bind = nullptr;

protected:
	static void _bind_methods();
	static inline OS *singleton = nullptr;

#ifndef DISABLE_DEPRECATED
	Dictionary _execute_with_pipe_bind_compat_94434(const String &p_path, const Vector<String> &p_arguments);

	String _read_string_from_stdin_bind_compat_91201();
	static void _bind_compatibility_methods();
#endif

public:
#ifndef DISABLE_DEPRECATED
	enum RenderingDriver {
		RENDERING_DRIVER_VULKAN,
		RENDERING_DRIVER_OPENGL3,
		RENDERING_DRIVER_D3D12,
		RENDERING_DRIVER_METAL,
	};
#endif // DISABLE_DEPRECATED

	PackedByteArray get_entropy(int p_bytes);
	String get_system_ca_certificates();

	enum StdHandleType {
		STD_HANDLE_INVALID,
		STD_HANDLE_CONSOLE,
		STD_HANDLE_FILE,
		STD_HANDLE_PIPE,
		STD_HANDLE_UNKNOWN,
	};

	virtual PackedStringArray get_connected_midi_inputs();
	virtual void open_midi_inputs();
	virtual void close_midi_inputs();

	void set_low_processor_usage_mode(bool p_enabled);
	bool is_in_low_processor_usage_mode() const;

	void set_low_processor_usage_mode_sleep_usec(int p_usec);
	int get_low_processor_usage_mode_sleep_usec() const;

	void set_delta_smoothing(bool p_enabled);
	bool is_delta_smoothing_enabled() const;

	void alert(const String &p_alert, const String &p_title = "ALERT!");
	void crash(const String &p_message);

	Vector<String> get_system_fonts() const;
	String get_system_font_path(const String &p_font_name, int p_weight = 400, int p_stretch = 100, bool p_italic = false) const;
	Vector<String> get_system_font_path_for_text(const String &p_font_name, const String &p_text, const String &p_locale = String(), const String &p_script = String(), int p_weight = 400, int p_stretch = 100, bool p_italic = false) const;
	String get_executable_path() const;

	String read_string_from_stdin(int64_t p_buffer_size = 1024);
	PackedByteArray read_buffer_from_stdin(int64_t p_buffer_size = 1024);
	StdHandleType get_stdin_type() const;
	StdHandleType get_stdout_type() const;
	StdHandleType get_stderr_type() const;

	int execute(const String &p_path, const Vector<String> &p_arguments, Array r_output = ClassDB::default_array_arg, bool p_read_stderr = false, bool p_open_console = false);
	Dictionary execute_with_pipe(const String &p_path, const Vector<String> &p_arguments, bool p_blocking = true);
	int create_process(const String &p_path, const Vector<String> &p_arguments, bool p_open_console = false);
	int create_instance(const Vector<String> &p_arguments);
	Error open_with_program(const String &p_program_path, const Vector<String> &p_paths);
	Error kill(int p_pid);
	Error shell_open(const String &p_uri);
	Error shell_show_in_file_manager(const String &p_path, bool p_open_folder = true);

	bool is_process_running(int p_pid) const;
	int get_process_exit_code(int p_pid) const;
	int get_process_id() const;

	void set_restart_on_exit(bool p_restart, const Vector<String> &p_restart_arguments = Vector<String>());
	bool is_restart_on_exit_set() const;
	Vector<String> get_restart_on_exit_arguments() const;

	bool has_environment(const String &p_var) const;
	String get_environment(const String &p_var) const;
	void set_environment(const String &p_var, const String &p_value) const;
	void unset_environment(const String &p_var) const;

	String get_name() const;
	String get_distribution_name() const;
	String get_version() const;
	String get_version_alias() const;
	Vector<String> get_cmdline_args();
	Vector<String> get_cmdline_user_args();

	Vector<String> get_video_adapter_driver_info() const;

	String get_locale() const;
	Vector<String> get_preferred_locales() const;
	String get_locale_language() const;

	String get_model_name() const;

	bool is_debug_build() const;

	String get_unique_id() const;

	String get_keycode_string(Key p_code) const;
	bool is_keycode_unicode(char32_t p_unicode) const;
	Key find_keycode_from_string(const String &p_code) const;

	void set_use_file_access_save_and_swap(bool p_enable);

	uint64_t get_static_memory_usage() const;
	uint64_t get_static_memory_peak_usage() const;
	Dictionary get_memory_info() const;

	void delay_usec(int p_usec) const;
	void delay_msec(int p_msec) const;
	uint64_t get_ticks_msec() const;
	uint64_t get_ticks_usec() const;

	bool is_userfs_persistent() const;

	bool is_stdout_verbose() const;

	int get_processor_count() const;
	String get_processor_name() const;

	enum SystemDir {
		SYSTEM_DIR_DESKTOP,
		SYSTEM_DIR_DCIM,
		SYSTEM_DIR_DOCUMENTS,
		SYSTEM_DIR_DOWNLOADS,
		SYSTEM_DIR_MOVIES,
		SYSTEM_DIR_MUSIC,
		SYSTEM_DIR_PICTURES,
		SYSTEM_DIR_RINGTONES,
	};

	String get_system_dir(SystemDir p_dir, bool p_shared_storage = true) const;

	Error move_to_trash(const String &p_path) const;
	String get_user_data_dir() const;
	String get_config_dir() const;
	String get_data_dir() const;
	String get_cache_dir() const;
	String get_temp_dir() const;

	Error set_thread_name(const String &p_name);
	::Thread::ID get_thread_caller_id() const;
	::Thread::ID get_main_thread_id() const;

	bool has_feature(const String &p_feature) const;
	bool is_sandboxed() const;

	bool request_permission(const String &p_name);
	bool request_permissions();
	Vector<String> get_granted_permissions() const;
	void revoke_granted_permissions();

	void add_logger(RequiredParam<Logger> p_logger);
	void remove_logger(RequiredParam<Logger> p_logger);
	void remove_script_loggers(const ScriptLanguage *p_script);

	static OS *get_singleton() { return singleton; }

	OS();
	~OS();
};

class Geometry2D : public Object {
	GDCLASS(Geometry2D, Object);

	static inline Geometry2D *singleton = nullptr;

protected:
	static void _bind_methods();

public:
	static Geometry2D *get_singleton();
	Variant segment_intersects_segment(const Vector2 &p_from_a, const Vector2 &p_to_a, const Vector2 &p_from_b, const Vector2 &p_to_b);
	Variant line_intersects_line(const Vector2 &p_from_a, const Vector2 &p_dir_a, const Vector2 &p_from_b, const Vector2 &p_dir_b);
	Vector<Vector2> get_closest_points_between_segments(const Vector2 &p_p1, const Vector2 &p_q1, const Vector2 &p_p2, const Vector2 &p_q2);
	Vector2 get_closest_point_to_segment(const Vector2 &p_point, const Vector2 &p_a, const Vector2 &p_b);
	Vector2 get_closest_point_to_segment_uncapped(const Vector2 &p_point, const Vector2 &p_a, const Vector2 &p_b);
	bool point_is_inside_triangle(const Vector2 &p_s, const Vector2 &p_a, const Vector2 &p_b, const Vector2 &p_c) const;

	bool is_point_in_circle(const Vector2 &p_point, const Vector2 &p_circle_pos, real_t p_circle_radius);
	real_t segment_intersects_circle(const Vector2 &p_from, const Vector2 &p_to, const Vector2 &p_circle_pos, real_t p_circle_radius);

	bool is_polygon_clockwise(const Vector<Vector2> &p_polygon);
	bool is_point_in_polygon(const Point2 &p_point, const Vector<Vector2> &p_polygon);
	Vector<int> triangulate_polygon(const Vector<Vector2> &p_polygon);
	Vector<int> triangulate_delaunay(const Vector<Vector2> &p_points);
	Vector<Point2> convex_hull(const Vector<Point2> &p_points);
	TypedArray<PackedVector2Array> decompose_polygon_in_convex(const Vector<Vector2> &p_polygon);

	enum PolyBooleanOperation {
		OPERATION_UNION,
		OPERATION_DIFFERENCE,
		OPERATION_INTERSECTION,
		OPERATION_XOR
	};
	// 2D polygon boolean operations.
	TypedArray<PackedVector2Array> merge_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b); // Union (add).
	TypedArray<PackedVector2Array> clip_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b); // Difference (subtract).
	TypedArray<PackedVector2Array> intersect_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b); // Common area (multiply).
	TypedArray<PackedVector2Array> exclude_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b); // All but common area (xor).

	// 2D polyline vs polygon operations.
	TypedArray<PackedVector2Array> clip_polyline_with_polygon(const Vector<Vector2> &p_polyline, const Vector<Vector2> &p_polygon); // Cut.
	TypedArray<PackedVector2Array> intersect_polyline_with_polygon(const Vector<Vector2> &p_polyline, const Vector<Vector2> &p_polygon); // Chop.

	// 2D offset polygons/polylines.
	enum PolyJoinType {
		JOIN_SQUARE,
		JOIN_ROUND,
		JOIN_MITER
	};
	enum PolyEndType {
		END_POLYGON,
		END_JOINED,
		END_BUTT,
		END_SQUARE,
		END_ROUND
	};
	TypedArray<PackedVector2Array> offset_polygon(const Vector<Vector2> &p_polygon, real_t p_delta, PolyJoinType p_join_type = JOIN_SQUARE);
	TypedArray<PackedVector2Array> offset_polyline(const Vector<Vector2> &p_polygon, real_t p_delta, PolyJoinType p_join_type = JOIN_SQUARE, PolyEndType p_end_type = END_SQUARE);

	Dictionary make_atlas(const Vector<Size2> &p_rects);

	TypedArray<Point2i> bresenham_line(const Point2i &p_from, const Point2i &p_to);

	Geometry2D() { singleton = this; }
};

class Geometry3D : public Object {
	GDCLASS(Geometry3D, Object);

	static inline Geometry3D *singleton = nullptr;

protected:
	static void _bind_methods();

public:
	static Geometry3D *get_singleton();
	Vector<Vector3> compute_convex_mesh_points(const TypedArray<Plane> &p_planes);
	TypedArray<Plane> build_box_planes(const Vector3 &p_extents);
	TypedArray<Plane> build_cylinder_planes(float p_radius, float p_height, int p_sides, Vector3::Axis p_axis = Vector3::AXIS_Z);
	TypedArray<Plane> build_capsule_planes(float p_radius, float p_height, int p_sides, int p_lats, Vector3::Axis p_axis = Vector3::AXIS_Z);
	Vector<Vector3> get_closest_points_between_segments(const Vector3 &p_p1, const Vector3 &p_p2, const Vector3 &p_q1, const Vector3 &p_q2);
	Vector3 get_closest_point_to_segment(const Vector3 &p_point, const Vector3 &p_a, const Vector3 &p_b);
	Vector3 get_closest_point_to_segment_uncapped(const Vector3 &p_point, const Vector3 &p_a, const Vector3 &p_b);
	Vector3 get_triangle_barycentric_coords(const Vector3 &p_point, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2);
	Variant ray_intersects_triangle(const Vector3 &p_from, const Vector3 &p_dir, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2);
	Variant segment_intersects_triangle(const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2);

	Vector<Vector3> segment_intersects_sphere(const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_sphere_pos, real_t p_sphere_radius);
	Vector<Vector3> segment_intersects_cylinder(const Vector3 &p_from, const Vector3 &p_to, float p_height, float p_radius);
	Vector<Vector3> segment_intersects_convex(const Vector3 &p_from, const Vector3 &p_to, const TypedArray<Plane> &p_planes);

	Vector<Vector3> clip_polygon(const Vector<Vector3> &p_points, const Plane &p_plane);
	Vector<int32_t> tetrahedralize_delaunay(const Vector<Vector3> &p_points);

	Geometry3D() { singleton = this; }
};

class Marshalls : public Object {
	GDCLASS(Marshalls, Object);

	static inline Marshalls *singleton = nullptr;

protected:
	static void _bind_methods();

public:
	static Marshalls *get_singleton();

	String variant_to_base64(const Variant &p_var, bool p_full_objects = false);
	Variant base64_to_variant(const String &p_str, bool p_allow_objects = false);

	String raw_to_base64(const Vector<uint8_t> &p_arr);
	Vector<uint8_t> base64_to_raw(const String &p_str);

	String utf8_to_base64(const String &p_str);
	String base64_to_utf8(const String &p_str);

	Marshalls() { singleton = this; }
	~Marshalls() { singleton = nullptr; }
};

class Mutex : public RefCounted {
	GDCLASS(Mutex, RefCounted);
	::Mutex mutex;

	static void _bind_methods();

public:
	void lock();
	bool try_lock();
	void unlock();
};

class Semaphore : public RefCounted {
	GDCLASS(Semaphore, RefCounted);
	::Semaphore semaphore;

protected:
	static void _bind_methods();
#ifndef DISABLE_DEPRECATED
	void _post_bind_compat_93605();
	static void _bind_compatibility_methods();
#endif // DISABLE_DEPRECATED

public:
	void wait();
	bool try_wait();
	void post(int p_count = 1);
};

class Thread : public RefCounted {
	GDCLASS(Thread, RefCounted);

protected:
	Variant ret;
	SafeFlag running;
	Callable target_callable;
	::Thread thread;
	static void _bind_methods();
	static void _start_func(void *p_ud);

public:
	enum Priority {
		PRIORITY_LOW,
		PRIORITY_NORMAL,
		PRIORITY_HIGH,
		PRIORITY_MAX
	};

	Error start(const Callable &p_callable, Priority p_priority = PRIORITY_NORMAL);
	String get_id() const;
	bool is_started() const;
	bool is_alive() const;
	Variant wait_to_finish();

	static void set_thread_safety_checks_enabled(bool p_enabled);
	static bool is_main_thread();
};

namespace Special {

class ClassDB : public Object {
	GDCLASS(ClassDB, Object);

protected:
	static void _bind_methods();

public:
	enum APIType {
		API_CORE,
		API_EDITOR,
		API_EXTENSION,
		API_EDITOR_EXTENSION,
		API_NONE,
	};

	PackedStringArray get_class_list() const;
	PackedStringArray get_inheriters_from_class(const StringName &p_class) const;
	StringName get_parent_class(const StringName &p_class) const;
	bool class_exists(const StringName &p_class) const;
	bool is_parent_class(const StringName &p_class, const StringName &p_inherits) const;
	bool can_instantiate(const StringName &p_class) const;
	Variant instantiate(const StringName &p_class) const;

	APIType class_get_api_type(const StringName &p_class) const;
	bool class_has_signal(const StringName &p_class, const StringName &p_signal) const;
	Dictionary class_get_signal(const StringName &p_class, const StringName &p_signal) const;
	TypedArray<Dictionary> class_get_signal_list(const StringName &p_class, bool p_no_inheritance = false) const;

	TypedArray<Dictionary> class_get_property_list(const StringName &p_class, bool p_no_inheritance = false) const;
	StringName class_get_property_getter(const StringName &p_class, const StringName &p_property);
	StringName class_get_property_setter(const StringName &p_class, const StringName &p_property);
	Variant class_get_property(RequiredParam<Object> p_object, const StringName &p_property) const;
	Error class_set_property(RequiredParam<Object> p_object, const StringName &p_property, const Variant &p_value) const;

	Variant class_get_property_default_value(const StringName &p_class, const StringName &p_property) const;

	bool class_has_method(const StringName &p_class, const StringName &p_method, bool p_no_inheritance = false) const;

	int class_get_method_argument_count(const StringName &p_class, const StringName &p_method, bool p_no_inheritance = false) const;

	TypedArray<Dictionary> class_get_method_list(const StringName &p_class, bool p_no_inheritance = false) const;
	Variant class_call_static(const Variant **p_arguments, int p_argcount, Callable::CallError &r_call_error);

	PackedStringArray class_get_integer_constant_list(const StringName &p_class, bool p_no_inheritance = false) const;
	bool class_has_integer_constant(const StringName &p_class, const StringName &p_name) const;
	int64_t class_get_integer_constant(const StringName &p_class, const StringName &p_name) const;

	bool class_has_enum(const StringName &p_class, const StringName &p_name, bool p_no_inheritance = false) const;
	PackedStringArray class_get_enum_list(const StringName &p_class, bool p_no_inheritance = false) const;
	PackedStringArray class_get_enum_constants(const StringName &p_class, const StringName &p_enum, bool p_no_inheritance = false) const;
	StringName class_get_integer_constant_enum(const StringName &p_class, const StringName &p_name, bool p_no_inheritance = false) const;

	bool is_class_enum_bitfield(const StringName &p_class, const StringName &p_enum, bool p_no_inheritance = false) const;

	bool is_class_enabled(const StringName &p_class) const;
	bool is_class_exposed(const StringName &p_class) const;

#ifdef TOOLS_ENABLED
	virtual void get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const override;
#endif
};

} // namespace Special

class Engine : public Object {
	GDCLASS(Engine, Object);

protected:
	static void _bind_methods();
	static inline Engine *singleton = nullptr;

public:
	static Engine *get_singleton() { return singleton; }
	void set_physics_ticks_per_second(int p_ips);
	int get_physics_ticks_per_second() const;

	void set_max_physics_steps_per_frame(int p_max_physics_steps);
	int get_max_physics_steps_per_frame() const;

	void set_physics_jitter_fix(double p_threshold);
	double get_physics_jitter_fix() const;
	double get_physics_interpolation_fraction() const;

	void set_max_fps(int p_fps);
	int get_max_fps() const;

	/**
	 * Sets the process-wide GPI CPU-SIMD switch.
	 * Purpose: GDScript-facing toggle for A/B testing the SIMD and scalar paths.
	 * Parameters: p_enabled - true enables SIMD dispatch; false forces scalar.
	 * Returns: Nothing.
	 * Side effects: Updates the global GPI SIMD flag; the renderer sees the
	 * change on the next frame.
	 * Thread safety: Safe from any thread (atomic store); call at a frame
	 * boundary for deterministic measurements.
	 * Performance: O(1).
	 * Limitations: Does not change the selected backend; it only gates dispatch.
	 */
	void set_gpi_simd_enabled(bool p_enabled);

	/**
	 * Returns whether GPI CPU-SIMD dispatch is enabled.
	 * Purpose: GDScript-facing getter matching set_gpi_simd_enabled().
	 * Parameters: None.
	 * Returns: true when SIMD dispatch is enabled.
	 * Side effects: None.
	 * Thread safety: Safe from any thread (atomic relaxed load).
	 * Performance: O(1).
	 * Limitations: Reports the switch, not whether the CPU supports SIMD.
	 */
	bool is_gpi_simd_enabled() const;

	/**
	 * Returns a snapshot of GPI dispatch counters and the active backend.
	 * Purpose: Lets benchmarks and diagnostics prove which GPI path executed.
	 * Parameters: None.
	 * Returns: Dictionary with backend, simd_calls, scalar_calls, simd_elements
	 * and scalar_elements.
	 * Side effects: Allocates a Dictionary and String.
	 * Thread safety: Safe from any thread; counters are atomic and the result
	 * is a best-effort snapshot.
	 * Performance: Allocates; use outside hot loops.
	 * Limitations: Counters only include calls that went through GPI; integrated
	 * call sites may bypass GPI when SIMD is disabled.
	 */
	Dictionary get_gpi_dispatch_stats() const;

	/**
	 * Returns the active GPI backend name.
	 * Purpose: GDScript-facing diagnostics for the runtime-selected backend.
	 * Parameters: None.
	 * Returns: "avx2", "sse2", "neon", "wasm_simd128" or "scalar".
	 * Side effects: None.
	 * Thread safety: Safe from any thread; reads cached dispatch state.
	 * Performance: O(1) plus String construction.
	 * Limitations: Reports DISABLED/SCALAR when the SIMD switch is off.
	 */
	String get_gpi_active_backend() const;

	/**
	 * Resets the GPI dispatch counters to zero.
	 * Purpose: Lets a benchmark start a fresh measurement window.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Atomically stores zero into all dispatch counters.
	 * Thread safety: Safe from any thread; concurrent calls race benignly.
	 * Performance: O(1).
	 * Limitations: Does not reset backend selection or the SIMD switch.
	 */
	void reset_gpi_dispatch_stats();

	/**
	 * Sets the master GDR mode from a string.
	 * Purpose: GDScript-facing setter for the opt-in GDR pipeline switch.
	 * Parameters: p_mode - "disabled", "auto" or "enabled" (case-insensitive).
	 * Returns: Nothing; invalid values are reported with ERR_PRINT and ignored.
	 * Side effects: Updates GDR runtime state and recomputes the stage mask.
	 * Thread safety: Call at a frame boundary; not safe during active render.
	 * Performance: O(STAGE_MAX); not for per-frame use.
	 * Limitations: Does not check renderer support; unsupported stages stay
	 * on their CPU fallback.
	 */
	void set_gdr_mode(const String &p_mode);

	/**
	 * Returns the current master GDR mode name.
	 * Purpose: GDScript-facing getter for diagnostics and benchmark logs.
	 * Parameters: None.
	 * Returns: "Disabled", "Auto" or "Enabled".
	 * Side effects: None.
	 * Thread safety: Safe from any thread (atomic relaxed load).
	 * Performance: O(1).
	 * Limitations: None.
	 */
	String get_gdr_mode() const;

	/**
	 * Sets the global Bone VAT animation backend from a string.
	 * Purpose: Opt-in switch selecting legacy or VAT resolution for animation.
	 * Parameters: p_mode - "default"/"legacy" or "vat"/"enabled".
	 * Returns: Nothing; invalid values are reported and ignored.
	 * Side effects: Updates the atomic backend mode; call at frame boundary.
	 * Thread safety: Main thread API; backend load is atomic.
	 * Performance: O(1).
	 * Limitations: Per-entity overrides and unsupported assets can still use legacy.
	 */
	void set_animation_backend(const String &p_mode);

	/**
	 * Returns the current global animation backend name ("Default" or "VAT").
	 * Thread safety: Any thread; atomic load.
	 */
	String get_animation_backend() const;

	/**
	 * Computes normalized Bone VAT/SAT timeline phase for a clip time.
	 * Purpose: Shared phase math for shadow fields that follow the engine VAT
	 * timeline without owning a skeleton instance.
	 * Parameters: p_time - clip time in seconds; p_duration - effective clip
	 * duration; p_looping - wrap into [0,1) when true, clamp when false.
	 * Returns: Normalized timeline phase in [0,1).
	 * Side effects: None.
	 * Thread safety: Safe from any thread (pure math).
	 * Performance: O(1).
	 * Limitations: Returns 0 for non-positive/non-finite duration.
	 */
	double bonevat_timeline_phase(double p_time, double p_duration, bool p_looping) const;

	/**
	 * Maps a clip time/duration onto adjacent temporal SAT sample indices.
	 * Purpose: GDScript-facing equivalent of BoneVatAnimationTimeline.ComputeSample.
	 * Parameters: p_time/p_duration/p_looping - timeline state; p_sample_count -
	 * number of temporal samples (at least 2).
	 * Returns: Dictionary with valid, phase, index0, index1, alpha,
	 * sample_count; valid=false when sample_count<2 or duration<=0.
	 * Side effects: None.
	 * Thread safety: Pure math.
	 * Performance: O(1).
	 * Limitations: Only the temporal dimension is mapped; yaw/elevation rows
	 * stay separate.
	 */
	Dictionary bonevat_compute_timeline_sample(double p_time, double p_duration, bool p_looping, int p_sample_count) const;

	/**
	 * Validates/loads an external SAT packed_v1 SDF atlas asset.
	 * Purpose: Engine acceptance/diagnostics for SAT atlas metadata/image assets.
	 * Parameters: p_path - .json metadata path (sibling .dds/.png atlas).
	 * Returns: Dictionary with ok/error plus asset metadata on success.
	 * Side effects: Caches the decoded atlas asset on success.
	 * Thread safety: Main thread only.
	 * Performance: One-time decode per path.
	 * Limitations: Accepts packed_v1 SDF assets only.
	 */
	Dictionary bonevat_validate_sat_asset(const String &p_path) const;

	/**
	 * Validates/loads an external bvat_temporal_sdf_v1 atlas asset.
	 * Purpose: Engine acceptance/diagnostics for temporal SDF assets.
	 * Parameters: p_path - .json metadata path (sibling .png atlas).
	 * Returns: Dictionary with ok/error plus asset metadata on success.
	 * Side effects: Caches the decoded temporal atlas on success.
	 * Thread safety: Main thread only.
	 * Performance: One-time decode per path.
	 * Limitations: Accepts temporal_grid_v1 assets only.
	 */
	Dictionary bonevat_validate_temporal_sat_asset(const String &p_path) const;

	/**
	 * Sets one stage's Inherit/Disabled/Enabled override from strings.
	 * Purpose: GDScript-facing per-stage switch for A/B testing/debugging.
	 * Parameters: p_stage - stage key ("gpu_indirect_draw", etc.);
	 * p_override - "inherit", "disabled" or "enabled".
	 * Returns: true on success; false (with ERR_PRINT) on unknown stage or
	 * override.
	 * Side effects: Updates the stage override and recomputes the stage mask.
	 * Thread safety: Call at a frame boundary; not safe during active render.
	 * Performance: O(STAGE_MAX) mask recompute; not for per-frame use.
	 * Limitations: Overrides are subject to backend capability checks.
	 */
	bool set_gdr_stage_override(const String &p_stage, const String &p_override);

	/**
	 * Returns the configured override name for a stage.
	 * Purpose: GDScript-facing diagnostic getter for the explicit override.
	 * Parameters: p_stage - stage key.
	 * Returns: "Inherit", "Disabled", "Enabled" or "Unknown" for bad keys.
	 * Side effects: None.
	 * Thread safety: Safe from any thread (atomic relaxed load).
	 * Performance: Linear stage lookup; not for hot paths.
	 * Limitations: Reports the override, not the effective enabled state.
	 */
	String get_gdr_stage_override(const String &p_stage) const;

	/**
	 * Reports whether a stage is effectively enabled right now.
	 * Purpose: GDScript-facing query combining mode, override and capability.
	 * Parameters: p_stage - stage key.
	 * Returns: true when the stage's GPU backend is active; false for
	 * disabled/unsupported/unknown stages.
	 * Side effects: None.
	 * Thread safety: Safe from any thread (atomic mask load).
	 * Performance: Linear stage lookup plus O(1) mask test.
	 * Limitations: Does not evaluate Auto-mode workload thresholds.
	 */
	bool is_gdr_stage_enabled(const String &p_stage) const;

	/**
	 * Returns a diagnostic snapshot of all GDR stages.
	 * Purpose: GDScript-facing dump of mode, overrides, support and effective
	 * state for HUD/benchmark logging.
	 * Parameters: None.
	 * Returns: Dictionary with "mode", per-stage dictionaries and
	 * "debug_validation".
	 * Side effects: Allocates nested Dictionaries/Variants.
	 * Thread safety: Safe from any thread; best-effort snapshot.
	 * Performance: Allocates; not for hot paths.
	 * Limitations: Display names only, no raw enum values.
	 */
	Dictionary get_gdr_effective_stages() const;

	/**
	 * Sets whether optional GDR debug validation is enabled.
	 * Purpose: GDScript-facing toggle for extra validation checks in GPU
	 * stage backends.
	 * Parameters: p_enabled - requested validation state.
	 * Returns: Nothing.
	 * Side effects: Updates the global GDR debug-validation flag.
	 * Thread safety: Atomic store; readers see the change on next check.
	 * Performance: O(1).
	 * Limitations: Backends without validation support ignore the flag.
	 */
	void set_gdr_debug_validation(bool p_enabled);

	/**
	 * Returns whether GDR debug validation is enabled.
	 * Purpose: GDScript-facing getter for the validation flag.
	 * Parameters: None.
	 * Returns: true when optional validation is enabled.
	 * Side effects: None.
	 * Thread safety: Safe from any thread (atomic relaxed load).
	 * Performance: O(1).
	 * Limitations: None.
	 */
	bool is_gdr_debug_validation_enabled() const;

	/**
	 * Sets whether directional shadow maps update each frame.
	 * Purpose: GDScript-facing toggle for the directional-shadow measurement
	 * switch so a harness can price the per-frame directional shadow pass.
	 * Parameters: p_enabled - true (default) updates; false freezes the shadow.
	 * Returns: Nothing.
	 * Side effects: Updates the global directional-shadow update flag.
	 * Thread safety: Atomic store; the renderer sees the change next frame.
	 * Performance: O(1).
	 * Limitations: Freezing leaves the directional shadow stale; measurement only.
	 */
	void set_gdr_directional_shadow_update(bool p_enabled);

	/**
	 * Returns whether directional shadow maps update each frame.
	 * Purpose: GDScript-facing getter for the directional-shadow switch.
	 * Parameters: None.
	 * Returns: true when directional shadows rebuild each frame; false when frozen.
	 * Side effects: None.
	 * Thread safety: Any thread (atomic relaxed load).
	 * Performance: O(1).
	 * Limitations: None.
	 */
	bool is_gdr_directional_shadow_update_enabled() const;

	/**
	 * Sets the directional shadow refresh interval in frames.
	 * Purpose: GDScript-facing stagger for the directional shadow refresh so a
	 * harness/owner can bound its per-frame cost.
	 * Parameters: p_interval - frames between refreshes; < 1 clamps to 1. The
	 * value 2 is a known defect and is rejected (forced to 1 with a warning,
	 * never a hard error) so callers cannot trap the application.
	 * Returns: Nothing.
	 * Side effects: Updates the global directional-shadow interval.
	 * Thread safety: Atomic store; the renderer sees the change next frame.
	 * Performance: O(1).
	 * Limitations: A larger interval increases shadow lag; opt-in only.
	 */
	void set_gdr_directional_shadow_update_interval(int p_interval);

	/**
	 * Returns the directional shadow refresh interval in frames.
	 * Purpose: GDScript-facing getter for the directional-shadow stagger.
	 * Parameters: None.
	 * Returns: Refresh interval N >= 1 (1 = every frame).
	 * Side effects: None.
	 * Thread safety: Any thread (atomic relaxed load).
	 * Performance: O(1).
	 * Limitations: None.
	 */
	int get_gdr_directional_shadow_update_interval() const;

	/**
	 * Sets the built-in animation LOD frequency profile from a string.
	 * Purpose: GDScript-facing runtime/CLI-equivalent switch for balanced vs
	 * aggressive POC profiles without editing project settings.
	 * Parameters: p_profile - "balanced"/"aggressive" (case-insensitive).
	 * Returns: true on success; false (with ERR_PRINT) on invalid input.
	 * Side effects: Updates the GDR profile atomic.
	 * Thread safety: Call at a frame boundary; not safe during active render.
	 * Performance: Constant time.
	 * Limitations: Only the two POC profiles are supported.
	 */
	bool set_gdr_animation_lod_profile(const String &p_profile);

	/**
	 * Returns the active animation LOD profile name.
	 * Purpose: Exposes effective profile for tests/diagnostics.
	 * Parameters: None.
	 * Returns: "Balanced" or "Aggressive".
	 * Side effects: None.
	 * Thread safety: Any thread (atomic load).
	 * Performance: Constant time.
	 * Limitations: Display name only.
	 */
	String get_gdr_animation_lod_profile() const;

	/**
	 * Sets the animation scheduler algorithm from a string.
	 * Purpose: Lets scripts/tests switch between disabled and phase-bucket
	 * scheduling independently of the GDR stage toggle and future policies.
	 * Parameters: p_mode - "disabled"/"phase_buckets" (case-insensitive).
	 * Returns: true on success; false with ERR_PRINT on invalid input.
	 * Side effects: Stores the scheduler mode atomic; applied next frame.
	 * Thread safety: Call at a frame boundary.
	 * Performance: Constant time.
	 * Limitations: Only implemented scheduler policies are accepted.
	 */
	bool set_gdr_animation_scheduler_mode(const String &p_mode);

	/**
	 * Returns the active animation scheduler mode name.
	 * Purpose: Diagnostic/test getter without allocating policy internals.
	 * Parameters: None.
	 * Returns: "Disabled" or "PhaseBuckets".
	 * Side effects: None.
	 * Thread safety: Any thread (atomic load).
	 * Performance: Constant time.
	 * Limitations: Display name only.
	 */
	String get_gdr_animation_scheduler_mode() const;

	/**
	 * Sets the requested animation bucket count.
	 * Purpose: Runtime/CLI switch for forced 1/2/4/8/16 buckets or Auto.
	 * Parameters: p_buckets - "auto", "1", "2", "4", "8" or "16".
	 * Returns: true on success; false with ERR_PRINT on invalid input.
	 * Side effects: Stores bucket request; applied at next frame boundary.
	 * Thread safety: Call at a frame boundary.
	 * Performance: Constant time.
	 * Limitations: Does not immediately move skeleton phases.
	 */
	bool set_gdr_animation_lod_buckets(const String &p_buckets);

	/**
	 * Returns the configured bucket setting name.
	 * Purpose: Diagnostics/CLI round-trip for the current bucket request.
	 * Parameters: None.
	 * Returns: "Auto", "1", "2", "4", "8" or "16".
	 * Side effects: Allocates a short String.
	 * Thread safety: Any thread (atomic load).
	 * Performance: Not a hot path.
	 * Limitations: Does not report the active auto controller bucket count.
	 */
	String get_gdr_animation_lod_buckets() const;

	/**
	 * Sets the LOD0 bucket policy.
	 * Purpose: Lets tests compare uniform bucketing with LOD0 preservation.
	 * Parameters: p_policy - "bucket" or "preserve".
	 * Returns: true on success; false with ERR_PRINT on invalid input.
	 * Side effects: Stores LOD0 policy atomic.
	 * Thread safety: Call at a frame boundary.
	 * Performance: Constant time.
	 * Limitations: Only bucket/preserve policies exist.
	 */
	bool set_gdr_animation_lod0_policy(const String &p_policy);

	/**
	 * Returns the LOD0 bucket policy name.
	 * Purpose: Diagnostic getter for active LOD0 behavior.
	 * Parameters: None.
	 * Returns: "Bucket" or "Preserve".
	 * Side effects: None.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: Display name only.
	 */
	String get_gdr_animation_lod0_policy() const;

	/**
	 * Sets the animation processing budget used by adaptive bucketing.
	 * Purpose: Runtime tuning of the animation milliseconds budget.
	 * Parameters: p_budget_ms - positive budget in milliseconds.
	 * Returns: true on success; false for non-positive input.
	 * Side effects: Stores budget atomic.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: Does not reset controller EWMA immediately.
	 */
	bool set_gdr_animation_lod_budget_ms(double p_budget_ms);

	/**
	 * Returns the animation processing budget in milliseconds.
	 * Purpose: Diagnostics/test getter for the controller budget.
	 * Parameters: None.
	 * Returns: Current budget.
	 * Side effects: None.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: None.
	 */
	double get_gdr_animation_lod_budget_ms() const;

	/**
	 * Sets the minimum effective pose refresh rate used by Auto bucketing.
	 * Purpose: Caps automatic bucket growth so low-FPS scenes stay smooth.
	 * Parameters: p_min_pose_hz - non-negative refresh rate; zero disables.
	 * Returns: true on success; false for negative input.
	 * Side effects: Stores the controller guard atomic.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: Forced bucket requests bypass the guard.
	 */
	bool set_gdr_animation_lod_min_pose_hz(double p_min_pose_hz);

	/**
	 * Returns the Auto minimum effective pose refresh rate.
	 * Purpose: Diagnostics/test getter for the smoothness guard.
	 * Parameters: None.
	 * Returns: Minimum refresh rate in Hz; zero means disabled.
	 * Side effects: None.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: None.
	 */
	double get_gdr_animation_lod_min_pose_hz() const;

	/**
	 * Enables or disables animation LOD diagnostic counters.
	 * Purpose: Keeps hot-path instrumentation gated for clean performance runs.
	 * Parameters: p_enabled - requested state.
	 * Returns: Nothing.
	 * Side effects: Stores diagnostics atomic.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: Existing counters are not cleared.
	 */
	void set_gdr_animation_lod_diagnostics_enabled(bool p_enabled);

	/**
	 * Returns whether animation LOD diagnostic counters are enabled.
	 * Purpose: Test/benchmark diagnostics toggle query.
	 * Parameters: None.
	 * Returns: Current diagnostics flag.
	 * Side effects: None.
	 * Thread safety: Any thread.
	 * Performance: Constant time.
	 * Limitations: None.
	 */
	bool is_gdr_animation_lod_diagnostics_enabled() const;

	/**
	 * Returns animation LOD scheduler diagnostic counters.
	 * Purpose: GDScript-facing POC validation/benchmark diagnostics.
	 * Parameters: None.
	 * Returns: Dictionary of evaluated/skipped counts per LOD and off-screen
	 * totals.
	 * Side effects: Allocates a Dictionary.
	 * Thread safety: Any thread; best-effort atomic snapshot.
	 * Performance: Not a hot path.
	 * Limitations: Counters are process-wide since reset.
	 */
	Dictionary get_gdr_animation_lod_stats() const;

	/**
	 * Resets animation LOD scheduler diagnostic counters.
	 * Purpose: Clears counters between test phases.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Resets diagnostic atomics.
	 * Thread safety: Any thread; atomic stores.
	 * Performance: Constant size loop.
	 * Limitations: Call at phase boundaries.
	 */
	void reset_gdr_animation_lod_stats();

	/**
	 * Resets adaptive animation LOD controller state to startup baseline.
	 * Purpose: Restarts Auto adaptation without clearing diagnostics/settings.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Returns Auto to bucket count 1 and clears controller history.
	 * Thread safety: Main thread (or frame boundary) only.
	 * Performance: Constant time.
	 * Limitations: Permanent skeleton phases are preserved.
	 */
	void reset_gdr_animation_lod_controller();

	/**
	 * Atomically replaces the SAT shadow LOD configuration.
	 * Purpose: Engine-owned configuration for shadow LOD distance bands,
	 * per-level native/atlas mapping and debug tint palette.
	 * Parameters: p_distances - level_count-1 strictly increasing upper
	 * boundaries in metres; p_atlas_map - level_count entries (-1 native, >= 0
	 * atlas LOD index); p_tints - optional display tints (padded with defaults);
	 * p_hysteresis - boundary hysteresis ratio in [0, 0.5].
	 * Returns: true on success; false (config unchanged, ERR_PRINT via caller
	 * diagnostics) on invalid sizes or values.
	 * Side effects: Updates engine shadow LOD config and tint-disabled state is
	 * preserved.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(level_count).
	 * Limitations: Does not verify atlas indices exist in any atlas asset.
	 */
	bool set_sat_shadow_lod_config(const PackedFloat32Array &p_distances, const PackedInt32Array &p_atlas_map, const PackedColorArray &p_tints, double p_hysteresis);

	/**
	 * Returns the complete SAT shadow LOD configuration snapshot.
	 * Purpose: Diagnostics/HUD/logging accessor.
	 * Parameters: None.
	 * Returns: Dictionary with lod_count, lod_distances, lod_atlas_map,
	 * lod_tints, hysteresis and tint_enabled.
	 * Side effects: Allocates a Dictionary and copies packed arrays.
	 * Thread safety: Thread-safe (atomic snapshot copy).
	 * Performance: Not a hot path.
	 * Limitations: Snapshot is immediately stale if another thread edits config.
	 */
	Dictionary get_sat_shadow_lod_config() const;

	/**
	 * Returns the configured SAT shadow LOD level count.
	 * Purpose: Lets scripts size per-level data and validate indices.
	 * Parameters: None.
	 * Returns: Number of shadow LOD levels (1..8).
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: None.
	 */
	int get_sat_shadow_lod_count() const;

	/**
	 * Returns the SAT shadow LOD boundary distances in metres.
	 * Purpose: Exposes distance bands for HUD sliders and diagnostics.
	 * Parameters: None.
	 * Returns: PackedFloat32Array with level_count-1 strictly increasing bounds.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: Small array copy.
	 * Limitations: None.
	 */
	PackedFloat32Array get_sat_shadow_lod_distances() const;

	/**
	 * Replaces SAT shadow LOD boundary distances for the current level count.
	 * Purpose: Live boundary tuning without changing level count.
	 * Parameters: p_distances - exactly level_count-1 increasing positive floats.
	 * Returns: true on success; false (unchanged) on size/value errors.
	 * Side effects: Updates engine config.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(level_count).
	 * Limitations: Cannot add/remove levels; use set_sat_shadow_lod_config.
	 */
	bool set_sat_shadow_lod_distances(const PackedFloat32Array &p_distances);

	/**
	 * Returns the per-level SAT shadow atlas mapping.
	 * Purpose: Exposes which LOD levels use native shadows vs atlas entries.
	 * Parameters: None.
	 * Returns: PackedInt32Array with -1 (native) or atlas LOD index per level.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: Small array copy.
	 * Limitations: None.
	 */
	PackedInt32Array get_sat_shadow_lod_atlas_map() const;

	/**
	 * Replaces the SAT shadow LOD atlas mapping for the current level count.
	 * Purpose: Runtime remapping of existing levels between native and atlas.
	 * Parameters: p_atlas_map - exactly level_count entries >= -1.
	 * Returns: true on success; false (unchanged) on size/value errors.
	 * Side effects: Updates engine config.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(level_count).
	 * Limitations: Cannot change level count.
	 */
	bool set_sat_shadow_lod_atlas_map(const PackedInt32Array &p_atlas_map);

	/**
	 * Returns the per-level debug tint palette.
	 * Purpose: Exposes configured shadow LOD debug colours.
	 * Parameters: None.
	 * Returns: PackedColorArray with one display shadow colour per level.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: Small array copy.
	 * Limitations: Tints only apply when tint_enabled is true.
	 */
	PackedColorArray get_sat_shadow_lod_tints() const;

	/**
	 * Replaces the SAT shadow LOD debug tint palette.
	 * Purpose: Lets tools customize per-level debug colours at runtime.
	 * Parameters: p_tints - display colours; normalized to the current level
	 * count using built-in defaults for missing entries.
	 * Returns: true (always accepted).
	 * Side effects: Updates engine config.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(level_count).
	 * Limitations: Does not enable tinting.
	 */
	bool set_sat_shadow_lod_tints(const PackedColorArray &p_tints);

	/**
	 * Returns one SAT shadow LOD level's configured debug tint.
	 * Purpose: Convenience per-level accessor.
	 * Parameters: p_lod - shadow LOD level index.
	 * Returns: Configured or default palette colour (independent of tint_enabled).
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: Out-of-range indices return the default palette colour.
	 */
	Color get_sat_shadow_lod_tint(int p_lod) const;

	/**
	 * Returns the effective display tint renderers should apply for a level.
	 * Purpose: Centralizes the tint_enabled gate.
	 * Parameters: p_lod - shadow LOD level index.
	 * Returns: Black when tinting is disabled or index is invalid; otherwise
	 * the level's configured tint.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: Native-shadow levels ignore SAT tinting.
	 */
	Color get_sat_shadow_lod_shadow_color(int p_lod) const;

	/**
	 * Enables or disables per-level debug shadow tinting.
	 * Purpose: Runtime/HUD debug toggle.
	 * Parameters: p_enabled - true to apply configured tints.
	 * Returns: Nothing.
	 * Side effects: Updates tint_enabled.
	 * Thread safety: Thread-safe; consumers refresh materials at frame boundary.
	 * Performance: O(1).
	 * Limitations: Renderers must re-read colors after toggling.
	 */
	void set_sat_shadow_lod_tint_enabled(bool p_enabled);

	/**
	 * Returns whether per-level debug shadow tinting is enabled.
	 * Purpose: Queries current debug tint state.
	 * Parameters: None.
	 * Returns: true when configured tints are applied.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: None.
	 */
	bool is_sat_shadow_lod_tint_enabled() const;

	/**
	 * Sets the default SAT shadow opacity.
	 * Purpose: Engine-owned default darkness for SAT shadow overlays (0..1).
	 * Parameters: p_opacity - opacity in [0, 1]; 0 invisible, 1 full silhouette.
	 * Returns: true on success; false (unchanged) when outside [0, 1].
	 * Side effects: Updates engine opacity state; renderers refresh materials.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(1).
	 * Limitations: Native-shadow LOD levels are unaffected.
	 */
	bool set_sat_shadow_opacity(double p_opacity);

	/**
	 * Returns the active SAT shadow opacity.
	 * Purpose: Exposes engine default/current opacity to renderers and HUDs.
	 * Parameters: None.
	 * Returns: Opacity in [0, 1] (default 0.9).
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: None.
	 */
	double get_sat_shadow_opacity() const;

	/**
	 * Sets the SAT shadow LOD boundary hysteresis ratio.
	 * Purpose: Controls boundary anti-popping ratio.
	 * Parameters: p_hysteresis - ratio in [0, 0.5].
	 * Returns: true on success; false (unchanged) when out of range.
	 * Side effects: Updates engine config.
	 * Thread safety: Thread-safe; call at a frame boundary.
	 * Performance: O(1).
	 * Limitations: Zero disables hysteresis.
	 */
	bool set_sat_shadow_lod_hysteresis(double p_hysteresis);

	/**
	 * Returns the SAT shadow LOD boundary hysteresis ratio.
	 * Purpose: Diagnostics/HUD accessor.
	 * Parameters: None.
	 * Returns: Active ratio in [0, 0.5].
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: None.
	 */
	double get_sat_shadow_lod_hysteresis() const;

	/**
	 * Resolves the shadow LOD level for a camera distance.
	 * Purpose: Engine-authoritative distance-to-level classification with
	 * boundary hysteresis.
	 * Parameters: p_distance - camera distance in metres; p_previous_lod -
	 * previous level for hysteresis, or negative to ignore hysteresis.
	 * Returns: Shadow LOD level index in 0..level_count-1.
	 * Side effects: None.
	 * Thread safety: Thread-safe (snapshot under mutex).
	 * Performance: O(level_count); call on LOD rescans, not per-object loops.
	 * Limitations: Caller supplies the object distance metric.
	 */
	int resolve_sat_shadow_lod(double p_distance, int p_previous_lod = -1) const;

	/**
	 * Resolves shadow LOD levels for a batch of camera distances.
	 * Purpose: Classifies many objects in one engine call with the same
	 * hysteresis rules as resolve_sat_shadow_lod(), for SAT scan/rebuild loops.
	 * Parameters: p_distances - camera distances in metres; p_previous_lods -
	 * previous level per element for hysteresis (missing/negative entries
	 * ignore hysteresis).
	 * Returns: PackedInt32Array of level indices aligned with p_distances.
	 * Side effects: None.
	 * Thread safety: Thread-safe (single config lock for the batch).
	 * Performance: O(count * level_count); intended for scan/rebuild cadence.
	 * Limitations: Previous array shorter than distances disables hysteresis
	 * for the missing tail.
	 */
	PackedInt32Array resolve_sat_shadow_lod_batch(const PackedFloat32Array &p_distances, const PackedInt32Array &p_previous_lods) const;

	/**
	 * Returns the atlas index mapped to a shadow LOD level.
	 * Purpose: Resolves level -> native (-1) or atlas LOD index.
	 * Parameters: p_lod - shadow LOD level index.
	 * Returns: -1 for native or out-of-range; otherwise atlas LOD index.
	 * Side effects: None.
	 * Thread safety: Thread-safe.
	 * Performance: O(1).
	 * Limitations: Check get_sat_shadow_lod_count() to distinguish invalid.
	 */
	int get_sat_shadow_lod_atlas_index(int p_lod) const;

	double get_frames_per_second() const;
	uint64_t get_physics_frames() const;
	uint64_t get_process_frames() const;

	int get_frames_drawn();

	void set_time_scale(double p_scale);
	double get_time_scale();

	MainLoop *get_main_loop() const;

	Dictionary get_version_info() const;
	Dictionary get_author_info() const;
	TypedArray<Dictionary> get_copyright_info() const;
	Dictionary get_donor_info() const;
	Dictionary get_license_info() const;
	String get_license_text() const;

	String get_architecture_name() const;

	bool is_in_physics_frame() const;

	bool has_singleton(const StringName &p_name) const;
	Object *get_singleton_object(const StringName &p_name) const;
	void register_singleton(const StringName &p_name, RequiredParam<Object> p_instance);
	void unregister_singleton(const StringName &p_name);
	Vector<String> get_singleton_list() const;

	Error register_script_language(RequiredParam<ScriptLanguage> p_language);
	Error unregister_script_language(RequiredParam<const ScriptLanguage> p_language);
	int get_script_language_count();
	ScriptLanguage *get_script_language(int p_index) const;
	TypedArray<ScriptBacktrace> capture_script_backtraces(bool p_include_variables = false) const;

	void set_editor_hint(bool p_enabled);
	bool is_editor_hint() const;

	bool is_embedded_in_editor() const;

	// `set_write_movie_path()` is not exposed to the scripting API as changing it at run-time has no effect.
	String get_write_movie_path() const;

	void set_print_to_stdout(bool p_enabled);
	bool is_printing_to_stdout() const;

	void set_print_error_messages(bool p_enabled);
	bool is_printing_error_messages() const;

#ifdef TOOLS_ENABLED
	virtual void get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const override;
#endif

	Engine() { singleton = this; }
};

class EngineDebugger : public Object {
	GDCLASS(EngineDebugger, Object);

	HashMap<StringName, Callable> captures;
	HashMap<StringName, Ref<EngineProfiler>> profilers;

protected:
	static void _bind_methods();
	static inline EngineDebugger *singleton = nullptr;

public:
	static EngineDebugger *get_singleton() { return singleton; }

	bool is_active();

	void register_profiler(const StringName &p_name, Ref<EngineProfiler> p_profiler);
	void unregister_profiler(const StringName &p_name);
	bool is_profiling(const StringName &p_name);
	bool has_profiler(const StringName &p_name);
	void profiler_add_frame_data(const StringName &p_name, const Array &p_data);
	void profiler_enable(const StringName &p_name, bool p_enabled, const Array &p_opts = Array());

	void register_message_capture(const StringName &p_name, const Callable &p_callable);
	void unregister_message_capture(const StringName &p_name);
	bool has_capture(const StringName &p_name);

	void send_message(const String &p_msg, const Array &p_data);
	void debug(bool p_can_continue = true, bool p_is_error_breakpoint = false);
	void script_debug(ScriptLanguage *p_lang, bool p_can_continue = true, bool p_is_error_breakpoint = false);

	static Error call_capture(void *p_user, const String &p_cmd, const Array &p_data, bool &r_captured);

	void line_poll();

	void set_lines_left(int p_lines);
	int get_lines_left() const;

	void set_depth(int p_depth);
	int get_depth() const;

	bool is_breakpoint(int p_line, const StringName &p_source) const;
	bool is_skipping_breakpoints() const;
	void insert_breakpoint(int p_line, const StringName &p_source);
	void remove_breakpoint(int p_line, const StringName &p_source);
	void clear_breakpoints();

	EngineDebugger() { singleton = this; }
	~EngineDebugger();
};

class WeakRef : public RefCounted {
	GDCLASS(WeakRef, RefCounted);

	ObjectID ref;

protected:
	static void _bind_methods();

public:
	Variant get_ref() const;
	void set_obj(Object *p_object);
	void set_ref(const Ref<RefCounted> &p_ref);
};

} // namespace CoreBind

VARIANT_ENUM_CAST(CoreBind::Logger::ErrorType);
VARIANT_ENUM_CAST(CoreBind::ResourceLoader::ThreadLoadStatus);
VARIANT_ENUM_CAST(CoreBind::ResourceLoader::CacheMode);

VARIANT_BITFIELD_CAST(CoreBind::ResourceSaver::SaverFlags);

#ifndef DISABLE_DEPRECATED
VARIANT_ENUM_CAST(CoreBind::OS::RenderingDriver);
#endif
VARIANT_ENUM_CAST(CoreBind::OS::SystemDir);
VARIANT_ENUM_CAST(CoreBind::OS::StdHandleType);

VARIANT_ENUM_CAST(CoreBind::Geometry2D::PolyBooleanOperation);
VARIANT_ENUM_CAST(CoreBind::Geometry2D::PolyJoinType);
VARIANT_ENUM_CAST(CoreBind::Geometry2D::PolyEndType);

VARIANT_ENUM_CAST(CoreBind::Thread::Priority);

VARIANT_ENUM_CAST(CoreBind::Special::ClassDB::APIType);
