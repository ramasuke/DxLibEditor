#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include "dxe/mesh_ops.h"
#include "mesh_tools.h"

namespace dxe
{

namespace
{

// 辺の角を落とす。考え方は次のとおり。
//  1. 選んだ辺に触れている頂点のまわりで、面の角を内側か隣の辺の上へずらす
//  2. 選んだ辺ごとに、両側の面のあいだを帯でうめる
//  3. 頂点のまわりに残った穴を、多角形でふさぐ
class Beveler
{
public:
	Beveler(EditMesh& mesh, float width, int segments)
	    : mesh_(mesh), topology_(mesh), width_(width), segments_(segments)
	{
	}

	bool Run()
	{
		for (const EdgeKey edge : mesh_.selected_edges)
		{
			const auto it = topology_.edges.find(edge);
			if (it == topology_.edges.end() || it->second.size() != 2)
			{
				continue;
			}
			const FaceCorner& a = it->second[0];
			const FaceCorner& b = it->second[1];
			if (VertexAt(mesh_.faces[a.face], a.corner) != VertexAt(mesh_.faces[b.face], b.corner))
			{
				beveled_.insert(edge);
			}
		}
		if (beveled_.empty())
		{
			return false;
		}
		old_faces_ = mesh_.faces;
		origin_.resize(mesh_.vertices.size());
		for (std::uint32_t v = 0; v < origin_.size(); ++v)
		{
			origin_[v] = v;
		}
		MeasureSlides();
		MoveCorners();
		MoveMarks();
		AddStrips();
		AddCaps();
		for (EditFace& face : mesh_.faces)
		{
			face.has_original_normals = false;
		}
		mesh_.selected_edges.clear();
		mesh_.Compact(false);
		FlushSelection(mesh_, SelectMode::kFace);
		return true;
	}

private:
	using End = std::pair<std::uint32_t, EdgeKey>;

	Vec3 Position(std::uint32_t v) const { return mesh_.vertices[v].position; }
	bool IsBeveled(std::uint32_t a, std::uint32_t b) const
	{
		return beveled_.contains(MakeEdge(a, b));
	}

	std::uint32_t Add(EditVertex vertex, std::uint32_t origin)
	{
		vertex.selected = false;
		const std::uint32_t added = AddVertex(mesh_, std::move(vertex));
		origin_.push_back(origin);
		return added;
	}

	// 選んだ辺の隣にある、選んでいない辺の上を、どれだけずらすか。
	void MeasureSlides()
	{
		std::map<End, std::pair<float, int>> total;
		for (const EditFace& face : old_faces_)
		{
			const std::size_t n = face.corners.size();
			for (std::size_t i = 0; i < n; ++i)
			{
				const std::uint32_t v = VertexAt(face, i);
				const std::uint32_t previous = VertexAt(face, i + n - 1);
				const std::uint32_t next = VertexAt(face, i + 1);
				const bool in = IsBeveled(previous, v);
				const bool out = IsBeveled(v, next);
				if (in == out)
				{
					continue;
				}
				const Vec3 a = Normalize(Position(previous) - Position(v), {});
				const Vec3 b = Normalize(Position(next) - Position(v), {});
				const float sine = std::max(Length(Cross(a, b)), 0.2f);
				auto& [sum, count] = total[{v, MakeEdge(v, in ? next : previous)}];
				sum += width_ / sine;
				++count;
			}
		}
		for (const auto& [end, value] : total)
		{
			const auto& [v, edge] = end;
			const std::uint32_t other = EdgeA(edge) == v ? EdgeB(edge) : EdgeA(edge);
			const float length = Length(Position(other) - Position(v));
			// 両端からずらすときは、すれちがわないように半分で止める。
			const float limit = total.contains({other, edge}) ? 0.499f : 0.95f;
			const float t = length > 0.0f
			                    ? std::min(value.first / static_cast<float>(value.second) / length,
			                               limit)
			                    : 0.0f;
			slides_[end] = {t, Add(Mix(mesh_.vertices[v], mesh_.vertices[other], t), v)};
		}
	}

	std::optional<EditCorner> SlideCorner(const EditCorner& from, const EditCorner& to) const
	{
		const auto it = slides_.find({from.vertex, MakeEdge(from.vertex, to.vertex)});
		if (it == slides_.end())
		{
			return std::nullopt;
		}
		EditCorner corner = Mix(from, to, it->second.t);
		corner.vertex = it->second.vertex;
		return corner;
	}

	// 両側の辺を選んでいる角は、面の内側へずらす。
	EditCorner InsetCorner(const EditFace& face, std::size_t i)
	{
		const std::size_t n = face.corners.size();
		const EditCorner& corner = face.corners[i];
		const EditCorner& previous = face.corners[(i + n - 1) % n];
		const EditCorner& next = face.corners[(i + 1) % n];
		const Vec3 to_previous = Position(previous.vertex) - Position(corner.vertex);
		const Vec3 to_next = Position(next.vertex) - Position(corner.vertex);
		const float sine = Length(Cross(Normalize(to_previous, {}), Normalize(to_next, {})));
		EditVertex vertex = mesh_.vertices[corner.vertex];
		EditCorner out = corner;
		if (sine > 0.05f)
		{
			const float s = std::min(width_ / sine / Length(to_next), 0.499f);
			const float t = std::min(width_ / sine / Length(to_previous), 0.499f);
			vertex.position = vertex.position + to_next * s + to_previous * t;
			out = MixTwo(corner, next, s, previous, t);
		}
		else
		{
			// ほぼまっすぐな所では、辺と垂直に面の中へ入る。
			const Vec3 inward =
			    Cross(Normalize(to_next - to_previous, {}), FaceNormal(mesh_, face));
			vertex.position = vertex.position + inward * width_;
		}
		out.vertex = Add(std::move(vertex), corner.vertex);
		return out;
	}

	void MoveCorners()
	{
		side_.resize(old_faces_.size());
		for (std::size_t f = 0; f < old_faces_.size(); ++f)
		{
			const EditFace& face = old_faces_[f];
			const std::size_t n = face.corners.size();
			side_[f].resize(n);
			std::vector<EditCorner> corners;
			for (std::size_t i = 0; i < n; ++i)
			{
				const EditCorner& corner = face.corners[i];
				const EditCorner& previous = face.corners[(i + n - 1) % n];
				const EditCorner& next = face.corners[(i + 1) % n];
				const bool in = IsBeveled(previous.vertex, corner.vertex);
				const bool out = IsBeveled(corner.vertex, next.vertex);
				if (in || out)
				{
					side_[f][i] = in && out ? InsetCorner(face, i)
					                        : *SlideCorner(corner, in ? next : previous);
					corners.push_back(side_[f][i]);
					continue;
				}
				const auto before = SlideCorner(corner, previous);
				const auto after = SlideCorner(corner, next);
				if (before)
				{
					corners.push_back(*before);
				}
				if (!before || !after)
				{
					corners.push_back(corner);
				}
				if (after)
				{
					corners.push_back(*after);
				}
			}
			mesh_.faces[f].corners = std::move(corners);
			mesh_.faces[f].selected = false;
		}
	}

	void MoveMarks()
	{
		const auto marks = std::move(mesh_.marks);
		mesh_.marks.clear();
		for (const auto& [edge, flags] : marks)
		{
			if (beveled_.contains(edge))
			{
				continue;
			}
			const auto end = [&](std::uint32_t v)
			{
				const auto it = slides_.find({v, edge});
				return it == slides_.end() ? v : it->second.vertex;
			};
			mesh_.marks[MakeEdge(end(EdgeA(edge)), end(EdgeB(edge)))] = flags;
		}
	}

	// 帯の端の、a から b までの弧。元の角を頂点とする円に沿わせる。
	std::vector<EditCorner> Arc(const EditCorner& a, const EditCorner& b, std::uint32_t origin)
	{
		std::vector<EditCorner> out = {a};
		const Vec3 center = Position(origin);
		const Vec3 to_a = Normalize(Position(a.vertex) - center, {});
		const Vec3 to_b = Normalize(Position(b.vertex) - center, {});
		const float weight = std::sqrt(std::max((1.0f - Dot(to_a, to_b)) * 0.5f, 0.0f));
		for (int i = 1; i < segments_; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(segments_);
			const float p = (1.0f - t) * (1.0f - t);
			const float q = 2.0f * t * (1.0f - t) * weight;
			const float r = t * t;
			EditVertex vertex = Mix(mesh_.vertices[a.vertex], mesh_.vertices[b.vertex], t);
			vertex.position = (Position(a.vertex) * p + center * q + Position(b.vertex) * r) *
			                  (1.0f / (p + q + r));
			EditCorner corner = Mix(a, b, t);
			corner.vertex = Add(std::move(vertex), origin);
			out.push_back(corner);
		}
		out.push_back(b);
		return out;
	}

	void AddStrips()
	{
		std::vector<EdgeKey> edges(beveled_.begin(), beveled_.end());
		std::ranges::sort(edges);
		for (const EdgeKey edge : edges)
		{
			const FaceCorner one = topology_.edges.at(edge)[0];
			const FaceCorner two = topology_.edges.at(edge)[1];
			const auto side = [this](const FaceCorner& fc, std::uint32_t step)
			{ return side_[fc.face][(fc.corner + step) % side_[fc.face].size()]; };
			const std::uint32_t a = VertexAt(old_faces_[one.face], one.corner);
			const std::uint32_t b = VertexAt(old_faces_[one.face], one.corner + 1);
			const std::vector<EditCorner> at_a = Arc(side(one, 0), side(two, 1), a);
			const std::vector<EditCorner> at_b = Arc(side(one, 1), side(two, 0), b);
			for (int k = 0; k < segments_; ++k)
			{
				EditFace strip;
				strip.material = old_faces_[one.face].material;
				strip.selected = true;
				strip.corners = {at_b[k], at_a[k], at_a[k + 1], at_b[k + 1]};
				mesh_.faces.push_back(std::move(strip));
			}
			if (segments_ == 1)
			{
				// 1 段だけの角は、平らな面取りとして見せる。
				mesh_.marks[MakeEdge(at_a[0].vertex, at_b[0].vertex)].sharp = true;
				mesh_.marks[MakeEdge(at_a[1].vertex, at_b[1].vertex)].sharp = true;
			}
		}
	}

	void AddCaps()
	{
		for (EditFace& face : mesh_.faces)
		{
			std::vector<EditCorner>& corners = face.corners;
			corners.erase(std::unique(corners.begin(), corners.end(),
			                          [](const EditCorner& a, const EditCorner& b)
			                          { return a.vertex == b.vertex; }),
			              corners.end());
			while (corners.size() > 1 && corners.front().vertex == corners.back().vertex)
			{
				corners.pop_back();
			}
		}
		std::map<std::pair<std::uint32_t, std::uint32_t>, DirectedEdge> open;
		for (std::uint32_t f = 0; f < mesh_.faces.size(); ++f)
		{
			const EditFace& face = mesh_.faces[f];
			for (std::size_t i = 0; face.corners.size() >= 3 && i < face.corners.size(); ++i)
			{
				const std::uint32_t a = VertexAt(face, i);
				const EditCorner& next = face.corners[(i + 1) % face.corners.size()];
				if (origin_[a] == origin_[next.vertex] && open.erase({next.vertex, a}) == 0)
				{
					open[{a, next.vertex}] = {next, a, f};
				}
			}
		}
		std::vector<DirectedEdge> edges;
		for (const auto& [key, edge] : open)
		{
			edges.push_back(edge);
		}
		for (std::vector<EditCorner>& loop : TraceLoops(edges))
		{
			if (loop.size() >= 3)
			{
				EditFace cap;
				cap.material = mesh_.faces[edges[0].face].material;
				for (const DirectedEdge& edge : edges)
				{
					if (edge.from.vertex == loop[0].vertex)
					{
						cap.material = mesh_.faces[edge.face].material;
					}
				}
				for (std::size_t i = 0; segments_ == 1 && i < loop.size(); ++i)
				{
					mesh_.marks[MakeEdge(loop[i].vertex, loop[(i + 1) % loop.size()].vertex)]
					    .sharp = true;
				}
				cap.corners = std::move(loop);
				cap.selected = true;
				mesh_.faces.push_back(std::move(cap));
			}
		}
	}

	struct Slide
	{
		float t = 0.0f;
		std::uint32_t vertex = 0;
	};

	EditMesh& mesh_;
	const Topology topology_;
	float width_;
	int segments_;
	std::unordered_set<EdgeKey> beveled_;
	std::vector<EditFace> old_faces_;
	// 増やした頂点の、元の頂点。
	std::vector<std::uint32_t> origin_;
	std::map<End, Slide> slides_;
	// 選んだ辺に触れている面の角が、ずれた先。
	std::vector<std::vector<EditCorner>> side_;
};

}  // namespace

bool BevelSelected(EditMesh& mesh, float width, int segments)
{
	if (width <= 0.0f || segments < 1)
	{
		return false;
	}
	return Beveler(mesh, width, segments).Run();
}

}  // namespace dxe
