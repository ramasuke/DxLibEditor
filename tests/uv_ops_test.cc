#include "dxe/uv_ops.h"

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>

#include <gtest/gtest.h>

#include "dxe/mesh_ops.h"
#include "dxe/primitives.h"
#include "mesh_checks.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

constexpr float kPi = std::numbers::pi_v<float>;

struct Stretch
{
	// 形に対する UV の伸び方の、一番大きい所と小さい所の比。
	float ratio = 1.0f;
	// 角度のずれの、一番大きいところ (ラジアン)。
	float angle = 0.0f;
	bool flipped = false;
};
Stretch MeasureStretch(const EditMesh& mesh)
{
	Stretch out;
	float low = 1e30f;
	float high = 0.0f;
	for (const EditFace& face : mesh.faces)
	{
		for (const auto& t : Triangulate(mesh, face))
		{
			std::array<Vec3, 3> p;
			std::array<Vec3, 3> q;
			for (int i = 0; i < 3; ++i)
			{
				p[i] = mesh.vertices[face.corners[t[i]].vertex].position;
				const Vec2& uv = face.corners[t[i]].uv[0];
				q[i] = {uv.x, -uv.y, 0.0f};
			}
			const float area = Length(Cross(p[1] - p[0], p[2] - p[0]));
			const float uv_area = Cross(q[1] - q[0], q[2] - q[0]).z;
			out.flipped = out.flipped || uv_area <= 0.0f;
			low = std::min(low, uv_area / area);
			high = std::max(high, uv_area / area);
			for (int i = 0; i < 3; ++i)
			{
				const auto angle = [i](const std::array<Vec3, 3>& v)
				{
					const Vec3 a = Normalize(v[(i + 1) % 3] - v[i]);
					const Vec3 b = Normalize(v[(i + 2) % 3] - v[i]);
					return std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f));
				};
				out.angle = std::max(out.angle, std::abs(angle(p) - angle(q)));
			}
		}
	}
	out.ratio = high / low;
	return out;
}

void ExpectInsideUnitSquare(const EditMesh& mesh)
{
	for (const EditFace& face : mesh.faces)
	{
		for (const EditCorner& corner : face.corners)
		{
			ASSERT_GE(corner.uv[0].x, -1e-4f);
			ASSERT_GE(corner.uv[0].y, -1e-4f);
			ASSERT_LE(corner.uv[0].x, 1.0001f);
			ASSERT_LE(corner.uv[0].y, 1.0001f);
		}
	}
}

// 島を囲む四角どうしが重なっていないか。
void ExpectNoOverlap(const EditMesh& mesh)
{
	const std::vector<int> islands = UvIslands(mesh, 0);
	std::map<int, std::array<float, 4>> boxes;
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		auto& box = boxes.try_emplace(islands[f], std::array{9.0f, 9.0f, -9.0f, -9.0f}).first->second;
		for (const EditCorner& corner : mesh.faces[f].corners)
		{
			box[0] = std::min(box[0], corner.uv[0].x);
			box[1] = std::min(box[1], corner.uv[0].y);
			box[2] = std::max(box[2], corner.uv[0].x);
			box[3] = std::max(box[3], corner.uv[0].y);
		}
	}
	for (const auto& [i, a] : boxes)
	{
		for (const auto& [j, b] : boxes)
		{
			EXPECT_TRUE(i >= j || a[2] <= b[0] || b[2] <= a[0] || a[3] <= b[1] || b[3] <= a[1])
			    << i << " と " << j;
		}
	}
}

void SelectEdges(EditMesh& mesh, const std::function<bool(const Vec3&, const Vec3&)>& wanted)
{
	SelectAll(mesh, false);
	for (const auto& [edge, around] : Topology(mesh).edges)
	{
		if (wanted(mesh.vertices[EdgeA(edge)].position, mesh.vertices[EdgeB(edge)].position))
		{
			mesh.selected_edges.insert(edge);
		}
	}
	FlushSelection(mesh, SelectMode::kEdge);
}

TEST(Unwrap, OpensATubeWithoutStretch)
{
	// 上下のふたを外した円柱に、縦の切れ目を 1 本入れる。開くと長方形になる。
	EditMesh mesh = MakePrimitive(
	    {.kind = PrimitiveKind::kCylinder, .size = 100.0f, .height = 100.0f, .segments = 24});
	std::erase_if(mesh.faces, [&](const EditFace& f) { return std::abs(FaceNormal(mesh, f).y) > 0.5f; });
	mesh.marks.clear();
	const Vec3 first = mesh.vertices[mesh.faces[0].corners[0].vertex].position;
	SelectEdges(mesh,
	            [&](const Vec3& a, const Vec3& b)
	            {
		            return std::abs(a.x - first.x) < 0.01f && std::abs(a.z - first.z) < 0.01f &&
		                   std::abs(b.x - first.x) < 0.01f && std::abs(b.z - first.z) < 0.01f;
	            });
	ASSERT_TRUE(SetSeam(mesh, true));
	SelectAll(mesh, true);
	ASSERT_TRUE(UnwrapUv(mesh, 0, 0.0f));
	const Stretch stretch = MeasureStretch(mesh);
	EXPECT_FALSE(stretch.flipped);
	EXPECT_LT(stretch.ratio, 1.01f);
	EXPECT_LT(stretch.angle, 0.01f);
	ExpectInsideUnitSquare(mesh);
	EXPECT_EQ(std::ranges::max(UvIslands(mesh, 0)), 0);
}

TEST(Unwrap, KeepsAnglesOnACurvedSheet)
{
	// 半球を、切れ目なしで広げる。面積はゆがむが、角度はほとんど変わらない。
	EditMesh mesh = MakePrimitive(
	    {.kind = PrimitiveKind::kUvSphere, .size = 100.0f, .segments = 32, .rings = 16});
	std::erase_if(mesh.faces, [&](const EditFace& f) { return FaceCenter(mesh, f).y < 0.0f; });
	mesh.Compact(false);
	mesh.marks.clear();
	SelectAll(mesh, true);
	ASSERT_TRUE(UnwrapUv(mesh, 0, 0.01f));
	const Stretch stretch = MeasureStretch(mesh);
	EXPECT_FALSE(stretch.flipped);
	// 平らな四角形 1 枚の中では曲がれないので、分け方の粗さ (11 度) の分だけ残る。
	EXPECT_LT(stretch.angle, 0.16f);
	ExpectInsideUnitSquare(mesh);
	EXPECT_EQ(std::ranges::max(UvIslands(mesh, 0)), 0);
}

TEST(Unwrap, ClosedShapesAreSplitByDirection)
{
	EditMesh mesh = Cube();
	mesh.marks.clear();
	SelectAll(mesh, true);
	ASSERT_TRUE(UnwrapUv(mesh, 0, 0.02f));
	EXPECT_EQ(std::ranges::max(UvIslands(mesh, 0)), 5);
	const Stretch stretch = MeasureStretch(mesh);
	EXPECT_FALSE(stretch.flipped);
	EXPECT_LT(stretch.ratio, 1.001f);
	ExpectInsideUnitSquare(mesh);
	ExpectNoOverlap(mesh);
}

TEST(Unwrap, OnlySelectedFacesChange)
{
	EditMesh mesh = Cube();
	const EditMesh before = mesh;
	SelectAll(mesh, false);
	mesh.faces[2].selected = true;
	ASSERT_TRUE(UnwrapUv(mesh, 0, 0.0f));
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (std::size_t i = 0; f != 2 && i < 4; ++i)
		{
			EXPECT_EQ(mesh.faces[f].corners[i].uv[0], before.faces[f].corners[i].uv[0]);
		}
	}
	SelectAll(mesh, false);
	EXPECT_FALSE(UnwrapUv(mesh, 0, 0.0f));
}

TEST(SmartProject, CoversATorus)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kTorus));
	SelectAll(mesh, true);
	ASSERT_TRUE(SmartProjectUv(mesh, 0, 50.0f, 0.005f));
	const Stretch stretch = MeasureStretch(mesh);
	EXPECT_FALSE(stretch.flipped);
	// 50 度までしか傾かないので、縮みは cos 50° = 0.64 まで (平均の向きとのずれで少し増える)。
	EXPECT_LT(stretch.ratio, 3.0f);
	ExpectInsideUnitSquare(mesh);
	ExpectNoOverlap(mesh);
}

TEST(Project, BoxCylinderSphere)
{
	EditMesh box = Cube();
	SelectAll(box, true);
	ASSERT_TRUE(ProjectUv(box, 0, {.kind = UvProjection::kBox, .size = 50.0f}));
	const Stretch stretch = MeasureStretch(box);
	EXPECT_FALSE(stretch.flipped);
	EXPECT_LT(stretch.ratio, 1.001f);
	// 1 辺 100 に、50 の画像が 2 枚並ぶ。
	EXPECT_NEAR(std::abs(box.faces[0].corners[0].uv[0].x - box.faces[0].corners[2].uv[0].x), 2.0f, 1e-3f);

	EditMesh tube = MakePrimitive({.kind = PrimitiveKind::kCylinder, .segments = 16});
	std::erase_if(tube.faces, [&](const EditFace& f) { return std::abs(FaceNormal(tube, f).y) > 0.5f; });
	SelectAll(tube, true);
	ASSERT_TRUE(ProjectUv(tube, 0, {.kind = UvProjection::kCylinder}));
	for (const EditFace& face : tube.faces)
	{
		float low = 9.0f;
		float high = -9.0f;
		for (const EditCorner& corner : face.corners)
		{
			low = std::min(low, corner.uv[0].x);
			high = std::max(high, corner.uv[0].x);
		}
		// 継ぎ目をまたぐ面も、ほかと同じ幅。
		EXPECT_NEAR(high - low, 1.0f / 16.0f, 1e-3f);
	}
	EXPECT_FALSE(MeasureStretch(tube).flipped);

	EditMesh ball = MakePrimitive({.kind = PrimitiveKind::kUvSphere, .segments = 16, .rings = 8});
	SelectAll(ball, true);
	ASSERT_TRUE(ProjectUv(ball, 0, {.kind = UvProjection::kSphere}));
	EXPECT_FALSE(MeasureStretch(ball).flipped);
}

TEST(Pack, KeepsTheRelativeSize)
{
	EditMesh mesh = Cube();
	Append(mesh, Cube(), ComposeTransform({300, 0, 0}, {}, {0.25f, 0.25f, 0.25f}));
	SelectAll(mesh, true);
	ASSERT_TRUE(SmartProjectUv(mesh, 0, 30.0f, 0.01f));
	EXPECT_LT(MeasureStretch(mesh).ratio, 1.01f);
	// 島の大きさをばらばらにしてから、そろえ直す。
	const std::vector<int> islands = UvIslands(mesh, 0);
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			corner.uv[0].x *= 1.0f + static_cast<float>(islands[f]);
			corner.uv[0].y *= 1.0f + static_cast<float>(islands[f]);
		}
	}
	EXPECT_GT(MeasureStretch(mesh).ratio, 2.0f);
	ASSERT_TRUE(AverageUvScale(mesh, 0));
	EXPECT_LT(MeasureStretch(mesh).ratio, 1.01f);
	ASSERT_TRUE(PackUv(mesh, 0, 0.01f, true));
	ExpectInsideUnitSquare(mesh);
	ExpectNoOverlap(mesh);
}

TEST(UvSeams, RoundTrip)
{
	EditMesh mesh = Cube();
	mesh.marks.clear();
	SelectAll(mesh, true);
	ASSERT_TRUE(SmartProjectUv(mesh, 0, 30.0f, 0.01f));
	ASSERT_TRUE(SeamsFromUv(mesh, 0));
	EXPECT_EQ(std::ranges::count_if(mesh.marks, [](const auto& m) { return m.second.seam; }), 12);
	EXPECT_FALSE(SeamsFromSharp(mesh));
}

TEST(UvEdit, TransformStitchAlign)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kGrid, .size = 100.0f, .segments = 2, .rings = 1});
	SelectAll(mesh, true);
	ASSERT_EQ(mesh.faces.size(), 2u);
	EXPECT_FALSE(TransformUv(mesh, 0, {.move = {1, 0}}));
	// 1 枚目だけを少し動かすと、島が 2 つに分かれる。
	for (EditCorner& corner : mesh.faces[0].corners)
	{
		corner.uv_selected = true;
	}
	ASSERT_TRUE(TransformUv(mesh, 0, {.move = {0.01f, 0.0f}}));
	EXPECT_EQ(std::ranges::max(UvIslands(mesh, 0)), 1);
	SelectUvIslands(mesh, 0);
	EXPECT_FALSE(mesh.faces[1].corners[0].uv_selected);
	for (EditCorner& corner : mesh.faces[1].corners)
	{
		corner.uv_selected = true;
	}
	ASSERT_TRUE(StitchUv(mesh, 0, 0.02f));
	EXPECT_EQ(std::ranges::max(UvIslands(mesh, 0)), 0);

	const Vec2 before = mesh.faces[0].corners[0].uv[0];
	ASSERT_TRUE(TransformUv(mesh, 0, {.center = before, .radians = kPi * 0.5f}));
	EXPECT_NEAR(mesh.faces[0].corners[0].uv[0].x, before.x, 1e-5f);
	ASSERT_TRUE(AlignUv(mesh, 0, true));
	EXPECT_EQ(mesh.faces[0].corners[0].uv[0].y, mesh.faces[1].corners[2].uv[0].y);
}

TEST(UvRelax, EvensOutInnerPoints)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kGrid, .size = 100.0f, .segments = 6, .rings = 6});
	const EditMesh even = mesh;
	SelectAll(mesh, true);
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			Vec2& uv = corner.uv[0];
			const float inside = uv.x * (1.0f - uv.x) * uv.y * (1.0f - uv.y) * 2.0f;
			uv = {uv.x + inside * 0.3f, uv.y - inside * 0.2f};
		}
	}
	ASSERT_TRUE(RelaxUv(mesh, 0, 200));
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (std::size_t i = 0; i < 4; ++i)
		{
			EXPECT_NEAR(mesh.faces[f].corners[i].uv[0].x, even.faces[f].corners[i].uv[0].x, 1e-3f);
			EXPECT_NEAR(mesh.faces[f].corners[i].uv[0].y, even.faces[f].corners[i].uv[0].y, 1e-3f);
		}
	}
}

}  // namespace
