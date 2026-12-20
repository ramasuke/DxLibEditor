#include "dxe/shape_keys.h"

#include <map>

#include <gtest/gtest.h>

#include "dxe/animation.h"
#include "dxe/edit_mesh.h"
#include "dxe/keys.h"
#include "dxe/mesh_ops.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

// 左上の頂点 (3) を 20 上げるシェイプの付いた四角形。
Mesh QuadWithShape()
{
	Mesh mesh = MakeQuad().meshes[0];
	mesh.shapes.push_back({"上げる", false, {{3, {0, 20, 0}, {}}}});
	return mesh;
}

// 頂点ごとの、シェイプでの動き。
std::vector<Vec3> Moves(const Mesh& mesh, int shape)
{
	std::vector<Vec3> out(mesh.positions.size());
	for (const ShapeDelta& delta : mesh.shapes[shape].deltas)
	{
		out[delta.vertex] = delta.position;
	}
	return out;
}

void ExpectNear(const Vec3& actual, const Vec3& expected)
{
	EXPECT_LT(Length(actual - expected), 1e-4f)
	    << actual.x << ", " << actual.y << ", " << actual.z;
}

TEST(ShapeKeysTest, NamesDoNotCollide)
{
	Mesh mesh = QuadWithShape();
	EXPECT_EQ(UniqueShapeName(mesh, "閉じる"), "閉じる");
	EXPECT_EQ(UniqueShapeName(mesh, "上げる"), "上げる2");
	EXPECT_EQ(AddShape(mesh, "上げる"), 1);
	EXPECT_EQ(mesh.shapes[1].name, "上げる2");
	EXPECT_TRUE(mesh.shapes[1].deltas.empty());
	EXPECT_EQ(UniqueShapeName(mesh, "上げる"), "上げる3");
}

TEST(ShapeKeysTest, MixesShapesIntoANewOne)
{
	Mesh mesh = QuadWithShape();
	mesh.shapes.push_back({"右", false, {{2, {10, 0, 0}, {}}, {3, {10, 0, 0}, {}}}});
	const std::vector<float> weights = {0.5f, 1.0f};
	ASSERT_EQ(AddShapeFromMix(mesh, "まぜ", weights), 2);
	const std::vector<Vec3> moves = Moves(mesh, 2);
	EXPECT_EQ(mesh.shapes[2].deltas.size(), 2u);
	ExpectNear(moves[2], {10, 0, 0});
	ExpectNear(moves[3], {10, 10, 0});

	// 重みが全部 0 なら、動きの無いシェイプになる。
	ASSERT_EQ(AddShapeFromMix(mesh, "まぜ", {}), 3);
	EXPECT_EQ(mesh.shapes[3].name, "まぜ2");
	EXPECT_TRUE(mesh.shapes[3].deltas.empty());
}

TEST(ShapeKeysTest, MirrorsLeftAndRight)
{
	Mesh mesh = QuadWithShape();
	mesh.shapes[0].deltas[0].position = {-5, 20, 0};
	mesh.shapes[0].deltas[0].normal = {-0.5f, 0, 0};
	const int made = AddMirroredShape(mesh, 0, "上げる.R");
	ASSERT_EQ(made, 1);
	const Shape& shape = mesh.shapes[made];
	ASSERT_EQ(shape.deltas.size(), 1u);
	// (-50, 100) の反対側は (50, 100) の頂点 2。
	EXPECT_EQ(shape.deltas[0].vertex, 2u);
	ExpectNear(shape.deltas[0].position, {5, 20, 0});
	ExpectNear(shape.deltas[0].normal, {0.5f, 0, 0});
}

TEST(ShapeKeysTest, MirrorSkipsVerticesWithoutAPartner)
{
	Mesh mesh = QuadWithShape();
	mesh.positions[2].x = 30.0f;
	const int made = AddMirroredShape(mesh, 0, "片側");
	EXPECT_TRUE(mesh.shapes[made].deltas.empty());
}

TEST(ShapeKeysTest, DeletingAndMovingFixTracks)
{
	ModelDocument document = MakeQuad();
	Mesh& mesh = document.meshes[0];
	const std::map<std::string, float> values = {{"a", 0.25f}, {"b", 0.5f}, {"c", 0.75f}};
	Clip clip;
	for (const auto& [name, value] : values)
	{
		SetShapeKey(clip, 0, AddShape(mesh, name), 0.0f, value);
	}
	document.clips.push_back(clip);
	const auto expect_tracks = [&document, &values](std::size_t count)
	{
		const Clip& result = document.clips[0];
		ASSERT_EQ(result.shape_tracks.size(), count);
		for (const ShapeTrack& track : result.shape_tracks)
		{
			const std::string& name = document.meshes[0].shapes[track.shape].name;
			EXPECT_EQ(SampleKeys(track.weight, 0.0f, 0.0f), values.at(name)) << name;
		}
	};

	DeleteShape(document, 0, 1);
	ASSERT_EQ(document.meshes[0].shapes.size(), 2u);
	EXPECT_EQ(document.meshes[0].shapes[1].name, "c");
	expect_tracks(2);

	EXPECT_TRUE(MoveShape(document, 0, 1, 0));
	EXPECT_EQ(document.meshes[0].shapes[0].name, "c");
	expect_tracks(2);
	EXPECT_FALSE(MoveShape(document, 0, 0, 2));
	EXPECT_FALSE(MoveShape(document, 0, 1, 1));
}

TEST(ShapeKeysTest, EditingAShapeKeepsTheBasis)
{
	EditMesh edit = ToEditMesh(QuadWithShape());
	SetActiveShape(edit, 0);
	EXPECT_EQ(edit.active_shape, 0);
	ExpectNear(edit.vertices[3].position, {-50, 120, 0});
	edit.vertices[1].position = edit.vertices[1].position + Vec3{0, -10, 0};

	const Mesh mesh = ToMesh(edit);
	ASSERT_EQ(mesh.positions.size(), 4u);
	ExpectNear(mesh.positions[1], {50, 0, 0});
	ExpectNear(mesh.positions[3], {-50, 100, 0});
	const std::vector<Vec3> moves = Moves(mesh, 0);
	ExpectNear(moves[1], {0, -10, 0});
	ExpectNear(moves[3], {0, 20, 0});

	SetActiveShape(edit, kNone);
	EXPECT_EQ(edit.active_shape, kNone);
	ExpectNear(edit.vertices[1].position, {50, 0, 0});
	ExpectNear(edit.vertices[1].shapes[0], {0, -10, 0});
}

TEST(ShapeKeysTest, NewVerticesFollowTheShapeBeingEdited)
{
	EditMesh edited = ToEditMesh(QuadWithShape());
	SetActiveShape(edited, 0);
	SelectAll(edited, true);
	ASSERT_TRUE(SubdivideSelected(edited, 1));
	EditMesh expected = ToEditMesh(QuadWithShape());
	SelectAll(expected, true);
	ASSERT_TRUE(SubdivideSelected(expected, 1));

	const Mesh a = ToMesh(edited);
	const Mesh b = ToMesh(expected);
	ASSERT_EQ(a.positions.size(), b.positions.size());
	const std::vector<Vec3> moves_a = Moves(a, 0);
	const std::vector<Vec3> moves_b = Moves(b, 0);
	for (std::size_t i = 0; i < a.positions.size(); ++i)
	{
		ExpectNear(a.positions[i], b.positions[i]);
		ExpectNear(moves_a[i], moves_b[i]);
	}
}

TEST(ShapeKeysTest, AppendingWhileEditingAShape)
{
	EditMesh edit = ToEditMesh(QuadWithShape());
	SetActiveShape(edit, 0);
	const EditMesh copy = edit;
	Append(edit, copy, ComposeTransform({200, 0, 0}, {}, {1, 1, 1}));
	EXPECT_EQ(edit.active_shape, 0);
	const Mesh mesh = ToMesh(edit);
	ASSERT_EQ(mesh.positions.size(), 8u);
	ExpectNear(mesh.positions[7], {150, 100, 0});
	ExpectNear(Moves(mesh, 0)[7], {0, 20, 0});
}

TEST(ShapeKeysTest, AddingAShapeWhileEditing)
{
	EditMesh edit = ToEditMesh(QuadWithShape());
	SetActiveShape(edit, 0);
	const int made = AddEditShape(edit, "新しい");
	EXPECT_EQ(made, 1);
	SetActiveShape(edit, made);
	edit.vertices[0].position = edit.vertices[0].position + Vec3{0, 0, 5};
	const Mesh mesh = ToMesh(edit);
	ASSERT_EQ(mesh.shapes.size(), 2u);
	EXPECT_EQ(mesh.shapes[1].name, "新しい");
	ExpectNear(Moves(mesh, 1)[0], {0, 0, 5});
	ExpectNear(Moves(mesh, 0)[3], {0, 20, 0});
	ExpectNear(mesh.positions[0], {-50, 0, 0});
}

TEST(ShapeKeysTest, Mv1OrderFollowsNodes)
{
	ModelDocument document = MakeQuad();
	document.nodes.push_back({.name = "前"});
	Mesh first = QuadWithShape();
	first.node = 1;
	first.shapes.push_back({.name = "空"});
	Mesh second = QuadWithShape();
	second.shapes[0].name = "下";
	Mesh empty;
	empty.node = 0;
	empty.shapes.push_back({"無い", false, {{0, {1, 0, 0}, {}}}});
	document.meshes = {first, second, empty};
	EXPECT_EQ(MeshesInFrameOrder(document), (std::vector<int>{1, 2, 0}));
	EXPECT_EQ(Mv1ShapeOrder(document), (std::vector<std::pair<int, int>>{{1, 0}, {0, 0}}));
}

}  // namespace
