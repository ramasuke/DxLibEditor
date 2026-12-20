#include "dxe/modifiers.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <set>

#include "dxe/mesh_ops.h"
#include "mesh_tools.h"

namespace dxe
{

namespace
{

float& Component(Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
float Component(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

Vec3 AxisVector(int axis)
{
	Vec3 out;
	Component(out, axis) = 1.0f;
	return out;
}

// 頂点の値を、重みを付けて混ぜる。
class VertexBlend
{
public:
	void Add(const EditVertex& vertex, float weight)
	{
		total_ += weight;
		position_ = position_ + vertex.position * weight;
		outline_ += vertex.outline * weight;
		shapes_.resize(std::max(shapes_.size(), vertex.shapes.size()));
		for (std::size_t i = 0; i < vertex.shapes.size(); ++i)
		{
			shapes_[i] = shapes_[i] + vertex.shapes[i] * weight;
		}
		for (const auto& [bone, value] : vertex.weights)
		{
			weights_[bone] += value * weight;
		}
	}

	EditVertex Finish() const
	{
		const float scale = total_ != 0.0f ? 1.0f / total_ : 1.0f;
		EditVertex vertex;
		vertex.position = position_ * scale;
		vertex.original = vertex.position;
		vertex.outline = outline_ * scale;
		for (const Vec3& shape : shapes_)
		{
			vertex.shapes.push_back(shape * scale);
		}
		for (const auto& [bone, value] : weights_)
		{
			if (value * scale > 1e-5f)
			{
				vertex.weights.push_back({bone, value * scale});
			}
		}
		return vertex;
	}

private:
	Vec3 position_;
	float outline_ = 0.0f;
	std::vector<Vec3> shapes_;
	std::map<int, float> weights_;
	float total_ = 0.0f;
};

EditCorner AverageCorner(const EditFace& face)
{
	EditCorner out;
	out.color = {};
	const float share = 1.0f / static_cast<float>(face.corners.size());
	for (const EditCorner& corner : face.corners)
	{
		out.normal = out.normal + corner.normal * share;
		for (int set = 0; set < kMaxUvSets; ++set)
		{
			out.uv[set].x += corner.uv[set].x * share;
			out.uv[set].y += corner.uv[set].y * share;
		}
		out.color.x += corner.color.x * share;
		out.color.y += corner.color.y * share;
		out.color.z += corner.color.z * share;
		out.color.w += corner.color.w * share;
	}
	return out;
}

void SubdivideOnce(EditMesh& mesh, bool keep_sharp)
{
	const Topology topology(mesh);
	const std::size_t old_count = mesh.vertices.size();
	std::vector<EditVertex> vertices(old_count);
	const auto add = [&vertices](EditVertex vertex)
	{
		vertices.push_back(std::move(vertex));
		return static_cast<std::uint32_t>(vertices.size() - 1);
	};
	std::vector<std::uint32_t> face_point;
	for (const EditFace& face : mesh.faces)
	{
		VertexBlend blend;
		for (const EditCorner& corner : face.corners)
		{
			blend.Add(mesh.vertices[corner.vertex], 1.0f);
		}
		face_point.push_back(add(blend.Finish()));
	}
	// 丸めない辺。
	const auto is_crease = [&](EdgeKey edge, const std::vector<FaceCorner>& around)
	{ return around.size() != 2 || (keep_sharp && mesh.flags(edge).sharp); };
	std::unordered_map<EdgeKey, std::uint32_t> edge_point;
	for (const auto& [edge, around] : topology.edges)
	{
		VertexBlend blend;
		blend.Add(mesh.vertices[EdgeA(edge)], 1.0f);
		blend.Add(mesh.vertices[EdgeB(edge)], 1.0f);
		if (!is_crease(edge, around))
		{
			for (const FaceCorner& fc : around)
			{
				blend.Add(vertices[face_point[fc.face]], 1.0f);
			}
		}
		edge_point[edge] = add(blend.Finish());
	}
	for (std::uint32_t v = 0; v < old_count; ++v)
	{
		const EditVertex& old = mesh.vertices[v];
		std::vector<std::uint32_t> creases;
		for (const EdgeKey edge : topology.vertex_edges[v])
		{
			const auto it = topology.edges.find(edge);
			if (it != topology.edges.end() && is_crease(edge, it->second))
			{
				creases.push_back(EdgeA(edge) == v ? EdgeB(edge) : EdgeA(edge));
			}
		}
		const auto n = static_cast<float>(topology.vertex_faces[v].size());
		VertexBlend blend;
		if (n == 0.0f || creases.size() > 2)
		{
			blend.Add(old, 1.0f);
		}
		else if (creases.size() == 2)
		{
			blend.Add(old, 6.0f);
			blend.Add(mesh.vertices[creases[0]], 1.0f);
			blend.Add(mesh.vertices[creases[1]], 1.0f);
		}
		else
		{
			// (F + 2R + (n − 3)P) / n。F は面の点の平均、R は辺の真ん中の平均。
			for (const FaceCorner& fc : topology.vertex_faces[v])
			{
				blend.Add(vertices[face_point[fc.face]], 1.0f / n);
			}
			const auto edges = static_cast<float>(topology.vertex_edges[v].size());
			for (const EdgeKey edge : topology.vertex_edges[v])
			{
				blend.Add(mesh.vertices[EdgeA(edge)], 1.0f / edges);
				blend.Add(mesh.vertices[EdgeB(edge)], 1.0f / edges);
			}
			blend.Add(old, n - 3.0f);
		}
		vertices[v] = blend.Finish();
	}

	std::vector<EditFace> faces;
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		const EditFace& old = mesh.faces[f];
		const std::size_t n = old.corners.size();
		EditCorner center = AverageCorner(old);
		center.vertex = face_point[f];
		for (std::size_t i = 0; i < n; ++i)
		{
			const EditCorner& corner = old.corners[i];
			const EditCorner& next = old.corners[(i + 1) % n];
			const EditCorner& previous = old.corners[(i + n - 1) % n];
			EditCorner after = Mix(corner, next, 0.5f);
			EditCorner before = Mix(corner, previous, 0.5f);
			after.vertex = edge_point.at(MakeEdge(corner.vertex, next.vertex));
			before.vertex = edge_point.at(MakeEdge(corner.vertex, previous.vertex));
			EditFace face;
			face.material = old.material;
			face.hidden = old.hidden;
			face.corners = {corner, after, center, before};
			faces.push_back(std::move(face));
		}
	}
	std::unordered_map<EdgeKey, EdgeFlags> marks;
	for (const auto& [edge, flags] : mesh.marks)
	{
		const auto it = edge_point.find(edge);
		if (it != edge_point.end() && !flags.empty())
		{
			marks[MakeEdge(EdgeA(edge), it->second)] = flags;
			marks[MakeEdge(EdgeB(edge), it->second)] = flags;
		}
	}
	mesh.vertices = std::move(vertices);
	mesh.faces = std::move(faces);
	mesh.marks = std::move(marks);
	mesh.wires.clear();
}

// 平面までの距離の 2 乗の和。桁が落ちやすいので double で持つ。
class Quadric
{
public:
	void AddPlane(const Vec3& n, float d, double weight)
	{
		const std::array<double, 4> plane = {n.x, n.y, n.z, d};
		for (int i = 0; i < 4; ++i)
		{
			for (int j = 0; j < 4; ++j)
			{
				q_[i][j] += plane[i] * plane[j] * weight;
			}
		}
	}
	void Add(const Quadric& other)
	{
		for (int i = 0; i < 4; ++i)
		{
			for (int j = 0; j < 4; ++j)
			{
				q_[i][j] += other.q_[i][j];
			}
		}
	}
	double At(const Vec3& p) const
	{
		const std::array<double, 4> v = {p.x, p.y, p.z, 1.0};
		double sum = 0.0;
		for (int i = 0; i < 4; ++i)
		{
			for (int j = 0; j < 4; ++j)
			{
				sum += v[i] * q_[i][j] * v[j];
			}
		}
		return sum;
	}

private:
	std::array<std::array<double, 4>, 4> q_{};
};

// 三角形だけのメッシュの辺を、形の変わり方が小さい順に 1 点へつぶしていく。
class Decimator
{
public:
	explicit Decimator(EditMesh& mesh)
	    : mesh_(mesh),
	      quadrics_(mesh.vertices.size()),
	      vertex_faces_(mesh.vertices.size()),
	      versions_(mesh.vertices.size(), 0),
	      alive_(mesh.faces.size(), true)
	{
		for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
		{
			const EditFace& face = mesh.faces[f];
			const Vec3 a = Position(face, 0);
			const Vec3 cross = Cross(Position(face, 1) - a, Position(face, 2) - a);
			const Vec3 normal = Normalize(cross, {});
			for (const EditCorner& corner : face.corners)
			{
				vertex_faces_[corner.vertex].push_back(f);
				quadrics_[corner.vertex].AddPlane(normal, -Dot(normal, a), Length(cross) * 0.5f);
			}
		}
		const Topology topology(mesh);
		for (const auto& [edge, around] : topology.edges)
		{
			if (IsBorder(edge, around))
			{
				HoldBorder(edge, around);
			}
		}
		for (const auto& [edge, around] : topology.edges)
		{
			Push(EdgeA(edge), EdgeB(edge));
		}
	}

	void Run(std::size_t target)
	{
		std::size_t count = mesh_.faces.size();
		while (count > target && !queue_.empty())
		{
			const Candidate candidate = *queue_.begin();
			queue_.erase(queue_.begin());
			if (versions_[candidate.a] == candidate.version_a &&
			    versions_[candidate.b] == candidate.version_b)
			{
				count -= Collapse(candidate);
			}
		}
		std::vector<EditFace> faces;
		for (std::size_t f = 0; f < mesh_.faces.size(); ++f)
		{
			if (alive_[f])
			{
				faces.push_back(std::move(mesh_.faces[f]));
			}
		}
		mesh_.faces = std::move(faces);
	}

private:
	struct Candidate
	{
		double cost = 0.0;
		std::uint32_t a = 0;
		std::uint32_t b = 0;
		int version_a = 0;
		int version_b = 0;
		// a から b への、集める場所。
		float t = 0.0f;

		// 同じ入力なら、いつも同じ結果になるようにする。
		auto operator<=>(const Candidate&) const = default;
	};

	const Vec3& Position(const EditFace& face, int corner) const
	{
		return mesh_.vertices[face.corners[corner].vertex].position;
	}
	static const EditCorner& CornerAt(const EditFace& face, std::uint32_t vertex)
	{
		return *std::ranges::find(face.corners, vertex, &EditCorner::vertex);
	}
	static bool NearUv(const EditCorner& a, const EditCorner& b)
	{
		return std::abs(a.uv[0].x - b.uv[0].x) < 1e-5f && std::abs(a.uv[0].y - b.uv[0].y) < 1e-5f;
	}
	bool SameUv(std::uint32_t f, std::uint32_t g, std::uint32_t vertex) const
	{
		return NearUv(CornerAt(mesh_.faces[f], vertex), CornerAt(mesh_.faces[g], vertex));
	}

	// 端・マテリアルの境目・シャープ・UV の切れ目。
	bool IsBorder(EdgeKey edge, const std::vector<FaceCorner>& around) const
	{
		return around.size() != 2 || mesh_.flags(edge).sharp ||
		       mesh_.faces[around[0].face].material != mesh_.faces[around[1].face].material ||
		       !SameUv(around[0].face, around[1].face, EdgeA(edge)) ||
		       !SameUv(around[0].face, around[1].face, EdgeB(edge));
	}

	// 境目の線がずれないように、辺を通って面に垂直な平面も足す。
	void HoldBorder(EdgeKey edge, const std::vector<FaceCorner>& around)
	{
		constexpr float kStrength = 20.0f;
		const Vec3 a = mesh_.vertices[EdgeA(edge)].position;
		const Vec3 along = mesh_.vertices[EdgeB(edge)].position - a;
		for (const FaceCorner& fc : around)
		{
			const Vec3 side =
			    Normalize(Cross(FaceNormal(mesh_, mesh_.faces[fc.face]), along), {});
			for (const std::uint32_t v : {EdgeA(edge), EdgeB(edge)})
			{
				quadrics_[v].AddPlane(side, -Dot(side, a), kStrength * Dot(along, along));
			}
		}
	}

	std::vector<std::uint32_t> FacesWithBoth(std::uint32_t a, std::uint32_t b) const
	{
		std::vector<std::uint32_t> out;
		std::ranges::copy_if(vertex_faces_[a], std::back_inserter(out),
		                     [&](std::uint32_t f) { return Contains(vertex_faces_[b], f); });
		return out;
	}

	// v に、辺をはさむ面のどれとも UV がつながっていない面があるか。あれば v は動かせない。
	bool HasOtherIslands(std::uint32_t v, const std::vector<std::uint32_t>& shared) const
	{
		return std::ranges::any_of(vertex_faces_[v],
		                           [&](std::uint32_t f)
		                           {
			                           return std::ranges::none_of(
			                               shared, [&](std::uint32_t s) { return SameUv(f, s, v); });
		                           });
	}

	void Push(std::uint32_t a, std::uint32_t b)
	{
		const std::vector<std::uint32_t> shared = FacesWithBoth(a, b);
		const bool hold_a = HasOtherIslands(a, shared);
		const bool hold_b = HasOtherIslands(b, shared);
		if (shared.empty() || (hold_a && hold_b))
		{
			return;
		}
		Quadric sum = quadrics_[a];
		sum.Add(quadrics_[b]);
		const Vec3& p = mesh_.vertices[a].position;
		const Vec3& q = mesh_.vertices[b].position;
		Candidate best{.cost = std::numeric_limits<double>::infinity(),
		               .a = a,
		               .b = b,
		               .version_a = versions_[a],
		               .version_b = versions_[b]};
		const auto try_at = [&](float t)
		{
			const double cost = sum.At(Lerp(p, q, t));
			if (cost < best.cost)
			{
				best.cost = cost;
				best.t = t;
			}
		};
		if (!hold_b)
		{
			try_at(0.0f);
		}
		if (!hold_a)
		{
			try_at(1.0f);
		}
		if (!hold_a && !hold_b)
		{
			// 辺の上での誤差は 2 次式なので、一番小さくなる所が 3 点から分かる。
			const double at0 = sum.At(p);
			const double at1 = sum.At(q);
			const double middle = sum.At(Lerp(p, q, 0.5f));
			const double curve = 2.0 * (at0 + at1 - 2.0 * middle);
			if (curve > 0.0)
			{
				const double slope = 4.0 * middle - 3.0 * at0 - at1;
				try_at(static_cast<float>(std::clamp(-slope / (2.0 * curve), 0.0, 1.0)));
			}
			try_at(0.5f);
		}
		// 同じくらいの誤差なら、短い辺から。
		best.cost = std::max(best.cost, 0.0) + 1e-9 * Dot(p - q, p - q);
		queue_.insert(best);
	}

	// v を target に動かすと、other を使わない面が裏返ったりつぶれたりするか。
	bool WouldFlip(std::uint32_t v, std::uint32_t other, const Vec3& target) const
	{
		for (const std::uint32_t f : vertex_faces_[v])
		{
			const EditFace& face = mesh_.faces[f];
			std::array<Vec3, 3> p;
			bool shared = false;
			for (int i = 0; i < 3; ++i)
			{
				p[i] = face.corners[i].vertex == v ? target : Position(face, i);
				shared = shared || face.corners[i].vertex == other;
			}
			const Vec3 a = Position(face, 0);
			const Vec3 before = Cross(Position(face, 1) - a, Position(face, 2) - a);
			const Vec3 after = Cross(p[1] - p[0], p[2] - p[0]);
			if (!shared && Dot(before, after) <= 0.2f * Length(before) * Length(after))
			{
				return true;
			}
		}
		return false;
	}

	// 隣の頂点と、その辺を使う面の数。
	std::map<std::uint32_t, int> Neighbors(std::uint32_t v) const
	{
		std::map<std::uint32_t, int> out;
		for (const std::uint32_t f : vertex_faces_[v])
		{
			for (const EditCorner& corner : mesh_.faces[f].corners)
			{
				if (corner.vertex != v)
				{
					++out[corner.vertex];
				}
			}
		}
		return out;
	}

	// b を a に集める。減った面の数を返す。
	std::size_t Collapse(const Candidate& candidate)
	{
		const std::uint32_t a = candidate.a;
		const std::uint32_t b = candidate.b;
		const std::vector<std::uint32_t> shared = FacesWithBoth(a, b);
		const std::map<std::uint32_t, int> near_a = Neighbors(a);
		const std::map<std::uint32_t, int> near_b = Neighbors(b);
		const auto common = std::ranges::count_if(near_a, [&near_b](const auto& entry)
		                                          { return near_b.contains(entry.first); });
		const auto is_open = [](const std::map<std::uint32_t, int>& neighbors)
		{
			return std::ranges::any_of(neighbors,
			                           [](const auto& entry) { return entry.second == 1; });
		};
		const EditVertex merged = Mix(mesh_.vertices[a], mesh_.vertices[b], candidate.t);
		// 面が折り重なったり、離れた端どうしがくっついたりするなら、あきらめる。
		if (common != static_cast<std::ptrdiff_t>(shared.size()) ||
		    (shared.size() == 2 && is_open(near_a) && is_open(near_b)) ||
		    WouldFlip(a, b, merged.position) || WouldFlip(b, a, merged.position))
		{
			return 0;
		}
		// 辺をはさむ面での a と b の角の値を混ぜて、UV がつながっているほかの面の角にも使う。
		for (const std::uint32_t s : shared)
		{
			alive_[s] = false;
		}
		for (const std::uint32_t v : {a, b})
		{
			std::erase_if(vertex_faces_[v], [this](std::uint32_t f) { return !alive_[f]; });
			for (const std::uint32_t f : vertex_faces_[v])
			{
				EditCorner& corner =
				    *std::ranges::find(mesh_.faces[f].corners, v, &EditCorner::vertex);
				for (const std::uint32_t s : shared)
				{
					if (SameUv(f, s, v))
					{
						corner = Mix(CornerAt(mesh_.faces[s], a), CornerAt(mesh_.faces[s], b),
						             candidate.t);
						break;
					}
				}
				corner.vertex = a;
			}
		}
		for (const std::uint32_t s : shared)
		{
			for (const EditCorner& corner : mesh_.faces[s].corners)
			{
				std::erase(vertex_faces_[corner.vertex], s);
			}
		}
		for (const auto& [other, count] : near_b)
		{
			const EdgeFlags flags = mesh_.flags(MakeEdge(b, other));
			if (!flags.empty() && other != a)
			{
				EdgeFlags& to = mesh_.marks[MakeEdge(a, other)];
				to.sharp = to.sharp || flags.sharp;
				to.seam = to.seam || flags.seam;
			}
		}
		mesh_.vertices[a] = merged;
		mesh_.vertices[a].original = merged.position;
		quadrics_[a].Add(quadrics_[b]);
		std::ranges::copy(vertex_faces_[b], std::back_inserter(vertex_faces_[a]));
		vertex_faces_[b].clear();
		++versions_[a];
		++versions_[b];
		for (const auto& [other, count] : Neighbors(a))
		{
			Push(a, other);
		}
		return shared.size();
	}

	EditMesh& mesh_;
	std::vector<Quadric> quadrics_;
	std::vector<std::vector<std::uint32_t>> vertex_faces_;
	std::vector<int> versions_;
	std::vector<bool> alive_;
	std::set<Candidate> queue_;
};

// 頂点ごとの面の向き。角の大きさで重みを付ける。
std::vector<Vec3> VertexNormals(const EditMesh& mesh)
{
	std::vector<Vec3> normals(mesh.vertices.size());
	for (const EditFace& face : mesh.faces)
	{
		const Vec3 normal = FaceNormal(mesh, face);
		const std::size_t n = face.corners.size();
		for (std::size_t i = 0; i < n; ++i)
		{
			const std::uint32_t v = face.corners[i].vertex;
			const Vec3 p = mesh.vertices[v].position;
			const Vec3 a = Normalize(mesh.vertices[VertexAt(face, i + 1)].position - p, {});
			const Vec3 b = Normalize(mesh.vertices[VertexAt(face, i + n - 1)].position - p, {});
			normals[v] = normals[v] + normal * std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f));
		}
	}
	for (Vec3& normal : normals)
	{
		normal = Normalize(normal, {});
	}
	return normals;
}

}  // namespace

bool SubdivideSurface(EditMesh& mesh, int levels, bool keep_sharp)
{
	if (mesh.faces.empty() || levels < 1)
	{
		return false;
	}
	for (int i = 0; i < levels; ++i)
	{
		SubdivideOnce(mesh, keep_sharp);
	}
	SelectAll(mesh, true);
	return true;
}

bool Decimate(EditMesh& mesh, float ratio)
{
	if (mesh.faces.empty() || ratio >= 1.0f)
	{
		return false;
	}
	SelectAll(mesh, true);
	TriangulateSelected(mesh);
	const float count = static_cast<float>(mesh.faces.size());
	Decimator(mesh).Run(static_cast<std::size_t>(std::ceil(count * std::max(ratio, 0.0f))));
	for (EditFace& face : mesh.faces)
	{
		face.has_original_normals = false;
	}
	mesh.Compact(false);
	SelectAll(mesh, true);
	return true;
}

bool Solidify(EditMesh& mesh, float thickness, float offset)
{
	if (mesh.faces.empty() || thickness == 0.0f)
	{
		return false;
	}
	const std::vector<Vec3> normals = VertexNormals(mesh);
	const Topology topology(mesh);
	const std::size_t face_count = mesh.faces.size();
	const auto count = static_cast<std::uint32_t>(mesh.vertices.size());
	const float outward = thickness * (offset + 1.0f) * 0.5f;
	for (std::uint32_t v = 0; v < count; ++v)
	{
		// 角では、面からの厚みが同じになるように長く動かす。とがった所で伸びすぎないようにする。
		constexpr float kMinCosine = 0.35f;
		float stretch = 1.0f;
		for (const FaceCorner& fc : topology.vertex_faces[v])
		{
			const float cosine = Dot(FaceNormal(mesh, mesh.faces[fc.face]), normals[v]);
			stretch = std::max(stretch, 1.0f / std::max(cosine, kMinCosine));
		}
		const Vec3 move = normals[v] * stretch;
		const std::uint32_t inner = CopyVertex(mesh, v);
		mesh.vertices[inner].position =
		    mesh.vertices[inner].position + move * (outward - thickness);
		mesh.vertices[v].position = mesh.vertices[v].position + move * outward;
	}
	for (std::size_t f = 0; f < face_count; ++f)
	{
		mesh.faces[f].has_original_normals = false;
		EditFace inner = mesh.faces[f];
		std::ranges::reverse(inner.corners);
		for (EditCorner& corner : inner.corners)
		{
			corner.vertex += count;
		}
		mesh.faces.push_back(std::move(inner));
	}
	for (const auto& [edge, around] : topology.edges)
	{
		const EdgeKey inner_edge = MakeEdge(EdgeA(edge) + count, EdgeB(edge) + count);
		if (const EdgeFlags flags = mesh.flags(edge); !flags.empty())
		{
			mesh.marks[inner_edge] = flags;
		}
		if (around.size() != 1)
		{
			continue;
		}
		// 端には、表と裏をつなぐふちを付ける。
		const EditFace& source = mesh.faces[around[0].face];
		const EditCorner a = source.corners[around[0].corner];
		const EditCorner b = source.corners[(around[0].corner + 1) % source.corners.size()];
		EditFace rim;
		rim.material = source.material;
		rim.corners = {b, a, a, b};
		rim.corners[2].vertex += count;
		rim.corners[3].vertex += count;
		mesh.faces.push_back(std::move(rim));
		mesh.marks[edge].sharp = true;
		mesh.marks[inner_edge].sharp = true;
	}
	SelectAll(mesh, true);
	return true;
}

bool ArrayLine(EditMesh& mesh, int axis, float step, int count)
{
	if (mesh.faces.empty() || count < 2)
	{
		return false;
	}
	const EditMesh source = mesh;
	for (int i = 1; i < count; ++i)
	{
		const Vec3 move = AxisVector(axis) * (step * static_cast<float>(i));
		Append(mesh, source, ComposeTransform(move, {}, {1, 1, 1}));
	}
	SelectAll(mesh, true);
	return true;
}

bool ArrayRing(EditMesh& mesh, int axis, int count)
{
	if (mesh.faces.empty() || count < 2)
	{
		return false;
	}
	const EditMesh source = mesh;
	const float turn = 2.0f * std::numbers::pi_v<float> / static_cast<float>(count);
	for (int i = 1; i < count; ++i)
	{
		const Quat rotation = FromAxisAngle(AxisVector(axis), turn * static_cast<float>(i));
		Append(mesh, source, ComposeTransform({}, rotation, {1, 1, 1}));
	}
	SelectAll(mesh, true);
	return true;
}

bool MakeWireframe(EditMesh& mesh, float thickness)
{
	if (mesh.faces.empty() || thickness <= 0.0f)
	{
		return false;
	}
	SelectAll(mesh, true);
	InsetSelected(mesh, thickness * 0.5f, 0.0f, true);
	// 差し込みで真ん中にできた面を抜く。
	std::erase_if(mesh.faces, [](const EditFace& face) { return face.selected; });
	mesh.Compact(false);
	return Solidify(mesh, thickness, 0.0f);
}

bool DeformSelected(EditMesh& mesh, DeformKind kind, int axis, float amount)
{
	float low = std::numeric_limits<float>::infinity();
	float high = -low;
	for (const EditVertex& vertex : mesh.vertices)
	{
		if (vertex.selected)
		{
			low = std::min(low, Component(vertex.position, axis));
			high = std::max(high, Component(vertex.position, axis));
		}
	}
	const float length = high - low;
	if (!(length > 0.0f) || amount == 0.0f)
	{
		return false;
	}
	// 曲げるときは side の向きへ倒れる。
	const int side = (axis + 1) % 3;
	const int other = (axis + 2) % 3;
	for (EditVertex& vertex : mesh.vertices)
	{
		if (!vertex.selected)
		{
			continue;
		}
		Vec3& p = vertex.position;
		const float t = (Component(p, axis) - low) / length;
		if (kind == DeformKind::kTwist)
		{
			p = Rotate(p, FromAxisAngle(AxisVector(axis), amount * (t - 0.5f)));
		}
		else if (kind == DeformKind::kTaper)
		{
			const float scale = std::max(1.0f + amount * t, 0.0f);
			Component(p, side) *= scale;
			Component(p, other) *= scale;
		}
		else
		{
			const float radius = length / amount;
			const float distance = radius - Component(p, side);
			Component(p, side) = radius - distance * std::cos(amount * t);
			Component(p, axis) = low + distance * std::sin(amount * t);
		}
	}
	return true;
}

bool RandomizeSelected(EditMesh& mesh, float amount, int seed)
{
	if (amount == 0.0f || !HasSelection(mesh))
	{
		return false;
	}
	const std::vector<Vec3> normals = VertexNormals(mesh);
	std::mt19937 engine(static_cast<std::uint32_t>(seed));
	for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
	{
		// 選び方が変わっても、同じ頂点は同じだけ動く。
		const float value = static_cast<float>(engine() / 4294967295.0 * 2.0 - 1.0);
		if (mesh.vertices[v].selected)
		{
			mesh.vertices[v].position =
			    mesh.vertices[v].position + normals[v] * (amount * value);
		}
	}
	return true;
}

bool MakeConvexHull(EditMesh& mesh)
{
	struct HullFace
	{
		std::array<std::uint32_t, 3> v;
		Vec3 normal;
		float d = 0.0f;
	};
	const auto point = [&mesh](std::uint32_t v) -> const Vec3& { return mesh.vertices[v].position; };
	const auto count = static_cast<std::uint32_t>(mesh.vertices.size());
	if (count < 4)
	{
		return false;
	}
	const auto farthest = [&](auto distance)
	{
		std::uint32_t best = 0;
		for (std::uint32_t v = 1; v < count; ++v)
		{
			best = distance(point(v)) > distance(point(best)) ? v : best;
		}
		return best;
	};
	// 始めの四面体。なるべく離れた 4 点を選ぶ。
	const std::uint32_t s0 = farthest([](const Vec3& p) { return p.x; });
	const std::uint32_t s1 = farthest([&](const Vec3& p) { return Length(p - point(s0)); });
	const Vec3 line = Normalize(point(s1) - point(s0));
	const std::uint32_t s2 =
	    farthest([&](const Vec3& p) { return Length(Cross(p - point(s0), line)); });
	const Vec3 plane = Normalize(Cross(line, point(s2) - point(s0)));
	const std::uint32_t s3 =
	    farthest([&](const Vec3& p) { return std::abs(Dot(p - point(s0), plane)); });
	const float epsilon = Length(point(s1) - point(s0)) * 1e-5f;
	if (std::abs(Dot(point(s3) - point(s0), plane)) <= epsilon)
	{
		return false;
	}
	const Vec3 inside = (point(s0) + point(s1) + point(s2) + point(s3)) * 0.25f;
	std::vector<HullFace> faces;
	const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c)
	{
		HullFace face{{a, b, c}, Normalize(Cross(point(b) - point(a), point(c) - point(a)), {})};
		if (Dot(face.normal, inside - point(a)) > 0.0f)
		{
			std::swap(face.v[1], face.v[2]);
			face.normal = face.normal * -1.0f;
		}
		face.d = Dot(face.normal, point(a));
		faces.push_back(face);
	};
	add(s0, s1, s2);
	add(s0, s1, s3);
	add(s0, s2, s3);
	add(s1, s2, s3);
	// 遠い点から足すと、同じ面の上の点をあとから足さずに済む。
	std::vector<std::pair<float, std::uint32_t>> order;
	for (std::uint32_t v = 0; v < count; ++v)
	{
		order.push_back({-Length(point(v) - inside), v});
	}
	std::ranges::sort(order);
	for (const auto& [distance, v] : order)
	{
		// v から見える面を消して、そのふちと v をつなぐ。
		std::set<std::pair<std::uint32_t, std::uint32_t>> rim;
		std::erase_if(faces,
		              [&, v = v](const HullFace& face)
		              {
			              if (Dot(face.normal, point(v)) - face.d <= epsilon)
			              {
				              return false;
			              }
			              for (int i = 0; i < 3; ++i)
			              {
				              const std::pair edge(face.v[i], face.v[(i + 1) % 3]);
				              if (rim.erase({edge.second, edge.first}) == 0)
				              {
					              rim.insert(edge);
				              }
			              }
			              return true;
		              });
		for (const auto& [a, b] : rim)
		{
			add(a, b, v);
		}
	}

	mesh.faces.clear();
	mesh.wires.clear();
	mesh.marks.clear();
	for (const HullFace& face : faces)
	{
		EditFace out;
		// こちらの面の向きは、並びの外積の逆。
		for (const int i : {0, 2, 1})
		{
			out.corners.push_back({.vertex = face.v[i]});
		}
		mesh.faces.push_back(std::move(out));
	}
	mesh.Compact(false);
	SelectAll(mesh, true);
	TrianglesToQuads(mesh, 1.0f);
	SharpenByAngle(mesh, 30.0f);
	SelectAll(mesh, true);
	return true;
}

}  // namespace dxe
