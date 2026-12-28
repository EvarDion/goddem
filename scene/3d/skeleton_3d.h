/**************************************************************************/
/*  skeleton_3d.h                                                         */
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

#include "core/goddem/gdr/gdr.h"
#include "core/goddem/bonevat/bonevat.h"
#include "core/goddem/bonevat/bonevat_sat.h"
#include "core/goddem/gdr/animation_scheduler.h"
#include "core/templates/a_hash_map.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/skin.h"
#include "scene/resources/image_texture.h"

typedef int BoneId;

class Skeleton3D;
class BoneAttachment3D;
class RenderingServer;
class MeshInstance3D;
class AnimationPlayer;

class SkinReference : public RefCounted {
	GDCLASS(SkinReference, RefCounted)
	friend class Skeleton3D;

	Skeleton3D *skeleton_node = nullptr;
	RID skeleton;
	Ref<Skin> skin;
	uint32_t bind_count = 0;
	uint64_t skeleton_version = 0;
	Vector<uint32_t> skin_bone_indices;
	uint32_t *skin_bone_indices_ptrs = nullptr;
	bool skin_identity_bind = false;

protected:
	static void _bind_methods();

public:
	// Public for use as signal callback.
	void _skin_changed();

	RID get_skeleton() const;
	Ref<Skin> get_skin() const;
	~SkinReference();
};

class Skeleton3D : public Node3D {
	GDCLASS(Skeleton3D, Node3D);

	friend class SkeletonModifier3D;
	friend class PhysicalBoneSimulator3D;
	friend class BoneAttachment3D;

	const Vector3 DEFAULT_SKIN_SCALE = Vector3(1, 1, 1);

#ifdef TOOLS_ENABLED
	bool saving = false;
#endif // TOOLS_ENABLED

#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
	bool animate_physical_bones = true;
	Node *simulator = nullptr;
	void setup_simulator();
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED

public:
	enum ModifierCallbackModeProcess {
		MODIFIER_CALLBACK_MODE_PROCESS_PHYSICS,
		MODIFIER_CALLBACK_MODE_PROCESS_IDLE,
		MODIFIER_CALLBACK_MODE_PROCESS_MANUAL,
	};

private:
	friend class SkinReference;

	enum UpdateFlag {
		UPDATE_FLAG_NONE = 1,
		UPDATE_FLAG_MODIFIER = 2,
		UPDATE_FLAG_POSE = 4,
	};

	/**
	 * Schedules the deferred skeleton update pass.
	 *
	 * Purpose: Queues NOTIFICATION_UPDATE_SKELETON through the group call queue
	 * and the pending FK batch so update_skeleton runs later in this group pass.
	 * Parameters: p_update_flag - flags to OR into update_flags; p_gdr_direct -
	 * when true, the callback is an idle GPU-animation queue whose skeletal
	 * attachments are fully GPU-owned (or absent) with no skeleton_updated
	 * signal, so flush_pending_pose_updates() completes the GPU-active fast path
	 * directly and skips the per-skeleton deferred MessageQueue notification.
	 * Returns: Nothing.
	 * Side effects: Sets update_flags, may queue a deferred notification and
	 * appends this skeleton to the pending FK batch.
	 * Thread safety: Main thread only.
	 * Performance: Skips one deferred call queue insertion for direct GPU
	 * idle updates; identical bookkeeping otherwise.
	 * Limitations: p_gdr_direct requires the conditions checked by the caller;
	 * when the deferred fast path cannot run it falls back to queueing the
	 * notification so the skeleton update is never lost.
	 */
	void _update_deferred(UpdateFlag p_update_flag = UPDATE_FLAG_POSE, bool p_gdr_direct = false);
	int _bonevat_resolve_clip_index(const StringName &p_clip_name) const;
	uint8_t update_flags = UPDATE_FLAG_NONE;
	bool updating = false; // Is updating now?
	// True when a batched pre-pass already computed this skeleton's global
	// poses; update_skeleton() then only finalizes signals and writes skins.
	mutable bool pose_precomputed = false;
	bool pending_fk_batch = false;
	RID gdr_anim_instance; ///< Renderer GPU animation instance RID (invalid when CPU-owned).
	bool gdr_anim_setup_is_vat = false; ///< True when gdr_anim_instance is configured for VAT.
	BoneVAT::ResolverMode bonevat_resolver_mode = BoneVAT::RESOLVER_INHERIT; ///< Per-entity VAT override.
	String bonevat_asset_path; ///< Bound external baked animation metadata path.
	Ref<BoneVAT::BoneVatAsset> bonevat_asset; ///< Loaded immutable baked animation asset.
	RID bonevat_asset_rid; ///< Renderer-side VAT asset RID.
	int bonevat_anim_clip_index = -1; ///< Cached VAT clip index used by gdr_anim_instance.
	mutable StringName bonevat_cached_clip_name; ///< Last VAT clip name resolved for this skeleton.
	mutable int bonevat_cached_clip_index = -1; ///< Clip index matching bonevat_cached_clip_name (-1 missing).
	float bonevat_batch_phase = 0.0f; ///< Current normalized animation phase for engine batching.
	float bonevat_batch_phase_offset = 0.0f; ///< Shader-side phase offset at the shared batch timeline.
	float bonevat_batch_phase_rate = 0.0f; ///< Shader-side normalized phase rate (speed / duration).
	int bonevat_batch_clip_index = 0; ///< Current clip row index for engine batching.
	bool bonevat_batch_registered = false; ///< True while BoneVatBatch owns cached batch entries.
	bool bonevat_batch_active = false; ///< True while those batch entries are active for drawing.
	uint64_t bonevat_queue_count = 0; ///< Successful VAT GPU queue count (diagnostics).
	String bonevat_last_status = "not_queried"; ///< Last VAT queue decision reason.
	Vector<int> bonevat_gpu_parents; ///< Cached VAT setup parent table for batch palette build.
	Vector<float> bonevat_gpu_rest_pose; ///< Cached VAT setup rest pose (10 floats/bone).
	Vector<float> bonevat_gpu_bind_pose; ///< Cached VAT setup bind pose (12 floats/bone).
	String bonevat_sat_asset_path; ///< Bound external SAT single96 SDF metadata path.
	Ref<BoneVAT::SatSdfAsset> bonevat_sat_asset; ///< Loaded SAT single96 atlas asset.
	Ref<ImageTexture> bonevat_sat_texture; ///< Shared decoded SAT atlas texture.
	String bonevat_sat_status = "unbound"; ///< SAT asset binding status/diagnostic.
	String bonevat_temporal_sat_asset_path; ///< Bound bvat_temporal_sdf_v1 metadata path.
	Ref<BoneVAT::TemporalSdfAsset> bonevat_temporal_sat_asset; ///< Loaded temporal SDF atlas asset.
	Ref<ImageTexture> bonevat_temporal_sat_texture; ///< Shared decoded temporal atlas texture.
	String bonevat_temporal_sat_status = "unbound"; ///< Temporal asset binding status/diagnostic.
	BoneVAT::TimelineState bonevat_timeline; ///< Shared VAT/SAT timeline state for this skeleton.
	StringName bonevat_timeline_source = StringName("none"); ///< Last timeline source ("vat"/"legacy"/"legacy_fallback").
	AnimationPlayer *bonevat_passive_player = nullptr; ///< Passive VAT AnimationPlayer driven by the central tick, if any.
	bool gdr_gpu_animation_pending = false; ///< Queued for GPU evaluation this frame.
	bool gdr_gpu_animation_active = false; ///< Current update_skeleton skips CPU FK/skin_write.
	/// True when the queued GPU update has no observable skeleton notification
	/// work, so flush_pending_pose_updates() performs the GPU-active update
	/// cleanup directly instead of waiting for the deferred call queue.
	bool gdr_gpu_update_direct_pending = false;
	double gdr_anim_time = 0.0; ///< Clip time queued for GPU evaluation.
	uint64_t gdr_anim_setup_skeleton_version = 0; ///< Skeleton version used to build setup.
	uint32_t gdr_anim_setup_pose_serial = 0; ///< Pose-change serial captured at setup.
	uint32_t gdr_pose_change_serial = 0; ///< Bumped when CPU-side pose edits occur outside GPU queueing.
	RID gdr_anim_clip; ///< Cached GPU clip RID used by setup.
	uint64_t gdr_anim_clip_revision = 0; ///< Clip content revision used by setup.
	SkinReference *gdr_anim_binding = nullptr; ///< Single skin binding used for GPU skin compose.
	RID gdr_anim_binding_skeleton; ///< Renderer skeleton RID bound to gdr_anim_binding.
	uint32_t gdr_anim_lod_slot = UINT32_MAX; ///< Cached dense GDR animation LOD snapshot slot for gdr_anim_binding_skeleton.
	const void *gdr_anim_lod_slot_handle = nullptr; ///< Cached opaque handle for gdr_anim_lod_slot (avoids block lookup per callback).
	LocalVector<int> gdr_anim_track_ids; ///< Cached per-bone track ids (3 per bone).
	LocalVector<float> gdr_anim_init_pose; ///< Cached per-bone initial pose (10 floats per bone).
	LocalVector<uint8_t> gdr_cpu_bone_mask; ///< Bones needing CPU global pose (attachment chains).
	LocalVector<int> gdr_cpu_bone_order; ///< Masked bones in topological FK order.
	uint32_t gdr_cpu_bone_count = 0; ///< Number of marked CPU bones.
	uint32_t gdr_cpu_mask_serial = 0; ///< Bumped whenever the CPU bone mask is rebuilt.
	bool gdr_cpu_mask_valid = false; ///< True when the CPU bone mask/order matches attachments.
	uint32_t gdr_cpu_pose_frames = 0; ///< CPU warm-up frames before GPU animation takes over.
	// Versioned structural eligibility cache for the GPU animation/LOD path.
	// Structural inputs (bone count/capacity, bindings, attachments, modifiers,
	// rest/override/skin-scale blockers) are checked only when one of their
	// setters or registration paths bumps this version; per-callback checks only
	// test cheap dynamic blockers plus the cached result.
	mutable uint32_t gdr_gpu_anim_structure_version = 1;
	mutable uint32_t gdr_gpu_anim_structure_cached_version = 0;
	mutable bool gdr_gpu_anim_structure_eligible = false;
	mutable RID gdr_gpu_anim_structure_skeleton_rid;
	/**
	 * One GPU-driven BoneAttachment prop registration record.
	 *
	 * Purpose: Lets the skeleton update the renderer attachment mapping when
	 * its own world transform changes and cleanly disable props when leaving
	 * the GPU animation path, without scanning unrelated nodes per frame.
	 */
	struct GdrAttachmentProp {
		ObjectID node_id; ///< Prop MeshInstance3D object id.
		ObjectID attachment_id; ///< BoneAttachment3D ancestor object id (chain root).
		int32_t bone_index = -1; ///< Skeleton bone driving the prop.
		Transform3D mesh_local; ///< Prop local transform relative to its attachment.
		bool notify_transform_was_enabled = false; ///< Restore CPU transform notifications on fallback.
	};
	/**
	 * Per-attachment classification result for mixed CPU/GPU prop ownership.
	 *
	 * Purpose: Records whether an attachment subtree contains GPU-eligible and/
	 * or CPU-required prop leaves, letting one skeleton register eligible props
	 * on the GPU while keeping exact CPU updates for ineligible leaves (such as
	 * human-priest's alpha-blended smoke prop) and its attachment chain.
	 */
	struct GdrAttachmentEligibility {
		bool has_prop = false; ///< At least one MeshInstance3D leaf was found.
		bool has_gpu_prop = false; ///< At least one leaf passed per-prop GPU eligibility.
		bool has_cpu_prop = false; ///< At least one leaf or gap must stay on CPU propagation.
		bool structural_cpu = false; ///< Invalid attachment/subtree structure forces whole-attachment CPU.
	};
	bool gdr_attachment_props_gpu_eligible = false; ///< True when at least one attachment prop is GPU eligible.
	bool gdr_attachment_props_gpu_registered = false; ///< True when renderer attachment metadata is enabled.
	bool gdr_attachment_all_props_gpu_owned = false; ///< True when every attachment subtree is fully GPU-owned.
	bool gdr_attachment_gpu_transform_ready = false; ///< Cached availability of the renderer GPU attachment transform pass (VAT path).
	LocalVector<GdrAttachmentProp> gdr_attachment_props; ///< Registered prop nodes for refresh/disable.
	uint64_t gdr_attachment_gpu_bone_mask = 0; ///< Attachment bone bits updated per frame from VAT (bits 0..63).
	Transform3D gdr_attachment_prop_skeleton_world; ///< Last skeleton world transform sent to the renderer.
	double update_delta = 0.0;
	// Animation LOD scheduler state (phase-bucket scheduler module).
	GDR::AnimationScheduleState gdr_anim_lod_sched;

	// Authoritative pose storage lives in component-major SoA arrays on
	// Skeleton3D (see pose_soa / local_affine_soa / global_affine_soa and the
	// structural arrays below). Bone keeps only cold/structural data.
	struct Bone {
		String name;
		Vector<int> child_bones;
		Transform3D rest;
		Transform3D global_rest;
		Vector3 skin_scale = Vector3(1, 1, 1);
		bool is_skin_scaled = false;
		bool modifier_applied = false;
		Transform3D modifier_pose_cache;
#ifndef DISABLE_DEPRECATED
		real_t global_pose_override_amount = 0.0;
		bool global_pose_override_reset = false;
		Transform3D pose_global_no_override;
		Transform3D global_pose_override;
#endif // _DISABLE_DEPRECATED
		HashMap<StringName, Variant> metadata;
	};

	// Local pose components stored component-major in pose_soa. Order matches
	// Vector3 position (x,y,z), Quaternion rotation (x,y,z,w), Vector3 scale.
	enum PoseComponent {
		POSE_PX,
		POSE_PY,
		POSE_PZ,
		POSE_QX,
		POSE_QY,
		POSE_QZ,
		POSE_QW,
		POSE_SX,
		POSE_SY,
		POSE_SZ,
		POSE_COMPONENT_COUNT,
	};

	// Row-major 3x4 affine components stored component-major in the local and
	// global affine SoA arrays (matches gdr_animation.glsl's 12-float layout).
	enum AffineComponent {
		AFF_M00,
		AFF_M01,
		AFF_M02,
		AFF_TX,
		AFF_M10,
		AFF_M11,
		AFF_M12,
		AFF_TY,
		AFF_M20,
		AFF_M21,
		AFF_M22,
		AFF_TZ,
		AFF_COMPONENT_COUNT,
	};

	mutable uint32_t pose_capacity = 0; // Allocated bone slots across all SoA arrays.
	mutable LocalVector<float> pose_soa; // POSE_COMPONENT_COUNT arrays of pose_capacity.
	mutable LocalVector<float> local_affine_soa; // AFF_COMPONENT_COUNT arrays of pose_capacity.
	mutable LocalVector<float> global_affine_soa; // AFF_COMPONENT_COUNT arrays of pose_capacity.
	mutable LocalVector<uint8_t> bone_local_affine_dirty; // pose_capacity.
	mutable LocalVector<int32_t> bone_parents; // pose_capacity; parent bone index or -1.
	mutable LocalVector<uint8_t> bone_enabled_flags; // pose_capacity.
	uint32_t disabled_bone_count = 0; ///< Number of bones with bone_enabled_flags == 0.
	mutable LocalVector<int32_t> bone_nested_offsets; // pose_capacity.
	mutable LocalVector<int32_t> bone_nested_spans; // pose_capacity.

	// Ensures all pose/affine SoA arrays can hold p_bone_count bones.
	void _ensure_pose_capacity(int p_bone_count);
	// Initializes the SoA pose and dirty state for one bone slot.
	void _init_pose_slot(int p_bone);
	// Raw SoA accessors; callers must ensure p_bone < pose_capacity and valid component.
	_FORCE_INLINE_ float &_pose_ref(int p_component, int p_bone) { return pose_soa[(uint64_t)p_component * pose_capacity + p_bone]; }
	_FORCE_INLINE_ float _pose_get(int p_component, int p_bone) const { return pose_soa[(uint64_t)p_component * pose_capacity + p_bone]; }
	_FORCE_INLINE_ float &_affine_ref(LocalVector<float> &p_array, int p_component, int p_bone) const { return p_array[(uint64_t)p_component * pose_capacity + p_bone]; }
	_FORCE_INLINE_ float _affine_get(const LocalVector<float> &p_array, int p_component, int p_bone) const { return p_array[(uint64_t)p_component * pose_capacity + p_bone]; }
	// Packs one bone's 12 affine components into a Transform3D (no validation).
	_FORCE_INLINE_ Transform3D _get_affine(const LocalVector<float> &p_array, int p_bone) const {
		Transform3D t;
		t.basis.rows[0][0] = _affine_get(p_array, AFF_M00, p_bone);
		t.basis.rows[0][1] = _affine_get(p_array, AFF_M01, p_bone);
		t.basis.rows[0][2] = _affine_get(p_array, AFF_M02, p_bone);
		t.origin.x = _affine_get(p_array, AFF_TX, p_bone);
		t.basis.rows[1][0] = _affine_get(p_array, AFF_M10, p_bone);
		t.basis.rows[1][1] = _affine_get(p_array, AFF_M11, p_bone);
		t.basis.rows[1][2] = _affine_get(p_array, AFF_M12, p_bone);
		t.origin.y = _affine_get(p_array, AFF_TY, p_bone);
		t.basis.rows[2][0] = _affine_get(p_array, AFF_M20, p_bone);
		t.basis.rows[2][1] = _affine_get(p_array, AFF_M21, p_bone);
		t.basis.rows[2][2] = _affine_get(p_array, AFF_M22, p_bone);
		t.origin.z = _affine_get(p_array, AFF_TZ, p_bone);
		return t;
	}
	_FORCE_INLINE_ void _set_affine(LocalVector<float> &p_array, int p_bone, const Transform3D &p_transform) const {
		_affine_ref(p_array, AFF_M00, p_bone) = p_transform.basis.rows[0][0];
		_affine_ref(p_array, AFF_M01, p_bone) = p_transform.basis.rows[0][1];
		_affine_ref(p_array, AFF_M02, p_bone) = p_transform.basis.rows[0][2];
		_affine_ref(p_array, AFF_TX, p_bone) = p_transform.origin.x;
		_affine_ref(p_array, AFF_M10, p_bone) = p_transform.basis.rows[1][0];
		_affine_ref(p_array, AFF_M11, p_bone) = p_transform.basis.rows[1][1];
		_affine_ref(p_array, AFF_M12, p_bone) = p_transform.basis.rows[1][2];
		_affine_ref(p_array, AFF_TY, p_bone) = p_transform.origin.y;
		_affine_ref(p_array, AFF_M20, p_bone) = p_transform.basis.rows[2][0];
		_affine_ref(p_array, AFF_M21, p_bone) = p_transform.basis.rows[2][1];
		_affine_ref(p_array, AFF_M22, p_bone) = p_transform.basis.rows[2][2];
		_affine_ref(p_array, AFF_TZ, p_bone) = p_transform.origin.z;
	}
	// Recomputes a bone's cached local affine if its dirty bit is set.
	void _ensure_local_affine(int p_bone) const;
	Transform3D _get_local_affine_raw(int p_bone) const { return _get_affine(local_affine_soa, p_bone); }
	Transform3D _get_global_affine(int p_bone) const { return _get_affine(global_affine_soa, p_bone); }
	void _set_global_affine(int p_bone, const Transform3D &p_transform) const { _set_affine(global_affine_soa, p_bone, p_transform); }

	HashSet<SkinReference *> skin_bindings;
	// Internal BoneAttachment3D listeners are invoked directly on skeleton update
	// instead of going through generic signal dispatch. BoneAttachment3D keeps
	// these registrations in sync with its bind lifecycle.
	LocalVector<BoneAttachment3D *> bone_attachments;
	// Adds/removes a BoneAttachment3D from the direct internal listener list;
	// the attachment keeps registration in sync with its bind lifecycle.
	void _register_bone_attachment(BoneAttachment3D *p_attachment);
	void _unregister_bone_attachment(BoneAttachment3D *p_attachment);
	void _skin_changed();
	bool bone_batch_upload = true;
	uint32_t skin_scaled_bone_count = 0;
	mutable uint32_t global_pose_override_active = 0;

	mutable LocalVector<Bone> bones;
	mutable bool process_order_dirty = false;

	mutable Vector<int> parentless_bones;
	AHashMap<String, int> name_to_bone_index;

	mutable StringName concatenated_bone_names;
	void _update_bone_names() const;

	/**
	 * Marks this skeleton dirty and queues its deferred update.
	 *
	 * Purpose: Central dirty path shared by pose/skin/rest setters and GPU
	 * animation queueing; invalidates precomputed batches and serializes CPU
	 * pose edits outside GPU queueing.
	 * Parameters: p_gdr_direct - optional hint that this is an idle GPU-animation
	 * queue whose update can complete directly in flush_pending_pose_updates()
	 * without a deferred notification (see _update_deferred()).
	 * Returns: Nothing.
	 * Side effects: Sets dirty/pose_precomputed state and calls
	 * _update_deferred() on the first dirty transition.
	 * Thread safety: Main thread only, matching skeleton pose updates.
	 * Performance: Returns immediately when already dirty.
	 * Limitations: The direct hint is only honoured when the update flag is a
	 * pure pose update queued for GPU animation.
	 */
	void _make_dirty(bool p_gdr_direct = false);
	mutable bool dirty = false;
	mutable bool rest_dirty = false;
	mutable bool pose_global_no_override_valid = false;

	bool show_rest_only = false;
	float motion_scale = 1.0;

	uint64_t version = 1;

	void _update_process_order() const;

	// To process modifiers.
	ModifierCallbackModeProcess modifier_callback_mode_process = MODIFIER_CALLBACK_MODE_PROCESS_IDLE;
	LocalVector<ObjectID> modifiers;
	bool modifiers_dirty = false;
	void _find_modifiers();
	void _process_modifiers();
	void _process_changed();
	void _make_modifiers_dirty();
	bool modifier_updating = false; // Is modifier updating now?

	// Global bone pose calculation.
	mutable LocalVector<int> nested_set_offset_to_bone_index; // Map from Bone::nested_set_offset to bone index.
	mutable LocalVector<bool> bone_global_pose_dirty; // Indexable with Bone::nested_set_offset.
	void _update_bones_nested_set() const;
	int _update_bone_nested_set(int p_bone, int p_offset) const;
	void _make_bone_global_poses_dirty() const;
	void _make_bone_global_pose_subtree_dirty(int p_bone) const;
	void _update_bone_global_pose(int p_bone) const;
	void _compute_all_bone_transforms() const;
	void _finalize_bone_transforms() const;
	void _compute_all_bone_transforms_for_batch() const;
	static void _compute_pending_fk_chunk(void *p_userdata, uint32_t p_chunk_index);

#ifndef DISABLE_DEPRECATED
	void _add_bone_bind_compat_88791(const String &p_name);
	void _reset_bone_pose_compat_120609(int p_bone);
	void _reset_bone_poses_compat_120609();

	static void _bind_compatibility_methods();
#endif // DISABLE_DEPRECATED

protected:
	bool _get(const StringName &p_path, Variant &r_ret) const;
	bool _set(const StringName &p_path, const Variant &p_value);
	void _get_property_list(List<PropertyInfo> *p_list) const;
	bool _property_can_revert(const StringName &p_name) const;
	bool _property_get_revert(const StringName &p_name, Variant &r_property) const;
	void _notification(int p_what);
	TypedArray<StringName> _get_bone_meta_list_bind(int p_bone) const;
	static void _bind_methods();

	virtual void add_child_notify(Node *p_child) override;
	virtual void move_child_notify(Node *p_child) override;
	virtual void remove_child_notify(Node *p_child) override;

public:
	enum {
		NOTIFICATION_UPDATE_SKELETON = 50
	};

	// Skeleton creation API
	uint64_t get_version() const;
	int add_bone(const String &p_name);
	int find_bone(const String &p_name) const;
	String get_bone_name(int p_bone) const;
	void set_bone_name(int p_bone, const String &p_name);
	StringName get_concatenated_bone_names() const;

	bool is_bone_parent_of(int p_bone_id, int p_parent_bone_id) const;

	void set_bone_parent(int p_bone, int p_parent);
	int get_bone_parent(int p_bone) const;

	void unparent_bone_and_rest(int p_bone);

	Vector<int> get_bone_children(int p_bone) const;
	Vector<int> get_parentless_bones() const;

	int get_bone_count() const;

	void set_bone_rest(int p_bone, const Transform3D &p_rest);
	Transform3D get_bone_rest(int p_bone) const;
	Transform3D get_bone_global_rest(int p_bone) const;

	void set_bone_enabled(int p_bone, bool p_enabled);
	bool is_bone_enabled(int p_bone) const;

	void set_show_rest_only(bool p_enabled);
	bool is_show_rest_only() const;
	void clear_bones();

	void set_motion_scale(float p_motion_scale);
	float get_motion_scale() const;

	// bone metadata
	Variant get_bone_meta(int p_bone, const StringName &p_key) const;
	void get_bone_meta_list(int p_bone, List<StringName> *p_list) const;
	bool has_bone_meta(int p_bone, const StringName &p_key) const;
	void set_bone_meta(int p_bone, const StringName &p_key, const Variant &p_value);

	// Posing API
	Transform3D get_bone_pose(int p_bone) const;
	Vector3 get_bone_pose_position(int p_bone) const;
	Quaternion get_bone_pose_rotation(int p_bone) const;
	Vector3 get_bone_pose_scale(int p_bone) const;
	void set_bone_pose(int p_bone, const Transform3D &p_pose);
	void set_bone_pose_position(int p_bone, const Vector3 &p_position);
	void set_bone_pose_rotation(int p_bone, const Quaternion &p_rotation);
	void set_bone_pose_scale(int p_bone, const Vector3 &p_scale);

	/**
	 * Sets a subset of one bone's pose components in a single dirty/dirty-notify
	 * pass. Only components selected by the *_used flags are written; others
	 * keep their current values.
	 * Thread safety: Main thread only. Marks the skeleton dirty on change.
	 */
	void set_bone_pose_components(int p_bone, const Vector3 &p_position, const Quaternion &p_rotation, const Vector3 &p_scale, bool p_position_used, bool p_rotation_used, bool p_scale_used);

	// Batched pose component application for AnimationMixer::_blend_apply. Each entry
	// updates only the components selected by p_components_mask (1 = position,
	// 2 = rotation, 4 = scale), matching set_bone_pose_components() semantics.
	struct BonePoseUpdate {
		int bone = -1; // Target bone index.
		Vector3 position; // New local position (used when mask bit 1 is set).
		Quaternion rotation; // New local rotation (used when mask bit 2 is set).
		Vector3 scale; // New local scale (used when mask bit 4 is set).
		uint8_t components_mask = 0; // Bitmask: 1 = position, 2 = rotation, 4 = scale.
	};

	/**
	 * Applies a batch of pose component updates in order.
	 * Purpose: Hot path used by AnimationMixer blending to avoid per-bone
	 * dirty checks and notifications for each track.
	 * Parameters: p_updates - array of updates; p_count - number of entries.
	 * Side effects: Updates pose SoA fields and marks dirty; out-of-range bones
	 * are skipped safely.
	 * Thread safety: Main thread only.
	 * Performance: O(p_count), no allocations.
	 */
	void apply_bone_pose_updates(const BonePoseUpdate *p_updates, uint32_t p_count);

	/**
	 * Returns whether any bone must still be sampled/FK'd on CPU for attachments.
	 * Purpose: Lets AnimationMixer skip its CPU sampling loop when the GPU owns
	 * the full skeleton and no BoneAttachment chain needs CPU poses.
	 * Parameters: None.
	 * Returns: true when the CPU bone mask contains at least one bone.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Mask is built when a skeleton is queued for GPU animation.
	 */
	bool gdr_has_cpu_bone_mask() const { return gdr_cpu_bone_count > 0; }

	/**
	 * Returns the CPU attachment-chain mask rebuild serial.
	 *
	 * Purpose: Lets AnimationMixer cache the fast-transform entries that need
	 * CPU sampling and invalidate that subset only when the skeleton's
	 * BoneAttachment-derived bone mask changes.
	 * Parameters: None.
	 * Returns: Monotonic serial incremented by _gdr_build_cpu_bone_mask().
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Only changes when the mask is rebuilt; attachment list edits
	 * mark the mask invalid and rebuild it on the next GPU animation queue.
	 */
	uint32_t gdr_get_cpu_bone_mask_serial() const { return gdr_cpu_mask_serial; }

	/**
	 * Returns whether one bone's local pose must be sampled on CPU.
	 * Purpose: Restricts CPU animation sampling to attachment-chain bones while
	 * the GPU evaluates the full skeleton for skinning.
	 * Parameters: p_bone - bone index.
	 * Returns: true when p_bone is in the CPU attachment-chain mask.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1) byte lookup.
	 * Limitations: Returns false for out-of-range bones.
	 */
	bool gdr_should_sample_cpu_bone(int p_bone) const;

	/**
	 * Returns whether every BoneAttachment prop subtree is GPU-driven.
	 *
	 * Purpose: Fast path letting Skeleton3D skip the attachment update loop
	 * when every attachment is fully GPU-owned and registered. Mixed skeletons
	 * return false and use per-attachment flags to skip GPU-owned attachments
	 * while updating CPU-required attachments.
	 * Parameters: None.
	 * Returns: true when every attachment has GPU props registered and none
	 * requires CPU transform propagation.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1) relaxed bool reads.
	 * Limitations: False whenever an attachment or prop falls back to CPU.
	 */
	bool gdr_are_attachment_props_gpu_owned() const { return gdr_attachment_props_gpu_registered && gdr_attachment_all_props_gpu_owned; }

	/**
	 * Invalidates cached attachment/prop GPU mapping after a structural change.
	 *
	 * Purpose: Called when BoneAttachment bindings or child nodes change so the
	 * skeleton unregisters stale prop mappings, rebuilds eligibility/mask and
	 * falls back exactly if the new structure is unsupported.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Disables renderer attachment metadata when registered and
	 * invalidates CPU mask/eligibility caches.
	 * Thread safety: Main thread only.
	 * Performance: O(registered props), rare structural event.
	 * Limitations: Next GPU animation queue re-evaluates eligibility.
	 */
	void gdr_attachment_structure_changed();

	/**
	 * Queues this skeleton for GPU animation evaluation this frame.
	 * Purpose: Called by AnimationMixer's compact single-animation fast path
	 * when the gpu_animation stage is ready; the GPU evaluates sampling/FK/skin
	 * compose into the skeleton atlas while the CPU only samples attachment
	 * chains for BoneAttachment3D.
	 * Parameters: p_clip - registered clip RID; p_clip_revision - clip content
	 * revision; p_time - clip time in seconds; p_bindings - per-bone track
	 * mapping/initial pose from the mixer cache; p_prevalidated - true when the
	 * caller already verified GPU-animation stage/readiness/eligibility for this
	 * same callback through the animation-LOD precheck, so those duplicate
	 * checks are skipped; p_idle_callback - true when called from an idle
	 * internal-process animation callback, allowing the deferred GPU update to
	 * bypass the observable deferred notification when all attachments are
	 * GPU-owned (or absent) and no skeleton_updated signal is connected.
	 * Returns: true when queued; false to use the exact CPU path.
	 * Side effects: May create/update the GPU animation instance, builds the CPU
	 * bone mask, marks the skeleton dirty and queues deferred skeleton update.
	 * Thread safety: Main thread only.
	 * Performance: O(bones) validation; setup upload only on change.
	 * Limitations: Safe subset only (<=64 bones, identity single binding,
	 * linear transform tracks, no modifiers/overrides, atlas mode, GPU culling
	 * ready). Prevalidation is valid only within the same callback that ran the
	 * early-skip check with no intervening skeleton state change.
	 */
	bool gdr_queue_gpu_animation(RID p_clip, uint64_t p_clip_revision, double p_time, const LocalVector<GDR::AnimationBoneTrack> &p_bindings, bool p_prevalidated = false, bool p_idle_callback = false);

	/**
	 * Binds an external baked VAT animation asset (.bvat.json) to this skeleton.
	 * Validates the skeleton compatibility signature and uploads the baked
	 * texture/clip tables to the renderer. Main thread only.
	 */
	void bonevat_set_asset_path(const String &p_path);

	/** Returns the bound VAT asset path (empty when none). */
	String bonevat_get_asset_path() const { return bonevat_asset_path; }

	/** Sets per-entity resolver override ("inherit", "legacy" or "vat"). */
	void bonevat_set_resolver_mode(const String &p_mode);

	/** Returns per-entity resolver override name. */
	String bonevat_get_resolver_mode() const { return String(BoneVAT::get_resolver_mode_name(bonevat_resolver_mode)); }

	/** Returns effective resolver name for this skeleton. */
	String bonevat_get_effective_resolver() const { return BoneVAT::is_vat_requested(bonevat_resolver_mode) ? "vat" : "legacy"; }

	/** Returns true when this skeleton's skinned surfaces are engine-batched. */
	bool bonevat_is_batched() const;

	/**
	 * Updates timeline playback fields for a centrally driven passive VAT
	 * AnimationPlayer. Closes the steady timeline state; clip/source/clip index
	 * were initialized by the normal VAT callback at registration and only change
	 * after waking the player.
	 */
	void bonevat_passive_sync_timeline(double p_time, double p_duration, bool p_looping, double p_playback_speed, bool p_playing) {
		bonevat_timeline.time = p_time;
		bonevat_timeline.duration = p_duration;
		bonevat_timeline.looping = p_looping;
		bonevat_timeline.playback_speed = p_playback_speed;
		bonevat_timeline.playing = p_playing;
		bonevat_timeline.blend_state = 0;
		bonevat_timeline.procedural = false;
	}

	/** Binds/unbinds the central passive VAT AnimationPlayer driving this skeleton. */
	void bonevat_set_passive_player(AnimationPlayer *p_player) { bonevat_passive_player = p_player; }
	AnimationPlayer *bonevat_get_passive_player() const { return bonevat_passive_player; }

	/** Returns the GDR animation-LOD slot id cached for this skeleton. */
	uint32_t bonevat_get_animation_lod_slot() const { return gdr_anim_lod_slot; }

	/** Returns the cached opaque GDR animation-LOD snapshot slot handle. */
	const void *bonevat_get_animation_lod_slot_handle() const { return gdr_anim_lod_slot_handle; }

	/** Copies the persistent scheduler state into the compact passive driver entry. */
	GDR::AnimationScheduleState bonevat_get_passive_schedule_state() const { return gdr_anim_lod_sched; }

	/** Restores scheduler state from the compact passive driver on wake. */
	void bonevat_set_passive_schedule_state(const GDR::AnimationScheduleState &p_state) { gdr_anim_lod_sched = p_state; }

	/** Stores the centralised batch phase/clip for this skeleton (O(1)). */
	void bonevat_set_batch_pose(float p_phase, int p_clip_index) {
		bonevat_batch_phase = p_phase;
		bonevat_batch_clip_index = p_clip_index;
	}
	float bonevat_get_batch_phase() const { return bonevat_batch_phase; }
	float bonevat_get_batch_phase_offset() const { return bonevat_batch_phase_offset; }
	float bonevat_get_batch_phase_rate() const { return bonevat_batch_phase_rate; }
	int bonevat_get_batch_clip_index() const { return bonevat_batch_clip_index; }
	void bonevat_set_batch_timeline(float p_offset, float p_rate, int p_clip_index) {
		bonevat_batch_phase_offset = p_offset;
		bonevat_batch_phase_rate = p_rate;
		bonevat_batch_clip_index = p_clip_index;
	}
	void bonevat_set_batch_registered(bool p_registered) { bonevat_batch_registered = p_registered; }
	bool bonevat_is_batch_registered() const { return bonevat_batch_registered; }
	void bonevat_set_batch_active(bool p_active) { bonevat_batch_active = p_active; }
	bool bonevat_is_batch_active() const { return bonevat_batch_active; }

	/** Diagnostic accessors for VAT queueing/batching. */
	int bonevat_get_queue_count() const { return int(bonevat_queue_count); }
	String bonevat_get_last_status() const { return bonevat_last_status; }
	String bonevat_get_batch_status() const { return bonevat_is_batched() ? "batched" : "per_node"; }
	int bonevat_get_cpu_bone_count() const { return int(gdr_cpu_bone_count); }
	bool bonevat_get_attachments_gpu_owned() const { return gdr_are_attachment_props_gpu_owned(); }

	/**
	 * Returns the VAT GPU animation instance RID when this skeleton needs
	 * per-frame GPU attachment-bone pose updates.
	 *
	 * Purpose: Lets the passive VAT driver collect instances whose props are
	 * GPU-owned so their attachment bones can be refreshed from the VAT asset
	 * every frame independently of the full-skeleton animation-LOD decision.
	 * Parameters: None.
	 * Returns: Valid animation instance RID when VAT attachments are registered
	 * with a non-zero bone mask; invalid RID otherwise.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Requires a valid VAT GPU setup and registered attachments.
	 */
	RID bonevat_get_gpu_attachment_instance() const;

	/**
	 * Returns true when this skeleton may resolve p_clip_name through VAT right
	 * now (global/override switch, bound asset, clip present, GPU path eligible).
	 */
	bool bonevat_can_use_vat(const StringName &p_clip_name) const;

	/** Returns true when this skeleton needs shared VAT/SAT timeline tracking. */
	bool bonevat_tracks_timeline() const { return bonevat_asset.is_valid() || bonevat_sat_asset.is_valid() || bonevat_temporal_sat_asset.is_valid(); }

	/**
	 * Queues one VAT timeline update for this skeleton's GPU animation instance.
	 * Returns true when queued; false to let the legacy CPU/GDR path run.
	 */
	bool bonevat_queue_gpu_animation(const StringName &p_clip_name, double p_time, bool p_idle_callback = false, double p_playback_speed = 1.0, bool p_playing = true);

	/** Returns true when cached VAT setup data can drive a scheduler-skipped frame. */
	bool bonevat_can_sync_skipped_frame(const StringName &p_clip_name) const;

	/** Returns the resolved VAT clip index cached in the shared timeline. */
	int bonevat_get_timeline_clip_index() const { return bonevat_timeline.clip_index; }

	/** Returns true when the attachment CPU-bone mask is initialized and valid. */
	bool bonevat_has_valid_cpu_mask() const { return gdr_cpu_mask_valid; }

	/**
	 * Queues one due GPU skeleton pose update for a centrally driven passive
	 * VAT AnimationPlayer without repeating full callback/attachment setup
	 * validation. Returns false when the caller must wake the normal path.
	 * p_attachment_gpu_ready is the frame-cached VAT attachment-pass readiness
	 * (all required GDR stages plus GPU animation readiness), computed once per
	 * passive driver pass instead of per skeleton.
	 */
	bool bonevat_passive_queue_gpu_frame(int p_clip_index, double p_time, bool p_attachment_gpu_ready);

	/**
	 * Advances batch phase/transforms and the shared timeline without queueing
	 * a GPU pose evaluation. Used by the GDR animation-LOD early skip path so a
	 * skipped VAT callback still advances batched rendering and SAT timelines
	 * while holding the last evaluated skeleton pose.
	 */
	bool bonevat_sync_skipped_frame(const StringName &p_clip_name, double p_time, double p_playback_speed, bool p_playing);

	/**
	 * Updates the shared VAT/SAT timeline without consuming a VAT GPU queue.
	 * Called by the animator fast path for legacy/fallback resolution so shadow
	 * fields always query the same clip/time/phase as skeletal playback.
	 */
	void bonevat_update_timeline(const StringName &p_clip_name, double p_time, double p_duration, bool p_looping, double p_playback_speed, bool p_playing, const StringName &p_source);

	/** Binds/validates an external SAT single96 packed SDF atlas asset. */
	void bonevat_set_sat_asset_path(const String &p_path);

	/** Returns the bound SAT single96 asset path (empty when none). */
	String bonevat_get_sat_asset_path() const { return bonevat_sat_asset_path; }

	/** Returns SAT asset binding status ("bound", "unbound" or "failed:..."). */
	String bonevat_get_sat_status() const { return bonevat_sat_status; }

	/** Returns SAT asset metadata dictionary (empty when unbound). */
	Dictionary bonevat_get_sat_asset_info() const;

	/** Returns the shared SAT atlas texture (null when unbound). */
	Ref<ImageTexture> bonevat_get_sat_texture() const { return bonevat_sat_texture; }

	/** Binds/validates an external bvat_temporal_sdf_v1 atlas asset. */
	void bonevat_set_temporal_sat_asset_path(const String &p_path);

	/** Returns the bound temporal SDF asset path (empty when none). */
	String bonevat_get_temporal_sat_asset_path() const { return bonevat_temporal_sat_asset_path; }

	/** Returns temporal asset binding status ("bound", "unbound" or "failed:..."). */
	String bonevat_get_temporal_sat_status() const { return bonevat_temporal_sat_status; }

	/** Returns temporal SDF metadata dictionary (empty when unbound). */
	Dictionary bonevat_get_temporal_sat_asset_info() const;

	/** Returns the shared temporal SDF atlas texture (null when unbound). */
	Ref<ImageTexture> bonevat_get_temporal_sat_texture() const { return bonevat_temporal_sat_texture; }

	/** Returns the shared VAT/SAT timeline state dictionary for this skeleton. */
	Dictionary bonevat_get_timeline_state() const;

	/** Returns the normalized shared timeline phase in [0,1] (0 when no timeline). */
	double bonevat_get_timeline_phase() const;

	/** Maps the shared timeline onto p_sample_count temporal samples. */
	Dictionary bonevat_sample_timeline(int p_sample_count) const;

	/**
	 * Queries shadow-timeline bindings/samples for consumer SAT shadow fields.
	 * Returns timeline state plus SAT/temporal clip-match and sample status
	 * (including clip_mismatch fallback when an asset does not cover the clip).
	 */
	Dictionary bonevat_query_shadow_timeline() const;

	/** Releases/rebuilds the renderer VAT asset binding. Main thread only. */
	void _bonevat_clear_asset();

	/** Ensures the renderer VAT instance setup matches asset/clip/skeleton state. */
	bool _bonevat_ensure_gpu_setup(int p_clip_index);

	/**
	 * Returns whether this callback should be skipped by the animation LOD
	 * scheduler.
	 *
	 * Purpose: Gates the existing GPU animation fast path using the
	 * renderer-published effective mesh LOD level and the active profile. Off-
	 * screen mapped skeletons use the profile's lowest frequency; unknown/new
	 * or ineligible skeletons stay on the exact full-rate path.
	 * Parameters: p_clip - registered GPU clip RID; p_clip_revision - clip
	 * revision; p_time - current absolute clip playback time; p_delta -
	 * animation callback delta in seconds; p_allow_lod - true only for idle
	 * internal process callbacks eligible for throttling; p_prevalidated - true
	 * when the caller already verified stage/readiness/scheduler preconditions
	 * for this callback (skips duplicate checks); r_gpu_eligible - optional
	 * output set to true when the GPU-animation stage/readiness/safe-subset
	 * eligibility check succeeded for this callback, letting a due callback
	 * skip the duplicate eligibility check when queueing GPU animation.
	 * Returns: true when the caller should skip GPU queueing/pose apply for this
	 * callback (playback clock/signals/lifecycle remain handled by the mixer);
	 * false when evaluation is due or the exact fallback must run.
	 * Side effects: Updates per-skeleton scheduler timers/state; may reset the
	 * schedule when disabled or ineligible.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one GDR snapshot query; no per-call allocation.
	 * Limitations: POC fast path only; requires the existing GPU animation
	 * eligibility rules and does not alter them.
	 */
	bool gdr_animation_lod_should_skip(RID p_clip, uint64_t p_clip_revision, double p_time, double p_delta, bool p_allow_lod, bool p_prevalidated = false, bool *r_gpu_eligible = nullptr);

	/**
	 * Returns whether the animation LOD scheduler currently holds live state.
	 * Purpose: Lets the mixer avoid touching/resetting scheduler fields when
	 * the animation LOD stage has always been disabled, keeping the default
	 * no-throttling path overhead minimal.
	 * Parameters: None.
	 * Returns: true when scheduling state has been initialized or is non-zero.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: Inline few-field check.
	 * Limitations: Only describes scheduler state, not feature enablement.
	 */
	_FORCE_INLINE_ bool gdr_animation_lod_is_active() const {
		return gdr_anim_lod_sched.initialized || gdr_anim_lod_sched.clip.is_valid();
	}

	/**
	 * Clears the animation LOD scheduler state.
	 *
	 * Purpose: Forces an immediate full-rate evaluation after fallback/disable
	 * transitions so stale schedule state cannot suppress needed updates.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Resets initialization/timers; preserves deterministic phase.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Does not change playback time or pose data.
	 */
	void gdr_animation_lod_reset();

	void set_bone_skin_scale(int p_bone, const Vector3 &p_skin_scale);
	Vector3 get_bone_skin_scale(int p_bone) const;

	/**
	 * Returns a bone's global pose with an inline clean-cache check.
	 *
	 * Purpose: Fast path for BoneAttachment3D and other hot callers when the
	 * process order and the requested bone's global pose are already valid.
	 * Parameters: p_bone - bone index; must be validated by the fallback path
	 * when out of range.
	 * Returns: Cached global Transform3D on the fast path, otherwise the result
	 * of get_bone_global_pose() including error handling.
	 * Side effects: None on the fast path; the fallback may update dirty poses.
	 * Thread safety: Main thread only.
	 * Performance: Inline bounds/dirty checks on the common valid case.
	 * Limitations: Falls back to the full getter for dirty or invalid state.
	 */
	_FORCE_INLINE_ Transform3D get_bone_global_pose_fast(int p_bone) const {
		if (likely(!process_order_dirty && p_bone >= 0 && p_bone < int(bones.size()) &&
					!bone_global_pose_dirty[bone_nested_offsets[p_bone]])) {
			return _get_global_affine(p_bone);
		}
		return get_bone_global_pose(p_bone);
	}

	/**
	 * Returns a bone's global pose in skeleton space.
	 *
	 * Purpose: Supplies exact global transforms to gameplay, skinning and
	 * BoneAttachment3D. Uses a fast path when process order and the bone's
	 * cached global pose are already valid, avoiding redundant update work.
	 * Parameters: p_bone - bone index in [0, bone count).
	 * Returns: Global Transform3D, or identity on invalid index.
	 * Side effects: May lazily update the skeleton process order and dirty
	 * global poses through _update_bone_global_pose().
	 * Thread safety: Main thread only.
	 * Performance: O(1) on the clean fast path; otherwise walks dirty ancestors.
	 * Limitations: Invalid bone indices report an error and return identity.
	 */
	Transform3D get_bone_global_pose(int p_bone) const;
	void set_bone_global_pose(int p_bone, const Transform3D &p_pose);

	void reset_bone_pose(int p_bone, bool p_reset_bone_skin_scale = false);
	void reset_bone_poses(bool p_reset_bone_skin_scale = false);

	void localize_rests(); // Used for loaders and tools.

	Ref<Skin> create_skin_from_rest_transforms();

	Ref<SkinReference> register_skin(const Ref<Skin> &p_skin);

	void force_update_all_dirty_bones();
	void _force_update_all_dirty_bones() const;
	void force_update_all_bone_transforms();
	// Emits skeleton_updated/pose_updated notifications when listeners exist.
	void _emit_skeleton_updated();
	void _force_update_all_bone_transforms() const;

	/**
	 * Completes all skeleton updates queued for the current group pass.
	 * Purpose: Runs the batched FK pre-pass and GPU-animation flush once per
	 * SceneTree process/physics pass so multiple dirty skeletons share worker
	 * dispatch and deferred notifications are delivered deterministically.
	 * Side effects: Finalizes queued skeletons, clears the pending batch and
	 * dispatches pending GDR GPU animation work.
	 * Thread safety: Main thread only, called by SceneTree after group processing.
	 * Performance: Batches FK work; returns immediately when no skeletons are
	 * pending.
	 */
	static void flush_pending_pose_updates();

	/**
	 * Returns true when GPU-owned BoneAttachment prop transforms can actually
	 * be applied by the renderer. VAT animation can run without GDR stages,
	 * but its GPU prop transform path lives in the GDR anim-AABB pass, so VAT
	 * attachments must stay on CPU unless that pass is active.
	 */
	bool _gdr_gpu_attachment_transform_ready() const;

	/** Rebuilds the CPU attachment-chain mask when GPU attachment availability flips. */
	void _gdr_sync_attachment_gpu_readiness();

	// Rebuilds the per-bone CPU mask/order used when GPU animation owns the
	// skeleton but BoneAttachment chains still need exact CPU global poses.
	void _gdr_build_cpu_bone_mask();
	/**
	 * Classifies one BoneAttachment3D subtree for mixed CPU/GPU prop ownership.
	 *
	 * Purpose: Replaces the whole-skeleton eligibility gate with per-prop
	 * classification so opaque GPU-eligible props can be registered even when
	 * a sibling leaf must stay on CPU (for example alpha-blended smoke). Any
	 * structural mismatch (script, non-Node3D node, top-level wrapper, invalid
	 * attachment/bone) rejects the whole attachment to preserve exact CPU
	 * behaviour and avoid collecting props beneath an unsupported structure.
	 * Parameters: p_attachment - attachment to classify; r_eligibility -
	 * overwritten with leaf/structural findings.
	 * Returns: Nothing.
	 * Side effects: Writes r_eligibility; scans descendant nodes/surfaces.
	 * Thread safety: Main thread only.
	 * Performance: O(attachment descendant nodes + prop surfaces); called only
	 * on mask rebuild / GPU attachment registration transitions.
	 * Limitations: Keeps the M2 assumption that descendant transforms/materials
	 * stay static while GPU-owned; runtime changes require a structure change.
	 */
	void _gdr_classify_attachment(const BoneAttachment3D *p_attachment, GdrAttachmentEligibility &r_eligibility) const;
	/**
	 * Recursively classifies one attachment subtree.
	 *
	 * Purpose: Walks Node3D wrapper chains and MeshInstance3D leaves, marking
	 * each leaf GPU-eligible or CPU-only via the existing per-prop gate and
	 * rejecting structural mismatches.
	 * Parameters: p_parent - attachment or wrapper node to scan;
	 * r_eligibility - accumulated classification; stops with structural_cpu on
	 * the first unsupported node.
	 * Returns: Nothing.
	 * Side effects: Updates r_eligibility; no allocations.
	 * Thread safety: Main thread only.
	 * Performance: O(descendant nodes + prop surfaces) on transitions only.
	 * Limitations: Does not recurse into MeshInstance3D children (that leaf and
	 * its subtree stay CPU-owned).
	 */
	void _gdr_classify_attachment_subtree(const Node *p_parent, GdrAttachmentEligibility &r_eligibility) const;

	// Returns true when one MeshInstance3D prop satisfies the GPU attachment
	// eligibility rules (opaque/static surface constraints).
	bool _gdr_check_attachment_prop_gpu_eligible(MeshInstance3D *p_prop) const;

	// Computes p_prop's local transform relative to p_attachment; returns false
	// when the chain includes an unsupported node or non-invertible transform.
	bool _gdr_get_attachment_mesh_local(const Node3D *p_prop, const Node *p_attachment, Transform3D &r_mesh_local) const;
	/**
	 * Recursively registers eligible prop leaves of one attachment subtree.
	 *
	 * Purpose: Composes each GPU-eligible leaf's local transform and sends its
	 * renderer attachment metadata, disabling CPU transform notifications for
	 * that leaf so mixed CPU attachment updates only propagate to CPU-only
	 * descendants.
	 * Parameters: p_rs - renderer server; p_skeleton_rid - renderer skeleton
	 * RID; p_skeleton_world - skeleton world transform; p_attachment - owning
	 * BoneAttachment3D; p_parent - subtree node being walked; p_parent_xform -
	 * composed wrapper transform from p_attachment down to p_parent.
	 * Returns: Nothing.
	 * Side effects: Appends registered props to gdr_attachment_props, disables
	 * each registered leaf's transform notifications, and queues
	 * instance_set_gdr_attachment(true).
	 * Thread safety: Main thread only.
	 * Performance: O(descendant nodes + eligible props) on registration only.
	 * Limitations: Caller must have rejected structural CPU attachments.
	 */
	void _gdr_collect_attachment_props(RenderingServer *p_rs, RID p_skeleton_rid, const Transform3D &p_skeleton_world, BoneAttachment3D *p_attachment, Node *p_parent, const Transform3D &p_parent_xform);

	// Registers/unregisters all GPU-eligible attachment props with the
	// renderer and caches their records in gdr_attachment_props.
	void _gdr_register_attachment_props();
	void _gdr_unregister_attachment_props();

	// Pushes the skeleton's current world transform to registered GPU props
	// when it changed since the last refresh.
	void _gdr_refresh_attachment_prop_transforms();

	// Evaluates the dynamic and version-cached structural eligibility gates for
	// the GPU animation path; p_stage_ready_prechecked skips the stage check
	// when the caller already verified it in the same callback.
	bool _gdr_can_use_gpu_animation(bool p_stage_ready_prechecked = false);

	// Bumps the structural eligibility cache version so the next check
	// re-evaluates bone/binding/attachment/modifier blockers.
	void _gdr_invalidate_gpu_anim_structure() const;

	// Returns the cached structural eligibility result, recomputing it only
	// when the structure version changed or the skeleton RID differs.
	bool _gdr_gpu_anim_structure_eligible_cached();

	// Creates or updates the renderer GPU animation instance setup arrays and
	// cached track bindings for the given clip/revision. Returns false when the
	// setup cannot be built (caller falls back to the CPU path).
	bool _gdr_ensure_gpu_animation_setup(RID p_clip, uint64_t p_clip_revision, const LocalVector<GDR::AnimationBoneTrack> &p_bindings);

	// Computes global poses for only the attachment-chain CPU-masked bones in
	// topological order after GPU animation queueing.
	void _gdr_compute_cpu_chain_globals();

	// Worker chunk entry for _gdr_compute_cpu_chain_globals() batch execution.
	static void _gdr_compute_cpu_chain_chunk(void *p_userdata, uint32_t p_chunk_index);

	// Dispatches all queued GPU animation evaluations for one frame and
	// schedules their deferred completion.
	static void _flush_gdr_gpu_animation(const LocalVector<Skeleton3D *> &p_items);
	void force_update_bone_children_transforms(int bone_idx);
	void _force_update_bone_children_transforms(int bone_idx) const;
	void force_update_deferred();

	void set_modifier_callback_mode_process(ModifierCallbackModeProcess p_mode);
	ModifierCallbackModeProcess get_modifier_callback_mode_process() const;

	void advance(double p_delta);

#ifndef DISABLE_DEPRECATED
	Transform3D get_bone_global_pose_no_override(int p_bone) const;
	void clear_bones_global_pose_override();
	Transform3D get_bone_global_pose_override(int p_bone) const;
	void set_bone_global_pose_override(int p_bone, const Transform3D &p_pose, real_t p_amount, bool p_persistent = false);

	Node *get_simulator();
#ifndef PHYSICS_3D_DISABLED
	void set_animate_physical_bones(bool p_enabled);
	bool get_animate_physical_bones() const;
	void physical_bones_stop_simulation();
	void physical_bones_start_simulation_on(const TypedArray<StringName> &p_bones);
	void physical_bones_add_collision_exception(RID p_exception);
	void physical_bones_remove_collision_exception(RID p_exception);
#endif // PHYSICS_3D_DISABLED
#endif // _DISABLE_DEPRECATED

public:
	Skeleton3D();
	~Skeleton3D();
};

VARIANT_ENUM_CAST(Skeleton3D::ModifierCallbackModeProcess);
