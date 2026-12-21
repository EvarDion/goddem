/**************************************************************************/
/*  parallel_mesh_aabb.cpp                                                */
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

#include "parallel_mesh_aabb.h"

#include "core/profiling/profiling.h"
#include "core/templates/local_vector.h"
#include "parallel_execution.h"

namespace ParallelMeshAABB {

static _FORCE_INLINE_ void _merge_inline(AABB &r_aabb, const AABB &p_aabb) {
	const Vector3 beg_1 = r_aabb.position;
	const Vector3 beg_2 = p_aabb.position;
	const Vector3 end_1 = r_aabb.size + beg_1;
	const Vector3 end_2 = p_aabb.size + beg_2;

	const Vector3 minv(
			(beg_1.x < beg_2.x) ? beg_1.x : beg_2.x,
			(beg_1.y < beg_2.y) ? beg_1.y : beg_2.y,
			(beg_1.z < beg_2.z) ? beg_1.z : beg_2.z);
	const Vector3 maxv(
			(end_1.x > end_2.x) ? end_1.x : end_2.x,
			(end_1.y > end_2.y) ? end_1.y : end_2.y,
			(end_1.z > end_2.z) ? end_1.z : end_2.z);

	r_aabb.position = minv;
	r_aabb.size = maxv - minv;
}

AABB compute_one(const Batch &p_batch, uint32_t p_item_index) {
	const WorkItem &item = p_batch.items[p_item_index];
	if (item.shortcut) {
		return item.shortcut_aabb;
	}

	const int sbs = item.skeleton_size;
	const float *baseptr = item.skeleton_data;
	const bool use_2d = item.skeleton_use_2d;
	const SurfaceData *surfaces = p_batch.surfaces.ptr() + item.surface_offset;
	const uint32_t surface_count = item.surface_count;

	AABB aabb;

	for (uint32_t i = 0; i < surface_count; i++) {
		AABB laabb;
		const SurfaceData &surface = surfaces[i];
		if (surface.has_bone_aabbs) {
			int bs = surface.bone_aabb_count;
			if (bs > sbs) {
				// Matches ERR_CONTINUE(bs > sbs) in MeshStorage::mesh_get_aabb().
				continue;
			}

			bool found_bone_aabb = false;
			if (surface.compact_active) {
				const int count = surface.active_bone_count;
				const int *bone_indices = surface.active_bone_indices;
				const AABB *bone_aabbs = surface.active_bone_aabbs_skeleton_space;
				if (use_2d) {
					for (int k = 0; k < count; k++) {
						const int j = bone_indices[k];
						const float *dataptr = baseptr + j * 8;
						const float b00 = dataptr[0], b01 = dataptr[1], tx = dataptr[3];
						const float b10 = dataptr[4], b11 = dataptr[5], ty = dataptr[7];
						const AABB &baabb = bone_aabbs[k];
						const float min_x = baabb.position.x, min_y = baabb.position.y, min_z = baabb.position.z;
						const float max_x = min_x + baabb.size.x, max_y = min_y + baabb.size.y, max_z = min_z + baabb.size.z;
						float tmin0 = tx, tmax0 = tx, tmin1 = ty, tmax1 = ty, tmin2 = 0.0f, tmax2 = 0.0f;
						{
							const float e = b00 * min_x, f = b00 * max_x;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = b01 * min_y, f = b01 * max_y;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = 0.0f * min_z, f = 0.0f * max_z;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = b10 * min_x, f = b10 * max_x;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = b11 * min_y, f = b11 * max_y;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = 0.0f * min_z, f = 0.0f * max_z;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						AABB xbaabb;
						xbaabb.position = Vector3(tmin0, tmin1, tmin2);
						xbaabb.size = Vector3(tmax0 - tmin0, tmax1 - tmin1, tmax2 - tmin2);
						if (found_bone_aabb) {
							_merge_inline(laabb, xbaabb);
						} else {
							laabb = xbaabb;
							found_bone_aabb = true;
						}
					}
				} else {
					for (int k = 0; k < count; k++) {
						const int j = bone_indices[k];
						const float *dataptr = baseptr + j * 12;
						const float r00 = dataptr[0], r01 = dataptr[1], r02 = dataptr[2], tx = dataptr[3];
						const float r10 = dataptr[4], r11 = dataptr[5], r12 = dataptr[6], ty = dataptr[7];
						const float r20 = dataptr[8], r21 = dataptr[9], r22 = dataptr[10], tz = dataptr[11];
						const AABB &baabb = bone_aabbs[k];
						const float min_x = baabb.position.x, min_y = baabb.position.y, min_z = baabb.position.z;
						const float max_x = min_x + baabb.size.x, max_y = min_y + baabb.size.y, max_z = min_z + baabb.size.z;
						float tmin0 = tx, tmax0 = tx, tmin1 = ty, tmax1 = ty, tmin2 = tz, tmax2 = tz;
						{
							const float e = r00 * min_x, f = r00 * max_x;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r01 * min_y, f = r01 * max_y;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r02 * min_z, f = r02 * max_z;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r10 * min_x, f = r10 * max_x;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r11 * min_y, f = r11 * max_y;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r12 * min_z, f = r12 * max_z;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r20 * min_x, f = r20 * max_x;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						{
							const float e = r21 * min_y, f = r21 * max_y;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						{
							const float e = r22 * min_z, f = r22 * max_z;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						AABB xbaabb;
						xbaabb.position = Vector3(tmin0, tmin1, tmin2);
						xbaabb.size = Vector3(tmax0 - tmin0, tmax1 - tmin1, tmax2 - tmin2);
						if (found_bone_aabb) {
							_merge_inline(laabb, xbaabb);
						} else {
							laabb = xbaabb;
							found_bone_aabb = true;
						}
					}
				}
			} else {
				// Fallback for surfaces created before the compact active-bone cache existed.
				const AABB *skbones = surface.bone_aabbs;
				if (use_2d) {
					for (int j = 0; j < bs; j++) {
						if (skbones[j].size == Vector3(-1, -1, -1)) {
							continue;
						}
						const float *dataptr = baseptr + j * 8;
						Transform3D mtx;
						mtx.basis.rows[0][0] = dataptr[0];
						mtx.basis.rows[0][1] = dataptr[1];
						mtx.origin.x = dataptr[3];
						mtx.basis.rows[1][0] = dataptr[4];
						mtx.basis.rows[1][1] = dataptr[5];
						mtx.origin.y = dataptr[7];
						AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
						baabb = mtx.xform(baabb);
						if (!found_bone_aabb) {
							laabb = baabb;
							found_bone_aabb = true;
						} else {
							laabb.merge_with(baabb);
						}
					}
				} else {
					for (int j = 0; j < bs; j++) {
						if (skbones[j].size == Vector3(-1, -1, -1)) {
							continue;
						}
						const float *dataptr = baseptr + j * 12;
						Transform3D mtx;
						mtx.basis.rows[0][0] = dataptr[0];
						mtx.basis.rows[0][1] = dataptr[1];
						mtx.basis.rows[0][2] = dataptr[2];
						mtx.origin.x = dataptr[3];
						mtx.basis.rows[1][0] = dataptr[4];
						mtx.basis.rows[1][1] = dataptr[5];
						mtx.basis.rows[1][2] = dataptr[6];
						mtx.origin.y = dataptr[7];
						mtx.basis.rows[2][0] = dataptr[8];
						mtx.basis.rows[2][1] = dataptr[9];
						mtx.basis.rows[2][2] = dataptr[10];
						mtx.origin.z = dataptr[11];
						AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
						baabb = mtx.xform(baabb);
						if (!found_bone_aabb) {
							laabb = baabb;
							found_bone_aabb = true;
						} else {
							laabb.merge_with(baabb);
						}
					}
				}
			}

			if (found_bone_aabb) {
				// Transform skeleton bounds back to mesh's space if any animated AABB applied.
				laabb = (surface.use_precomputed_bone_aabbs ? surface.skeleton_to_mesh_xform : surface.mesh_to_skeleton_xform.affine_inverse()).xform(laabb);
			}

			if (laabb.size == Vector3()) {
				laabb = surface.surface_aabb;
			}
		} else {
			laabb = surface.surface_aabb;
		}

		if (i == 0) {
			aabb = laabb;
		} else {
			_merge_inline(aabb, laabb);
		}
	}

	return aabb;
}

struct ChunkTaskData {
	const Batch *batch = nullptr;
	AABB *results = nullptr;
	uint32_t chunk_count = 0;
};

static void _compute_chunk(void *p_userdata, uint32_t p_chunk_index) {
	GodotProfileZone("ParallelMeshAABB::_compute_chunk");
	ChunkTaskData *data = static_cast<ChunkTaskData *>(p_userdata);
	const Batch &batch = *data->batch;
	const uint32_t count = batch.items.size();
	const uint32_t begin = uint32_t((uint64_t)p_chunk_index * count / data->chunk_count);
	const uint32_t end = uint32_t((uint64_t)(p_chunk_index + 1) * count / data->chunk_count);
	for (uint32_t i = begin; i < end; i++) {
		data->results[i] = compute_one(batch, i);
	}
}

void compute_batch(const Batch &p_batch, AABB *r_results, bool p_parallel) {
	GodotProfileZone("ParallelMeshAABB::compute_batch");
	const uint32_t count = p_batch.items.size();
	if (count == 0) {
		return;
	}

#ifdef THREADS_ENABLED
	if (p_parallel && ParallelExecution::is_enabled(ParallelExecution::MODULE_DIRTY_AABB) && count >= ParallelExecution::MIN_BATCH_ITEMS) {
		WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
		const uint32_t workers = uint32_t(pool->get_thread_count());
		const uint32_t chunk_count = MIN(count, MAX(workers * 2u, 1u));
		const uint32_t task_count = MIN(chunk_count, MAX(workers, 1u));
		ChunkTaskData data;
		data.batch = &p_batch;
		data.results = r_results;
		data.chunk_count = chunk_count;
		WorkerThreadPool::GroupID id = pool->add_native_group_task(&_compute_chunk, &data, int(chunk_count), int(task_count), true, "ParallelMeshAABB");
		pool->wait_for_group_task_completion(id);
		return;
	}
#else
	(void)p_parallel;
#endif

	for (uint32_t i = 0; i < count; i++) {
		r_results[i] = compute_one(p_batch, i);
	}
}

} // namespace ParallelMeshAABB
