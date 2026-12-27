/**************************************************************************/
/*  parallel_mesh_aabb.h                                                  */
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

#include "core/math/aabb.h"
#include "core/math/transform_3d.h"
#include "core/templates/local_vector.h"

/**
 * Pure, worker-safe skinned-mesh AABB evaluation.
 *
 * Purpose: Mirrors MeshStorage::mesh_get_aabb()'s surface/bone math while
 * taking resolved, read-only views instead of calling RID owners or mutating
 * the per-mesh cache. Engine callers resolve pointers on the calling thread,
 * build a Batch, then run compute_batch(..., parallel). Workers only read the
 * batch inputs and write disjoint result slots.
 * Thread safety: A constructed Batch is immutable and may be shared by
 * workers; r_results slots must not alias the batch or each other.
 * Performance: Zero allocations on the compute path; one AABB result per work
 * item, with batches below ParallelExecution::MIN_BATCH_ITEMS staying serial.
 * Limitations: All pointers stored in a Batch must remain valid until every
 * worker has finished; the caller owns that lifetime guarantee.
 */
namespace ParallelMeshAABB {

/**
 * Resolved per-surface inputs for one skinned mesh surface.
 *
 * Mirrors the condition `(surface.format & ARSE::ARRAY_FORMAT_BONES) &&
 * surface.bone_aabbs.size()` of mesh_get_aabb(). Exactly one of the compact
 * active-bone cache and the legacy bone_aabbs array is used per surface.
 * Lifetime: All pointed-to arrays are owned by the caller's Batch build and
 * must outlive compute_batch().
 */
struct SurfaceData {
	bool has_bone_aabbs = false; // True when the surface has per-bone AABB data.
	int bone_aabb_count = 0; // Legacy bone_aabbs entry count.

	bool compact_active = false; // True when the compact active-bone cache is valid.
	int active_bone_count = 0; // Number of entries in the compact cache.
	const int *active_bone_indices = nullptr; // Compact cache: bone index per entry.
	const AABB *active_bone_aabbs_skeleton_space = nullptr; // Compact cache: skeleton-space AABBs.

	const AABB *bone_aabbs = nullptr; // Legacy: per-bone AABBs in mesh space.
	bool use_precomputed_bone_aabbs = false; // Legacy: bone_aabbs are already skeleton-to-mesh transformed.
	const AABB *bone_aabbs_skeleton_space = nullptr; // Legacy: per-bone AABBs in skeleton space (unused here; requires precomputed flag semantics).
	Transform3D mesh_to_skeleton_xform; // Mesh space to skeleton space.
	Transform3D skeleton_to_mesh_xform; // Skeleton space to mesh space when precomputed.
	AABB surface_aabb; // Static fallback AABB when no bone bounds apply.
};

/**
 * One mesh instance's AABB work item.
 *
 * Lifetime: skeleton_data points to the skeleton's transform array (12 floats
 * per bone in 3D, 8 in 2D) and must remain valid for the whole batch.
 */
struct WorkItem {
	bool shortcut = false; // True when shortcut_aabb can be returned directly.
	AABB shortcut_aabb; // Precomputed result used when shortcut is true.

	bool skeleton_use_2d = false; // Skeleton data layout is 2D (8 floats per bone).
	int skeleton_size = 0; // Number of bones available in skeleton_data.
	const float *skeleton_data = nullptr; // Skeleton global transform array.

	uint32_t surface_offset = 0; // First surface index in Batch::surfaces.
	uint32_t surface_count = 0; // Number of surfaces for this work item.
};

/**
 * Caller-built, read-only description of one parallel AABB computation.
 * Build on the calling thread while RIDs are resolved; compute_batch() only
 * reads it.
 */
struct Batch {
	LocalVector<WorkItem> items;
	LocalVector<SurfaceData> surfaces;

	void clear() {
		items.clear();
		surfaces.clear();
	}
};

/**
 * Computes the AABB for one work item.
 * Purpose: Kernel shared by the serial and worker-pool paths so both produce
 * identical results.
 * Parameters: p_batch - resolved batch; p_item_index - index into
 * p_batch.items.
 * Returns: The work item's world/skeleton AABB in mesh space.
 * Side effects: None; reads only batch inputs.
 * Thread safety: Safe from multiple workers; callers must pass a valid index
 * and ensure referenced skeleton/surface arrays stay alive.
 * Performance: Hot path; no allocations, no locks, no RID lookups.
 * Limitations: Requires p_item_index < p_batch.items.size().
 */
AABB compute_one(const Batch &p_batch, uint32_t p_item_index);

/**
 * Computes the AABB for every work item in p_batch.
 * Purpose: Runs each work item and writes r_results[i] at the same index as
 * p_batch.items[i]. When p_parallel is true, WorkerThreadPool is enabled, the
 * dirty-AABB module is enabled, and the batch has at least
 * ParallelExecution::MIN_BATCH_ITEMS items, work is chunked across workers;
 * otherwise the same kernel runs serially.
 * Parameters: p_batch - resolved batch; r_results - output array holding at
 * least p_batch.items.size() entries; p_parallel - request worker-pool use.
 * Side effects: Writes p_batch.items.size() entries to r_results.
 * Thread safety: Caller must not run two overlapping calls that share
 * p_batch or r_results with mutable data.
 * Performance: Chunks factor in pool contention; small batches avoid worker
 * wake-up overhead.
 * Limitations: Does not allocate; the caller owns r_results and all batch
 * data lifetime.
 */
void compute_batch(const Batch &p_batch, AABB *r_results, bool p_parallel);

} // namespace ParallelMeshAABB
