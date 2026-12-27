/**************************************************************************/
/*  tint_wrapper.h                                                        */
/**************************************************************************/
/*                       This file is part of:                            */
/*                           GODOT ENGINE                                 */
/*                      https://godotengine.org                           */
/**************************************************************************/
/* Thin wrapper around Google Tint (C++20) so that Godot driver code      */
/* (compiled as C++17) never includes Tint headers directly.  This avoids */
/* namespace collisions (e.g. Godot's Span vs std::span) and C++20        */
/* feature requirements leaking into the main build.                      */
/*                                                                        */
/* All public entry points use a plain C-compatible interface with no     */
/* Tint types in their signatures, so callers only need this header and   */
/* remain valid in a C++17 translation unit.                              */
/**************************************************************************/

#ifndef TINT_WRAPPER_H
#define TINT_WRAPPER_H

#include <cstddef>
#include <cstdint>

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
void tint_wrapper_initialize();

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
char *tint_wrapper_spirv_to_wgsl(const uint32_t *p_spirv_words, size_t p_word_count, char **r_error);

#endif // TINT_WRAPPER_H
