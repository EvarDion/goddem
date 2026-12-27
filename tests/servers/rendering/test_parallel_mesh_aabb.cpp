/**************************************************************************/
/*  test_parallel_mesh_aabb.cpp                                           */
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

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_parallel_mesh_aabb)

#include "servers/rendering/parallel_execution.h"
#include "servers/rendering/parallel_mesh_aabb.h"

// Parity tests for ParallelMeshAABB: compact active-bone and legacy bone AABB
// paths, 2D/3D skeleton layouts, precomputed transforms, shortcuts and the
// serial vs worker-pool compute_batch() results.
namespace TestParallelMeshAABB {

static bool _aabb_exact_equal(const AABB &p_a, const AABB &p_b) {
	return p_a.position.x == p_b.position.x && p_a.position.y == p_b.position.y && p_a.position.z == p_b.position.z &&
			p_a.size.x == p_b.size.x && p_a.size.y == p_b.size.y && p_a.size.z == p_b.size.z;
}

struct Fixture {
	LocalVector<float> skeleton_3d;
	LocalVector<float> skeleton_2d;
	LocalVector<int> active_indices;
	LocalVector<AABB> active_aabbs;
	LocalVector<AABB> fallback_aabbs;
	LocalVector<AABB> precomputed_aabbs;
	ParallelMeshAABB::Batch batch;
};

static Transform3D _make_xform(int p_index) {
	const float a = float(p_index % 13) * 0.17f;
	const float b = float(p_index % 7) * 0.11f;
	Basis basis(Vector3(0, 0, 1), a);
	basis = Basis(Vector3(1, 0, 0), b) * basis;
	basis.scale(Vector3(1.0f + float(p_index % 3) * 0.25f, 0.75f + float(p_index % 5) * 0.15f, 1.1f));
	return Transform3D(basis, Vector3(float(p_index % 11) - 5.0f, float(p_index % 17) * 0.05f, float(p_index % 19) - 9.0f));
}

static void _build_fixture(Fixture &fixture, int p_item_count) {
	const int bone_count = 32;
	fixture.skeleton_3d.resize(bone_count * 12);
	fixture.skeleton_2d.resize(bone_count * 8);
	for (int b = 0; b < bone_count; b++) {
		float *d = fixture.skeleton_3d.ptr() + b * 12;
		const Basis basis = Basis(Vector3(0, 0, 1), float(b) * 0.13f) * Basis(Vector3(1, 0, 0), float(b % 5) * 0.09f);
		d[0] = basis.rows[0][0];
		d[1] = basis.rows[0][1];
		d[2] = basis.rows[0][2];
		d[3] = float(b) * 0.5f - 3.0f;
		d[4] = basis.rows[1][0];
		d[5] = basis.rows[1][1];
		d[6] = basis.rows[1][2];
		d[7] = float(b % 4) * 0.25f;
		d[8] = basis.rows[2][0];
		d[9] = basis.rows[2][1];
		d[10] = basis.rows[2][2];
		d[11] = float(b % 3) * 0.4f - 1.0f;

		float *d2 = fixture.skeleton_2d.ptr() + b * 8;
		const float ang = float(b) * 0.21f;
		d2[0] = cosf(ang);
		d2[1] = -sinf(ang);
		d2[2] = 0.0f;
		d2[3] = float(b) * 0.2f;
		d2[4] = sinf(ang);
		d2[5] = cosf(ang);
		d2[6] = 0.0f;
		d2[7] = float(b % 5) * 0.3f;
	}

	const int surfaces_per_item = 2;
	const int active_entries = p_item_count * surfaces_per_item * 3;
	fixture.active_indices.resize(active_entries);
	fixture.active_aabbs.resize(active_entries);
	fixture.fallback_aabbs.resize(active_entries);
	fixture.precomputed_aabbs.resize(active_entries);
	for (uint32_t i = 0; i < fixture.active_aabbs.size(); i++) {
		const float fi = float(i);
		AABB box(Vector3(fi * 0.013f - 2.0f, fi * 0.007f - 1.0f, fi * 0.011f - 1.5f),
				Vector3(0.5f + float(i % 5) * 0.1f, 0.4f + float(i % 3) * 0.2f, 0.6f + float(i % 7) * 0.05f));
		fixture.active_aabbs[i] = box;
		fixture.fallback_aabbs[i] = box;
		fixture.precomputed_aabbs[i] = box;
	}
	for (uint32_t i = 0; i < fixture.active_indices.size(); i++) {
		// Deterministic non-monotonic bone indices.
		fixture.active_indices[i] = int((i * 7 + 3) % 31);
	}

	fixture.batch.clear();
	fixture.batch.items.resize(p_item_count);
	fixture.batch.surfaces.resize(p_item_count * surfaces_per_item);

	for (int i = 0; i < p_item_count; i++) {
		ParallelMeshAABB::WorkItem item;
		const int mode = i % 6;
		if (mode == 0) {
			item.shortcut = true;
			item.shortcut_aabb = AABB(Vector3(float(i), -1.0f, 2.0f), Vector3(1.0f, 2.0f, 3.0f));
			item.surface_count = 0;
			fixture.batch.items[i] = item;
			continue;
		}
		if (mode == 1) {
			item.shortcut = true;
			item.shortcut_aabb = AABB(Vector3(-float(i), 0.5f, 1.0f), Vector3(0.25f, 0.5f, 1.5f));
			item.surface_count = 0;
			fixture.batch.items[i] = item;
			continue;
		}

		item.shortcut = false;
		item.surface_offset = uint32_t(i * surfaces_per_item);
		item.surface_count = surfaces_per_item;
		const bool use_2d = (mode == 3);
		item.skeleton_size = bone_count;
		item.skeleton_use_2d = use_2d;
		item.skeleton_data = (use_2d ? fixture.skeleton_2d.ptr() : fixture.skeleton_3d.ptr());

		for (int s = 0; s < surfaces_per_item; s++) {
			ParallelMeshAABB::SurfaceData &surface = fixture.batch.surfaces[i * surfaces_per_item + s];
			surface = ParallelMeshAABB::SurfaceData();
			surface.surface_aabb = AABB(Vector3(-1.0f - float(s), -0.5f, -0.75f), Vector3(2.0f, 1.0f, 1.5f));
			surface.mesh_to_skeleton_xform = _make_xform(i + s * 3);
			surface.skeleton_to_mesh_xform = _make_xform(i * 2 + s + 5);

			const bool skinned_surface = !(i % 4 == 0 && s == 1);
			if (!skinned_surface) {
				surface.has_bone_aabbs = false;
				continue;
			}

			if (mode == 2 || mode == 3) {
				surface.has_bone_aabbs = true;
				surface.compact_active = true;
				surface.bone_aabb_count = 3;
				surface.active_bone_count = 3;
				surface.active_bone_indices = fixture.active_indices.ptr() + (i * surfaces_per_item + s) * 3;
				surface.active_bone_aabbs_skeleton_space = fixture.active_aabbs.ptr() + (i * surfaces_per_item + s) * 3;
				surface.use_precomputed_bone_aabbs = true;
			} else if (mode == 4) {
				// Legacy fallback path (no compact active list), non-precomputed then precomputed.
				surface.has_bone_aabbs = true;
				surface.compact_active = false;
				surface.bone_aabb_count = 4;
				surface.bone_aabbs = fixture.fallback_aabbs.ptr() + i * 4;
				surface.use_precomputed_bone_aabbs = (s == 1);
				surface.bone_aabbs_skeleton_space = fixture.precomputed_aabbs.ptr() + i * 4;
			} else {
				// mode == 5: 3D compact path with an empty/sentinel-heavy fallback surface mix.
				surface.has_bone_aabbs = true;
				surface.compact_active = (s == 0);
				if (surface.compact_active) {
					surface.bone_aabb_count = 3;
					surface.active_bone_count = 3;
					surface.active_bone_indices = fixture.active_indices.ptr() + (i * surfaces_per_item + s) * 3;
					surface.active_bone_aabbs_skeleton_space = fixture.active_aabbs.ptr() + (i * surfaces_per_item + s) * 3;
					surface.use_precomputed_bone_aabbs = true;
				} else {
					surface.bone_aabb_count = 4;
					surface.bone_aabbs = fixture.fallback_aabbs.ptr() + i * 4;
					surface.use_precomputed_bone_aabbs = true;
					surface.bone_aabbs_skeleton_space = fixture.precomputed_aabbs.ptr() + i * 4;
				}
			}
		}
		fixture.batch.items[i] = item;
	}
}

TEST_CASE("[ParallelMeshAABB] Serial and parallel batch outputs match exactly") {
	// Native test builds run with the threaded pool; make sure the parallel path is exercised.
	REQUIRE(ParallelExecution::is_enabled());

	Fixture fixture;
	const int item_count = 1024;
	_build_fixture(fixture, item_count);

	// Serial reference pass.
	LocalVector<AABB> serial_results;
	serial_results.resize(item_count);
	ParallelMeshAABB::compute_batch(fixture.batch, serial_results.ptr(), false);

	// Parallel pass (crosses chunk boundaries and uses WorkerThreadPool group task).
	LocalVector<AABB> parallel_results;
	parallel_results.resize(item_count);
	ParallelMeshAABB::compute_batch(fixture.batch, parallel_results.ptr(), true);

	int mismatches = 0;
	for (int i = 0; i < item_count; i++) {
		if (!_aabb_exact_equal(serial_results[i], parallel_results[i])) {
			mismatches++;
			INFO("Mismatch at item ", i);
			CHECK_MESSAGE(_aabb_exact_equal(serial_results[i], parallel_results[i]), "Serial and parallel MeshAABB results differ.");
		}
	}
	CHECK(mismatches == 0);
}

TEST_CASE("[ParallelMeshAABB] Small batches and empty batches are stable") {
	Fixture fixture;
	_build_fixture(fixture, 8);
	LocalVector<AABB> serial_results;
	serial_results.resize(8);
	ParallelMeshAABB::compute_batch(fixture.batch, serial_results.ptr(), false);
	LocalVector<AABB> parallel_results;
	parallel_results.resize(8);
	ParallelMeshAABB::compute_batch(fixture.batch, parallel_results.ptr(), true);
	for (int i = 0; i < 8; i++) {
		CHECK(_aabb_exact_equal(serial_results[i], parallel_results[i]));
	}

	ParallelMeshAABB::Batch empty;
	AABB untouched = AABB(Vector3(1, 2, 3), Vector3(4, 5, 6));
	ParallelMeshAABB::compute_batch(empty, &untouched, true);
	CHECK(_aabb_exact_equal(untouched, AABB(Vector3(1, 2, 3), Vector3(4, 5, 6))));
}

TEST_CASE("[ParallelMeshAABB] Single-pass repeated runs are deterministic") {
	Fixture fixture;
	_build_fixture(fixture, 300);
	LocalVector<AABB> first;
	first.resize(300);
	ParallelMeshAABB::compute_batch(fixture.batch, first.ptr(), true);
	LocalVector<AABB> second;
	second.resize(300);
	ParallelMeshAABB::compute_batch(fixture.batch, second.ptr(), true);
	for (int i = 0; i < 300; i++) {
		CHECK(_aabb_exact_equal(first[i], second[i]));
	}
}

} // namespace TestParallelMeshAABB
