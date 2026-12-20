#include "dxe/texture_paint.h"

#include <gtest/gtest.h>

#include "dxe/mesh_ops.h"
#include "test_models.h"

namespace
{

using namespace dxe;

RgbaImage White(int size)
{
	return {size, size, std::vector<std::uint8_t>(static_cast<std::size_t>(size) * size * 4, 255)};
}

const std::uint8_t* PixelAt(const RgbaImage& image, int x, int y)
{
	return &image.pixels[(static_cast<std::size_t>(y) * image.width + x) * 4];
}

// 幅 100、高さ 100 の板。UV は画像の全体。
EditMesh Quad() { return ToEditMesh(test::MakeQuad().meshes[0]); }

std::vector<PaintTriangle> TrianglesOf(const EditMesh& mesh)
{
	return MakePaintTriangles(mesh, std::vector<bool>(mesh.faces.size(), true), 0);
}

TEST(TexturePaintTest, PaintsAroundTheBrush)
{
	const EditMesh mesh = Quad();
	const auto triangles = TrianglesOf(mesh);
	ASSERT_EQ(triangles.size(), 2u);
	TexturePainter painter(White(16));
	BrushTip tip;
	tip.center = {0, 50, 0};
	tip.radius = 20.0f;
	tip.strength = 1.0f;
	const PixelRect rect = painter.Dab(triangles, tip, triangles[0].normal, {1, 0, 0, 1});
	ASSERT_FALSE(rect.empty());
	// 真ん中は赤、ブラシの外は白のまま。
	const std::uint8_t* center = PixelAt(painter.image(), 8, 8);
	EXPECT_EQ(center[0], 255);
	EXPECT_LT(center[1], 40);
	EXPECT_EQ(PixelAt(painter.image(), 0, 0)[1], 255);
	EXPECT_EQ(PixelAt(painter.image(), 15, 15)[1], 255);
	EXPECT_GT(rect.left, 0);
	EXPECT_LT(rect.right, 16);
	// 画像の下が、板の下 (y = 0) になる。
	tip.center = {0, 0, 0};
	tip.radius = 10.0f;
	painter.Dab(triangles, tip, triangles[0].normal, {0, 0, 1, 1});
	EXPECT_LT(PixelAt(painter.image(), 8, 15)[0], 255);
	EXPECT_EQ(PixelAt(painter.image(), 8, 0)[2], 255);
}

TEST(TexturePaintTest, FindsTheUvOfAPointOnTheMesh)
{
	const EditMesh mesh = Quad();
	const auto triangles = TrianglesOf(mesh);
	const Vec3 front = triangles[0].normal;
	const auto center = UvAtPoint(triangles, {0, 50, 0}, front);
	ASSERT_TRUE(center);
	EXPECT_NEAR(center->x, 0.5f, 1e-4f);
	EXPECT_NEAR(center->y, 0.5f, 1e-4f);
	// 板の下 (y = 0) は、画像の下。
	const auto bottom = UvAtPoint(triangles, {0, 0, 0}, front);
	ASSERT_TRUE(bottom);
	EXPECT_NEAR(bottom->y, 1.0f, 1e-4f);
	EXPECT_FALSE(UvAtPoint(triangles, {0, 50, 0}, front * -1.0f));
	EXPECT_FALSE(UvAtPoint(triangles, {200, 50, 0}, front));
}

TEST(TexturePaintTest, PaintsCirclesInUvAndPicksColors)
{
	TexturePainter painter(White(16));
	const PixelRect rect = painter.DabUv({0.5f, 0.5f}, 4.0f, 1.0f, {1, 0, 0, 1});
	EXPECT_EQ(rect.left, 4);
	EXPECT_EQ(rect.right, 12);
	EXPECT_LT(PixelAt(painter.image(), 8, 8)[1], 60);
	EXPECT_EQ(PixelAt(painter.image(), 2, 8)[1], 255);
	const Vec4 picked = painter.ColorAt({0.53f, 0.53f});
	EXPECT_NEAR(picked.x, 1.0f, 1e-4f);
	EXPECT_LT(picked.y, 0.25f);
	EXPECT_NEAR(painter.ColorAt({0.0f, 0.0f}).y, 1.0f, 1e-4f);
	// 画像の外へはみ出した分は、反対の端に塗る。
	const PixelRect corner = painter.DabUv({0.0f, 0.0f}, 3.0f, 1.0f, {0, 0, 1, 1});
	EXPECT_EQ(corner.left, 0);
	EXPECT_EQ(corner.right, 16);
	EXPECT_LT(PixelAt(painter.image(), 15, 15)[0], 255);
	EXPECT_LT(PixelAt(painter.image(), 0, 0)[0], 255);
	EXPECT_NEAR(painter.ColorAt({1.0f, 1.0f}).z, PixelAt(painter.image(), 0, 0)[2] / 255.0f, 1e-4f);
}

TEST(TexturePaintTest, SkipsFacesTurnedAway)
{
	const EditMesh mesh = Quad();
	const auto triangles = TrianglesOf(mesh);
	TexturePainter painter(White(16));
	BrushTip tip;
	tip.center = {0, 50, 0};
	tip.radius = 200.0f;
	tip.strength = 1.0f;
	const Vec3 back = triangles[0].normal * -1.0f;
	EXPECT_TRUE(painter.Dab(triangles, tip, back, {1, 0, 0, 1}).empty());
}

// UV の島のふちから 2 画素までは、外にはみ出して塗る。
TEST(TexturePaintTest, BleedsOverTheUvEdge)
{
	EditMesh mesh = Quad();
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			corner.uv[0] = {0.25f + corner.uv[0].x * 0.5f, 0.25f + corner.uv[0].y * 0.5f};
		}
	}
	const auto triangles = TrianglesOf(mesh);
	TexturePainter painter(White(16));
	BrushTip tip;
	tip.center = {0, 50, 0};
	tip.radius = 500.0f;
	tip.strength = 1.0f;
	painter.Dab(triangles, tip, triangles[0].normal, {0, 0, 0, 1});
	// 島は 4 から 12 まで。
	EXPECT_LT(PixelAt(painter.image(), 8, 8)[0], 255);
	EXPECT_LT(PixelAt(painter.image(), 3, 8)[0], 255);
	EXPECT_LT(PixelAt(painter.image(), 12, 8)[0], 255);
	EXPECT_EQ(PixelAt(painter.image(), 1, 8)[0], 255);
	EXPECT_EQ(PixelAt(painter.image(), 8, 14)[0], 255);
}

TEST(TexturePaintTest, FindsOverlappingUvs)
{
	const auto triangles = TrianglesOf(Quad());
	EXPECT_NEAR(UvOverlap(triangles), 1.0f, 0.01f);
	auto twice = triangles;
	twice.insert(twice.end(), triangles.begin(), triangles.end());
	EXPECT_NEAR(UvOverlap(twice), 2.0f, 0.01f);
	// 細かく分けても、重なっていなければ 1。
	EditMesh fine = Quad();
	SelectAll(fine, true);
	ASSERT_TRUE(SubdivideSelected(fine, 7));
	EXPECT_NEAR(UvOverlap(TrianglesOf(fine)), 1.0f, 0.01f);
}

TEST(TexturePaintTest, CopyAndPasteRestorePixels)
{
	const EditMesh mesh = Quad();
	const auto triangles = TrianglesOf(mesh);
	TexturePainter painter(White(16));
	const RgbaImage before = painter.image();
	BrushTip tip;
	tip.center = {0, 50, 0};
	tip.radius = 30.0f;
	tip.strength = 1.0f;
	const PixelRect rect{2, 3, 14, 13};
	const auto saved = painter.Copy(rect);
	EXPECT_EQ(saved.size(), 12u * 10u * 4u);
	const PixelRect painted = painter.Dab(triangles, tip, triangles[0].normal, {1, 0, 0, 1});
	ASSERT_FALSE(painted.empty());
	EXPECT_GE(painted.left, rect.left);
	EXPECT_LE(painted.right, rect.right);
	painter.Paste(rect, saved);
	EXPECT_EQ(painter.image().pixels, before.pixels);
}

TEST(TexturePaintTest, PngRoundTrip)
{
	RgbaImage image = White(4);
	image.pixels[5] = 10;
	image.pixels[15] = 128;
	Texture texture;
	texture.embedded = std::make_shared<const std::vector<std::uint8_t>>(EncodePng(image));
	ASSERT_EQ(ImageExtension(*texture.embedded), ".png");
	const auto decoded = DecodeImage(texture);
	ASSERT_TRUE(decoded) << decoded.error();
	EXPECT_EQ(decoded->pixels, image.pixels);
}

}  // namespace
