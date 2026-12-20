#include "view_math.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <gtest/gtest.h>

#include "dxe/primitives.h"

namespace
{

using namespace dxe;

constexpr float kFov = std::numbers::pi_v<float> / 4.0f;
const std::array<Vec3, 3> kWorldAxes = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};

// 正面 (-Z 側) から原点を見るカメラ。
Projection Front(bool orthographic = false)
{
	return Projection({0, 0, -500}, {0, 0, 0}, kFov, 800, 600, orthographic);
}

TEST(ProjectionTest, RaysGoBackToTheSamePixel)
{
	for (const bool orthographic : {false, true})
	{
		const Projection view({300, 200, -400}, {10, 20, 30}, kFov, 800, 600, orthographic);
		for (const auto& [x, y] : {std::pair{400.0f, 300.0f}, {10.0f, 590.0f}, {777.0f, 5.0f}})
		{
			const Ray ray = view.RayAt(x, y);
			const auto point = view.ToScreen(ray.origin + ray.direction * 250.0f);
			ASSERT_TRUE(point);
			EXPECT_NEAR(point->x, x, 0.05f);
			EXPECT_NEAR(point->y, y, 0.05f);
		}
	}
	const auto center = Front().ToScreen({0, 0, 0});
	EXPECT_FLOAT_EQ(center->x, 400.0f);
	// 右と上が、画面の右と上になる。
	EXPECT_GT(Front().ToScreen({10, 0, 0})->x, 400.0f);
	EXPECT_LT(Front().ToScreen({0, 10, 0})->y, 300.0f);
	EXPECT_FALSE(Front().ToScreen({0, 0, -600}));
}

TEST(ScreenMeshTest, PicksOnlyWhatIsVisible)
{
	EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube));
	const Projection view = Front();
	const ScreenMesh screen(mesh, {}, view, false);
	const auto face = screen.PickFace(400, 300);
	ASSERT_TRUE(face);
	EXPECT_NEAR(face->point.z, -50.0f, 0.01f);
	EXPECT_NEAR(FaceNormal(mesh, mesh.faces[face->face]).z, -1.0f, 1e-4f);
	EXPECT_FALSE(screen.PickFace(5, 5));

	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		EXPECT_EQ(screen.IsVertexVisible(v), mesh.vertices[v].position.z < 0.0f);
	}
	SelectAll(mesh, false);
	screen.SelectBox(mesh, SelectMode::kVertex, 0, 0, 800, 600, true);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 4);
	const ScreenMesh xray(mesh, {}, view, true);
	xray.SelectBox(mesh, SelectMode::kVertex, 0, 0, 800, 600, true);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 8);
	xray.SelectBox(mesh, SelectMode::kVertex, 400, 0, 800, 600, false);
	EXPECT_EQ(std::ranges::count_if(mesh.vertices, &EditVertex::selected), 4);
}

TEST(ScreenMeshTest, PicksTheNearestVertexAndEdge)
{
	const EditMesh mesh = MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube));
	const Projection view = Front();
	const ScreenMesh screen(mesh, {}, view, false);
	const auto corner = view.ToScreen({50, 50, -50});
	const auto vertex = screen.PickVertex(corner->x + 3, corner->y - 2, 10);
	ASSERT_TRUE(vertex);
	EXPECT_EQ(mesh.vertices[*vertex].position, (Vec3{50, 50, -50}));
	EXPECT_FALSE(screen.PickVertex(400, 300, 10));
	const auto edge = screen.PickEdge(400, corner->y + 2, 10);
	ASSERT_TRUE(edge);
	EXPECT_FLOAT_EQ(mesh.vertices[EdgeA(*edge)].position.y, 50.0f);
	EXPECT_FLOAT_EQ(mesh.vertices[EdgeB(*edge)].position.y, 50.0f);
}

TEST(ModalTransformTest, MoveFollowsThePointer)
{
	const Projection view = Front();
	ModalTransform modal;
	modal.Begin(TransformKind::kMove, {}, view, 400, 300, kWorldAxes);
	modal.MovePointer(view, {450, 260});
	const Vec3 moved = TransformPoint({}, modal.matrix());
	const auto point = view.ToScreen(moved);
	EXPECT_NEAR(point->x, 450.0f, 0.01f);
	EXPECT_NEAR(point->y, 260.0f, 0.01f);

	modal.ToggleAxis(0, false);
	EXPECT_NEAR(TransformPoint({}, modal.matrix()).y, 0.0f, 1e-4f);
	EXPECT_NEAR(TransformPoint({}, modal.matrix()).x, moved.x, 1e-3f);
	modal.ToggleAxis(0, true);
	EXPECT_NEAR(TransformPoint({}, modal.matrix()).x, 0.0f, 1e-4f);
	modal.ToggleAxis(0, true);
	EXPECT_EQ(modal.axis(), -1);
}

TEST(ModalTransformTest, TypedNumbersWin)
{
	const Projection view = Front();
	ModalTransform modal;
	modal.Begin(TransformKind::kMove, {}, view, 400, 300, kWorldAxes);
	modal.MovePointer(view, {450, 260});
	modal.ToggleAxis(1, false);
	for (const char c : std::string("12.5"))
	{
		EXPECT_TRUE(modal.number().Type(c));
	}
	EXPECT_FALSE(modal.number().Type('.'));
	EXPECT_FLOAT_EQ(TransformPoint({}, modal.matrix()).y, 12.5f);
	modal.number().Type('-');
	EXPECT_FLOAT_EQ(TransformPoint({}, modal.matrix()).y, -12.5f);
	modal.number().Type('\b');
	modal.number().Type('\b');
	EXPECT_FLOAT_EQ(TransformPoint({}, modal.matrix()).y, -12.0f);

	modal.Begin(TransformKind::kScale, {10, 0, 0}, view, 500, 300, kWorldAxes);
	modal.number().Type('3');
	modal.ToggleAxis(0, false);
	EXPECT_NEAR(TransformPoint({20, 5, 0}, modal.matrix()).x, 40.0f, 1e-3f);
	EXPECT_NEAR(TransformPoint({20, 5, 0}, modal.matrix()).y, 5.0f, 1e-3f);
}

TEST(ModalTransformTest, RotationTurnsTheWayItLooks)
{
	const Projection view = Front();
	ModalTransform modal;
	modal.Begin(TransformKind::kRotate, {}, view, 500, 300, kWorldAxes);
	// 画面の右から下へ、時計回りに 90 度。
	modal.MovePointer(view, {470, 370});
	modal.MovePointer(view, {400, 400});
	for (const int axis : {-1, 2})
	{
		modal.SetAxis(axis);
		const auto point = view.ToScreen(TransformPoint({50, 0, 0}, modal.matrix()));
		EXPECT_NEAR(point->x, 400.0f, 0.5f);
		EXPECT_GT(point->y, 300.0f);
	}
	EXPECT_NEAR(std::abs(modal.amount().x), 90.0f, 0.5f);
}

TEST(ModalTransformTest, PreciseAndSnap)
{
	const Projection view = Front();
	ModalTransform modal;
	modal.Begin(TransformKind::kMove, {}, view, 400, 300, kWorldAxes);
	modal.MovePointer(view, {500, 300, false, true});
	const float slow = modal.amount().x;
	modal.Begin(TransformKind::kMove, {}, view, 400, 300, kWorldAxes);
	modal.MovePointer(view, {500, 300});
	EXPECT_NEAR(modal.amount().x, slow * 10.0f, 1e-2f);
	modal.SetSnapStep(10.0f);
	modal.MovePointer(view, {500, 300, true, false});
	EXPECT_FLOAT_EQ(modal.amount().x, 70.0f);
}

}  // namespace
