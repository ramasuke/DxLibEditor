#include "gizmo.h"

#include <cmath>
#include <numbers>

namespace dxe
{

namespace
{

float Distance(const ImVec2& a, const ImVec2& b) { return std::hypot(a.x - b.x, a.y - b.y); }

float DistanceToLine(const ImVec2& a, const ImVec2& b, const ImVec2& p)
{
	const float dx = b.x - a.x;
	const float dy = b.y - a.y;
	const float square = dx * dx + dy * dy;
	float t = square > 0.0f ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / square : 0.0f;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	return Distance({a.x + dx * t, a.y + dy * t}, p);
}

}  // namespace

ImU32 AxisColor(int axis, bool bright)
{
	const int high = bright ? 255 : 225;
	const int low = bright ? 120 : 70;
	switch (axis)
	{
		case 0:
			return IM_COL32(high, low, low, 255);
		case 1:
			return IM_COL32(low + 30, high, low, 255);
		case 2:
			return IM_COL32(low, low + 60, high, 255);
		default:
			return bright ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 222, 228, 230);
	}
}

std::optional<GizmoHandle> DrawGizmo(ImDrawList* draw,
                                     const ImVec2& origin,
                                     const Projection& view,
                                     const Vec3& pivot,
                                     const std::array<Vec3, 3>& axes,
                                     TransformKind kind,
                                     bool interactive)
{
	const auto to_pixel = [&](const Vec3& p) -> std::optional<ImVec2>
	{
		const auto point = view.ToScreen(p);
		return point ? std::optional(ImVec2(origin.x + point->x, origin.y + point->y))
		             : std::nullopt;
	};
	const auto center = to_pixel(pivot);
	if (!center)
	{
		return std::nullopt;
	}
	const float unit = ImGui::GetFontSize();
	const float length = view.PixelSize(pivot) * unit * 5.0f;
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	std::optional<GizmoHandle> hovered;
	float best = interactive ? unit * 0.5f : -1.0f;
	const auto test = [&](float distance, const GizmoHandle& handle)
	{
		if (distance < best)
		{
			best = distance;
			hovered = handle;
		}
	};

	// 先にどれがマウスの下かを調べて、そのあとで色を決めて描く。
	struct Shape
	{
		GizmoHandle handle;
		std::array<std::optional<ImVec2>, 49> points;
		int count = 0;
	};
	std::array<Shape, 3> lines;
	std::array<Shape, 3> planes;
	for (int i = 0; i < 3; ++i)
	{
		Shape& line = lines[i];
		line.handle = {kind, i, false};
		if (kind == TransformKind::kRotate)
		{
			const Vec3& u = axes[(i + 1) % 3];
			const Vec3& v = axes[(i + 2) % 3];
			for (int s = 0; s <= 48; ++s)
			{
				const float angle = static_cast<float>(s) / 24.0f * std::numbers::pi_v<float>;
				const Vec3 offset = u * std::cos(angle) + v * std::sin(angle);
				// 向こう側の半分は描かない。
				const bool behind = Dot(offset, view.forward()) > 0.05f;
				line.points[line.count++] =
				    behind ? std::nullopt : to_pixel(pivot + offset * (length * 0.9f));
			}
		}
		else
		{
			line.points[line.count++] = center;
			line.points[line.count++] = to_pixel(pivot + axes[i] * length);
			Shape& plane = planes[i];
			plane.handle = {kind, i, true};
			const Vec3& u = axes[(i + 1) % 3];
			const Vec3& v = axes[(i + 2) % 3];
			const float a = length * 0.28f;
			const float b = length * 0.45f;
			for (const Vec3& corner : {u * a + v * a, u * b + v * a, u * b + v * b, u * a + v * b})
			{
				plane.points[plane.count++] = to_pixel(pivot + corner);
			}
			const auto middle = to_pixel(pivot + (u + v) * ((a + b) * 0.5f));
			// 真横から見ている面は、つかめないので出さない。
			if (middle && std::abs(Dot(axes[i], view.forward())) > 0.15f)
			{
				test(Distance(*middle, mouse), plane.handle);
			}
			else
			{
				plane.count = 0;
			}
		}
		for (int p = 0; p + 1 < line.count; ++p)
		{
			if (line.points[p] && line.points[p + 1])
			{
				test(DistanceToLine(*line.points[p], *line.points[p + 1], mouse), line.handle);
			}
		}
	}
	if (interactive && kind != TransformKind::kRotate && Distance(*center, mouse) < unit * 0.45f)
	{
		hovered = GizmoHandle{kind, -1, false};
	}

	const auto is_hovered = [&hovered](const GizmoHandle& handle)
	{ return hovered && hovered->axis == handle.axis && hovered->plane == handle.plane; };
	for (int i = 0; i < 3; ++i)
	{
		const bool bright = is_hovered(lines[i].handle);
		const ImU32 color = AxisColor(i, bright);
		for (int p = 0; p + 1 < lines[i].count; ++p)
		{
			if (lines[i].points[p] && lines[i].points[p + 1])
			{
				draw->AddLine(*lines[i].points[p], *lines[i].points[p + 1], color,
				              bright ? 4.0f : 2.5f);
			}
		}
		if (kind == TransformKind::kRotate || !lines[i].points[1])
		{
			continue;
		}
		const ImVec2 tip = *lines[i].points[1];
		if (kind == TransformKind::kScale)
		{
			const float h = unit * 0.28f;
			draw->AddRectFilled({tip.x - h, tip.y - h}, {tip.x + h, tip.y + h}, color);
		}
		else
		{
			const float distance = std::max(Distance(*center, tip), 1.0f);
			const ImVec2 d((tip.x - center->x) / distance, (tip.y - center->y) / distance);
			const float h = unit * 0.32f;
			draw->AddTriangleFilled({tip.x + d.x * h * 2.2f, tip.y + d.y * h * 2.2f},
			                        {tip.x - d.y * h, tip.y + d.x * h},
			                        {tip.x + d.y * h, tip.y - d.x * h}, color);
		}
		const Shape& plane = planes[i];
		if (plane.count == 4 && plane.points[0] && plane.points[1] && plane.points[2] &&
		    plane.points[3])
		{
			const bool lit = is_hovered(plane.handle);
			const ImU32 fill = (AxisColor(i, lit) & ~IM_COL32_A_MASK) |
			                   (static_cast<ImU32>(lit ? 200 : 110) << IM_COL32_A_SHIFT);
			draw->AddQuadFilled(*plane.points[0], *plane.points[1], *plane.points[2],
			                    *plane.points[3], fill);
		}
	}
	if (kind != TransformKind::kRotate)
	{
		draw->AddCircle(*center, unit * 0.45f, AxisColor(-1, is_hovered({kind, -1, false})), 0,
		                2.0f);
	}
	return hovered;
}

void DrawAxisLine(ImDrawList* draw,
                  const ImVec2& origin,
                  const Projection& view,
                  const ModalTransform& modal)
{
	for (int i = 0; i < 3; ++i)
	{
		if (modal.axis() < 0 || (modal.axis() == i) == modal.plane())
		{
			continue;
		}
		const float length = view.PixelSize(modal.pivot()) * (view.width() + view.height());
		const auto a = view.ToScreen(modal.pivot() - modal.axes()[i] * (length * 0.45f));
		const auto b = view.ToScreen(modal.pivot() + modal.axes()[i] * (length * 0.45f));
		if (a && b)
		{
			draw->AddLine({origin.x + a->x, origin.y + a->y}, {origin.x + b->x, origin.y + b->y},
			              AxisColor(i, false), 1.5f);
		}
	}
}

}  // namespace dxe
