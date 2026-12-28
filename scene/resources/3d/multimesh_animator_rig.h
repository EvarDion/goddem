/**************************************************************************/
/*  multimesh_animator_rig.h                                              */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator shared rig resource.                */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/goddem/bonevat/bonevat.h"
#include "core/io/resource.h"
#include "core/math/transform_3d.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant.h"
#include "scene/resources/3d/skin.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class Skeleton3D;

/**
 * Shared immutable rig/profile resource for MultiMeshAnimator3D.
 *
 * Purpose: Stores the rig hierarchy, rest/bind data and external BoneVAT/SAT
 * asset references shared by an arbitrary number of population entities. The
 * same resource can describe characters, creatures, buildings, trees, props,
 * vehicles or other animate/inanimate objects; it does not imply a humanoid
 * skeleton.
 * Parameters: N/A (Resource data object).
 * Returns: N/A.
 * Side effects: Mutating exported fields invalidates compiled validation and
 * cached VAT asset until compile() runs again.
 * Thread safety: Main-thread API for mutation/compile; immutable data can be
 * read from main-thread population code. Do not mutate a registered rig.
 * Performance: Shared data only; one compile per rig profile, never per entity.
 * Limitations: Stage 1 stores core rig/animation data and visual definition
 * arrays; population rendering consumes the visual arrays in Stage 2.
 */
class MultiMeshAnimatorRig : public Resource {
	GDCLASS(MultiMeshAnimatorRig, Resource);
	friend class MultiMeshAnimator3D;
	friend class MultiMeshAnimatorRenderer;

public:
	/** Immutable shared visual part definition compiled from mesh_parts. */
	struct MeshPart {
		StringName name;
		Ref<Mesh> mesh;
		Ref<Material> material; ///< Active material captured from the template; null resolves mesh surface material.
		Transform3D local_transform; ///< Part transform relative to the entity/skeleton root.
		int cast_shadows = 1; ///< GeometryInstance3D shadow-casting setting.
	};

private:
	String profile_id;
	String vat_asset_path;
	String sat_asset_path;
	String temporal_sat_asset_path;
	PackedStringArray bone_names;
	PackedInt32Array bone_parents;
	PackedFloat32Array rest_pose;
	PackedFloat32Array bind_pose;
	Ref<Skin> skin;
	Array mesh_parts;
	Array attachment_definitions;
	LocalVector<MeshPart> compiled_mesh_parts;

	bool compiled = false;
	bool valid = false;
	String validation_error;
	Ref<BoneVAT::BoneVatAsset> vat_asset;
	String skeleton_signature;

	void _invalidate_compilation();
	bool _validate_rig_data(String &r_error) const;
	bool _validate_vat_asset(String &r_error);
	void _write_skeleton_signature();

protected:
	static void _bind_methods();

public:
	MultiMeshAnimatorRig();

	void set_profile_id(const String &p_profile_id);
	String get_profile_id() const { return profile_id; }

	void set_vat_asset_path(const String &p_path);
	String get_vat_asset_path() const { return vat_asset_path; }

	void set_sat_asset_path(const String &p_path);
	String get_sat_asset_path() const { return sat_asset_path; }

	void set_temporal_sat_asset_path(const String &p_path);
	String get_temporal_sat_asset_path() const { return temporal_sat_asset_path; }

	void set_bone_names(const PackedStringArray &p_names);
	PackedStringArray get_bone_names() const { return bone_names; }

	void set_bone_parents(const PackedInt32Array &p_parents);
	PackedInt32Array get_bone_parents() const { return bone_parents; }

	void set_rest_pose(const PackedFloat32Array &p_rest_pose);
	PackedFloat32Array get_rest_pose() const { return rest_pose; }

	void set_bind_pose(const PackedFloat32Array &p_bind_pose);
	PackedFloat32Array get_bind_pose() const { return bind_pose; }

	void set_skin(const Ref<Skin> &p_skin);
	Ref<Skin> get_skin() const { return skin; }

	void set_mesh_parts(const Array &p_parts);
	Array get_mesh_parts() const { return mesh_parts; }

	void set_attachment_definitions(const Array &p_definitions);
	Array get_attachment_definitions() const { return attachment_definitions; }

	const LocalVector<MeshPart> &get_compiled_mesh_parts() const { return compiled_mesh_parts; }
	int get_mesh_part_count() const { return int(compiled_mesh_parts.size()); }

	// Internal immutable data accessors for renderer/palette builders (not script-bound).
	const Ref<BoneVAT::BoneVatAsset> &get_vat_asset_data() const { return vat_asset; }
	const PackedInt32Array &get_bone_parents_data() const { return bone_parents; }
	const PackedFloat32Array &get_rest_pose_data() const { return rest_pose; }
	const PackedFloat32Array &get_bind_pose_data() const { return bind_pose; }

	/**
	 * Captures skinned MeshInstance3D body parts from a template skeleton tree.
	 * Purpose: Records shared mesh/material/local-transform/shadow definitions
	 * once on the rig instead of instantiating per-entity scene nodes.
	 * Parameters: p_skeleton - template skeleton containing skinned mesh parts.
	 * Returns: Number of captured skinned mesh parts.
	 * Side effects: Replaces mesh_parts/compiled_mesh_parts and invalidates
	 * compiled validation until compile() runs again.
	 * Thread safety: Main thread only.
	 * Limitations: Captures skinned parts only; rigid props/attachments are a
	 * separate plan stage.
	 */
	int capture_mesh_parts_from_skeleton(const Skeleton3D *p_skeleton);

	/**
	 * Captures immutable rig arrays from a conventional template skeleton/skin.
	 * Purpose: Converts a stock Skeleton3D and its Skin binding into shared rig
	 * data without retaining the scene nodes in every entity.
	 * Parameters: p_skeleton - template skeleton; p_skin - matching skin whose
	 * bind poses cover every bone; p_vat_asset_path - external .bvat.json path.
	 * Returns: true when arrays were captured and compile() validated them.
	 * Side effects: Replaces rig data and compiled cache; reports validation
	 * errors through get_validation_error().
	 * Thread safety: Main thread only.
	 * Limitations: Requires one non-null skin with one bind per bone and at
	 * most GDR::ANIMATION_MAX_BONES (64) bones.
	 */
	bool capture_from_skeleton(const Skeleton3D *p_skeleton, const Ref<Skin> &p_skin, const String &p_vat_asset_path);

	/**
	 * Validates rig data and loads/caches the external VAT asset if configured.
	 * Purpose: Performs one-time shared rig compile; logs the first error reason.
	 * Parameters: None.
	 * Returns: true when the rig is valid and usable by population entities.
	 * Side effects: Updates compiled/valid/error state and holds a Ref to the
	 * shared cached VAT asset.
	 * Thread safety: Main thread only.
	 * Performance: O(bone count + VAT asset cache lookup); once per rig profile.
	 * Limitations: External baking remains external; atlas/DDS payload validation
	 * is delegated to the existing BoneVAT loader.
	 */
	bool compile();

	bool is_compiled() const { return compiled; }
	bool is_valid() const { return valid; }
	String get_validation_error() const { return validation_error; }
	String get_skeleton_signature() const { return skeleton_signature; }

	int get_bone_count() const { return int(bone_parents.size()); }
	int get_animation_count() const;
	StringName get_animation_name(int p_animation_id) const;
	int find_animation(const StringName &p_name) const;
	double get_animation_duration(int p_animation_id) const;
	bool is_animation_looping(int p_animation_id) const;
	float get_animation_sample_rate(int p_animation_id) const;

	virtual void reset_state() override;
};
