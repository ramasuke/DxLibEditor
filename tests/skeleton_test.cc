#include "dxe/skeleton.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "dxe/document_ops.h"
#include "dxe/mesh_ops.h"
#include "dxe/primitives.h"

namespace
{

using namespace dxe;

void ExpectConsistent(const ModelDocument& document)
{
	const auto checked = CheckConsistency(document);
	EXPECT_TRUE(checked) << checked.error();
}

// 頂点ごとの、ウェイトの合計。
std::vector<float> WeightSums(const Mesh& mesh)
{
	std::vector<float> sums(mesh.positions.size());
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& weight : bone.weights)
		{
			sums[weight.vertex] += weight.weight;
		}
	}
	return sums;
}

float WeightOfBone(const Mesh& mesh, int node, std::uint32_t vertex)
{
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& weight : bone.weights)
		{
			if (bone.node == node && weight.vertex == vertex)
			{
				return weight.weight;
			}
		}
	}
	return 0.0f;
}

// 縦に長い円柱と、下から上への 3 本の骨。
struct Arm
{
	ModelDocument document;
	int mesh = kNone;
	std::vector<int> bones;
};

Arm MakeArm()
{
	Arm arm;
	EnsureMaterial(arm.document);
	PrimitiveOptions options = DefaultPrimitive(PrimitiveKind::kCylinder);
	options.size = 20.0f;
	options.height = 200.0f;
	EditMesh shape = MakePrimitive(options);
	for (const float y : {-60.0f, -20.0f, 20.0f, 60.0f})
	{
		CutByPlane(shape, {0, y, 0}, {0, 1, 0}, {});
	}
	arm.mesh = AddMeshObject(arm.document, shape, {0, 100, 0});
	int parent = kNone;
	for (const float y : {0.0f, 100.0f, 200.0f})
	{
		parent = AddBone(arm.document, "Bone", parent, {0, y, 0});
		arm.bones.push_back(parent);
	}
	return arm;
}

TEST(SkeletonTest, MirrorsNames)
{
	EXPECT_EQ(MirroredName("LeftArm"), "RightArm");
	EXPECT_EQ(MirroredName("hand.R"), "hand.L");
	EXPECT_EQ(MirroredName("bip01_l_hand"), "bip01_r_hand");
	EXPECT_EQ(MirroredName("左手"), "右手");
	EXPECT_EQ(MirroredName("Spine"), "Spine");
	EXPECT_EQ(MirroredName("Pelvis"), "Pelvis");
}

TEST(SkeletonTest, AutoWeightsFollowTheNearestBone)
{
	Arm arm = MakeArm();
	ASSERT_TRUE(AutoWeights(arm.document, arm.mesh, arm.bones, {}));
	ExpectConsistent(arm.document);
	const Mesh& mesh = arm.document.meshes[arm.mesh];
	for (const float sum : WeightSums(mesh))
	{
		EXPECT_NEAR(sum, 1.0f, 1e-3f);
	}
	const Mat4 to_world = MeshToWorld(arm.document, mesh);
	for (std::uint32_t v = 0; v < mesh.positions.size(); ++v)
	{
		const float y = TransformPoint(mesh.positions[v], to_world).y;
		if (y < 30.0f)
		{
			EXPECT_GT(WeightOfBone(mesh, arm.bones[0], v), 0.6f) << y;
		}
		if (y > 130.0f && y < 190.0f)
		{
			EXPECT_GT(WeightOfBone(mesh, arm.bones[1], v), 0.5f) << y;
		}
	}
}

TEST(SkeletonTest, RebindKeepsTheShape)
{
	Arm arm = MakeArm();
	ASSERT_TRUE(AutoWeights(arm.document, arm.mesh, arm.bones, {}));
	const Bounds before = ComputeBounds(arm.document);
	const std::vector<Node> old_nodes = arm.document.nodes;
	arm.document.nodes[arm.bones[1]].rotation = FromAxisAngle({0, 0, 1}, 1.0f);
	const Bounds bent = ComputeBounds(arm.document);
	EXPECT_GT(Length(bent.max - before.max), 10.0f);
	RebindSkins(arm.document, old_nodes);
	const Bounds after = ComputeBounds(arm.document);
	EXPECT_LT(Length(after.max - before.max), 0.05f);
	EXPECT_LT(Length(after.min - before.min), 0.05f);
}

TEST(SkeletonTest, SubdividesABone)
{
	Arm arm = MakeArm();
	const std::size_t count = arm.document.nodes.size();
	ASSERT_TRUE(SubdivideBone(arm.document, arm.bones[0], 4));
	EXPECT_EQ(arm.document.nodes.size(), count + 3);
	ExpectConsistent(arm.document);
	const std::vector<Mat4> world = ComputeWorldMatrices(arm.document);
	for (const float y : {0.0f, 25.0f, 50.0f, 75.0f, 100.0f, 200.0f})
	{
		EXPECT_TRUE(std::ranges::any_of(
		    world, [y](const Mat4& m) { return std::abs(m.m[3][1] - y) < 0.01f; }))
		    << y;
	}
}

TEST(SkeletonTest, MirrorsABranch)
{
	ModelDocument document;
	const int root = AddBone(document, "Root", kNone, {0, 0, 0});
	const int arm = AddBone(document, "Arm.L", root, {30, 100, 5});
	AddBone(document, "Hand.L", arm, {70, 90, 8});
	ASSERT_TRUE(MirrorBones(document, arm));
	ExpectConsistent(document);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const auto it = std::ranges::find(document.nodes, "Hand.R", &Node::name);
	ASSERT_NE(it, document.nodes.end());
	const Vec3 hand = TransformPoint({}, world[it - document.nodes.begin()]);
	EXPECT_LT(Length(hand - Vec3{-70, 90, 8}), 0.01f);
}

TEST(SkeletonTest, MirrorsWeights)
{
	ModelDocument document;
	EnsureMaterial(document);
	PrimitiveOptions options = DefaultPrimitive(PrimitiveKind::kGrid);
	options.size = 200.0f;
	const int mesh = AddMeshObject(document, MakePrimitive(options), {});
	const int left = AddBone(document, "Arm.L", kNone, {-50, 0, 0});
	const int right = AddBone(document, "Arm.R", kNone, {50, 0, 0});
	ASSERT_TRUE(AutoWeights(document, mesh, {left, right}, {}));
	// 片方だけ書きかえて、反対側に写す。
	Mesh& target = document.meshes[mesh];
	for (SkinBone& bone : target.skin)
	{
		for (VertexWeight& weight : bone.weights)
		{
			if (target.positions[weight.vertex].x > 1.0f)
			{
				weight.weight = bone.node == right ? 0.9f : 0.1f;
			}
		}
	}
	ASSERT_TRUE(MirrorWeights(document, mesh, true));
	ExpectConsistent(document);
	for (std::uint32_t v = 0; v < target.positions.size(); ++v)
	{
		if (target.positions[v].x < -1.0f)
		{
			EXPECT_NEAR(WeightOfBone(target, left, v), 0.9f, 1e-3f);
		}
	}
}

TEST(SkeletonTest, TransfersWeights)
{
	Arm arm = MakeArm();
	ASSERT_TRUE(AutoWeights(arm.document, arm.mesh, arm.bones, {}));
	PrimitiveOptions options = DefaultPrimitive(PrimitiveKind::kCylinder);
	options.size = 24.0f;
	options.height = 180.0f;
	const int cloth = AddMeshObject(arm.document, MakePrimitive(options), {0, 100, 0});
	ASSERT_TRUE(TransferWeights(arm.document, arm.mesh, cloth));
	ExpectConsistent(arm.document);
	for (const float sum : WeightSums(arm.document.meshes[cloth]))
	{
		EXPECT_NEAR(sum, 1.0f, 1e-3f);
	}
}

}  // namespace
