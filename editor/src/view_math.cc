#include "view_math.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>

namespace dxe
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kFar = std::numeric_limits<float>::max();
// 隠れているかを調べるときの、画面の区切りの大きさ (ピクセル)。
constexpr float kCell = 2.0f;

float Edge(const ScreenPoint& a, const ScreenPoint& b, float x, float y)
{
	return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

float DistanceToSegment(const ScreenPoint& a, const ScreenPoint& b, float x, float y, float& t)
{
	const float dx = b.x - a.x;
	const float dy = b.y - a.y;
	const float square = dx * dx + dy * dy;
	t = square > 0.0f ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / square, 0.0f, 1.0f) : 0.0f;
	return std::hypot(a.x + dx * t - x, a.y + dy * t - y);
}

float Component(const Vec3& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

float Snap(float value, float step) { return std::round(value / step) * step; }

}  // namespace

Projection::Projection(const Vec3& eye,
                       const Vec3& target,
                       float fov,
                       float width,
                       float height,
                       bool orthographic)
    : eye_(eye), width_(width), height_(height), orthographic_(orthographic)
{
	forward_ = Normalize(target - eye, {0, 0, 1});
	right_ = Normalize(Cross({0, 1, 0}, forward_), {1, 0, 0});
	up_ = Cross(forward_, right_);
	view_height_ = 2.0f * Length(target - eye) * std::tan(fov * 0.5f);
	scale_ = orthographic ? height / view_height_ : height * 0.5f / std::tan(fov * 0.5f);
}

std::optional<ScreenPoint> Projection::ToScreen(const Vec3& world) const
{
	const Vec3 p = world - eye_;
	const float depth = Dot(p, forward_);
	if (!orthographic_ && depth <= 1e-5f)
	{
		return std::nullopt;
	}
	const float scale = orthographic_ ? scale_ : scale_ / depth;
	return ScreenPoint{width_ * 0.5f + Dot(p, right_) * scale,
	                   height_ * 0.5f - Dot(p, up_) * scale, depth};
}

Ray Projection::RayAt(float x, float y) const
{
	const Vec3 offset =
	    right_ * ((x - width_ * 0.5f) / scale_) + up_ * ((height_ * 0.5f - y) / scale_);
	if (orthographic_)
	{
		return {eye_ + offset, forward_};
	}
	return {eye_, Normalize(forward_ + offset)};
}

float Projection::PixelSize(const Vec3& world) const
{
	return orthographic_ ? 1.0f / scale_
	                     : std::max(Dot(world - eye_, forward_), 1e-5f) / scale_;
}

std::optional<float> IntersectTriangle(const Ray& ray, const Vec3& a, const Vec3& b, const Vec3& c)
{
	const Vec3 ab = b - a;
	const Vec3 ac = c - a;
	const Vec3 p = Cross(ray.direction, ac);
	const float det = Dot(ab, p);
	if (std::abs(det) < 1e-12f)
	{
		return std::nullopt;
	}
	const Vec3 s = ray.origin - a;
	const float u = Dot(s, p) / det;
	const Vec3 q = Cross(s, ab);
	const float v = Dot(ray.direction, q) / det;
	const float t = Dot(ac, q) / det;
	if (u < 0.0f || v < 0.0f || u + v > 1.0f || t <= 0.0f)
	{
		return std::nullopt;
	}
	return t;
}

ScreenMesh::ScreenMesh(const EditMesh& mesh, const Mat4& to_world, const Projection& view, bool xray)
    : mesh_(mesh), view_(view), xray_(xray)
{
	for (const EditVertex& vertex : mesh.vertices)
	{
		world_.push_back(TransformPoint(vertex.position, to_world));
		points_.push_back(view.ToScreen(world_.back()));
	}
	if (!xray)
	{
		Rasterize();
	}
	visible_.resize(mesh.vertices.size());
	for (std::size_t v = 0; v < visible_.size(); ++v)
	{
		visible_[v] = !mesh.vertices[v].hidden && points_[v] && (xray || IsVisible(*points_[v]));
	}
}

bool ScreenMesh::IsPointVisible(const Vec3& world) const
{
	const auto point = view_.ToScreen(world);
	return point && (xray_ || IsVisible(*point));
}

void ScreenMesh::Rasterize()
{
	columns_ = std::max(static_cast<int>(view_.width() / kCell) + 1, 1);
	rows_ = std::max(static_cast<int>(view_.height() / kCell) + 1, 1);
	nearest_.assign(static_cast<std::size_t>(columns_) * rows_, kFar);
	for (const EditFace& face : mesh_.faces)
	{
		if (face.hidden)
		{
			continue;
		}
		// 多角形は扇形に分ける。へこんだ面では少し大きめになるが、選ぶ用途には足りる。
		for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
		{
			const auto& a = points_[face.corners[0].vertex];
			const auto& b = points_[face.corners[i].vertex];
			const auto& c = points_[face.corners[i + 1].vertex];
			if (!a || !b || !c)
			{
				continue;
			}
			const float area = Edge(*a, *b, c->x, c->y);
			if (std::abs(area) < 1e-6f)
			{
				continue;
			}
			const auto cell = [](float value, int limit)
			{ return std::clamp(static_cast<int>(value / kCell), 0, limit - 1); };
			const int x0 = cell(std::min({a->x, b->x, c->x}), columns_);
			const int x1 = cell(std::max({a->x, b->x, c->x}), columns_);
			const int y0 = cell(std::min({a->y, b->y, c->y}), rows_);
			const int y1 = cell(std::max({a->y, b->y, c->y}), rows_);
			for (int row = y0; row <= y1; ++row)
			{
				for (int column = x0; column <= x1; ++column)
				{
					const float x = (static_cast<float>(column) + 0.5f) * kCell;
					const float y = (static_cast<float>(row) + 0.5f) * kCell;
					const float wa = Edge(*b, *c, x, y) / area;
					const float wb = Edge(*c, *a, x, y) / area;
					const float wc = 1.0f - wa - wb;
					if (wa < 0.0f || wb < 0.0f || wc < 0.0f)
					{
						continue;
					}
					// 透視投影では、奥行きの逆数が画面の上でまっすぐ変わる。
					const float depth =
					    view_.orthographic()
					        ? wa * a->depth + wb * b->depth + wc * c->depth
					        : 1.0f / (wa / a->depth + wb / b->depth + wc / c->depth);
					float& nearest = nearest_[static_cast<std::size_t>(row) * columns_ + column];
					nearest = std::min(nearest, depth);
				}
			}
		}
	}
}

bool ScreenMesh::IsVisible(const ScreenPoint& point) const
{
	if (point.x < 0.0f || point.y < 0.0f || point.x >= view_.width() || point.y >= view_.height())
	{
		return false;
	}
	// 面の端にある頂点は、まわりのどこかの区切りから見えていればよい。
	const int column = static_cast<int>(point.x / kCell);
	const int row = static_cast<int>(point.y / kCell);
	const float bias = std::max(std::abs(point.depth) * 0.002f, 1e-4f);
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int x = std::clamp(column + dx, 0, columns_ - 1);
			const int y = std::clamp(row + dy, 0, rows_ - 1);
			if (point.depth <= nearest_[static_cast<std::size_t>(y) * columns_ + x] + bias)
			{
				return true;
			}
		}
	}
	return false;
}

std::optional<ScreenMesh::Hit> ScreenMesh::PickFace(float x, float y) const
{
	const Ray ray = view_.RayAt(x, y);
	float best = kFar;
	std::optional<Hit> out;
	for (std::uint32_t f = 0; f < mesh_.faces.size(); ++f)
	{
		const EditFace& face = mesh_.faces[f];
		if (face.hidden)
		{
			continue;
		}
		for (const auto& [i, j, k] : Triangulate(mesh_, face))
		{
			const auto distance = IntersectTriangle(ray, world_[face.corners[i].vertex],
			                                        world_[face.corners[j].vertex],
			                                        world_[face.corners[k].vertex]);
			if (distance && *distance < best)
			{
				best = *distance;
				out = Hit{ray.origin + ray.direction * best, f};
			}
		}
	}
	return out;
}

std::optional<std::uint32_t> ScreenMesh::PickVertex(float x, float y, float radius) const
{
	std::optional<std::uint32_t> out;
	float best = radius;
	for (std::uint32_t v = 0; v < points_.size(); ++v)
	{
		if (!visible_[v])
		{
			continue;
		}
		const float distance = std::hypot(points_[v]->x - x, points_[v]->y - y);
		if (distance < best)
		{
			best = distance;
			out = v;
		}
	}
	return out;
}

std::optional<EdgeKey> ScreenMesh::PickEdge(float x, float y, float radius) const
{
	std::optional<EdgeKey> out;
	float best = radius;
	const auto test = [&](std::uint32_t a, std::uint32_t b)
	{
		if (!points_[a] || !points_[b] || mesh_.vertices[a].hidden || mesh_.vertices[b].hidden)
		{
			return;
		}
		float t = 0.0f;
		const float distance = DistanceToSegment(*points_[a], *points_[b], x, y, t);
		if (distance >= best)
		{
			return;
		}
		const float depth =
		    view_.orthographic()
		        ? points_[a]->depth + (points_[b]->depth - points_[a]->depth) * t
		        : 1.0f / ((1.0f - t) / points_[a]->depth + t / points_[b]->depth);
		const ScreenPoint near{points_[a]->x + (points_[b]->x - points_[a]->x) * t,
		                       points_[a]->y + (points_[b]->y - points_[a]->y) * t, depth};
		if (xray_ || IsVisible(near))
		{
			best = distance;
			out = MakeEdge(a, b);
		}
	};
	for (const EditFace& face : mesh_.faces)
	{
		for (std::size_t i = 0; !face.hidden && i < face.corners.size(); ++i)
		{
			test(face.corners[i].vertex, face.corners[(i + 1) % face.corners.size()].vertex);
		}
	}
	for (const EdgeKey wire : mesh_.wires)
	{
		test(EdgeA(wire), EdgeB(wire));
	}
	return out;
}

template <class Inside>
void ScreenMesh::SelectInside(EditMesh& mesh,
                              SelectMode mode,
                              bool selected,
                              const Inside& inside) const
{
	if (mode == SelectMode::kVertex)
	{
		for (std::uint32_t v = 0; v < points_.size(); ++v)
		{
			if (visible_[v] && inside(points_[v]->x, points_[v]->y))
			{
				mesh.vertices[v].selected = selected;
			}
		}
		return;
	}
	if (mode == SelectMode::kEdge)
	{
		const auto visit = [&](std::uint32_t a, std::uint32_t b)
		{
			if (visible_[a] && visible_[b] && inside(points_[a]->x, points_[a]->y) &&
			    inside(points_[b]->x, points_[b]->y))
			{
				if (selected)
				{
					mesh.selected_edges.insert(MakeEdge(a, b));
				}
				else
				{
					mesh.selected_edges.erase(MakeEdge(a, b));
				}
			}
		};
		for (const EditFace& face : mesh.faces)
		{
			for (std::size_t i = 0; i < face.corners.size(); ++i)
			{
				visit(face.corners[i].vertex, face.corners[(i + 1) % face.corners.size()].vertex);
			}
		}
		for (const EdgeKey wire : mesh.wires)
		{
			visit(EdgeA(wire), EdgeB(wire));
		}
		return;
	}
	for (EditFace& face : mesh.faces)
	{
		if (face.hidden)
		{
			continue;
		}
		Vec3 center;
		for (const EditCorner& corner : face.corners)
		{
			center = center + world_[corner.vertex];
		}
		const auto point =
		    view_.ToScreen(center * (1.0f / static_cast<float>(face.corners.size())));
		if (point && inside(point->x, point->y) && (xray_ || IsVisible(*point)))
		{
			face.selected = selected;
		}
	}
}

void ScreenMesh::SelectBox(EditMesh& mesh,
                           SelectMode mode,
                           float x0,
                           float y0,
                           float x1,
                           float y1,
                           bool selected) const
{
	const auto [left, right] = std::minmax(x0, x1);
	const auto [top, bottom] = std::minmax(y0, y1);
	SelectInside(mesh, mode, selected, [&](float x, float y)
	             { return x >= left && x <= right && y >= top && y <= bottom; });
}

void ScreenMesh::SelectCircle(
    EditMesh& mesh, SelectMode mode, float x, float y, float radius, bool selected) const
{
	SelectInside(mesh, mode, selected,
	             [&](float px, float py) { return std::hypot(px - x, py - y) <= radius; });
}

void ModalTransform::Begin(TransformKind kind,
                           const Vec3& pivot,
                           const Projection& view,
                           float x,
                           float y,
                           const std::array<Vec3, 3>& axes)
{
	*this = ModalTransform();
	active_ = true;
	kind_ = kind;
	pivot_ = pivot;
	axes_ = axes;
	view_ = view;
	start_x_ = last_x_ = x_ = x;
	start_y_ = last_y_ = y_ = y;
}

void ModalTransform::MovePointer(const Projection& view, const Pointer& pointer)
{
	const float speed = pointer.precise ? 0.1f : 1.0f;
	const float old_x = x_;
	const float old_y = y_;
	x_ += (pointer.x - last_x_) * speed;
	y_ += (pointer.y - last_y_) * speed;
	last_x_ = pointer.x;
	last_y_ = pointer.y;
	snap_ = pointer.snap;
	view_ = view;
	const auto center = view_.ToScreen(pivot_);
	if (kind_ == TransformKind::kRotate && center)
	{
		// 何周でも回せるように、動いた角度を足していく。
		const float before = std::atan2(old_y - center->y, old_x - center->x);
		const float after = std::atan2(y_ - center->y, x_ - center->x);
		float change = after - before;
		change -= 2.0f * kPi * std::round(change / (2.0f * kPi));
		angle_ += change;
	}
}

void ModalTransform::ToggleAxis(int axis, bool plane)
{
	if (axis_ == axis && plane_ == plane)
	{
		axis_ = -1;
		plane_ = false;
		return;
	}
	axis_ = axis;
	plane_ = plane;
}

bool NumberText::Type(char c)
{
	if (c == '\b')
	{
		if (!text_.empty())
		{
			text_.pop_back();
		}
		return true;
	}
	if (c == '-')
	{
		text_ = text_.starts_with('-') ? text_.substr(1) : "-" + text_;
		return true;
	}
	if ((c >= '0' && c <= '9') || (c == '.' && text_.find('.') == std::string::npos))
	{
		text_ += c;
		return true;
	}
	return false;
}

std::optional<float> NumberText::value() const
{
	float value = 0.0f;
	const char* begin = text_.data();
	const auto result = std::from_chars(begin, begin + text_.size(), value);
	if (text_.empty() || result.ec != std::errc())
	{
		return std::nullopt;
	}
	return value;
}

Vec3 ModalTransform::amount() const
{
	const std::optional<float> number = number_.value();
	if (kind_ == TransformKind::kRotate)
	{
		if (number)
		{
			return {*number, 0, 0};
		}
		// 画面で見たとおりの向きに回るように、軸がこちらを向いているかで符号を変える。
		const Vec3 to_eye = view_.forward() * -1.0f;
		const float facing = axis_ >= 0 && Dot(axes_[axis_], to_eye) < 0.0f ? -1.0f : 1.0f;
		const float degrees = angle_ * facing * 180.0f / kPi;
		return {snap_ ? Snap(degrees, 5.0f) : degrees, 0, 0};
	}
	if (kind_ == TransformKind::kScale)
	{
		float factor = 1.0f;
		const auto center = view_.ToScreen(pivot_);
		if (number)
		{
			factor = *number;
		}
		else if (center)
		{
			const float before = std::hypot(start_x_ - center->x, start_y_ - center->y);
			const float after = std::hypot(x_ - center->x, y_ - center->y);
			factor = after / std::max(before, 1.0f);
			const bool crossed = (start_x_ - center->x) * (x_ - center->x) +
			                         (start_y_ - center->y) * (y_ - center->y) <
			                     0.0f;
			factor = crossed ? -factor : factor;
			factor = snap_ ? Snap(factor, 0.1f) : factor;
		}
		const auto along = [&](int i)
		{ return axis_ < 0 || (axis_ == i) != plane_ ? factor : 1.0f; };
		return {along(0), along(1), along(2)};
	}

	if (number)
	{
		const int first = axis_ < 0 ? 0 : axis_;
		const auto along = [&](int i) { return (first == i) != plane_ ? *number : 0.0f; };
		return {along(0), along(1), along(2)};
	}
	const float pixel = view_.PixelSize(pivot_);
	Vec3 moved = view_.right() * ((x_ - start_x_) * pixel) + view_.up() * ((start_y_ - y_) * pixel);
	if (axis_ >= 0 && !plane_)
	{
		// 軸を画面に写した線に沿って、マウスが進んだ分だけ動かす。
		const Vec3& axis = axes_[axis_];
		const float across = Dot(axis, view_.right());
		const float upward = Dot(axis, view_.up());
		const float square = across * across + upward * upward;
		const float distance =
		    square > 1e-4f
		        ? (Dot(moved, view_.right()) * across + Dot(moved, view_.up()) * upward) / square
		        : 0.0f;
		moved = axis * distance;
	}
	else if (axis_ >= 0)
	{
		// 面の上で、マウスの真下になる所へ動かす。
		const Vec3& normal = axes_[axis_];
		const auto hit = [&](float x, float y) -> std::optional<Vec3>
		{
			const Ray ray = view_.RayAt(x, y);
			const float facing = Dot(ray.direction, normal);
			if (std::abs(facing) < 0.02f)
			{
				return std::nullopt;
			}
			const float t = Dot(pivot_ - ray.origin, normal) / facing;
			return t > 0.0f ? std::optional(ray.origin + ray.direction * t) : std::nullopt;
		};
		const auto from = hit(start_x_, start_y_);
		const auto to = hit(x_, y_);
		moved = from && to ? *to - *from : moved - normal * Dot(moved, normal);
	}
	Vec3 out{Dot(moved, axes_[0]), Dot(moved, axes_[1]), Dot(moved, axes_[2])};
	if (snap_)
	{
		out = {Snap(out.x, snap_step_), Snap(out.y, snap_step_), Snap(out.z, snap_step_)};
	}
	return out;
}

Mat4 ModalTransform::matrix() const
{
	const Vec3 value = amount();
	if (kind_ == TransformKind::kMove)
	{
		const Vec3 offset = axes_[0] * value.x + axes_[1] * value.y + axes_[2] * value.z;
		return ComposeTransform(offset, {}, {1, 1, 1});
	}
	const Mat4 to_pivot = ComposeTransform(pivot_ * -1.0f, {}, {1, 1, 1});
	const Mat4 back = ComposeTransform(pivot_, {}, {1, 1, 1});
	if (kind_ == TransformKind::kRotate)
	{
		const Vec3 axis = axis_ >= 0 ? axes_[axis_] : view_.forward() * -1.0f;
		return to_pivot *
		       ComposeTransform({}, FromAxisAngle(axis, value.x * kPi / 180.0f), {1, 1, 1}) * back;
	}
	Mat4 basis;
	Mat4 transposed;
	for (int i = 0; i < 3; ++i)
	{
		for (int j = 0; j < 3; ++j)
		{
			basis.m[i][j] = Component(axes_[i], j);
			transposed.m[j][i] = basis.m[i][j];
		}
	}
	return to_pivot * transposed * ComposeTransform({}, {}, value) * basis * back;
}

std::string ModalTransform::Describe() const
{
	constexpr const char* kNames[] = {"移動", "回転", "拡大"};
	constexpr const char* kAxes[] = {"X", "Y", "Z"};
	constexpr const char* kPlanes[] = {"YZ", "XZ", "XY"};
	std::string out = kNames[static_cast<int>(kind_)];
	if (axis_ >= 0)
	{
		out += std::string(" ") + (plane_ ? kPlanes[axis_] : kAxes[axis_]);
	}
	const Vec3 value = amount();
	if (!number_.text().empty())
	{
		out += "  [" + number_.text() + "]";
	}
	else if (kind_ == TransformKind::kRotate)
	{
		out += std::format("  {:.1f} 度", value.x);
	}
	else if (axis_ >= 0 && !plane_)
	{
		out += std::format("  {:.3f}", Component(value, axis_));
	}
	else if (kind_ == TransformKind::kScale)
	{
		out += std::format("  {:.3f}", axis_ == 0 ? value.y : value.x);
	}
	else
	{
		out += std::format("  ({:.2f}, {:.2f}, {:.2f})", value.x, value.y, value.z);
	}
	return out;
}

}  // namespace dxe
