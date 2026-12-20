#include "dxe/mesh_ops.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

#include <gtest/gtest.h>

#include "dxe/primitives.h"
#include "mesh_checks.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

constexpr float kPi = std::numbers::pi_v<float>;

// 中心が point に一番近い面だけを選ぶ。
void SelectFace(EditMesh& mesh, const Vec3& point)
{
	SelectAll(mesh, false);
	const auto nearest = std::ranges::min_element(
	    mesh.faces, {}, [&](const EditFace& f) { return Length(FaceCenter(mesh, f) - point); });
	nearest->selected = true;
	FlushSelection(mesh, SelectMode::kFace);
}

void MoveSelected(EditMesh& mesh, const Vec3& offset)
{
	for (EditVertex& vertex : mesh.vertices)
	{
		if (vertex.selected)
		{
			vertex.position = vertex.position + offset;
		}
	}
}

TEST(PrimitiveTest, ClosedShapesFaceOutward)
{
	const std::map<PrimitiveKind, std::pair<int, float>> expected = {
	    {PrimitiveKind::kCube, {2, 1e6f}},
	    {PrimitiveKind::kUvSphere, {2, 4.0f / 3.0f * kPi * 125000.0f}},
	    {PrimitiveKind::kIcoSphere, {2, 4.0f / 3.0f * kPi * 125000.0f}},
	    {PrimitiveKind::kCylinder, {2, kPi * 250000.0f}},
	    {PrimitiveKind::kCone, {2, kPi * 250000.0f / 3.0f}},
	    {PrimitiveKind::kTorus, {0, 2.0f * kPi * kPi * 37.5f * 12.5f * 12.5f}},
	    {PrimitiveKind::kCapsule, {2, kPi * 625.0f * 50.0f + 4.0f / 3.0f * kPi * 15625.0f}},
	};
	for (const auto& [kind, values] : expected)
	{
		SCOPED_TRACE(PrimitiveName(kind));
		const EditMesh mesh = MakePrimitive(DefaultPrimitive(kind));
		ExpectClosed(mesh);
		ExpectConsistent(mesh);
		EXPECT_EQ(Euler(mesh), values.first);
		// 丸い形は、面で近似した分だけ小さくなる。
		EXPECT_GT(Volume(mesh), values.second * 0.93f);
		EXPECT_LT(Volume(mesh), values.second * 1.001f);
	}
	for (const PrimitiveKind kind :
	     {PrimitiveKind::kPlane, PrimitiveKind::kCircle, PrimitiveKind::kGrid})
	{
		const EditMesh mesh = MakePrimitive(DefaultPrimitive(kind));
		EXPECT_NEAR(FaceNormal(mesh, mesh.faces[0]).y, 1.0f, 1e-4f) << PrimitiveName(kind);
		ExpectConsistent(mesh);
	}
}

TEST(MeshOpsTest, ExtrudeAddsAClosedBlock)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	ASSERT_TRUE(ExtrudeSelected(mesh));
	MoveSelected(mesh, {0, 30, 0});
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
	EXPECT_EQ(mesh.faces.size(), 10u);
	EXPECT_EQ(Euler(mesh), 2);
	EXPECT_NEAR(Volume(mesh), 1.3e6f, 10.0f);
}

TEST(MeshOpsTest, ExtrudingAnAloneFaceMakesABox)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kPlane));
	SelectAll(mesh, true);
	ASSERT_TRUE(ExtrudeSelected(mesh));
	MoveSelected(mesh, {0, 50, 0});
	ExpectClosed(mesh);
	EXPECT_NEAR(Volume(mesh), 5e5f, 10.0f);
}

// 箱の面を押し出した壁は、角が丸く見えないように、壁ごとに 1 つの向きの法線を持つ。
TEST(MeshOpsTest, ExtrudedWallsAreFlat)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube));
	SelectAll(mesh, false);
	mesh.faces[0].selected = true;
	const Vec3 normal = FaceNormal(mesh, mesh.faces[0]);
	FlushSelection(mesh, SelectMode::kFace);
	ASSERT_TRUE(ExtrudeSelected(mesh));
	for (EditVertex& vertex : mesh.vertices)
	{
		if (vertex.selected)
		{
			vertex.position = vertex.position + normal * 40.0f;
		}
	}
	RecalculateNormals(mesh);
	for (const EditFace& face : mesh.faces)
	{
		for (const EditCorner& corner : face.corners)
		{
			EXPECT_GT(Dot(corner.normal, FaceNormal(mesh, face)), 0.999f);
		}
	}
}

TEST(MeshOpsTest, ExtrudesEdgesAndVertices)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kPlane));
	SelectAll(mesh, false);
	mesh.selected_edges = {MakeEdge(0, 1)};
	FlushSelection(mesh, SelectMode::kEdge);
	ASSERT_TRUE(ExtrudeSelected(mesh));
	MoveSelected(mesh, {0, 0, 40});
	EXPECT_EQ(mesh.faces.size(), 2u);
	EXPECT_NEAR(FaceNormal(mesh, mesh.faces[1]).y, 1.0f, 1e-4f);

	SelectAll(mesh, false);
	mesh.vertices[0].selected = true;
	FlushSelection(mesh, SelectMode::kVertex);
	ASSERT_TRUE(ExtrudeSelected(mesh));
	EXPECT_EQ(mesh.wires.size(), 1u);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 1);
}

TEST(MeshOpsTest, InsetKeepsTheOutlineAndInterpolatesUv)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	ASSERT_TRUE(InsetSelected(mesh, 10.0f, 0.0f, false));
	ExpectClosed(mesh);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	EXPECT_NEAR(Area(mesh), 6e4f, 1.0f);
	const auto top = std::ranges::find_if(mesh.faces, &EditFace::selected);
	ASSERT_NE(top, mesh.faces.end());
	for (const EditCorner& corner : top->corners)
	{
		EXPECT_NEAR(std::abs(mesh.vertices[corner.vertex].position.x), 40.0f, 1e-3f);
		EXPECT_NEAR(std::abs(corner.uv[0].x - 0.5f), 0.4f, 1e-4f);
	}
}

TEST(MeshOpsTest, InsetIndividualFaces)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, true);
	ASSERT_TRUE(InsetSelected(mesh, 10.0f, 5.0f, true));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 30u);
	EXPECT_GT(Volume(mesh), 1e6f);
}

TEST(MeshOpsTest, BevelRoundsEveryEdgeOfACube)
{
	for (const int segments : {1, 2, 5})
	{
		SCOPED_TRACE(segments);
		EditMesh mesh = Cube();
		SelectAll(mesh, true);
		ASSERT_TRUE(BevelSelected(mesh, 10.0f, segments));
		ExpectClosed(mesh);
		ExpectConsistent(mesh);
		EXPECT_EQ(Euler(mesh), 2);
		// 6 面と、12 本の辺の帯と、8 つの角。
		EXPECT_EQ(mesh.faces.size(), static_cast<std::size_t>(6 + 12 * segments + 8));
		EXPECT_LT(Volume(mesh), 1e6f);
		EXPECT_GT(Volume(mesh), 0.9e6f);
	}
}

TEST(MeshOpsTest, BevelOneEdge)
{
	EditMesh mesh = Cube();
	const Topology topology(mesh);
	SelectAll(mesh, false);
	mesh.selected_edges = {topology.edges.begin()->first};
	FlushSelection(mesh, SelectMode::kEdge);
	ASSERT_TRUE(BevelSelected(mesh, 20.0f, 1));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 7u);
	// 一辺 20 の直角三角形の柱が無くなる。
	EXPECT_NEAR(Volume(mesh), 1e6f - 200.0f * 100.0f, 20.0f);
}

TEST(MeshOpsTest, BevelWorksOnRoundMeshes)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kCylinder));
	mesh.selected_edges.clear();
	for (const auto& [edge, flags] : mesh.marks)
	{
		mesh.selected_edges.insert(edge);
	}
	FlushSelection(mesh, SelectMode::kEdge);
	ASSERT_TRUE(BevelSelected(mesh, 5.0f, 3));
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
}

TEST(MeshOpsTest, LoopCutGoesAroundACube)
{
	EditMesh mesh = Cube();
	const Topology topology(mesh);
	const EdgeKey edge = topology.edges.begin()->first;
	ASSERT_TRUE(LoopCut(mesh, edge, 2, 0.0f));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 14u);
	EXPECT_EQ(mesh.selected_edges.size(), 8u);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	// できた輪は、1 本の辺からたどれる。
	const Topology after(mesh);
	EXPECT_EQ(FindEdgeLoop(after, *mesh.selected_edges.begin()).size(), 4u);
}

TEST(MeshOpsTest, SubdivideKeepsTheShape)
{
	for (const PrimitiveKind kind : {PrimitiveKind::kCube, PrimitiveKind::kIcoSphere})
	{
		EditMesh mesh = MakePrimitive(DefaultPrimitive(kind));
		const std::size_t faces = mesh.faces.size();
		const float volume = Volume(mesh);
		SelectAll(mesh, true);
		ASSERT_TRUE(SubdivideSelected(mesh, 2));
		ExpectClosed(mesh);
		ExpectConsistent(mesh);
		EXPECT_EQ(mesh.faces.size(), faces * 9);
		EXPECT_NEAR(Volume(mesh), volume, volume * 1e-3f);
	}
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	ASSERT_TRUE(SubdivideSelected(mesh, 1));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 9u);
}

TEST(MeshOpsTest, DissolveUndoesSubdivide)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, true);
	SubdivideSelected(mesh, 1);
	SelectAll(mesh, false);
	for (EditVertex& vertex : mesh.vertices)
	{
		const Vec3& p = vertex.position;
		const int edges = (std::abs(p.x) > 49) + (std::abs(p.y) > 49) + (std::abs(p.z) > 49);
		vertex.selected = edges < 3;
	}
	// 面の真ん中と辺の真ん中を、別々に溶かす。
	EditMesh centers = mesh;
	for (EditVertex& vertex : centers.vertices)
	{
		const Vec3& p = vertex.position;
		const int edges = (std::abs(p.x) > 49) + (std::abs(p.y) > 49) + (std::abs(p.z) > 49);
		vertex.selected = edges == 1;
	}
	FlushSelection(centers, SelectMode::kVertex);
	ASSERT_TRUE(DissolveSelected(centers, SelectMode::kVertex));
	ExpectClosed(centers);
	EXPECT_EQ(centers.faces.size(), 6u);
	EXPECT_NEAR(Volume(centers), 1e6f, 10.0f);
}

TEST(MeshOpsTest, DissolveEdgesRemovesLeftoverVertices)
{
	EditMesh mesh = Cube();
	LoopCut(mesh, Topology(mesh).edges.begin()->first, 1, 0.0f);
	EXPECT_EQ(mesh.vertices.size(), 12u);
	ASSERT_TRUE(DissolveSelected(mesh, SelectMode::kEdge));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.vertices.size(), 8u);
	EXPECT_EQ(mesh.faces.size(), 6u);
}

TEST(MeshOpsTest, DeleteAndFillRestoreAFace)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {50, 0, 0});
	ASSERT_TRUE(DeleteSelected(mesh, DeleteKind::kFaces));
	EXPECT_EQ(mesh.faces.size(), 5u);
	SelectBoundary(mesh);
	EXPECT_EQ(mesh.selected_edges.size(), 4u);
	ASSERT_TRUE(FillSelected(mesh));
	ExpectClosed(mesh);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
}

TEST(MeshOpsTest, HidesTheOutlineOfSelectedVertices)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, false);
	mesh.vertices[2].selected = true;
	FlushSelection(mesh, SelectMode::kVertex);
	ASSERT_TRUE(SetOutlineShown(mesh, false));
	EXPECT_TRUE(mesh.has_outline);
	EXPECT_EQ(mesh.vertices[2].outline, 0.0f);
	EXPECT_EQ(mesh.vertices[3].outline, 1.0f);
	// もう出していないので、変わらない。
	EXPECT_FALSE(SetOutlineShown(mesh, false));

	// メッシュに戻すと、その頂点から分かれた頂点だけが 0。
	const Mesh out = ToMesh(mesh);
	ASSERT_EQ(out.outline_scales.size(), out.positions.size());
	for (std::size_t i = 0; i < out.positions.size(); ++i)
	{
		const bool same = Length(out.positions[i] - mesh.vertices[2].position) < 1e-4f;
		EXPECT_EQ(out.outline_scales[i], same ? 0.0f : 1.0f) << i;
	}

	SelectAll(mesh, true);
	SelectNoOutline(mesh);
	EXPECT_TRUE(mesh.vertices[2].selected);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 1);
	// 全部の頂点で出すなら、頂点ごとの値は持たない。
	ASSERT_TRUE(SetOutlineShown(mesh, true));
	EXPECT_FALSE(mesh.has_outline);
	EXPECT_TRUE(ToMesh(mesh).outline_scales.empty());
}

TEST(MeshOpsTest, BridgeJoinsTwoCubes)
{
	EditMesh mesh = Cube();
	EditMesh other = Cube();
	Append(mesh, other, ComposeTransform({200, 0, 0}, {}, {1, 1, 1}));
	EXPECT_EQ(mesh.materials.size(), 1u);
	SelectAll(mesh, false);
	for (EditFace& face : mesh.faces)
	{
		const Vec3 center = FaceCenter(mesh, face);
		face.selected = std::abs(center.x - 50) < 1 || std::abs(center.x - 150) < 1;
	}
	FlushSelection(mesh, SelectMode::kFace);
	ASSERT_TRUE(BridgeSelected(mesh));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 14u);
	EXPECT_NEAR(Volume(mesh), 3e6f, 30.0f);
}

TEST(MeshOpsTest, BridgeJoinsRingsOfDifferentSizes)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kCylinder, .segments = 12});
	const EditMesh other = MakePrimitive({.kind = PrimitiveKind::kCylinder, .segments = 8});
	Append(mesh, other, ComposeTransform({0, 300, 0}, {}, {1, 1, 1}));
	SelectAll(mesh, false);
	for (EditFace& face : mesh.faces)
	{
		const float y = FaceCenter(mesh, face).y;
		face.selected = std::abs(y - 50) < 1 || std::abs(y - 250) < 1;
	}
	FlushSelection(mesh, SelectMode::kFace);
	ASSERT_TRUE(BridgeSelected(mesh));
	ExpectClosed(mesh);
	EXPECT_EQ(Euler(mesh), 2);
}

TEST(MeshOpsTest, MergeByDistanceWeldsSeparateFaces)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	ASSERT_TRUE(SplitSelected(mesh));
	EXPECT_EQ(mesh.vertices.size(), 12u);
	EXPECT_EQ(MergeByDistance(mesh, 0.01f, false), 4);
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.vertices.size(), 8u);
}

TEST(MeshOpsTest, CollapsingAFaceKeepsTheMeshClosed)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	ASSERT_TRUE(MergeSelected(mesh, MergeTo::kCenter));
	ExpectClosed(mesh);
	// 四角すいになる。
	EXPECT_EQ(mesh.vertices.size(), 5u);
	EXPECT_NEAR(Volume(mesh), 1e6f / 3.0f, 10.0f);
}

TEST(MeshOpsTest, BisectCutsAndFills)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kUvSphere));
	const float volume = Volume(mesh);
	ASSERT_TRUE(BisectByPlane(mesh, {0, 0, 0}, {0.3f, 1, 0.2f}, true));
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
	EXPECT_NEAR(Volume(mesh), volume * 0.5f, volume * 0.01f);
}

TEST(MeshOpsTest, CutByPlaneKeepsTheSurface)
{
	EditMesh mesh = Cube();
	ASSERT_TRUE(CutByPlane(mesh, {0, 10, 0}, {0, 1, 0}, {}));
	ExpectClosed(mesh);
	EXPECT_EQ(mesh.faces.size(), 10u);
	EXPECT_EQ(mesh.selected_edges.size(), 4u);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
}

TEST(MeshOpsTest, SymmetrizeMirrorsWeights)
{
	EditMesh mesh = Cube();
	mesh.bones = {{0, {}}, {1, {}}};
	for (EditVertex& vertex : mesh.vertices)
	{
		vertex.weights = {{0, 1.0f}};
		vertex.position.x += vertex.position.x > 0 ? 30.0f : 0.0f;
	}
	ASSERT_TRUE(Symmetrize(mesh, 0, true, {1, 0}));
	ExpectClosed(mesh);
	EXPECT_NEAR(Volume(mesh), 1.6e6f, 20.0f);
	for (const EditVertex& vertex : mesh.vertices)
	{
		if (std::abs(vertex.position.x) > 1.0f)
		{
			ASSERT_EQ(vertex.weights.size(), 1u);
			EXPECT_EQ(vertex.weights[0].first, vertex.position.x > 0 ? 0 : 1);
		}
		else
		{
			EXPECT_EQ(vertex.weights.size(), 2u);
		}
	}
}

TEST(MeshOpsTest, FaceOutsideRepairsFlippedFaces)
{
	EditMesh mesh = Cube();
	SelectFace(mesh, {0, 50, 0});
	FlipSelected(mesh);
	SelectAll(mesh, true);
	ASSERT_TRUE(FaceOutside(mesh));
	ExpectClosed(mesh);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
}

TEST(MeshOpsTest, TrianglesToQuadsUndoesTriangulate)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kGrid));
	SelectAll(mesh, true);
	ASSERT_TRUE(TriangulateSelected(mesh));
	EXPECT_EQ(mesh.faces.size(), 200u);
	ASSERT_TRUE(TrianglesToQuads(mesh, 40.0f));
	EXPECT_EQ(mesh.faces.size(), 100u);
	EXPECT_NEAR(Area(mesh), 1e4f, 1.0f);
}

TEST(MeshOpsTest, SpinMakesARing)
{
	EditMesh mesh;
	mesh.materials = {0};
	for (const float y : {0.0f, 10.0f})
	{
		mesh.vertices.push_back({.position = {50, y, 0}, .selected = true});
	}
	mesh.wires = {MakeEdge(0, 1)};
	FlushSelection(mesh, SelectMode::kVertex);
	ASSERT_TRUE(SpinSelected(mesh, {}, {0, 1, 0}, 2.0f * kPi, 16));
	EXPECT_EQ(mesh.faces.size(), 16u);
	EXPECT_EQ(mesh.vertices.size(), 32u);
}

TEST(MeshOpsTest, SelectionGrowsAndShrinks)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kGrid));
	SelectAll(mesh, false);
	mesh.vertices[60].selected = true;
	FlushSelection(mesh, SelectMode::kVertex);
	SelectMore(mesh);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 9);
	SelectLess(mesh);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 1);
	SelectLinked(mesh);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 121);
}

}  // namespace
