#include "dxe/animation.h"

#include <cmath>
#include <numbers>

#include <gtest/gtest.h>

#include "dxe/skeleton.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

constexpr float kPi = std::numbers::pi_v<float>;

void ExpectNear(const Vec3& a, const Vec3& b, float tolerance = 1e-3f)
{
	EXPECT_NEAR(a.x, b.x, tolerance);
	EXPECT_NEAR(a.y, b.y, tolerance);
	EXPECT_NEAR(a.z, b.z, tolerance);
}

// 縦にまっすぐな腕。付け根から 50 ずつの骨が 3 本と、先。
ModelDocument MakeArm()
{
	ModelDocument document;
	document.nodes = {{.name = "shoulder", .translation = {0, 200, 0}},
	                  {.name = "elbow", .parent = 0, .translation = {0, -50, 0}},
	                  {.name = "wrist", .parent = 1, .translation = {0, -50, 0}},
	                  {.name = "finger", .parent = 2, .translation = {0, -50, 0}}};
	return document;
}

// 左右の腕。軸の向きは左右で違う。
ModelDocument MakeBody()
{
	ModelDocument document;
	document.nodes = {
	    {.name = "Hips", .translation = {0, 100, 0}},
	    {.name = "LeftArm", .parent = 0, .translation = {20, 40, 0}, .rotation = FromAxisAngle({0, 0, 1}, -1.2f)},
	    {.name = "LeftHand", .parent = 1, .translation = {0, 30, 0}},
	    {.name = "RightArm", .parent = 0, .translation = {-20, 40, 0}, .rotation = FromAxisAngle({0, 0, 1}, 1.2f)},
	    {.name = "RightHand", .parent = 3, .translation = {0, 30, 0}}};
	Clip clip{.name = "wave", .fps = 30.0f, .length = 20.0f};
	NodeTrack arm{.node = 1};
	arm.rotation = {{0.0f, document.nodes[1].rotation, {}},
	                {20.0f, FromAxisAngle({1, 0, 0}, 0.8f) * document.nodes[1].rotation, {}}};
	NodeTrack hips{.node = 0};
	hips.translation = {{0.0f, {0, 100, 0}, {}}, {20.0f, {30, 110, 60}, {}}};
	clip.tracks = {hips, arm};
	document.clips = {clip};
	return document;
}

Vec3 Place(const ModelDocument& document, const Pose& pose, int node)
{
	return TransformPoint({}, WorldMatrices(document, pose)[node]);
}

TEST(Pose, SamplesTheClip)
{
	ModelDocument document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	EXPECT_EQ(SamplePose(document, kNone, 5.0f).size(), 3u);
	const Pose pose = SamplePose(document, 0, 30.0f);
	ExpectNear(Place(document, pose, 1), {30, 0, 0});
	ExpectNear(Place(document, pose, 2), {30, 100, 0});
	const Vec3 tip = TransformPoint({0, 100, 0}, WorldMatrices(document, pose)[2]);
	EXPECT_NEAR(std::abs(tip.x - 30.0f), 100.0f, 1e-2f);
}

TEST(Pose, MovesInWorldSpace)
{
	const ModelDocument document = MakeBody();
	Pose pose = RestPose(document);
	const Vec3 before = Place(document, pose, 2);
	MovePose(document, pose, {1, 2}, ComposeTransform({5, 6, 7}, {}, {1, 1, 1}));
	ExpectNear(Place(document, pose, 2), before + Vec3{5, 6, 7});
	// 子は親と一緒に 1 回だけ動く。
	ExpectNear(pose[2].translation, document.nodes[2].translation);
}

TEST(Pose, TurningEachBoneCurlsTheChain)
{
	const ModelDocument document = MakeArm();
	Pose pose = RestPose(document);
	TurnPoseEach(document, pose, {0, 1, 2}, FromAxisAngle({1, 0, 0}, kPi / 2.0f));
	// 90 度ずつ 3 回曲がるので、正方形の 4 つの角をまわる。
	const Vec3 shoulder = Place(document, pose, 0);
	EXPECT_NEAR(Length(Place(document, pose, 2) - shoulder), 50.0f * std::sqrt(2.0f), 1e-2f);
	EXPECT_NEAR(Length(Place(document, pose, 3) - shoulder), 50.0f, 1e-2f);
}

TEST(Ik, ReachesTheTarget)
{
	const ModelDocument document = MakeArm();
	for (const Vec3& target : {Vec3{60, 150, 20}, Vec3{-30, 190, 40}, Vec3{0, 120, 0}})
	{
		Pose pose = RestPose(document);
		const Vec3 finger = Place(document, pose, 3) - Place(document, pose, 2);
		ASSERT_TRUE(SolveIk(document, pose, 2, target, 2));
		ExpectNear(Place(document, pose, 2), target, 0.05f);
		// 骨の長さと、手の向きは変わらない。
		EXPECT_NEAR(Length(Place(document, pose, 1) - Place(document, pose, 0)), 50.0f, 1e-2f);
		ExpectNear(Place(document, pose, 3) - Place(document, pose, 2), finger, 1e-2f);
	}
	// 届かないときは、その向きに伸びきる。
	Pose pose = RestPose(document);
	ASSERT_TRUE(SolveIk(document, pose, 2, {500, 200, 0}, 2));
	ExpectNear(Place(document, pose, 2), {100, 200, 0}, 1e-2f);
	EXPECT_FALSE(SolveIk(document, pose, 0, {}, 2));
}

// 骨で動く帯の、time での頂点の場所。
std::vector<Vec3> Deformed(const ModelDocument& document, const Pose& pose)
{
	const std::vector<Mat4> world = WorldMatrices(document, pose);
	const Mesh& mesh = document.meshes[0];
	std::vector<Vec3> out(mesh.positions.size());
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& w : bone.weights)
		{
			out[w.vertex] = out[w.vertex] + TransformPoint(mesh.positions[w.vertex],
			                                               bone.inverse_bind * world[bone.node]) *
			                                    w.weight;
		}
	}
	return out;
}

TEST(ApplyPose, KeepsTheLookAndTheMotion)
{
	ModelDocument document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	const Pose posed = SamplePose(document, 0, 20.0f);
	const std::vector<Vec3> wanted = Deformed(document, posed);
	EXPECT_FALSE(ApplyPose(document, RestPose(document)));
	ASSERT_TRUE(ApplyPose(document, posed));
	const std::vector<Vec3> rest = Deformed(document, RestPose(document));
	for (std::size_t v = 0; v < wanted.size(); ++v)
	{
		ExpectNear(rest[v], wanted[v], 1e-2f);
	}
	ExpectNear(Place(document, SamplePose(document, 0, 0.0f), 2), {0, 100, 0});
	EXPECT_TRUE(CheckConsistency(document));
}

TEST(RebindSkins, KeepsTheMotionRelativeToTheRestPose)
{
	ModelDocument document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	const std::vector<Vec3> before = Deformed(document, RestPose(document));
	// 先の骨を少しずらして、軸の向きも変える。
	const std::vector<Node> old = document.nodes;
	document.nodes[2].translation = {5, 90, 0};
	document.nodes[2].rotation = FromAxisAngle({0, 1, 0}, 0.5f);
	RebindSkins(document, old);
	const std::vector<Vec3> after = Deformed(document, RestPose(document));
	for (std::size_t v = 0; v < before.size(); ++v)
	{
		ExpectNear(after[v], before[v], 1e-2f);
	}
	// 0 フレームは初期の姿勢と同じなので、クリップでも形が変わらない。
	const std::vector<Vec3> first = Deformed(document, SamplePose(document, 0, 0.0f));
	for (std::size_t v = 0; v < before.size(); ++v)
	{
		ExpectNear(first[v], before[v], 1e-2f);
	}
}

TEST(MirrorPose, SwapsLeftAndRight)
{
	const ModelDocument document = MakeBody();
	const Pose pose = SamplePose(document, 0, 20.0f);
	const Pose flipped = MirrorPose(document, pose, MirroredNodes(document));
	for (const auto& [from, to] : {std::pair(0, 0), std::pair(1, 3), std::pair(2, 4), std::pair(4, 2)})
	{
		const Vec3 p = Place(document, pose, from);
		ExpectNear(Place(document, flipped, to), {-p.x, p.y, p.z}, 1e-2f);
	}
	// 2 回写すと元に戻る。
	const Pose back = MirrorPose(document, flipped, MirroredNodes(document));
	ExpectNear(Place(document, back, 2), Place(document, pose, 2), 1e-2f);
}

TEST(Keys, SetMoveDelete)
{
	ModelDocument document = MakeBody();
	Clip& clip = document.clips[0];
	const Pose pose = RestPose(document);
	SetPoseKeys(clip, pose, {1}, 10.0f, kTurnKeys);
	ASSERT_EQ(clip.tracks[1].rotation.size(), 3u);
	SetPoseKeys(clip, pose, {1}, 10.0f, kTurnKeys);
	EXPECT_EQ(clip.tracks[1].rotation.size(), 3u);
	SetPoseKeys(clip, pose, {2}, 40.0f, kMoveKeys | kTurnKeys | kScaleKeys);
	EXPECT_EQ(clip.length, 40.0f);
	EXPECT_EQ(AllKeys(clip).size(), 2u + 3u + 3u);

	const KeyId middle{Channel::kRotation, 1, 1};
	EXPECT_EQ(KeyTime(clip, middle), 10.0f);
	// 端のキーを通り越すと、並びが入れかわる。
	std::vector<KeyId> moved = MoveKeys(clip, {middle}, 0.0f, 1.0f, 15.0f, false);
	ASSERT_EQ(moved.size(), 1u);
	EXPECT_EQ(moved[0].index, 2);
	EXPECT_EQ(KeyTime(clip, moved[0]), 25.0f);
	// ほかのキーの上に置くと、置きかわる。
	moved = MoveKeys(clip, moved, 0.0f, 1.0f, -5.0f, false);
	EXPECT_EQ(clip.tracks[1].rotation.size(), 2u);
	EXPECT_EQ(moved[0].index, 1);
	// 複製。
	moved = MoveKeys(clip, moved, 0.0f, 1.0f, 10.0f, true);
	EXPECT_EQ(clip.tracks[1].rotation.size(), 3u);

	SetEasing(clip, moved, {.mode = Interpolation::kBezier});
	EXPECT_EQ(KeyEasing(clip, moved[0]).mode, Interpolation::kBezier);
	ASSERT_TRUE(DeleteKeys(clip, {{Channel::kTranslation, 0, 0}, {Channel::kTranslation, 0, 1}}));
	EXPECT_EQ(std::ranges::find(clip.tracks, 0, &NodeTrack::node), clip.tracks.end());
	EXPECT_TRUE(CheckConsistency(document));
}

TEST(Keys, ShiftsValues)
{
	ModelDocument document = MakeBody();
	Clip& clip = document.clips[0];
	ShiftKeyValues(clip, {{Channel::kTranslation, 0, 1}}, 1, 5.0f);
	EXPECT_NEAR(clip.tracks[0].translation[1].value.y, 115.0f, 1e-4f);
	const Vec3 before = ToEulerXyz(clip.tracks[1].rotation[0].value);
	ShiftKeyValues(clip, {{Channel::kRotation, 1, 0}}, 2, 30.0f);
	const Vec3 after = ToEulerXyz(clip.tracks[1].rotation[0].value);
	EXPECT_NEAR(after.z - before.z, kPi / 6.0f, 1e-4f);
	EXPECT_NEAR(after.x, before.x, 1e-4f);
}

// 画面に (x + 180, 180 - y, z + 180) の表し方で出しているときは、それに沿って Y を変える。
TEST(Keys, ShiftsRotationsAsShown)
{
	ModelDocument document = MakeBody();
	Clip& clip = document.clips[0];
	Quat& value = clip.tracks[1].rotation[0].value;
	value = FromEulerDegrees({10, 20, 30});
	const Quat start = value;
	ShiftKeyValues(clip, {{Channel::kRotation, 1, 0}}, 1, 10.0f, {{190, 160, 210}});
	const Vec3 shown = NearestEulerDegrees(ToEulerXyz(value) * (180.0f / kPi), {190, 170, 210});
	EXPECT_NEAR(shown.x, 190.0f, 1e-3f);
	EXPECT_NEAR(shown.y, 170.0f, 1e-3f);
	EXPECT_NEAR(shown.z, 210.0f, 1e-3f);
	// 参照が無ければ、ToEulerXyz の表し方 (10, 20, 30) で Y が 10 増える。
	value = start;
	ShiftKeyValues(clip, {{Channel::kRotation, 1, 0}}, 1, 10.0f);
	EXPECT_NEAR(ToEulerXyz(value).y * 180.0f / kPi, 30.0f, 1e-3f);
}

// 親に 100 倍の拡大があると、移動の値は小さくなる。全体の大きさで見て動いていれば、残す。
TEST(ClipEdit, SimplifyKeepsSmallMovesUnderAScaledParent)
{
	ModelDocument document = MakeQuad();
	document.nodes.push_back({.name = "Rig", .scale = {100, 100, 100}});
	const int hips = static_cast<int>(document.nodes.size());
	document.nodes.push_back({.name = "Hips", .parent = hips - 1, .translation = {0, 0.5f, 0}});
	Clip clip{.name = "bob", .fps = 30.0f, .length = 20.0f};
	NodeTrack track{.node = hips};
	for (int i = 0; i <= 20; ++i)
	{
		const float y = 0.5f + 0.01f * std::sin(static_cast<float>(i) * kPi / 10.0f);
		track.translation.push_back({static_cast<float>(i), {0, y, 0}, {}});
	}
	clip.tracks = {track};
	document.clips = {clip};
	SimplifyClip(document, document.clips[0], 2e-3f);
	ASSERT_EQ(document.clips[0].tracks.size(), 1u);
	for (const float time : {5.0f, 15.0f})
	{
		const float y = SamplePose(document, 0, time)[hips].translation.y;
		EXPECT_NEAR(y, 0.5f + 0.01f * std::sin(time * kPi / 10.0f), 0.001f) << time;
	}
}

TEST(ClipEdit, AddDuplicateRetime)
{
	ModelDocument document = MakeBody();
	EXPECT_EQ(AddClip(document, "wave", 60.0f, 30.0f), 1);
	EXPECT_EQ(document.clips[1].name, "wave 2");
	EXPECT_EQ(DuplicateClip(document, 0), 1);
	EXPECT_EQ(document.clips.size(), 3u);
	DeleteClip(document, 2);

	Clip clip = document.clips[0];
	ChangeFps(clip, 60.0f);
	EXPECT_EQ(clip.length, 40.0f);
	EXPECT_EQ(clip.tracks[0].translation[1].time, 40.0f);
	ReverseClip(clip);
	ExpectNear(clip.tracks[0].translation[0].value, {30, 110, 60});
	EXPECT_EQ(clip.tracks[0].translation[0].time, 0.0f);
}

TEST(ClipEdit, MirrorsTheMotion)
{
	ModelDocument document = MakeBody();
	document.clips.push_back(MirrorClip(document, document.clips[0]));
	for (const float time : {0.0f, 7.0f, 20.0f})
	{
		const Vec3 p = Place(document, SamplePose(document, 0, time), 2);
		const Vec3 q = Place(document, SamplePose(document, 1, time), 4);
		ExpectNear(q, {-p.x, p.y, p.z}, 0.1f);
	}
	EXPECT_LT(AllKeys(document.clips[1]).size(), 40u);
	EXPECT_TRUE(CheckConsistency(document));
}

TEST(ClipEdit, SeamlessAndJoined)
{
	ModelDocument document = MakeBody();
	Clip loop = document.clips[0];
	MakeSeamless(document, loop, 8.0f);
	document.clips.push_back(loop);
	ExpectNear(Place(document, SamplePose(document, 1, 20.0f), 2),
	           Place(document, SamplePose(document, 1, 0.0f), 2), 0.1f);
	ExpectNear(Place(document, SamplePose(document, 1, 10.0f), 2),
	           Place(document, SamplePose(document, 0, 10.0f), 2), 0.1f);

	document.clips.push_back(JoinClips(document, document.clips[0], document.clips[0], 5.0f));
	EXPECT_EQ(document.clips[2].length, 35.0f);
	ExpectNear(Place(document, SamplePose(document, 2, 10.0f), 2),
	           Place(document, SamplePose(document, 0, 10.0f), 2), 0.1f);
	ExpectNear(Place(document, SamplePose(document, 2, 30.0f), 2),
	           Place(document, SamplePose(document, 0, 15.0f), 2), 0.1f);
}

TEST(ClipEdit, InPlaceAndSimplify)
{
	ModelDocument document = MakeBody();
	Clip& clip = document.clips[0];
	EXPECT_FALSE(MakeInPlace(document, clip, 1, true));
	ASSERT_TRUE(MakeInPlace(document, clip, 0, true));
	ExpectNear(clip.tracks[0].translation[1].value, {0, 110, 0});
	for (float t = 1.0f; t < 20.0f; t += 1.0f)
	{
		SetPoseKeys(clip, SamplePose(document, 0, t), {0, 1}, t, kMoveKeys | kTurnKeys);
	}
	const std::size_t before = AllKeys(clip).size();
	SimplifyClip(document, clip, 1e-3f);
	EXPECT_LT(AllKeys(clip).size(), before / 4);
	ExpectNear(Place(document, SamplePose(document, 0, 20.0f), 0), {0, 110, 0}, 1e-2f);
}

TEST(Retarget, KnowsCommonHumanBoneNames)
{
	EXPECT_EQ(HumanoidBoneKey("mixamorig:LeftUpLeg"), "upperleg.l");
	EXPECT_EQ(HumanoidBoneKey("UpperLeg.L"), "upperleg.l");
	EXPECT_EQ(HumanoidBoneKey("thigh_L"), "upperleg.l");
	EXPECT_EQ(HumanoidBoneKey("左足"), "upperleg.l");
	EXPECT_EQ(HumanoidBoneKey("mixamorig:LeftLeg"), "lowerleg.l");
	EXPECT_EQ(HumanoidBoneKey("左足首"), "foot.l");
	EXPECT_EQ(HumanoidBoneKey("upper_arm.R"), "upperarm.r");
	EXPECT_EQ(HumanoidBoneKey("mixamorig:RightArm"), "upperarm.r");
	EXPECT_EQ(HumanoidBoneKey("J_Bip_R_LowerArm"), "lowerarm.r");
	EXPECT_EQ(HumanoidBoneKey("J_Bip_C_Hips"), "hips");
	EXPECT_EQ(HumanoidBoneKey("mixamorig:Spine1"), "chest");
	EXPECT_EQ(HumanoidBoneKey("Head"), "head");
	// 左右の無い腕や、人の骨でないものは空。
	EXPECT_EQ(HumanoidBoneKey("Arm"), "");
	EXPECT_EQ(HumanoidBoneKey("Tail"), "");
	EXPECT_EQ(HumanoidBoneKey("mixamorig:LeftHandIndex1"), "");
}

TEST(Retarget, MatchesByNameThenByHumanBone)
{
	ModelDocument from;
	from.nodes = {{.name = "mixamorig:Hips"},
	              {.name = "mixamorig:LeftUpLeg", .parent = 0},
	              {.name = "mixamorig:LeftLeg", .parent = 1},
	              {.name = "Tail", .parent = 0}};
	ModelDocument to;
	to.nodes = {{.name = "Hips"},
	            {.name = "UpperLeg.L", .parent = 0},
	            {.name = "LowerLeg.L", .parent = 1},
	            {.name = "tail", .parent = 0},
	            {.name = "Ear", .parent = 0}};
	EXPECT_EQ(MatchBones(from, to), (std::vector<int>{0, 1, 2, 3, kNone}));
}

TEST(Retarget, FollowsADifferentRestPose)
{
	const ModelDocument from = MakeBody();
	// 半分の大きさで、骨の軸の向きと、名前の頭が違うモデル。
	ModelDocument to = from;
	to.clips.clear();
	const std::vector<Mat4> world = ComputeWorldMatrices(from);
	const Quat twist = FromAxisAngle({0, 1, 0}, 0.7f);
	std::vector<Mat4> changed;
	for (std::size_t i = 0; i < to.nodes.size(); ++i)
	{
		Node& node = to.nodes[i];
		node.name = "mixamorig:" + node.name;
		const Transform t = Decompose(world[i]);
		changed.push_back(ComposeTransform(t.translation * 0.5f, t.rotation * twist, {1, 1, 1}));
		const Mat4 local =
		    node.parent == kNone ? changed[i] : changed[i] * InverseAffine(changed[node.parent]);
		const Transform moved = Decompose(local);
		node.translation = moved.translation;
		node.rotation = moved.rotation;
	}
	to.clips.push_back(RetargetClip(from, from.clips[0], to));
	ASSERT_FALSE(to.clips[0].tracks.empty());
	for (const float time : {0.0f, 10.0f, 20.0f})
	{
		const Vec3 p = Place(from, SamplePose(from, 0, time), 2);
		ExpectNear(Place(to, SamplePose(to, 0, time), 2), p * 0.5f, 0.1f);
	}
	ModelDocument other;
	other.nodes = {{.name = "Tail"}};
	EXPECT_TRUE(RetargetClip(from, from.clips[0], other).tracks.empty());
}

}  // namespace
