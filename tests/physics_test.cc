#include "dxe/physics.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

#include <gtest/gtest.h>

#include "dxe/animation.h"
#include "dxe/skeleton.h"
#include "test_models.h"

namespace
{

using namespace dxe;

void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance = 1e-3f)
{
	EXPECT_LT(Length(actual - expected), tolerance)
	    << actual.x << ", " << actual.y << ", " << actual.z;
}

Vec3 Place(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

// 根元 (0) から上へ、a・b・c と 20 ずつ伸びる骨。
ModelDocument MakeChain()
{
	ModelDocument document;
	document.nodes = {{.name = "頭", .translation = {0, 100, 0}},
	                  {.name = "a", .parent = 0, .translation = {0, 20, 0}},
	                  {.name = "b", .parent = 1, .translation = {0, 20, 0}},
	                  {.name = "c", .parent = 2, .translation = {0, 20, 0}}};
	return document;
}

TEST(PhysicsTest, RaysHitBodyShapes)
{
	const Mat4 placed = ComposeTransform({0, 100, 0}, {}, {1, 1, 1});
	RigidBody sphere{.shape = BodyShape::kSphere, .size = {10, 0, 0}};
	const auto hit = IntersectRigidBody(sphere, placed, {0, 100, -50}, {0, 0, 1});
	ASSERT_TRUE(hit);
	EXPECT_NEAR(*hit, 40.0f, 1e-3f);
	EXPECT_FALSE(IntersectRigidBody(sphere, placed, {20, 100, -50}, {0, 0, 1}));

	RigidBody box{.shape = BodyShape::kBox, .size = {5, 20, 5}};
	EXPECT_NEAR(*IntersectRigidBody(box, placed, {0, 115, -50}, {0, 0, 1}), 45.0f, 1e-3f);
	EXPECT_FALSE(IntersectRigidBody(box, placed, {0, 125, -50}, {0, 0, 1}));

	// 長さ 40、半径 5 のカプセル。丸い端まで入れて、上下に 25 まで届く。
	RigidBody capsule{.shape = BodyShape::kCapsule, .size = {5, 40, 5}};
	EXPECT_NEAR(*IntersectRigidBody(capsule, placed, {0, 110, -50}, {0, 0, 1}), 45.0f, 1e-3f);
	EXPECT_NEAR(*IntersectRigidBody(capsule, placed, {0, 50, 0}, {0, 1, 0}), 25.0f, 1e-3f);
	EXPECT_FALSE(IntersectRigidBody(capsule, placed, {0, 127, -50}, {0, 0, 1}));
	// 後ろ向きの光線は当たらない。
	EXPECT_FALSE(IntersectRigidBody(capsule, placed, {0, 110, -50}, {0, 0, -1}));
}

TEST(PhysicsTest, BodiesAreSeenFromTheirBone)
{
	RigidBody body;
	body.position = {10, 0, 0};
	body.rotation = {0, 0, std::numbers::pi_v<float> / 2.0f};
	const Mat4 bone =
	    ComposeTransform({0, 100, 0}, FromAxisAngle({0, 0, 1}, std::numbers::pi_v<float> / 2.0f),
	                     {2, 2, 2});
	const Mat4 world = BodyMatrix(body, bone);
	// 骨の大きさは位置にだけかかる。
	ExpectNear(Place(world), {0, 120, 0});
	ExpectNear(TransformDirection({1, 0, 0}, world), {-1, 0, 0});
}

TEST(PhysicsTest, EulerMatchesTheFrameRotationOrder)
{
	const Vec3 radians{0.3f, -0.7f, 1.1f};
	const Vec3 back = ToEulerXyz(FromEulerRadians(radians));
	ExpectNear(back, radians, 1e-4f);
}

TEST(PhysicsTest, CapsulesFollowTheBone)
{
	ModelDocument document = MakeChain();
	document.nodes[1].rotation = FromAxisAngle({1, 0, 0}, 0.5f);
	const int body = AddBodyToBone(document, 1, BodyMotion::kPhysics, 0.0f);
	const RigidBody& made = document.rigid_bodies[body];
	EXPECT_EQ(made.shape, BodyShape::kCapsule);
	EXPECT_NEAR(made.size.y, 20.0f, 1e-3f);
	EXPECT_NEAR(made.size.x, 4.0f, 1e-3f);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const Mat4 placed = BodyMatrix(made, world[1]);
	// 骨の付け根と、子の骨の付け根の真ん中で、骨の向きに伸びる。
	const Vec3 head = Place(world[1]);
	const Vec3 tail = Place(world[2]);
	ExpectNear(Place(placed), (head + tail) * 0.5f);
	ExpectNear(TransformDirection({0, 1, 0}, placed), Normalize(tail - head));

	// 先の骨は球になる。
	const RigidBody& tip = document.rigid_bodies[AddBodyToBone(document, 3, BodyMotion::kPhysics, 3.0f)];
	EXPECT_EQ(tip.shape, BodyShape::kSphere);
	EXPECT_EQ(tip.size.x, 3.0f);
}

TEST(PhysicsTest, DeletingABodyRemovesItsJoints)
{
	ModelDocument document = MakeChain();
	for (int node = 0; node < 3; ++node)
	{
		AddBodyToBone(document, node, BodyMotion::kPhysics, 0.0f);
	}
	AddJoint(document, 0, 1);
	AddJoint(document, 1, 2);
	ExpectNear(document.joints[1].position, {0, 140, 0});
	DeleteRigidBody(document, 0);
	ASSERT_EQ(document.rigid_bodies.size(), 2u);
	ASSERT_EQ(document.joints.size(), 1u);
	EXPECT_EQ(document.joints[0].body_a, 0);
	EXPECT_EQ(document.joints[0].body_b, 1);
	EXPECT_TRUE(CheckConsistency(document));
	DeleteJoint(document, 0);
	EXPECT_TRUE(document.joints.empty());
}

TEST(PhysicsTest, ChainsHangFromAFollowingBody)
{
	ModelDocument document = MakeChain();
	ChainPhysicsOptions options;
	options.turn_limit = 10.0f;
	options.group = 3;
	EXPECT_EQ(AddChainPhysics(document, {1}, options), 4);
	ASSERT_EQ(document.rigid_bodies.size(), 4u);
	ASSERT_EQ(document.joints.size(), 3u);
	EXPECT_TRUE(CheckConsistency(document));

	const int head = FindBodyOfNode(document, 0);
	const int a = FindBodyOfNode(document, 1);
	const int b = FindBodyOfNode(document, 2);
	const int c = FindBodyOfNode(document, 3);
	ASSERT_NE(c, kNone);
	// 先の骨は球。
	EXPECT_EQ(document.rigid_bodies[c].shape, BodyShape::kSphere);
	EXPECT_EQ(document.rigid_bodies[c].motion, BodyMotion::kPhysics);
	EXPECT_EQ(document.rigid_bodies[head].motion, BodyMotion::kFollowBone);
	EXPECT_EQ(document.rigid_bodies[a].motion, BodyMotion::kPhysics);
	EXPECT_EQ(document.rigid_bodies[b].motion, BodyMotion::kPhysics);
	for (const RigidBody& body : document.rigid_bodies)
	{
		EXPECT_EQ(body.group, 3);
		EXPECT_EQ(body.collides_with & (1 << 3), 0);
		EXPECT_NE(body.collides_with & 1, 0);
	}
	EXPECT_EQ(document.joints[0].body_a, head);
	EXPECT_EQ(document.joints[0].body_b, a);
	ExpectNear(document.joints[0].position, {0, 120, 0});
	EXPECT_EQ(document.joints[1].body_a, a);
	EXPECT_EQ(document.joints[1].body_b, b);
	EXPECT_NEAR(document.joints[1].turn_max.x, 10.0f * std::numbers::pi_v<float> / 180.0f, 1e-5f);

	EXPECT_EQ(document.joints[2].body_b, c);

	// もう付いている骨には足さない。
	EXPECT_EQ(AddChainPhysics(document, {1}, options), 0);
	EXPECT_EQ(document.rigid_bodies.size(), 4u);
}

// 腰 (0) のまわりに、半径 10 で並んだ 3 本ずつの骨の連なり。並びは角度の順ではない。
ModelDocument MakeSkirt(const std::vector<float>& degrees, std::vector<int>& starts)
{
	ModelDocument document;
	document.nodes = {{.name = "腰", .translation = {0, 100, 0}}};
	for (const float degree : degrees)
	{
		const float angle = degree * std::numbers::pi_v<float> / 180.0f;
		const int start = static_cast<int>(document.nodes.size());
		starts.push_back(start);
		const std::string name = std::to_string(static_cast<int>(degree));
		document.nodes.push_back({.name = name + "a",
		                          .parent = 0,
		                          .translation = {10 * std::cos(angle), -5, 10 * std::sin(angle)}});
		document.nodes.push_back({.name = name + "b", .parent = start, .translation = {0, -15, 0}});
		document.nodes.push_back({.name = name + "c", .parent = start + 1, .translation = {0, -15, 0}});
	}
	return document;
}

bool Joined(const ModelDocument& document, int node_a, int node_b)
{
	const int a = FindBodyOfNode(document, node_a);
	const int b = FindBodyOfNode(document, node_b);
	return std::ranges::any_of(document.joints, [a, b](const Joint& joint)
	                           { return (joint.body_a == a && joint.body_b == b) ||
	                                    (joint.body_a == b && joint.body_b == a); });
}

TEST(PhysicsTest, SkirtChainsAreJoinedSideways)
{
	std::vector<int> starts;
	ModelDocument document = MakeSkirt({120, 0, 240, 60, 300, 180}, starts);
	ASSERT_EQ(AddChainPhysics(document, starts, {}), 1 + 6 * 3);
	const std::size_t chain_joints = document.joints.size();
	EXPECT_EQ(ConnectChainSides(document, starts, true, 20.0f), 6 * 3);
	EXPECT_TRUE(CheckConsistency(document));
	// 角度の隣どうしだけをつなぐ。starts[1] (0 度) の隣は 60 度と 300 度。
	for (int k = 0; k < 3; ++k)
	{
		EXPECT_TRUE(Joined(document, starts[1] + k, starts[3] + k));
		EXPECT_TRUE(Joined(document, starts[1] + k, starts[4] + k));
		EXPECT_FALSE(Joined(document, starts[1] + k, starts[0] + k));
		EXPECT_FALSE(Joined(document, starts[1] + k, starts[5] + k));
	}
	// 位置は、2 つの剛体の真ん中。
	const Joint& first = document.joints[chain_joints];
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const auto center = [&](int body)
	{
		const RigidBody& b = document.rigid_bodies[body];
		return Place(BodyMatrix(b, world[b.node]));
	};
	ExpectNear(first.position, (center(first.body_a) + center(first.body_b)) * 0.5f);
	EXPECT_NEAR(first.turn_max.y, 20.0f * std::numbers::pi_v<float> / 180.0f, 1e-5f);
	// もうつないだ組は飛ばす。
	EXPECT_EQ(ConnectChainSides(document, starts, true, 20.0f), 0);
}

TEST(PhysicsTest, BangsAreNotJoinedAcrossTheGap)
{
	std::vector<int> starts;
	ModelDocument document = MakeSkirt({60, 0, 90, 30}, starts);
	AddChainPhysics(document, starts, {});
	EXPECT_EQ(ConnectChainSides(document, starts, false, 30.0f), 3 * 3);
	EXPECT_TRUE(Joined(document, starts[1], starts[3]));
	EXPECT_TRUE(Joined(document, starts[3], starts[0]));
	EXPECT_TRUE(Joined(document, starts[0], starts[2]));
	// いちばん空いた 90 度と 0 度の間は、つながない。
	EXPECT_FALSE(Joined(document, starts[2], starts[1]));
	// 1 本だけでは、つなぐ相手が無い。
	EXPECT_EQ(ConnectChainSides(document, {starts[0]}, true, 30.0f), 0);
}

TEST(PhysicsTest, ChainsSkipMeshNodes)
{
	ModelDocument document = test::MakeSkinnedStrip();
	// 骨の root の子に、メッシュのノードをぶら下げる。
	document.nodes[0].parent = 1;
	SortNodesDepthFirst(document);
	const int root = static_cast<int>(
	    std::ranges::find(document.nodes, std::string("root"), &Node::name) - document.nodes.begin());
	const int tip = static_cast<int>(
	    std::ranges::find(document.nodes, std::string("tip"), &Node::name) - document.nodes.begin());
	EXPECT_EQ(AddChainPhysics(document, {root}, {}), 2);
	ASSERT_EQ(document.rigid_bodies.size(), 2u);
	EXPECT_EQ(document.rigid_bodies[0].node, root);
	EXPECT_EQ(document.rigid_bodies[1].node, tip);
	EXPECT_EQ(document.joints.size(), 1u);
	// 子はメッシュではなく tip の骨だけを見る。
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	ExpectNear(Place(BodyMatrix(document.rigid_bodies[0], world[root])),
	           (Place(world[root]) + Place(world[tip])) * 0.5f);
}

// 骨で曲げた頂点の、全体の座標での位置。
std::vector<Vec3> SkinnedPositions(const Mesh& mesh, const std::vector<Mat4>& world)
{
	std::vector<Vec3> out(mesh.positions.size());
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& w : bone.weights)
		{
			out[w.vertex] = out[w.vertex] +
			                TransformPoint(mesh.positions[w.vertex], bone.inverse_bind * world[bone.node]) *
			                    w.weight;
		}
	}
	if (mesh.skin.empty())
	{
		for (std::size_t i = 0; i < out.size(); ++i)
		{
			out[i] = TransformPoint(mesh.positions[i], world[mesh.node]);
		}
	}
	return out;
}

// Blender から出した FBX のように、骨の根元に 100 倍の拡大が付いたモデル。
TEST(PhysicsTest, BakingNodeScaleKeepsTheLook)
{
	ModelDocument document = test::MakeSkinnedStrip();
	document.nodes[1].scale = {100, 100, 100};
	document.nodes[2].translation = {0, 1, 0};
	document.nodes[2].scale = {1, 2, 1};
	// 拡大した骨の下に、骨で曲がらないメッシュも置く。
	ModelDocument quad = test::MakeQuad();
	Mesh plain = quad.meshes[0];
	plain.node = static_cast<int>(document.nodes.size());
	document.nodes.push_back({.name = "板", .parent = 1, .translation = {0.5f, 0, 0}, .scale = {3, 1, 2}});
	document.meshes.push_back(plain);
	document.rigid_bodies.push_back({.name = "先", .node = 2, .position = {0, 0.2f, 0}});
	Clip clip = test::MakeBendClip();
	clip.tracks[0].translation = {{0.0f, {0, 0, 0}}, {30.0f, {0.3f, 0, 0}}};
	clip.tracks[1].scale = {{0.0f, {1, 2, 1}}, {30.0f, {1, 3, 1}}};
	document.clips.push_back(clip);
	ASSERT_TRUE(CheckConsistency(document));

	ModelDocument baked = document;
	ASSERT_TRUE(BakeNodeScale(baked));
	EXPECT_FALSE(BakeNodeScale(baked));
	for (const Node& node : baked.nodes)
	{
		EXPECT_EQ(node.scale, (Vec3{1, 1, 1})) << node.name;
	}
	for (const float time : {0.0f, 15.0f, 30.0f})
	{
		SCOPED_TRACE(time);
		const std::vector<Mat4> before = WorldMatrices(document, SamplePose(document, 0, time));
		const std::vector<Mat4> after = WorldMatrices(baked, SamplePose(baked, 0, time));
		for (std::size_t n = 0; n < before.size(); ++n)
		{
			ExpectNear(Place(after[n]), Place(before[n]), 1e-2f);
		}
		for (std::size_t m = 0; m < document.meshes.size(); ++m)
		{
			const auto a = SkinnedPositions(document.meshes[m], before);
			const auto b = SkinnedPositions(baked.meshes[m], after);
			for (std::size_t v = 0; v < a.size(); ++v)
			{
				ExpectNear(b[v], a[v], 1e-2f);
			}
		}
		ExpectNear(Place(BodyMatrix(baked.rigid_bodies[0], after[2])),
		           Place(BodyMatrix(document.rigid_bodies[0], before[2])), 1e-2f);
	}
}

}  // namespace
