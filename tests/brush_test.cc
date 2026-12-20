#include "dxe/brush.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "dxe/primitives.h"

namespace
{

using namespace dxe;

EditMesh MakeGrid()
{
	PrimitiveOptions options = DefaultPrimitive(PrimitiveKind::kGrid);
	options.size = 100.0f;
	return MakePrimitive(options);
}

std::uint32_t Nearest(const EditMesh& mesh, const Vec3& point)
{
	const auto it = std::ranges::min_element(
	    mesh.vertices, {}, [&](const EditVertex& v) { return Length(v.position - point); });
	return static_cast<std::uint32_t>(it - mesh.vertices.begin());
}

TEST(BrushTest, FalloffIsSmooth)
{
	EXPECT_FLOAT_EQ(BrushFalloff(0.0f, 10.0f), 1.0f);
	EXPECT_FLOAT_EQ(BrushFalloff(10.0f, 10.0f), 0.0f);
	EXPECT_FLOAT_EQ(BrushFalloff(20.0f, 10.0f), 0.0f);
	EXPECT_GT(BrushFalloff(3.0f, 10.0f), BrushFalloff(6.0f, 10.0f));
}

TEST(BrushTest, DrawRaisesOnlyInsideTheRadius)
{
	for (const bool invert : {false, true})
	{
		EditMesh mesh = MakeGrid();
		const EditMesh before = mesh;
		Sculpt(mesh, Topology(mesh), SculptKind::kDraw, {{}, 30.0f, 1.0f, invert}, {});
		const std::uint32_t center = Nearest(mesh, {});
		const Vec3 moved = mesh.vertices[center].position - before.vertices[center].position;
		EXPECT_GT(std::abs(moved.y), 0.1f);
		EXPECT_EQ(moved.y < 0.0f, invert);
		for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
		{
			if (Length(before.vertices[v].position) > 30.0f)
			{
				EXPECT_EQ(mesh.vertices[v].position, before.vertices[v].position);
			}
		}
	}
}

TEST(BrushTest, GrabFollowsThePointer)
{
	EditMesh mesh = MakeGrid();
	const std::uint32_t center = Nearest(mesh, {});
	const Vec3 before = mesh.vertices[center].position;
	Sculpt(mesh, Topology(mesh), SculptKind::kGrab, {before, 30.0f, 1.0f}, {0, 7, 0});
	EXPECT_NEAR(mesh.vertices[center].position.y, before.y + 7.0f, 1e-3f);
}

TEST(BrushTest, SmoothFlattensASpike)
{
	EditMesh mesh = MakeGrid();
	const std::uint32_t center = Nearest(mesh, {});
	mesh.vertices[center].position.y += 20.0f;
	for (const SculptKind kind : {SculptKind::kSmooth, SculptKind::kFlatten})
	{
		EditMesh copy = mesh;
		for (int i = 0; i < 10; ++i)
		{
			Sculpt(copy, Topology(copy), kind, {mesh.vertices[center].position, 60.0f, 1.0f}, {});
		}
		EXPECT_LT(copy.vertices[center].position.y, 8.0f);
	}
}

TEST(BrushTest, PaintsColor)
{
	EditMesh mesh = MakeGrid();
	PaintColor(mesh, {{}, 20.0f, 1.0f}, {1, 0, 0, 1});
	EXPECT_TRUE(mesh.has_color);
	const std::uint32_t center = Nearest(mesh, {});
	for (const EditFace& face : mesh.faces)
	{
		for (const EditCorner& corner : face.corners)
		{
			const float distance = Length(mesh.vertices[corner.vertex].position);
			if (corner.vertex == center)
			{
				EXPECT_LT(corner.color.y, 0.2f);
			}
			if (distance > 20.0f)
			{
				EXPECT_EQ(corner.color, (Vec4{1, 1, 1, 1}));
			}
		}
	}
}

TEST(BrushTest, PaintedWeightsAddUpToOne)
{
	EditMesh mesh = MakeGrid();
	mesh.bones = {{0, {}}, {1, {}}, {2, {}}};
	for (EditVertex& vertex : mesh.vertices)
	{
		SetWeight(vertex, 0, 0.75f);
		SetWeight(vertex, 1, 0.25f);
	}
	const std::uint32_t center = Nearest(mesh, {});
	const Topology topology(mesh);
	const BrushTip tip{{}, 30.0f, 1.0f};
	PaintWeight(mesh, topology, WeightBrush::kSet, tip, 2, 0.6f);
	const auto sum = [&](const EditVertex& v)
	{ return WeightOf(v, 0) + WeightOf(v, 1) + WeightOf(v, 2); };
	for (const EditVertex& vertex : mesh.vertices)
	{
		EXPECT_NEAR(sum(vertex), 1.0f, 1e-4f);
	}
	const EditVertex& painted = mesh.vertices[center];
	EXPECT_GT(WeightOf(painted, 2), 0.4f);
	// 残りの骨どうしの割合は変わらない。
	EXPECT_NEAR(WeightOf(painted, 0) / WeightOf(painted, 1), 3.0f, 1e-2f);
	PaintWeight(mesh, topology, WeightBrush::kSubtract, tip, 2, 1.0f);
	PaintWeight(mesh, topology, WeightBrush::kSmooth, tip, 2, 1.0f);
	for (const EditVertex& vertex : mesh.vertices)
	{
		EXPECT_NEAR(sum(vertex), 1.0f, 1e-4f);
	}
}

}  // namespace
