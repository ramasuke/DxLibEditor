#include "dxe/modifiers.h"

#include <array>
#include <cmath>
#include <numbers>
#include <random>

#include <gtest/gtest.h>

#include "dxe/mesh_ops.h"
#include "dxe/primitives.h"
#include "mesh_checks.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

constexpr float kPi = std::numbers::pi_v<float>;

Mat4 Move(const Vec3& offset) { return ComposeTransform(offset, {}, {1, 1, 1}); }

TEST(Subdivide, RoundsACube)
{
	EditMesh mesh = Cube();
	mesh.marks.clear();
	ASSERT_TRUE(SubdivideSurface(mesh, 1, true));
	// 角は (面の点 + 2 × 辺の真ん中) / 3 で、元の 5/9 の所に来る。
	EXPECT_NEAR(Length(mesh.vertices[0].position), 50.0f * std::sqrt(3.0f) * 5.0f / 9.0f, 1e-3f);
	ASSERT_TRUE(SubdivideSurface(mesh, 1, true));
	EXPECT_EQ(mesh.faces.size(), 6u * 16u);
	EXPECT_EQ(Euler(mesh), 2);
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
}

TEST(Subdivide, KeepsSharpEdges)
{
	EditMesh mesh = Cube();
	SharpenByAngle(mesh, 30.0f);
	ASSERT_TRUE(SubdivideSurface(mesh, 2, true));
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	// 分けた辺もシャープのまま。
	EXPECT_EQ(mesh.marks.size(), 12u * 4u);
}

TEST(Subdivide, KeepsWeights)
{
	EditMesh mesh = ToEditMesh(MakeSkinnedStrip().meshes[0]);
	ASSERT_TRUE(SubdivideSurface(mesh, 1, true));
	for (const EditVertex& vertex : mesh.vertices)
	{
		float sum = 0.0f;
		for (const auto& [bone, weight] : vertex.weights)
		{
			sum += weight;
		}
		EXPECT_NEAR(sum, 1.0f, 1e-4f);
	}
	ExpectConsistent(mesh);
}

TEST(Decimate, KeepsTheShapeOfASphere)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kIcoSphere, .size = 100.0f, .rings = 4});
	const std::size_t before = mesh.faces.size();
	const float volume = Volume(mesh);
	mesh.marks.clear();
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			corner.uv = {};
		}
	}
	ASSERT_TRUE(Decimate(mesh, 0.25f));
	EXPECT_LE(mesh.faces.size(), before / 4 + 1);
	EXPECT_GE(mesh.faces.size(), before / 4 - 2);
	EXPECT_NEAR(Volume(mesh), volume, volume * 0.04f);
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
}

TEST(Decimate, FlatPartsGoFirst)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, true);
	SubdivideSelected(mesh, 7);
	ASSERT_TRUE(Decimate(mesh, 0.05f));
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	EXPECT_NEAR(Area(mesh), 6e4f, 1.0f);
	ExpectClosed(mesh);
}

TEST(Decimate, UvStaysInPlace)
{
	// 平らな板では、減らしても UV は位置のとおりに並んでいるはず。
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kGrid, .size = 100.0f, .segments = 16, .rings = 16});
	std::vector<std::pair<Vec3, Vec2>> before;
	ASSERT_TRUE(Decimate(mesh, 0.1f));
	EXPECT_NEAR(Area(mesh), 1e4f, 1.0f);
	const EditCorner& origin = mesh.faces[0].corners[0];
	const Vec3 p0 = mesh.vertices[origin.vertex].position;
	for (const EditFace& face : mesh.faces)
	{
		for (const EditCorner& corner : face.corners)
		{
			const Vec3 p = mesh.vertices[corner.vertex].position;
			EXPECT_NEAR(std::abs(corner.uv[0].x - origin.uv[0].x), std::abs(p.x - p0.x) / 100.0f, 1e-3f);
			EXPECT_NEAR(std::abs(corner.uv[0].y - origin.uv[0].y), std::abs(p.z - p0.z) / 100.0f, 1e-3f);
		}
	}
}

TEST(Solidify, GivesAPlateThickness)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kPlane, .size = 100.0f});
	ASSERT_TRUE(Solidify(mesh, 10.0f, -1.0f));
	EXPECT_EQ(mesh.faces.size(), 6u);
	EXPECT_NEAR(Volume(mesh), 1e5f, 1.0f);
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
}

TEST(Solidify, HollowsACube)
{
	EditMesh mesh = Cube();
	ASSERT_TRUE(Solidify(mesh, 10.0f, -1.0f));
	// 角でも厚みがそろうので、中は 1 辺 80 の空洞になる。
	EXPECT_NEAR(Volume(mesh), 1e6f - 512000.0f, 50.0f);
	ExpectClosed(mesh);
}

TEST(Array, LinesAndRings)
{
	EditMesh line = Cube();
	ASSERT_TRUE(ArrayLine(line, 0, 150.0f, 4));
	EXPECT_EQ(line.faces.size(), 24u);
	EXPECT_NEAR(Volume(line), 4e6f, 10.0f);
	EXPECT_EQ(line.materials.size(), Cube().materials.size());

	EditMesh ring = Cube();
	for (EditVertex& vertex : ring.vertices)
	{
		vertex.position.x += 300.0f;
	}
	ASSERT_TRUE(ArrayRing(ring, 1, 6));
	Vec3 center;
	for (const EditVertex& vertex : ring.vertices)
	{
		center = center + vertex.position * (1.0f / static_cast<float>(ring.vertices.size()));
	}
	EXPECT_NEAR(center.x, 0.0f, 0.01f);
	EXPECT_NEAR(center.z, 0.0f, 0.01f);
}

TEST(Deform, BendsIntoAQuarterCircle)
{
	EditMesh mesh = MakePrimitive({.kind = PrimitiveKind::kCylinder, .size = 10.0f, .height = 100.0f});
	SelectAll(mesh, true);
	for (int i = 1; i < 8; ++i)
	{
		CutByPlane(mesh, {0, -50.0f + 12.5f * static_cast<float>(i), 0}, {0, 1, 0}, {});
	}
	SelectAll(mesh, true);
	ASSERT_TRUE(DeformSelected(mesh, DeformKind::kBend, 1, kPi / 2.0f));
	// 円柱の軸の先は、半径 100 / (π/2) の円に沿って 90 度まわった所に行く。
	const float radius = 100.0f / (kPi / 2.0f);
	float nearest = 1e9f;
	for (const EditFace& face : mesh.faces)
	{
		const Vec3 center = FaceCenter(mesh, face);
		nearest = std::min(nearest, Length(center - Vec3{0, -50.0f + radius, radius}));
	}
	EXPECT_LT(nearest, 0.5f);
	ExpectClosed(mesh);
}

TEST(Deform, TwistsAndTapers)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, true);
	ASSERT_TRUE(DeformSelected(mesh, DeformKind::kTaper, 1, -0.5f));
	// 上の辺が半分の四角すい台。h/3 (A + √AB + B)。
	EXPECT_NEAR(Volume(mesh), 100.0f / 3.0f * (10000.0f + 5000.0f + 2500.0f), 10.0f);
	ASSERT_TRUE(DeformSelected(mesh, DeformKind::kTwist, 1, 0.3f));
	ExpectClosed(mesh);
}

TEST(Wireframe, LeavesOnlyTheEdges)
{
	EditMesh mesh = Cube();
	ASSERT_TRUE(MakeWireframe(mesh, 10.0f));
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
	EXPECT_GT(Volume(mesh), 0.0f);
	EXPECT_LT(Volume(mesh), 2.5e5f);
	// 立方体の面 6 枚に穴が空いた形。穴が 6 つなので 2 − 2 × 5。
	EXPECT_EQ(Euler(mesh), -8);
}

TEST(ConvexHull, WrapsPoints)
{
	EditMesh mesh = Cube();
	std::mt19937 engine(1);
	std::uniform_real_distribution<float> random(-49.0f, 49.0f);
	for (int i = 0; i < 500; ++i)
	{
		mesh.vertices.push_back({.position = {random(engine), random(engine), random(engine)}});
	}
	ASSERT_TRUE(MakeConvexHull(mesh));
	EXPECT_EQ(mesh.vertices.size(), 8u);
	EXPECT_EQ(mesh.faces.size(), 6u);
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
}

TEST(ConvexHull, HandlesManyPointsOnOnePlane)
{
	EditMesh mesh = Cube();
	SelectAll(mesh, true);
	SubdivideSelected(mesh, 5);
	ASSERT_TRUE(MakeConvexHull(mesh));
	EXPECT_NEAR(Volume(mesh), 1e6f, 10.0f);
	ExpectClosed(mesh);

	EditMesh torus = MakePrimitive(DefaultPrimitive(PrimitiveKind::kTorus));
	const float volume = Volume(torus);
	ASSERT_TRUE(MakeConvexHull(torus));
	EXPECT_GT(Volume(torus), volume);
	EXPECT_EQ(Euler(torus), 2);
	ExpectClosed(torus);
}

TEST(Boolean, CubesThatOverlap)
{
	// 2 つの立方体が 50 × 50 × 50 だけ重なる。
	const Mat4 move = Move({50, 50, 50});
	const auto make = [&](BooleanKind kind)
	{
		EditMesh mesh = Cube();
		EXPECT_TRUE(Boolean(mesh, Cube(), move, kind));
		ExpectClosed(mesh);
		ExpectConsistent(mesh);
		EXPECT_EQ(Euler(mesh), 2);
		return Volume(mesh);
	};
	EXPECT_NEAR(make(BooleanKind::kUnion), 2e6f - 125000.0f, 20.0f);
	EXPECT_NEAR(make(BooleanKind::kSubtract), 1e6f - 125000.0f, 20.0f);
	EXPECT_NEAR(make(BooleanKind::kIntersect), 125000.0f, 20.0f);
}

TEST(Boolean, DrillsAHole)
{
	EditMesh mesh = Cube();
	const EditMesh drill = MakePrimitive(
	    {.kind = PrimitiveKind::kCylinder, .size = 50.0f, .height = 200.0f, .segments = 24});
	const float area = 0.5f * 24.0f * 25.0f * 25.0f * std::sin(2.0f * kPi / 24.0f);
	ASSERT_TRUE(Boolean(mesh, drill, {}, BooleanKind::kSubtract));
	EXPECT_NEAR(Volume(mesh), 1e6f - area * 100.0f, 50.0f);
	EXPECT_EQ(Euler(mesh), 0);
	ExpectClosed(mesh);
	ExpectConsistent(mesh);
	// まわりの 4 面と穴の壁は四角形のままで、上と下だけが、穴のまわりの 2 枚ずつに分かれる。
	EXPECT_EQ(mesh.faces.size(), 4u + 24u + 4u);
	EXPECT_EQ(std::ranges::count_if(mesh.faces, [](const EditFace& face)
	                                { return face.corners.size() == 4; }),
	          28);
}

TEST(Boolean, FacesOnTheSamePlane)
{
	// 横に並べて、上と下と前後の面がそろっている。
	EditMesh joined = Cube();
	ASSERT_TRUE(Boolean(joined, Cube(), Move({50, 0, 0}), BooleanKind::kUnion));
	EXPECT_NEAR(Volume(joined), 1.5e6f, 20.0f);
	ExpectClosed(joined);

	EditMesh cut = Cube();
	ASSERT_TRUE(Boolean(cut, Cube(), Move({50, 0, 0}), BooleanKind::kSubtract));
	EXPECT_NEAR(Volume(cut), 5e5f, 20.0f);
	ExpectClosed(cut);

	// ぴったりくっついた 2 つを足すと、間の面が無くなる。
	EditMesh touching = Cube();
	ASSERT_TRUE(Boolean(touching, Cube(), Move({100, 0, 0}), BooleanKind::kUnion));
	EXPECT_NEAR(Volume(touching), 2e6f, 20.0f);
	EXPECT_NEAR(Area(touching), 1e5f, 1.0f);
	ExpectClosed(touching);
}

TEST(Boolean, CurvedShapes)
{
	const EditMesh ball = MakePrimitive(
	    {.kind = PrimitiveKind::kUvSphere, .size = 100.0f, .segments = 32, .rings = 16});
	const float volume = Volume(ball);
	const Mat4 move =
	    ComposeTransform({31.0f, 17.0f, 23.0f}, FromAxisAngle({0.6f, 0.0f, 0.8f}, 0.4f), {1, 1, 1});
	EditMesh sum = ball;
	EditMesh difference = ball;
	EditMesh both = ball;
	ASSERT_TRUE(Boolean(sum, ball, move, BooleanKind::kUnion));
	ASSERT_TRUE(Boolean(difference, ball, move, BooleanKind::kSubtract));
	ASSERT_TRUE(Boolean(both, ball, move, BooleanKind::kIntersect));
	ExpectClosed(sum);
	ExpectClosed(difference);
	ExpectClosed(both);
	EXPECT_NEAR(Volume(sum) + Volume(both), volume * 2.0f, volume * 1e-3f);
	EXPECT_NEAR(Volume(difference) + Volume(both), volume, volume * 1e-3f);
}

// 向きや大きさをいろいろ変えても、穴が空かない。
TEST(Boolean, ManyPlacements)
{
	std::mt19937 engine(7);
	std::uniform_real_distribution<float> random(-1.0f, 1.0f);
	const std::array<EditMesh, 4> shapes = {
	    Cube(), MakePrimitive({.kind = PrimitiveKind::kCylinder, .segments = 20}),
	    MakePrimitive({.kind = PrimitiveKind::kUvSphere, .segments = 16, .rings = 8}),
	    MakePrimitive({.kind = PrimitiveKind::kTorus, .segments = 24, .rings = 8})};
	for (int i = 0; i < 60; ++i)
	{
		SCOPED_TRACE(i);
		const EditMesh& a = shapes[i % 4];
		const EditMesh& b = shapes[i / 4 % 4];
		const Vec3 axis = Normalize(Vec3{random(engine), random(engine), random(engine)});
		const Mat4 move = ComposeTransform(
		    Vec3{random(engine), random(engine), random(engine)} * 40.0f,
		    FromAxisAngle(axis, random(engine) * 3.0f), {1, 1, 1});
		EditMesh sum = a;
		EditMesh both = a;
		ASSERT_TRUE(Boolean(sum, b, move, BooleanKind::kUnion));
		ExpectClosed(sum);
		if (Boolean(both, b, move, BooleanKind::kIntersect))
		{
			ExpectClosed(both);
			const float total = Volume(a) + Volume(b);
			EXPECT_NEAR(Volume(sum) + Volume(both), total, total * 1e-3f);
		}
	}
}

TEST(Boolean, NothingInCommon)
{
	EditMesh mesh = Cube();
	EXPECT_FALSE(Boolean(mesh, Cube(), Move({500, 0, 0}), BooleanKind::kIntersect));
	EXPECT_EQ(mesh.faces.size(), 6u);
	ASSERT_TRUE(Boolean(mesh, Cube(), Move({500, 0, 0}), BooleanKind::kUnion));
	EXPECT_EQ(mesh.faces.size(), 12u);
	// 中にすっぽり入った形を引くと、空洞になる。
	EditMesh hollow = Cube();
	ASSERT_TRUE(Boolean(hollow, Cube(), ComposeTransform({}, {}, {0.5f, 0.5f, 0.5f}),
	                    BooleanKind::kSubtract));
	EXPECT_NEAR(Volume(hollow), 1e6f - 125000.0f, 10.0f);
}

}  // namespace
