/**************************************************************************/
/*  core_bind.cpp                                                         */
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

#include "core_bind.h"
#include "core_bind.compat.inc"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/goddem/gpi/gpi.h"
#include "core/goddem/gdr/gdr.h"
#include "core/goddem/bonevat/bonevat.h"
#include "core/goddem/bonevat/bonevat_sat.h"
#include "core/goddem/gdr/animation_scheduler.h"
#include "core/goddem/sat/sat_shadow_config.h"
#include "core/debugger/engine_debugger.h"
#include "core/debugger/script_debugger.h"
#include "core/io/file_access.h"
#include "core/io/marshalls.h"
#include "core/math/geometry_2d.h"
#include "core/math/geometry_3d.h"
#include "core/object/class_db.h"
#include "core/os/keyboard.h"
#include "core/os/main_loop.h"
#include "core/os/os.h"
#include "core/os/process_id.h"
#include "core/os/thread_safe.h"
#include "core/variant/typed_array.h"

namespace CoreBind {

////// ResourceLoader //////

Error ResourceLoader::load_threaded_request(const String &p_path, const String &p_type_hint, bool p_use_sub_threads, CacheMode p_cache_mode) {
	return ::ResourceLoader::load_threaded_request(p_path, p_type_hint, p_use_sub_threads, ResourceFormatLoader::CacheMode(p_cache_mode));
}

ResourceLoader::ThreadLoadStatus ResourceLoader::load_threaded_get_status(const String &p_path, Array r_progress) {
	// Progress being the default array indicates the user hasn't requested for it to be computed.
	// Default array should never be modified, it causes the hash of the method to change.
	const bool return_progress = !ClassDB::is_default_array_arg(r_progress);
	float progress = 0;
	::ResourceLoader::ThreadLoadStatus tls = ::ResourceLoader::load_threaded_get_status(p_path, return_progress ? &progress : nullptr);
	if (return_progress) {
		r_progress.resize(1);
		r_progress[0] = progress;
	}
	return (ThreadLoadStatus)tls;
}

Ref<Resource> ResourceLoader::load_threaded_get(const String &p_path) {
	Error error;
	Ref<Resource> res = ::ResourceLoader::load_threaded_get(p_path, &error);
	return res;
}

Ref<Resource> ResourceLoader::load(const String &p_path, const String &p_type_hint, CacheMode p_cache_mode) {
	Error err = OK;
	Ref<Resource> ret = ::ResourceLoader::load(p_path, p_type_hint, ResourceFormatLoader::CacheMode(p_cache_mode), &err);

	ERR_FAIL_COND_V_MSG(err != OK, ret, vformat("Error loading resource: '%s'.", p_path));
	return ret;
}

Vector<String> ResourceLoader::get_recognized_extensions_for_type(const String &p_type) {
	List<String> exts;
	::ResourceLoader::get_recognized_extensions_for_type(p_type, &exts);
	Vector<String> ret;
	for (const String &E : exts) {
		ret.push_back(E);
	}

	return ret;
}

void ResourceLoader::add_resource_format_loader(RequiredParam<ResourceFormatLoader> p_format_loader, bool p_at_front) {
	EXTRACT_PARAM_OR_FAIL(format_loader, p_format_loader);
	::ResourceLoader::add_resource_format_loader(format_loader, p_at_front);
}

void ResourceLoader::remove_resource_format_loader(RequiredParam<ResourceFormatLoader> p_format_loader) {
	EXTRACT_PARAM_OR_FAIL(format_loader, p_format_loader);
	::ResourceLoader::remove_resource_format_loader(format_loader);
}

void ResourceLoader::set_abort_on_missing_resources(bool p_abort) {
	::ResourceLoader::set_abort_on_missing_resources(p_abort);
}

PackedStringArray ResourceLoader::get_dependencies(const String &p_path) {
	List<String> deps;
	::ResourceLoader::get_dependencies(p_path, &deps);

	PackedStringArray ret;
	for (const String &E : deps) {
		ret.push_back(E);
	}

	return ret;
}

bool ResourceLoader::has_cached(const String &p_path) {
	String local_path = ::ResourceLoader::_validate_local_path(p_path);
	return ResourceCache::has(local_path);
}

Ref<Resource> ResourceLoader::get_cached_ref(const String &p_path) {
	String local_path = ::ResourceLoader::_validate_local_path(p_path);
	return ResourceCache::get_ref(local_path);
}

bool ResourceLoader::exists(const String &p_path, const String &p_type_hint) {
	return ::ResourceLoader::exists(p_path, p_type_hint);
}

ResourceUID::ID ResourceLoader::get_resource_uid(const String &p_path) {
	return ::ResourceLoader::get_resource_uid(p_path);
}

String ResourceLoader::get_resource_type(const String &p_path) {
	return ::ResourceLoader::get_resource_type(p_path);
}

Vector<String> ResourceLoader::list_directory(const String &p_directory) {
	return ::ResourceLoader::list_directory(p_directory);
}

void ResourceLoader::_bind_methods() {
	ClassDB::bind_method(D_METHOD("load_threaded_request", "path", "type_hint", "use_sub_threads", "cache_mode"), &ResourceLoader::load_threaded_request, DEFVAL(""), DEFVAL(false), DEFVAL(CACHE_MODE_REUSE));
	ClassDB::bind_method(D_METHOD("load_threaded_get_status", "path", "progress"), &ResourceLoader::load_threaded_get_status, DEFVAL_ARRAY);
	ClassDB::bind_method(D_METHOD("load_threaded_get", "path"), &ResourceLoader::load_threaded_get);

	ClassDB::bind_method(D_METHOD("load", "path", "type_hint", "cache_mode"), &ResourceLoader::load, DEFVAL(""), DEFVAL(CACHE_MODE_REUSE));
	ClassDB::bind_method(D_METHOD("get_recognized_extensions_for_type", "type"), &ResourceLoader::get_recognized_extensions_for_type);
	ClassDB::bind_method(D_METHOD("add_resource_format_loader", "format_loader", "at_front"), &ResourceLoader::add_resource_format_loader, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("remove_resource_format_loader", "format_loader"), &ResourceLoader::remove_resource_format_loader);
	ClassDB::bind_method(D_METHOD("set_abort_on_missing_resources", "abort"), &ResourceLoader::set_abort_on_missing_resources);
	ClassDB::bind_method(D_METHOD("get_dependencies", "path"), &ResourceLoader::get_dependencies);
	ClassDB::bind_method(D_METHOD("has_cached", "path"), &ResourceLoader::has_cached);
	ClassDB::bind_method(D_METHOD("get_cached_ref", "path"), &ResourceLoader::get_cached_ref);
	ClassDB::bind_method(D_METHOD("exists", "path", "type_hint"), &ResourceLoader::exists, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("get_resource_uid", "path"), &ResourceLoader::get_resource_uid);
	ClassDB::bind_method(D_METHOD("get_resource_type", "path"), &ResourceLoader::get_resource_type);
	ClassDB::bind_method(D_METHOD("list_directory", "directory_path"), &ResourceLoader::list_directory);

	BIND_ENUM_CONSTANT(THREAD_LOAD_INVALID_RESOURCE);
	BIND_ENUM_CONSTANT(THREAD_LOAD_IN_PROGRESS);
	BIND_ENUM_CONSTANT(THREAD_LOAD_FAILED);
	BIND_ENUM_CONSTANT(THREAD_LOAD_LOADED);

	BIND_ENUM_CONSTANT(CACHE_MODE_IGNORE);
	BIND_ENUM_CONSTANT(CACHE_MODE_REUSE);
	BIND_ENUM_CONSTANT(CACHE_MODE_REPLACE);
	BIND_ENUM_CONSTANT(CACHE_MODE_IGNORE_DEEP);
	BIND_ENUM_CONSTANT(CACHE_MODE_REPLACE_DEEP);
}

////// ResourceSaver //////

Error ResourceSaver::save(RequiredParam<Resource> p_resource, const String &p_path, BitField<SaverFlags> p_flags) {
	return ::ResourceSaver::save(p_resource, p_path, p_flags);
}

Error ResourceSaver::set_uid(const String &p_path, ResourceUID::ID p_uid) {
	return ::ResourceSaver::set_uid(p_path, p_uid);
}

Vector<String> ResourceSaver::get_recognized_extensions(RequiredParam<Resource> p_resource) {
	EXTRACT_PARAM_OR_FAIL_V(resource, p_resource, Vector<String>());
	List<String> exts;
	::ResourceSaver::get_recognized_extensions(resource, &exts);
	Vector<String> ret;
	for (const String &E : exts) {
		ret.push_back(E);
	}
	return ret;
}

void ResourceSaver::add_resource_format_saver(RequiredParam<ResourceFormatSaver> p_format_saver, bool p_at_front) {
	EXTRACT_PARAM_OR_FAIL(format_saver, p_format_saver);
	::ResourceSaver::add_resource_format_saver(format_saver, p_at_front);
}

void ResourceSaver::remove_resource_format_saver(RequiredParam<ResourceFormatSaver> p_format_saver) {
	EXTRACT_PARAM_OR_FAIL(format_saver, p_format_saver);
	::ResourceSaver::remove_resource_format_saver(format_saver);
}

ResourceUID::ID ResourceSaver::get_resource_id_for_path(const String &p_path, bool p_generate) {
	return ::ResourceSaver::get_resource_id_for_path(p_path, p_generate);
}

void ResourceSaver::_bind_methods() {
	ClassDB::bind_method(D_METHOD("save", "resource", "path", "flags"), &ResourceSaver::save, DEFVAL(""), DEFVAL((uint32_t)FLAG_NONE));
	ClassDB::bind_method(D_METHOD("set_uid", "resource", "uid"), &ResourceSaver::set_uid);
	ClassDB::bind_method(D_METHOD("get_recognized_extensions", "type"), &ResourceSaver::get_recognized_extensions);
	ClassDB::bind_method(D_METHOD("add_resource_format_saver", "format_saver", "at_front"), &ResourceSaver::add_resource_format_saver, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("remove_resource_format_saver", "format_saver"), &ResourceSaver::remove_resource_format_saver);
	ClassDB::bind_method(D_METHOD("get_resource_id_for_path", "path", "generate"), &ResourceSaver::get_resource_id_for_path, DEFVAL(false));

	BIND_BITFIELD_FLAG(FLAG_NONE);
	BIND_BITFIELD_FLAG(FLAG_RELATIVE_PATHS);
	BIND_BITFIELD_FLAG(FLAG_BUNDLE_RESOURCES);
	BIND_BITFIELD_FLAG(FLAG_CHANGE_PATH);
	BIND_BITFIELD_FLAG(FLAG_OMIT_EDITOR_PROPERTIES);
	BIND_BITFIELD_FLAG(FLAG_SAVE_BIG_ENDIAN);
	BIND_BITFIELD_FLAG(FLAG_COMPRESS);
	BIND_BITFIELD_FLAG(FLAG_REPLACE_SUBRESOURCE_PATHS);
}

////// Logger ///////

void Logger::_bind_methods() {
	GDVIRTUAL_BIND(_log_error, "function", "file", "line", "code", "rationale", "editor_notify", "error_type", "script_backtraces");
	GDVIRTUAL_BIND(_log_message, "message", "error");
	BIND_ENUM_CONSTANT(ERROR_TYPE_ERROR);
	BIND_ENUM_CONSTANT(ERROR_TYPE_WARNING);
	BIND_ENUM_CONSTANT(ERROR_TYPE_SCRIPT);
	BIND_ENUM_CONSTANT(ERROR_TYPE_SHADER);
}

void Logger::log_error(const char *p_function, const char *p_file, int p_line, const char *p_code, const char *p_rationale, bool p_editor_notify, ErrorType p_type, const TypedArray<ScriptBacktrace> &p_script_backtraces) {
	GDVIRTUAL_CALL(_log_error, String::utf8(p_function), String::utf8(p_file), p_line, String::utf8(p_code), String::utf8(p_rationale), p_editor_notify, p_type, p_script_backtraces);
}

void Logger::log_message(const String &p_text, bool p_error) {
	GDVIRTUAL_CALL(_log_message, p_text, p_error);
}

////// OS //////

void OS::LoggerBind::logv(const char *p_format, va_list p_list, bool p_err) {
	if (!should_log(p_err)) {
		return;
	}

	constexpr int static_buf_size = 1024;
	char static_buf[static_buf_size] = { '\0' };
	char *buf = static_buf;
	va_list list_copy;
	va_copy(list_copy, p_list);
	int len = vsnprintf(buf, static_buf_size, p_format, p_list);
	if (len >= static_buf_size) {
		buf = (char *)Memory::alloc_static(len + 1);
		vsnprintf(buf, len + 1, p_format, list_copy);
	}
	va_end(list_copy);

	String str;
	str.append_utf8(buf, len);
	for (Ref<CoreBind::Logger> &logger : loggers) {
		logger->log_message(str, p_err);
	}

	if (len >= static_buf_size) {
		Memory::free_static(buf);
	}
}

void OS::LoggerBind::log_error(const char *p_function, const char *p_file, int p_line, const char *p_code, const char *p_rationale, bool p_editor_notify, ErrorType p_type, const Vector<Ref<ScriptBacktrace>> &p_script_backtraces) {
	if (!should_log(true)) {
		return;
	}

	TypedArray<ScriptBacktrace> backtraces;
	backtraces.resize(p_script_backtraces.size());
	for (int i = 0; i < p_script_backtraces.size(); i++) {
		backtraces[i] = p_script_backtraces[i];
	}

	for (Ref<CoreBind::Logger> &logger : loggers) {
		logger->log_error(p_function, p_file, p_line, p_code, p_rationale, p_editor_notify, CoreBind::Logger::ErrorType(p_type), backtraces);
	}
}

PackedByteArray OS::get_entropy(int p_bytes) {
	PackedByteArray pba;
	pba.resize(p_bytes);
	Error err = ::OS::get_singleton()->get_entropy(pba.ptrw(), p_bytes);
	ERR_FAIL_COND_V(err != OK, PackedByteArray());
	return pba;
}

String OS::get_system_ca_certificates() {
	return ::OS::get_singleton()->get_system_ca_certificates();
}

PackedStringArray OS::get_connected_midi_inputs() {
	return ::OS::get_singleton()->get_connected_midi_inputs();
}

void OS::open_midi_inputs() {
	::OS::get_singleton()->open_midi_inputs();
}

void OS::close_midi_inputs() {
	::OS::get_singleton()->close_midi_inputs();
}

void OS::set_use_file_access_save_and_swap(bool p_enable) {
	FileAccess::set_backup_save(p_enable);
}

void OS::set_low_processor_usage_mode(bool p_enabled) {
	::OS::get_singleton()->set_low_processor_usage_mode(p_enabled);
}

bool OS::is_in_low_processor_usage_mode() const {
	return ::OS::get_singleton()->is_in_low_processor_usage_mode();
}

void OS::set_low_processor_usage_mode_sleep_usec(int p_usec) {
	::OS::get_singleton()->set_low_processor_usage_mode_sleep_usec(p_usec);
}

int OS::get_low_processor_usage_mode_sleep_usec() const {
	return ::OS::get_singleton()->get_low_processor_usage_mode_sleep_usec();
}

void OS::set_delta_smoothing(bool p_enabled) {
	::OS::get_singleton()->set_delta_smoothing(p_enabled);
}

bool OS::is_delta_smoothing_enabled() const {
	return ::OS::get_singleton()->is_delta_smoothing_enabled();
}

void OS::alert(const String &p_alert, const String &p_title) {
	::OS::get_singleton()->alert(p_alert, p_title);
}

void OS::crash(const String &p_message) {
	CRASH_NOW_MSG(p_message);
}

Vector<String> OS::get_system_fonts() const {
	return ::OS::get_singleton()->get_system_fonts();
}

String OS::get_system_font_path(const String &p_font_name, int p_weight, int p_stretch, bool p_italic) const {
	return ::OS::get_singleton()->get_system_font_path(p_font_name, p_weight, p_stretch, p_italic);
}

Vector<String> OS::get_system_font_path_for_text(const String &p_font_name, const String &p_text, const String &p_locale, const String &p_script, int p_weight, int p_stretch, bool p_italic) const {
	return ::OS::get_singleton()->get_system_font_path_for_text(p_font_name, p_text, p_locale, p_script, p_weight, p_stretch, p_italic);
}

String OS::get_executable_path() const {
	return ::OS::get_singleton()->get_executable_path();
}

Error OS::shell_open(const String &p_uri) {
	if (p_uri.begins_with("res://")) {
		WARN_PRINT("Attempting to open an URL with the \"res://\" protocol. Use `ProjectSettings.globalize_path()` to convert a Godot-specific path to a system path before opening it with `OS.shell_open()`.");
	} else if (p_uri.begins_with("user://")) {
		WARN_PRINT("Attempting to open an URL with the \"user://\" protocol. Use `ProjectSettings.globalize_path()` to convert a Godot-specific path to a system path before opening it with `OS.shell_open()`.");
	}
	return ::OS::get_singleton()->shell_open(p_uri);
}

Error OS::shell_show_in_file_manager(const String &p_path, bool p_open_folder) {
	if (p_path.begins_with("res://")) {
		WARN_PRINT("Attempting to explore file path with the \"res://\" protocol. Use `ProjectSettings.globalize_path()` to convert a Godot-specific path to a system path before opening it with `OS.shell_show_in_file_manager()`.");
	} else if (p_path.begins_with("user://")) {
		WARN_PRINT("Attempting to explore file path with the \"user://\" protocol. Use `ProjectSettings.globalize_path()` to convert a Godot-specific path to a system path before opening it with `OS.shell_show_in_file_manager()`.");
	}
	return ::OS::get_singleton()->shell_show_in_file_manager(p_path, p_open_folder);
}

String OS::read_string_from_stdin(int64_t p_buffer_size) {
	return ::OS::get_singleton()->get_stdin_string(p_buffer_size);
}

PackedByteArray OS::read_buffer_from_stdin(int64_t p_buffer_size) {
	return ::OS::get_singleton()->get_stdin_buffer(p_buffer_size);
}

OS::StdHandleType OS::get_stdin_type() const {
	return (OS::StdHandleType)::OS::get_singleton()->get_stdin_type();
}

OS::StdHandleType OS::get_stdout_type() const {
	return (OS::StdHandleType)::OS::get_singleton()->get_stdout_type();
}

OS::StdHandleType OS::get_stderr_type() const {
	return (OS::StdHandleType)::OS::get_singleton()->get_stderr_type();
}

int OS::execute(const String &p_path, const Vector<String> &p_arguments, Array r_output, bool p_read_stderr, bool p_open_console) {
	List<String> args;
	for (const String &arg : p_arguments) {
		args.push_back(arg);
	}
	String pipe;
	int exitcode = 0;
	Error err = ::OS::get_singleton()->execute(p_path, args, &pipe, &exitcode, p_read_stderr, nullptr, p_open_console);
	// Default array should never be modified, it causes the hash of the method to change.
	if (!ClassDB::is_default_array_arg(r_output)) {
		r_output.push_back(pipe);
	}
	if (err != OK) {
		return -1;
	}
	return exitcode;
}

Dictionary OS::execute_with_pipe(const String &p_path, const Vector<String> &p_arguments, bool p_blocking) {
	List<String> args;
	for (const String &arg : p_arguments) {
		args.push_back(arg);
	}
	return ::OS::get_singleton()->execute_with_pipe(p_path, args, p_blocking);
}

int OS::create_instance(const Vector<String> &p_arguments) {
	List<String> args;
	for (const String &arg : p_arguments) {
		args.push_back(arg);
	}
	ProcessID pid = 0;
	Error err = ::OS::get_singleton()->create_instance(args, &pid);
	if (err != OK) {
		return -1;
	}
	return pid;
}

Error OS::open_with_program(const String &p_program_path, const Vector<String> &p_paths) {
	List<String> paths;
	for (const String &path : p_paths) {
		paths.push_back(path);
	}
	return ::OS::get_singleton()->open_with_program(p_program_path, paths);
}

int OS::create_process(const String &p_path, const Vector<String> &p_arguments, bool p_open_console) {
	List<String> args;
	for (const String &arg : p_arguments) {
		args.push_back(arg);
	}
	ProcessID pid = 0;
	Error err = ::OS::get_singleton()->create_process(p_path, args, &pid, p_open_console);
	if (err != OK) {
		return -1;
	}
	return pid;
}

Error OS::kill(int p_pid) {
	return ::OS::get_singleton()->kill(p_pid);
}

bool OS::is_process_running(int p_pid) const {
	return ::OS::get_singleton()->is_process_running(p_pid);
}

int OS::get_process_exit_code(int p_pid) const {
	return ::OS::get_singleton()->get_process_exit_code(p_pid);
}

int OS::get_process_id() const {
	return ::OS::get_singleton()->get_process_id();
}

bool OS::has_environment(const String &p_var) const {
	return ::OS::get_singleton()->has_environment(p_var);
}

String OS::get_environment(const String &p_var) const {
	return ::OS::get_singleton()->get_environment(p_var);
}

void OS::set_environment(const String &p_var, const String &p_value) const {
	::OS::get_singleton()->set_environment(p_var, p_value);
}

void OS::unset_environment(const String &p_var) const {
	::OS::get_singleton()->unset_environment(p_var);
}

String OS::get_name() const {
	return ::OS::get_singleton()->get_name();
}

String OS::get_distribution_name() const {
	return ::OS::get_singleton()->get_distribution_name();
}

String OS::get_version() const {
	return ::OS::get_singleton()->get_version();
}

String OS::get_version_alias() const {
	return ::OS::get_singleton()->get_version_alias();
}

Vector<String> OS::get_video_adapter_driver_info() const {
	return ::OS::get_singleton()->get_video_adapter_driver_info();
}

Vector<String> OS::get_cmdline_args() {
	List<String> cmdline = ::OS::get_singleton()->get_cmdline_args();
	Vector<String> cmdlinev;
	for (const String &E : cmdline) {
		cmdlinev.push_back(E);
	}

	return cmdlinev;
}

Vector<String> OS::get_cmdline_user_args() {
	List<String> cmdline = ::OS::get_singleton()->get_cmdline_user_args();
	Vector<String> cmdlinev;
	for (const String &E : cmdline) {
		cmdlinev.push_back(E);
	}

	return cmdlinev;
}

void OS::set_restart_on_exit(bool p_restart, const Vector<String> &p_restart_arguments) {
	List<String> args_list;
	for (const String &restart_argument : p_restart_arguments) {
		args_list.push_back(restart_argument);
	}

	::OS::get_singleton()->set_restart_on_exit(p_restart, args_list);
}

bool OS::is_restart_on_exit_set() const {
	return ::OS::get_singleton()->is_restart_on_exit_set();
}

Vector<String> OS::get_restart_on_exit_arguments() const {
	List<String> args = ::OS::get_singleton()->get_restart_on_exit_arguments();
	Vector<String> args_vector;
	for (const String &arg : args) {
		args_vector.push_back(arg);
	}

	return args_vector;
}

String OS::get_locale() const {
	return ::OS::get_singleton()->get_locale();
}

Vector<String> OS::get_preferred_locales() const {
	return ::OS::get_singleton()->get_preferred_locales();
}

String OS::get_locale_language() const {
	return ::OS::get_singleton()->get_locale_language();
}

String OS::get_model_name() const {
	return ::OS::get_singleton()->get_model_name();
}

Error OS::set_thread_name(const String &p_name) {
	return ::Thread::set_name(p_name);
}

::Thread::ID OS::get_thread_caller_id() const {
	return ::Thread::get_caller_id();
}

::Thread::ID OS::get_main_thread_id() const {
	return ::Thread::get_main_id();
}

bool OS::has_feature(const String &p_feature) const {
	const bool *value_ptr = feature_cache.getptr(p_feature);
	if (value_ptr) {
		return *value_ptr;
	} else {
		const bool has = ::OS::get_singleton()->has_feature(p_feature);
		feature_cache[p_feature] = has;
		return has;
	}
}

bool OS::is_sandboxed() const {
	return ::OS::get_singleton()->is_sandboxed();
}

uint64_t OS::get_static_memory_usage() const {
	return ::OS::get_singleton()->get_static_memory_usage();
}

uint64_t OS::get_static_memory_peak_usage() const {
	return ::OS::get_singleton()->get_static_memory_peak_usage();
}

Dictionary OS::get_memory_info() const {
	return ::OS::get_singleton()->get_memory_info();
}

/** This method uses a signed argument for better error reporting as it's used from the scripting API. */
void OS::delay_usec(int p_usec) const {
	ERR_FAIL_COND_MSG(
			p_usec < 0,
			vformat("Can't sleep for %d microseconds. The delay provided must be greater than or equal to 0 microseconds.", p_usec));
	::OS::get_singleton()->delay_usec(p_usec);
}

/** This method uses a signed argument for better error reporting as it's used from the scripting API. */
void OS::delay_msec(int p_msec) const {
	ERR_FAIL_COND_MSG(
			p_msec < 0,
			vformat("Can't sleep for %d milliseconds. The delay provided must be greater than or equal to 0 milliseconds.", p_msec));
	::OS::get_singleton()->delay_usec(int64_t(p_msec) * 1000);
}

bool OS::is_userfs_persistent() const {
	return ::OS::get_singleton()->is_userfs_persistent();
}

int OS::get_processor_count() const {
	return ::OS::get_singleton()->get_processor_count();
}

String OS::get_processor_name() const {
	return ::OS::get_singleton()->get_processor_name();
}

bool OS::is_stdout_verbose() const {
	return ::OS::get_singleton()->is_stdout_verbose();
}

Error OS::move_to_trash(const String &p_path) const {
	return ::OS::get_singleton()->move_to_trash(p_path);
}

String OS::get_user_data_dir() const {
	return ::OS::get_singleton()->get_user_data_dir();
}

String OS::get_config_dir() const {
	// Exposed as `get_config_dir()` instead of `get_config_path()` for consistency with other exposed OS methods.
	return ::OS::get_singleton()->get_config_path();
}

String OS::get_data_dir() const {
	// Exposed as `get_data_dir()` instead of `get_data_path()` for consistency with other exposed OS methods.
	return ::OS::get_singleton()->get_data_path();
}

String OS::get_cache_dir() const {
	// Exposed as `get_cache_dir()` instead of `get_cache_path()` for consistency with other exposed OS methods.
	return ::OS::get_singleton()->get_cache_path();
}

String OS::get_temp_dir() const {
	// Exposed as `get_temp_dir()` instead of `get_temp_path()` for consistency with other exposed OS methods.
	return ::OS::get_singleton()->get_temp_path();
}

bool OS::is_debug_build() const {
#ifdef DEBUG_ENABLED
	return true;
#else
	return false;
#endif // DEBUG_ENABLED
}

String OS::get_system_dir(SystemDir p_dir, bool p_shared_storage) const {
	return ::OS::get_singleton()->get_system_dir(::OS::SystemDir(p_dir), p_shared_storage);
}

String OS::get_keycode_string(Key p_code) const {
	return ::keycode_get_string(p_code);
}

bool OS::is_keycode_unicode(char32_t p_unicode) const {
	return ::keycode_has_unicode((Key)p_unicode);
}

Key OS::find_keycode_from_string(const String &p_code) const {
	return find_keycode(p_code);
}

bool OS::request_permission(const String &p_name) {
	return ::OS::get_singleton()->request_permission(p_name);
}

bool OS::request_permissions() {
	return ::OS::get_singleton()->request_permissions();
}

Vector<String> OS::get_granted_permissions() const {
	return ::OS::get_singleton()->get_granted_permissions();
}

void OS::revoke_granted_permissions() {
	::OS::get_singleton()->revoke_granted_permissions();
}

String OS::get_unique_id() const {
	return ::OS::get_singleton()->get_unique_id();
}

void OS::add_logger(RequiredParam<Logger> p_logger) {
	EXTRACT_PARAM_OR_FAIL(logger, p_logger);

	if (!logger_bind) {
		logger_bind = memnew(LoggerBind);
		::OS::get_singleton()->add_logger(logger_bind);
	}

	ERR_FAIL_COND_MSG(logger_bind->loggers.find(logger) != -1, "Could not add logger, as it has already been added.");
	logger_bind->loggers.push_back(logger);
}

void OS::remove_logger(RequiredParam<Logger> p_logger) {
	EXTRACT_PARAM_OR_FAIL(logger, p_logger);
	ERR_FAIL_COND_MSG(!logger_bind || logger_bind->loggers.find(logger) == -1, "Could not remove logger, as it hasn't been added.");
	logger_bind->loggers.erase(logger);
}

void OS::remove_script_loggers(const ScriptLanguage *p_script) {
	if (logger_bind) {
		LocalVector<Ref<CoreBind::Logger>> to_remove;
		for (const Ref<CoreBind::Logger> &logger : logger_bind->loggers) {
			if (logger.is_null()) {
				continue;
			}
			ScriptInstance *si = logger->get_script_instance();
			if (!si) {
				continue;
			}
			if (si->get_language() == p_script) {
				to_remove.push_back(logger);
			}
		}
		for (const Ref<CoreBind::Logger> &logger : to_remove) {
			logger_bind->loggers.erase(logger);
		}
	}
}

void OS::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_entropy", "size"), &OS::get_entropy);
	ClassDB::bind_method(D_METHOD("get_system_ca_certificates"), &OS::get_system_ca_certificates);
	ClassDB::bind_method(D_METHOD("get_connected_midi_inputs"), &OS::get_connected_midi_inputs);
	ClassDB::bind_method(D_METHOD("open_midi_inputs"), &OS::open_midi_inputs);
	ClassDB::bind_method(D_METHOD("close_midi_inputs"), &OS::close_midi_inputs);

	ClassDB::bind_method(D_METHOD("alert", "text", "title"), &OS::alert, DEFVAL("Alert!"));
	ClassDB::bind_method(D_METHOD("crash", "message"), &OS::crash);

	ClassDB::bind_method(D_METHOD("set_low_processor_usage_mode", "enable"), &OS::set_low_processor_usage_mode);
	ClassDB::bind_method(D_METHOD("is_in_low_processor_usage_mode"), &OS::is_in_low_processor_usage_mode);

	ClassDB::bind_method(D_METHOD("set_low_processor_usage_mode_sleep_usec", "usec"), &OS::set_low_processor_usage_mode_sleep_usec);
	ClassDB::bind_method(D_METHOD("get_low_processor_usage_mode_sleep_usec"), &OS::get_low_processor_usage_mode_sleep_usec);

	ClassDB::bind_method(D_METHOD("set_delta_smoothing", "delta_smoothing_enabled"), &OS::set_delta_smoothing);
	ClassDB::bind_method(D_METHOD("is_delta_smoothing_enabled"), &OS::is_delta_smoothing_enabled);

	ClassDB::bind_method(D_METHOD("get_processor_count"), &OS::get_processor_count);
	ClassDB::bind_method(D_METHOD("get_processor_name"), &OS::get_processor_name);

	ClassDB::bind_method(D_METHOD("get_system_fonts"), &OS::get_system_fonts);
	ClassDB::bind_method(D_METHOD("get_system_font_path", "font_name", "weight", "stretch", "italic"), &OS::get_system_font_path, DEFVAL(400), DEFVAL(100), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_system_font_path_for_text", "font_name", "text", "locale", "script", "weight", "stretch", "italic"), &OS::get_system_font_path_for_text, DEFVAL(String()), DEFVAL(String()), DEFVAL(400), DEFVAL(100), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_executable_path"), &OS::get_executable_path);

	ClassDB::bind_method(D_METHOD("read_string_from_stdin", "buffer_size"), &OS::read_string_from_stdin, DEFVAL(1024));
	ClassDB::bind_method(D_METHOD("read_buffer_from_stdin", "buffer_size"), &OS::read_buffer_from_stdin, DEFVAL(1024));
	ClassDB::bind_method(D_METHOD("get_stdin_type"), &OS::get_stdin_type);
	ClassDB::bind_method(D_METHOD("get_stdout_type"), &OS::get_stdout_type);
	ClassDB::bind_method(D_METHOD("get_stderr_type"), &OS::get_stderr_type);

	ClassDB::bind_method(D_METHOD("execute", "path", "arguments", "output", "read_stderr", "open_console"), &OS::execute, DEFVAL_ARRAY, DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("execute_with_pipe", "path", "arguments", "blocking"), &OS::execute_with_pipe, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("create_process", "path", "arguments", "open_console"), &OS::create_process, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("create_instance", "arguments"), &OS::create_instance);
	ClassDB::bind_method(D_METHOD("open_with_program", "program_path", "paths"), &OS::open_with_program);
	ClassDB::bind_method(D_METHOD("kill", "pid"), &OS::kill);
	ClassDB::bind_method(D_METHOD("shell_open", "uri"), &OS::shell_open);
	ClassDB::bind_method(D_METHOD("shell_show_in_file_manager", "file_or_dir_path", "open_folder"), &OS::shell_show_in_file_manager, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("is_process_running", "pid"), &OS::is_process_running);
	ClassDB::bind_method(D_METHOD("get_process_exit_code", "pid"), &OS::get_process_exit_code);
	ClassDB::bind_method(D_METHOD("get_process_id"), &OS::get_process_id);

	ClassDB::bind_method(D_METHOD("has_environment", "variable"), &OS::has_environment);
	ClassDB::bind_method(D_METHOD("get_environment", "variable"), &OS::get_environment);
	ClassDB::bind_method(D_METHOD("set_environment", "variable", "value"), &OS::set_environment);
	ClassDB::bind_method(D_METHOD("unset_environment", "variable"), &OS::unset_environment);

	ClassDB::bind_method(D_METHOD("get_name"), &OS::get_name);
	ClassDB::bind_method(D_METHOD("get_distribution_name"), &OS::get_distribution_name);
	ClassDB::bind_method(D_METHOD("get_version"), &OS::get_version);
	ClassDB::bind_method(D_METHOD("get_version_alias"), &OS::get_version_alias);
	ClassDB::bind_method(D_METHOD("get_cmdline_args"), &OS::get_cmdline_args);
	ClassDB::bind_method(D_METHOD("get_cmdline_user_args"), &OS::get_cmdline_user_args);

	ClassDB::bind_method(D_METHOD("get_video_adapter_driver_info"), &OS::get_video_adapter_driver_info);

	ClassDB::bind_method(D_METHOD("set_restart_on_exit", "restart", "arguments"), &OS::set_restart_on_exit, DEFVAL(Vector<String>()));
	ClassDB::bind_method(D_METHOD("is_restart_on_exit_set"), &OS::is_restart_on_exit_set);
	ClassDB::bind_method(D_METHOD("get_restart_on_exit_arguments"), &OS::get_restart_on_exit_arguments);

	ClassDB::bind_method(D_METHOD("delay_usec", "usec"), &OS::delay_usec);
	ClassDB::bind_method(D_METHOD("delay_msec", "msec"), &OS::delay_msec);
	ClassDB::bind_method(D_METHOD("get_locale"), &OS::get_locale);
	ClassDB::bind_method(D_METHOD("get_preferred_locales"), &OS::get_preferred_locales);
	ClassDB::bind_method(D_METHOD("get_locale_language"), &OS::get_locale_language);
	ClassDB::bind_method(D_METHOD("get_model_name"), &OS::get_model_name);

	ClassDB::bind_method(D_METHOD("is_userfs_persistent"), &OS::is_userfs_persistent);
	ClassDB::bind_method(D_METHOD("is_stdout_verbose"), &OS::is_stdout_verbose);

	ClassDB::bind_method(D_METHOD("is_debug_build"), &OS::is_debug_build);

	ClassDB::bind_method(D_METHOD("get_static_memory_usage"), &OS::get_static_memory_usage);
	ClassDB::bind_method(D_METHOD("get_static_memory_peak_usage"), &OS::get_static_memory_peak_usage);
	ClassDB::bind_method(D_METHOD("get_memory_info"), &OS::get_memory_info);

	ClassDB::bind_method(D_METHOD("move_to_trash", "path"), &OS::move_to_trash);
	ClassDB::bind_method(D_METHOD("get_user_data_dir"), &OS::get_user_data_dir);
	ClassDB::bind_method(D_METHOD("get_system_dir", "dir", "shared_storage"), &OS::get_system_dir, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("get_config_dir"), &OS::get_config_dir);
	ClassDB::bind_method(D_METHOD("get_data_dir"), &OS::get_data_dir);
	ClassDB::bind_method(D_METHOD("get_cache_dir"), &OS::get_cache_dir);
	ClassDB::bind_method(D_METHOD("get_temp_dir"), &OS::get_temp_dir);
	ClassDB::bind_method(D_METHOD("get_unique_id"), &OS::get_unique_id);

	ClassDB::bind_method(D_METHOD("get_keycode_string", "code"), &OS::get_keycode_string);
	ClassDB::bind_method(D_METHOD("is_keycode_unicode", "code"), &OS::is_keycode_unicode);
	ClassDB::bind_method(D_METHOD("find_keycode_from_string", "string"), &OS::find_keycode_from_string);

	ClassDB::bind_method(D_METHOD("set_use_file_access_save_and_swap", "enabled"), &OS::set_use_file_access_save_and_swap);

	ClassDB::bind_method(D_METHOD("set_thread_name", "name"), &OS::set_thread_name);
	ClassDB::bind_method(D_METHOD("get_thread_caller_id"), &OS::get_thread_caller_id);
	ClassDB::bind_method(D_METHOD("get_main_thread_id"), &OS::get_main_thread_id);

	ClassDB::bind_method(D_METHOD("has_feature", "tag_name"), &OS::has_feature);
	ClassDB::bind_method(D_METHOD("is_sandboxed"), &OS::is_sandboxed);

	ClassDB::bind_method(D_METHOD("request_permission", "name"), &OS::request_permission);
	ClassDB::bind_method(D_METHOD("request_permissions"), &OS::request_permissions);
	ClassDB::bind_method(D_METHOD("get_granted_permissions"), &OS::get_granted_permissions);
	ClassDB::bind_method(D_METHOD("revoke_granted_permissions"), &OS::revoke_granted_permissions);

	ClassDB::bind_method(D_METHOD("add_logger", "logger"), &OS::add_logger);
	ClassDB::bind_method(D_METHOD("remove_logger", "logger"), &OS::remove_logger);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "low_processor_usage_mode"), "set_low_processor_usage_mode", "is_in_low_processor_usage_mode");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "low_processor_usage_mode_sleep_usec"), "set_low_processor_usage_mode_sleep_usec", "get_low_processor_usage_mode_sleep_usec");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "delta_smoothing"), "set_delta_smoothing", "is_delta_smoothing_enabled");

	// Those default values need to be specified for the docs generator,
	// to avoid using values from the documentation writer's own OS instance.
	ADD_PROPERTY_DEFAULT("low_processor_usage_mode", false);
	ADD_PROPERTY_DEFAULT("low_processor_usage_mode_sleep_usec", 6900);

#ifndef DISABLE_DEPRECATED
	BIND_ENUM_CONSTANT(RENDERING_DRIVER_VULKAN);
	BIND_ENUM_CONSTANT(RENDERING_DRIVER_OPENGL3);
	BIND_ENUM_CONSTANT(RENDERING_DRIVER_D3D12);
	BIND_ENUM_CONSTANT(RENDERING_DRIVER_METAL);
#endif // DISABLE_DEPRECATED

	BIND_ENUM_CONSTANT(SYSTEM_DIR_DESKTOP);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_DCIM);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_DOCUMENTS);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_DOWNLOADS);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_MOVIES);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_MUSIC);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_PICTURES);
	BIND_ENUM_CONSTANT(SYSTEM_DIR_RINGTONES);

	BIND_ENUM_CONSTANT(STD_HANDLE_INVALID);
	BIND_ENUM_CONSTANT(STD_HANDLE_CONSOLE);
	BIND_ENUM_CONSTANT(STD_HANDLE_FILE);
	BIND_ENUM_CONSTANT(STD_HANDLE_PIPE);
	BIND_ENUM_CONSTANT(STD_HANDLE_UNKNOWN);
}

OS::OS() {
	singleton = this;
}

OS::~OS() {
	if (singleton == this) {
		singleton = nullptr;
	}

	if (logger_bind) {
		logger_bind->clear();
	}
}

////// Geometry2D //////

Geometry2D *Geometry2D::get_singleton() {
	return singleton;
}

bool Geometry2D::is_point_in_circle(const Vector2 &p_point, const Vector2 &p_circle_pos, real_t p_circle_radius) {
	return ::Geometry2D::is_point_in_circle(p_point, p_circle_pos, p_circle_radius);
}

real_t Geometry2D::segment_intersects_circle(const Vector2 &p_from, const Vector2 &p_to, const Vector2 &p_circle_pos, real_t p_circle_radius) {
	return ::Geometry2D::segment_intersects_circle(p_from, p_to, p_circle_pos, p_circle_radius);
}

Variant Geometry2D::segment_intersects_segment(const Vector2 &p_from_a, const Vector2 &p_to_a, const Vector2 &p_from_b, const Vector2 &p_to_b) {
	Vector2 result;
	if (::Geometry2D::segment_intersects_segment(p_from_a, p_to_a, p_from_b, p_to_b, &result)) {
		return result;
	} else {
		return Variant();
	}
}

Variant Geometry2D::line_intersects_line(const Vector2 &p_from_a, const Vector2 &p_dir_a, const Vector2 &p_from_b, const Vector2 &p_dir_b) {
	Vector2 result;
	if (::Geometry2D::line_intersects_line(p_from_a, p_dir_a, p_from_b, p_dir_b, result)) {
		return result;
	} else {
		return Variant();
	}
}

Vector<Vector2> Geometry2D::get_closest_points_between_segments(const Vector2 &p_p1, const Vector2 &p_q1, const Vector2 &p_p2, const Vector2 &p_q2) {
	Vector2 r1, r2;
	::Geometry2D::get_closest_points_between_segments(p_p1, p_q1, p_p2, p_q2, r1, r2);
	Vector<Vector2> r = { r1, r2 };
	return r;
}

Vector2 Geometry2D::get_closest_point_to_segment(const Vector2 &p_point, const Vector2 &p_a, const Vector2 &p_b) {
	return ::Geometry2D::get_closest_point_to_segment(p_point, p_a, p_b);
}

Vector2 Geometry2D::get_closest_point_to_segment_uncapped(const Vector2 &p_point, const Vector2 &p_a, const Vector2 &p_b) {
	return ::Geometry2D::get_closest_point_to_segment_uncapped(p_point, p_a, p_b);
}

bool Geometry2D::point_is_inside_triangle(const Vector2 &p_s, const Vector2 &p_a, const Vector2 &p_b, const Vector2 &p_c) const {
	return ::Geometry2D::is_point_in_triangle(p_s, p_a, p_b, p_c);
}

bool Geometry2D::is_polygon_clockwise(const Vector<Vector2> &p_polygon) {
	return ::Geometry2D::is_polygon_clockwise(p_polygon);
}

bool Geometry2D::is_point_in_polygon(const Point2 &p_point, const Vector<Vector2> &p_polygon) {
	return ::Geometry2D::is_point_in_polygon(p_point, p_polygon);
}

Vector<int> Geometry2D::triangulate_polygon(const Vector<Vector2> &p_polygon) {
	return ::Geometry2D::triangulate_polygon(p_polygon);
}

Vector<int> Geometry2D::triangulate_delaunay(const Vector<Vector2> &p_points) {
	return ::Geometry2D::triangulate_delaunay(p_points);
}

Vector<Point2> Geometry2D::convex_hull(const Vector<Point2> &p_points) {
	return ::Geometry2D::convex_hull(p_points);
}

TypedArray<PackedVector2Array> Geometry2D::decompose_polygon_in_convex(const Vector<Vector2> &p_polygon) {
	Vector<Vector<Point2>> decomp = ::Geometry2D::decompose_polygon_in_convex(p_polygon);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < decomp.size(); ++i) {
		ret.push_back(decomp[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::merge_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b) {
	Vector<Vector<Point2>> polys = ::Geometry2D::merge_polygons(p_polygon_a, p_polygon_b);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::clip_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b) {
	Vector<Vector<Point2>> polys = ::Geometry2D::clip_polygons(p_polygon_a, p_polygon_b);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::intersect_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b) {
	Vector<Vector<Point2>> polys = ::Geometry2D::intersect_polygons(p_polygon_a, p_polygon_b);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::exclude_polygons(const Vector<Vector2> &p_polygon_a, const Vector<Vector2> &p_polygon_b) {
	Vector<Vector<Point2>> polys = ::Geometry2D::exclude_polygons(p_polygon_a, p_polygon_b);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::clip_polyline_with_polygon(const Vector<Vector2> &p_polyline, const Vector<Vector2> &p_polygon) {
	Vector<Vector<Point2>> polys = ::Geometry2D::clip_polyline_with_polygon(p_polyline, p_polygon);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::intersect_polyline_with_polygon(const Vector<Vector2> &p_polyline, const Vector<Vector2> &p_polygon) {
	Vector<Vector<Point2>> polys = ::Geometry2D::intersect_polyline_with_polygon(p_polyline, p_polygon);

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::offset_polygon(const Vector<Vector2> &p_polygon, real_t p_delta, PolyJoinType p_join_type) {
	Vector<Vector<Point2>> polys = ::Geometry2D::offset_polygon(p_polygon, p_delta, ::Geometry2D::PolyJoinType(p_join_type));

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

TypedArray<PackedVector2Array> Geometry2D::offset_polyline(const Vector<Vector2> &p_polygon, real_t p_delta, PolyJoinType p_join_type, PolyEndType p_end_type) {
	Vector<Vector<Point2>> polys = ::Geometry2D::offset_polyline(p_polygon, p_delta, ::Geometry2D::PolyJoinType(p_join_type), ::Geometry2D::PolyEndType(p_end_type));

	TypedArray<PackedVector2Array> ret;

	for (int i = 0; i < polys.size(); ++i) {
		ret.push_back(polys[i]);
	}
	return ret;
}

Dictionary Geometry2D::make_atlas(const Vector<Size2> &p_rects) {
	Dictionary ret;

	Vector<Size2i> rects;
	for (int i = 0; i < p_rects.size(); i++) {
		rects.push_back(p_rects[i]);
	}

	Vector<Point2i> result;
	Size2i size;

	::Geometry2D::make_atlas(rects, result, size);

	Vector<Point2> r_result;
	for (int i = 0; i < result.size(); i++) {
		r_result.push_back(result[i]);
	}

	ret["points"] = r_result;
	ret["size"] = size;

	return ret;
}

TypedArray<Point2i> Geometry2D::bresenham_line(const Point2i &p_from, const Point2i &p_to) {
	Vector<Point2i> points = ::Geometry2D::bresenham_line(p_from, p_to);

	TypedArray<Point2i> result;
	result.resize(points.size());

	for (int i = 0; i < points.size(); i++) {
		result[i] = points[i];
	}

	return result;
}

void Geometry2D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_point_in_circle", "point", "circle_position", "circle_radius"), &Geometry2D::is_point_in_circle);
	ClassDB::bind_method(D_METHOD("segment_intersects_circle", "segment_from", "segment_to", "circle_position", "circle_radius"), &Geometry2D::segment_intersects_circle);
	ClassDB::bind_method(D_METHOD("segment_intersects_segment", "from_a", "to_a", "from_b", "to_b"), &Geometry2D::segment_intersects_segment);
	ClassDB::bind_method(D_METHOD("line_intersects_line", "from_a", "dir_a", "from_b", "dir_b"), &Geometry2D::line_intersects_line);

	ClassDB::bind_method(D_METHOD("get_closest_points_between_segments", "p1", "q1", "p2", "q2"), &Geometry2D::get_closest_points_between_segments);

	ClassDB::bind_method(D_METHOD("get_closest_point_to_segment", "point", "s1", "s2"), &Geometry2D::get_closest_point_to_segment);

	ClassDB::bind_method(D_METHOD("get_closest_point_to_segment_uncapped", "point", "s1", "s2"), &Geometry2D::get_closest_point_to_segment_uncapped);

	ClassDB::bind_method(D_METHOD("point_is_inside_triangle", "point", "a", "b", "c"), &Geometry2D::point_is_inside_triangle);

	ClassDB::bind_method(D_METHOD("is_polygon_clockwise", "polygon"), &Geometry2D::is_polygon_clockwise);
	ClassDB::bind_method(D_METHOD("is_point_in_polygon", "point", "polygon"), &Geometry2D::is_point_in_polygon);
	ClassDB::bind_method(D_METHOD("triangulate_polygon", "polygon"), &Geometry2D::triangulate_polygon);
	ClassDB::bind_method(D_METHOD("triangulate_delaunay", "points"), &Geometry2D::triangulate_delaunay);
	ClassDB::bind_method(D_METHOD("convex_hull", "points"), &Geometry2D::convex_hull);
	ClassDB::bind_method(D_METHOD("decompose_polygon_in_convex", "polygon"), &Geometry2D::decompose_polygon_in_convex);

	ClassDB::bind_method(D_METHOD("merge_polygons", "polygon_a", "polygon_b"), &Geometry2D::merge_polygons);
	ClassDB::bind_method(D_METHOD("clip_polygons", "polygon_a", "polygon_b"), &Geometry2D::clip_polygons);
	ClassDB::bind_method(D_METHOD("intersect_polygons", "polygon_a", "polygon_b"), &Geometry2D::intersect_polygons);
	ClassDB::bind_method(D_METHOD("exclude_polygons", "polygon_a", "polygon_b"), &Geometry2D::exclude_polygons);

	ClassDB::bind_method(D_METHOD("clip_polyline_with_polygon", "polyline", "polygon"), &Geometry2D::clip_polyline_with_polygon);
	ClassDB::bind_method(D_METHOD("intersect_polyline_with_polygon", "polyline", "polygon"), &Geometry2D::intersect_polyline_with_polygon);

	ClassDB::bind_method(D_METHOD("offset_polygon", "polygon", "delta", "join_type"), &Geometry2D::offset_polygon, DEFVAL(JOIN_SQUARE));
	ClassDB::bind_method(D_METHOD("offset_polyline", "polyline", "delta", "join_type", "end_type"), &Geometry2D::offset_polyline, DEFVAL(JOIN_SQUARE), DEFVAL(END_SQUARE));

	ClassDB::bind_method(D_METHOD("make_atlas", "sizes"), &Geometry2D::make_atlas);

	ClassDB::bind_method(D_METHOD("bresenham_line", "from", "to"), &Geometry2D::bresenham_line);

	BIND_ENUM_CONSTANT(OPERATION_UNION);
	BIND_ENUM_CONSTANT(OPERATION_DIFFERENCE);
	BIND_ENUM_CONSTANT(OPERATION_INTERSECTION);
	BIND_ENUM_CONSTANT(OPERATION_XOR);

	BIND_ENUM_CONSTANT(JOIN_SQUARE);
	BIND_ENUM_CONSTANT(JOIN_ROUND);
	BIND_ENUM_CONSTANT(JOIN_MITER);

	BIND_ENUM_CONSTANT(END_POLYGON);
	BIND_ENUM_CONSTANT(END_JOINED);
	BIND_ENUM_CONSTANT(END_BUTT);
	BIND_ENUM_CONSTANT(END_SQUARE);
	BIND_ENUM_CONSTANT(END_ROUND);
}

////// Geometry3D //////

Geometry3D *Geometry3D::get_singleton() {
	return singleton;
}

Vector<Vector3> Geometry3D::compute_convex_mesh_points(const TypedArray<Plane> &p_planes) {
	Vector<Plane> planes_vec;
	int size = p_planes.size();
	planes_vec.resize(size);
	for (int i = 0; i < size; ++i) {
		planes_vec.set(i, p_planes[i]);
	}
	Variant ret = ::Geometry3D::compute_convex_mesh_points(planes_vec.ptr(), size);
	return ret;
}

TypedArray<Plane> Geometry3D::build_box_planes(const Vector3 &p_extents) {
	Variant ret = ::Geometry3D::build_box_planes(p_extents);
	return ret;
}

TypedArray<Plane> Geometry3D::build_cylinder_planes(float p_radius, float p_height, int p_sides, Vector3::Axis p_axis) {
	Variant ret = ::Geometry3D::build_cylinder_planes(p_radius, p_height, p_sides, p_axis);
	return ret;
}

TypedArray<Plane> Geometry3D::build_capsule_planes(float p_radius, float p_height, int p_sides, int p_lats, Vector3::Axis p_axis) {
	Variant ret = ::Geometry3D::build_capsule_planes(p_radius, p_height, p_sides, p_lats, p_axis);
	return ret;
}

Vector<Vector3> Geometry3D::get_closest_points_between_segments(const Vector3 &p_p1, const Vector3 &p_p2, const Vector3 &p_q1, const Vector3 &p_q2) {
	Vector3 r1, r2;
	::Geometry3D::get_closest_points_between_segments(p_p1, p_p2, p_q1, p_q2, r1, r2);
	Vector<Vector3> r = { r1, r2 };
	return r;
}

Vector3 Geometry3D::get_closest_point_to_segment(const Vector3 &p_point, const Vector3 &p_a, const Vector3 &p_b) {
	return ::Geometry3D::get_closest_point_to_segment(p_point, p_a, p_b);
}

Vector3 Geometry3D::get_closest_point_to_segment_uncapped(const Vector3 &p_point, const Vector3 &p_a, const Vector3 &p_b) {
	return ::Geometry3D::get_closest_point_to_segment_uncapped(p_point, p_a, p_b);
}

Vector3 Geometry3D::get_triangle_barycentric_coords(const Vector3 &p_point, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2) {
	Vector3 res = ::Geometry3D::triangle_get_barycentric_coords(p_v0, p_v1, p_v2, p_point);
	return res;
}

Variant Geometry3D::ray_intersects_triangle(const Vector3 &p_from, const Vector3 &p_dir, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2) {
	Vector3 res;
	if (::Geometry3D::ray_intersects_triangle(p_from, p_dir, p_v0, p_v1, p_v2, &res)) {
		return res;
	} else {
		return Variant();
	}
}

Variant Geometry3D::segment_intersects_triangle(const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_v0, const Vector3 &p_v1, const Vector3 &p_v2) {
	Vector3 res;
	if (::Geometry3D::segment_intersects_triangle(p_from, p_to, p_v0, p_v1, p_v2, &res)) {
		return res;
	} else {
		return Variant();
	}
}

Vector<Vector3> Geometry3D::segment_intersects_sphere(const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_sphere_pos, real_t p_sphere_radius) {
	Vector<Vector3> r;
	Vector3 res, norm;
	if (!::Geometry3D::segment_intersects_sphere(p_from, p_to, p_sphere_pos, p_sphere_radius, &res, &norm)) {
		return r;
	}

	r.resize(2);
	r.set(0, res);
	r.set(1, norm);
	return r;
}

Vector<Vector3> Geometry3D::segment_intersects_cylinder(const Vector3 &p_from, const Vector3 &p_to, float p_height, float p_radius) {
	Vector<Vector3> r;
	Vector3 res, norm;
	if (!::Geometry3D::segment_intersects_cylinder(p_from, p_to, p_height, p_radius, &res, &norm)) {
		return r;
	}

	r.resize(2);
	r.set(0, res);
	r.set(1, norm);
	return r;
}

Vector<Vector3> Geometry3D::segment_intersects_convex(const Vector3 &p_from, const Vector3 &p_to, const TypedArray<Plane> &p_planes) {
	Vector<Vector3> r;
	Vector3 res, norm;
	Vector<Plane> planes = Variant(p_planes);
	if (!::Geometry3D::segment_intersects_convex(p_from, p_to, planes.ptr(), planes.size(), &res, &norm)) {
		return r;
	}

	r.resize(2);
	r.set(0, res);
	r.set(1, norm);
	return r;
}

Vector<Vector3> Geometry3D::clip_polygon(const Vector<Vector3> &p_points, const Plane &p_plane) {
	return ::Geometry3D::clip_polygon(p_points, p_plane);
}

Vector<int32_t> Geometry3D::tetrahedralize_delaunay(const Vector<Vector3> &p_points) {
	return ::Geometry3D::tetrahedralize_delaunay(p_points);
}

void Geometry3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("compute_convex_mesh_points", "planes"), &Geometry3D::compute_convex_mesh_points);
	ClassDB::bind_method(D_METHOD("build_box_planes", "extents"), &Geometry3D::build_box_planes);
	ClassDB::bind_method(D_METHOD("build_cylinder_planes", "radius", "height", "sides", "axis"), &Geometry3D::build_cylinder_planes, DEFVAL(Vector3::AXIS_Z));
	ClassDB::bind_method(D_METHOD("build_capsule_planes", "radius", "height", "sides", "lats", "axis"), &Geometry3D::build_capsule_planes, DEFVAL(Vector3::AXIS_Z));

	ClassDB::bind_method(D_METHOD("get_closest_points_between_segments", "p1", "p2", "q1", "q2"), &Geometry3D::get_closest_points_between_segments);

	ClassDB::bind_method(D_METHOD("get_closest_point_to_segment", "point", "s1", "s2"), &Geometry3D::get_closest_point_to_segment);

	ClassDB::bind_method(D_METHOD("get_closest_point_to_segment_uncapped", "point", "s1", "s2"), &Geometry3D::get_closest_point_to_segment_uncapped);

	ClassDB::bind_method(D_METHOD("get_triangle_barycentric_coords", "point", "a", "b", "c"), &Geometry3D::get_triangle_barycentric_coords);

	ClassDB::bind_method(D_METHOD("ray_intersects_triangle", "from", "dir", "a", "b", "c"), &Geometry3D::ray_intersects_triangle);
	ClassDB::bind_method(D_METHOD("segment_intersects_triangle", "from", "to", "a", "b", "c"), &Geometry3D::segment_intersects_triangle);
	ClassDB::bind_method(D_METHOD("segment_intersects_sphere", "from", "to", "sphere_position", "sphere_radius"), &Geometry3D::segment_intersects_sphere);
	ClassDB::bind_method(D_METHOD("segment_intersects_cylinder", "from", "to", "height", "radius"), &Geometry3D::segment_intersects_cylinder);
	ClassDB::bind_method(D_METHOD("segment_intersects_convex", "from", "to", "planes"), &Geometry3D::segment_intersects_convex);

	ClassDB::bind_method(D_METHOD("clip_polygon", "points", "plane"), &Geometry3D::clip_polygon);
	ClassDB::bind_method(D_METHOD("tetrahedralize_delaunay", "points"), &Geometry3D::tetrahedralize_delaunay);
}

////// Marshalls //////

Marshalls *Marshalls::get_singleton() {
	return singleton;
}

String Marshalls::variant_to_base64(const Variant &p_var, bool p_full_objects) {
	int len;
	Error err = encode_variant(p_var, nullptr, len, p_full_objects);
	ERR_FAIL_COND_V_MSG(err != OK, "", "Error when trying to encode Variant.");

	Vector<uint8_t> buff;
	buff.resize(len);
	uint8_t *w = buff.ptrw();

	err = encode_variant(p_var, &w[0], len, p_full_objects);
	ERR_FAIL_COND_V_MSG(err != OK, "", "Error when trying to encode Variant.");

	String ret = CryptoCore::b64_encode_str(&w[0], len);
	ERR_FAIL_COND_V(ret.is_empty(), ret);

	return ret;
}

Variant Marshalls::base64_to_variant(const String &p_str, bool p_allow_objects) {
	int strlen = p_str.length();
	CharString cstr = p_str.ascii();

	Vector<uint8_t> buf;
	buf.resize(strlen / 4 * 3 + 1);
	uint8_t *w = buf.ptrw();

	size_t len = 0;
	ERR_FAIL_COND_V(CryptoCore::b64_decode(&w[0], buf.size(), &len, (unsigned char *)cstr.get_data(), strlen) != OK, Variant());

	Variant v;
	Error err = decode_variant(v, &w[0], len, nullptr, p_allow_objects);
	ERR_FAIL_COND_V_MSG(err != OK, Variant(), "Error when trying to decode Variant.");

	return v;
}

String Marshalls::raw_to_base64(const Vector<uint8_t> &p_arr) {
	String ret = CryptoCore::b64_encode_str(p_arr.ptr(), p_arr.size());
	ERR_FAIL_COND_V(ret.is_empty(), ret);
	return ret;
}

Vector<uint8_t> Marshalls::base64_to_raw(const String &p_str) {
	int strlen = p_str.length();
	CharString cstr = p_str.ascii();

	size_t arr_len = 0;
	Vector<uint8_t> buf;
	{
		buf.resize(strlen / 4 * 3 + 1);
		uint8_t *w = buf.ptrw();

		ERR_FAIL_COND_V(CryptoCore::b64_decode(&w[0], buf.size(), &arr_len, (unsigned char *)cstr.get_data(), strlen) != OK, Vector<uint8_t>());
	}
	buf.resize(arr_len);

	return buf;
}

String Marshalls::utf8_to_base64(const String &p_str) {
	if (p_str.is_empty()) {
		return String();
	}
	CharString cstr = p_str.utf8();
	String ret = CryptoCore::b64_encode_str((unsigned char *)cstr.get_data(), cstr.length());
	ERR_FAIL_COND_V(ret.is_empty(), ret);
	return ret;
}

String Marshalls::base64_to_utf8(const String &p_str) {
	int strlen = p_str.length();
	CharString cstr = p_str.ascii();

	Vector<uint8_t> buf;
	buf.resize(strlen / 4 * 3 + 1 + 1);
	uint8_t *w = buf.ptrw();

	size_t len = 0;
	ERR_FAIL_COND_V(CryptoCore::b64_decode(&w[0], buf.size(), &len, (unsigned char *)cstr.get_data(), strlen) != OK, String());

	w[len] = 0;
	String ret = String::utf8((char *)&w[0]);

	return ret;
}

void Marshalls::_bind_methods() {
	ClassDB::bind_method(D_METHOD("variant_to_base64", "variant", "full_objects"), &Marshalls::variant_to_base64, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("base64_to_variant", "base64_str", "allow_objects"), &Marshalls::base64_to_variant, DEFVAL(false));

	ClassDB::bind_method(D_METHOD("raw_to_base64", "array"), &Marshalls::raw_to_base64);
	ClassDB::bind_method(D_METHOD("base64_to_raw", "base64_str"), &Marshalls::base64_to_raw);

	ClassDB::bind_method(D_METHOD("utf8_to_base64", "utf8_str"), &Marshalls::utf8_to_base64);
	ClassDB::bind_method(D_METHOD("base64_to_utf8", "base64_str"), &Marshalls::base64_to_utf8);
}

////// Semaphore //////

void Semaphore::wait() {
	semaphore.wait();
}

bool Semaphore::try_wait() {
	return semaphore.try_wait();
}

void Semaphore::post(int p_count) {
	ERR_FAIL_COND(p_count <= 0);
	semaphore.post(p_count);
}

void Semaphore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("wait"), &Semaphore::wait);
	ClassDB::bind_method(D_METHOD("try_wait"), &Semaphore::try_wait);
	ClassDB::bind_method(D_METHOD("post", "count"), &Semaphore::post, DEFVAL(1));
}

////// Mutex //////

void Mutex::lock() {
	mutex.lock();
}

bool Mutex::try_lock() {
	return mutex.try_lock();
}

void Mutex::unlock() {
	mutex.unlock();
}

void Mutex::_bind_methods() {
	ClassDB::bind_method(D_METHOD("lock"), &Mutex::lock);
	ClassDB::bind_method(D_METHOD("try_lock"), &Mutex::try_lock);
	ClassDB::bind_method(D_METHOD("unlock"), &Mutex::unlock);
}

////// Thread //////

void Thread::_start_func(void *p_ud) {
	Ref<Thread> *tud = (Ref<Thread> *)p_ud;
	Ref<Thread> t = *tud;
	memdelete(tud);

	if (!t->target_callable.is_valid()) {
		t->running.clear();
		ERR_FAIL_MSG(vformat("Could not call function '%s' on previously freed instance to start thread %s.", t->target_callable.get_method(), t->get_id()));
	}

	// Finding out a suitable name for the thread can involve querying a node, if the target is one.
	// We know this is safe (unless the user is causing life cycle race conditions, which would be a bug on their part).
	set_current_thread_safe_for_nodes(true);
	String func_name = t->target_callable.is_custom() ? t->target_callable.get_custom()->get_as_text() : String(t->target_callable.get_method());
	set_current_thread_safe_for_nodes(false);
	::Thread::set_name(func_name);

	// To avoid a circular reference between the thread and the script which can possibly contain a reference
	// to the thread, we will do the call (keeping a reference up to that point) and then break chains with it.
	// When the call returns, we will reference the thread again if possible.
	ObjectID th_instance_id = t->get_instance_id();
	Callable target_callable = t->target_callable;
	String id = t->get_id();
	t = Ref<Thread>();

	Callable::CallError ce;
	Variant ret;
	target_callable.callp(nullptr, 0, ret, ce);
	// If script properly kept a reference to the thread, we should be able to re-reference it now
	// (well, or if the call failed, since we had to break chains anyway because the outcome isn't known upfront).
	t = ObjectDB::get_ref<Thread>(th_instance_id);
	if (t.is_valid()) {
		t->ret = ret;
		t->running.clear();
	} else {
		// We could print a warning here, but the Thread object will be eventually destroyed
		// noticing wait_to_finish() hasn't been called on it, and it will print a warning itself.
	}

	if (ce.error != Callable::CallError::CALL_OK) {
		ERR_FAIL_MSG(vformat("Could not call function '%s' to start thread %s: %s.", func_name, id, Variant::get_callable_error_text(target_callable, nullptr, 0, ce)));
	}
}

Error Thread::start(const Callable &p_callable, Priority p_priority) {
	ERR_FAIL_COND_V_MSG(is_started(), ERR_ALREADY_IN_USE, "Thread already started.");
	ERR_FAIL_COND_V(!p_callable.is_valid(), ERR_INVALID_PARAMETER);
	ERR_FAIL_INDEX_V(p_priority, PRIORITY_MAX, ERR_INVALID_PARAMETER);

	ret = Variant();
	target_callable = p_callable;
	running.set();

	Ref<Thread> *ud = memnew(Ref<Thread>(this));

	::Thread::Settings s;
	s.priority = (::Thread::Priority)p_priority;
	thread.start(_start_func, ud, s);

	return OK;
}

String Thread::get_id() const {
	return itos(thread.get_id());
}

bool Thread::is_started() const {
	return thread.is_started();
}

bool Thread::is_alive() const {
	return running.is_set();
}

Variant Thread::wait_to_finish() {
	ERR_FAIL_COND_V_MSG(!is_started(), Variant(), "Thread must have been started to wait for its completion.");
	thread.wait_to_finish();
	Variant r = ret;
	target_callable = Callable();

	return r;
}

void Thread::set_thread_safety_checks_enabled(bool p_enabled) {
	ERR_FAIL_COND_MSG(::Thread::is_main_thread(), "This call is forbidden on the main thread.");
	set_current_thread_safe_for_nodes(!p_enabled);
}

bool Thread::is_main_thread() {
	return ::Thread::is_main_thread();
}

void Thread::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start", "callable", "priority"), &Thread::start, DEFVAL(PRIORITY_NORMAL));
	ClassDB::bind_method(D_METHOD("get_id"), &Thread::get_id);
	ClassDB::bind_method(D_METHOD("is_started"), &Thread::is_started);
	ClassDB::bind_method(D_METHOD("is_alive"), &Thread::is_alive);
	ClassDB::bind_method(D_METHOD("wait_to_finish"), &Thread::wait_to_finish);

	ClassDB::bind_static_method("Thread", D_METHOD("set_thread_safety_checks_enabled", "enabled"), &Thread::set_thread_safety_checks_enabled);
	ClassDB::bind_static_method("Thread", D_METHOD("is_main_thread"), &Thread::is_main_thread);

	BIND_ENUM_CONSTANT(PRIORITY_LOW);
	BIND_ENUM_CONSTANT(PRIORITY_NORMAL);
	BIND_ENUM_CONSTANT(PRIORITY_HIGH);
}

namespace Special {

////// ClassDB //////

PackedStringArray ClassDB::get_class_list() const {
	LocalVector<StringName> classes;
	::ClassDB::get_class_list(classes);

	PackedStringArray ret;
	ret.resize(classes.size());
	String *ptrw = ret.ptrw();
	int idx = 0;
	for (const StringName &cls : classes) {
		ptrw[idx] = cls;
		idx++;
	}

	return ret;
}

PackedStringArray ClassDB::get_inheriters_from_class(const StringName &p_class) const {
	LocalVector<StringName> classes;
	::ClassDB::get_inheriters_from_class(p_class, classes);

	PackedStringArray ret;
	ret.resize(classes.size());
	int idx = 0;
	for (const StringName &E : classes) {
		ret.set(idx++, E);
	}

	return ret;
}

StringName ClassDB::get_parent_class(const StringName &p_class) const {
	return ::ClassDB::get_parent_class(p_class);
}

bool ClassDB::class_exists(const StringName &p_class) const {
	return ::ClassDB::class_exists(p_class);
}

bool ClassDB::is_parent_class(const StringName &p_class, const StringName &p_inherits) const {
	return ::ClassDB::is_parent_class(p_class, p_inherits);
}

bool ClassDB::can_instantiate(const StringName &p_class) const {
	return ::ClassDB::can_instantiate(p_class);
}

Variant ClassDB::instantiate(const StringName &p_class) const {
	Object *obj = ::ClassDB::instantiate(p_class);
	if (!obj) {
		return Variant();
	}

	RefCounted *r = Object::cast_to<RefCounted>(obj);
	if (r) {
		return Ref<RefCounted>(r);
	} else {
		return obj;
	}
}

ClassDB::APIType ClassDB::class_get_api_type(const StringName &p_class) const {
	::ClassDB::APIType api_type = ::ClassDB::get_api_type(p_class);
	return (APIType)api_type;
}

bool ClassDB::class_has_signal(const StringName &p_class, const StringName &p_signal) const {
	return ::ClassDB::has_signal(p_class, p_signal);
}

Dictionary ClassDB::class_get_signal(const StringName &p_class, const StringName &p_signal) const {
	MethodInfo signal;
	if (::ClassDB::get_signal(p_class, p_signal, &signal)) {
		return signal.operator Dictionary();
	} else {
		return Dictionary();
	}
}

TypedArray<Dictionary> ClassDB::class_get_signal_list(const StringName &p_class, bool p_no_inheritance) const {
	List<MethodInfo> signals;
	::ClassDB::get_signal_list(p_class, &signals, p_no_inheritance);
	TypedArray<Dictionary> ret;

	for (const MethodInfo &E : signals) {
		ret.push_back(E.operator Dictionary());
	}

	return ret;
}

TypedArray<Dictionary> ClassDB::class_get_property_list(const StringName &p_class, bool p_no_inheritance) const {
	List<PropertyInfo> plist;
	::ClassDB::get_property_list(p_class, &plist, p_no_inheritance);
	TypedArray<Dictionary> ret;
	for (const PropertyInfo &E : plist) {
		ret.push_back(E.operator Dictionary());
	}

	return ret;
}

StringName ClassDB::class_get_property_getter(const StringName &p_class, const StringName &p_property) {
	return ::ClassDB::get_property_getter(p_class, p_property);
}

StringName ClassDB::class_get_property_setter(const StringName &p_class, const StringName &p_property) {
	return ::ClassDB::get_property_setter(p_class, p_property);
}

Variant ClassDB::class_get_property(RequiredParam<Object> p_object, const StringName &p_property) const {
	EXTRACT_PARAM_OR_FAIL_V(object, p_object, Variant());
	Variant ret;
	::ClassDB::get_property(object, p_property, ret);
	return ret;
}

Error ClassDB::class_set_property(RequiredParam<Object> p_object, const StringName &p_property, const Variant &p_value) const {
	EXTRACT_PARAM_OR_FAIL_V(object, p_object, ERR_INVALID_PARAMETER);
	bool valid;
	if (!::ClassDB::set_property(object, p_property, p_value, &valid)) {
		return ERR_UNAVAILABLE;
	} else if (!valid) {
		return ERR_INVALID_DATA;
	}
	return OK;
}

Variant ClassDB::class_get_property_default_value(const StringName &p_class, const StringName &p_property) const {
	bool valid;
	Variant ret = ::ClassDB::class_get_default_property_value(p_class, p_property, &valid);
	if (valid) {
		return ret;
	}
	return Variant();
}

bool ClassDB::class_has_method(const StringName &p_class, const StringName &p_method, bool p_no_inheritance) const {
	return ::ClassDB::has_method(p_class, p_method, p_no_inheritance);
}

int ClassDB::class_get_method_argument_count(const StringName &p_class, const StringName &p_method, bool p_no_inheritance) const {
	return ::ClassDB::get_method_argument_count(p_class, p_method, nullptr, p_no_inheritance);
}

TypedArray<Dictionary> ClassDB::class_get_method_list(const StringName &p_class, bool p_no_inheritance) const {
	List<MethodInfo> methods;
	::ClassDB::get_method_list(p_class, &methods, p_no_inheritance);
	TypedArray<Dictionary> ret;

	for (const MethodInfo &method : methods) {
		ret.push_back(method.operator Dictionary());
	}

	return ret;
}

Variant ClassDB::class_call_static(const Variant **p_arguments, int p_argcount, Callable::CallError &r_call_error) {
	if (p_argcount < 2) {
		r_call_error.error = Callable::CallError::CALL_ERROR_TOO_FEW_ARGUMENTS;
		r_call_error.expected = 2;
		return Variant();
	}

	if (!p_arguments[0]->is_string()) {
		r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_call_error.argument = 0;
		r_call_error.expected = Variant::STRING_NAME;
		return Variant();
	}

	if (!p_arguments[1]->is_string()) {
		r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_call_error.argument = 1;
		r_call_error.expected = Variant::STRING_NAME;
		return Variant();
	}

	StringName class_ = *p_arguments[0];
	StringName method = *p_arguments[1];
	const MethodBind *bind = ::ClassDB::get_method(class_, method);
	if (unlikely(!bind)) {
		r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
		ERR_FAIL_V_MSG(Variant(), vformat("Nonexistent method '%s' in base '%s'.", method, class_));
	}
	if (unlikely(!bind->is_static())) {
		r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
		ERR_FAIL_V_MSG(Variant(), vformat("Method '%s' in base '%s' is not static.", method, class_));
	}
	return bind->call(nullptr, p_arguments + 2, p_argcount - 2, r_call_error);
}

PackedStringArray ClassDB::class_get_integer_constant_list(const StringName &p_class, bool p_no_inheritance) const {
	List<String> constants;
	::ClassDB::get_integer_constant_list(p_class, &constants, p_no_inheritance);

	PackedStringArray ret;
	ret.resize(constants.size());
	int idx = 0;
	for (const String &E : constants) {
		ret.set(idx++, E);
	}

	return ret;
}

bool ClassDB::class_has_integer_constant(const StringName &p_class, const StringName &p_name) const {
	bool success;
	::ClassDB::get_integer_constant(p_class, p_name, &success);
	return success;
}

int64_t ClassDB::class_get_integer_constant(const StringName &p_class, const StringName &p_name) const {
	bool found;
	int64_t c = ::ClassDB::get_integer_constant(p_class, p_name, &found);
	ERR_FAIL_COND_V(!found, 0);
	return c;
}

bool ClassDB::class_has_enum(const StringName &p_class, const StringName &p_name, bool p_no_inheritance) const {
	return ::ClassDB::has_enum(p_class, p_name, p_no_inheritance);
}

PackedStringArray ClassDB::class_get_enum_list(const StringName &p_class, bool p_no_inheritance) const {
	List<StringName> enums;
	::ClassDB::get_enum_list(p_class, &enums, p_no_inheritance);

	PackedStringArray ret;
	ret.resize(enums.size());
	int idx = 0;
	for (const StringName &E : enums) {
		ret.set(idx++, E);
	}

	return ret;
}

PackedStringArray ClassDB::class_get_enum_constants(const StringName &p_class, const StringName &p_enum, bool p_no_inheritance) const {
	List<StringName> constants;
	::ClassDB::get_enum_constants(p_class, p_enum, &constants, p_no_inheritance);

	PackedStringArray ret;
	ret.resize(constants.size());
	int idx = 0;
	for (const StringName &E : constants) {
		ret.set(idx++, E);
	}

	return ret;
}

StringName ClassDB::class_get_integer_constant_enum(const StringName &p_class, const StringName &p_name, bool p_no_inheritance) const {
	return ::ClassDB::get_integer_constant_enum(p_class, p_name, p_no_inheritance);
}

bool ClassDB::is_class_enum_bitfield(const StringName &p_class, const StringName &p_enum, bool p_no_inheritance) const {
	return ::ClassDB::is_enum_bitfield(p_class, p_enum, p_no_inheritance);
}

bool ClassDB::is_class_enabled(const StringName &p_class) const {
	return ::ClassDB::is_class_enabled(p_class);
}

bool ClassDB::is_class_exposed(const StringName &p_class) const {
	return ::ClassDB::is_class_exposed(p_class);
}

#ifdef TOOLS_ENABLED
void ClassDB::get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const {
	const String pf = p_function;
	bool first_argument_is_class = false;
	if (p_idx == 0) {
		first_argument_is_class = (pf == "get_inheriters_from_class" || pf == "get_parent_class" ||
				pf == "class_exists" || pf == "can_instantiate" || pf == "instantiate" ||
				pf == "class_has_signal" || pf == "class_get_signal" || pf == "class_get_signal_list" ||
				pf == "class_get_property_list" || pf == "class_get_property" || pf == "class_set_property" ||
				pf == "class_has_method" || pf == "class_get_method_list" ||
				pf == "class_get_integer_constant_list" || pf == "class_has_integer_constant" || pf == "class_get_integer_constant" ||
				pf == "class_has_enum" || pf == "class_get_enum_list" || pf == "class_get_enum_constants" || pf == "class_get_integer_constant_enum" ||
				pf == "is_class_enabled" || pf == "is_class_exposed" || pf == "is_class_enum_bitfield" || pf == "class_get_api_type");
	}
	if (first_argument_is_class || pf == "is_parent_class") {
		LocalVector<StringName> classes;
		::ClassDB::get_class_list(classes);
		for (const StringName &E : classes) {
			if (::ClassDB::is_class_exposed(E)) {
				r_options->push_back(E.string().quote());
			}
		}
	}

	Object::get_argument_options(p_function, p_idx, r_options);
}
#endif

void ClassDB::_bind_methods() {
	::ClassDB::bind_method(D_METHOD("get_class_list"), &ClassDB::get_class_list);
	::ClassDB::bind_method(D_METHOD("get_inheriters_from_class", "class"), &ClassDB::get_inheriters_from_class);
	::ClassDB::bind_method(D_METHOD("get_parent_class", "class"), &ClassDB::get_parent_class);
	::ClassDB::bind_method(D_METHOD("class_exists", "class"), &ClassDB::class_exists);
	::ClassDB::bind_method(D_METHOD("is_parent_class", "class", "inherits"), &ClassDB::is_parent_class);
	::ClassDB::bind_method(D_METHOD("can_instantiate", "class"), &ClassDB::can_instantiate);
	::ClassDB::bind_method(D_METHOD("instantiate", "class"), &ClassDB::instantiate);

	::ClassDB::bind_method(D_METHOD("class_get_api_type", "class"), &ClassDB::class_get_api_type);

	::ClassDB::bind_method(D_METHOD("class_has_signal", "class", "signal"), &ClassDB::class_has_signal);
	::ClassDB::bind_method(D_METHOD("class_get_signal", "class", "signal"), &ClassDB::class_get_signal);
	::ClassDB::bind_method(D_METHOD("class_get_signal_list", "class", "no_inheritance"), &ClassDB::class_get_signal_list, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("class_get_property_list", "class", "no_inheritance"), &ClassDB::class_get_property_list, DEFVAL(false));
	::ClassDB::bind_method(D_METHOD("class_get_property_getter", "class", "property"), &ClassDB::class_get_property_getter);
	::ClassDB::bind_method(D_METHOD("class_get_property_setter", "class", "property"), &ClassDB::class_get_property_setter);
	::ClassDB::bind_method(D_METHOD("class_get_property", "object", "property"), &ClassDB::class_get_property);
	::ClassDB::bind_method(D_METHOD("class_set_property", "object", "property", "value"), &ClassDB::class_set_property);

	::ClassDB::bind_method(D_METHOD("class_get_property_default_value", "class", "property"), &ClassDB::class_get_property_default_value);

	::ClassDB::bind_method(D_METHOD("class_has_method", "class", "method", "no_inheritance"), &ClassDB::class_has_method, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("class_get_method_argument_count", "class", "method", "no_inheritance"), &ClassDB::class_get_method_argument_count, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("class_get_method_list", "class", "no_inheritance"), &ClassDB::class_get_method_list, DEFVAL(false));

	::ClassDB::bind_vararg_method(METHOD_FLAGS_DEFAULT, "class_call_static", &ClassDB::class_call_static, MethodInfo("class_call_static", PropertyInfo(Variant::STRING_NAME, "class"), PropertyInfo(Variant::STRING_NAME, "method")));

	::ClassDB::bind_method(D_METHOD("class_get_integer_constant_list", "class", "no_inheritance"), &ClassDB::class_get_integer_constant_list, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("class_has_integer_constant", "class", "name"), &ClassDB::class_has_integer_constant);
	::ClassDB::bind_method(D_METHOD("class_get_integer_constant", "class", "name"), &ClassDB::class_get_integer_constant);

	::ClassDB::bind_method(D_METHOD("class_has_enum", "class", "name", "no_inheritance"), &ClassDB::class_has_enum, DEFVAL(false));
	::ClassDB::bind_method(D_METHOD("class_get_enum_list", "class", "no_inheritance"), &ClassDB::class_get_enum_list, DEFVAL(false));
	::ClassDB::bind_method(D_METHOD("class_get_enum_constants", "class", "enum", "no_inheritance"), &ClassDB::class_get_enum_constants, DEFVAL(false));
	::ClassDB::bind_method(D_METHOD("class_get_integer_constant_enum", "class", "name", "no_inheritance"), &ClassDB::class_get_integer_constant_enum, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("is_class_enum_bitfield", "class", "enum", "no_inheritance"), &ClassDB::is_class_enum_bitfield, DEFVAL(false));

	::ClassDB::bind_method(D_METHOD("is_class_enabled", "class"), &ClassDB::is_class_enabled);
	::ClassDB::bind_method(D_METHOD("is_class_exposed", "class"), &ClassDB::is_class_exposed);

	BIND_ENUM_CONSTANT(API_CORE);
	BIND_ENUM_CONSTANT(API_EDITOR);
	BIND_ENUM_CONSTANT(API_EXTENSION);
	BIND_ENUM_CONSTANT(API_EDITOR_EXTENSION);
	BIND_ENUM_CONSTANT(API_NONE);
}

} // namespace Special

////// Engine //////

void Engine::set_physics_ticks_per_second(int p_ips) {
	::Engine::get_singleton()->set_physics_ticks_per_second(p_ips);
}

int Engine::get_physics_ticks_per_second() const {
	return ::Engine::get_singleton()->get_physics_ticks_per_second();
}

void Engine::set_max_physics_steps_per_frame(int p_max_physics_steps) {
	::Engine::get_singleton()->set_max_physics_steps_per_frame(p_max_physics_steps);
}

int Engine::get_max_physics_steps_per_frame() const {
	return ::Engine::get_singleton()->get_max_physics_steps_per_frame();
}

void Engine::set_physics_jitter_fix(double p_threshold) {
	::Engine::get_singleton()->set_physics_jitter_fix(p_threshold);
}

double Engine::get_physics_jitter_fix() const {
	return ::Engine::get_singleton()->get_physics_jitter_fix();
}

double Engine::get_physics_interpolation_fraction() const {
	return ::Engine::get_singleton()->get_physics_interpolation_fraction();
}

void Engine::set_max_fps(int p_fps) {
	::Engine::get_singleton()->set_max_fps(p_fps);
}

int Engine::get_max_fps() const {
	return ::Engine::get_singleton()->get_max_fps();
}

/**
 * See core_bind.h: sets the process-wide GPI CPU-SIMD switch.
 * Purpose: GDScript-facing toggle for A/B testing the SIMD and scalar paths.
 * Parameters: p_enabled - true enables SIMD dispatch; false forces scalar.
 * Returns: Nothing.
 * Side effects: Updates the global GPI SIMD flag.
 * Thread safety: Safe from any thread (atomic store).
 * Performance: O(1).
 * Limitations: Does not change the selected backend.
 */
void Engine::set_gpi_simd_enabled(bool p_enabled) {
	GPI::set_simd_enabled(p_enabled);
}

/**
 * See core_bind.h: returns whether GPI CPU-SIMD dispatch is enabled.
 * Purpose: GDScript-facing getter matching set_gpi_simd_enabled().
 * Parameters: None.
 * Returns: true when SIMD dispatch is enabled.
 * Side effects: None.
 * Thread safety: Safe from any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: Reports the switch, not CPU support.
 */
bool Engine::is_gpi_simd_enabled() const {
	return GPI::is_simd_enabled();
}

/**
 * See core_bind.h: returns a snapshot of GPI dispatch counters and backend.
 * Purpose: Lets benchmarks and diagnostics prove which GPI path executed.
 * Parameters: None.
 * Returns: Dictionary with backend, simd/scalar call and element counters.
 * Side effects: Allocates a Dictionary and String.
 * Thread safety: Safe from any thread; best-effort snapshot.
 * Performance: Allocates; use outside hot loops.
 * Limitations: Only counts calls that went through GPI.
 */
Dictionary Engine::get_gpi_dispatch_stats() const {
	const GPI::DispatchStats stats = GPI::get_dispatch_stats();
	Dictionary d;
	d["backend"] = String(GPI::get_backend_name(GPI::get_active_backend()));
	d["simd_calls"] = (int64_t)stats.simd_calls;
	d["scalar_calls"] = (int64_t)stats.scalar_calls;
	d["simd_elements"] = (int64_t)stats.simd_elements;
	d["scalar_elements"] = (int64_t)stats.scalar_elements;
	return d;
}

/**
 * See core_bind.h: returns the active GPI backend name.
 * Purpose: GDScript-facing diagnostics for the selected backend.
 * Parameters: None.
 * Returns: Backend name string.
 * Side effects: None.
 * Thread safety: Safe from any thread.
 * Performance: O(1) plus String construction.
 * Limitations: Reports SCALAR when the SIMD switch is off.
 */
String Engine::get_gpi_active_backend() const {
	return String(GPI::get_backend_name(GPI::get_active_backend()));
}

/**
 * See core_bind.h: resets the GPI dispatch counters to zero.
 * Purpose: Lets a benchmark start a fresh measurement window.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Atomically zeroes all dispatch counters.
 * Thread safety: Safe from any thread; concurrent calls race benignly.
 * Performance: O(1).
 * Limitations: Does not reset backend selection or the SIMD switch.
 */
void Engine::reset_gpi_dispatch_stats() {
	GPI::reset_dispatch_stats();
}

/**
 * See core_bind.h: sets the master GDR mode from a string.
 * Purpose: GDScript-facing setter for the opt-in GDR pipeline switch.
 * Parameters: p_mode - "disabled", "auto" or "enabled" (case-insensitive).
 * Returns: Nothing; invalid values are reported and ignored.
 * Side effects: Updates GDR state and recomputes the stage mask.
 * Thread safety: Call at a frame boundary; not safe during active render.
 * Performance: O(STAGE_MAX); not for per-frame use.
 * Limitations: Does not check renderer support.
 */
void Engine::set_gdr_mode(const String &p_mode) {
	GDR::Mode mode = GDR::MODE_DISABLED;
	if (GDR::parse_mode(p_mode, mode)) {
		GDR::set_mode(mode);
	} else {
		ERR_PRINT(vformat("Unknown GDR mode '%s' (expected disabled, auto or enabled).", p_mode));
	}
}

/**
 * See core_bind.h: returns the current master GDR mode name.
 * Purpose: GDScript-facing getter for diagnostics and logs.
 * Parameters: None.
 * Returns: "Disabled", "Auto" or "Enabled".
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: None.
 */
String Engine::get_gdr_mode() const {
	return String(GDR::get_mode_name(GDR::get_mode()));
}

/**
 * See core_bind.h: sets the global Bone VAT animation backend.
 */
void Engine::set_animation_backend(const String &p_mode) {
	BoneVAT::BackendMode mode = BoneVAT::BACKEND_DEFAULT;
	if (!BoneVAT::parse_backend_mode(p_mode, mode)) {
		ERR_PRINT(vformat("Unknown animation backend '%s' (expected default or vat).", p_mode));
		return;
	}
	BoneVAT::set_backend_mode(mode);
}

/**
 * See core_bind.h: returns current global animation backend name.
 */
String Engine::get_animation_backend() const {
	return String(BoneVAT::get_backend_mode_name(BoneVAT::get_backend_mode()));
}

double Engine::bonevat_timeline_phase(double p_time, double p_duration, bool p_looping) const {
	return BoneVAT::timeline_phase_from_time(p_time, p_duration, p_looping);
}

Dictionary Engine::bonevat_compute_timeline_sample(double p_time, double p_duration, bool p_looping, int p_sample_count) const {
	BoneVAT::TimelineState state;
	state.time = p_time;
	state.duration = p_duration;
	state.looping = p_looping;
	const BoneVAT::TimelineSample sample = BoneVAT::compute_timeline_sample(state, p_sample_count);
	Dictionary result;
	result["valid"] = sample.valid;
	result["phase"] = sample.phase;
	result["index0"] = sample.index0;
	result["index1"] = sample.index1;
	result["alpha"] = sample.alpha;
	result["sample_count"] = sample.sample_count;
	return result;
}

Dictionary Engine::bonevat_validate_sat_asset(const String &p_path) const {
	String error;
	const Ref<BoneVAT::SatSdfAsset> asset = BoneVAT::load_sat_sdf_asset(p_path, error);
	Dictionary result;
	if (asset.is_null()) {
		result["ok"] = false;
		result["error"] = error;
		return result;
	}
	result = BoneVAT::sat_asset_to_dictionary(asset);
	result["ok"] = true;
	result["error"] = "";
	return result;
}

Dictionary Engine::bonevat_validate_temporal_sat_asset(const String &p_path) const {
	String error;
	const Ref<BoneVAT::TemporalSdfAsset> asset = BoneVAT::load_temporal_sdf_asset(p_path, error);
	Dictionary result;
	if (asset.is_null()) {
		result["ok"] = false;
		result["error"] = error;
		return result;
	}
	result = BoneVAT::temporal_asset_to_dictionary(asset);
	result["ok"] = true;
	result["error"] = "";
	return result;
}

/**
 * See core_bind.h: sets one stage's Inherit/Disabled/Enabled override.
 * Purpose: GDScript-facing per-stage switch for A/B testing/debugging.
 * Parameters: p_stage - stage key; p_override - "inherit"/"disabled"/"enabled".
 * Returns: true on success; false with ERR_PRINT on unknown stage/override.
 * Side effects: Updates the override and recomputes the stage mask.
 * Thread safety: Call at a frame boundary; not safe during active render.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Subject to backend capability checks.
 */
bool Engine::set_gdr_stage_override(const String &p_stage, const String &p_override) {
	GDR::Stage stage = GDR::STAGE_GPU_CULLING;
	if (!GDR::find_stage(p_stage, stage)) {
		ERR_PRINT(vformat("Unknown GDR stage '%s'.", p_stage));
		return false;
	}
	GDR::StageOverride override_value = GDR::STAGE_INHERIT;
	if (!GDR::parse_stage_override(p_override, override_value)) {
		ERR_PRINT(vformat("Unknown GDR stage override '%s' (expected inherit, disabled or enabled).", p_override));
		return false;
	}
	GDR::set_stage_override(stage, override_value);
	return true;
}

/**
 * See core_bind.h: returns the configured override name for a stage.
 * Purpose: GDScript-facing diagnostic getter for the explicit override.
 * Parameters: p_stage - stage key.
 * Returns: "Inherit", "Disabled", "Enabled" or "Unknown".
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: Linear stage lookup; not for hot paths.
 * Limitations: Reports the override, not the effective state.
 */
String Engine::get_gdr_stage_override(const String &p_stage) const {
	GDR::Stage stage = GDR::STAGE_GPU_CULLING;
	if (!GDR::find_stage(p_stage, stage)) {
		return "Unknown";
	}
	return String(GDR::get_stage_override_name(GDR::get_stage_override(stage)));
}

/**
 * See core_bind.h: reports whether a stage is effectively enabled.
 * Purpose: GDScript-facing query combining mode, override and capability.
 * Parameters: p_stage - stage key.
 * Returns: true when the stage GPU backend is active; false otherwise.
 * Side effects: None.
 * Thread safety: Any thread (atomic mask load).
 * Performance: Linear stage lookup plus O(1) mask test.
 * Limitations: Does not evaluate Auto-mode workload thresholds.
 */
bool Engine::is_gdr_stage_enabled(const String &p_stage) const {
	GDR::Stage stage = GDR::STAGE_GPU_CULLING;
	if (!GDR::find_stage(p_stage, stage)) {
		return false;
	}
	return GDR::is_stage_enabled(stage);
}

/**
 * See core_bind.h: returns a diagnostic snapshot of all GDR stages.
 * Purpose: GDScript-facing dump for HUD/benchmark logging.
 * Parameters: None.
 * Returns: Dictionary with mode, per-stage info and debug_validation.
 * Side effects: Allocates nested Dictionaries/Variants.
 * Thread safety: Any thread; best-effort snapshot.
 * Performance: Allocates; not for hot paths.
 * Limitations: Display names only.
 */
Dictionary Engine::get_gdr_effective_stages() const {
	return GDR::get_effective_stages();
}

/**
 * See core_bind.h: sets whether optional GDR debug validation is enabled.
 * Purpose: GDScript-facing toggle for extra validation checks.
 * Parameters: p_enabled - requested validation state.
 * Returns: Nothing.
 * Side effects: Updates the global GDR debug-validation flag.
 * Thread safety: Atomic store; readers see the change on next check.
 * Performance: O(1).
 * Limitations: Backends without validation ignore the flag.
 */
void Engine::set_gdr_debug_validation(bool p_enabled) {
	GDR::set_debug_validation_enabled(p_enabled);
}

/**
 * See core_bind.h: returns whether GDR debug validation is enabled.
 * Purpose: GDScript-facing getter for the validation flag.
 * Parameters: None.
 * Returns: true when optional validation is enabled.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: None.
 */
bool Engine::is_gdr_debug_validation_enabled() const {
	return GDR::is_debug_validation_enabled();
}

/**
 * See core_bind.h: sets whether directional shadow maps update each frame.
 * Purpose: GDScript-facing toggle for the directional-shadow measurement switch.
 * Parameters: p_enabled - true (default) updates; false freezes directional shadows.
 * Returns: Nothing.
 * Side effects: Updates the global directional-shadow update flag.
 * Thread safety: Atomic store; the renderer sees the change on the next frame.
 * Performance: O(1).
 * Limitations: Freezing the update leaves the directional shadow stale; measurement only.
 */
void Engine::set_gdr_directional_shadow_update(bool p_enabled) {
	GDR::set_directional_shadow_update_enabled(p_enabled);
}

/**
 * See core_bind.h: returns whether directional shadow maps update each frame.
 * Purpose: GDScript-facing getter for the directional-shadow measurement switch.
 * Parameters: None.
 * Returns: true when directional shadows rebuild each frame; false when frozen.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: None.
 */
bool Engine::is_gdr_directional_shadow_update_enabled() const {
	return GDR::directional_shadow_update_enabled();
}

/**
 * See core_bind.h: sets the directional shadow refresh interval in frames.
 * Purpose: GDScript-facing stagger for the directional shadow refresh.
 * Parameters: p_interval - frames between refreshes; < 1 clamps to 1. The known-
 * defect value 2 is rejected (forced to 1 with a warning, never a hard error).
 * Returns: Nothing.
 * Side effects: Updates the global directional-shadow interval.
 * Thread safety: Atomic store; the renderer sees the change on the next frame.
 * Performance: O(1).
 * Limitations: A larger interval increases shadow lag; opt-in only.
 */
void Engine::set_gdr_directional_shadow_update_interval(int p_interval) {
	GDR::set_directional_shadow_update_interval(p_interval);
}

/**
 * See core_bind.h: returns the directional shadow refresh interval in frames.
 * Purpose: GDScript-facing getter for the directional-shadow stagger.
 * Parameters: None.
 * Returns: Refresh interval N >= 1 (1 = every frame).
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: None.
 */
int Engine::get_gdr_directional_shadow_update_interval() const {
	return GDR::directional_shadow_update_interval();
}

/**
 * See core_bind.h: sets the animation LOD profile from a string.
 * Purpose: GDScript-facing selection of balanced/aggressive profiles.
 * Parameters: p_profile - profile name.
 * Returns: true on success; false with error on invalid name.
 * Side effects: Updates the GDR profile atomic.
 * Thread safety: Call at a frame boundary.
 * Performance: Constant time.
 * Limitations: POC profiles only.
 */
bool Engine::set_gdr_animation_lod_profile(const String &p_profile) {
	GDR::AnimationLodProfile profile = GDR::ANIMATION_LOD_BALANCED;
	if (!GDR::parse_animation_lod_profile(p_profile, profile)) {
		ERR_PRINT(vformat("Unknown animation LOD profile '%s' (expected balanced or aggressive).", p_profile));
		return false;
	}
	GDR::set_animation_lod_profile(profile);
	return true;
}

/**
 * See core_bind.h: returns the active animation LOD profile name.
 * Purpose: Diagnostic/test getter for the effective profile.
 * Parameters: None.
 * Returns: "Balanced", "Aggressive" or "Unknown".
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: Constant time.
 * Limitations: Display name only.
 */
String Engine::get_gdr_animation_lod_profile() const {
	return String(GDR::get_animation_lod_profile_name(GDR::get_animation_lod_profile()));
}

bool Engine::set_gdr_animation_scheduler_mode(const String &p_mode) {
	GDR::AnimationSchedulerMode mode = GDR::ANIMATION_SCHEDULER_PHASE_BUCKETS;
	if (!GDR::parse_animation_scheduler_mode(p_mode, mode)) {
		ERR_PRINT(vformat("Unknown animation scheduler mode '%s' (expected disabled or phase_buckets).", p_mode));
		return false;
	}
	GDR::set_animation_scheduler_mode(mode);
	return true;
}

String Engine::get_gdr_animation_scheduler_mode() const {
	return String(GDR::get_animation_scheduler_mode_name(GDR::get_animation_scheduler_mode()));
}

bool Engine::set_gdr_animation_lod_buckets(const String &p_buckets) {
	int buckets = 0;
	if (!GDR::parse_animation_lod_buckets(p_buckets, buckets)) {
		ERR_PRINT(vformat("Unknown animation LOD bucket setting '%s' (expected auto, 1, 2, 4, 8 or 16).", p_buckets));
		return false;
	}
	GDR::set_animation_lod_buckets_request(buckets);
	return true;
}

String Engine::get_gdr_animation_lod_buckets() const {
	return GDR::get_animation_lod_buckets_name();
}

bool Engine::set_gdr_animation_lod0_policy(const String &p_policy) {
	GDR::AnimationLod0Policy policy = GDR::ANIMATION_LOD0_BUCKET;
	if (!GDR::parse_animation_lod0_policy(p_policy, policy)) {
		ERR_PRINT(vformat("Unknown animation LOD0 policy '%s' (expected bucket or preserve).", p_policy));
		return false;
	}
	GDR::set_animation_lod0_policy(policy);
	return true;
}

String Engine::get_gdr_animation_lod0_policy() const {
	return String(GDR::get_animation_lod0_policy_name(GDR::get_animation_lod0_policy()));
}

bool Engine::set_gdr_animation_lod_budget_ms(double p_budget_ms) {
	if (!(p_budget_ms > 0.0)) {
		ERR_PRINT(vformat("Animation LOD budget must be positive (got %f ms).", p_budget_ms));
		return false;
	}
	GDR::set_animation_lod_budget_ms(p_budget_ms);
	return true;
}

double Engine::get_gdr_animation_lod_budget_ms() const {
	return GDR::get_animation_lod_budget_ms();
}

/**
 * See core_bind.h: sets Auto minimum pose refresh rate.
 * Purpose: Runtime tuning of the controller smoothness guard.
 * Parameters: p_min_pose_hz - non-negative Hz; zero disables.
 * Returns: true on success; false for negative input.
 * Side effects: Stores controller guard atomic.
 * Thread safety: Any thread.
 * Performance: Constant time.
 * Limitations: Forced buckets bypass the guard.
 */
bool Engine::set_gdr_animation_lod_min_pose_hz(double p_min_pose_hz) {
	if (!(p_min_pose_hz >= 0.0)) {
		ERR_PRINT(vformat("Animation LOD minimum pose Hz must be non-negative (got %f Hz).", p_min_pose_hz));
		return false;
	}
	GDR::set_animation_lod_min_pose_hz(p_min_pose_hz);
	return true;
}

/**
 * See core_bind.h: returns Auto minimum pose refresh rate.
 * Purpose: Diagnostics/test getter for the controller smoothness guard.
 * Parameters: None.
 * Returns: Minimum refresh rate in Hz.
 * Side effects: None.
 * Thread safety: Any thread.
 * Performance: Constant time.
 * Limitations: Zero means disabled.
 */
double Engine::get_gdr_animation_lod_min_pose_hz() const {
	return GDR::get_animation_lod_min_pose_hz();
}

void Engine::set_gdr_animation_lod_diagnostics_enabled(bool p_enabled) {
	GDR::set_animation_lod_diagnostics_enabled(p_enabled);
}

bool Engine::is_gdr_animation_lod_diagnostics_enabled() const {
	return GDR::is_animation_lod_diagnostics_enabled();
}

/**
 * See core_bind.h: exposes animation LOD diagnostics to GDScript.
 * Purpose: Lets tests/benchmarks verify scheduler activity.
 * Parameters: None.
 * Returns: Diagnostic Dictionary snapshot.
 * Side effects: Allocates dictionary.
 * Thread safety: Best-effort atomic snapshot.
 * Performance: Not a hot path.
 * Limitations: Diagnostics only.
 */
Dictionary Engine::get_gdr_animation_lod_stats() const {
	return GDR::get_animation_lod_stats();
}

/**
 * See core_bind.h: resets animation LOD diagnostics.
 * Purpose: Clears scheduler counters between test phases.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Resets diagnostic atomics.
 * Thread safety: Atomic stores.
 * Performance: Constant size loop.
 * Limitations: Phase boundaries only.
 */
void Engine::reset_gdr_animation_lod_stats() {
	GDR::reset_animation_lod_stats();
}

/**
 * See core_bind.h: resets animation LOD controller state.
 * Purpose: Restarts Auto adaptation without clearing diagnostics or settings.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Resets controller bucket/EWMA/streaks/cooldown.
 * Thread safety: Main thread (or frame boundary).
 * Performance: Constant time.
 * Limitations: Permanent skeleton phases are preserved.
 */
void Engine::reset_gdr_animation_lod_controller() {
	GDR::reset_animation_lod_controller();
}

/**
 * See core_bind.h: atomically replaces the SAT shadow LOD config.
 * Purpose: Applies distance bands, level->atlas map, debug tints and
 * hysteresis in one validated step (only way to change the level count).
 * Parameters: p_distances - level_count-1 increasing metres; p_atlas_map -
 * level_count entries (-1 native, >=0 atlas LOD); p_tints - optional display
 * shadows colours (padded with defaults); p_hysteresis - ratio in [0, 0.5].
 * Returns: true on success; false on invalid sizes or values.
 * Side effects: Updates engine shadow LOD configuration.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(level_count).
 * Limitations: Atlas indices are validated by the consumer against its assets.
 */
bool Engine::set_sat_shadow_lod_config(const PackedFloat32Array &p_distances, const PackedInt32Array &p_atlas_map, const PackedColorArray &p_tints, double p_hysteresis) {
	return SAT::set_config(p_distances, p_atlas_map, p_tints, float(p_hysteresis));
}

/**
 * See core_bind.h: returns a snapshot dictionary of shadow LOD config.
 * Purpose: Diagnostics, HUD and log output without multiple cross-calls.
 * Parameters: None.
 * Returns: Dictionary of count/distances/map/tints/hysteresis/tint_enabled.
 * Side effects: Allocates a Dictionary.
 * Thread safety: Thread-safe snapshot.
 * Performance: Not a hot path.
 * Limitations: Point-in-time snapshot.
 */
Dictionary Engine::get_sat_shadow_lod_config() const {
	const SAT::ShadowLodConfig config = SAT::get_config();
	Dictionary result;
	result["lod_count"] = config.lod_atlas_map.size();
	result["lod_distances"] = config.lod_distances;
	result["lod_atlas_map"] = config.lod_atlas_map;
	result["lod_tints"] = config.lod_tints;
	result["hysteresis"] = config.hysteresis;
	result["tint_enabled"] = config.tint_enabled;
	result["opacity"] = config.opacity;
	return result;
}

/**
 * See core_bind.h: returns the shadow LOD level count.
 * Purpose: Level count accessor for scripts/HUD.
 * Parameters: None.
 * Returns: 1..SAT::MAX_SHADOW_LOD_LEVELS.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
int Engine::get_sat_shadow_lod_count() const {
	return SAT::get_lod_count();
}

/**
 * See core_bind.h: returns the boundary distances array.
 * Purpose: HUD sliders/diagnostics accessor.
 * Parameters: None.
 * Returns: Copy of level_count-1 boundaries.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small copy.
 * Limitations: None.
 */
PackedFloat32Array Engine::get_sat_shadow_lod_distances() const {
	return SAT::get_lod_distances();
}

/**
 * See core_bind.h: replaces boundary distances for current levels.
 * Purpose: Live boundary tuning.
 * Parameters: p_distances - level_count-1 increasing positive floats.
 * Returns: true on success; false unchanged on invalid input.
 * Side effects: Updates engine config.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(level_count).
 * Limitations: Cannot change level count.
 */
bool Engine::set_sat_shadow_lod_distances(const PackedFloat32Array &p_distances) {
	return SAT::set_lod_distances(p_distances);
}

/**
 * See core_bind.h: returns per-level atlas mapping.
 * Purpose: Exposes native (-1) vs atlas index mapping.
 * Parameters: None.
 * Returns: Copy of level_count entries.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small copy.
 * Limitations: None.
 */
PackedInt32Array Engine::get_sat_shadow_lod_atlas_map() const {
	return SAT::get_lod_atlas_map();
}

/**
 * See core_bind.h: replaces per-level atlas mapping.
 * Purpose: Runtime remap between native and atlas levels.
 * Parameters: p_atlas_map - level_count entries >= -1.
 * Returns: true on success; false unchanged on invalid input.
 * Side effects: Updates engine config.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(level_count).
 * Limitations: Same level count only.
 */
bool Engine::set_sat_shadow_lod_atlas_map(const PackedInt32Array &p_atlas_map) {
	return SAT::set_lod_atlas_map(p_atlas_map);
}

/**
 * See core_bind.h: returns per-level debug tint palette.
 * Purpose: Exposes configured debug shadow colours.
 * Parameters: None.
 * Returns: Copy of level_count colours.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small copy.
 * Limitations: Applies only when tint_enabled is true.
 */
PackedColorArray Engine::get_sat_shadow_lod_tints() const {
	return SAT::get_lod_tints();
}

/**
 * See core_bind.h: replaces per-level debug tint palette.
 * Purpose: Customizes debug shadow colours at runtime.
 * Parameters: p_tints - display colours (normalized to level count).
 * Returns: true.
 * Side effects: Updates engine config.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(level_count).
 * Limitations: Does not enable tinting.
 */
bool Engine::set_sat_shadow_lod_tints(const PackedColorArray &p_tints) {
	return SAT::set_lod_tints(p_tints);
}

/**
 * See core_bind.h: returns one level's configured tint.
 * Purpose: Per-level palette accessor.
 * Parameters: p_lod - shadow LOD level index.
 * Returns: Configured/default tint colour.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Ignores tint_enabled.
 */
Color Engine::get_sat_shadow_lod_tint(int p_lod) const {
	return SAT::get_lod_tint(p_lod);
}

/**
 * See core_bind.h: returns effective tint gated by tint_enabled.
 * Purpose: Renderer accessor for debug tinting.
 * Parameters: p_lod - shadow LOD level index.
 * Returns: Black when disabled/invalid, else configured tint.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Native levels ignore SAT tinting.
 */
Color Engine::get_sat_shadow_lod_shadow_color(int p_lod) const {
	return SAT::get_lod_shadow_color(p_lod);
}

/**
 * See core_bind.h: toggles debug shadow tinting.
 * Purpose: Runtime debug visualization switch.
 * Parameters: p_enabled - true applies configured tints.
 * Returns: Nothing.
 * Side effects: Updates tint_enabled.
 * Thread safety: Thread-safe; consumers refresh materials after.
 * Performance: O(1).
 * Limitations: None.
 */
void Engine::set_sat_shadow_lod_tint_enabled(bool p_enabled) {
	SAT::set_tint_enabled(p_enabled);
}

/**
 * See core_bind.h: queries debug shadow tinting state.
 * Purpose: HUD/debug state query.
 * Parameters: None.
 * Returns: true when tints are active.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
bool Engine::is_sat_shadow_lod_tint_enabled() const {
	return SAT::is_tint_enabled();
}

/**
 * See core_bind.h: sets default SAT shadow opacity.
 * Purpose: Engine-owned default darkness for SAT overlays.
 * Parameters: p_opacity - opacity in [0, 1].
 * Returns: true on success; false unchanged when out of range.
 * Side effects: Updates engine opacity state.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(1).
 * Limitations: Native-shadow levels unaffected.
 */
bool Engine::set_sat_shadow_opacity(double p_opacity) {
	return SAT::set_opacity(float(p_opacity));
}

/**
 * See core_bind.h: returns active SAT shadow opacity.
 * Purpose: Renderer/HUD accessor for the default opacity (0.9).
 * Parameters: None.
 * Returns: Opacity in [0, 1].
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
double Engine::get_sat_shadow_opacity() const {
	return SAT::get_opacity();
}

/**
 * See core_bind.h: sets boundary hysteresis ratio.
 * Purpose: Live anti-popping tuning.
 * Parameters: p_hysteresis - ratio in [0, 0.5].
 * Returns: true on success; false unchanged when out of range.
 * Side effects: Updates engine config.
 * Thread safety: Thread-safe; call at frame boundary.
 * Performance: O(1).
 * Limitations: Values above 0.3 require long travel to switch.
 */
bool Engine::set_sat_shadow_lod_hysteresis(double p_hysteresis) {
	return SAT::set_hysteresis(float(p_hysteresis));
}

/**
 * See core_bind.h: returns active hysteresis ratio.
 * Purpose: Diagnostics accessor.
 * Parameters: None.
 * Returns: Ratio in [0, 0.5].
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
double Engine::get_sat_shadow_lod_hysteresis() const {
	return SAT::get_hysteresis();
}

/**
 * See core_bind.h: resolves distance to shadow LOD level.
 * Purpose: Shared classification with hysteresis.
 * Parameters: p_distance - camera distance metres; p_previous_lod - previous
 * level or negative to ignore hysteresis.
 * Returns: Level index 0..level_count-1.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(level_count).
 * Limitations: Caller chooses distance metric.
 */
int Engine::resolve_sat_shadow_lod(double p_distance, int p_previous_lod) const {
	return SAT::resolve_lod(float(p_distance), p_previous_lod);
}

/**
 * See core_bind.h: batch distance classification.
 * Purpose: One-call LOD resolution for SAT scans/rebuilds.
 * Parameters: p_distances - camera distances metres; p_previous_lods -
 * previous levels for hysteresis (short/negative arrays ignore hysteresis).
 * Returns: PackedInt32Array of level indices aligned with p_distances.
 * Side effects: None.
 * Thread safety: Thread-safe; one config lock for the batch.
 * Performance: O(count * level_count).
 * Limitations: Missing previous entries disable hysteresis for the tail.
 */
PackedInt32Array Engine::resolve_sat_shadow_lod_batch(const PackedFloat32Array &p_distances, const PackedInt32Array &p_previous_lods) const {
	return SAT::resolve_lod_batch(p_distances, p_previous_lods);
}

/**
 * See core_bind.h: returns level's atlas mapping value.
 * Purpose: Level -> native/atlas resolution.
 * Parameters: p_lod - shadow LOD level index.
 * Returns: -1 native or out-of-range; else atlas LOD index.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Validate index with get_sat_shadow_lod_count().
 */
int Engine::get_sat_shadow_lod_atlas_index(int p_lod) const {
	return SAT::get_lod_atlas_index(p_lod);
}

double Engine::get_frames_per_second() const {
	return ::Engine::get_singleton()->get_frames_per_second();
}

uint64_t Engine::get_physics_frames() const {
	return ::Engine::get_singleton()->get_physics_frames();
}

uint64_t Engine::get_process_frames() const {
	return ::Engine::get_singleton()->get_process_frames();
}

void Engine::set_time_scale(double p_scale) {
	::Engine::get_singleton()->set_time_scale(p_scale);
}

double Engine::get_time_scale() {
	return ::Engine::get_singleton()->get_time_scale();
}

int Engine::get_frames_drawn() {
	return ::Engine::get_singleton()->get_frames_drawn();
}

MainLoop *Engine::get_main_loop() const {
	// Needs to remain in OS, since it's actually OS that interacts with it, but it's better exposed here
	return ::OS::get_singleton()->get_main_loop();
}

Dictionary Engine::get_version_info() const {
	return ::Engine::get_singleton()->get_version_info();
}

Dictionary Engine::get_author_info() const {
	return ::Engine::get_singleton()->get_author_info();
}

TypedArray<Dictionary> Engine::get_copyright_info() const {
	return ::Engine::get_singleton()->get_copyright_info();
}

Dictionary Engine::get_donor_info() const {
	return ::Engine::get_singleton()->get_donor_info();
}

Dictionary Engine::get_license_info() const {
	return ::Engine::get_singleton()->get_license_info();
}

String Engine::get_license_text() const {
	return ::Engine::get_singleton()->get_license_text();
}

String Engine::get_architecture_name() const {
	return ::Engine::get_singleton()->get_architecture_name();
}

bool Engine::is_in_physics_frame() const {
	return ::Engine::get_singleton()->is_in_physics_frame();
}

bool Engine::has_singleton(const StringName &p_name) const {
	return ::Engine::get_singleton()->has_singleton(p_name);
}

Object *Engine::get_singleton_object(const StringName &p_name) const {
	return ::Engine::get_singleton()->get_singleton_object(p_name);
}

void Engine::register_singleton(const StringName &p_name, RequiredParam<Object> p_instance) {
	EXTRACT_PARAM_OR_FAIL(object, p_instance);
	ERR_FAIL_COND_MSG(has_singleton(p_name), vformat("Singleton already registered: '%s'.", String(p_name)));
	ERR_FAIL_COND_MSG(!String(p_name).is_valid_ascii_identifier(), vformat("Singleton name is not a valid identifier: '%s'.", p_name));
	::Engine::Singleton s;
	s.class_name = p_name;
	s.name = p_name;
	s.ptr = object;
	s.user_created = true;
	::Engine::get_singleton()->add_singleton(s);
}

void Engine::unregister_singleton(const StringName &p_name) {
	ERR_FAIL_COND_MSG(!has_singleton(p_name), vformat("Attempt to remove unregistered singleton: '%s'.", String(p_name)));
	ERR_FAIL_COND_MSG(!::Engine::get_singleton()->is_singleton_user_created(p_name), vformat("Attempt to remove non-user created singleton: '%s'.", String(p_name)));
	::Engine::get_singleton()->remove_singleton(p_name);
}

Vector<String> Engine::get_singleton_list() const {
	List<::Engine::Singleton> singletons;
	::Engine::get_singleton()->get_singletons(&singletons);
	Vector<String> ret;
	for (const ::Engine::Singleton &E : singletons) {
		ret.push_back(E.name);
	}
	return ret;
}

Error Engine::register_script_language(RequiredParam<ScriptLanguage> p_language) {
	EXTRACT_PARAM_OR_FAIL_V(language, p_language, ERR_INVALID_PARAMETER);
	return ScriptServer::register_language(language);
}

Error Engine::unregister_script_language(RequiredParam<const ScriptLanguage> p_language) {
	EXTRACT_PARAM_OR_FAIL_V(language, p_language, ERR_INVALID_PARAMETER);
	return ScriptServer::unregister_language(language);
}

int Engine::get_script_language_count() {
	return ScriptServer::get_language_count();
}

ScriptLanguage *Engine::get_script_language(int p_index) const {
	return ScriptServer::get_language(p_index);
}

TypedArray<ScriptBacktrace> Engine::capture_script_backtraces(bool p_include_variables) const {
	Vector<Ref<ScriptBacktrace>> backtraces = ScriptServer::capture_script_backtraces(p_include_variables);
	TypedArray<ScriptBacktrace> result;
	result.resize(backtraces.size());
	for (int i = 0; i < backtraces.size(); i++) {
		result[i] = backtraces[i];
	}
	return result;
}

void Engine::set_editor_hint(bool p_enabled) {
	::Engine::get_singleton()->set_editor_hint(p_enabled);
}

bool Engine::is_editor_hint() const {
	return ::Engine::get_singleton()->is_editor_hint();
}

bool Engine::is_embedded_in_editor() const {
	return ::Engine::get_singleton()->is_embedded_in_editor();
}

String Engine::get_write_movie_path() const {
	return ::Engine::get_singleton()->get_write_movie_path();
}

void Engine::set_print_to_stdout(bool p_enabled) {
	::Engine::get_singleton()->set_print_to_stdout(p_enabled);
}

bool Engine::is_printing_to_stdout() const {
	return ::Engine::get_singleton()->is_printing_to_stdout();
}

void Engine::set_print_error_messages(bool p_enabled) {
	::Engine::get_singleton()->set_print_error_messages(p_enabled);
}

bool Engine::is_printing_error_messages() const {
	return ::Engine::get_singleton()->is_printing_error_messages();
}

#ifdef TOOLS_ENABLED
void Engine::get_argument_options(const StringName &p_function, int p_idx, List<String> *r_options) const {
	const String pf = p_function;
	if (p_idx == 0 && (pf == "has_singleton" || pf == "get_singleton" || pf == "unregister_singleton")) {
		for (const String &E : get_singleton_list()) {
			r_options->push_back(E.quote());
		}
	}
	Object::get_argument_options(p_function, p_idx, r_options);
}
#endif

void Engine::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_physics_ticks_per_second", "physics_ticks_per_second"), &Engine::set_physics_ticks_per_second);
	ClassDB::bind_method(D_METHOD("get_physics_ticks_per_second"), &Engine::get_physics_ticks_per_second);
	ClassDB::bind_method(D_METHOD("set_max_physics_steps_per_frame", "max_physics_steps"), &Engine::set_max_physics_steps_per_frame);
	ClassDB::bind_method(D_METHOD("get_max_physics_steps_per_frame"), &Engine::get_max_physics_steps_per_frame);
	ClassDB::bind_method(D_METHOD("set_physics_jitter_fix", "physics_jitter_fix"), &Engine::set_physics_jitter_fix);
	ClassDB::bind_method(D_METHOD("get_physics_jitter_fix"), &Engine::get_physics_jitter_fix);
	ClassDB::bind_method(D_METHOD("get_physics_interpolation_fraction"), &Engine::get_physics_interpolation_fraction);
	ClassDB::bind_method(D_METHOD("set_max_fps", "max_fps"), &Engine::set_max_fps);
	ClassDB::bind_method(D_METHOD("get_max_fps"), &Engine::get_max_fps);
	ClassDB::bind_method(D_METHOD("set_gpi_simd_enabled", "enabled"), &Engine::set_gpi_simd_enabled);
	ClassDB::bind_method(D_METHOD("is_gpi_simd_enabled"), &Engine::is_gpi_simd_enabled);
	ClassDB::bind_method(D_METHOD("get_gpi_dispatch_stats"), &Engine::get_gpi_dispatch_stats);
	ClassDB::bind_method(D_METHOD("get_gpi_active_backend"), &Engine::get_gpi_active_backend);
	ClassDB::bind_method(D_METHOD("reset_gpi_dispatch_stats"), &Engine::reset_gpi_dispatch_stats);

	ClassDB::bind_method(D_METHOD("set_gdr_mode", "mode"), &Engine::set_gdr_mode);
	ClassDB::bind_method(D_METHOD("get_gdr_mode"), &Engine::get_gdr_mode);
	ClassDB::bind_method(D_METHOD("set_animation_backend", "mode"), &Engine::set_animation_backend);
	ClassDB::bind_method(D_METHOD("get_animation_backend"), &Engine::get_animation_backend);
	ClassDB::bind_method(D_METHOD("bonevat_timeline_phase", "time", "duration", "looping"), &Engine::bonevat_timeline_phase);
	ClassDB::bind_method(D_METHOD("bonevat_compute_timeline_sample", "time", "duration", "looping", "sample_count"), &Engine::bonevat_compute_timeline_sample);
	ClassDB::bind_method(D_METHOD("bonevat_validate_sat_asset", "path"), &Engine::bonevat_validate_sat_asset);
	ClassDB::bind_method(D_METHOD("bonevat_validate_temporal_sat_asset", "path"), &Engine::bonevat_validate_temporal_sat_asset);
	ClassDB::bind_method(D_METHOD("set_gdr_stage_override", "stage", "override"), &Engine::set_gdr_stage_override);
	ClassDB::bind_method(D_METHOD("get_gdr_stage_override", "stage"), &Engine::get_gdr_stage_override);
	ClassDB::bind_method(D_METHOD("is_gdr_stage_enabled", "stage"), &Engine::is_gdr_stage_enabled);
	ClassDB::bind_method(D_METHOD("get_gdr_effective_stages"), &Engine::get_gdr_effective_stages);
	ClassDB::bind_method(D_METHOD("set_gdr_debug_validation", "enabled"), &Engine::set_gdr_debug_validation);
	ClassDB::bind_method(D_METHOD("is_gdr_debug_validation_enabled"), &Engine::is_gdr_debug_validation_enabled);
	ClassDB::bind_method(D_METHOD("set_gdr_directional_shadow_update", "enabled"), &Engine::set_gdr_directional_shadow_update);
	ClassDB::bind_method(D_METHOD("is_gdr_directional_shadow_update_enabled"), &Engine::is_gdr_directional_shadow_update_enabled);
	ClassDB::bind_method(D_METHOD("set_gdr_directional_shadow_update_interval", "interval"), &Engine::set_gdr_directional_shadow_update_interval);
	ClassDB::bind_method(D_METHOD("get_gdr_directional_shadow_update_interval"), &Engine::get_gdr_directional_shadow_update_interval);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod_profile", "profile"), &Engine::set_gdr_animation_lod_profile);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod_profile"), &Engine::get_gdr_animation_lod_profile);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_scheduler_mode", "mode"), &Engine::set_gdr_animation_scheduler_mode);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_scheduler_mode"), &Engine::get_gdr_animation_scheduler_mode);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod_buckets", "buckets"), &Engine::set_gdr_animation_lod_buckets);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod_buckets"), &Engine::get_gdr_animation_lod_buckets);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod0_policy", "policy"), &Engine::set_gdr_animation_lod0_policy);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod0_policy"), &Engine::get_gdr_animation_lod0_policy);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod_budget_ms", "budget_ms"), &Engine::set_gdr_animation_lod_budget_ms);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod_budget_ms"), &Engine::get_gdr_animation_lod_budget_ms);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod_min_pose_hz", "min_pose_hz"), &Engine::set_gdr_animation_lod_min_pose_hz);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod_min_pose_hz"), &Engine::get_gdr_animation_lod_min_pose_hz);
	ClassDB::bind_method(D_METHOD("set_gdr_animation_lod_diagnostics_enabled", "enabled"), &Engine::set_gdr_animation_lod_diagnostics_enabled);
	ClassDB::bind_method(D_METHOD("is_gdr_animation_lod_diagnostics_enabled"), &Engine::is_gdr_animation_lod_diagnostics_enabled);
	ClassDB::bind_method(D_METHOD("get_gdr_animation_lod_stats"), &Engine::get_gdr_animation_lod_stats);
	ClassDB::bind_method(D_METHOD("reset_gdr_animation_lod_stats"), &Engine::reset_gdr_animation_lod_stats);
	ClassDB::bind_method(D_METHOD("reset_gdr_animation_lod_controller"), &Engine::reset_gdr_animation_lod_controller);

	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_config", "distances", "atlas_map", "tints", "hysteresis"), &Engine::set_sat_shadow_lod_config);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_config"), &Engine::get_sat_shadow_lod_config);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_count"), &Engine::get_sat_shadow_lod_count);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_distances"), &Engine::get_sat_shadow_lod_distances);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_distances", "distances"), &Engine::set_sat_shadow_lod_distances);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_atlas_map"), &Engine::get_sat_shadow_lod_atlas_map);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_atlas_map", "atlas_map"), &Engine::set_sat_shadow_lod_atlas_map);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_tints"), &Engine::get_sat_shadow_lod_tints);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_tints", "tints"), &Engine::set_sat_shadow_lod_tints);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_tint", "lod"), &Engine::get_sat_shadow_lod_tint);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_shadow_color", "lod"), &Engine::get_sat_shadow_lod_shadow_color);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_tint_enabled", "enabled"), &Engine::set_sat_shadow_lod_tint_enabled);
	ClassDB::bind_method(D_METHOD("is_sat_shadow_lod_tint_enabled"), &Engine::is_sat_shadow_lod_tint_enabled);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_opacity", "opacity"), &Engine::set_sat_shadow_opacity);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_opacity"), &Engine::get_sat_shadow_opacity);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_lod_hysteresis", "hysteresis"), &Engine::set_sat_shadow_lod_hysteresis);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_hysteresis"), &Engine::get_sat_shadow_lod_hysteresis);
	ClassDB::bind_method(D_METHOD("resolve_sat_shadow_lod", "distance", "previous_lod"), &Engine::resolve_sat_shadow_lod, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("resolve_sat_shadow_lod_batch", "distances", "previous_lods"), &Engine::resolve_sat_shadow_lod_batch);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_lod_atlas_index", "lod"), &Engine::get_sat_shadow_lod_atlas_index);

	ClassDB::bind_method(D_METHOD("set_time_scale", "time_scale"), &Engine::set_time_scale);
	ClassDB::bind_method(D_METHOD("get_time_scale"), &Engine::get_time_scale);

	ClassDB::bind_method(D_METHOD("get_frames_drawn"), &Engine::get_frames_drawn);
	ClassDB::bind_method(D_METHOD("get_frames_per_second"), &Engine::get_frames_per_second);
	ClassDB::bind_method(D_METHOD("get_physics_frames"), &Engine::get_physics_frames);
	ClassDB::bind_method(D_METHOD("get_process_frames"), &Engine::get_process_frames);

	ClassDB::bind_method(D_METHOD("get_main_loop"), &Engine::get_main_loop);

	ClassDB::bind_method(D_METHOD("get_version_info"), &Engine::get_version_info);
	ClassDB::bind_method(D_METHOD("get_author_info"), &Engine::get_author_info);
	ClassDB::bind_method(D_METHOD("get_copyright_info"), &Engine::get_copyright_info);
	ClassDB::bind_method(D_METHOD("get_donor_info"), &Engine::get_donor_info);
	ClassDB::bind_method(D_METHOD("get_license_info"), &Engine::get_license_info);
	ClassDB::bind_method(D_METHOD("get_license_text"), &Engine::get_license_text);

	ClassDB::bind_method(D_METHOD("get_architecture_name"), &Engine::get_architecture_name);

	ClassDB::bind_method(D_METHOD("is_in_physics_frame"), &Engine::is_in_physics_frame);

	ClassDB::bind_method(D_METHOD("has_singleton", "name"), &Engine::has_singleton);
	ClassDB::bind_method(D_METHOD("get_singleton", "name"), &Engine::get_singleton_object);

	ClassDB::bind_method(D_METHOD("register_singleton", "name", "instance"), &Engine::register_singleton);
	ClassDB::bind_method(D_METHOD("unregister_singleton", "name"), &Engine::unregister_singleton);
	ClassDB::bind_method(D_METHOD("get_singleton_list"), &Engine::get_singleton_list);

	ClassDB::bind_method(D_METHOD("register_script_language", "language"), &Engine::register_script_language);
	ClassDB::bind_method(D_METHOD("unregister_script_language", "language"), &Engine::unregister_script_language);
	ClassDB::bind_method(D_METHOD("get_script_language_count"), &Engine::get_script_language_count);
	ClassDB::bind_method(D_METHOD("get_script_language", "index"), &Engine::get_script_language);
	ClassDB::bind_method(D_METHOD("capture_script_backtraces", "include_variables"), &Engine::capture_script_backtraces, DEFVAL(false));

	ClassDB::bind_method(D_METHOD("is_editor_hint"), &Engine::is_editor_hint);
	ClassDB::bind_method(D_METHOD("is_embedded_in_editor"), &Engine::is_embedded_in_editor);

	ClassDB::bind_method(D_METHOD("get_write_movie_path"), &Engine::get_write_movie_path);

	ClassDB::bind_method(D_METHOD("set_print_to_stdout", "enabled"), &Engine::set_print_to_stdout);
	ClassDB::bind_method(D_METHOD("is_printing_to_stdout"), &Engine::is_printing_to_stdout);

	ClassDB::bind_method(D_METHOD("set_print_error_messages", "enabled"), &Engine::set_print_error_messages);
	ClassDB::bind_method(D_METHOD("is_printing_error_messages"), &Engine::is_printing_error_messages);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "print_error_messages"), "set_print_error_messages", "is_printing_error_messages");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "print_to_stdout"), "set_print_to_stdout", "is_printing_to_stdout");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "physics_ticks_per_second"), "set_physics_ticks_per_second", "get_physics_ticks_per_second");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_physics_steps_per_frame"), "set_max_physics_steps_per_frame", "get_max_physics_steps_per_frame");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_fps"), "set_max_fps", "get_max_fps");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "gpi_simd_enabled"), "set_gpi_simd_enabled", "is_gpi_simd_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "time_scale"), "set_time_scale", "get_time_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "physics_jitter_fix"), "set_physics_jitter_fix", "get_physics_jitter_fix");

	// Those default values need to be specified for the docs generator,
	// to avoid using values from a `--quiet` run.
	ADD_PROPERTY_DEFAULT("print_to_stdout", true);
}

////// EngineDebugger //////

bool EngineDebugger::is_active() {
	return ::EngineDebugger::is_active();
}

void EngineDebugger::register_profiler(const StringName &p_name, Ref<EngineProfiler> p_profiler) {
	ERR_FAIL_COND(p_profiler.is_null());
	ERR_FAIL_COND_MSG(p_profiler->is_bound(), "Profiler already registered.");
	ERR_FAIL_COND_MSG(profilers.has(p_name) || has_profiler(p_name), vformat("Profiler name already in use: '%s'.", p_name));
	Error err = p_profiler->bind(p_name);
	ERR_FAIL_COND_MSG(err != OK, vformat("Profiler failed to register with error: %d.", err));
	profilers.insert(p_name, p_profiler);
}

void EngineDebugger::unregister_profiler(const StringName &p_name) {
	ERR_FAIL_COND_MSG(!profilers.has(p_name), vformat("Profiler not registered: '%s'.", p_name));
	profilers[p_name]->unbind();
	profilers.erase(p_name);
}

bool EngineDebugger::is_profiling(const StringName &p_name) {
	return ::EngineDebugger::is_profiling(p_name);
}

bool EngineDebugger::has_profiler(const StringName &p_name) {
	return ::EngineDebugger::has_profiler(p_name);
}

void EngineDebugger::profiler_add_frame_data(const StringName &p_name, const Array &p_data) {
	::EngineDebugger::profiler_add_frame_data(p_name, p_data);
}

void EngineDebugger::profiler_enable(const StringName &p_name, bool p_enabled, const Array &p_opts) {
	if (::EngineDebugger::get_singleton()) {
		::EngineDebugger::get_singleton()->profiler_enable(p_name, p_enabled, p_opts);
	}
}

void EngineDebugger::register_message_capture(const StringName &p_name, const Callable &p_callable) {
	ERR_FAIL_COND_MSG(captures.has(p_name) || has_capture(p_name), vformat("Capture already registered: '%s'.", p_name));
	captures.insert(p_name, p_callable);
	Callable &c = captures[p_name];
	::EngineDebugger::Capture capture(&c, &EngineDebugger::call_capture);
	::EngineDebugger::register_message_capture(p_name, capture);
}

void EngineDebugger::unregister_message_capture(const StringName &p_name) {
	ERR_FAIL_COND_MSG(!captures.has(p_name), vformat("Capture not registered: '%s'.", p_name));
	::EngineDebugger::unregister_message_capture(p_name);
	captures.erase(p_name);
}

bool EngineDebugger::has_capture(const StringName &p_name) {
	return ::EngineDebugger::has_capture(p_name);
}

void EngineDebugger::send_message(const String &p_msg, const Array &p_data) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::is_active(), "Can't send message. No active debugger");
	::EngineDebugger::get_singleton()->send_message(p_msg, p_data);
}

void EngineDebugger::debug(bool p_can_continue, bool p_is_error_breakpoint) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::is_active(), "Can't send debug. No active debugger");
	::EngineDebugger::get_singleton()->debug(p_can_continue, p_is_error_breakpoint);
}

void EngineDebugger::script_debug(ScriptLanguage *p_lang, bool p_can_continue, bool p_is_error_breakpoint) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't send debug. No active debugger");
	::EngineDebugger::get_script_debugger()->debug(p_lang, p_can_continue, p_is_error_breakpoint);
}

Error EngineDebugger::call_capture(void *p_user, const String &p_cmd, const Array &p_data, bool &r_captured) {
	Callable &capture = *(Callable *)p_user;
	if (!capture.is_valid()) {
		return FAILED;
	}
	Variant cmd = p_cmd, data = p_data;
	const Variant *args[2] = { &cmd, &data };
	Variant retval;
	Callable::CallError err;
	capture.callp(args, 2, retval, err);
	ERR_FAIL_COND_V_MSG(err.error != Callable::CallError::CALL_OK, FAILED, vformat("Error calling 'capture' to callable: %s.", Variant::get_callable_error_text(capture, args, 2, err)));
	ERR_FAIL_COND_V_MSG(retval.get_type() != Variant::BOOL, FAILED, vformat("Error calling 'capture' to callable: '%s'. Return type is not bool.", String(capture)));
	r_captured = retval;
	return OK;
}

void EngineDebugger::line_poll() {
	ERR_FAIL_COND_MSG(!::EngineDebugger::is_active(), "Can't poll. No active debugger");
	::EngineDebugger::get_singleton()->line_poll();
}

void EngineDebugger::set_lines_left(int p_lines) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't set lines left. No active debugger");
	::EngineDebugger::get_script_debugger()->set_lines_left(p_lines);
}

int EngineDebugger::get_lines_left() const {
	ERR_FAIL_COND_V_MSG(!::EngineDebugger::get_script_debugger(), 0, "Can't get lines left. No active debugger");
	return ::EngineDebugger::get_script_debugger()->get_lines_left();
}

void EngineDebugger::set_depth(int p_depth) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't set depth. No active debugger");
	::EngineDebugger::get_script_debugger()->set_depth(p_depth);
}

int EngineDebugger::get_depth() const {
	ERR_FAIL_COND_V_MSG(!::EngineDebugger::get_script_debugger(), 0, "Can't get depth. No active debugger");
	return ::EngineDebugger::get_script_debugger()->get_depth();
}

bool EngineDebugger::is_breakpoint(int p_line, const StringName &p_source) const {
	ERR_FAIL_COND_V_MSG(!::EngineDebugger::get_script_debugger(), false, "Can't check breakpoint. No active debugger");
	return ::EngineDebugger::get_script_debugger()->is_breakpoint(p_line, p_source);
}

bool EngineDebugger::is_skipping_breakpoints() const {
	ERR_FAIL_COND_V_MSG(!::EngineDebugger::get_script_debugger(), false, "Can't check skipping breakpoint. No active debugger");
	return ::EngineDebugger::get_script_debugger()->is_skipping_breakpoints();
}

void EngineDebugger::insert_breakpoint(int p_line, const StringName &p_source) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't insert breakpoint. No active debugger");
	::EngineDebugger::get_script_debugger()->insert_breakpoint(p_line, p_source);
}

void EngineDebugger::remove_breakpoint(int p_line, const StringName &p_source) {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't remove breakpoint. No active debugger");
	::EngineDebugger::get_script_debugger()->remove_breakpoint(p_line, p_source);
}

void EngineDebugger::clear_breakpoints() {
	ERR_FAIL_COND_MSG(!::EngineDebugger::get_script_debugger(), "Can't clear breakpoints. No active debugger");
	::EngineDebugger::get_script_debugger()->clear_breakpoints();
}

EngineDebugger::~EngineDebugger() {
	for (const KeyValue<StringName, Callable> &E : captures) {
		::EngineDebugger::unregister_message_capture(E.key);
	}
	captures.clear();
}

void EngineDebugger::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_active"), &EngineDebugger::is_active);

	ClassDB::bind_method(D_METHOD("register_profiler", "name", "profiler"), &EngineDebugger::register_profiler);
	ClassDB::bind_method(D_METHOD("unregister_profiler", "name"), &EngineDebugger::unregister_profiler);

	ClassDB::bind_method(D_METHOD("is_profiling", "name"), &EngineDebugger::is_profiling);
	ClassDB::bind_method(D_METHOD("has_profiler", "name"), &EngineDebugger::has_profiler);

	ClassDB::bind_method(D_METHOD("profiler_add_frame_data", "name", "data"), &EngineDebugger::profiler_add_frame_data);
	ClassDB::bind_method(D_METHOD("profiler_enable", "name", "enable", "arguments"), &EngineDebugger::profiler_enable, DEFVAL(Array()));

	ClassDB::bind_method(D_METHOD("register_message_capture", "name", "callable"), &EngineDebugger::register_message_capture);
	ClassDB::bind_method(D_METHOD("unregister_message_capture", "name"), &EngineDebugger::unregister_message_capture);
	ClassDB::bind_method(D_METHOD("has_capture", "name"), &EngineDebugger::has_capture);

	ClassDB::bind_method(D_METHOD("line_poll"), &EngineDebugger::line_poll);

	ClassDB::bind_method(D_METHOD("send_message", "message", "data"), &EngineDebugger::send_message);
	ClassDB::bind_method(D_METHOD("debug", "can_continue", "is_error_breakpoint"), &EngineDebugger::debug, DEFVAL(true), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("script_debug", "language", "can_continue", "is_error_breakpoint"), &EngineDebugger::script_debug, DEFVAL(true), DEFVAL(false));

	ClassDB::bind_method(D_METHOD("set_lines_left", "lines"), &EngineDebugger::set_lines_left);
	ClassDB::bind_method(D_METHOD("get_lines_left"), &EngineDebugger::get_lines_left);

	ClassDB::bind_method(D_METHOD("set_depth", "depth"), &EngineDebugger::set_depth);
	ClassDB::bind_method(D_METHOD("get_depth"), &EngineDebugger::get_depth);

	ClassDB::bind_method(D_METHOD("is_breakpoint", "line", "source"), &EngineDebugger::is_breakpoint);
	ClassDB::bind_method(D_METHOD("is_skipping_breakpoints"), &EngineDebugger::is_skipping_breakpoints);
	ClassDB::bind_method(D_METHOD("insert_breakpoint", "line", "source"), &EngineDebugger::insert_breakpoint);
	ClassDB::bind_method(D_METHOD("remove_breakpoint", "line", "source"), &EngineDebugger::remove_breakpoint);
	ClassDB::bind_method(D_METHOD("clear_breakpoints"), &EngineDebugger::clear_breakpoints);
}

Variant WeakRef::get_ref() const {
	if (ref.is_null()) {
		return Variant();
	}

	Object *obj = ObjectDB::get_instance(ref);
	if (!obj) {
		return Variant();
	}
	RefCounted *r = cast_to<RefCounted>(obj);
	if (r) {
		return Ref<RefCounted>(r);
	}

	return obj;
}

void WeakRef::set_obj(Object *p_object) {
	ref = p_object ? p_object->get_instance_id() : ObjectID();
}

void WeakRef::set_ref(const Ref<RefCounted> &p_ref) {
	ref = p_ref.is_valid() ? p_ref->get_instance_id() : ObjectID();
}

void WeakRef::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_ref"), &WeakRef::get_ref);
}

} // namespace CoreBind
