#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "dxe/brush.h"
#include "dxe/texture_files.h"

namespace dxe
{

// 画像に直接塗る。ブラシは頂点カラーと同じく、メッシュの座標の球。球に入る面の画素を、
// UV で画像の上に写して塗る。

// 塗るときに使う三角形。メッシュは塗っている間は変わらないので、先に作っておく。
struct PaintTriangle
{
	std::array<Vec3, 3> position;
	// UV (画像の左上が 0、右下が 1)。
	std::array<Vec2, 3> uv;
	// 面の向き (メッシュの座標)。
	Vec3 normal;
	Vec3 min;
	Vec3 max;
};

// faces は面ごとに、この画像に塗るか。隠した面は塗らない。
std::vector<PaintTriangle> MakePaintTriangles(const EditMesh& mesh,
                                              const std::vector<bool>& faces,
                                              int uv_set);

// メッシュの座標の点 (面の上) の UV。normal と逆を向く三角形は見ない。どの三角形にも乗って
// いなければ空。
std::optional<Vec2> UvAtPoint(const std::vector<PaintTriangle>& triangles,
                              const Vec3& point,
                              const Vec3& normal);

// UV がどれだけ重なっているか。重なりが無ければ 1、全部が 2 重なら 2。
// 重なった所に塗ると、ほかの場所にも同じ色が付く。
float UvOverlap(const std::vector<PaintTriangle>& triangles, int resolution = 128);

// 画像の範囲。right と bottom は含まない。
struct PixelRect
{
	int left = 0;
	int top = 0;
	int right = 0;
	int bottom = 0;

	bool empty() const { return right <= left || bottom <= top; }
	void Include(const PixelRect& other);
};

// rect の画素を取り出す・書き戻す (元に戻すため)。
std::vector<std::uint8_t> CopyPixels(const RgbaImage& image, const PixelRect& rect);
void PastePixels(RgbaImage& image, const PixelRect& rect, const std::vector<std::uint8_t>& pixels);

// UV の切れ目から、何画素まではみ出して塗るか。はみ出さないと、画像を引き伸ばして
// 見せるときに、境目に塗っていない色がにじむ。
constexpr float kPaintBleed = 2.0f;

class TexturePainter
{
public:
	explicit TexturePainter(RgbaImage image);

	const RgbaImage& image() const { return image_; }

	// 1 回押した分を塗る。normal は塗る所の面の向きで、それと逆を向く面は塗らない。
	// 塗った範囲を返す。何も塗らなければ空。
	PixelRect Dab(const std::vector<PaintTriangle>& triangles,
	              const BrushTip& tip,
	              const Vec3& normal,
	              const Vec4& color);

	// UV の画面で塗るとき。uv を真ん中に、画素で radius の円を塗る。
	PixelRect DabUv(const Vec2& uv, float radius, float strength, const Vec4& color);
	// uv の所の画素の色 (0 から 1)。くり返しの外は、0 から 1 に戻して見る。
	Vec4 ColorAt(const Vec2& uv) const;

	std::vector<std::uint8_t> Copy(const PixelRect& rect) const { return CopyPixels(image_, rect); }
	void Paste(const PixelRect& rect, const std::vector<std::uint8_t>& pixels)
	{
		PastePixels(image_, rect, pixels);
	}

private:
	// 1 回押す分を始める。
	void NextStamp();
	// 画素 (ix, iy) を amount だけ color に近づける。この回でもう塗っていれば何もしない。
	bool Blend(int ix, int iy, float amount, const std::array<float, 4>& target);

	RgbaImage image_;
	// 1 回押す間に、同じ画素を 2 度塗らないための印。
	std::vector<std::uint32_t> stamps_;
	std::uint32_t stamp_ = 0;
};

}  // namespace dxe
