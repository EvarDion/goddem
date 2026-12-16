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

// Pure, worker-safe skinned-mesh AABB evaluation.
//
// This mirrors MeshStorage::mesh_get_aabb()'s surface/bone math but takes
// resolved, read-only views instead of calling RID owners or mutating the
// per-mesh cache. Engine callers resolve pointers on the calling thread, build
// a Batch, then run compute_batch(..., parallel). Workers only read the batch
// inputs and write disjoint result slots.
namespace ParallelMeshAABB {

struct SurfaceData {
	// Mirrors the condition `(surface.format & ARSE::ARRAY_FORMAT_BONES) &&
	// surface.bone_aabbs.size()` of mesh_get_aabb().
	bool has_bone_aabbs = false;
	int bone_aabb_count = 0;

	bool compact_active = false;
	int active_bone_count = 0;
	const int *active_bone_indices = nullptr;
	const AABB *active_bone_aabbs_skeleton_space = nullptr;

	const AABB *bone_aabbs = nullptr;
	bool use_precomputed_bone_aabbs = false;
	const AABB *bone_aabbs_skeleton_space = nullptr;
	Transform3D mesh_to_skeleton_xform;
	Transform3D skeleton_to_mesh_xform;
	AABB surface_aabb;
};

struct WorkItem {
	bool shortcut = false;
	AABB shortcut_aabb;

	bool skeleton_use_2d = false;
	int skeleton_size = 0;
	const float *skeleton_data = nullptr;

	uint32_t surface_offset = 0;
	uint32_t surface_count = 0;
};

struct Batch {
	LocalVector<WorkItem> items;
	LocalVector<SurfaceData> surfaces;

	void clear() {
		items.clear();
		surfaces.clear();
	}
};

AABB compute_one(const Batch &p_batch, uint32_t p_item_index);

// Runs each work item from p_batch and writes the AABB to r_results[i] at the
// same index (r_results must hold p_batch.items.size() entries). If p_parallel
// is true and WorkerThreadPool is enabled with >1 worker and enough items, work
// is chunked across worker threads; otherwise the same kernel runs serially.
void compute_batch(const Batch &p_batch, AABB *r_results, bool p_parallel);

} // namespace ParallelMeshAABB
