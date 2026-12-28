/**************************************************************************/
/*  multimesh_animator_rig.cpp                                            */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator shared rig resource.                */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/resources/3d/multimesh_animator_rig.h"

#include "core/goddem/gdr/gdr.h"
#include "core/object/class_db.h"
#include "scene/3d/bone_attachment_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"

namespace {

void _collect_skinned_meshes(Node *p_node, LocalVector<MeshInstance3D *> &r_meshes) {
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *child = p_node->get_child(i);
		MeshInstance3D *mesh_instance = Object::cast_to<MeshInstance3D>(child);
		if (mesh_instance != nullptr && mesh_instance->get_mesh().is_valid() && mesh_instance->get_skin().is_valid()) {
			r_meshes.push_back(mesh_instance);
		}
		_collect_skinned_meshes(child, r_meshes);
	}
}

void _collect_bone_attachments(Node *p_node, LocalVector<BoneAttachment3D *> &r_attachments) {
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *child = p_node->get_child(i);
		BoneAttachment3D *attachment = Object::cast_to<BoneAttachment3D>(child);
		if (attachment != nullptr) {
			r_attachments.push_back(attachment);
		}
		_collect_bone_attachments(child, r_attachments);
	}
}

void _collect_rigid_meshes(Node *p_node, LocalVector<MeshInstance3D *> &r_meshes) {
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *child = p_node->get_child(i);
		if (Object::cast_to<BoneAttachment3D>(child) != nullptr) {
			// Nested attachments bind to their own bone and are collected separately.
			continue;
		}
		MeshInstance3D *mesh_instance = Object::cast_to<MeshInstance3D>(child);
		if (mesh_instance != nullptr && mesh_instance->get_mesh().is_valid() && mesh_instance->get_skin().is_null()) {
			r_meshes.push_back(mesh_instance);
		}
		_collect_rigid_meshes(child, r_meshes);
	}
}

Transform3D _local_transform_to_ancestor(const Node3D *p_node, const Node *p_ancestor) {
	Transform3D local;
	const Node *current = p_node;
	while (current != nullptr && current != p_ancestor) {
		const Node3D *node_3d = Object::cast_to<Node3D>(current);
		if (node_3d != nullptr) {
			local = node_3d->get_transform() * local;
		}
		current = current->get_parent();
	}
	if (current != p_ancestor) {
		return Transform3D();
	}
	return local;
}

constexpr int RIG_MAX_BONES = int(GDR::ANIMATION_MAX_BONES);

String _rig_error(const String &p_message) {
	return p_message;
}

bool _resolve_unique_skin_binds(const Skeleton3D *p_skeleton, const Ref<Skin> &p_skin, Vector<int> &r_bind_for_bone, String &r_error) {
	const int bone_count = p_skeleton->get_bone_count();
	if (p_skin.is_null()) {
		r_error = "skin is null";
		return false;
	}
	if (p_skin->get_bind_count() != bone_count) {
		r_error = vformat("skin bind count %d does not match bone count %d", p_skin->get_bind_count(), bone_count);
		return false;
	}
	r_bind_for_bone.resize(bone_count);
	for (int i = 0; i < bone_count; i++) {
		r_bind_for_bone.set(i, -1);
	}
	for (int i = 0; i < p_skin->get_bind_count(); i++) {
		const int bind_bone = p_skin->get_bind_bone(i);
		const StringName bind_name = p_skin->get_bind_name(i);
		int resolved_bone = -1;
		if (bind_name != StringName()) {
			for (int b = 0; b < bone_count; b++) {
				if (p_skeleton->get_bone_name(b) == String(bind_name)) {
					resolved_bone = b;
					break;
				}
			}
		} else if (bind_bone >= 0 && bind_bone < bone_count) {
			resolved_bone = bind_bone;
		}
		if (resolved_bone < 0) {
			r_error = vformat("skin bind %d does not resolve to a skeleton bone", i);
			return false;
		}
		if (r_bind_for_bone[resolved_bone] >= 0) {
			r_error = vformat("skin has duplicate bind for bone %d", resolved_bone);
			return false;
		}
		r_bind_for_bone.set(resolved_bone, i);
	}
	for (int b = 0; b < bone_count; b++) {
		if (r_bind_for_bone[b] < 0) {
			r_error = vformat("skin has no bind for bone %d", b);
			return false;
		}
	}
	return true;
}

void _write_local_pose_from_rest(const Transform3D &p_rest, float *r_out) {
	const Quaternion q = p_rest.basis.get_rotation_quaternion();
	const Vector3 s = p_rest.basis.get_scale();
	r_out[0] = p_rest.origin.x;
	r_out[1] = p_rest.origin.y;
	r_out[2] = p_rest.origin.z;
	r_out[3] = q.x;
	r_out[4] = q.y;
	r_out[5] = q.z;
	r_out[6] = q.w;
	r_out[7] = s.x;
	r_out[8] = s.y;
	r_out[9] = s.z;
}

void _write_affine_from_transform(const Transform3D &p_transform, float *r_out) {
	r_out[0] = p_transform.basis.rows[0][0];
	r_out[1] = p_transform.basis.rows[0][1];
	r_out[2] = p_transform.basis.rows[0][2];
	r_out[3] = p_transform.origin.x;
	r_out[4] = p_transform.basis.rows[1][0];
	r_out[5] = p_transform.basis.rows[1][1];
	r_out[6] = p_transform.basis.rows[1][2];
	r_out[7] = p_transform.origin.y;
	r_out[8] = p_transform.basis.rows[2][0];
	r_out[9] = p_transform.basis.rows[2][1];
	r_out[10] = p_transform.basis.rows[2][2];
	r_out[11] = p_transform.origin.z;
}

bool _has_parent_cycle(const PackedInt32Array &p_parents) {
	const int bone_count = p_parents.size();
	for (int start = 0; start < bone_count; start++) {
		int current = start;
		for (int guard = 0; guard <= bone_count; guard++) {
			if (current < 0 || current >= bone_count) {
				break;
			}
			if (current == start && guard > 0) {
				return true;
			}
			current = p_parents[current];
		}
	}
	return false;
}

} // namespace

MultiMeshAnimatorRig::MultiMeshAnimatorRig() {
	validation_error = "not compiled";
}

void MultiMeshAnimatorRig::_invalidate_compilation() {
	compiled = false;
	valid = false;
	validation_error = "not compiled";
	vat_asset.unref();
	skeleton_signature = String();
	compiled_mesh_parts.clear();
	compiled_attachment_parts.clear();
}

void MultiMeshAnimatorRig::set_profile_id(const String &p_profile_id) {
	if (profile_id == p_profile_id) {
		return;
	}
	profile_id = p_profile_id;
}

void MultiMeshAnimatorRig::set_vat_asset_path(const String &p_path) {
	if (vat_asset_path == p_path) {
		return;
	}
	vat_asset_path = p_path;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_sat_asset_path(const String &p_path) {
	sat_asset_path = p_path;
}

void MultiMeshAnimatorRig::set_temporal_sat_asset_path(const String &p_path) {
	temporal_sat_asset_path = p_path;
}

void MultiMeshAnimatorRig::set_bone_names(const PackedStringArray &p_names) {
	bone_names = p_names;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_bone_parents(const PackedInt32Array &p_parents) {
	bone_parents = p_parents;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_rest_pose(const PackedFloat32Array &p_rest_pose) {
	rest_pose = p_rest_pose;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_bind_pose(const PackedFloat32Array &p_bind_pose) {
	bind_pose = p_bind_pose;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_skin(const Ref<Skin> &p_skin) {
	if (skin == p_skin) {
		return;
	}
	skin = p_skin;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_mesh_parts(const Array &p_parts) {
	if (mesh_parts == p_parts) {
		return;
	}
	mesh_parts = p_parts;
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::set_attachment_definitions(const Array &p_definitions) {
	if (attachment_definitions == p_definitions) {
		return;
	}
	attachment_definitions = p_definitions;
	_invalidate_compilation();
}

bool MultiMeshAnimatorRig::_validate_rig_data(String &r_error) const {
	const int bone_count = int(bone_parents.size());
	if (bone_names.size() != bone_count || rest_pose.size() != bone_count * 10 || bind_pose.size() != bone_count * 12) {
		r_error = vformat("rig array sizes do not match bone count %d (names=%d parents=%d rest=%d bind=%d)",
				bone_count, int(bone_names.size()), int(bone_parents.size()), int(rest_pose.size()), int(bind_pose.size()));
		return false;
	}
	if (bone_count > RIG_MAX_BONES) {
		r_error = vformat("bone count %d exceeds GPU animation limit %d", bone_count, RIG_MAX_BONES);
		return false;
	}
	for (int i = 0; i < bone_count; i++) {
		const int parent = bone_parents[i];
		if (parent < -1 || parent >= bone_count) {
			r_error = vformat("bone %d parent %d is out of range", i, parent);
			return false;
		}
		if (parent == i) {
			r_error = vformat("bone %d is its own parent", i);
			return false;
		}
	}
	if (_has_parent_cycle(bone_parents)) {
		r_error = "bone parent graph contains a cycle";
		return false;
	}
	if (skin.is_valid() && skin->get_bind_count() != bone_count) {
		r_error = vformat("skin bind count %d does not match bone count %d", skin->get_bind_count(), bone_count);
		return false;
	}
	if (bone_count == 0 && !vat_asset_path.is_empty()) {
		r_error = "VAT asset path requires at least one bone";
		return false;
	}
	return true;
}

void MultiMeshAnimatorRig::_write_skeleton_signature() {
	const int bone_count = bone_names.size();
	Vector<String> names;
	Vector<int> parents;
	names.resize(bone_count);
	parents.resize(bone_count);
	for (int i = 0; i < bone_count; i++) {
		names.set(i, bone_names[i]);
		parents.set(i, bone_parents[i]);
	}
	skeleton_signature = BoneVAT::compute_compatibility_signature(names, parents);
}

bool MultiMeshAnimatorRig::_validate_vat_asset(String &r_error) {
	if (vat_asset_path.is_empty()) {
		vat_asset.unref();
		return true;
	}
	Ref<BoneVAT::BoneVatAsset> loaded = BoneVAT::load_asset(vat_asset_path, r_error);
	if (loaded.is_null()) {
		if (r_error.is_empty()) {
			r_error = vformat("failed to load VAT asset '%s'", vat_asset_path);
		}
		return false;
	}
	const int bone_count = int(bone_parents.size());
	if (loaded->bone_count != bone_count) {
		r_error = vformat("VAT asset bone count %d does not match rig bone count %d", loaded->bone_count, bone_count);
		return false;
	}
	if (loaded->skeleton_signature != skeleton_signature) {
		r_error = "VAT asset skeleton signature does not match rig hierarchy";
		return false;
	}
	vat_asset = loaded;
	return true;
}

bool MultiMeshAnimatorRig::_parse_attachment_parts(String &r_error) {
	const int bone_count = int(bone_parents.size());
	for (int i = 0; i < attachment_definitions.size(); i++) {
		if (attachment_definitions[i].get_type() != Variant::DICTIONARY) {
			r_error = vformat("attachment_definitions[%d] is not a Dictionary", i);
			return false;
		}
		const Dictionary definition = attachment_definitions[i];
		AttachmentPart part;
		part.name = StringName(String(definition.get("name", "")));
		part.bone_name = StringName(String(definition.get("bone_name", "")));
		part.bone_index = int(definition.get("bone_index", -1));
		if (part.bone_index < 0 && part.bone_name != StringName()) {
			for (int b = 0; b < bone_count; b++) {
				if (bone_names[b] == String(part.bone_name)) {
					part.bone_index = b;
					break;
				}
			}
		}
		if (part.bone_index < 0 || part.bone_index >= bone_count) {
			r_error = vformat("attachment_definitions[%d] ('%s') has invalid bone index %d / bone name '%s'",
					i, String(part.name), part.bone_index, String(part.bone_name));
			return false;
		}
		part.mesh = definition.get("mesh", Ref<Mesh>());
		if (part.mesh.is_null()) {
			r_error = vformat("attachment_definitions[%d] ('%s') has no mesh", i, String(part.name));
			return false;
		}
		part.material = definition.get("material", Ref<Material>());
		part.local_transform = definition.get("local_transform", Transform3D());
		part.cast_shadows = int(definition.get("cast_shadows", 1));
		compiled_attachment_parts.push_back(part);
	}
	return true;
}

bool MultiMeshAnimatorRig::compile() {
	if (compiled) {
		return valid;
	}
	compiled = true;
	valid = false;
	validation_error.clear();
	vat_asset.unref();
	skeleton_signature = String();
	compiled_mesh_parts.clear();
	compiled_attachment_parts.clear();

	String error;
	if (!_validate_rig_data(error)) {
		validation_error = error;
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}
	for (int i = 0; i < mesh_parts.size(); i++) {
		if (mesh_parts[i].get_type() != Variant::DICTIONARY) {
			validation_error = vformat("mesh_parts[%d] is not a Dictionary", i);
			ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
			return false;
		}
		const Dictionary part_dict = mesh_parts[i];
		Ref<Mesh> part_mesh = part_dict.get("mesh", Ref<Mesh>());
		if (part_mesh.is_null()) {
			validation_error = vformat("mesh_parts[%d] has no mesh", i);
			ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
			return false;
		}
		MeshPart part;
		part.name = StringName(String(part_dict.get("name", "")));
		part.mesh = part_mesh;
		part.material = part_dict.get("material", Ref<Material>());
		part.local_transform = part_dict.get("local_transform", Transform3D());
		part.cast_shadows = int(part_dict.get("cast_shadows", 1));
		compiled_mesh_parts.push_back(part);
	}
	if (!_parse_attachment_parts(error)) {
		validation_error = error;
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}
	_write_skeleton_signature();
	if (!_validate_vat_asset(error)) {
		validation_error = error;
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}
	valid = true;
	return true;
}

int MultiMeshAnimatorRig::capture_mesh_parts_from_skeleton(const Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return 0;
	}
	LocalVector<MeshInstance3D *> meshes;
	_collect_skinned_meshes(const_cast<Skeleton3D *>(p_skeleton), meshes);
	Array parts;
	for (uint32_t i = 0; i < meshes.size(); i++) {
		MeshInstance3D *mesh_instance = meshes[i];
		Dictionary part_dict;
		part_dict["name"] = String(mesh_instance->get_name());
		part_dict["mesh"] = mesh_instance->get_mesh();
		part_dict["material"] = mesh_instance->get_active_material(0);
		part_dict["local_transform"] = _local_transform_to_ancestor(mesh_instance, p_skeleton);
		part_dict["cast_shadows"] = int(mesh_instance->get_cast_shadows_setting());
		parts.push_back(part_dict);
	}
	mesh_parts = parts;
	_invalidate_compilation();
	return int(meshes.size());
}

int MultiMeshAnimatorRig::capture_attachments_from_skeleton(const Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return 0;
	}
	LocalVector<BoneAttachment3D *> attachments;
	_collect_bone_attachments(const_cast<Skeleton3D *>(p_skeleton), attachments);
	Array definitions;
	for (uint32_t a = 0; a < attachments.size(); a++) {
		BoneAttachment3D *attachment = attachments[a];
		if (attachment->get_use_external_skeleton()) {
			WARN_PRINT(vformat("MultiMeshAnimatorRig: skipping external-skeleton BoneAttachment3D '%s' during capture.", String(attachment->get_name())));
			continue;
		}
		int bone_index = attachment->get_bone_idx();
		const String bone_name = attachment->get_bone_name();
		if (bone_index < 0 || bone_index >= p_skeleton->get_bone_count()) {
			bone_index = p_skeleton->find_bone(bone_name);
		}
		LocalVector<MeshInstance3D *> meshes;
		_collect_rigid_meshes(attachment, meshes);
		for (uint32_t m = 0; m < meshes.size(); m++) {
			MeshInstance3D *mesh_instance = meshes[m];
			Dictionary definition;
			definition["name"] = String(mesh_instance->get_name());
			definition["bone_name"] = bone_name;
			definition["bone_index"] = bone_index;
			definition["mesh"] = mesh_instance->get_mesh();
			definition["material"] = mesh_instance->get_active_material(0);
			definition["local_transform"] = _local_transform_to_ancestor(mesh_instance, attachment);
			definition["cast_shadows"] = int(mesh_instance->get_cast_shadows_setting());
			definitions.push_back(definition);
		}
	}
	attachment_definitions = definitions;
	_invalidate_compilation();
	return int(definitions.size());
}

bool MultiMeshAnimatorRig::capture_from_skeleton(const Skeleton3D *p_skeleton, const Ref<Skin> &p_skin, const String &p_vat_asset_path) {
	if (p_skeleton == nullptr) {
		validation_error = "skeleton is null";
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}
	const int bone_count = p_skeleton->get_bone_count();
	if (bone_count <= 0 || bone_count > RIG_MAX_BONES) {
		validation_error = vformat("skeleton bone count %d is unsupported (must be 1..%d)", bone_count, RIG_MAX_BONES);
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}
	Vector<int> bind_for_bone;
	String error;
	if (!_resolve_unique_skin_binds(p_skeleton, p_skin, bind_for_bone, error)) {
		validation_error = error;
		ERR_PRINT(vformat("MultiMeshAnimatorRig: %s", validation_error));
		return false;
	}

	PackedStringArray names;
	PackedInt32Array parents;
	PackedFloat32Array rest;
	PackedFloat32Array bind;
	names.resize(bone_count);
	parents.resize(bone_count);
	rest.resize(bone_count * 10);
	bind.resize(bone_count * 12);
	for (int b = 0; b < bone_count; b++) {
		names.set(b, p_skeleton->get_bone_name(b));
		parents.set(b, p_skeleton->get_bone_parent(b));
		_write_local_pose_from_rest(p_skeleton->get_bone_rest(b), rest.ptrw() + b * 10);
		const Transform3D bind_transform = p_skin->get_bind_pose(bind_for_bone[b]);
		_write_affine_from_transform(bind_transform, bind.ptrw() + b * 12);
	}
	bone_names = names;
	bone_parents = parents;
	rest_pose = rest;
	bind_pose = bind;
	skin = p_skin;
	vat_asset_path = p_vat_asset_path;
	capture_mesh_parts_from_skeleton(p_skeleton);
	capture_attachments_from_skeleton(p_skeleton);
	_invalidate_compilation();
	return compile();
}

StringName MultiMeshAnimatorRig::get_attachment_name(int p_attachment_index) const {
	if (p_attachment_index < 0 || p_attachment_index >= int(compiled_attachment_parts.size())) {
		return StringName();
	}
	return compiled_attachment_parts[p_attachment_index].name;
}

int MultiMeshAnimatorRig::get_animation_count() const {
	if (!compiled || vat_asset.is_null()) {
		return 0;
	}
	return vat_asset->clips.size();
}

StringName MultiMeshAnimatorRig::get_animation_name(int p_animation_id) const {
	if (!compiled || vat_asset.is_null() || p_animation_id < 0 || p_animation_id >= vat_asset->clips.size()) {
		return StringName();
	}
	return vat_asset->clips[p_animation_id].name;
}

int MultiMeshAnimatorRig::find_animation(const StringName &p_name) const {
	if (!compiled || vat_asset.is_null()) {
		return -1;
	}
	return vat_asset->find_clip(p_name);
}

double MultiMeshAnimatorRig::get_animation_duration(int p_animation_id) const {
	if (!compiled || vat_asset.is_null() || p_animation_id < 0 || p_animation_id >= vat_asset->clips.size()) {
		return 0.0;
	}
	return vat_asset->clips[p_animation_id].duration;
}

bool MultiMeshAnimatorRig::is_animation_looping(int p_animation_id) const {
	if (!compiled || vat_asset.is_null() || p_animation_id < 0 || p_animation_id >= vat_asset->clips.size()) {
		return false;
	}
	return vat_asset->clips[p_animation_id].looping;
}

float MultiMeshAnimatorRig::get_animation_sample_rate(int p_animation_id) const {
	if (!compiled || vat_asset.is_null() || p_animation_id < 0 || p_animation_id >= vat_asset->clips.size()) {
		return 0.0f;
	}
	return float(vat_asset->clips[p_animation_id].sample_rate);
}

void MultiMeshAnimatorRig::reset_state() {
	profile_id = String();
	vat_asset_path = String();
	sat_asset_path = String();
	temporal_sat_asset_path = String();
	bone_names.clear();
	bone_parents.clear();
	rest_pose.clear();
	bind_pose.clear();
	skin.unref();
	mesh_parts.clear();
	attachment_definitions.clear();
	compiled_mesh_parts.clear();
	compiled_attachment_parts.clear();
	_invalidate_compilation();
}

void MultiMeshAnimatorRig::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_profile_id", "profile_id"), &MultiMeshAnimatorRig::set_profile_id);
	ClassDB::bind_method(D_METHOD("get_profile_id"), &MultiMeshAnimatorRig::get_profile_id);
	ClassDB::bind_method(D_METHOD("set_vat_asset_path", "path"), &MultiMeshAnimatorRig::set_vat_asset_path);
	ClassDB::bind_method(D_METHOD("get_vat_asset_path"), &MultiMeshAnimatorRig::get_vat_asset_path);
	ClassDB::bind_method(D_METHOD("set_sat_asset_path", "path"), &MultiMeshAnimatorRig::set_sat_asset_path);
	ClassDB::bind_method(D_METHOD("get_sat_asset_path"), &MultiMeshAnimatorRig::get_sat_asset_path);
	ClassDB::bind_method(D_METHOD("set_temporal_sat_asset_path", "path"), &MultiMeshAnimatorRig::set_temporal_sat_asset_path);
	ClassDB::bind_method(D_METHOD("get_temporal_sat_asset_path"), &MultiMeshAnimatorRig::get_temporal_sat_asset_path);
	ClassDB::bind_method(D_METHOD("set_bone_names", "bone_names"), &MultiMeshAnimatorRig::set_bone_names);
	ClassDB::bind_method(D_METHOD("get_bone_names"), &MultiMeshAnimatorRig::get_bone_names);
	ClassDB::bind_method(D_METHOD("set_bone_parents", "bone_parents"), &MultiMeshAnimatorRig::set_bone_parents);
	ClassDB::bind_method(D_METHOD("get_bone_parents"), &MultiMeshAnimatorRig::get_bone_parents);
	ClassDB::bind_method(D_METHOD("set_rest_pose", "rest_pose"), &MultiMeshAnimatorRig::set_rest_pose);
	ClassDB::bind_method(D_METHOD("get_rest_pose"), &MultiMeshAnimatorRig::get_rest_pose);
	ClassDB::bind_method(D_METHOD("set_bind_pose", "bind_pose"), &MultiMeshAnimatorRig::set_bind_pose);
	ClassDB::bind_method(D_METHOD("get_bind_pose"), &MultiMeshAnimatorRig::get_bind_pose);
	ClassDB::bind_method(D_METHOD("set_skin", "skin"), &MultiMeshAnimatorRig::set_skin);
	ClassDB::bind_method(D_METHOD("get_skin"), &MultiMeshAnimatorRig::get_skin);
	ClassDB::bind_method(D_METHOD("set_mesh_parts", "parts"), &MultiMeshAnimatorRig::set_mesh_parts);
	ClassDB::bind_method(D_METHOD("get_mesh_parts"), &MultiMeshAnimatorRig::get_mesh_parts);
	ClassDB::bind_method(D_METHOD("set_attachment_definitions", "definitions"), &MultiMeshAnimatorRig::set_attachment_definitions);
	ClassDB::bind_method(D_METHOD("get_attachment_definitions"), &MultiMeshAnimatorRig::get_attachment_definitions);
	ClassDB::bind_method(D_METHOD("capture_mesh_parts_from_skeleton", "skeleton"), &MultiMeshAnimatorRig::capture_mesh_parts_from_skeleton);
	ClassDB::bind_method(D_METHOD("capture_attachments_from_skeleton", "skeleton"), &MultiMeshAnimatorRig::capture_attachments_from_skeleton);
	ClassDB::bind_method(D_METHOD("capture_from_skeleton", "skeleton", "skin", "vat_asset_path"), &MultiMeshAnimatorRig::capture_from_skeleton);
	ClassDB::bind_method(D_METHOD("compile"), &MultiMeshAnimatorRig::compile);
	ClassDB::bind_method(D_METHOD("is_compiled"), &MultiMeshAnimatorRig::is_compiled);
	ClassDB::bind_method(D_METHOD("is_valid"), &MultiMeshAnimatorRig::is_valid);
	ClassDB::bind_method(D_METHOD("get_validation_error"), &MultiMeshAnimatorRig::get_validation_error);
	ClassDB::bind_method(D_METHOD("get_skeleton_signature"), &MultiMeshAnimatorRig::get_skeleton_signature);
	ClassDB::bind_method(D_METHOD("get_bone_count"), &MultiMeshAnimatorRig::get_bone_count);
	ClassDB::bind_method(D_METHOD("get_mesh_part_count"), &MultiMeshAnimatorRig::get_mesh_part_count);
	ClassDB::bind_method(D_METHOD("get_attachment_count"), &MultiMeshAnimatorRig::get_attachment_count);
	ClassDB::bind_method(D_METHOD("get_attachment_name", "attachment_index"), &MultiMeshAnimatorRig::get_attachment_name);
	ClassDB::bind_method(D_METHOD("get_animation_count"), &MultiMeshAnimatorRig::get_animation_count);
	ClassDB::bind_method(D_METHOD("get_animation_name", "animation_id"), &MultiMeshAnimatorRig::get_animation_name);
	ClassDB::bind_method(D_METHOD("find_animation", "name"), &MultiMeshAnimatorRig::find_animation);
	ClassDB::bind_method(D_METHOD("get_animation_duration", "animation_id"), &MultiMeshAnimatorRig::get_animation_duration);
	ClassDB::bind_method(D_METHOD("is_animation_looping", "animation_id"), &MultiMeshAnimatorRig::is_animation_looping);
	ClassDB::bind_method(D_METHOD("get_animation_sample_rate", "animation_id"), &MultiMeshAnimatorRig::get_animation_sample_rate);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "profile_id"), "set_profile_id", "get_profile_id");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "vat_asset_path", PROPERTY_HINT_FILE, "*.json"), "set_vat_asset_path", "get_vat_asset_path");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "sat_asset_path", PROPERTY_HINT_FILE, "*.json"), "set_sat_asset_path", "get_sat_asset_path");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "temporal_sat_asset_path", PROPERTY_HINT_FILE, "*.json"), "set_temporal_sat_asset_path", "get_temporal_sat_asset_path");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "bone_names"), "set_bone_names", "get_bone_names");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "bone_parents"), "set_bone_parents", "get_bone_parents");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "rest_pose"), "set_rest_pose", "get_rest_pose");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "bind_pose"), "set_bind_pose", "get_bind_pose");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "skin", PROPERTY_HINT_RESOURCE_TYPE, "Skin"), "set_skin", "get_skin");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "mesh_parts"), "set_mesh_parts", "get_mesh_parts");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "attachment_definitions"), "set_attachment_definitions", "get_attachment_definitions");
}
