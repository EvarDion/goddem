/**************************************************************************/
/*  bonevat_batch.h                                                       */
/**************************************************************************/
/* Project Goddem - engine-managed Bone VAT batch renderer.               */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/goddem/bonevat/bonevat.h"
#include "core/object/object_id.h"
#include "core/string/ustring.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant.h"

class Skeleton3D;

/**
 * Engine-managed VAT batch rendering (M9 first slice).
 *
 * Purpose: Transparently batches compatible VAT-driven skinned MeshInstance3D
 * surfaces into engine-owned RenderingServer MultiMesh instances while keeping
 * the existing scene nodes, Skeleton3D bones, props and legacy fallback intact.
 * Thread safety: Main thread only.
 * Limitations: First slice supports single-surface skinned meshes whose active
 * material is an opaque vertex-colour BaseMaterial3D (no textures/custom
 * shader); other materials keep the existing M8 per-node path.
 */
namespace BoneVatBatch {

/** Creates the shared batch shader and hooks per-frame buffer flushing. */
void initialize();

/** Releases all engine-owned batch resources (main cleanup/tests). */
void shutdown();

/**
 * Registers or updates one VAT-resolved skeleton for engine batch rendering.
 * Returns true when at least one mesh surface is batched.
 */
bool sync_skeleton(Skeleton3D *p_skeleton, RID p_asset_rid, const Ref<BoneVAT::BoneVatAsset> &p_asset, int p_clip_index, double p_time, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose);

/** Removes a skeleton from all batches and restores its MeshInstance3D draws. */
void unregister_skeleton(Skeleton3D *p_skeleton);

/** Returns true when this skeleton currently has batched mesh surfaces. */
bool is_batched(const Skeleton3D *p_skeleton);

/** Diagnostics: number of VAT skeletons, batch groups and batched instances. */
int get_batched_skeleton_count();
int get_batch_group_count();
int get_batch_instance_count();

/** Uploads dirty MultiMesh buffers once per frame before rendering. */
void flush();

} // namespace BoneVatBatch
