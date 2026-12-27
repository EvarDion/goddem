/**************************************************************************/
/*  test_goddem_scene_fast.cpp                                            */
/**************************************************************************/
/* Project Goddem - tests for skeleton and animation fork fast paths.      */
/**************************************************************************/

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_goddem_scene_fast)

#ifndef _3D_DISABLED

#include "scene/3d/skeleton_3d.h"
#include "scene/resources/animation.h"

TEST_CASE("[GoddemCore] Skeleton3D batched pose updates and global-pose fast path") {
	Skeleton3D *skeleton = memnew(Skeleton3D);
	skeleton->add_bone("root");
	skeleton->add_bone("child");
	skeleton->set_bone_rest(0, Transform3D());
	skeleton->set_bone_rest(1, Transform3D());
	skeleton->set_bone_parent(1, 0);

	const Vector3 root_position(1.0f, 2.0f, 3.0f);
	const Quaternion root_rotation(Vector3(0.0f, 1.0f, 0.0f), Math::PI * 0.5f);
	const Vector3 root_scale(2.0f, 3.0f, 4.0f);
	const Vector3 child_position(0.0f, 1.0f, 0.0f);

	Skeleton3D::BonePoseUpdate updates[3];
	updates[0].bone = 0;
	updates[0].position = root_position;
	updates[0].rotation = root_rotation;
	updates[0].scale = root_scale;
	updates[0].components_mask = 0x7;
	updates[1].bone = 1;
	updates[1].position = child_position;
	updates[1].components_mask = 0x1;
	updates[2].bone = 99;
	updates[2].components_mask = 0x7;

	ERR_PRINT_OFF;
	skeleton->apply_bone_pose_updates(updates, 3);
	ERR_PRINT_ON;

	CHECK(skeleton->get_bone_pose_position(0).is_equal_approx(root_position));
	CHECK(skeleton->get_bone_pose_rotation(0).is_equal_approx(root_rotation));
	CHECK(skeleton->get_bone_pose_scale(0).is_equal_approx(root_scale));
	CHECK(skeleton->get_bone_pose_position(1).is_equal_approx(child_position));
	CHECK(skeleton->get_bone_pose_rotation(1).is_equal_approx(Quaternion()));
	CHECK(skeleton->get_bone_pose_scale(1).is_equal_approx(Vector3(1.0f, 1.0f, 1.0f)));

	// A later update touching only rotation must preserve position and scale.
	Skeleton3D::BonePoseUpdate rotation_only;
	rotation_only.bone = 1;
	rotation_only.rotation = Quaternion(Vector3(1.0f, 0.0f, 0.0f), Math::PI * 0.25f);
	rotation_only.components_mask = 0x2;
	skeleton->apply_bone_pose_updates(&rotation_only, 1);
	CHECK(skeleton->get_bone_pose_position(1).is_equal_approx(child_position));
	CHECK(skeleton->get_bone_pose_rotation(1).is_equal_approx(rotation_only.rotation));
	CHECK(skeleton->get_bone_pose_scale(1).is_equal_approx(Vector3(1.0f, 1.0f, 1.0f)));

	const Transform3D root_global = skeleton->get_bone_global_pose(0);
	const Transform3D child_global = skeleton->get_bone_global_pose(1);
	CHECK(skeleton->get_bone_global_pose_fast(0).is_equal_approx(root_global));
	CHECK(skeleton->get_bone_global_pose_fast(1).is_equal_approx(child_global));

	memdelete(skeleton);
}

TEST_CASE("[GoddemCore] Animation try_*_track_interpolate matches legacy accessors") {
	Ref<Animation> animation;
	animation.instantiate();

	const int position_track = animation->add_track(Animation::TYPE_POSITION_3D);
	const int rotation_track = animation->add_track(Animation::TYPE_ROTATION_3D);
	const int scale_track = animation->add_track(Animation::TYPE_SCALE_3D);
	REQUIRE(position_track >= 0);
	REQUIRE(rotation_track >= 0);
	REQUIRE(scale_track >= 0);

	animation->position_track_insert_key(position_track, 0.0, Vector3(0.0f, 0.0f, 0.0f));
	animation->position_track_insert_key(position_track, 1.0, Vector3(10.0f, 0.0f, 0.0f));
	animation->rotation_track_insert_key(rotation_track, 0.0, Quaternion());
	animation->rotation_track_insert_key(rotation_track, 1.0, Quaternion(Vector3(0.0f, 0.0f, 1.0f), Math::PI * 0.5f));
	animation->scale_track_insert_key(scale_track, 0.0, Vector3(1.0f, 1.0f, 1.0f));
	animation->scale_track_insert_key(scale_track, 1.0, Vector3(3.0f, 5.0f, 7.0f));

	int position_hint = 0;
	int rotation_hint = 0;
	int scale_hint = 0;
	for (double time : { 0.0, 0.1, 0.25, 0.5, 0.75, 0.9, 1.0 }) {
		Vector3 position;
		CHECK(animation->try_position_track_interpolate(position_track, time, &position, false, &position_hint) == OK);
		CHECK(position.is_equal_approx(animation->position_track_interpolate(position_track, time)));
		Quaternion rotation;
		CHECK(animation->try_rotation_track_interpolate(rotation_track, time, &rotation, false, &rotation_hint) == OK);
		CHECK(rotation.is_equal_approx(animation->rotation_track_interpolate(rotation_track, time)));
		Vector3 scale;
		CHECK(animation->try_scale_track_interpolate(scale_track, time, &scale, false, &scale_hint) == OK);
		CHECK(scale.is_equal_approx(animation->scale_track_interpolate(scale_track, time)));
	}

	// Backward sampling must agree with the legacy accessors as well.
	for (double time : { 1.0, 0.8, 0.5, 0.2, 0.0 }) {
		Vector3 position;
		CHECK(animation->try_position_track_interpolate(position_track, time, &position, true, &position_hint) == OK);
		CHECK(position.is_equal_approx(animation->position_track_interpolate(position_track, time, true)));
		Quaternion rotation;
		CHECK(animation->try_rotation_track_interpolate(rotation_track, time, &rotation, true, &rotation_hint) == OK);
		CHECK(rotation.is_equal_approx(animation->rotation_track_interpolate(rotation_track, time, true)));
		Vector3 scale;
		CHECK(animation->try_scale_track_interpolate(scale_track, time, &scale, true, &scale_hint) == OK);
		CHECK(scale.is_equal_approx(animation->scale_track_interpolate(scale_track, time, true)));
	}

	// Wrong track type and out-of-range indices fail cleanly without writing output.
	Vector3 unchanged(9.0f, 9.0f, 9.0f);
	ERR_PRINT_OFF;
	CHECK(animation->try_position_track_interpolate(rotation_track, 0.5, &unchanged) == ERR_INVALID_PARAMETER);
	CHECK(animation->try_position_track_interpolate(999, 0.5, &unchanged) == ERR_INVALID_PARAMETER);
	CHECK(animation->try_rotation_track_interpolate(position_track, 0.5, nullptr) == ERR_INVALID_PARAMETER);
	ERR_PRINT_ON;
	CHECK(unchanged.is_equal_approx(Vector3(9.0f, 9.0f, 9.0f)));
}

#endif // _3D_DISABLED
