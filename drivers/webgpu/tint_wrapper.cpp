/**************************************************************************/
/*  tint_wrapper.cpp                                                      */
/**************************************************************************/
/*                       This file is part of:                            */
/*                           GODOT ENGINE                                 */
/*                      https://godotengine.org                           */
/**************************************************************************/
/* Compiled with C++20 in the Tint build environment.  Wraps Tint's       */
/* SPIR-V reader + WGSL writer behind a simple C-compatible interface     */
/* so that the main Godot driver code (C++17) never includes Tint headers.*/
/*                                                                        */
/* Keeping all Tint includes and C++20 constructs in this translation     */
/* unit prevents namespace collisions (e.g. Godot's Span vs std::span)    */
/* and C++20 feature requirements from leaking into the main build.       */
/**************************************************************************/

#include "tint_wrapper.h"

#include "src/tint/api/tint.h"
#include "src/tint/lang/wgsl/writer/common/options.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

/**
 * @brief Duplicates a std::string into a malloc-allocated C string.
 *
 * @param p_string String to copy, including its terminating null byte.
 *
 * @return A `malloc`-allocated null-terminated copy, or `nullptr` if the
 *         allocation fails.
 *
 * @par Side effects
 * Allocates heap memory owned by the caller (must be released with `free()`).
 *
 * @par Thread safety
 * Thread-safe: `std::malloc` and `std::memcpy` operate only on the new buffer
 * and the read-only input string.
 *
 * @par Performance
 * One allocation and one memcpy proportional to the string length.
 *
 * @par Limitations
 * Intended only for the small/medium C-string hand-off performed by this
 * wrapper; allocation failure is reported as `nullptr` without diagnostics.
 */
char *duplicateString(const std::string &p_string) {
	char *copy = static_cast<char *>(std::malloc(p_string.size() + 1));
	if (copy == nullptr) {
		return nullptr;
	}
	std::memcpy(copy, p_string.c_str(), p_string.size() + 1);
	return copy;
}

} // namespace

/**
 * @brief Initializes the Google Tint shader translation library.
 *
 * Calls `tint::Initialize()` once so that Tint's SPIR-V reader and WGSL
 * writer are ready for use. This must run before any call to
 * tint_wrapper_spirv_to_wgsl().
 *
 * @par Side effects
 * Initializes process-global Tint state and may allocate internal Tint
 * registries. No other Godot or wrapper state is modified.
 *
 * @par Thread safety
 * Must be called from a single thread before any other thread enters Tint.
 * Call it once during renderer/driver startup (for example from
 * RenderingDeviceDriverWebGPU::initialize()) and do not call it concurrently
 * with tint_wrapper_spirv_to_wgsl().
 *
 * @par Performance
 * One-time startup cost; negligible compared with shader translation. The
 * wrapper itself performs no extra work in this function.
 *
 * @par Limitations
 * Tint initialization is process-global and is not reference-counted or
 * reversible; there is no matching shutdown call. Calling it more than once
 * is not supported as a synchronization mechanism.
 */
void tint_wrapper_initialize() {
	tint::Initialize();
}

/**
 * @brief Converts a SPIR-V binary to WGSL text using Google Tint.
 *
 * Translates `p_spirv_words` (a SPIR-V module as 32-bit words) into WGSL
 * source using Tint's SPIR-V reader and WGSL writer. All WGSL extensions and
 * language features are enabled, and non-uniform derivative usage is allowed
 * (emitting `diagnostic(off, derivative_uniformity)` as needed) so Godot's
 * GLSL-derived shaders translate without derivative-uniformity errors.
 *
 * @param p_spirv_words Pointer to the first 32-bit word of the SPIR-V module.
 *                      Must be non-null and point to at least `p_word_count`
 *                      readable words when `p_word_count` is non-zero.
 * @param p_word_count Number of 32-bit words in the SPIR-V module.
 * @param r_error Optional pointer to receive a malloc'd error string on
 *                failure. May be `nullptr` if the caller does not need an
 *                error message. On success it is left untouched.
 *
 * @return On success, a `malloc`-allocated, null-terminated UTF-8 WGSL string
 *         that the caller must release with `free()`. On failure, returns
 *         `nullptr` and, if `r_error` is non-null, stores either a
 *         `malloc`-allocated null-terminated error message (caller must `free`)
 *         or `nullptr` if allocating that message failed.
 *
 * @par Side effects
 * Reads the caller's SPIR-V words without modifying them. Allocates memory
 * with `malloc` for the WGSL output or the error message. Relies on
 * tint_wrapper_initialize() having completed earlier. On failure, Tint may
 * include a full SPIR-V disassembly in the error reason, which can be large.
 *
 * @par Thread safety
 * Requires tint_wrapper_initialize() to have run before the first call. The
 * wrapper keeps no mutable global state, so concurrent calls are safe as long
 * as each call uses its own input, output and error pointers and Tint's
 * initialized libraries may be used concurrently (as in Godot's shader
 * compilation paths). Callers that share an `r_error` pointer must serialize
 * externally.
 *
 * @par Performance
 * Copies the input words into a temporary `std::vector<uint32_t>`, runs
 * Tint's full translation pipeline, and copies the resulting WGSL string into
 * a `malloc` buffer, all O(input + output size). Translation dominates the
 * cost; callers that translate the same SPIR-V repeatedly should cache the
 * result (the WebGPU driver does this).
 *
 * @par Limitations
 * Supports only SPIR-V input and WGSL output, with all WGSL features enabled
 * and derivative uniformity diagnostics disabled. It does not validate the
 * input pointer against `nullptr`, does not preprocess SPIR-V (callers must
 * run the required SPIR-V passes first), and returns raw C strings rather than
 * Godot `String` objects. Output lifetime is owned by the caller and must be
 * freed with `free()` (not `memdelete` or `delete`); allocation failure is
 * reported as `nullptr` with no error message.
 */
char *tint_wrapper_spirv_to_wgsl(const uint32_t *p_spirv_words, size_t p_word_count, char **r_error) {
	std::vector<uint32_t> words(p_spirv_words, p_spirv_words + p_word_count);

	// Allow all WGSL extensions and language features so Tint can emit
	// constructs like readonly storage textures without validation errors.
	tint::wgsl::writer::Options wgsl_options;
	wgsl_options.allowed_features = tint::wgsl::AllowedFeatures::Everything();
	// Godot's GLSL shaders use textureSample/dpdx in non-uniform control flow
	// (valid in Vulkan, but WGSL requires uniform control flow for derivatives).
	// This inserts `diagnostic(off, derivative_uniformity)` in the output.
	wgsl_options.allow_non_uniform_derivatives = true;

	auto result = tint::SpirvToWgsl(words, wgsl_options);
	if (result != tint::Success) {
		if (r_error == nullptr) {
			return nullptr;
		}
		*r_error = duplicateString(result.Failure().reason);
		return nullptr;
	}

	return duplicateString(result.Get());
}
