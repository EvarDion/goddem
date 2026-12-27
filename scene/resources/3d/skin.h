/**************************************************************************/
/*  skin.h                                                                */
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

#include "core/io/resource.h"

class Skin : public Resource {
	GDCLASS(Skin, Resource)

	struct Bind {
		int bone = -1;
		StringName name;
	};

	// Authoritative bind poses in SoA form (component-major, matching
	// GPI::TransformBatchView): bind_pose_soa[c][i] is component c of bind i.
	// Keeping poses out of Bind removes a 48-byte AoS copy per bind and lets
	// skin writes feed GPI compose_affines directly.
public:
	// Row-major 3x4 affine components of a bind pose stored in bind_pose_soa.
	enum BindPoseComponent {
		BIND_M00,
		BIND_M01,
		BIND_M02,
		BIND_TX,
		BIND_M10,
		BIND_M11,
		BIND_M12,
		BIND_TY,
		BIND_M20,
		BIND_M21,
		BIND_M22,
		BIND_TZ,
		BIND_POSE_COMPONENT_COUNT,
	};

	Vector<Bind> binds;
	Vector<float> bind_pose_soa[BIND_POSE_COMPONENT_COUNT];

	Bind *binds_ptr = nullptr;
	int bind_count = 0;

protected:
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_ret) const;
	void _get_property_list(List<PropertyInfo> *p_list) const;

	virtual void reset_state() override;
	static void _bind_methods();

public:
	void set_bind_count(int p_size);
	inline int get_bind_count() const { return bind_count; }

	void add_bind(int p_bone, const Transform3D &p_pose);
	void add_named_bind(const String &p_name, const Transform3D &p_pose);

	void set_bind_bone(int p_index, int p_bone);
	void set_bind_pose(int p_index, const Transform3D &p_pose);
	void set_bind_name(int p_index, const StringName &p_name);

	inline int get_bind_bone(int p_index) const {
		ERR_FAIL_INDEX_V(p_index, bind_count, -1);
		return binds_ptr[p_index].bone;
	}

	inline StringName get_bind_name(int p_index) const {
		ERR_FAIL_INDEX_V(p_index, bind_count, StringName());
		return binds_ptr[p_index].name;
	}

	inline Transform3D get_bind_pose(int p_index) const {
		ERR_FAIL_INDEX_V(p_index, bind_count, Transform3D());
		Transform3D t;
		t.basis.rows[0][0] = bind_pose_soa[BIND_M00][p_index];
		t.basis.rows[0][1] = bind_pose_soa[BIND_M01][p_index];
		t.basis.rows[0][2] = bind_pose_soa[BIND_M02][p_index];
		t.origin.x = bind_pose_soa[BIND_TX][p_index];
		t.basis.rows[1][0] = bind_pose_soa[BIND_M10][p_index];
		t.basis.rows[1][1] = bind_pose_soa[BIND_M11][p_index];
		t.basis.rows[1][2] = bind_pose_soa[BIND_M12][p_index];
		t.origin.y = bind_pose_soa[BIND_TY][p_index];
		t.basis.rows[2][0] = bind_pose_soa[BIND_M20][p_index];
		t.basis.rows[2][1] = bind_pose_soa[BIND_M21][p_index];
		t.basis.rows[2][2] = bind_pose_soa[BIND_M22][p_index];
		t.origin.z = bind_pose_soa[BIND_TZ][p_index];
		return t;
	}

	/// Returns the component-major array for p_component (BindPoseComponent)
	/// with bind_count entries; used by batched skin composition (GPI).
	_FORCE_INLINE_ const float *get_bind_pose_soa_ptr(int p_component) const {
		return bind_pose_soa[p_component].ptr();
	}

	void clear_binds();

	Skin();
};
