#include "dxe/texture_paint.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dxe
{

namespace
{

float Cross2(const Vec2& a, const Vec2& b) { return a.x * b.y - a.y * b.x; }
Vec2 Sub2(const Vec2& a, const Vec2& b) { return {a.x - b.x, a.y - b.y}; }

// 三角形 t の中での、p の重み。三角形がつぶれていれば false。
bool Barycentric(const std::array<Vec2, 3>& t, const Vec2& p, std::array<float, 3>& out)
{
	const float area = Cross2(Sub2(t[1], t[0]), Sub2(t[2], t[0]));
	if (std::abs(area) < 1e-12f)
	{
		return false;
	}
	out[1] = Cross2(Sub2(p, t[0]), Sub2(t[2], t[0])) / area;
	out[2] = Cross2(Sub2(t[1], t[0]), Sub2(p, t[0])) / area;
	out[0] = 1.0f - out[1] - out[2];
	return true;
}

// 線分 ab の上で、p にいちばん近い点。
Vec2 ClosestOnSegment(const Vec2& a, const Vec2& b, const Vec2& p)
{
	const Vec2 ab = Sub2(b, a);
	const float length = ab.x * ab.x + ab.y * ab.y;
	const float t =
	    length > 0.0f ? std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / length, 0.0f, 1.0f)
	                  : 0.0f;
	return {a.x + ab.x * t, a.y + ab.y * t};
}

float LengthSquared(const Vec3& v) { return Dot(v, v); }

float Distance2(const Vec2& a, const Vec2& b)
{
	const float dx = a.x - b.x;
	const float dy = a.y - b.y;
	return dx * dx + dy * dy;
}

// 球が箱に届くか。
bool Touches(const PaintTriangle& t, const Vec3& center, float radius)
{
	const Vec3 nearest{std::clamp(center.x, t.min.x, t.max.x),
	                   std::clamp(center.y, t.min.y, t.max.y),
	                   std::clamp(center.z, t.min.z, t.max.z)};
	return LengthSquared(nearest - center) <= radius * radius;
}

int Wrap(int value, int size)
{
	const int r = value % size;
	return r < 0 ? r + size : r;
}

}  // namespace

void PixelRect::Include(const PixelRect& other)
{
	if (other.empty())
	{
		return;
	}
	if (empty())
	{
		*this = other;
		return;
	}
	left = std::min(left, other.left);
	top = std::min(top, other.top);
	right = std::max(right, other.right);
	bottom = std::max(bottom, other.bottom);
}

std::vector<PaintTriangle> MakePaintTriangles(const EditMesh& mesh,
                                              const std::vector<bool>& faces,
                                              int uv_set)
{
	std::vector<PaintTriangle> out;
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		const EditFace& face = mesh.faces[f];
		if (f >= faces.size() || !faces[f] || face.hidden)
		{
			continue;
		}
		const Vec3 normal = FaceNormal(mesh, face);
		for (const auto& triangle : Triangulate(mesh, face))
		{
			PaintTriangle t;
			t.normal = normal;
			for (int i = 0; i < 3; ++i)
			{
				const EditCorner& corner = face.corners[triangle[i]];
				t.position[i] = mesh.vertices[corner.vertex].position;
				t.uv[i] = corner.uv[uv_set];
			}
			t.min = t.max = t.position[0];
			for (const Vec3& p : t.position)
			{
				t.min = {std::min(t.min.x, p.x), std::min(t.min.y, p.y), std::min(t.min.z, p.z)};
				t.max = {std::max(t.max.x, p.x), std::max(t.max.y, p.y), std::max(t.max.z, p.z)};
			}
			out.push_back(t);
		}
	}
	return out;
}

float UvOverlap(const std::vector<PaintTriangle>& triangles, int resolution)
{
	// 升目の真ん中が、いくつの三角形に入るかを数える。くり返しの外は、0 から 1 に戻す。
	std::vector<std::uint16_t> counts(static_cast<std::size_t>(resolution) * resolution, 0);
	std::uint64_t total = 0;
	for (const PaintTriangle& t : triangles)
	{
		std::array<Vec2, 3> uv;
		for (int i = 0; i < 3; ++i)
		{
			uv[i] = {t.uv[i].x * resolution, t.uv[i].y * resolution};
		}
		std::array<float, 3> weight{};
		if (!Barycentric(uv, uv[0], weight))
		{
			continue;
		}
		const int x0 = static_cast<int>(std::floor(std::min({uv[0].x, uv[1].x, uv[2].x})));
		const int x1 = static_cast<int>(std::ceil(std::max({uv[0].x, uv[1].x, uv[2].x})));
		const int y0 = static_cast<int>(std::floor(std::min({uv[0].y, uv[1].y, uv[2].y})));
		const int y1 = static_cast<int>(std::ceil(std::max({uv[0].y, uv[1].y, uv[2].y})));
		if (x1 - x0 > resolution * 2 || y1 - y0 > resolution * 2)
		{
			continue;
		}
		for (int y = y0; y < y1; ++y)
		{
			for (int x = x0; x < x1; ++x)
			{
				// 升目の真ん中からは少しずらす。隣り合う三角形の境目にちょうど乗ると、
				// 両方に数えてしまう。
				Barycentric(uv, {x + 0.5013f, y + 0.5029f}, weight);
				if (std::min({weight[0], weight[1], weight[2]}) < 0.0f)
				{
					continue;
				}
				std::uint16_t& count = counts[static_cast<std::size_t>(Wrap(y, resolution)) *
				                                  resolution +
				                              Wrap(x, resolution)];
				count = static_cast<std::uint16_t>(std::min(count + 1, 0xffff));
				++total;
			}
		}
	}
	const auto covered = std::ranges::count_if(counts, [](std::uint16_t c) { return c > 0; });
	return covered == 0 ? 1.0f : static_cast<float>(total) / static_cast<float>(covered);
}

TexturePainter::TexturePainter(RgbaImage image)
    : image_(std::move(image)),
      stamps_(static_cast<std::size_t>(std::max(image_.width, 0)) * std::max(image_.height, 0))
{
}

PixelRect TexturePainter::Dab(const std::vector<PaintTriangle>& triangles,
                              const BrushTip& tip,
                              const Vec3& normal,
                              const Vec4& color)
{
	PixelRect painted;
	const int width = image_.width;
	const int height = image_.height;
	if (width <= 0 || height <= 0 || tip.radius <= 0.0f || tip.strength <= 0.0f)
	{
		return painted;
	}
	NextStamp();
	const std::array<float, 4> target{color.x * 255.0f, color.y * 255.0f, color.z * 255.0f,
	                                  color.w * 255.0f};
	const float radius2 = tip.radius * tip.radius;
	for (const PaintTriangle& t : triangles)
	{
		if (Dot(t.normal, normal) <= 0.0f || !Touches(t, tip.center, tip.radius))
		{
			continue;
		}
		// 画素の座標に写した三角形。画素の真ん中は +0.5 の所。
		std::array<Vec2, 3> texel;
		for (int i = 0; i < 3; ++i)
		{
			texel[i] = {t.uv[i].x * width, t.uv[i].y * height};
		}
		std::array<float, 3> weight{};
		if (!Barycentric(texel, texel[0], weight))
		{
			continue;
		}
		const float left = std::min({texel[0].x, texel[1].x, texel[2].x}) - kPaintBleed;
		const float right = std::max({texel[0].x, texel[1].x, texel[2].x}) + kPaintBleed;
		const float top = std::min({texel[0].y, texel[1].y, texel[2].y}) - kPaintBleed;
		const float bottom = std::max({texel[0].y, texel[1].y, texel[2].y}) + kPaintBleed;
		// UV が大きく外れていると、くり返しで画像の何周分にもなる。1 周を超えるものは塗らない。
		if (right - left > width * 2.0f || bottom - top > height * 2.0f)
		{
			continue;
		}
		const int x0 = static_cast<int>(std::floor(left));
		const int x1 = static_cast<int>(std::ceil(right));
		const int y0 = static_cast<int>(std::floor(top));
		const int y1 = static_cast<int>(std::ceil(bottom));
		for (int y = y0; y < y1; ++y)
		{
			for (int x = x0; x < x1; ++x)
			{
				Vec2 p{x + 0.5f, y + 0.5f};
				Barycentric(texel, p, weight);
				if (std::min({weight[0], weight[1], weight[2]}) < 0.0f)
				{
					// 三角形の外は、ふちのいちばん近い所の色にする。
					Vec2 best = ClosestOnSegment(texel[0], texel[1], p);
					for (const auto& [a, b] : {std::pair{1, 2}, std::pair{2, 0}})
					{
						const Vec2 q = ClosestOnSegment(texel[a], texel[b], p);
						if (Distance2(q, p) < Distance2(best, p))
						{
							best = q;
						}
					}
					if (Distance2(best, p) > kPaintBleed * kPaintBleed)
					{
						continue;
					}
					p = best;
					Barycentric(texel, p, weight);
				}
				const Vec3 at = t.position[0] * weight[0] + t.position[1] * weight[1] +
				                t.position[2] * weight[2];
				const float distance2 = LengthSquared(at - tip.center);
				if (distance2 >= radius2)
				{
					continue;
				}
				const float amount =
				    tip.strength * BrushFalloff(std::sqrt(distance2), tip.radius);
				if (amount <= 0.0f)
				{
					continue;
				}
				const int ix = Wrap(x, width);
				const int iy = Wrap(y, height);
				if (Blend(ix, iy, amount, target))
				{
					painted.Include({ix, iy, ix + 1, iy + 1});
				}
			}
		}
	}
	return painted;
}

void TexturePainter::NextStamp()
{
	if (++stamp_ == 0)
	{
		std::ranges::fill(stamps_, 0u);
		stamp_ = 1;
	}
}

bool TexturePainter::Blend(int ix, int iy, float amount, const std::array<float, 4>& target)
{
	const std::size_t index = static_cast<std::size_t>(iy) * image_.width + ix;
	if (stamps_[index] == stamp_)
	{
		return false;
	}
	stamps_[index] = stamp_;
	std::uint8_t* pixel = &image_.pixels[index * 4];
	for (int c = 0; c < 4; ++c)
	{
		const float value = pixel[c] + (target[c] - pixel[c]) * amount;
		pixel[c] = static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
	}
	return true;
}

PixelRect TexturePainter::DabUv(const Vec2& uv, float radius, float strength, const Vec4& color)
{
	PixelRect painted;
	const int width = image_.width;
	const int height = image_.height;
	if (width <= 0 || height <= 0 || radius <= 0.0f || strength <= 0.0f)
	{
		return painted;
	}
	NextStamp();
	const std::array<float, 4> target{color.x * 255.0f, color.y * 255.0f, color.z * 255.0f,
	                                  color.w * 255.0f};
	radius = std::min(radius, static_cast<float>(std::max(width, height)));
	const float cx = uv.x * width;
	const float cy = uv.y * height;
	const int x0 = static_cast<int>(std::floor(cx - radius));
	const int x1 = static_cast<int>(std::ceil(cx + radius));
	const int y0 = static_cast<int>(std::floor(cy - radius));
	const int y1 = static_cast<int>(std::ceil(cy + radius));
	for (int y = y0; y < y1; ++y)
	{
		for (int x = x0; x < x1; ++x)
		{
			const float distance = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
			if (distance >= radius)
			{
				continue;
			}
			const float amount = strength * BrushFalloff(distance, radius);
			if (amount <= 0.0f)
			{
				continue;
			}
			const int ix = Wrap(x, width);
			const int iy = Wrap(y, height);
			if (Blend(ix, iy, amount, target))
			{
				painted.Include({ix, iy, ix + 1, iy + 1});
			}
		}
	}
	return painted;
}

Vec4 TexturePainter::ColorAt(const Vec2& uv) const
{
	if (image_.width <= 0 || image_.height <= 0)
	{
		return {};
	}
	const int x = Wrap(static_cast<int>(std::floor(uv.x * image_.width)), image_.width);
	const int y = Wrap(static_cast<int>(std::floor(uv.y * image_.height)), image_.height);
	const std::uint8_t* pixel =
	    &image_.pixels[(static_cast<std::size_t>(y) * image_.width + x) * 4];
	return {pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
}

std::optional<Vec2> UvAtPoint(const std::vector<PaintTriangle>& triangles,
                              const Vec3& point,
                              const Vec3& normal)
{
	std::optional<Vec2> best;
	float best_distance = std::numeric_limits<float>::max();
	for (const PaintTriangle& t : triangles)
	{
		if (Dot(t.normal, normal) <= 0.0f)
		{
			continue;
		}
		const Vec3 e1 = t.position[1] - t.position[0];
		const Vec3 e2 = t.position[2] - t.position[0];
		const Vec3 n = Cross(e1, e2);
		const float area2 = Dot(n, n);
		if (area2 <= 1e-20f)
		{
			continue;
		}
		// 平面からの距離と、平面に落とした点の重み。
		const Vec3 d = point - t.position[0];
		const float distance = std::abs(Dot(d, n)) / std::sqrt(area2);
		const float w1 = Dot(Cross(d, e2), n) / area2;
		const float w2 = Dot(Cross(e1, d), n) / area2;
		const float w0 = 1.0f - w1 - w2;
		constexpr float kSlack = 1e-4f;
		if (w0 < -kSlack || w1 < -kSlack || w2 < -kSlack || distance >= best_distance)
		{
			continue;
		}
		best_distance = distance;
		best = Vec2{t.uv[0].x * w0 + t.uv[1].x * w1 + t.uv[2].x * w2,
		            t.uv[0].y * w0 + t.uv[1].y * w1 + t.uv[2].y * w2};
	}
	return best;
}

std::vector<std::uint8_t> CopyPixels(const RgbaImage& image, const PixelRect& rect)
{
	std::vector<std::uint8_t> out;
	const std::size_t row = static_cast<std::size_t>(rect.right - rect.left) * 4;
	out.reserve(row * (rect.bottom - rect.top));
	for (int y = rect.top; y < rect.bottom; ++y)
	{
		const auto* from = &image.pixels[(static_cast<std::size_t>(y) * image.width + rect.left) * 4];
		out.insert(out.end(), from, from + row);
	}
	return out;
}

void PastePixels(RgbaImage& image, const PixelRect& rect, const std::vector<std::uint8_t>& pixels)
{
	const std::size_t row = static_cast<std::size_t>(rect.right - rect.left) * 4;
	for (int y = rect.top; y < rect.bottom; ++y)
	{
		std::copy_n(&pixels[static_cast<std::size_t>(y - rect.top) * row], row,
		            &image.pixels[(static_cast<std::size_t>(y) * image.width + rect.left) * 4]);
	}
}

}  // namespace dxe
