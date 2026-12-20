#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "dxe/mesh_ops.h"
#include "dxe/modifiers.h"
#include "mesh_tools.h"
#include "planar_regions.h"

namespace dxe
{

namespace
{

// 面どうしが交わる線を全部求めて、その線で面を区切り、区切った所ごとに相手の内側か外側かを
// 調べて、残すものを選ぶ。

struct Box
{
	Vec3 min{1e30f, 1e30f, 1e30f};
	Vec3 max{-1e30f, -1e30f, -1e30f};

	void Add(const Vec3& p)
	{
		min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
		max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
	}
	bool Overlaps(const Box& other, float margin) const
	{
		return min.x <= other.max.x + margin && other.min.x <= max.x + margin &&
		       min.y <= other.max.y + margin && other.min.y <= max.y + margin &&
		       min.z <= other.max.z + margin && other.min.z <= max.z + margin;
	}
};

using Segment = std::pair<Vec3, Vec3>;

struct Triangle
{
	std::uint32_t face = 0;
	// 元の面の、角の番号。
	std::array<std::uint32_t, 3> corners{};
	std::array<Vec3, 3> p;
	Vec3 normal;
	Box box;
	// 相手の面と交わる線。
	std::vector<Segment> cuts;
};

std::vector<Triangle> Triangles(const EditMesh& mesh, std::size_t first, std::size_t last)
{
	std::vector<Triangle> out;
	for (std::size_t f = first; f < last; ++f)
	{
		const EditFace& face = mesh.faces[f];
		for (const std::array<std::uint32_t, 3>& corners : Triangulate(mesh, face))
		{
			Triangle triangle{.face = static_cast<std::uint32_t>(f), .corners = corners};
			for (int i = 0; i < 3; ++i)
			{
				triangle.p[i] = mesh.vertices[face.corners[corners[i]].vertex].position;
				triangle.box.Add(triangle.p[i]);
			}
			triangle.normal = Normalize(
			    Cross(triangle.p[2] - triangle.p[0], triangle.p[1] - triangle.p[0]), {});
			out.push_back(std::move(triangle));
		}
	}
	return out;
}

// triangle の 3 つの頂点の、plane の面からの距離。ほぼ 0 なら 0 にそろえる。
std::array<float, 3> Distances(const Triangle& triangle, const Triangle& plane, float epsilon)
{
	std::array<float, 3> out;
	for (int i = 0; i < 3; ++i)
	{
		out[i] = Dot(triangle.p[i] - plane.p[0], plane.normal);
		out[i] = std::abs(out[i]) <= epsilon ? 0.0f : out[i];
	}
	return out;
}

// 三角形のふちが、相手の平面を通る点。隣の三角形と同じ辺からは、まったく同じ点が出る。
std::vector<Vec3> PointsOnPlane(const Triangle& triangle, const std::array<float, 3>& distance)
{
	std::vector<Vec3> out;
	for (int i = 0; i < 3; ++i)
	{
		const int j = (i + 1) % 3;
		if (distance[i] == 0.0f)
		{
			out.push_back(triangle.p[i]);
		}
		else if (distance[i] * distance[j] < 0.0f)
		{
			const bool forward = distance[i] < 0.0f;
			const int a = forward ? i : j;
			const int b = forward ? j : i;
			out.push_back(Lerp(triangle.p[a], triangle.p[b],
			                   distance[a] / (distance[a] - distance[b])));
		}
	}
	return out;
}

std::optional<Segment> Intersect(const Triangle& a, const Triangle& b, float epsilon)
{
	const std::vector<Vec3> from_a = PointsOnPlane(a, Distances(a, b, epsilon));
	const std::vector<Vec3> from_b = PointsOnPlane(b, Distances(b, a, epsilon));
	const Vec3 direction = Normalize(Cross(a.normal, b.normal), {});
	if (from_a.size() != 2 || from_b.size() != 2 || Dot(direction, direction) < 0.5f)
	{
		return std::nullopt;
	}
	// 2 つの線分の重なり。
	const auto order = [&direction](const std::vector<Vec3>& points)
	{
		const bool swap = Dot(points[0], direction) > Dot(points[1], direction);
		return std::pair(points[swap ? 1 : 0], points[swap ? 0 : 1]);
	};
	const auto [a0, a1] = order(from_a);
	const auto [b0, b1] = order(from_b);
	const Vec3 start = Dot(a0, direction) >= Dot(b0, direction) ? a0 : b0;
	const Vec3 end = Dot(a1, direction) <= Dot(b1, direction) ? a1 : b1;
	if (Dot(end - start, direction) <= epsilon)
	{
		return std::nullopt;
	}
	return Segment(start, end);
}

void FindCuts(std::vector<Triangle>& first, std::vector<Triangle>& second, float epsilon)
{
	std::vector<Triangle*> sorted;
	Box box;
	for (Triangle& triangle : second)
	{
		sorted.push_back(&triangle);
		box.Add(triangle.box.min);
		box.Add(triangle.box.max);
	}
	std::ranges::sort(sorted, {}, [](const Triangle* t) { return t->box.min.x; });
	for (Triangle& a : first)
	{
		if (!a.box.Overlaps(box, epsilon))
		{
			continue;
		}
		for (Triangle* b : sorted)
		{
			if (b->box.min.x > a.box.max.x + epsilon)
			{
				break;
			}
			if (!a.box.Overlaps(b->box, epsilon))
			{
				continue;
			}
			if (const auto segment = Intersect(a, *b, epsilon))
			{
				a.cuts.push_back(*segment);
				b->cuts.push_back(*segment);
			}
		}
	}
}

enum class Side
{
	kOutside,
	kInside,
	// 相手の面の上にあって、向きが同じか反対。
	kSameFace,
	kOppositeFace,
};

// point が閉じた形の内側にあるか。形に立てた三角形の、point から見た広さを足して決める。
bool IsInside(const std::vector<Triangle>& triangles, const Vec3& point)
{
	double sum = 0.0;
	for (const Triangle& triangle : triangles)
	{
		const Vec3 a = triangle.p[0] - point;
		const Vec3 b = triangle.p[1] - point;
		const Vec3 c = triangle.p[2] - point;
		const double la = Length(a);
		const double lb = Length(b);
		const double lc = Length(c);
		const double volume = Dot(a, Cross(b, c));
		const double base = la * lb * lc + Dot(a, b) * lc + Dot(b, c) * la + Dot(c, a) * lb;
		sum += 2.0 * std::atan2(volume, base);
	}
	return std::abs(sum) > 2.0 * std::numbers::pi;
}

Side Classify(const std::vector<Triangle>& others,
              const Vec3& point,
              const Vec3& normal,
              float epsilon)
{
	for (const Triangle& triangle : others)
	{
		const float facing = Dot(triangle.normal, normal);
		if (std::abs(facing) < 0.999f ||
		    std::abs(Dot(point - triangle.p[0], triangle.normal)) > epsilon * 4.0f)
		{
			continue;
		}
		bool within = true;
		for (int i = 0; i < 3; ++i)
		{
			const Vec3 along = triangle.p[(i + 1) % 3] - triangle.p[i];
			// 並びの外積は法線の逆なので、中は法線と辺の外積の逆側。
			within = within && Dot(Cross(triangle.normal, along), point - triangle.p[i]) <=
			                       epsilon * Length(along);
		}
		if (within)
		{
			return facing > 0.0f ? Side::kSameFace : Side::kOppositeFace;
		}
	}
	return IsInside(others, point) ? Side::kInside : Side::kOutside;
}

struct Keep
{
	bool outside;
	bool inside;
	bool same_face;
	bool opposite_face;

	bool operator()(Side side) const
	{
		return side == Side::kOutside    ? outside
		       : side == Side::kInside   ? inside
		       : side == Side::kSameFace ? same_face
		                                 : opposite_face;
	}
};

using Polygon = std::vector<EditCorner>;

// 残った面と、その元の面の番号。patch が同じものは、あとで 1 枚にまとめてよい。
struct KeptFace
{
	EditFace face;
	std::uint32_t source = 0;
	std::uint32_t patch = 0;
};

// 面 (last − first 枚) を、相手の面との交わりで区切って選ぶ。
class Selector
{
public:
	Selector(EditMesh& mesh,
	         const std::vector<Triangle>& others,
	         const Keep& keep,
	         bool flip,
	         float epsilon,
	         std::vector<KeptFace>& out)
	    : mesh_(mesh), others_(others), keep_(keep), flip_(flip), epsilon_(epsilon), out_(out)
	{
	}

	void Run(const std::vector<Triangle>& triangles)
	{
		std::vector<std::vector<const Triangle*>> by_face(mesh_.faces.size());
		for (const Triangle& triangle : triangles)
		{
			by_face[triangle.face].push_back(&triangle);
		}
		const auto is_whole = [&by_face](std::uint32_t f)
		{
			return std::ranges::all_of(by_face[f],
			                           [](const Triangle* t) { return t->cuts.empty(); });
		};
		// 相手と交わっていない面は、つながっているものどうし同じ側にある。
		DisjointSets groups(mesh_.faces.size());
		for (const auto& [edge, around] : Topology(mesh_).edges)
		{
			for (std::size_t i = 1; i < around.size(); ++i)
			{
				if (is_whole(around[0].face) && is_whole(around[i].face))
				{
					groups.Join(around[0].face, around[i].face);
				}
			}
		}
		std::unordered_map<std::uint32_t, bool> kept;
		for (std::uint32_t f = 0; f < by_face.size(); ++f)
		{
			if (by_face[f].empty())
			{
				continue;
			}
			const EditFace& face = mesh_.faces[f];
			if (is_whole(f))
			{
				const std::uint32_t group = groups.Find(f);
				const auto it = kept.find(group);
				const bool keep = it != kept.end() ? it->second : IsKept(face);
				kept[group] = keep;
				if (keep)
				{
					Add(face.corners, f);
				}
				++patch_;
				continue;
			}
			// 平らな面の切れ端は、三角形をまたいで 1 つにまとめてよい。
			const bool flat = IsFlat(face);
			for (const Triangle* triangle : by_face[f])
			{
				for (const Polygon& piece : Cut(*triangle))
				{
					Add(piece, f);
				}
				patch_ += flat ? 0 : 1;
			}
			++patch_;
		}
	}

private:
	const Vec3& At(const EditCorner& corner) const { return mesh_.vertices[corner.vertex].position; }

	void Add(Polygon corners, std::uint32_t source)
	{
		EditFace face;
		face.material = mesh_.faces[source].material;
		face.hidden = mesh_.faces[source].hidden;
		if (flip_)
		{
			std::ranges::reverse(corners);
		}
		face.corners = std::move(corners);
		out_.push_back({std::move(face), source, patch_});
	}

	// 一番広い三角形の真ん中で、残すかどうかを決める。
	bool IsKept(const EditFace& face) const
	{
		float best = -1.0f;
		Vec3 center;
		for (const std::array<std::uint32_t, 3>& t : Triangulate(mesh_, face))
		{
			const Vec3& a = At(face.corners[t[0]]);
			const Vec3& b = At(face.corners[t[1]]);
			const Vec3& c = At(face.corners[t[2]]);
			const float area = Length(Cross(b - a, c - a));
			if (area > best)
			{
				best = area;
				center = (a + b + c) * (1.0f / 3.0f);
			}
		}
		return keep_(Classify(others_, center, FaceNormal(mesh_, face), epsilon_));
	}

	// 平らで、UV もゆがみなく張られているか。
	bool IsFlat(const EditFace& face) const
	{
		const EditCorner& a = face.corners[0];
		const EditCorner& b = face.corners[1];
		const EditCorner& c = face.corners[2];
		const Vec3 u = At(b) - At(a);
		const Vec3 v = At(c) - At(a);
		const Vec3 normal = Cross(u, v);
		const float area = Dot(normal, normal);
		return area > 0.0f &&
		       std::ranges::all_of(
		           face.corners,
		           [&](const EditCorner& corner)
		           {
			           const Vec3 p = At(corner) - At(a);
			           const float s = Dot(Cross(p, v), normal) / area;
			           const float t = Dot(Cross(u, p), normal) / area;
			           const EditCorner expected = MixTwo(a, b, s, c, t);
			           return std::abs(Dot(p, normal)) <= epsilon_ * std::sqrt(area) &&
			                  std::abs(expected.uv[0].x - corner.uv[0].x) < 1e-4f &&
			                  std::abs(expected.uv[0].y - corner.uv[0].y) < 1e-4f;
		           });
	}

	// 三角形を区切って、残す所を返す。
	std::vector<Polygon> Cut(const Triangle& triangle)
	{
		const EditFace& face = mesh_.faces[triangle.face];
		const std::array<EditCorner, 3> corners = {face.corners[triangle.corners[0]],
		                                           face.corners[triangle.corners[1]],
		                                           face.corners[triangle.corners[2]]};
		// 角を左回りに見る向きの座標。
		const Vec3 x_axis = Normalize(triangle.p[1] - triangle.p[0], {1, 0, 0});
		const Vec3 y_axis = Cross(x_axis, triangle.normal);
		std::vector<Vec3> positions = {triangle.p[0], triangle.p[1], triangle.p[2]};
		std::vector<std::pair<std::uint32_t, std::uint32_t>> segments = {{0, 1}, {1, 2}, {2, 0}};
		for (const auto& [from, to] : triangle.cuts)
		{
			const auto first = static_cast<std::uint32_t>(positions.size());
			positions.push_back(from);
			positions.push_back(to);
			segments.push_back({first, first + 1});
		}
		std::vector<Point2> points;
		for (const Vec3& p : positions)
		{
			points.push_back(
			    {Dot(p - triangle.p[0], x_axis), Dot(p - triangle.p[0], y_axis)});
		}
		const auto regions = FindRegions(points, segments, epsilon_ * 2.0f);
		for (std::size_t i = positions.size(); i < points.size(); ++i)
		{
			positions.push_back(triangle.p[0] + x_axis * static_cast<float>(points[i].x) +
			                    y_axis * static_cast<float>(points[i].y));
		}

		std::vector<std::optional<EditCorner>> made(points.size());
		std::ranges::copy(corners, made.begin());
		const auto corner_at = [&](std::uint32_t i)
		{
			if (!made[i])
			{
				made[i] = MakeCorner(corners, points, i, positions[i]);
			}
			return *made[i];
		};
		std::vector<Polygon> out;
		for (const std::vector<std::uint32_t>& region : regions)
		{
			EditFace piece;
			std::ranges::transform(region, std::back_inserter(piece.corners), corner_at);
			if (!IsKept(piece))
			{
				continue;
			}
			std::vector<std::uint32_t> unique = region;
			std::ranges::sort(unique);
			if (std::ranges::adjacent_find(unique) == unique.end())
			{
				out.push_back(std::move(piece.corners));
				continue;
			}
			// 穴のある所は、いったん三角形に分ける。あとで、穴のまわりの何枚かにまとめ直す。
			for (const std::array<std::uint32_t, 3>& t : Triangulate(mesh_, piece))
			{
				out.push_back({piece.corners[t[0]], piece.corners[t[1]], piece.corners[t[2]]});
			}
		}
		return out;
	}

	// 三角形の中の点の値を、3 つの角の値から作る。
	EditCorner MakeCorner(const std::array<EditCorner, 3>& corners,
	                      const std::vector<Point2>& points,
	                      std::uint32_t i,
	                      const Vec3& position)
	{
		const auto area = [&points](std::uint32_t a, std::uint32_t b, std::uint32_t c)
		{
			return (points[b].x - points[a].x) * (points[c].y - points[a].y) -
			       (points[b].y - points[a].y) * (points[c].x - points[a].x);
		};
		const double whole = area(0, 1, 2);
		const auto s = static_cast<float>(std::clamp(area(0, i, 2) / whole, 0.0, 1.0));
		const auto t = static_cast<float>(std::clamp(area(0, 1, i) / whole, 0.0, 1.0));
		const float rest = 1.0f - t;
		const EditVertex side = Mix(mesh_.vertices[corners[0].vertex],
		                            mesh_.vertices[corners[1].vertex],
		                            rest > 0.0f ? std::min(s / rest, 1.0f) : 0.0f);
		EditVertex vertex = Mix(side, mesh_.vertices[corners[2].vertex], t);
		vertex.position = position;
		vertex.original = position;
		EditCorner corner = MixTwo(corners[0], corners[1], s, corners[2], t);
		corner.vertex = AddVertex(mesh_, std::move(vertex));
		return corner;
	}

	EditMesh& mesh_;
	const std::vector<Triangle>& others_;
	Keep keep_;
	bool flip_;
	float epsilon_;
	std::vector<KeptFace>& out_;
	std::uint32_t patch_ = 0;
};

// 片側だけ細かく切れている辺に、足りない頂点を入れて隙間を閉じる。
void CloseGaps(EditMesh& mesh, float tolerance)
{
	const Topology topology(mesh);
	std::vector<EdgeKey> open;
	std::vector<std::uint32_t> ends;
	for (const auto& [edge, around] : topology.edges)
	{
		if (around.size() == 1)
		{
			open.push_back(edge);
			ends.push_back(EdgeA(edge));
			ends.push_back(EdgeB(edge));
		}
	}
	std::ranges::sort(ends);
	ends.erase(std::ranges::unique(ends).begin(), ends.end());
	EdgeInserts inserts;
	for (const EdgeKey edge : open)
	{
		const Vec3 a = mesh.vertices[EdgeA(edge)].position;
		const Vec3 along = mesh.vertices[EdgeB(edge)].position - a;
		const float length = Length(along);
		const EditFace& face = mesh.faces[topology.edges.at(edge)[0].face];
		std::vector<EdgeInsert> list;
		for (const std::uint32_t v : ends)
		{
			const Vec3 offset = mesh.vertices[v].position - a;
			const float t = Dot(offset, along) / (length * length);
			if (t > 0.0f && t < 1.0f && Length(offset - along * t) <= tolerance &&
			    std::ranges::none_of(face.corners,
			                         [v](const EditCorner& corner) { return corner.vertex == v; }))
			{
				list.push_back({t, v});
			}
		}
		if (!list.empty())
		{
			std::ranges::sort(list, {}, &EdgeInsert::t);
			inserts[edge] = std::move(list);
		}
	}
	InsertOnEdges(mesh, inserts);
}

// 隣り合う 2 つの多角形を 1 つにする。穴が空いたり、点でくっついたりするならやめる。
std::optional<Polygon> Join(const Polygon& p, const Polygon& q)
{
	const std::size_t n = p.size();
	const std::size_t m = q.size();
	const auto index_in_q = [&q](std::uint32_t vertex)
	{
		return static_cast<std::size_t>(std::ranges::find(q, vertex, &EditCorner::vertex) -
		                                q.begin());
	};
	std::vector<bool> shared(n);
	std::size_t edges = 0;
	std::size_t vertices = 0;
	for (std::size_t i = 0; i < n; ++i)
	{
		const std::size_t at = index_in_q(p[i].vertex);
		vertices += at < m ? 1 : 0;
		shared[i] = at < m && q[(at + m - 1) % m].vertex == p[(i + 1) % n].vertex;
		edges += shared[i] ? 1 : 0;
	}
	if (edges == 0 || edges == n || edges == m || vertices != edges + 1)
	{
		return std::nullopt;
	}
	std::size_t start = 0;
	while (!shared[start] || shared[(start + n - 1) % n])
	{
		++start;
	}
	for (std::size_t i = 0; i < edges; ++i)
	{
		if (!shared[(start + i) % n])
		{
			return std::nullopt;
		}
	}
	Polygon out;
	for (std::size_t i = edges; i <= n; ++i)
	{
		out.push_back(p[(start + i) % n]);
	}
	const std::uint32_t last = p[(start + edges) % n].vertex;
	for (std::size_t i = index_in_q(p[start].vertex) + 1; q[i % m].vertex != last; ++i)
	{
		out.push_back(q[i % m]);
	}
	return out;
}

// 同じ面の切れ端をつなぎ直し、途中にだけ残った頂点 (first_new 番から) を除く。
void JoinPieces(EditMesh& mesh, std::vector<KeptFace>& faces, std::uint32_t first_new)
{
	const auto corners = [&mesh](std::size_t f) -> Polygon& { return mesh.faces[f].corners; };
	std::size_t last = 0;
	for (std::size_t first = 0; first < faces.size(); first = last)
	{
		while (last < faces.size() && faces[last].patch == faces[first].patch)
		{
			++last;
		}
		for (std::size_t i = first; i < last; ++i)
		{
			for (std::size_t j = first; j < last && !corners(i).empty();)
			{
				auto joined = i != j && !corners(j).empty() ? Join(corners(i), corners(j))
				                                            : std::optional<Polygon>();
				if (joined)
				{
					corners(i) = std::move(*joined);
					corners(j).clear();
				}
				// 大きくなったら、前に見た切れ端ともう一度比べる。
				j = joined ? first : j + 1;
			}
		}
	}
	std::size_t count = 0;
	for (std::size_t f = 0; f < faces.size(); ++f)
	{
		if (!corners(f).empty())
		{
			std::swap(mesh.faces[count], mesh.faces[f]);
			std::swap(faces[count], faces[f]);
			++count;
		}
	}
	mesh.faces.resize(count);
	faces.resize(count);

	const Topology topology(mesh);
	const auto is_spare = [&](const EditCorner& corner)
	{
		const std::uint32_t v = corner.vertex;
		if (v < first_new || topology.vertex_edges[v].size() != 2)
		{
			return false;
		}
		const auto direction = [&](EdgeKey edge)
		{
			const std::uint32_t other = EdgeA(edge) == v ? EdgeB(edge) : EdgeA(edge);
			return Normalize(mesh.vertices[other].position - mesh.vertices[v].position, {});
		};
		return Dot(direction(topology.vertex_edges[v][0]),
		           direction(topology.vertex_edges[v][1])) < -0.99999f;
	};
	for (EditFace& face : mesh.faces)
	{
		std::erase_if(face.corners, is_spare);
	}
}

// シャープと切れ目の印は元の辺から引き継ぎ、切り口はシャープにする。
void MarkEdges(EditMesh& mesh,
               const std::vector<KeptFace>& kept,
               const std::vector<EditFace>& sources,
               const std::unordered_map<EdgeKey, EdgeFlags>& marks,
               std::size_t border)
{
	const auto has = [&sources](std::uint32_t f, std::uint32_t vertex)
	{
		return std::ranges::find(sources[f].corners, vertex, &EditCorner::vertex) !=
		       sources[f].corners.end();
	};
	for (const auto& [edge, around] : Topology(mesh).edges)
	{
		if (around.size() != 2)
		{
			continue;
		}
		const std::uint32_t a = kept[around[0].face].source;
		const std::uint32_t b = kept[around[1].face].source;
		if ((a < border) != (b < border))
		{
			mesh.marks[edge].sharp = true;
			continue;
		}
		for (std::size_t i = 0; a != b && i < sources[a].corners.size(); ++i)
		{
			const EdgeKey old = MakeEdge(VertexAt(sources[a], i), VertexAt(sources[a], i + 1));
			const auto it = marks.find(old);
			if (it != marks.end() && has(b, EdgeA(old)) && has(b, EdgeB(old)))
			{
				mesh.marks[edge] = it->second;
			}
		}
	}
}

}  // namespace

bool Boolean(EditMesh& mesh, const EditMesh& other, const Mat4& transform, BooleanKind kind)
{
	if (mesh.faces.empty() || other.faces.empty())
	{
		return false;
	}
	// 骨・マテリアル・シェイプの番号をそろえるために、先に 1 つにまとめる。
	EditMesh work = mesh;
	Append(work, other, transform);
	const std::size_t border = mesh.faces.size();
	const auto first_new = static_cast<std::uint32_t>(work.vertices.size());
	Box box;
	for (const EditVertex& vertex : work.vertices)
	{
		box.Add(vertex.position);
	}
	const float epsilon = Length(box.max - box.min) * 2e-6f;
	std::vector<Triangle> first = Triangles(work, 0, border);
	std::vector<Triangle> second = Triangles(work, border, work.faces.size());
	FindCuts(first, second, epsilon);

	const bool subtract = kind == BooleanKind::kSubtract;
	const bool intersect = kind == BooleanKind::kIntersect;
	const bool add = kind == BooleanKind::kUnion;
	// 重なった面は、mesh の側だけを残す。
	std::vector<KeptFace> kept;
	Selector(work, second, {!intersect, intersect, !subtract, subtract}, false, epsilon, kept)
	    .Run(first);
	const std::size_t from_first = kept.size();
	Selector(work, first, {add, !add, false, false}, subtract, epsilon, kept).Run(second);
	if (kept.empty())
	{
		return false;
	}
	for (std::size_t i = from_first; i < kept.size(); ++i)
	{
		kept[i].patch += from_first > 0 ? kept[from_first - 1].patch + 1 : 0;
	}

	// 切り口の頂点は、面ごとに別々にできているので、1 つにまとめる。
	const std::vector<std::uint32_t> target = NearbyVertices(work, epsilon * 4.0f, false);
	const std::vector<EditFace> sources = std::move(work.faces);
	const std::unordered_map<EdgeKey, EdgeFlags> marks = std::move(work.marks);
	work.faces.clear();
	work.marks.clear();
	work.wires.clear();
	std::erase_if(kept,
	              [&](KeptFace& entry)
	              {
		              const auto same = [](const EditCorner& a, const EditCorner& b)
		              { return a.vertex == b.vertex; };
		              Polygon& corners = entry.face.corners;
		              for (EditCorner& corner : corners)
		              {
			              corner.vertex = target[corner.vertex];
		              }
		              corners.erase(std::ranges::unique(corners, same).begin(), corners.end());
		              while (corners.size() > 1 && same(corners.front(), corners.back()))
		              {
			              corners.pop_back();
		              }
		              if (corners.size() < 3)
		              {
			              return true;
		              }
		              work.faces.push_back(entry.face);
		              return false;
	              });
	CloseGaps(work, epsilon * 8.0f);
	JoinPieces(work, kept, first_new);
	MarkEdges(work, kept, sources, marks, border);
	work.Compact(false);
	SelectAll(work, true);
	mesh = std::move(work);
	return true;
}

}  // namespace dxe
