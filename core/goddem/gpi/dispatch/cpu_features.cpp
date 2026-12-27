/**************************************************************************/
/*  cpu_features.cpp                                                      */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gpi/gpi_internal.h"

#include "core/goddem/gpi/gpi_config.h"

#if defined(GPI_X86)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#include <stdint.h>
#endif
#endif

/**
 * @file cpu_features.cpp
 * Runtime CPU feature detection for GPI backend selection.
 *
 * Purpose: Queries CPUID/XGETBV on x86 (and compile-time features on ARM/WASM)
 * without relying on global mutable state.
 * Thread safety: Safe from any thread; each call creates a local snapshot.
 * Performance: A few CPUID instructions per call; results are not cached here
 * because get_active_backend() caches the resolved backend once.
 * Limitations: Detects only the features GPI uses; no AVX-512, SVE or ARM32
 * NEON detection.
 */

namespace GPI {

#if defined(GPI_X86)
/**
 * Reads XCR0 to determine whether the OS has enabled AVX register state.
 * Purpose: Guards AVX/AVX2/FMA detection so we never execute instructions whose
 * state the OS does not save.
 * Parameters: None.
 * Returns: 64-bit XCR0 value; 0 when the compiler intrinsic is unavailable.
 * Side effects: Executes the XGETBV instruction.
 * Thread safety: Pure processor-state read.
 * Performance: O(1).
 * Limitations: Caller must already have checked OSXSAVE support via CPUID;
 * on unsupported compilers returns 0 so AVX is treated as unavailable.
 */
static uint64_t _read_xcr0() {
#if defined(_MSC_VER)
	return _xgetbv(0);
#elif defined(__GNUC__) || defined(__clang__)
	uint32_t eax;
	uint32_t edx;
	__asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
	return ((uint64_t)edx << 32) | eax;
#else
	return 0;
#endif
}
#endif

/**
 * See gpi.h: detects the CPU SIMD features available on this machine.
 * Purpose: Supplies capability flags for backend availability and AUTO
 * resolution.
 * Parameters: None.
 * Returns: CpuFeatures snapshot with scalar always true.
 * Side effects: Executes CPUID/XGETBV on x86.
 * Thread safety: Safe from any thread; no shared state is modified.
 * Performance: A few CPUID instructions; avoid per-element calls.
 * Limitations: Reports compile-time NEON/WASM support plus x86 runtime
 * detection; AVX is only reported when OSXSAVE and XCR0 enable YMM state.
 */
CpuFeatures get_cpu_features() {
	CpuFeatures features;
	features.scalar = true;

#if defined(GPI_X86)
	uint32_t eax = 0;
	uint32_t ebx = 0;
	uint32_t ecx = 0;
	uint32_t edx = 0;
	uint32_t max_leaf = 0;

#if defined(_MSC_VER)
	int regs[4];
	__cpuid(regs, 0);
	max_leaf = (uint32_t)regs[0];
	__cpuid(regs, 1);
	eax = (uint32_t)regs[0];
	ebx = (uint32_t)regs[1];
	ecx = (uint32_t)regs[2];
	edx = (uint32_t)regs[3];
#else
	max_leaf = __get_cpuid_max(0, nullptr);
	__cpuid(1, eax, ebx, ecx, edx);
#endif
	(void)eax;
	(void)ebx;

	features.sse2 = (edx & (1u << 26)) != 0;
	features.sse41 = (ecx & (1u << 19)) != 0;

	const bool has_avx_state = (ecx & (1u << 27)) && (ecx & (1u << 28)) && ((_read_xcr0() & 0x6) == 0x6);
	features.avx = has_avx_state;
	features.fma = has_avx_state && ((ecx & (1u << 12)) != 0);

	if (has_avx_state && max_leaf >= 7) {
#if defined(_MSC_VER)
		__cpuidex(regs, 7, 0);
		eax = (uint32_t)regs[0];
		ebx = (uint32_t)regs[1];
		ecx = (uint32_t)regs[2];
		edx = (uint32_t)regs[3];
#else
		__cpuid_count(7, 0, eax, ebx, ecx, edx);
#endif
		features.avx2 = (ebx & (1u << 5)) != 0;
	}
	(void)edx;
	(void)ecx;
#elif (defined(__aarch64__) || defined(_M_ARM64)) && (defined(__ARM_NEON) || defined(_M_ARM64))
	features.neon = true;
#endif

#if defined(__wasm_simd128__) || defined(GPI_COMPILED_WASM_SIMD128)
	features.wasm_simd128 = true;
#endif
#if defined(GPI_COMPILED_NEON)
	features.neon = true;
#endif

#if !GPI_ENABLE_SCALAR_FALLBACK
#error "GPI requires the scalar fallback."
#endif

	return features;
}

} // namespace GPI
