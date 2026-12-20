#include "dxe/uv_ops.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>

#include "mesh_tools.h"

namespace dxe
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

bool IsActive(const EditFace& face) { return face.selected && !face.hidden; }

bool SameUv(const EditCorner& a, const EditCorner& b, int set)
{
	return std::abs(a.uv[set].x - b.uv[set].x) < 1e-5f &&
	       std::abs(a.uv[set].y - b.uv[set].y) < 1e-5f;
}

// 選んだ面の角を、つながっているものどうしでまとめたもの。
class UvCharts
{
public:
	// linked(辺, 面の角, 面の角) が true の辺で、両側の面がつながる。
	template <class Linked>
	UvCharts(const EditMesh& mesh, Linked linked)
	    : first_(mesh.faces.size() + 1, 0), faces_(mesh.faces.size()), corners_(0)
	{
		for (std::size_t f = 0; f < mesh.faces.size(); ++f)
		{
			first_[f + 1] = first_[f] + static_cast<std::uint32_t>(mesh.faces[f].corners.size());
		}
		corners_ = DisjointSets(first_.back());
		const Topology topology(mesh);
		for (const auto& [edge, around] : topology.edges)
		{
			if (around.size() != 2 || !IsActive(mesh.faces[around[0].face]) ||
			    !IsActive(mesh.faces[around[1].face]) || !linked(edge, around[0], around[1]))
			{
				continue;
			}
			faces_.Join(around[0].face, around[1].face);
			for (std::size_t i = 0; i < 2; ++i)
			{
				const std::uint32_t a = CornerId(mesh, around[0], i);
				const std::uint32_t vertex =
				    VertexAt(mesh.faces[around[0].face], around[0].corner + i);
				const bool same =
				    VertexAt(mesh.faces[around[1].face], around[1].corner) == vertex;
				corners_.Join(a, CornerId(mesh, around[1], same ? 0 : 1));
			}
		}
	}

	std::uint32_t Id(std::uint32_t face, std::size_t corner) const
	{
		return first_[face] + static_cast<std::uint32_t>(corner);
	}
	std::uint32_t Point(std::uint32_t id) { return corners_.Find(id); }
	// 島ごとの面の番号。
	std::vector<std::vector<std::uint32_t>> Islands(const EditMesh& mesh)
	{
		std::map<std::uint32_t, std::vector<std::uint32_t>> groups;
		for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
		{
			if (IsActive(mesh.faces[f]))
			{
				groups[faces_.Find(f)].push_back(f);
			}
		}
		std::vector<std::vector<std::uint32_t>> out;
		for (auto& [root, faces] : groups)
		{
			out.push_back(std::move(faces));
		}
		return out;
	}

private:
	std::uint32_t CornerId(const EditMesh& mesh, const FaceCorner& fc, std::size_t offset) const
	{
		return Id(fc.face, (fc.corner + offset) % mesh.faces[fc.face].corners.size());
	}

	std::vector<std::uint32_t> first_;
	DisjointSets faces_;
	DisjointSets corners_;
};

UvCharts ChartsByUv(const EditMesh& mesh, int set)
{
	return {mesh, [&mesh, set](EdgeKey, const FaceCorner& a, const FaceCorner& b)
	        {
		        const EditFace& f = mesh.faces[a.face];
		        const EditFace& g = mesh.faces[b.face];
		        const EditCorner& f0 = f.corners[a.corner];
		        const EditCorner& f1 = f.corners[(a.corner + 1) % f.corners.size()];
		        const EditCorner& g0 = g.corners[b.corner];
		        const EditCorner& g1 = g.corners[(b.corner + 1) % g.corners.size()];
		        return f0.vertex == g0.vertex ? SameUv(f0, g0, set) && SameUv(f1, g1, set)
		                                      : SameUv(f0, g1, set) && SameUv(f1, g0, set);
	        }};
}

using Islands = std::vector<std::vector<std::uint32_t>>;

template <class F>
void ForEachUv(EditMesh& mesh, int set, const std::vector<std::uint32_t>& faces, F function)
{
	for (const std::uint32_t f : faces)
	{
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			function(corner.uv[set]);
		}
	}
}

struct UvBounds
{
	Vec2 min{1e30f, 1e30f};
	Vec2 max{-1e30f, -1e30f};

	void Add(const Vec2& p)
	{
		min = {std::min(min.x, p.x), std::min(min.y, p.y)};
		max = {std::max(max.x, p.x), std::max(max.y, p.y)};
	}
	float width() const { return max.x - min.x; }
	float height() const { return max.y - min.y; }
};

UvBounds BoundsOf(EditMesh& mesh, int set, const std::vector<std::uint32_t>& faces)
{
	UvBounds bounds;
	ForEachUv(mesh, set, faces, [&bounds](const Vec2& uv) { bounds.Add(uv); });
	return bounds;
}

Vec2 Turn(const Vec2& p, float radians)
{
	const float c = std::cos(radians);
	const float s = std::sin(radians);
	return {p.x * c - p.y * s, p.x * s + p.y * c};
}

struct Areas
{
	double shape = 0.0;
	double uv = 0.0;
};
Areas AreasOf(const EditMesh& mesh, int set, const std::vector<std::uint32_t>& faces)
{
	Areas out;
	for (const std::uint32_t f : faces)
	{
		const EditFace& face = mesh.faces[f];
		for (const auto& t : Triangulate(mesh, face))
		{
			const auto at = [&](int i)
			{ return mesh.vertices[face.corners[t[i]].vertex].position; };
			const auto uv = [&](int i) { return face.corners[t[i]].uv[set]; };
			out.shape += 0.5 * Length(Cross(at(1) - at(0), at(2) - at(0)));
			out.uv += 0.5 * std::abs((uv(1).x - uv(0).x) * (uv(2).y - uv(0).y) -
			                         (uv(1).y - uv(0).y) * (uv(2).x - uv(0).x));
		}
	}
	return out;
}

// 島の UV の広さを、形の広さにそろえる。
void MatchArea(EditMesh& mesh, int set, const Islands& islands, double scale)
{
	for (const std::vector<std::uint32_t>& island : islands)
	{
		const Areas areas = AreasOf(mesh, set, island);
		if (areas.uv <= 0.0 || areas.shape <= 0.0)
		{
			continue;
		}
		const auto factor = static_cast<float>(std::sqrt(areas.shape / areas.uv) * scale);
		const UvBounds bounds = BoundsOf(mesh, set, island);
		const Vec2 center = {(bounds.min.x + bounds.max.x) * 0.5f,
		                     (bounds.min.y + bounds.max.y) * 0.5f};
		ForEachUv(mesh, set, island,
		          [&](Vec2& uv)
		          {
			          uv = {center.x + (uv.x - center.x) * factor,
			                center.y + (uv.y - center.y) * factor};
		          });
	}
}

// 幅 width の帯に、箱を下から詰める。返すのは使った高さ。
float PackIntoStrip(const std::vector<Vec2>& sizes, float width, std::vector<Vec2>& places)
{
	struct Step
	{
		float x;
		float y;
		float width;
	};
	std::vector<Step> skyline = {{0.0f, 0.0f, width}};
	float height = 0.0f;
	places.assign(sizes.size(), {});
	for (std::size_t i = 0; i < sizes.size(); ++i)
	{
		const Vec2& size = sizes[i];
		std::size_t best = skyline.size();
		float best_y = std::numeric_limits<float>::infinity();
		for (std::size_t s = 0; s < skyline.size(); ++s)
		{
			if (skyline[s].x + size.x > width * 1.00001f)
			{
				break;
			}
			float y = 0.0f;
			for (std::size_t k = s; k < skyline.size() && skyline[k].x < skyline[s].x + size.x; ++k)
			{
				y = std::max(y, skyline[k].y);
			}
			if (y < best_y)
			{
				best_y = y;
				best = s;
			}
		}
		const float x = best < skyline.size() ? skyline[best].x : 0.0f;
		const float end = x + size.x;
		places[i] = {x, best < skyline.size() ? best_y : height};
		height = std::max(height, places[i].y + size.y);
		// 置いた箱の上の面に、空の線を書き換える。
		std::vector<Step> next;
		for (const Step& step : skyline)
		{
			if (step.x < x)
			{
				next.push_back({step.x, step.y, std::min(step.width, x - step.x)});
			}
		}
		next.push_back({x, places[i].y + size.y, size.x});
		for (const Step& step : skyline)
		{
			const float right = step.x + step.width;
			if (right > end)
			{
				const float left = std::max(step.x, end);
				next.push_back({left, step.y, right - left});
			}
		}
		skyline = std::move(next);
	}
	return height;
}

void PackIslands(EditMesh& mesh, int set, const Islands& islands, float margin, bool rotate)
{
	struct Entry
	{
		const std::vector<std::uint32_t>* faces;
		UvBounds bounds;
	};
	std::vector<Entry> entries;
	double total = 0.0;
	float widest = 0.0f;
	for (const std::vector<std::uint32_t>& island : islands)
	{
		if (rotate)
		{
			// 囲む四角が一番小さくなる向きを探して、横長にそろえる。
			float best = std::numeric_limits<float>::infinity();
			float best_angle = 0.0f;
			for (int degrees = 0; degrees < 90; degrees += 2)
			{
				const float angle = static_cast<float>(degrees) * kPi / 180.0f;
				UvBounds bounds;
				ForEachUv(mesh, set, island, [&](const Vec2& uv) { bounds.Add(Turn(uv, angle)); });
				const float area = bounds.width() * bounds.height();
				if (area < best * 0.999f)
				{
					best = area;
					best_angle = bounds.width() < bounds.height() ? angle + kPi * 0.5f : angle;
				}
			}
			ForEachUv(mesh, set, island, [&](Vec2& uv) { uv = Turn(uv, best_angle); });
		}
		const UvBounds bounds = BoundsOf(mesh, set, island);
		entries.push_back({&island, bounds});
		total += static_cast<double>(bounds.width()) * bounds.height();
		widest = std::max(widest, bounds.width());
	}
	std::ranges::stable_sort(entries, std::greater{},
	                         [](const Entry& e) { return e.bounds.height(); });

	// 帯の幅をいろいろ試して、正方形に一番よく収まるものを使う。
	const float base = std::max(static_cast<float>(std::sqrt(total)), 1e-6f);
	float best_side = std::numeric_limits<float>::infinity();
	float best_gap = 0.0f;
	std::vector<Vec2> best_places;
	for (int i = 0; i <= 24; ++i)
	{
		const float width = std::max(base * (1.0f + static_cast<float>(i) * 0.04f), widest);
		const float gap = margin * width;
		std::vector<Vec2> sizes;
		for (const Entry& entry : entries)
		{
			sizes.push_back({entry.bounds.width() + gap, entry.bounds.height() + gap});
		}
		std::vector<Vec2> places;
		const float height = PackIntoStrip(sizes, width + gap, places);
		const float side = std::max(width + gap, height) + gap;
		if (side < best_side)
		{
			best_side = side;
			best_gap = gap;
			best_places = std::move(places);
		}
	}
	for (std::size_t i = 0; i < entries.size(); ++i)
	{
		const UvBounds& bounds = entries[i].bounds;
		const Vec2& place = best_places[i];
		ForEachUv(mesh, set, *entries[i].faces,
		          [&](Vec2& uv)
		          {
			          uv = {(uv.x - bounds.min.x + place.x + best_gap) / best_side,
			                (uv.y - bounds.min.y + place.y + best_gap) / best_side};
		          });
	}
}

// 島 1 つを、角度がなるべく変わらないように平らに広げる (LSCM)。
// 三角形ごとの「形が相似のまま」という式を、最小二乗で解く。
class ConformalMap
{
public:
	ConformalMap(EditMesh& mesh, UvCharts& charts, const std::vector<std::uint32_t>& faces)
	    : mesh_(mesh), charts_(charts), faces_(faces)
	{
		for (const std::uint32_t f : faces)
		{
			const EditFace& face = mesh.faces[f];
			for (const auto& t : Triangulate(mesh, face))
			{
				AddTriangle(f, t);
			}
		}
	}

	bool Solve(int set)
	{
		const auto count = positions_.size();
		if (count < 3 || triangles_.empty())
		{
			return false;
		}
		// 大きさと向きを決めるために、遠く離れた 2 点を止めておく。
		const std::uint32_t pin_a = Farthest(positions_[0]);
		const std::uint32_t pin_b = Farthest(positions_[pin_a]);
		x_.assign(count * 2, 0.0);
		x_[pin_b * 2] = Length(positions_[pin_b] - positions_[pin_a]);
		std::vector<bool> fixed(count * 2, false);
		for (const std::uint32_t pin : {pin_a, pin_b})
		{
			fixed[pin * 2] = true;
			fixed[pin * 2 + 1] = true;
		}
		std::vector<double> diagonal(count * 2, 0.0);
		for (const Triangle& t : triangles_)
		{
			for (int i = 0; i < 3; ++i)
			{
				const double weight = t.re[i] * t.re[i] + t.im[i] * t.im[i];
				diagonal[t.point[i] * 2] += weight;
				diagonal[t.point[i] * 2 + 1] += weight;
			}
		}
		// 共役勾配法。
		const auto precondition = [&](const std::vector<double>& r)
		{
			std::vector<double> z(r.size());
			for (std::size_t i = 0; i < r.size(); ++i)
			{
				z[i] = diagonal[i] > 0.0 ? r[i] / diagonal[i] : 0.0;
			}
			return z;
		};
		const auto residual = [&](const std::vector<double>& v, double sign)
		{
			std::vector<double> r = Multiply(v);
			for (std::size_t i = 0; i < r.size(); ++i)
			{
				r[i] = fixed[i] ? 0.0 : r[i] * sign;
			}
			return r;
		};
		const auto dot = [](const std::vector<double>& a, const std::vector<double>& b)
		{
			double sum = 0.0;
			for (std::size_t i = 0; i < a.size(); ++i)
			{
				sum += a[i] * b[i];
			}
			return sum;
		};
		std::vector<double> r = residual(x_, -1.0);
		std::vector<double> z = precondition(r);
		std::vector<double> p = z;
		double rz = dot(r, z);
		const double goal = rz * 1e-16;
		constexpr int kMaxIterations = 5000;
		for (int step = 0; step < kMaxIterations && rz > goal; ++step)
		{
			const std::vector<double> ap = residual(p, 1.0);
			const double alpha = rz / dot(p, ap);
			for (std::size_t i = 0; i < x_.size(); ++i)
			{
				x_[i] += alpha * p[i];
				r[i] -= alpha * ap[i];
			}
			z = precondition(r);
			const double next = dot(r, z);
			for (std::size_t i = 0; i < p.size(); ++i)
			{
				p[i] = z[i] + p[i] * (next / rz);
			}
			rz = next;
		}
		if (!std::ranges::all_of(x_, [](double v) { return std::isfinite(v); }))
		{
			return false;
		}
		for (const std::uint32_t f : faces_)
		{
			for (std::size_t i = 0; i < mesh_.faces[f].corners.size(); ++i)
			{
				const std::uint32_t point = points_.at(charts_.Point(charts_.Id(f, i)));
				// 計算は上が正、UV は下が正。
				mesh_.faces[f].corners[i].uv[set] = {static_cast<float>(x_[point * 2]),
				                                     static_cast<float>(-x_[point * 2 + 1])};
			}
		}
		return true;
	}

private:
	struct Triangle
	{
		std::array<std::uint32_t, 3> point;
		// 相似の式の係数。複素数の実部と虚部。
		std::array<double, 3> re;
		std::array<double, 3> im;
	};

	void AddTriangle(std::uint32_t f, const std::array<std::uint32_t, 3>& corners)
	{
		Triangle triangle{};
		std::array<Vec3, 3> p;
		for (int i = 0; i < 3; ++i)
		{
			p[i] = mesh_.vertices[mesh_.faces[f].corners[corners[i]].vertex].position;
			const std::uint32_t root = charts_.Point(charts_.Id(f, corners[i]));
			const auto [it, added] =
			    points_.try_emplace(root, static_cast<std::uint32_t>(positions_.size()));
			if (added)
			{
				positions_.push_back(p[i]);
			}
			triangle.point[i] = it->second;
		}
		const Vec3 along = p[1] - p[0];
		const double x1 = Length(along);
		const double twice = Length(Cross(along, p[2] - p[0]));
		if (x1 <= 0.0 || twice <= 0.0)
		{
			return;
		}
		const double x2 = Dot(p[2] - p[0], along) / x1;
		const double y2 = twice / x1;
		const double scale = 1.0 / std::sqrt(twice);
		// 頂点 i の係数は、向かいの辺を表す複素数。
		triangle.re = {(x2 - x1) * scale, -x2 * scale, x1 * scale};
		triangle.im = {y2 * scale, -y2 * scale, 0.0};
		triangles_.push_back(triangle);
	}

	std::uint32_t Farthest(const Vec3& from) const
	{
		return static_cast<std::uint32_t>(
		    std::ranges::max_element(positions_, {},
		                             [&from](const Vec3& p) { return Length(p - from); }) -
		    positions_.begin());
	}

	// 最小二乗の行列 (AᵀA) をかける。
	std::vector<double> Multiply(const std::vector<double>& v) const
	{
		std::vector<double> out(v.size(), 0.0);
		for (const Triangle& t : triangles_)
		{
			double re = 0.0;
			double im = 0.0;
			for (int i = 0; i < 3; ++i)
			{
				const double x = v[t.point[i] * 2];
				const double y = v[t.point[i] * 2 + 1];
				re += t.re[i] * x - t.im[i] * y;
				im += t.im[i] * x + t.re[i] * y;
			}
			for (int i = 0; i < 3; ++i)
			{
				out[t.point[i] * 2] += t.re[i] * re + t.im[i] * im;
				out[t.point[i] * 2 + 1] += t.re[i] * im - t.im[i] * re;
			}
		}
		return out;
	}

	EditMesh& mesh_;
	UvCharts& charts_;
	const std::vector<std::uint32_t>& faces_;
	std::unordered_map<std::uint32_t, std::uint32_t> points_;
	std::vector<Vec3> positions_;
	std::vector<Triangle> triangles_;
	std::vector<double> x_;
};

// 面の向きが近いものどうしに分けて、それぞれを向きに沿って投影する。
Islands ProjectByNormal(EditMesh& mesh,
                        int set,
                        const std::vector<std::uint32_t>& faces,
                        float angle_degrees)
{
	const Topology topology(mesh);
	std::unordered_map<std::uint32_t, int> group;
	std::vector<std::pair<float, std::uint32_t>> order;
	for (const std::uint32_t f : faces)
	{
		group[f] = kNone;
		Vec3 cross;
		const EditFace& face = mesh.faces[f];
		const Vec3 a = mesh.vertices[face.corners[0].vertex].position;
		for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
		{
			cross = cross + Cross(mesh.vertices[face.corners[i].vertex].position - a,
			                      mesh.vertices[face.corners[i + 1].vertex].position - a);
		}
		order.push_back({-Length(cross), f});
	}
	// 広い面から順に、まわりへ広げる。
	std::ranges::sort(order);
	const float limit = std::cos(angle_degrees * kPi / 180.0f);
	Islands islands;
	for (const auto& [area, seed] : order)
	{
		if (group[seed] != kNone)
		{
			continue;
		}
		const int id = static_cast<int>(islands.size());
		std::vector<std::uint32_t> members = {seed};
		group[seed] = id;
		const Vec3 direction = FaceNormal(mesh, mesh.faces[seed]);
		Vec3 sum;
		for (std::size_t i = 0; i < members.size(); ++i)
		{
			const EditFace& face = mesh.faces[members[i]];
			sum = sum + FaceNormal(mesh, face);
			for (std::size_t c = 0; c < face.corners.size(); ++c)
			{
				const EdgeKey edge = MakeEdge(face.corners[c].vertex, VertexAt(face, c + 1));
				for (const FaceCorner& next : topology.edges.at(edge))
				{
					const auto it = group.find(next.face);
					if (it != group.end() && it->second == kNone && !mesh.flags(edge).seam &&
					    Dot(FaceNormal(mesh, mesh.faces[next.face]), direction) >= limit)
					{
						it->second = id;
						members.push_back(next.face);
					}
				}
			}
		}
		const Vec3 normal = Normalize(sum, direction);
		const Vec3 side = std::abs(normal.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
		// 表から見て右が u の正、上が v の負になる向き。
		const Vec3 right = Normalize(Cross(normal, side), {1, 0, 0});
		const Vec3 up = Cross(right, normal);
		for (const std::uint32_t f : members)
		{
			for (EditCorner& corner : mesh.faces[f].corners)
			{
				const Vec3& p = mesh.vertices[corner.vertex].position;
				corner.uv[set] = {Dot(p, right), -Dot(p, up)};
			}
		}
		islands.push_back(std::move(members));
	}
	return islands;
}

bool HasActive(const EditMesh& mesh) { return std::ranges::any_of(mesh.faces, IsActive); }

}  // namespace

bool UnwrapUv(EditMesh& mesh, int set, float margin)
{
	if (!HasActive(mesh))
	{
		return false;
	}
	const auto linked = [&mesh](EdgeKey edge, const FaceCorner&, const FaceCorner&)
	{ return !mesh.flags(edge).seam; };
	UvCharts charts(mesh, linked);
	const Topology topology(mesh);
	Islands islands;
	for (const std::vector<std::uint32_t>& faces : charts.Islands(mesh))
	{
		// 広げるには、どこかに端がなければならない。切り開いたあとの点・辺・面の数から、
		// 円板と同じつながり方かを見る。
		std::set<std::uint32_t> points;
		std::set<std::pair<std::uint32_t, std::uint32_t>> edges;
		for (const std::uint32_t f : faces)
		{
			const std::size_t n = mesh.faces[f].corners.size();
			for (std::size_t i = 0; i < n; ++i)
			{
				const std::uint32_t a = charts.Point(charts.Id(f, i));
				const std::uint32_t b = charts.Point(charts.Id(f, (i + 1) % n));
				points.insert(a);
				edges.insert({std::min(a, b), std::max(a, b)});
			}
		}
		const auto euler = static_cast<std::ptrdiff_t>(points.size() + faces.size()) -
		                   static_cast<std::ptrdiff_t>(edges.size());
		if (euler == 2 || !ConformalMap(mesh, charts, faces).Solve(set))
		{
			std::ranges::move(ProjectByNormal(mesh, set, faces, 66.0f),
			                  std::back_inserter(islands));
		}
		else
		{
			islands.push_back(faces);
		}
	}
	mesh.has_uv[set] = true;
	MatchArea(mesh, set, islands, 1.0);
	PackIslands(mesh, set, islands, margin, true);
	return true;
}

bool SmartProjectUv(EditMesh& mesh, int set, float angle_degrees, float margin)
{
	std::vector<std::uint32_t> faces;
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		if (IsActive(mesh.faces[f]))
		{
			faces.push_back(f);
		}
	}
	if (faces.empty())
	{
		return false;
	}
	mesh.has_uv[set] = true;
	PackIslands(mesh, set, ProjectByNormal(mesh, set, faces, angle_degrees), margin, true);
	return true;
}

bool ProjectUv(EditMesh& mesh, int set, const UvProjectOptions& options)
{
	if (!HasActive(mesh))
	{
		return false;
	}
	mesh.has_uv[set] = true;
	const auto component = [](const Vec3& v, int axis)
	{ return axis == 0 ? v.x : axis == 1 ? v.y : v.z; };
	std::vector<std::uint32_t> faces;
	Vec3 center;
	float count = 0.0f;
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		if (IsActive(mesh.faces[f]))
		{
			faces.push_back(f);
			center = center + FaceCenter(mesh, mesh.faces[f]);
			count += 1.0f;
		}
	}
	center = center * (1.0f / count);
	const int side = options.axis == 2 ? 0 : 2;
	const int front = options.axis == 0 ? 1 : 0;
	const bool round =
	    options.kind == UvProjection::kCylinder || options.kind == UvProjection::kSphere;
	for (const std::uint32_t f : faces)
	{
		EditFace& face = mesh.faces[f];
		const Vec3 normal = FaceNormal(mesh, face);
		std::vector<bool> on_axis;
		for (EditCorner& corner : face.corners)
		{
			const Vec3& world = mesh.vertices[corner.vertex].position;
			Vec2& uv = corner.uv[set];
			if (options.kind == UvProjection::kPlane)
			{
				uv = {Dot(world, options.right), -Dot(world, options.up)};
				continue;
			}
			if (options.kind == UvProjection::kBox)
			{
				const Vec3 a = {std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)};
				if (a.x >= a.y && a.x >= a.z)
				{
					uv = {normal.x > 0.0f ? world.z : -world.z, -world.y};
				}
				else if (a.y >= a.z)
				{
					uv = {world.x, normal.y > 0.0f ? -world.z : world.z};
				}
				else
				{
					uv = {normal.z > 0.0f ? -world.x : world.x, -world.y};
				}
				continue;
			}
			const Vec3 p = world - center;
			const float x = component(p, front);
			const float z = component(p, side);
			const float height = component(p, options.axis);
			const float radius = std::hypot(x, z);
			on_axis.push_back(radius < 1e-4f * (std::abs(height) + radius));
			uv.x = std::atan2(x, -z) / (2.0f * kPi) + 0.5f;
			uv.y = options.kind == UvProjection::kSphere
			           ? 0.5f - std::atan2(height, radius) / kPi
			           : -height;
		}
		if (!round)
		{
			continue;
		}
		// 一周の継ぎ目をまたぐ面は、片側を 1 周分ずらす。軸の上の点は、まわりの平均にする。
		float high = 0.0f;
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			high = on_axis[i] ? high : std::max(high, face.corners[i].uv[set].x);
		}
		float sum = 0.0f;
		float others = 0.0f;
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			float& u = face.corners[i].uv[set].x;
			if (!on_axis[i])
			{
				u += high - u > 0.5f ? 1.0f : 0.0f;
				sum += u;
				others += 1.0f;
			}
		}
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			if (on_axis[i] && others > 0.0f)
			{
				face.corners[i].uv[set].x = sum / others;
			}
		}
	}
	const UvBounds bounds = BoundsOf(mesh, set, faces);
	if (options.kind == UvProjection::kSphere)
	{
		return true;
	}
	// 円柱は、まわりをちょうど 1 にして、高さだけを合わせる。
	const bool fit = options.size <= 0.0f;
	const float extent = options.kind == UvProjection::kCylinder
	                         ? bounds.height()
	                         : std::max(bounds.width(), bounds.height());
	const float scale = fit ? (extent > 0.0f ? 1.0f / extent : 1.0f) : 1.0f / options.size;
	ForEachUv(mesh, set, faces,
	          [&](Vec2& uv)
	          {
		          if (options.kind != UvProjection::kCylinder)
		          {
			          uv.x = (uv.x - (fit ? bounds.min.x : 0.0f)) * scale;
		          }
		          uv.y = (uv.y - (fit ? bounds.min.y : 0.0f)) * scale;
	          });
	return true;
}

bool PackUv(EditMesh& mesh, int set, float margin, bool rotate)
{
	if (!mesh.has_uv[set] || !HasActive(mesh))
	{
		return false;
	}
	PackIslands(mesh, set, ChartsByUv(mesh, set).Islands(mesh), margin, rotate);
	return true;
}

bool AverageUvScale(EditMesh& mesh, int set)
{
	if (!mesh.has_uv[set] || !HasActive(mesh))
	{
		return false;
	}
	const Islands islands = ChartsByUv(mesh, set).Islands(mesh);
	Areas total;
	for (const std::vector<std::uint32_t>& island : islands)
	{
		const Areas areas = AreasOf(mesh, set, island);
		total.shape += areas.shape;
		total.uv += areas.uv;
	}
	if (total.shape <= 0.0 || total.uv <= 0.0)
	{
		return false;
	}
	MatchArea(mesh, set, islands, std::sqrt(total.uv / total.shape));
	return true;
}

bool RelaxUv(EditMesh& mesh, int set, int iterations)
{
	if (!mesh.has_uv[set] || !HasActive(mesh))
	{
		return false;
	}
	UvCharts charts = ChartsByUv(mesh, set);
	struct Point
	{
		Vec2 uv;
		std::map<std::uint32_t, float> neighbors;
		bool border = false;
	};
	std::unordered_map<std::uint32_t, Point> points;
	std::map<std::pair<std::uint32_t, std::uint32_t>, int> uses;
	for (const std::vector<std::uint32_t>& island : charts.Islands(mesh))
	{
		for (const std::uint32_t f : island)
		{
			const EditFace& face = mesh.faces[f];
			const std::size_t n = face.corners.size();
			for (std::size_t i = 0; i < n; ++i)
			{
				const std::uint32_t a = charts.Point(charts.Id(f, i));
				const std::uint32_t b = charts.Point(charts.Id(f, (i + 1) % n));
				points[a].uv = face.corners[i].uv[set];
				++uses[{std::min(a, b), std::max(a, b)}];
				// 辺が短いほど強く引き合うので、形のとおりの間隔に近づく。
				const float length =
				    Length(mesh.vertices[face.corners[i].vertex].position -
				           mesh.vertices[VertexAt(face, i + 1)].position);
				points[a].neighbors[b] = 1.0f / std::max(length, 1e-6f);
				points[b].neighbors[a] = 1.0f / std::max(length, 1e-6f);
			}
		}
	}
	for (const auto& [edge, count] : uses)
	{
		if (count == 1)
		{
			points[edge.first].border = true;
			points[edge.second].border = true;
		}
	}
	for (int step = 0; step < iterations; ++step)
	{
		for (auto& [id, point] : points)
		{
			Vec2 sum;
			float total = 0.0f;
			for (const auto& [other, weight] : point.neighbors)
			{
				const Vec2& uv = points.at(other).uv;
				sum = {sum.x + uv.x * weight, sum.y + uv.y * weight};
				total += weight;
			}
			if (!point.border && total > 0.0f)
			{
				point.uv = {sum.x / total, sum.y / total};
			}
		}
	}
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (std::size_t i = 0; IsActive(mesh.faces[f]) && i < mesh.faces[f].corners.size(); ++i)
		{
			mesh.faces[f].corners[i].uv[set] = points.at(charts.Point(charts.Id(f, i))).uv;
		}
	}
	return true;
}

bool SeamsFromUv(EditMesh& mesh, int set)
{
	if (!mesh.has_uv[set] || !HasActive(mesh))
	{
		return false;
	}
	std::vector<std::pair<EdgeKey, bool>> seams;
	for (const auto& [edge, around] : Topology(mesh).edges)
	{
		if (around.size() != 2 || !IsActive(mesh.faces[around[0].face]) ||
		    !IsActive(mesh.faces[around[1].face]))
		{
			continue;
		}
		const auto uv_at = [&](const FaceCorner& fc, std::uint32_t vertex) -> const EditCorner&
		{
			const EditFace& face = mesh.faces[fc.face];
			return face.corners[(fc.corner + (VertexAt(face, fc.corner) == vertex ? 0 : 1)) %
			                    face.corners.size()];
		};
		const bool joined =
		    SameUv(uv_at(around[0], EdgeA(edge)), uv_at(around[1], EdgeA(edge)), set) &&
		    SameUv(uv_at(around[0], EdgeB(edge)), uv_at(around[1], EdgeB(edge)), set);
		seams.push_back({edge, !joined});
	}
	for (const auto& [edge, seam] : seams)
	{
		if (seam || mesh.marks.contains(edge))
		{
			mesh.marks[edge].seam = seam;
		}
	}
	return true;
}

bool SeamsFromSharp(EditMesh& mesh)
{
	bool any = false;
	for (auto& [edge, flags] : mesh.marks)
	{
		any = any || (flags.sharp && !flags.seam);
		flags.seam = flags.seam || flags.sharp;
	}
	return any;
}

std::vector<int> UvIslands(const EditMesh& mesh, int set)
{
	std::vector<int> out(mesh.faces.size(), kNone);
	int id = 0;
	for (const std::vector<std::uint32_t>& island : ChartsByUv(mesh, set).Islands(mesh))
	{
		for (const std::uint32_t f : island)
		{
			out[f] = id;
		}
		++id;
	}
	return out;
}

bool TransformUv(EditMesh& mesh, int set, const UvTransform& transform)
{
	bool any = false;
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			if (!corner.uv_selected || !IsActive(face))
			{
				continue;
			}
			const Vec2& uv = corner.uv[set];
			const Vec2 turned = Turn({(uv.x - transform.center.x) * transform.scale.x,
			                          (uv.y - transform.center.y) * transform.scale.y},
			                         transform.radians);
			corner.uv[set] = {transform.center.x + turned.x + transform.move.x,
			                  transform.center.y + turned.y + transform.move.y};
			any = true;
		}
	}
	return any;
}

bool StitchUv(EditMesh& mesh, int set, float distance)
{
	std::unordered_map<std::uint32_t, std::vector<EditCorner*>> by_vertex;
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			if (corner.uv_selected && IsActive(face))
			{
				by_vertex[corner.vertex].push_back(&corner);
			}
		}
	}
	bool any = false;
	for (auto& [vertex, corners] : by_vertex)
	{
		std::vector<bool> done(corners.size(), false);
		for (std::size_t i = 0; i < corners.size(); ++i)
		{
			Vec2 sum;
			std::vector<std::size_t> near_by;
			const Vec2 home = corners[i]->uv[set];
			for (std::size_t j = i; j < corners.size() && !done[i]; ++j)
			{
				const Vec2& uv = corners[j]->uv[set];
				if (!done[j] && std::hypot(uv.x - home.x, uv.y - home.y) <= distance)
				{
					sum = {sum.x + uv.x, sum.y + uv.y};
					near_by.push_back(j);
				}
			}
			const auto count = static_cast<float>(near_by.size());
			for (const std::size_t j : near_by)
			{
				const Vec2 average = {sum.x / count, sum.y / count};
				any = any || std::abs(corners[j]->uv[set].x - average.x) > 1e-7f ||
				      std::abs(corners[j]->uv[set].y - average.y) > 1e-7f;
				corners[j]->uv[set] = average;
				done[j] = true;
			}
		}
	}
	return any;
}

bool AlignUv(EditMesh& mesh, int set, bool horizontal)
{
	float sum = 0.0f;
	float count = 0.0f;
	const auto value = [set, horizontal](EditCorner& corner) -> float&
	{ return horizontal ? corner.uv[set].y : corner.uv[set].x; };
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			if (corner.uv_selected && IsActive(face))
			{
				sum += value(corner);
				count += 1.0f;
			}
		}
	}
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			if (corner.uv_selected && IsActive(face))
			{
				value(corner) = sum / count;
			}
		}
	}
	return count > 0.0f;
}

void SelectUvIslands(EditMesh& mesh, int set)
{
	const std::vector<int> islands = UvIslands(mesh, set);
	std::set<int> chosen;
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		if (std::ranges::any_of(mesh.faces[f].corners, &EditCorner::uv_selected))
		{
			chosen.insert(islands[f]);
		}
	}
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			corner.uv_selected = islands[f] != kNone && chosen.contains(islands[f]);
		}
	}
}

}  // namespace dxe
