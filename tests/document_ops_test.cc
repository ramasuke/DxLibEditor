#include "dxe/document_ops.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "dxe/primitives.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

void ExpectConsistent(const ModelDocument& document)
{
	const auto checked = CheckConsistency(document);
	EXPECT_TRUE(checked) << checked.error();
}

void ExpectSameBounds(const ModelDocument& a, const ModelDocument& b)
{
	const Bounds x = ComputeBounds(a);
	const Bounds y = ComputeBounds(b);
	EXPECT_LT(Length(x.min - y.min), 0.01f);
	EXPECT_LT(Length(x.max - y.max), 0.01f);
}

int FindNode(const ModelDocument& document, const std::string& name)
{
	const auto it = std::ranges::find(document.nodes, name, &Node::name);
	return it == document.nodes.end() ? kNone : static_cast<int>(it - document.nodes.begin());
}

ModelDocument MakeBoxes()
{
	ModelDocument document;
	EnsureMaterial(document);
	const EditMesh box = MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube));
	AddMeshObject(document, box, {0, 0, 0});
	AddMeshObject(document, box, {300, 0, 0});
	return document;
}

TEST(DocumentOpsTest, NamesAreUnique)
{
	const ModelDocument document = MakeBoxes();
	EXPECT_EQ(document.nodes[0].name, "箱");
	EXPECT_EQ(document.nodes[1].name, "箱.001");
	EXPECT_EQ(UniqueNodeName(document, "箱.001"), "箱.002");
	ExpectConsistent(document);
}

TEST(DocumentOpsTest, JoinKeepsThePlace)
{
	ModelDocument document = MakeBoxes();
	document.nodes[1].rotation = FromAxisAngle({0, 0, 1}, 0.5f);
	document.nodes[1].scale = {2, 1, 1};
	const ModelDocument before = document;
	ASSERT_TRUE(JoinMeshes(document, {0, 1}, 0));
	ExpectConsistent(document);
	EXPECT_EQ(document.meshes.size(), 1u);
	EXPECT_EQ(document.nodes.size(), 1u);
	EXPECT_EQ(document.triangle_count(), 24u);
	ExpectSameBounds(document, before);
}

TEST(DocumentOpsTest, DuplicateCopiesWeightsAndTracks)
{
	ModelDocument document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	const auto made = DuplicateNodes(document, {0, 1, 2});
	ExpectConsistent(document);
	ASSERT_EQ(made.size(), 3u);
	EXPECT_EQ(document.nodes[made[2]].name, "tip.001");
	EXPECT_EQ(document.nodes[made[2]].parent, made[1]);
	ASSERT_EQ(document.meshes.size(), 2u);
	EXPECT_EQ(document.meshes[1].skin[1].node, made[2]);
	EXPECT_EQ(document.clips[0].tracks.size(), 4u);
}

TEST(DocumentOpsTest, DeletingABoneGivesItsWeightsToTheParent)
{
	ModelDocument document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	document.rigid_bodies = {{.name = "a", .node = 1}, {.name = "b", .node = 2}};
	document.joints = {{.name = "j", .body_a = 0, .body_b = 1}};
	const ModelDocument before = document;
	DeleteNodes(document, {FindNode(document, "tip")}, false);
	ExpectConsistent(document);
	ExpectSameBounds(document, before);
	ASSERT_EQ(document.meshes[0].skin.size(), 1u);
	EXPECT_EQ(document.meshes[0].skin[0].weights.size(), 6u);
	EXPECT_EQ(document.clips[0].tracks.size(), 1u);
	EXPECT_EQ(document.rigid_bodies.size(), 1u);
	EXPECT_TRUE(document.joints.empty());
}

TEST(DocumentOpsTest, DeletingAParentKeepsChildrenInPlace)
{
	ModelDocument document = MakeBoxes();
	ASSERT_TRUE(SetParent(document, 1, 0));
	document.nodes[0].translation = {50, 60, 70};
	document.nodes[0].scale = {2, 2, 2};
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	DeleteNodes(document, {0}, false);
	ExpectConsistent(document);
	ASSERT_EQ(document.nodes.size(), 1u);
	EXPECT_EQ(document.meshes.size(), 1u);
	const Vec3 place = TransformPoint({}, world[1]);
	EXPECT_LT(Length(document.nodes[0].translation - place), 0.01f);
	DeleteNodes(document, {0}, true);
	EXPECT_TRUE(document.nodes.empty());
}

TEST(DocumentOpsTest, SetParentKeepsThePlaceAndRejectsLoops)
{
	ModelDocument document = MakeBoxes();
	document.nodes[0].rotation = FromAxisAngle({0, 1, 0}, 1.0f);
	document.nodes[0].scale = {3, 3, 3};
	const ModelDocument before = document;
	ASSERT_TRUE(SetParent(document, 1, 0));
	ExpectSameBounds(document, before);
	EXPECT_FALSE(SetParent(document, 0, 1));
}

TEST(DocumentOpsTest, TransformMovesChildrenOnce)
{
	ModelDocument document = MakeBoxes();
	SetParent(document, 1, 0);
	TransformNodes(document, {0, 1}, ComposeTransform({10, 0, 0}, {}, {1, 1, 1}));
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	EXPECT_NEAR(world[0].m[3][0], 10.0f, 1e-3f);
	EXPECT_NEAR(world[1].m[3][0], 310.0f, 1e-3f);
}

TEST(DocumentOpsTest, TransformMovesSkinnedShapes)
{
	ModelDocument document = MakeSkinnedStrip();
	const Bounds before = ComputeBounds(document);
	TransformNodes(document, {0}, ComposeTransform({10, 0, 0}, {}, {1, 1, 1}));
	EXPECT_NEAR(ComputeBounds(document).min.x, before.min.x + 10.0f, 1e-3f);
	// 骨を動かすときは、骨に付いて 1 回だけ動く。
	TransformNodes(document, {0, 1, 2}, ComposeTransform({10, 0, 0}, {}, {1, 1, 1}));
	EXPECT_NEAR(ComputeBounds(document).min.x, before.min.x + 20.0f, 1e-3f);
}

TEST(DocumentOpsTest, ApplyTransformKeepsTheShape)
{
	ModelDocument document = MakeBoxes();
	SetParent(document, 1, 0);
	document.nodes[0].rotation = FromAxisAngle({1, 2, 3}, 0.7f);
	document.nodes[0].scale = {2, 2, 2};
	const ModelDocument before = document;
	ASSERT_TRUE(ApplyNodeTransform(document, 0));
	ExpectSameBounds(document, before);
	EXPECT_EQ(document.nodes[0].scale, (Vec3{1, 1, 1}));
}

TEST(DocumentOpsTest, AppendShiftsEveryIndex)
{
	ModelDocument document = MakeBoxes();
	ModelDocument other = MakeSkinnedStrip();
	other.clips = {MakeBendClip()};
	other.textures = {{.name = "t"}};
	other.materials[0].texture(TextureSlot::kDiffuse) = 0;
	document.textures = {{.name = "first"}};
	AppendDocument(document, other);
	ExpectConsistent(document);
	EXPECT_EQ(document.meshes[2].materials[0], 1);
	EXPECT_EQ(document.materials[1].texture(TextureSlot::kDiffuse), 1);
	EXPECT_EQ(document.nodes[document.clips[0].tracks[1].node].name, "tip");
	// どこからも使われていないものだけが消える。
	EXPECT_EQ(RemoveUnusedTextures(document), 1);
	document.materials.push_back({.name = "unused"});
	EXPECT_EQ(RemoveUnusedMaterials(document), 1);
	ExpectConsistent(document);
}

}  // namespace
