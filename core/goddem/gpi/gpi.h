/**************************************************************************/
/*  gpi.h                                                                 */
/**************************************************************************/
/* Project Goddem - GPI (Goddem Platform Intrinsics).                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "gpi_types.h"

namespace GPI {

// Backend selection. AUTO uses the fastest supported compiled backend.
CpuFeatures get_cpu_features();
Backend get_active_backend();
bool is_backend_available(Backend p_backend);
const char *get_backend_name(Backend p_backend);

// Diagnostics/testing hook. Pass AUTO to restore normal dispatch. Forcing a
// backend is process-global and not synchronized with concurrent calls; use it
// during startup, tests or single-threaded benchmark sweeps only.
bool set_backend_override(Backend p_backend);

// Bulk operations. Every operation uses the selected backend, processes arrays
// in order and leaves elements [0, count) in the output views. Callers own all
// buffers and must keep input/output views non-overlapping.
void transform_positions(
		const PositionBatchView &p_in,
		const TransformBatchView &p_transform,
		const PositionBatchWriter &r_out,
		uint32_t p_count);

void transform_aabbs(
		const AabbBatchView &p_in,
		const TransformBatchView &p_transform,
		const AabbBatchWriter &r_out,
		uint32_t p_count);

// Writes 1 for every AABB not rejected by any plane, 0 otherwise.
void classify_aabbs_frustum(
		const AabbBatchView &p_in,
		const FrustumPlanes &p_frustum,
		uint8_t *r_visible,
		uint32_t p_count);

} // namespace GPI
