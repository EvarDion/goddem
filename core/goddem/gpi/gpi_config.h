/**************************************************************************/
/*  gpi_config.h                                                          */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

/**
 * @file gpi_config.h
 * Compile-time architecture and backend selection macros for GPI.
 *
 * Purpose: Translates build-system options (SConstruct gpi_enable_* flags)
 * into the macros consumed by GPI sources.
 * Thread safety: Preprocessor-only; no runtime state.
 * Performance: N/A.
 * Limitations: Changing a backend option requires a rebuild.
 */

#pragma once

// Architecture is a compile-time property. Platform tuning is separate.
#if defined(__x86_64__) || defined(_M_X64) || defined(__amd64__)
#define GPI_ARCH_X86_64 1
#elif defined(__i386__) || defined(_M_IX86)
#define GPI_ARCH_X86_32 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define GPI_ARCH_ARM64 1
#elif defined(__arm__) || defined(_M_ARM)
#define GPI_ARCH_ARM32 1
#elif defined(__EMSCRIPTEN__) || defined(__wasm__)
#define GPI_ARCH_WASM 1
#endif

// Scalar is mandatory: unsupported CPUs and debugging both rely on it.
#ifndef GPI_ENABLE_SCALAR_FALLBACK
#define GPI_ENABLE_SCALAR_FALLBACK 1
#endif

// Backend selection flags are set by the build system.
#ifndef GPI_ENABLE_SIMD
#define GPI_ENABLE_SIMD 0
#endif
#ifndef GPI_ENABLE_RUNTIME_DISPATCH
#define GPI_ENABLE_RUNTIME_DISPATCH 0
#endif
#ifndef GPI_ENABLE_X86_SSE2
#define GPI_ENABLE_X86_SSE2 0
#endif
#ifndef GPI_ENABLE_X86_AVX2
#define GPI_ENABLE_X86_AVX2 0
#endif
#ifndef GPI_ENABLE_FMA
#define GPI_ENABLE_FMA 0
#endif
#ifndef GPI_ENABLE_ARM_NEON
#define GPI_ENABLE_ARM_NEON 0
#endif
#ifndef GPI_ENABLE_WASM_SIMD128
#define GPI_ENABLE_WASM_SIMD128 0
#endif

#if defined(GPI_ARCH_X86_64) || defined(GPI_ARCH_X86_32)
#define GPI_X86 1
#endif

// The initial AVX2 kernels deliberately do not fuse multiply/add, so their
// results stay bit-identical to the scalar reference.
#if defined(GPI_ENABLE_X86_AVX2) && GPI_ENABLE_X86_AVX2
#define GPI_COMPILED_AVX2 1
#endif

#if defined(GPI_ENABLE_X86_SSE2) && GPI_ENABLE_X86_SSE2
#define GPI_COMPILED_SSE2 1
#endif

#if defined(GPI_ENABLE_ARM_NEON) && GPI_ENABLE_ARM_NEON
#define GPI_COMPILED_NEON 1
#endif

#if defined(GPI_ENABLE_WASM_SIMD128) && GPI_ENABLE_WASM_SIMD128
#define GPI_COMPILED_WASM_SIMD128 1
#endif
