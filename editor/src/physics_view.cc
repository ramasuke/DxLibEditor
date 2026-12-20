#include "physics_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace dxe
{

namespace
{

constexpr int kCircleSteps = 24;

class LineDrawer
{
public:
	LineDrawer(ImDrawList* draw, const ImVec2& origin, const Projection& view, const Mat4& world,
	           ImU32 color, float thickness)
	    : draw_(draw), origin_(origin), view_(view), world_(world), color_(color), thickness_(thickness)
	{
	}

	// 形の座標で、a から b まで。
	void Line(const Vec3& a, const Vec3& b) const
	{
		const auto from = view_.ToScreen(TransformPoint(a, world_));
		const auto to = view_.ToScreen(TransformPoint(b, world_));
		if (from && to)
		{
			draw_->AddLine({origin_.x + from->x, origin_.y + from->y},
			               {origin_.x + to->x, origin_.y + to->y}, color_, thickness_);
		}
	}

	// center を中心に、u と v の向きに広がる円弧。角度はラジアン。
	void Arc(const Vec3& center, const Vec3& u, const Vec3& v, float from, float to) const
	{
		const int steps = std::max(2, static_cast<int>(kCircleSteps * std::abs(to - from) /
		                                               (2.0f * std::numbers::pi_v<float>)));
		Vec3 previous = center + u * std::cos(from) + v * std::sin(from);
		for (int i = 1; i <= steps; ++i)
		{
			const float angle = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
			const Vec3 next = center + u * std::cos(angle) + v * std::sin(angle);
			Line(previous, next);
			previous = next;
		}
	}

	void Circle(const Vec3& center, const Vec3& u, const Vec3& v) const
	{
		Arc(center, u, v, 0.0f, 2.0f * std::numbers::pi_v<float>);
	}

private:
	ImDrawList* draw_;
	ImVec2 origin_;
	const Projection& view_;
	Mat4 world_;
	ImU32 color_;
	float thickness_;
};

}  // namespace

ImU32 BodyColor(BodyMotion motion)
{
	switch (motion)
	{
		case BodyMotion::kFollowBone:
			return IM_COL32(90, 170, 255, 230);
		case BodyMotion::kPhysicsAligned:
			return IM_COL32(240, 210, 80, 230);
		default:
			return IM_COL32(255, 140, 60, 230);
	}
}

void DrawRigidBody(ImDrawList* draw,
                   const ImVec2& origin,
                   const Projection& view,
                   const RigidBody& body,
                   const Mat4& world,
                   ImU32 color,
                   float thickness)
{
	const LineDrawer lines(draw, origin, view, world, color, thickness);
	const Vec3 x{1, 0, 0};
	const Vec3 y{0, 1, 0};
	const Vec3 z{0, 0, 1};
	const float pi = std::numbers::pi_v<float>;
	switch (body.shape)
	{
		case BodyShape::kSphere:
		{
			const float r = body.size.x;
			lines.Circle({}, x * r, y * r);
			lines.Circle({}, y * r, z * r);
			lines.Circle({}, z * r, x * r);
			break;
		}
		case BodyShape::kBox:
		{
			const Vec3 h = body.size;
			std::array<Vec3, 8> corners;
			for (int i = 0; i < 8; ++i)
			{
				corners[i] = {(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z};
			}
			for (int i = 0; i < 8; ++i)
			{
				for (const int bit : {1, 2, 4})
				{
					if ((i & bit) == 0)
					{
						lines.Line(corners[i], corners[i | bit]);
					}
				}
			}
			break;
		}
		case BodyShape::kCapsule:
		{
			// Y の向きに伸びる。長さは丸い端を除いた所。
			const float r = body.size.x;
			const Vec3 top = y * (body.size.y * 0.5f);
			lines.Circle(top, x * r, z * r);
			lines.Circle(top * -1.0f, x * r, z * r);
			for (const Vec3& side : {x * r, x * -r, z * r, z * -r})
			{
				lines.Line(top + side, top * -1.0f + side);
			}
			lines.Arc(top, x * r, y * r, 0.0f, pi);
			lines.Arc(top, z * r, y * r, 0.0f, pi);
			lines.Arc(top * -1.0f, x * r, y * r, pi, 2.0f * pi);
			lines.Arc(top * -1.0f, z * r, y * r, pi, 2.0f * pi);
			break;
		}
	}
}

void DrawJointMark(ImDrawList* draw,
                   const ImVec2& origin,
                   const Projection& view,
                   const Mat4& world,
                   ImU32 color,
                   float thickness)
{
	const Vec3 center = TransformPoint({}, world);
	const auto point = view.ToScreen(center);
	if (!point)
	{
		return;
	}
	const ImVec2 at{origin.x + point->x, origin.y + point->y};
	const float size = 5.0f + thickness;
	draw->AddQuad({at.x, at.y - size}, {at.x + size, at.y}, {at.x, at.y + size}, {at.x - size, at.y},
	              color, thickness);
}

}  // namespace dxe
