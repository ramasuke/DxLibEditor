#include "dxe/mesh_ops.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>

#include "mesh_tools.h"

namespace dxe
{

// ---- 下ごしらえ (mesh_tools.h) ----

DisjointSets::DisjointSets(std::size_t count) : parent_(count)
{
	std::iota(parent_.begin(), parent_.end(), 0u);
}

std::uint32_t DisjointSets::Find(std::uint32_t i)
{
	while (parent_[i] != i)
	{
		parent_[i] = parent_[parent_[i]];
		i = parent_[i];
	}
	return i;
}

void DisjointSets::Join(std::uint32_t a, std::uint32_t b)
{
	a = Find(a);
	b = Find(b);
	parent_[std::max(a, b)] = std::min(a, b);
}

std::uint32_t AddVertex(EditMesh& mesh, EditVertex vertex)
{
	vertex.original = vertex.position;
	mesh.vertices.push_back(std::move(vertex));
	return static_cast<std::uint32_t>(mesh.vertices.size() - 1);
}

std::uint32_t CopyVertex(EditMesh& mesh, std::uint32_t source)
{
	return AddVertex(mesh, EditVertex(mesh.vertices[source]));
}

std::uint32_t VertexAt(const EditFace& face, std::size_t corner)
{
	return face.corners[corner % face.corners.size()].vertex;
}

void ClearSelection(EditMesh& mesh)
{
	for (EditVertex& vertex : mesh.vertices)
	{
		vertex.selected = false;
	}
	for (EditFace& face : mesh.faces)
	{
		face.selected = false;
	}
	mesh.selected_edges.clear();
}

void InsertOnEdges(EditMesh& mesh, const EdgeInserts& inserts)
{
	for (EditFace& face : mesh.faces)
	{
		std::vector<EditCorner> corners;
		bool changed = false;
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const EditCorner& from = face.corners[i];
			const EditCorner& to = face.corners[(i + 1) % face.corners.size()];
			corners.push_back(from);
			const EdgeKey edge = MakeEdge(from.vertex, to.vertex);
			const auto it = inserts.find(edge);
			if (it == inserts.end())
			{
				continue;
			}
			changed = true;
			const bool forward = from.vertex == EdgeA(edge);
			const std::size_t count = it->second.size();
			for (std::size_t k = 0; k < count; ++k)
			{
				const EdgeInsert& insert = it->second[forward ? k : count - 1 - k];
				EditCorner corner = Mix(from, to, forward ? insert.t : 1.0f - insert.t);
				corner.vertex = insert.vertex;
				corners.push_back(corner);
			}
		}
		if (changed)
		{
			face.corners = std::move(corners);
		}
	}
	for (const auto& [edge, list] : inserts)
	{
		const EdgeFlags flags = mesh.flags(edge);
		const bool wire = mesh.wires.erase(edge) > 0;
		const bool selected = mesh.selected_edges.erase(edge) > 0;
		mesh.marks.erase(edge);
		std::uint32_t previous = EdgeA(edge);
		const auto add = [&](std::uint32_t next)
		{
			const EdgeKey part = MakeEdge(previous, next);
			if (wire)
			{
				mesh.wires.insert(part);
			}
			if (selected)
			{
				mesh.selected_edges.insert(part);
			}
			if (!flags.empty())
			{
				mesh.marks[part] = flags;
			}
			previous = next;
		};
		for (const EdgeInsert& insert : list)
		{
			add(insert.vertex);
		}
		add(EdgeB(edge));
	}
}

bool ConnectInFaces(EditMesh& mesh,
                    std::vector<std::uint32_t>& pieces,
                    std::uint32_t a,
                    std::uint32_t b)
{
	for (const std::uint32_t f : pieces)
	{
		EditFace& face = mesh.faces[f];
		const std::size_t n = face.corners.size();
		const auto ia = static_cast<std::size_t>(
		    std::ranges::find(face.corners, a, &EditCorner::vertex) - face.corners.begin());
		const auto ib = static_cast<std::size_t>(
		    std::ranges::find(face.corners, b, &EditCorner::vertex) - face.corners.begin());
		if (ia == n || ib == n || (ia + 1) % n == ib || (ib + 1) % n == ia || ia == ib)
		{
			continue;
		}
		EditFace other = face;
		std::vector<EditCorner> first;
		std::vector<EditCorner> second;
		for (std::size_t i = ia; i != ib; i = (i + 1) % n)
		{
			first.push_back(face.corners[i]);
		}
		first.push_back(face.corners[ib]);
		for (std::size_t i = ib; i != ia; i = (i + 1) % n)
		{
			second.push_back(face.corners[i]);
		}
		second.push_back(face.corners[ia]);
		face.corners = std::move(first);
		other.corners = std::move(second);
		pieces.push_back(static_cast<std::uint32_t>(mesh.faces.size()));
		mesh.faces.push_back(std::move(other));
		return true;
	}
	return false;
}

std::vector<std::vector<EditCorner>> TraceLoops(const std::vector<DirectedEdge>& edges)
{
	std::multimap<std::uint32_t, std::size_t> from;
	for (std::size_t i = 0; i < edges.size(); ++i)
	{
		from.emplace(edges[i].from.vertex, i);
	}
	std::vector<std::vector<EditCorner>> loops;
	while (!from.empty())
	{
		const std::uint32_t start = from.begin()->first;
		std::uint32_t current = start;
		std::vector<EditCorner> loop;
		bool closed = false;
		while (true)
		{
			const auto it = from.find(current);
			if (it == from.end())
			{
				break;
			}
			const DirectedEdge& edge = edges[it->second];
			from.erase(it);
			loop.push_back(edge.from);
			current = edge.to;
			if (current == start)
			{
				closed = true;
				break;
			}
		}
		if (closed)
		{
			loops.push_back(std::move(loop));
		}
	}
	return loops;
}

std::vector<DirectedEdge> RegionOutline(const EditMesh& mesh,
                                        const std::vector<std::uint32_t>& faces)
{
	std::map<std::pair<std::uint32_t, std::uint32_t>, DirectedEdge> open;
	for (const std::uint32_t f : faces)
	{
		const EditFace& face = mesh.faces[f];
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const EditCorner& corner = face.corners[i];
			const std::uint32_t next = VertexAt(face, i + 1);
			if (open.erase({next, corner.vertex}) == 0)
			{
				open[{corner.vertex, next}] = {corner, next, f};
			}
		}
	}
	std::vector<DirectedEdge> out;
	for (const auto& [key, edge] : open)
	{
		out.push_back(edge);
	}
	return out;
}

std::vector<std::uint32_t> SelectedFaces(const EditMesh& mesh)
{
	std::vector<std::uint32_t> out;
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		if (mesh.faces[f].selected)
		{
			out.push_back(f);
		}
	}
	return out;
}

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

float Axis(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
void SetAxis(Vec3& v, int axis, float value) { (axis == 0 ? v.x : axis == 1 ? v.y : v.z) = value; }

void Touch(EditFace& face) { face.has_original_normals = false; }

// 面をいくつかのグループに分けて、グループごとに 1 枚の面にまとめる。
bool MergeFaceGroups(EditMesh& mesh, DisjointSets& groups)
{
	std::map<std::uint32_t, std::vector<std::uint32_t>> members;
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		members[groups.Find(f)].push_back(f);
	}
	bool changed = false;
	for (const auto& [root, faces] : members)
	{
		if (faces.size() < 2)
		{
			continue;
		}
		auto loops = TraceLoops(RegionOutline(mesh, faces));
		if (loops.size() != 1 || loops[0].size() < 3)
		{
			// 穴があくので、まとめられない。
			continue;
		}
		for (const std::uint32_t f : faces)
		{
			mesh.faces[f].corners.clear();
		}
		mesh.faces[root].corners = std::move(loops[0]);
		mesh.faces[root].selected = true;
		changed = true;
	}
	return changed;
}

void RemoveCorners(EditMesh& mesh, const std::vector<bool>& removed)
{
	for (EditFace& face : mesh.faces)
	{
		const auto erased = std::erase_if(
		    face.corners, [&removed](const EditCorner& c) { return removed[c.vertex]; });
		if (erased > 0)
		{
			Touch(face);
		}
	}
}

// 選んでいる辺がつくる、ひと続きの頂点の並び。枝分かれがあれば空。
struct Chain
{
	std::vector<std::uint32_t> vertices;
	bool closed = false;
};

std::vector<Chain> FindChains(const std::unordered_set<EdgeKey>& edges)
{
	std::map<std::uint32_t, std::vector<std::uint32_t>> next;
	for (const EdgeKey edge : edges)
	{
		next[EdgeA(edge)].push_back(EdgeB(edge));
		next[EdgeB(edge)].push_back(EdgeA(edge));
	}
	for (auto& [vertex, list] : next)
	{
		std::ranges::sort(list);
		if (list.size() > 2)
		{
			return {};
		}
	}
	std::vector<Chain> chains;
	std::set<std::uint32_t> visited;
	const auto walk = [&](std::uint32_t start)
	{
		Chain chain;
		std::uint32_t previous = start;
		std::uint32_t current = start;
		while (visited.insert(current).second)
		{
			chain.vertices.push_back(current);
			const std::vector<std::uint32_t>& list = next[current];
			const auto it = std::ranges::find_if(
			    list, [&](std::uint32_t v) { return v != previous && !visited.contains(v); });
			if (it == list.end())
			{
				chain.closed = chain.vertices.size() > 2 && Contains(list, start);
				break;
			}
			previous = current;
			current = *it;
		}
		chains.push_back(std::move(chain));
	};
	for (const auto& [vertex, list] : next)
	{
		if (list.size() == 1 && !visited.contains(vertex))
		{
			walk(vertex);
		}
	}
	for (const auto& [vertex, list] : next)
	{
		if (!visited.contains(vertex))
		{
			walk(vertex);
		}
	}
	return chains;
}

// 頂点から面を張るときの、角の値。まわりの面にあれば写す。
EditCorner CornerFor(const EditMesh& mesh, const Topology& topology, std::uint32_t vertex)
{
	EditCorner corner;
	const std::vector<FaceCorner>& around = topology.vertex_faces[vertex];
	if (!around.empty())
	{
		corner = mesh.faces[around[0].face].corners[around[0].corner];
	}
	corner.vertex = vertex;
	return corner;
}

std::uint32_t MaterialNear(const EditMesh& mesh, const Topology& topology, std::uint32_t vertex)
{
	const std::vector<FaceCorner>& around = topology.vertex_faces[vertex];
	return around.empty() ? 0 : mesh.faces[around[0].face].material;
}

// 隣の面が a から b の向きに使っているなら、新しい面は b から a の向きにする。
bool IsUsedForward(const EditMesh& mesh,
                   const Topology& topology,
                   std::uint32_t a,
                   std::uint32_t b)
{
	const auto it = topology.edges.find(MakeEdge(a, b));
	return it != topology.edges.end() &&
	       std::ranges::any_of(it->second, [&](const FaceCorner& fc)
	                           { return VertexAt(mesh.faces[fc.face], fc.corner) == a; });
}

}  // namespace

// ---- 選ぶ ----

void InvertSelection(EditMesh& mesh, SelectMode mode)
{
	if (mode == SelectMode::kVertex)
	{
		for (EditVertex& vertex : mesh.vertices)
		{
			vertex.selected = !vertex.selected && !vertex.hidden;
		}
	}
	else if (mode == SelectMode::kFace)
	{
		for (EditFace& face : mesh.faces)
		{
			face.selected = !face.selected && !face.hidden;
		}
	}
	else
	{
		std::unordered_set<EdgeKey> inverted;
		for (const auto& [edge, faces] : Topology(mesh).edges)
		{
			if (!mesh.selected_edges.contains(edge) && !mesh.vertices[EdgeA(edge)].hidden &&
			    !mesh.vertices[EdgeB(edge)].hidden)
			{
				inverted.insert(edge);
			}
		}
		mesh.selected_edges = std::move(inverted);
	}
	FlushSelection(mesh, mode);
}

void SelectLinked(EditMesh& mesh)
{
	DisjointSets sets(mesh.vertices.size());
	for (const auto& [edge, faces] : Topology(mesh).edges)
	{
		sets.Join(EdgeA(edge), EdgeB(edge));
	}
	std::set<std::uint32_t> chosen;
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		if (mesh.vertices[v].selected)
		{
			chosen.insert(sets.Find(v));
		}
	}
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		mesh.vertices[v].selected = !mesh.vertices[v].hidden && chosen.contains(sets.Find(v));
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

void SelectMore(EditMesh& mesh)
{
	std::vector<bool> grown(mesh.vertices.size(), false);
	for (const EditFace& face : mesh.faces)
	{
		const bool touched = std::ranges::any_of(
		    face.corners, [&mesh](const EditCorner& c) { return mesh.vertices[c.vertex].selected; });
		for (const EditCorner& corner : face.corners)
		{
			grown[corner.vertex] = grown[corner.vertex] || touched;
		}
	}
	for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
	{
		mesh.vertices[v].selected = (mesh.vertices[v].selected || grown[v]) && !mesh.vertices[v].hidden;
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

void SelectLess(EditMesh& mesh)
{
	std::vector<bool> edge_of_selection(mesh.vertices.size(), false);
	for (const auto& [edge, faces] : Topology(mesh).edges)
	{
		const std::uint32_t a = EdgeA(edge);
		const std::uint32_t b = EdgeB(edge);
		if (!mesh.vertices[a].selected || !mesh.vertices[b].selected)
		{
			edge_of_selection[a] = true;
			edge_of_selection[b] = true;
		}
	}
	for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
	{
		mesh.vertices[v].selected = mesh.vertices[v].selected && !edge_of_selection[v];
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

std::vector<EdgeKey> FindEdgeLoop(const Topology& topology, EdgeKey start)
{
	std::vector<EdgeKey> out = {start};
	std::unordered_set<EdgeKey> visited = {start};
	const bool on_boundary = topology.edges.at(start).size() == 1;
	for (const std::uint32_t first : {EdgeA(start), EdgeB(start)})
	{
		EdgeKey edge = start;
		std::uint32_t vertex = first;
		while (true)
		{
			const std::vector<EdgeKey>& around = topology.vertex_edges[vertex];
			std::optional<EdgeKey> next;
			for (const EdgeKey candidate : around)
			{
				if (candidate == edge)
				{
					continue;
				}
				const auto& faces = topology.edges.at(candidate);
				if (on_boundary)
				{
					if (faces.size() == 1)
					{
						next = candidate;
					}
					continue;
				}
				// 4 本の辺が集まる所では、今の辺と同じ面に無い辺が向こう側。
				const auto& current = topology.edges.at(edge);
				const bool shares_face = std::ranges::any_of(
				    faces, [&current](const FaceCorner& a)
				    { return std::ranges::find(current, a.face, &FaceCorner::face) != current.end(); });
				if (around.size() == 4 && !shares_face && faces.size() == 2)
				{
					next = candidate;
				}
			}
			if (!next || !visited.insert(*next).second)
			{
				break;
			}
			out.push_back(*next);
			edge = *next;
			vertex = EdgeA(edge) == vertex ? EdgeB(edge) : EdgeA(edge);
		}
	}
	return out;
}

namespace
{

struct RingEdge
{
	EdgeKey edge = 0;
	// 輪のどちら側かをそろえるための、始まりの頂点。
	std::uint32_t start = 0;
};

// 四角形の向かい合う辺をたどる。faces には通った四角形が入る。
std::vector<RingEdge> WalkRing(const EditMesh& mesh,
                               const Topology& topology,
                               EdgeKey start,
                               std::vector<std::uint32_t>& faces)
{
	std::vector<RingEdge> ring = {{start, EdgeA(start)}};
	std::unordered_set<EdgeKey> visited = {start};
	std::set<std::uint32_t> visited_faces;
	for (std::size_t i = 0; i < ring.size(); ++i)
	{
		const RingEdge current = ring[i];
		for (const FaceCorner& fc : topology.edges.at(current.edge))
		{
			const EditFace& face = mesh.faces[fc.face];
			if (face.corners.size() != 4 || face.hidden || !visited_faces.insert(fc.face).second)
			{
				continue;
			}
			faces.push_back(fc.face);
			const std::uint32_t c = fc.corner;
			const EdgeKey opposite = MakeEdge(VertexAt(face, c + 2), VertexAt(face, c + 3));
			if (visited.insert(opposite).second)
			{
				const bool forward = VertexAt(face, c) == current.start;
				ring.push_back({opposite, VertexAt(face, forward ? c + 3 : c + 2)});
			}
		}
	}
	return ring;
}

}  // namespace

std::vector<EdgeKey> FindEdgeRing(const EditMesh& mesh, const Topology& topology, EdgeKey start)
{
	std::vector<std::uint32_t> faces;
	std::vector<EdgeKey> out;
	for (const RingEdge& ring : WalkRing(mesh, topology, start, faces))
	{
		out.push_back(ring.edge);
	}
	return out;
}

void SelectBoundary(EditMesh& mesh)
{
	mesh.selected_edges.clear();
	for (const auto& [edge, faces] : Topology(mesh).edges)
	{
		if (faces.size() == 1)
		{
			mesh.selected_edges.insert(edge);
		}
	}
	FlushSelection(mesh, SelectMode::kEdge);
}

void SelectRegionOutline(EditMesh& mesh)
{
	const auto outline = RegionOutline(mesh, SelectedFaces(mesh));
	mesh.selected_edges.clear();
	for (const DirectedEdge& edge : outline)
	{
		mesh.selected_edges.insert(MakeEdge(edge.from.vertex, edge.to));
	}
	FlushSelection(mesh, SelectMode::kEdge);
}

void SelectNoOutline(EditMesh& mesh)
{
	for (EditVertex& vertex : mesh.vertices)
	{
		vertex.selected = !vertex.hidden && mesh.has_outline && vertex.outline <= 0.0f;
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

bool SetOutlineShown(EditMesh& mesh, bool shown)
{
	const float value = shown ? 1.0f : 0.0f;
	bool changed = false;
	for (EditVertex& vertex : mesh.vertices)
	{
		const float current = mesh.has_outline ? vertex.outline : 1.0f;
		if (vertex.selected && (current > 0.0f) != shown)
		{
			vertex.outline = value;
			changed = true;
		}
		else if (!mesh.has_outline)
		{
			vertex.outline = 1.0f;
		}
	}
	mesh.has_outline = std::ranges::any_of(mesh.vertices, [](const EditVertex& vertex)
	                                       { return vertex.outline != 1.0f; });
	return changed;
}

void SelectByMaterial(EditMesh& mesh, std::uint32_t material)
{
	for (EditFace& face : mesh.faces)
	{
		face.selected = face.material == material && !face.hidden;
	}
	FlushSelection(mesh, SelectMode::kFace);
}

// ---- 消す・まとめる ----

bool DeleteSelected(EditMesh& mesh, DeleteKind kind)
{
	const std::size_t faces = mesh.faces.size();
	const std::size_t vertices = mesh.vertices.size();
	const std::size_t wires = mesh.wires.size();
	const auto uses_selected_edge = [&mesh](const EditFace& face)
	{
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			if (mesh.selected_edges.contains(MakeEdge(VertexAt(face, i), VertexAt(face, i + 1))))
			{
				return true;
			}
		}
		return false;
	};
	const auto uses_selected_vertex = [&mesh](const EditFace& face)
	{
		return std::ranges::any_of(
		    face.corners, [&mesh](const EditCorner& c) { return mesh.vertices[c.vertex].selected; });
	};
	switch (kind)
	{
		case DeleteKind::kVertices:
			std::erase_if(mesh.faces, uses_selected_vertex);
			std::erase_if(mesh.wires,
			              [&mesh](EdgeKey e) {
				              return mesh.vertices[EdgeA(e)].selected ||
				                     mesh.vertices[EdgeB(e)].selected;
			              });
			break;
		case DeleteKind::kEdges:
			std::erase_if(mesh.faces, uses_selected_edge);
			std::erase_if(mesh.wires,
			              [&mesh](EdgeKey e) { return mesh.selected_edges.contains(e); });
			break;
		case DeleteKind::kFaces:
			std::erase_if(mesh.faces, [](const EditFace& face) { return face.selected; });
			break;
		case DeleteKind::kOnlyFaces:
			for (const EditFace& face : mesh.faces)
			{
				for (std::size_t i = 0; face.selected && i < face.corners.size(); ++i)
				{
					mesh.wires.insert(MakeEdge(VertexAt(face, i), VertexAt(face, i + 1)));
				}
			}
			std::erase_if(mesh.faces, [](const EditFace& face) { return face.selected; });
			break;
	}
	ClearSelection(mesh);
	mesh.Compact(false);
	return mesh.faces.size() != faces || mesh.vertices.size() != vertices ||
	       mesh.wires.size() != wires;
}

bool DissolveSelected(EditMesh& mesh, SelectMode mode)
{
	EditMesh work = mesh;
	const Topology topology(work);
	DisjointSets groups(work.faces.size());
	std::vector<bool> removed(work.vertices.size(), false);
	bool any = false;
	for (const auto& [edge, faces] : topology.edges)
	{
		const std::uint32_t a = EdgeA(edge);
		const std::uint32_t b = EdgeB(edge);
		bool dissolve = false;
		if (faces.size() != 2)
		{
			continue;
		}
		if (mode == SelectMode::kVertex)
		{
			dissolve = work.vertices[a].selected || work.vertices[b].selected;
		}
		else if (mode == SelectMode::kEdge)
		{
			dissolve = work.selected_edges.contains(edge);
		}
		else
		{
			dissolve = work.faces[faces[0].face].selected && work.faces[faces[1].face].selected;
		}
		if (dissolve)
		{
			groups.Join(faces[0].face, faces[1].face);
		}
	}
	if (mode == SelectMode::kVertex)
	{
		for (std::size_t v = 0; v < removed.size(); ++v)
		{
			removed[v] = work.vertices[v].selected;
			any = any || removed[v];
		}
	}
	const std::unordered_set<EdgeKey> dissolved = work.selected_edges;
	for (EditFace& face : work.faces)
	{
		face.selected = false;
	}
	any = MergeFaceGroups(work, groups) || (any && mode == SelectMode::kVertex);
	if (!any)
	{
		return false;
	}
	if (mode == SelectMode::kEdge)
	{
		// 辺を消したあと、まっすぐな途中に残った頂点も消す。
		work.Compact(true);
		const Topology after(work);
		for (const EdgeKey edge : dissolved)
		{
			for (const std::uint32_t v : {EdgeA(edge), EdgeB(edge)})
			{
				removed[v] = after.vertex_edges[v].size() == 2;
			}
		}
	}
	RemoveCorners(work, removed);
	FlushSelection(work, SelectMode::kFace);
	work.Compact(false);
	mesh = std::move(work);
	return true;
}

namespace
{

// 頂点 v を target[v] に置きかえる。置きかえ先の値は、集まった頂点の平均にする。
void RemapVertices(EditMesh& mesh, const std::vector<std::uint32_t>& target)
{
	std::vector<int> count(mesh.vertices.size(), 0);
	std::vector<EditVertex> merged(mesh.vertices.size());
	for (std::uint32_t v = 0; v < target.size(); ++v)
	{
		const std::uint32_t to = target[v];
		const bool selected = merged[to].selected || mesh.vertices[v].selected;
		merged[to] = count[to] == 0 ? mesh.vertices[v]
		                            : Mix(merged[to], mesh.vertices[v],
		                                  1.0f / static_cast<float>(count[to] + 1));
		merged[to].selected = selected;
		++count[to];
	}
	for (std::uint32_t v = 0; v < target.size(); ++v)
	{
		if (count[v] > 0)
		{
			// 動いたことが分かるように、元の位置は残す。
			const Vec3 original = mesh.vertices[v].original;
			mesh.vertices[v] = std::move(merged[v]);
			mesh.vertices[v].original = original;
		}
	}
	for (EditFace& face : mesh.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			if (target[corner.vertex] != corner.vertex)
			{
				corner.vertex = target[corner.vertex];
				Touch(face);
			}
		}
	}
	const auto moved = [&target](EdgeKey e) { return MakeEdge(target[EdgeA(e)], target[EdgeB(e)]); };
	std::unordered_set<EdgeKey> wires;
	std::unordered_map<EdgeKey, EdgeFlags> marks;
	for (const EdgeKey e : mesh.wires)
	{
		wires.insert(moved(e));
	}
	for (const auto& [e, flags] : mesh.marks)
	{
		EdgeFlags& to = marks[moved(e)];
		to.sharp = to.sharp || flags.sharp;
		to.seam = to.seam || flags.seam;
	}
	mesh.wires = std::move(wires);
	mesh.marks = std::move(marks);
	mesh.selected_edges.clear();
	mesh.Compact(false);
	// 同じ頂点だけでできた面が重なったら、1 枚にする。
	std::set<std::vector<std::uint32_t>> seen;
	std::erase_if(mesh.faces,
	              [&seen](const EditFace& face)
	              {
		              std::vector<std::uint32_t> key;
		              for (const EditCorner& corner : face.corners)
		              {
			              key.push_back(corner.vertex);
		              }
		              std::ranges::sort(key);
		              return !seen.insert(std::move(key)).second;
	              });
	FlushSelection(mesh, SelectMode::kVertex);
}

}  // namespace

bool MergeSelected(EditMesh& mesh, MergeTo kind)
{
	DisjointSets sets(mesh.vertices.size());
	std::optional<std::uint32_t> first;
	bool any = false;
	if (kind == MergeTo::kCollapse)
	{
		for (const EdgeKey edge : mesh.selected_edges)
		{
			sets.Join(EdgeA(edge), EdgeB(edge));
			any = true;
		}
	}
	for (std::uint32_t v = 0; kind == MergeTo::kCenter && v < mesh.vertices.size(); ++v)
	{
		if (!mesh.vertices[v].selected)
		{
			continue;
		}
		if (first)
		{
			sets.Join(*first, v);
			any = true;
		}
		else
		{
			first = v;
		}
	}
	if (!any)
	{
		return false;
	}
	std::vector<std::uint32_t> target(mesh.vertices.size());
	for (std::uint32_t v = 0; v < target.size(); ++v)
	{
		target[v] = sets.Find(v);
	}
	RemapVertices(mesh, target);
	return true;
}

std::vector<std::uint32_t> NearbyVertices(const EditMesh& mesh, float distance, bool selected_only)
{
	const auto cell = [distance](float value)
	{ return static_cast<std::int64_t>(std::floor(value / distance)); };
	std::map<std::array<std::int64_t, 3>, std::vector<std::uint32_t>> grid;
	std::vector<std::uint32_t> target(mesh.vertices.size());
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		target[v] = v;
		const EditVertex& vertex = mesh.vertices[v];
		if (selected_only && !vertex.selected)
		{
			continue;
		}
		const Vec3& p = vertex.position;
		const std::array<std::int64_t, 3> home = {cell(p.x), cell(p.y), cell(p.z)};
		for (int i = 0; i < 27 && target[v] == v; ++i)
		{
			const auto it =
			    grid.find({home[0] + i % 3 - 1, home[1] + i / 3 % 3 - 1, home[2] + i / 9 - 1});
			if (it == grid.end())
			{
				continue;
			}
			const auto found = std::ranges::find_if(
			    it->second, [&](std::uint32_t other)
			    { return Length(mesh.vertices[other].position - p) <= distance; });
			if (found != it->second.end())
			{
				target[v] = *found;
			}
		}
		if (target[v] == v)
		{
			grid[home].push_back(v);
		}
	}
	return target;
}

int MergeByDistance(EditMesh& mesh, float distance, bool selected_only)
{
	if (distance <= 0.0f)
	{
		return 0;
	}
	const std::vector<std::uint32_t> target = NearbyVertices(mesh, distance, selected_only);
	int merged = 0;
	for (std::uint32_t v = 0; v < target.size(); ++v)
	{
		merged += target[v] != v ? 1 : 0;
	}
	if (merged > 0)
	{
		RemapVertices(mesh, target);
	}
	return merged;
}

// ---- 増やす ----

namespace
{

// outline の辺から、新しい頂点へ壁を立てる。
void AddWalls(EditMesh& mesh,
              const std::vector<DirectedEdge>& outline,
              const std::map<std::uint32_t, std::uint32_t>& moved,
              const std::vector<EditCorner>& next_corners)
{
	for (std::size_t i = 0; i < outline.size(); ++i)
	{
		const DirectedEdge& edge = outline[i];
		EditFace wall;
		wall.material = mesh.faces[edge.face].material;
		EditCorner a = edge.from;
		EditCorner b = next_corners[i];
		a.vertex = edge.from.vertex;
		b.vertex = edge.to;
		wall.corners = {a, b, b, a};
		wall.corners[2].vertex = moved.at(edge.to);
		wall.corners[3].vertex = moved.at(edge.from.vertex);
		mesh.faces.push_back(std::move(wall));
	}
}

std::vector<EditCorner> NextCorners(const EditMesh& mesh, const std::vector<DirectedEdge>& outline)
{
	std::vector<EditCorner> out;
	for (const DirectedEdge& edge : outline)
	{
		out.push_back(*std::ranges::find(mesh.faces[edge.face].corners, edge.to, &EditCorner::vertex));
	}
	return out;
}

// 面のまとまりを切り離して、境目に壁を立てる。新しい頂点の番号 (元の番号ごと) を返す。
std::map<std::uint32_t, std::uint32_t> ExtrudeRegion(EditMesh& mesh,
                                                     const std::vector<std::uint32_t>& faces,
                                                     bool keep_bottom)
{
	const std::vector<DirectedEdge> outline = RegionOutline(mesh, faces);
	const std::vector<EditCorner> next_corners = NextCorners(mesh, outline);
	std::map<std::uint32_t, std::uint32_t> moved;
	const std::set<std::uint32_t> region(faces.begin(), faces.end());
	// まわりに何も付いていない板なら、元の面を裏返して底にし、箱になるようにする。
	std::set<std::uint32_t> region_vertices;
	for (const std::uint32_t f : faces)
	{
		for (const EditCorner& corner : mesh.faces[f].corners)
		{
			region_vertices.insert(corner.vertex);
		}
	}
	bool alone = !outline.empty() && keep_bottom;
	for (std::uint32_t f = 0; alone && f < mesh.faces.size(); ++f)
	{
		alone = region.contains(f) ||
		        std::ranges::none_of(mesh.faces[f].corners, [&](const EditCorner& c)
		                             { return region_vertices.contains(c.vertex); });
	}
	if (alone)
	{
		for (const std::uint32_t f : faces)
		{
			EditFace bottom = mesh.faces[f];
			std::ranges::reverse(bottom.corners);
			bottom.selected = false;
			Touch(bottom);
			mesh.faces.push_back(std::move(bottom));
		}
	}
	for (const std::uint32_t v : region_vertices)
	{
		moved[v] = CopyVertex(mesh, v);
		mesh.vertices[v].selected = false;
	}
	std::unordered_map<EdgeKey, EdgeFlags> marks;
	for (const std::uint32_t f : faces)
	{
		EditFace& face = mesh.faces[f];
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const std::uint32_t a = VertexAt(face, i);
			const std::uint32_t b = VertexAt(face, i + 1);
			const EdgeFlags flags = mesh.flags(MakeEdge(a, b));
			if (!flags.empty())
			{
				marks[MakeEdge(moved[a], moved[b])] = flags;
			}
		}
	}
	mesh.marks.insert(marks.begin(), marks.end());
	for (const std::uint32_t f : faces)
	{
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			corner.vertex = moved[corner.vertex];
		}
		Touch(mesh.faces[f]);
	}
	// 角張って見えるように、上と下のふちをシャープにする。
	constexpr float kCornerCosine = 0.766f;
	std::map<std::uint32_t, Vec3> arriving;
	for (const DirectedEdge& edge : outline)
	{
		mesh.marks[MakeEdge(moved[edge.from.vertex], moved[edge.to])].sharp = true;
		arriving[edge.to] = Normalize(
		    mesh.vertices[edge.to].position - mesh.vertices[edge.from.vertex].position, {});
	}
	// 壁どうしの境目は、ふちが 40 度より曲がっている所だけシャープにする。
	for (const DirectedEdge& edge : outline)
	{
		const std::uint32_t v = edge.from.vertex;
		const Vec3 leaving =
		    Normalize(mesh.vertices[edge.to].position - mesh.vertices[v].position, {});
		if (arriving.contains(v) && Dot(arriving[v], leaving) < kCornerCosine)
		{
			mesh.marks[MakeEdge(v, moved[v])].sharp = true;
		}
	}
	AddWalls(mesh, outline, moved, next_corners);
	return moved;
}

}  // namespace

bool ExtrudeSelected(EditMesh& mesh)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	if (!faces.empty())
	{
		ExtrudeRegion(mesh, faces, true);
		FlushSelection(mesh, SelectMode::kFace);
		mesh.Compact(false);
		return true;
	}
	const Topology topology(mesh);
	std::map<std::uint32_t, std::uint32_t> moved;
	const auto move = [&](std::uint32_t v)
	{
		const auto [it, inserted] = moved.try_emplace(v, 0);
		if (inserted)
		{
			it->second = CopyVertex(mesh, v);
		}
		return it->second;
	};
	if (!mesh.selected_edges.empty())
	{
		std::vector<EdgeKey> edges(mesh.selected_edges.begin(), mesh.selected_edges.end());
		std::ranges::sort(edges);
		std::unordered_set<EdgeKey> selected;
		for (const EdgeKey edge : edges)
		{
			std::uint32_t a = EdgeA(edge);
			std::uint32_t b = EdgeB(edge);
			if (IsUsedForward(mesh, topology, a, b))
			{
				std::swap(a, b);
			}
			EditFace wall;
			wall.material = MaterialNear(mesh, topology, a);
			const EditCorner ca = CornerFor(mesh, topology, a);
			const EditCorner cb = CornerFor(mesh, topology, b);
			wall.corners = {ca, cb, cb, ca};
			wall.corners[2].vertex = move(b);
			wall.corners[3].vertex = move(a);
			selected.insert(MakeEdge(move(a), move(b)));
			mesh.faces.push_back(std::move(wall));
		}
		mesh.selected_edges = std::move(selected);
		FlushSelection(mesh, SelectMode::kEdge);
		mesh.Compact(true);
		return true;
	}
	const auto count = static_cast<std::uint32_t>(mesh.vertices.size());
	for (std::uint32_t v = 0; v < count; ++v)
	{
		if (mesh.vertices[v].selected)
		{
			mesh.wires.insert(MakeEdge(v, move(v)));
			mesh.vertices[v].selected = false;
		}
	}
	FlushSelection(mesh, SelectMode::kVertex);
	return !moved.empty();
}

bool ExtrudeFacesIndividually(EditMesh& mesh, float distance)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	for (const std::uint32_t f : faces)
	{
		const Vec3 normal = FaceNormal(mesh, mesh.faces[f]);
		for (const auto& [from, to] : ExtrudeRegion(mesh, {f}, false))
		{
			mesh.vertices[to].position = mesh.vertices[to].position + normal * distance;
		}
	}
	FlushSelection(mesh, SelectMode::kFace);
	mesh.Compact(false);
	return !faces.empty();
}

namespace
{

// 面のまとまりの境目を、内側へ thickness だけ寄せる。
void InsetRegion(EditMesh& mesh,
                 const std::vector<std::uint32_t>& faces,
                 float thickness,
                 float depth)
{
	const std::vector<DirectedEdge> outline = RegionOutline(mesh, faces);
	std::map<std::uint32_t, std::vector<Vec3>> inward;
	std::map<std::uint32_t, Vec3> normals;
	for (const DirectedEdge& edge : outline)
	{
		const Vec3 normal = FaceNormal(mesh, mesh.faces[edge.face]);
		const Vec3 along = Normalize(
		    mesh.vertices[edge.to].position - mesh.vertices[edge.from.vertex].position, {});
		const Vec3 side = Cross(along, normal);
		inward[edge.from.vertex].push_back(side);
		inward[edge.to].push_back(side);
	}
	for (const std::uint32_t f : faces)
	{
		const Vec3 normal = FaceNormal(mesh, mesh.faces[f]);
		for (const EditCorner& corner : mesh.faces[f].corners)
		{
			normals[corner.vertex] = normals[corner.vertex] + normal;
		}
	}
	const std::vector<EditVertex> before = mesh.vertices;
	const std::vector<EditFace> old_faces = mesh.faces;
	const auto moved = ExtrudeRegion(mesh, faces, false);
	std::map<std::uint32_t, Vec3> offsets;
	for (const auto& [from, to] : moved)
	{
		Vec3 offset = Normalize(normals[from], {}) * depth;
		const std::vector<Vec3>& sides = inward[from];
		if (sides.size() >= 2)
		{
			const float spread = std::max(1.0f + Dot(sides[0], sides[1]), 0.2f);
			offsets[to] = (sides[0] + sides[1]) * (thickness / spread);
			offset = offset + offsets[to];
		}
		mesh.vertices[to].position = mesh.vertices[to].position + offset;
	}
	// 内側に寄せた分だけ、UV と頂点カラーも面の中の値にする。
	for (const std::uint32_t f : faces)
	{
		const EditFace& old = old_faces[f];
		const std::size_t n = old.corners.size();
		for (std::size_t i = 0; i < n; ++i)
		{
			const auto it = offsets.find(mesh.faces[f].corners[i].vertex);
			if (it == offsets.end())
			{
				continue;
			}
			const Vec3 p = before[old.corners[i].vertex].position;
			const Vec3 next = before[old.corners[(i + 1) % n].vertex].position - p;
			const Vec3 previous = before[old.corners[(i + n - 1) % n].vertex].position - p;
			// offset = next * s + previous * t を、最小二乗で解く。
			const float aa = Dot(next, next);
			const float bb = Dot(previous, previous);
			const float ab = Dot(next, previous);
			const float det = aa * bb - ab * ab;
			if (det <= 1e-12f * aa * bb)
			{
				continue;
			}
			const float da = Dot(it->second, next);
			const float db = Dot(it->second, previous);
			const float s = std::clamp((da * bb - db * ab) / det, 0.0f, 1.0f);
			const float t = std::clamp((db * aa - da * ab) / det, 0.0f, 1.0f);
			mesh.faces[f].corners[i] = MixTwo(old.corners[i], old.corners[(i + 1) % n], s,
			                                  old.corners[(i + n - 1) % n], t);
			mesh.faces[f].corners[i].vertex = it->first;
		}
	}
	// 壁の内側の角も、上の面と同じ値にする。
	for (std::size_t f = old_faces.size(); f < mesh.faces.size(); ++f)
	{
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			for (const std::uint32_t top : faces)
			{
				const auto it = std::ranges::find(mesh.faces[top].corners, corner.vertex,
				                                  &EditCorner::vertex);
				if (it != mesh.faces[top].corners.end())
				{
					corner = *it;
					break;
				}
			}
		}
	}
}

}  // namespace

EditCorner MixTwo(const EditCorner& base,
                  const EditCorner& a,
                  float s,
                  const EditCorner& b,
                  float t)
{
	const EditCorner x = Mix(base, a, s);
	const EditCorner y = Mix(base, b, t);
	EditCorner out = x;
	for (int set = 0; set < kMaxUvSets; ++set)
	{
		out.uv[set] = {x.uv[set].x + y.uv[set].x - base.uv[set].x,
		               x.uv[set].y + y.uv[set].y - base.uv[set].y};
	}
	out.color = {x.color.x + y.color.x - base.color.x, x.color.y + y.color.y - base.color.y,
	             x.color.z + y.color.z - base.color.z, x.color.w + y.color.w - base.color.w};
	return out;
}

bool InsetSelected(EditMesh& mesh, float thickness, float depth, bool individual)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	// 閉じた形を全部選んだときは、内側へ寄せるふちが無い。
	if (faces.empty() || (!individual && RegionOutline(mesh, faces).empty()))
	{
		return false;
	}
	if (individual)
	{
		for (const std::uint32_t f : faces)
		{
			InsetRegion(mesh, {f}, thickness, depth);
		}
	}
	else
	{
		InsetRegion(mesh, faces, thickness, depth);
	}
	if (depth == 0.0f)
	{
		// 平らなままなので、ふちをシャープにしない。
		const auto soften = [&mesh](const std::vector<std::uint32_t>& region)
		{
			for (const DirectedEdge& edge : RegionOutline(mesh, region))
			{
				mesh.marks.erase(MakeEdge(edge.from.vertex, edge.to));
			}
		};
		if (individual)
		{
			std::ranges::for_each(faces, [&soften](std::uint32_t f) { soften({f}); });
		}
		else
		{
			soften(faces);
		}
	}
	FlushSelection(mesh, SelectMode::kFace);
	mesh.Compact(false);
	return true;
}

bool LoopCut(EditMesh& mesh, EdgeKey start, int cuts, float slide)
{
	const Topology topology(mesh);
	if (cuts < 1 || !topology.edges.contains(start))
	{
		return false;
	}
	std::vector<std::uint32_t> faces;
	const std::vector<RingEdge> ring = WalkRing(mesh, topology, start, faces);
	if (faces.empty())
	{
		return false;
	}
	EdgeInserts inserts;
	std::map<EdgeKey, std::vector<std::uint32_t>> along;
	for (const RingEdge& item : ring)
	{
		const bool forward = item.start == EdgeA(item.edge);
		const EditVertex a = mesh.vertices[EdgeA(item.edge)];
		const EditVertex b = mesh.vertices[EdgeB(item.edge)];
		std::vector<EdgeInsert> list;
		for (int i = 0; i < cuts; ++i)
		{
			const float step = 1.0f / static_cast<float>(cuts + 1);
			const float t = std::clamp(step * (static_cast<float>(i + 1) + slide), 0.001f, 0.999f);
			const float from_a = forward ? t : 1.0f - t;
			EditVertex vertex = Mix(a, b, from_a);
			const std::uint32_t added = AddVertex(mesh, std::move(vertex));
			along[item.edge].push_back(added);
			list.push_back({from_a, added});
		}
		std::ranges::sort(list, {}, &EdgeInsert::t);
		inserts[item.edge] = std::move(list);
	}
	std::vector<std::pair<EdgeKey, EdgeKey>> sides;
	for (const std::uint32_t f : faces)
	{
		const EditFace& face = mesh.faces[f];
		const EdgeKey first = MakeEdge(VertexAt(face, 0), VertexAt(face, 1));
		const EdgeKey second = MakeEdge(VertexAt(face, 1), VertexAt(face, 2));
		const bool even = inserts.contains(first);
		sides.push_back(even ? std::pair{first, MakeEdge(VertexAt(face, 2), VertexAt(face, 3))}
		                     : std::pair{second, MakeEdge(VertexAt(face, 3), VertexAt(face, 0))});
	}
	ClearSelection(mesh);
	InsertOnEdges(mesh, inserts);
	for (std::size_t i = 0; i < faces.size(); ++i)
	{
		const auto left = along.find(sides[i].first);
		const auto right = along.find(sides[i].second);
		std::vector<std::uint32_t> pieces = {faces[i]};
		for (int k = 0; left != along.end() && right != along.end() && k < cuts; ++k)
		{
			if (ConnectInFaces(mesh, pieces, left->second[k], right->second[k]))
			{
				mesh.selected_edges.insert(MakeEdge(left->second[k], right->second[k]));
			}
		}
	}
	FlushSelection(mesh, SelectMode::kEdge);
	return true;
}

bool SubdivideSelected(EditMesh& mesh, int cuts)
{
	if (cuts < 1 || mesh.selected_edges.empty())
	{
		return false;
	}
	std::vector<EdgeKey> edges(mesh.selected_edges.begin(), mesh.selected_edges.end());
	std::ranges::sort(edges);
	EdgeInserts inserts;
	for (const EdgeKey edge : edges)
	{
		for (int i = 1; i <= cuts; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(cuts + 1);
			EditVertex vertex = Mix(mesh.vertices[EdgeA(edge)], mesh.vertices[EdgeB(edge)], t);
			vertex.selected = true;
			inserts[edge].push_back({t, AddVertex(mesh, std::move(vertex))});
		}
	}
	const std::vector<EditFace> old_faces = mesh.faces;
	InsertOnEdges(mesh, inserts);

	// 辺の途中の点を、from から順に並べたもの。
	const auto points = [&inserts](std::uint32_t from, std::uint32_t to)
	{
		std::vector<std::uint32_t> out;
		const auto it = inserts.find(MakeEdge(from, to));
		if (it != inserts.end())
		{
			for (const EdgeInsert& insert : it->second)
			{
				out.push_back(insert.vertex);
			}
			if (from > to)
			{
				std::ranges::reverse(out);
			}
		}
		return out;
	};
	for (std::uint32_t f = 0; f < old_faces.size(); ++f)
	{
		const EditFace& old = old_faces[f];
		const std::size_t n = old.corners.size();
		std::vector<std::vector<std::uint32_t>> sides;
		std::size_t cut_sides = 0;
		for (std::size_t i = 0; i < n; ++i)
		{
			sides.push_back(points(VertexAt(old, i), VertexAt(old, i + 1)));
			cut_sides += sides.back().empty() ? 0 : 1;
		}
		const int size = cuts + 1;
		const auto part = [size](int i) { return static_cast<float>(i) / static_cast<float>(size); };
		if (cut_sides == n && (n == 3 || n == 4))
		{
			// 縦横の格子 (三角形なら、三角形の格子) を作る。
			std::vector<std::vector<EditCorner>> grid(size + 1);
			for (int row = 0; row <= size; ++row)
			{
				const int columns = n == 4 ? size : size - row;
				for (int column = 0; column <= columns; ++column)
				{
					const auto& c = old.corners;
					EditCorner corner;
					EditVertex vertex;
					if (n == 4)
					{
						corner = Mix(Mix(c[0], c[1], part(column)), Mix(c[3], c[2], part(column)),
						             part(row));
						vertex = Mix(Mix(mesh.vertices[c[0].vertex], mesh.vertices[c[1].vertex],
						                 part(column)),
						             Mix(mesh.vertices[c[3].vertex], mesh.vertices[c[2].vertex],
						                 part(column)),
						             part(row));
					}
					else
					{
						const float t = columns == 0 ? 0.0f
						                             : static_cast<float>(column) /
						                                   static_cast<float>(columns);
						corner = Mix(Mix(c[0], c[2], part(row)), Mix(c[1], c[2], part(row)), t);
						vertex = Mix(Mix(mesh.vertices[c[0].vertex], mesh.vertices[c[2].vertex],
						                 part(row)),
						             Mix(mesh.vertices[c[1].vertex], mesh.vertices[c[2].vertex],
						                 part(row)),
						             t);
					}
					// ふちの点は、もう作ってあるものを使う。
					std::optional<std::uint32_t> known;
					const auto pick = [&known](const std::vector<std::uint32_t>& side, int index,
					                           std::uint32_t first, std::uint32_t last)
					{
						known = index == 0 ? first
						        : index > static_cast<int>(side.size()) ? last
						                                                : side[index - 1];
					};
					if (row == 0)
					{
						pick(sides[0], column, c[0].vertex, c[1].vertex);
					}
					else if (n == 4 && row == size)
					{
						pick(sides[2], size - column, c[2].vertex, c[3].vertex);
					}
					else if (column == 0)
					{
						const std::vector<std::uint32_t>& last = sides[n - 1];
						pick(last, size - row, c[n - 1].vertex, c[0].vertex);
					}
					else if (column == columns)
					{
						pick(sides[1], row, c[1].vertex, c[2].vertex);
					}
					if (!known)
					{
						vertex.selected = true;
						known = AddVertex(mesh, std::move(vertex));
					}
					corner.vertex = *known;
					grid[row].push_back(corner);
				}
			}
			EditFace base = old;
			base.corners.clear();
			bool first = true;
			const auto emit = [&](std::vector<EditCorner> corners)
			{
				EditFace face = base;
				face.corners = std::move(corners);
				if (first)
				{
					mesh.faces[f] = std::move(face);
					first = false;
				}
				else
				{
					mesh.faces.push_back(std::move(face));
				}
			};
			for (int row = 0; row < size; ++row)
			{
				for (int column = 0; column + 1 < static_cast<int>(grid[row].size()); ++column)
				{
					const EditCorner& a = grid[row][column];
					const EditCorner& b = grid[row][column + 1];
					if (n == 4)
					{
						emit({a, b, grid[row + 1][column + 1], grid[row + 1][column]});
						continue;
					}
					emit({a, b, grid[row + 1][column]});
					if (column + 1 < static_cast<int>(grid[row + 1].size()))
					{
						emit({b, grid[row + 1][column + 1], grid[row + 1][column]});
					}
				}
			}
			continue;
		}
		std::vector<std::uint32_t> pieces = {f};
		if (n == 4 && cut_sides == 2 && sides[0].empty() == sides[2].empty())
		{
			const int s = sides[0].empty() ? 1 : 0;
			for (int k = 0; k < cuts; ++k)
			{
				ConnectInFaces(mesh, pieces, sides[s][k], sides[s + 2][cuts - 1 - k]);
			}
		}
		else if (n == 3 && cut_sides == 1)
		{
			for (std::size_t s = 0; s < 3; ++s)
			{
				for (const std::uint32_t point : sides[s])
				{
					ConnectInFaces(mesh, pieces, point, VertexAt(old, s + 2));
				}
			}
		}
	}
	FlushSelection(mesh, SelectMode::kVertex);
	return true;
}

bool ConnectSelected(EditMesh& mesh)
{
	bool any = false;
	std::unordered_set<EdgeKey> created;
	const auto count = static_cast<std::uint32_t>(mesh.faces.size());
	for (std::uint32_t f = 0; f < count; ++f)
	{
		std::vector<std::uint32_t> chosen;
		for (const EditCorner& corner : mesh.faces[f].corners)
		{
			if (mesh.vertices[corner.vertex].selected)
			{
				chosen.push_back(corner.vertex);
			}
		}
		std::vector<std::uint32_t> pieces = {f};
		for (std::size_t i = 0; chosen.size() >= 2 && i < chosen.size(); ++i)
		{
			const std::uint32_t a = chosen[i];
			const std::uint32_t b = chosen[(i + 1) % chosen.size()];
			if (ConnectInFaces(mesh, pieces, a, b))
			{
				created.insert(MakeEdge(a, b));
				any = true;
			}
		}
	}
	if (any)
	{
		mesh.selected_edges = std::move(created);
		FlushSelection(mesh, SelectMode::kEdge);
	}
	return any;
}

bool DuplicateSelected(EditMesh& mesh)
{
	std::map<std::uint32_t, std::uint32_t> copies;
	const auto copy = [&](std::uint32_t v)
	{
		const auto [it, inserted] = copies.try_emplace(v, 0);
		if (inserted)
		{
			it->second = CopyVertex(mesh, v);
			mesh.vertices[it->second].selected = true;
		}
		return it->second;
	};
	std::unordered_set<EdgeKey> selected;
	std::unordered_set<EdgeKey> covered;
	for (const std::uint32_t f : SelectedFaces(mesh))
	{
		EditFace face = mesh.faces[f];
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const EdgeKey edge = MakeEdge(VertexAt(mesh.faces[f], i), VertexAt(mesh.faces[f], i + 1));
			const EdgeKey made = MakeEdge(copy(EdgeA(edge)), copy(EdgeB(edge)));
			covered.insert(edge);
			selected.insert(made);
			const EdgeFlags flags = mesh.flags(edge);
			if (!flags.empty())
			{
				mesh.marks[made] = flags;
			}
		}
		for (EditCorner& corner : face.corners)
		{
			corner.vertex = copy(corner.vertex);
		}
		mesh.faces[f].selected = false;
		mesh.faces.push_back(std::move(face));
	}
	for (const EdgeKey edge : mesh.selected_edges)
	{
		if (!covered.contains(edge))
		{
			const EdgeKey made = MakeEdge(copy(EdgeA(edge)), copy(EdgeB(edge)));
			mesh.wires.insert(made);
			selected.insert(made);
		}
	}
	if (copies.empty())
	{
		return false;
	}
	for (const auto& [from, to] : copies)
	{
		mesh.vertices[from].selected = false;
	}
	mesh.selected_edges = std::move(selected);
	FlushSelection(mesh, SelectMode::kEdge);
	return true;
}

bool SplitSelected(EditMesh& mesh)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	if (faces.empty())
	{
		return false;
	}
	EditMesh work = mesh;
	if (!DuplicateSelected(work))
	{
		return false;
	}
	for (const std::uint32_t f : faces)
	{
		work.faces[f].corners.clear();
	}
	work.Compact(false);
	mesh = std::move(work);
	return true;
}

bool FillSelected(EditMesh& mesh)
{
	std::vector<std::uint32_t> chosen;
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		if (mesh.vertices[v].selected)
		{
			chosen.push_back(v);
		}
	}
	if (chosen.size() < 2)
	{
		return false;
	}
	const Topology topology(mesh);
	if (chosen.size() == 2)
	{
		const EdgeKey edge = MakeEdge(chosen[0], chosen[1]);
		if (topology.edges.contains(edge))
		{
			return false;
		}
		mesh.wires.insert(edge);
		mesh.selected_edges.insert(edge);
		return true;
	}
	// 面に使われきっていない辺だけで輪になっていれば、その順に張る。
	std::unordered_set<EdgeKey> open;
	for (const EdgeKey edge : mesh.selected_edges)
	{
		if (topology.edges.at(edge).size() < 2)
		{
			open.insert(edge);
		}
	}
	std::vector<std::vector<std::uint32_t>> rings;
	std::size_t covered = 0;
	for (const Chain& chain : FindChains(open))
	{
		covered += chain.vertices.size();
		rings.push_back(chain.vertices);
	}
	const bool loops = covered == chosen.size() && !rings.empty() &&
	                   std::ranges::all_of(rings, [](const auto& r) { return r.size() > 2; });
	if (!loops)
	{
		// 真ん中のまわりの角度の順に並べる。
		Vec3 center;
		for (const std::uint32_t v : chosen)
		{
			center = center + mesh.vertices[v].position;
		}
		center = center * (1.0f / static_cast<float>(chosen.size()));
		const Vec3 u = Normalize(mesh.vertices[chosen[0]].position - center, {1, 0, 0});
		Vec3 normal;
		for (const std::uint32_t v : chosen)
		{
			const Vec3 cross = Cross(u, mesh.vertices[v].position - center);
			normal = normal + (Dot(cross, normal) < 0.0f ? cross * -1.0f : cross);
		}
		const Vec3 w = Cross(Normalize(normal), u);
		std::ranges::sort(chosen, {},
		                  [&](std::uint32_t v)
		                  {
			                  const Vec3 d = mesh.vertices[v].position - center;
			                  return std::atan2(Dot(d, w), Dot(d, u));
		                  });
		rings = {chosen};
	}
	for (std::vector<std::uint32_t>& ring : rings)
	{
		int forward = 0;
		int backward = 0;
		for (std::size_t i = 0; i < ring.size(); ++i)
		{
			const std::uint32_t a = ring[i];
			const std::uint32_t b = ring[(i + 1) % ring.size()];
			forward += IsUsedForward(mesh, topology, a, b) ? 1 : 0;
			backward += IsUsedForward(mesh, topology, b, a) ? 1 : 0;
		}
		if (forward > backward)
		{
			std::ranges::reverse(ring);
		}
		EditFace face;
		face.selected = true;
		face.material = MaterialNear(mesh, topology, ring[0]);
		for (const std::uint32_t v : ring)
		{
			face.corners.push_back(CornerFor(mesh, topology, v));
		}
		mesh.faces.push_back(std::move(face));
	}
	mesh.Compact(true);
	FlushSelection(mesh, SelectMode::kVertex);
	return true;
}

bool BridgeSelected(EditMesh& mesh)
{
	EditMesh work = mesh;
	const std::vector<std::uint32_t> faces = SelectedFaces(work);
	std::unordered_set<EdgeKey> edges = work.selected_edges;
	if (!faces.empty())
	{
		// 面を選んでいるときは、その面を消して、まわりの輪をつなぐ。
		edges.clear();
		for (const DirectedEdge& edge : RegionOutline(work, faces))
		{
			edges.insert(MakeEdge(edge.from.vertex, edge.to));
		}
	}
	std::vector<Chain> chains = FindChains(edges);
	if (chains.size() != 2 || chains[0].closed != chains[1].closed)
	{
		return false;
	}
	for (const std::uint32_t f : faces)
	{
		work.faces[f].corners.clear();
	}
	std::erase_if(work.faces, [](const EditFace& face) { return face.corners.empty(); });
	const Topology topology(work);

	std::vector<std::uint32_t> a = chains[0].vertices;
	std::vector<std::uint32_t> b = chains[1].vertices;
	const bool closed = chains[0].closed;
	if (a.size() < b.size())
	{
		std::swap(a, b);
	}
	const auto position = [&work](std::uint32_t v) { return work.vertices[v].position; };
	// b の始まりと向きを、向かい合う頂点どうしの距離の合計が一番短くなるように選ぶ。
	const auto cost = [&](const std::vector<std::uint32_t>& other)
	{
		float total = 0.0f;
		for (std::size_t i = 0; i < a.size(); ++i)
		{
			const std::size_t j = closed ? i * other.size() / a.size()
			                             : i * (other.size() - 1) / std::max<std::size_t>(a.size() - 1, 1);
			total += Length(position(a[i]) - position(other[j]));
		}
		return total;
	};
	std::vector<std::uint32_t> best = b;
	float best_cost = cost(b);
	for (int direction = 0; direction < 2; ++direction)
	{
		for (std::size_t shift = 0; shift < (closed ? b.size() : 1); ++shift)
		{
			std::vector<std::uint32_t> candidate = b;
			std::ranges::rotate(candidate, candidate.begin() + static_cast<std::ptrdiff_t>(shift));
			if (cost(candidate) < best_cost)
			{
				best = candidate;
				best_cost = cost(candidate);
			}
		}
		std::ranges::reverse(b);
	}
	b = best;

	const bool flip = IsUsedForward(work, topology, a[0], a[1]);
	const auto add = [&](std::vector<std::uint32_t> ring)
	{
		if (flip)
		{
			std::ranges::reverse(ring);
		}
		EditFace face;
		face.selected = true;
		face.material = MaterialNear(work, topology, a[0]);
		for (const std::uint32_t v : ring)
		{
			face.corners.push_back(CornerFor(work, topology, v));
		}
		work.faces.push_back(std::move(face));
	};
	ClearSelection(work);
	const std::size_t steps = closed ? a.size() : a.size() - 1;
	const std::size_t other_steps = closed ? b.size() : b.size() - 1;
	std::size_t j = 0;
	for (std::size_t i = 0; i < steps; ++i)
	{
		const std::size_t next = (i + 1) * other_steps / steps;
		const std::uint32_t a0 = a[i];
		const std::uint32_t a1 = a[(i + 1) % a.size()];
		const std::uint32_t b0 = b[j % b.size()];
		if (next == j)
		{
			add({a0, a1, b0});
		}
		else
		{
			add({a0, a1, b[next % b.size()], b0});
		}
		j = next;
	}
	FlushSelection(work, SelectMode::kFace);
	work.Compact(false);
	mesh = std::move(work);
	return true;
}

bool PokeSelected(EditMesh& mesh)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	for (const std::uint32_t f : faces)
	{
		const EditFace face = mesh.faces[f];
		EditCorner center = face.corners[0];
		EditVertex vertex = mesh.vertices[center.vertex];
		for (std::size_t i = 1; i < face.corners.size(); ++i)
		{
			const float t = 1.0f / static_cast<float>(i + 1);
			center = Mix(center, face.corners[i], t);
			vertex = Mix(vertex, mesh.vertices[face.corners[i].vertex], t);
		}
		center.vertex = AddVertex(mesh, std::move(vertex));
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			EditFace part = face;
			part.corners = {face.corners[i], face.corners[(i + 1) % face.corners.size()], center};
			Touch(part);
			if (i == 0)
			{
				mesh.faces[f] = std::move(part);
			}
			else
			{
				mesh.faces.push_back(std::move(part));
			}
		}
	}
	FlushSelection(mesh, SelectMode::kFace);
	return !faces.empty();
}

bool SpinSelected(EditMesh& mesh, const Vec3& center, const Vec3& axis, float radians, int steps)
{
	if (steps < 1 || (mesh.selected_edges.empty() && SelectedFaces(mesh).empty()))
	{
		return false;
	}
	const Quat turn = FromAxisAngle(axis, radians / static_cast<float>(steps));
	for (int i = 0; i < steps; ++i)
	{
		ExtrudeSelected(mesh);
		for (EditVertex& vertex : mesh.vertices)
		{
			if (vertex.selected)
			{
				vertex.position = center + Rotate(vertex.position - center, turn);
			}
		}
	}
	// 一周したら、始まりと終わりをくっつける。
	if (std::abs(std::abs(radians) - 2.0f * kPi) < 1e-3f)
	{
		MergeByDistance(mesh, 1e-3f, false);
	}
	return true;
}

// ---- 切る ----

bool CutByPlane(EditMesh& mesh, const Vec3& point, const Vec3& normal, const CutFilter& filter)
{
	const Vec3 direction = Normalize(normal);
	std::vector<float> side(mesh.vertices.size());
	float extent = 0.0f;
	for (std::size_t v = 0; v < side.size(); ++v)
	{
		side[v] = Dot(mesh.vertices[v].position - point, direction);
		extent = std::max(extent, std::abs(side[v]));
	}
	const float tolerance = extent * 1e-5f;
	const auto allowed = [&filter](const Vec3& p) { return !filter.point || filter.point(p); };
	std::set<std::uint32_t> on_plane;
	EdgeInserts inserts;
	std::vector<bool> can_cut(mesh.faces.size());
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		can_cut[f] = !mesh.faces[f].hidden && (!filter.face || filter.face(f));
		const EditFace face = mesh.faces[f];
		for (std::size_t i = 0; can_cut[f] && i < face.corners.size(); ++i)
		{
			const std::uint32_t a = VertexAt(face, i);
			const std::uint32_t b = VertexAt(face, i + 1);
			if (std::abs(side[a]) <= tolerance)
			{
				if (allowed(mesh.vertices[a].position))
				{
					on_plane.insert(a);
				}
				continue;
			}
			const EdgeKey edge = MakeEdge(a, b);
			if (std::abs(side[b]) <= tolerance || side[a] * side[b] > 0.0f || inserts.contains(edge))
			{
				continue;
			}
			const std::uint32_t first = EdgeA(edge);
			const std::uint32_t second = EdgeB(edge);
			const float t = side[first] / (side[first] - side[second]);
			EditVertex vertex = Mix(mesh.vertices[first], mesh.vertices[second], t);
			if (!allowed(vertex.position))
			{
				continue;
			}
			const std::uint32_t added = AddVertex(mesh, std::move(vertex));
			inserts[edge] = {{t, added}};
			on_plane.insert(added);
		}
	}
	if (on_plane.size() < 2)
	{
		return false;
	}
	ClearSelection(mesh);
	InsertOnEdges(mesh, inserts);
	std::unordered_set<EdgeKey> cut;
	const Vec3 along_hint = std::abs(direction.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
	for (std::uint32_t f = 0; f < can_cut.size(); ++f)
	{
		if (!can_cut[f])
		{
			continue;
		}
		std::vector<std::uint32_t> hits;
		for (const EditCorner& corner : mesh.faces[f].corners)
		{
			if (on_plane.contains(corner.vertex))
			{
				hits.push_back(corner.vertex);
			}
		}
		if (hits.size() < 2)
		{
			continue;
		}
		// へこんだ面では 3 つ以上になる。切れ目の線に沿って並べて、2 つずつつなぐ。
		const Vec3 along = Normalize(Cross(direction, FaceNormal(mesh, mesh.faces[f])), along_hint);
		std::ranges::sort(hits, {}, [&](std::uint32_t v)
		                  { return Dot(mesh.vertices[v].position, along); });
		std::vector<std::uint32_t> pieces = {f};
		for (std::size_t i = 0; i + 1 < hits.size(); i += hits.size() == 2 ? 1 : 2)
		{
			const EdgeKey edge = MakeEdge(hits[i], hits[i + 1]);
			ConnectInFaces(mesh, pieces, hits[i], hits[i + 1]);
			cut.insert(edge);
		}
	}
	const Topology topology(mesh);
	std::erase_if(cut, [&topology](EdgeKey e) { return !topology.edges.contains(e); });
	mesh.selected_edges = std::move(cut);
	FlushSelection(mesh, SelectMode::kEdge);
	return !mesh.selected_edges.empty() || !inserts.empty();
}

bool BisectByPlane(EditMesh& mesh, const Vec3& point, const Vec3& normal, bool fill)
{
	const Vec3 direction = Normalize(normal);
	EditMesh work = mesh;
	CutByPlane(work, point, normal, {});
	const std::unordered_set<EdgeKey> cut = work.selected_edges;
	const std::size_t before = work.faces.size();
	std::erase_if(work.faces, [&](const EditFace& face)
	              { return Dot(FaceCenter(work, face) - point, direction) > 0.0f; });
	if (work.faces.size() == before || work.faces.empty())
	{
		return false;
	}
	if (fill)
	{
		const Topology topology(work);
		std::vector<DirectedEdge> open;
		for (const EdgeKey edge : cut)
		{
			const auto it = topology.edges.find(edge);
			if (it == topology.edges.end() || it->second.size() != 1)
			{
				continue;
			}
			const FaceCorner& fc = it->second[0];
			const std::vector<EditCorner>& list = work.faces[fc.face].corners;
			const EditCorner& to = list[fc.corner];
			const EditCorner& from = list[(fc.corner + 1) % list.size()];
			open.push_back({from, to.vertex, fc.face});
		}
		std::ranges::sort(open, {}, [](const DirectedEdge& e) { return e.from.vertex; });
		for (std::vector<EditCorner>& loop : TraceLoops(open))
		{
			if (loop.size() < 3)
			{
				continue;
			}
			EditFace cap;
			cap.material = work.faces[open[0].face].material;
			for (std::size_t i = 0; i < loop.size(); ++i)
			{
				work.marks[MakeEdge(loop[i].vertex, loop[(i + 1) % loop.size()].vertex)].sharp = true;
			}
			cap.corners = std::move(loop);
			cap.selected = true;
			work.faces.push_back(std::move(cap));
		}
	}
	work.Compact(false);
	mesh = std::move(work);
	return true;
}

// ---- 整える ----

bool FlipSelected(EditMesh& mesh)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	for (const std::uint32_t f : faces)
	{
		std::ranges::reverse(mesh.faces[f].corners);
		for (EditCorner& corner : mesh.faces[f].corners)
		{
			corner.normal = corner.normal * -1.0f;
		}
	}
	return !faces.empty();
}

bool FaceOutside(EditMesh& mesh)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	if (faces.empty())
	{
		return false;
	}
	const Topology topology(mesh);
	std::vector<int> state(mesh.faces.size(), 0);
	std::vector<std::uint32_t> flipped;
	for (const std::uint32_t seed : faces)
	{
		if (state[seed] != 0)
		{
			continue;
		}
		// つながった面を同じ向きにそろえる。1 はそのまま、-1 は裏返す。
		state[seed] = 1;
		std::vector<std::uint32_t> part = {seed};
		for (std::size_t i = 0; i < part.size(); ++i)
		{
			const EditFace& face = mesh.faces[part[i]];
			for (std::uint32_t c = 0; c < face.corners.size(); ++c)
			{
				const std::uint32_t a = VertexAt(face, c);
				const auto& sharing = topology.edges.at(MakeEdge(a, VertexAt(face, c + 1)));
				for (const FaceCorner& other : sharing)
				{
					if (sharing.size() != 2 || state[other.face] != 0 || !mesh.faces[other.face].selected)
					{
						continue;
					}
					const bool same_direction = VertexAt(mesh.faces[other.face], other.corner) == a;
					state[other.face] = same_direction ? -state[part[i]] : state[part[i]];
					part.push_back(other.face);
				}
			}
		}
		// 体積が負なら、全部が裏返っている。
		Vec3 center;
		for (const std::uint32_t f : part)
		{
			center = center + FaceCenter(mesh, mesh.faces[f]);
		}
		center = center * (1.0f / static_cast<float>(part.size()));
		float volume = 0.0f;
		for (const std::uint32_t f : part)
		{
			const EditFace& face = mesh.faces[f];
			const Vec3 p0 = mesh.vertices[VertexAt(face, 0)].position - center;
			for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
			{
				const Vec3 p1 = mesh.vertices[VertexAt(face, i)].position - center;
				const Vec3 p2 = mesh.vertices[VertexAt(face, i + 1)].position - center;
				volume += Dot(p0, Cross(p2, p1)) * static_cast<float>(state[f]);
			}
		}
		for (const std::uint32_t f : part)
		{
			if ((volume < 0.0f) != (state[f] < 0))
			{
				flipped.push_back(f);
			}
		}
	}
	for (const std::uint32_t f : flipped)
	{
		std::ranges::reverse(mesh.faces[f].corners);
		Touch(mesh.faces[f]);
	}
	return !flipped.empty();
}

bool SmoothSelected(EditMesh& mesh, float amount, int iterations)
{
	if (!HasSelection(mesh))
	{
		return false;
	}
	const Topology topology(mesh);
	for (int i = 0; i < iterations; ++i)
	{
		std::vector<Vec3> next(mesh.vertices.size());
		for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
		{
			const Vec3 p = mesh.vertices[v].position;
			const std::vector<EdgeKey>& edges = topology.vertex_edges[v];
			next[v] = p;
			if (!mesh.vertices[v].selected || edges.empty())
			{
				continue;
			}
			// 端の頂点は、端の辺に沿ってだけ動かす。
			const bool boundary = std::ranges::any_of(
			    edges, [&topology](EdgeKey e) { return topology.edges.at(e).size() == 1; });
			Vec3 sum;
			float count = 0.0f;
			for (const EdgeKey e : edges)
			{
				if (!boundary || topology.edges.at(e).size() == 1)
				{
					sum = sum + mesh.vertices[EdgeA(e) == v ? EdgeB(e) : EdgeA(e)].position;
					count += 1.0f;
				}
			}
			next[v] = Lerp(p, sum * (1.0f / count), amount);
		}
		for (std::size_t v = 0; v < next.size(); ++v)
		{
			mesh.vertices[v].position = next[v];
		}
	}
	return true;
}

bool TrianglesToQuads(EditMesh& mesh, float max_angle_degrees)
{
	const Topology topology(mesh);
	struct Pair
	{
		float cost;
		EdgeKey edge;
	};
	std::vector<Pair> pairs;
	const float limit = std::cos(max_angle_degrees * kPi / 180.0f);
	for (const auto& [edge, faces] : topology.edges)
	{
		if (faces.size() != 2 || !mesh.flags(edge).empty())
		{
			continue;
		}
		const EditFace& a = mesh.faces[faces[0].face];
		const EditFace& b = mesh.faces[faces[1].face];
		if (!a.selected || !b.selected || a.corners.size() != 3 || b.corners.size() != 3 ||
		    a.material != b.material ||
		    Dot(FaceNormal(mesh, a), FaceNormal(mesh, b)) < limit)
		{
			continue;
		}
		// UV の切れ目はまたがない。
		const EditCorner& a0 = a.corners[faces[0].corner];
		const EditCorner& b1 = b.corners[(faces[1].corner + 1) % 3];
		if (mesh.has_uv[0] && a0.vertex == b1.vertex &&
		    std::abs(a0.uv[0].x - b1.uv[0].x) + std::abs(a0.uv[0].y - b1.uv[0].y) > 1e-4f)
		{
			continue;
		}
		// 4 つの角が直角に近いほど先につなぐ。
		const std::array<Vec3, 4> p = {
		    mesh.vertices[a0.vertex].position,
		    mesh.vertices[VertexAt(b, faces[1].corner + 2)].position,
		    mesh.vertices[VertexAt(a, faces[0].corner + 1)].position,
		    mesh.vertices[VertexAt(a, faces[0].corner + 2)].position};
		float cost = 0.0f;
		for (int i = 0; i < 4; ++i)
		{
			const Vec3 u = Normalize(p[(i + 1) % 4] - p[i], {});
			const Vec3 v = Normalize(p[(i + 3) % 4] - p[i], {});
			cost = std::max(cost, std::abs(Dot(u, v)));
		}
		if (cost < 0.95f)
		{
			pairs.push_back({cost, edge});
		}
	}
	std::ranges::sort(pairs, [](const Pair& a, const Pair& b)
	                  { return a.cost != b.cost ? a.cost < b.cost : a.edge < b.edge; });
	DisjointSets groups(mesh.faces.size());
	std::vector<bool> used(mesh.faces.size(), false);
	bool any = false;
	for (const Pair& pair : pairs)
	{
		const auto& faces = topology.edges.at(pair.edge);
		if (!used[faces[0].face] && !used[faces[1].face])
		{
			used[faces[0].face] = true;
			used[faces[1].face] = true;
			groups.Join(faces[0].face, faces[1].face);
			any = true;
		}
	}
	if (any)
	{
		MergeFaceGroups(mesh, groups);
		mesh.Compact(false);
		FlushSelection(mesh, SelectMode::kFace);
	}
	return any;
}

bool TriangulateSelected(EditMesh& mesh)
{
	bool any = false;
	for (const std::uint32_t f : SelectedFaces(mesh))
	{
		const EditFace face = mesh.faces[f];
		if (face.corners.size() == 3)
		{
			continue;
		}
		any = true;
		bool first = true;
		for (const auto& triangle : Triangulate(mesh, face))
		{
			EditFace part = face;
			part.corners = {face.corners[triangle[0]], face.corners[triangle[1]],
			                face.corners[triangle[2]]};
			if (first)
			{
				mesh.faces[f] = std::move(part);
				first = false;
			}
			else
			{
				mesh.faces.push_back(std::move(part));
			}
		}
	}
	FlushSelection(mesh, SelectMode::kFace);
	return any;
}

namespace
{

// 印が変わった辺のまわりは、法線を計算し直す。
void TouchAround(EditMesh& mesh, const std::unordered_set<EdgeKey>& edges)
{
	std::vector<bool> touched(mesh.vertices.size(), false);
	for (const EdgeKey edge : edges)
	{
		touched[EdgeA(edge)] = true;
		touched[EdgeB(edge)] = true;
	}
	for (EditFace& face : mesh.faces)
	{
		if (std::ranges::any_of(face.corners,
		                        [&touched](const EditCorner& c) { return touched[c.vertex]; }))
		{
			Touch(face);
		}
	}
}

}  // namespace

bool SetSharp(EditMesh& mesh, bool sharp)
{
	for (const EdgeKey edge : mesh.selected_edges)
	{
		mesh.marks[edge].sharp = sharp;
	}
	TouchAround(mesh, mesh.selected_edges);
	return !mesh.selected_edges.empty();
}

bool SetSeam(EditMesh& mesh, bool seam)
{
	for (const EdgeKey edge : mesh.selected_edges)
	{
		mesh.marks[edge].seam = seam;
	}
	return !mesh.selected_edges.empty();
}

void SharpenByAngle(EditMesh& mesh, float degrees)
{
	const float limit = std::cos(degrees * kPi / 180.0f);
	for (const auto& [edge, faces] : Topology(mesh).edges)
	{
		if (faces.size() == 2)
		{
			mesh.marks[edge].sharp = Dot(FaceNormal(mesh, mesh.faces[faces[0].face]),
			                             FaceNormal(mesh, mesh.faces[faces[1].face])) < limit;
		}
	}
	for (EditFace& face : mesh.faces)
	{
		Touch(face);
	}
}

bool SetMaterial(EditMesh& mesh, std::uint32_t material)
{
	const std::vector<std::uint32_t> faces = SelectedFaces(mesh);
	for (const std::uint32_t f : faces)
	{
		mesh.faces[f].material = material;
	}
	return !faces.empty() && material < mesh.materials.size();
}

bool Symmetrize(EditMesh& mesh, int axis, bool positive, const std::vector<int>& mirrored_bones)
{
	EditMesh work = mesh;
	Vec3 away;
	SetAxis(away, axis, positive ? -1.0f : 1.0f);
	float extent = 0.0f;
	bool has_wanted_side = false;
	for (const EditVertex& vertex : work.vertices)
	{
		const float value = Axis(vertex.position, axis);
		extent = std::max(extent, std::abs(value));
		has_wanted_side = has_wanted_side || (positive ? value > 0.0f : value < 0.0f);
	}
	if (!has_wanted_side)
	{
		return false;
	}
	BisectByPlane(work, {}, away, false);

	const float tolerance = std::max(extent * 1e-4f, 1e-6f);
	const auto count = static_cast<std::uint32_t>(work.vertices.size());
	std::vector<std::uint32_t> mirror(count);
	for (std::uint32_t v = 0; v < count; ++v)
	{
		const auto flipped_weights = [&](const EditVertex& vertex)
		{
			std::vector<std::pair<int, float>> weights = vertex.weights;
			for (auto& [bone, weight] : weights)
			{
				bone = mirrored_bones.empty() ? bone : mirrored_bones[bone];
			}
			return weights;
		};
		EditVertex vertex = work.vertices[v];
		if (std::abs(Axis(vertex.position, axis)) <= tolerance)
		{
			// 真ん中の頂点は共有し、左右のウェイトが同じになるようにならす。
			SetAxis(work.vertices[v].position, axis, 0.0f);
			EditVertex other = vertex;
			other.weights = flipped_weights(vertex);
			work.vertices[v].weights = Mix(vertex, other, 0.5f).weights;
			mirror[v] = v;
			continue;
		}
		SetAxis(vertex.position, axis, -Axis(vertex.position, axis));
		for (Vec3& shape : vertex.shapes)
		{
			SetAxis(shape, axis, -Axis(shape, axis));
		}
		vertex.weights = flipped_weights(vertex);
		mirror[v] = AddVertex(work, std::move(vertex));
	}
	const std::size_t faces = work.faces.size();
	for (std::size_t f = 0; f < faces; ++f)
	{
		EditFace face = work.faces[f];
		std::ranges::reverse(face.corners);
		for (EditCorner& corner : face.corners)
		{
			corner.vertex = mirror[corner.vertex];
			SetAxis(corner.normal, axis, -Axis(corner.normal, axis));
		}
		Touch(face);
		work.faces.push_back(std::move(face));
	}
	const auto marks = work.marks;
	for (const auto& [edge, flags] : marks)
	{
		work.marks[MakeEdge(mirror[EdgeA(edge)], mirror[EdgeB(edge)])] = flags;
	}
	SelectAll(work, true);
	mesh = std::move(work);
	return true;
}

// ---- メッシュどうし ----

EditMesh TakeSelected(EditMesh& mesh)
{
	EditMesh taken = mesh;
	std::erase_if(taken.faces, [](const EditFace& face) { return !face.selected; });
	taken.wires.clear();
	taken.Compact(false);
	std::erase_if(mesh.faces, [](const EditFace& face) { return face.selected; });
	ClearSelection(mesh);
	mesh.Compact(false);
	return taken;
}

void Append(EditMesh& to, const EditMesh& source, const Mat4& transform)
{
	// シェイプを直している途中なら、どちらも基本の形に戻してから足す。
	const int active = to.active_shape;
	SetActiveShape(to, kNone);
	std::optional<EditMesh> resolved;
	if (source.active_shape != kNone)
	{
		resolved = source;
		SetActiveShape(*resolved, kNone);
	}
	const EditMesh& from = resolved ? *resolved : source;
	const auto first = static_cast<std::uint32_t>(to.vertices.size());
	std::vector<std::uint32_t> materials;
	for (const int material : from.materials)
	{
		const auto it = std::ranges::find(to.materials, material);
		materials.push_back(static_cast<std::uint32_t>(it - to.materials.begin()));
		if (it == to.materials.end())
		{
			to.materials.push_back(material);
		}
	}
	std::vector<std::size_t> shapes;
	for (const std::string& name : from.shape_names)
	{
		const auto it = std::ranges::find(to.shape_names, name);
		shapes.push_back(static_cast<std::size_t>(it - to.shape_names.begin()));
		if (it == to.shape_names.end())
		{
			to.shape_names.push_back(name);
		}
	}
	for (EditVertex& vertex : to.vertices)
	{
		if (!vertex.shapes.empty())
		{
			vertex.shapes.resize(to.shape_names.size());
		}
	}
	// 足す側の頂点も to の座標に直すので、骨の行列は to のものに合わせる。
	std::vector<int> bones;
	const Mat4 back = InverseAffine(transform);
	for (const EditBone& bone : from.bones)
	{
		const auto it = std::ranges::find(to.bones, bone.node, &EditBone::node);
		bones.push_back(static_cast<int>(it - to.bones.begin()));
		if (it == to.bones.end())
		{
			to.bones.push_back({bone.node, back * bone.inverse_bind});
		}
	}
	for (int set = 0; set < kMaxUvSets; ++set)
	{
		to.has_uv[set] = to.has_uv[set] || from.has_uv[set];
	}
	to.has_color = to.has_color || from.has_color;
	to.has_outline = to.has_outline || from.has_outline;

	for (EditVertex vertex : from.vertices)
	{
		vertex.position = TransformPoint(vertex.position, transform);
		for (auto& [bone, weight] : vertex.weights)
		{
			bone = bones[bone];
		}
		std::vector<Vec3> moved(vertex.shapes.empty() ? 0 : to.shape_names.size());
		for (std::size_t s = 0; s < vertex.shapes.size(); ++s)
		{
			moved[shapes[s]] = TransformDirection(vertex.shapes[s], transform);
		}
		vertex.shapes = std::move(moved);
		AddVertex(to, std::move(vertex));
	}
	// 裏返る変形なら、面の並びも逆にする。
	const Vec3 x = TransformDirection({1, 0, 0}, transform);
	const Vec3 y = TransformDirection({0, 1, 0}, transform);
	const Vec3 z = TransformDirection({0, 0, 1}, transform);
	const bool mirrored = Dot(Cross(x, y), z) < 0.0f;
	Mat4 rotation = transform;
	rotation.m[3] = {0, 0, 0, 1};
	const Mat4 inverse = InverseAffine(rotation);
	for (EditFace face : from.faces)
	{
		face.material = materials.empty() ? 0 : materials[face.material];
		for (EditCorner& corner : face.corners)
		{
			corner.vertex += first;
			// 法線は逆転置行列で動かす。
			const Vec3& n = corner.normal;
			const auto& m = inverse.m;
			corner.normal = Normalize({n.x * m[0][0] + n.y * m[0][1] + n.z * m[0][2],
			                           n.x * m[1][0] + n.y * m[1][1] + n.z * m[1][2],
			                           n.x * m[2][0] + n.y * m[2][1] + n.z * m[2][2]},
			                          n);
		}
		if (mirrored)
		{
			std::ranges::reverse(face.corners);
		}
		to.faces.push_back(std::move(face));
	}
	for (const auto& [edge, flags] : from.marks)
	{
		to.marks[MakeEdge(EdgeA(edge) + first, EdgeB(edge) + first)] = flags;
	}
	for (const EdgeKey edge : from.wires)
	{
		to.wires.insert(MakeEdge(EdgeA(edge) + first, EdgeB(edge) + first));
	}
	SetActiveShape(to, active);
}

}  // namespace dxe
