#include "dxe/edit_mesh.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace dxe
{

namespace
{

// 元の法線がこれより大きく違う所は、シャープな辺だったとみなす (約 1 度)。
constexpr float kSharpCosine = 0.9998f;

Vec2 Lerp(const Vec2& a, const Vec2& b, float t)
{
	return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
	return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
	        a.w + (b.w - a.w) * t};
}

// 三角形の並びから、多角形のまわりの角 (Mesh::indices の添字) を順にたどる。
// 1 つの輪にならないときは空を返す。
std::vector<std::uint32_t> TraceOutline(const Mesh& mesh,
                                        std::uint32_t first_triangle,
                                        std::uint32_t triangle_count)
{
	if (triangle_count == 1)
	{
		return {first_triangle * 3, first_triangle * 3 + 1, first_triangle * 3 + 2};
	}
	// 中の対角線は、逆向きの辺と打ち消し合う。
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> directed;
	for (std::uint32_t t = first_triangle; t < first_triangle + triangle_count; ++t)
	{
		for (std::uint32_t c = 0; c < 3; ++c)
		{
			const std::uint32_t from = t * 3 + c;
			const std::uint32_t to = t * 3 + (c + 1) % 3;
			const std::pair reversed{mesh.indices[to], mesh.indices[from]};
			if (directed.erase(reversed) == 0)
			{
				directed[{mesh.indices[from], mesh.indices[to]}] = from;
			}
		}
	}
	std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> next;
	for (const auto& [edge, corner] : directed)
	{
		if (!next.try_emplace(edge.first, edge.second, corner).second)
		{
			return {};
		}
	}
	std::vector<std::uint32_t> outline;
	const std::uint32_t start = mesh.indices[first_triangle * 3];
	auto it = next.find(start);
	for (std::size_t i = 0; i < next.size(); ++i)
	{
		if (it == next.end())
		{
			return {};
		}
		outline.push_back(it->second.second);
		it = next.find(it->second.first);
	}
	const bool closed = it != next.end() && it->first == start;
	return closed && outline.size() == triangle_count + 2 ? outline : std::vector<std::uint32_t>{};
}

// 元の法線の分かれ方から、シャープな辺を見つける。
void FindSharpEdges(EditMesh& mesh)
{
	const Topology topology(mesh);
	for (const auto& [edge, corners] : topology.edges)
	{
		if (corners.size() != 2)
		{
			continue;
		}
		const auto normal_at = [&mesh](const FaceCorner& fc, std::uint32_t vertex)
		{
			const std::vector<EditCorner>& list = mesh.faces[fc.face].corners;
			const EditCorner& first = list[fc.corner];
			return first.vertex == vertex ? first.normal
			                              : list[(fc.corner + 1) % list.size()].normal;
		};
		for (const std::uint32_t vertex : {EdgeA(edge), EdgeB(edge)})
		{
			if (Dot(normal_at(corners[0], vertex), normal_at(corners[1], vertex)) < kSharpCosine)
			{
				mesh.marks[edge].sharp = true;
			}
		}
	}
}

struct Flat
{
	float x = 0.0f;
	float y = 0.0f;
};

float Area2(const Flat& a, const Flat& b, const Flat& c)
{
	return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// 同じ頂点が続く角を 1 つにする。
void RemoveRepeatedCorners(std::vector<EditCorner>& corners)
{
	for (std::size_t i = 0; i < corners.size() && corners.size() > 1;)
	{
		if (corners[i].vertex == corners[(i + 1) % corners.size()].vertex)
		{
			corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(i));
		}
		else
		{
			++i;
		}
	}
}

}  // namespace

const EdgeFlags& EditMesh::flags(EdgeKey edge) const
{
	static const EdgeFlags kNothing;
	const auto it = marks.find(edge);
	return it == marks.end() ? kNothing : it->second;
}

void EditMesh::Compact(bool keep_loose)
{
	for (EditFace& face : faces)
	{
		RemoveRepeatedCorners(face.corners);
	}
	std::erase_if(faces, [](const EditFace& face) { return face.corners.size() < 3; });

	std::unordered_set<EdgeKey> used_edges;
	std::vector<bool> used(vertices.size(), keep_loose);
	for (const EditFace& face : faces)
	{
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const std::uint32_t a = face.corners[i].vertex;
			used[a] = true;
			used_edges.insert(MakeEdge(a, face.corners[(i + 1) % face.corners.size()].vertex));
		}
	}
	std::erase_if(wires,
	              [&](EdgeKey e) { return used_edges.contains(e) || EdgeA(e) == EdgeB(e); });
	for (const EdgeKey wire : wires)
	{
		used[EdgeA(wire)] = used[EdgeA(wire)] || keep_loose;
		used[EdgeB(wire)] = used[EdgeB(wire)] || keep_loose;
	}
	if (!keep_loose)
	{
		wires.clear();
	}

	std::vector<std::uint32_t> remap(vertices.size(), 0);
	std::uint32_t count = 0;
	for (std::size_t i = 0; i < vertices.size(); ++i)
	{
		if (used[i])
		{
			remap[i] = count;
			if (count != i)
			{
				vertices[count] = std::move(vertices[i]);
			}
			++count;
		}
	}
	vertices.resize(count);
	for (EditFace& face : faces)
	{
		for (EditCorner& corner : face.corners)
		{
			corner.vertex = remap[corner.vertex];
		}
	}
	const auto moved = [&remap](EdgeKey e) { return MakeEdge(remap[EdgeA(e)], remap[EdgeB(e)]); };
	std::unordered_set<EdgeKey> new_wires;
	std::unordered_set<EdgeKey> new_selected;
	std::unordered_map<EdgeKey, EdgeFlags> new_marks;
	for (const EdgeKey e : selected_edges)
	{
		if (used_edges.contains(e) || wires.contains(e))
		{
			new_selected.insert(moved(e));
		}
	}
	for (const EdgeKey e : wires)
	{
		new_wires.insert(moved(e));
	}
	for (const auto& [e, flag] : marks)
	{
		if (used_edges.contains(e) && !flag.empty())
		{
			new_marks[moved(e)] = flag;
		}
	}
	wires = std::move(new_wires);
	selected_edges = std::move(new_selected);
	marks = std::move(new_marks);
}

Topology::Topology(const EditMesh& mesh)
    : vertex_edges(mesh.vertices.size()), vertex_faces(mesh.vertices.size())
{
	edges.reserve(mesh.faces.size() * 2);
	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		const std::vector<EditCorner>& corners = mesh.faces[f].corners;
		for (std::uint32_t c = 0; c < corners.size(); ++c)
		{
			const std::uint32_t a = corners[c].vertex;
			const std::uint32_t b = corners[(c + 1) % corners.size()].vertex;
			edges[MakeEdge(a, b)].push_back({f, c});
			vertex_faces[a].push_back({f, c});
		}
	}
	for (const EdgeKey wire : mesh.wires)
	{
		edges.try_emplace(wire);
	}
	for (const auto& [edge, faces] : edges)
	{
		vertex_edges[EdgeA(edge)].push_back(edge);
		vertex_edges[EdgeB(edge)].push_back(edge);
	}
	// 並びを毎回同じにして、同じ操作の結果が変わらないようにする。
	for (std::vector<EdgeKey>& list : vertex_edges)
	{
		std::ranges::sort(list);
	}
}

EditMesh ToEditMesh(const Mesh& mesh)
{
	EditMesh out;
	out.name = mesh.name;
	out.node = mesh.node;
	out.materials = mesh.materials;
	out.has_color = !mesh.colors.empty();
	out.has_outline = !mesh.outline_scales.empty();
	for (int set = 0; set < kMaxUvSets; ++set)
	{
		out.has_uv[set] = !mesh.uvs[set].empty();
	}

	out.vertices.resize(mesh.positions.size());
	for (std::size_t i = 0; i < mesh.positions.size(); ++i)
	{
		out.vertices[i].position = mesh.positions[i];
		out.vertices[i].original = mesh.positions[i];
		out.vertices[i].outline = out.has_outline ? mesh.outline_scales[i] : 1.0f;
	}
	for (const SkinBone& bone : mesh.skin)
	{
		const auto index = static_cast<int>(out.bones.size());
		out.bones.push_back({bone.node, bone.inverse_bind});
		for (const VertexWeight& w : bone.weights)
		{
			out.vertices[w.vertex].weights.push_back({index, w.weight});
		}
	}
	for (std::size_t s = 0; s < mesh.shapes.size(); ++s)
	{
		out.shape_names.push_back(mesh.shapes[s].name);
		for (const ShapeDelta& delta : mesh.shapes[s].deltas)
		{
			std::vector<Vec3>& shapes = out.vertices[delta.vertex].shapes;
			shapes.resize(mesh.shapes.size());
			shapes[s] = delta.position;
		}
	}

	const auto corner_at = [&](std::uint32_t i)
	{
		EditCorner corner;
		corner.vertex = mesh.indices[i];
		corner.normal = mesh.normals.empty() ? Vec3{} : mesh.normals[i];
		for (int set = 0; set < kMaxUvSets; ++set)
		{
			corner.uv[set] = out.has_uv[set] ? mesh.uvs[set][i] : Vec2{};
		}
		corner.color = out.has_color ? mesh.colors[i] : Vec4{1, 1, 1, 1};
		return corner;
	};
	const auto material_of = [&mesh](std::uint32_t triangle)
	{ return mesh.triangle_materials.empty() ? 0u : mesh.triangle_materials[triangle]; };
	const auto triangles = static_cast<std::uint32_t>(mesh.triangle_count());
	for (std::uint32_t t = 0; t < triangles;)
	{
		std::uint32_t count = 1;
		while (!mesh.polygons.empty() && t + count < triangles &&
		       mesh.polygons[t + count] == mesh.polygons[t] &&
		       material_of(t + count) == material_of(t))
		{
			++count;
		}
		std::vector<std::uint32_t> outline = TraceOutline(mesh, t, count);
		if (outline.empty())
		{
			count = 1;
			outline = TraceOutline(mesh, t, 1);
		}
		EditFace face;
		face.material = material_of(t);
		face.has_original_normals = !mesh.normals.empty();
		for (const std::uint32_t i : outline)
		{
			face.corners.push_back(corner_at(i));
		}
		out.faces.push_back(std::move(face));
		t += count;
	}

	for (const EdgeMark& mark : mesh.edge_marks)
	{
		out.marks[MakeEdge(mark.a, mark.b)] = {mark.sharp, mark.seam};
	}
	if (mesh.edge_marks.empty() && !mesh.normals.empty())
	{
		FindSharpEdges(out);
	}
	return out;
}

Vec3 FaceNormal(const EditMesh& mesh, const EditFace& face)
{
	// 扇形に分けた三角形の外積を足す。平らでない多角形でも、平均の向きになる。
	Vec3 sum;
	const Vec3 origin = mesh.vertices[face.corners[0].vertex].position;
	for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
	{
		const Vec3 a = mesh.vertices[face.corners[i].vertex].position - origin;
		const Vec3 b = mesh.vertices[face.corners[i + 1].vertex].position - origin;
		// 頂点は右手系で反時計回りに並び、座標は左手系なので、外積の順が逆になる。
		sum = sum + Cross(b, a);
	}
	return Normalize(sum, {});
}

Vec3 FaceCenter(const EditMesh& mesh, const EditFace& face)
{
	Vec3 sum;
	for (const EditCorner& corner : face.corners)
	{
		sum = sum + mesh.vertices[corner.vertex].position;
	}
	return sum * (1.0f / static_cast<float>(face.corners.size()));
}

void RecalculateNormals(EditMesh& mesh)
{
	const Topology topology(mesh);
	std::vector<Vec3> face_normals(mesh.faces.size());
	std::vector<bool> changed(mesh.faces.size());
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		const EditFace& face = mesh.faces[f];
		face_normals[f] = FaceNormal(mesh, face);
		const auto has_moved = [&mesh](const EditCorner& c)
		{ return mesh.vertices[c.vertex].position != mesh.vertices[c.vertex].original; };
		changed[f] = !face.has_original_normals || std::ranges::any_of(face.corners, has_moved);
	}
	// 角の大きさで重みを付けて、面の分け方によらない向きにする。
	const auto corner_angle = [&mesh](const FaceCorner& fc)
	{
		const std::vector<EditCorner>& list = mesh.faces[fc.face].corners;
		const std::size_t n = list.size();
		const Vec3 p = mesh.vertices[list[fc.corner].vertex].position;
		const Vec3 a = Normalize(mesh.vertices[list[(fc.corner + 1) % n].vertex].position - p, {});
		const Vec3 b =
		    Normalize(mesh.vertices[list[(fc.corner + n - 1) % n].vertex].position - p, {});
		return std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f));
	};

	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		const std::vector<FaceCorner>& around = topology.vertex_faces[v];
		if (std::ranges::none_of(around,
		                         [&changed](const FaceCorner& fc) { return changed[fc.face]; }))
		{
			continue;
		}
		// シャープでない辺でつながった面を 1 つの組にして、組ごとに平均する。
		std::vector<bool> visited(around.size(), false);
		for (std::size_t start = 0; start < around.size(); ++start)
		{
			if (visited[start])
			{
				continue;
			}
			visited[start] = true;
			std::vector<std::size_t> group = {start};
			Vec3 sum;
			for (std::size_t g = 0; g < group.size(); ++g)
			{
				const FaceCorner& fc = around[group[g]];
				sum = sum + face_normals[fc.face] * corner_angle(fc);
				const std::vector<EditCorner>& list = mesh.faces[fc.face].corners;
				const std::size_t n = list.size();
				for (const std::uint32_t other :
				     {list[(fc.corner + 1) % n].vertex, list[(fc.corner + n - 1) % n].vertex})
				{
					const EdgeKey edge = MakeEdge(v, other);
					if (mesh.flags(edge).sharp)
					{
						continue;
					}
					for (const FaceCorner& next : topology.edges.at(edge))
					{
						for (std::size_t j = 0; j < around.size(); ++j)
						{
							if (around[j].face == next.face && !visited[j])
							{
								visited[j] = true;
								group.push_back(j);
							}
						}
					}
				}
			}
			for (const std::size_t i : group)
			{
				mesh.faces[around[i].face].corners[around[i].corner].normal =
				    Normalize(sum, face_normals[around[i].face]);
			}
		}
	}
	for (EditFace& face : mesh.faces)
	{
		face.has_original_normals = true;
	}
	for (EditVertex& vertex : mesh.vertices)
	{
		vertex.original = vertex.position;
	}
}

std::vector<std::array<std::uint32_t, 3>> Triangulate(const EditMesh& mesh, const EditFace& face)
{
	const auto count = static_cast<std::uint32_t>(face.corners.size());
	if (count == 3)
	{
		return {{0, 1, 2}};
	}
	const auto position = [&](std::uint32_t i)
	{ return mesh.vertices[face.corners[i].vertex].position; };
	const Vec3 normal = FaceNormal(mesh, face);
	const Vec3 side = std::abs(normal.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
	const Vec3 u = Normalize(Cross(side, normal), {1, 0, 0});
	const Vec3 w = Cross(normal, u);
	std::vector<Flat> flat(count);
	for (std::uint32_t i = 0; i < count; ++i)
	{
		const Vec3 p = position(i) - position(0);
		flat[i] = {Dot(p, u), Dot(p, w)};
	}
	float area = 0.0f;
	for (std::uint32_t i = 0; i < count; ++i)
	{
		const Flat& a = flat[i];
		const Flat& b = flat[(i + 1) % count];
		area += a.x * b.y - a.y * b.x;
	}
	const float sign = area < 0.0f ? -1.0f : 1.0f;
	if (count == 4)
	{
		// へこんだ角があればそこから、なければ短い対角線で分ける。
		const auto turn = [&](std::uint32_t i)
		{ return Area2(flat[(i + 3) % 4], flat[i], flat[(i + 1) % 4]) * sign; };
		const bool even = turn(0) <= 0.0f || turn(2) <= 0.0f;
		const bool odd = turn(1) <= 0.0f || turn(3) <= 0.0f;
		const bool split_even =
		    even != odd ? even
		                : Length(position(0) - position(2)) <= Length(position(1) - position(3));
		if (split_even)
		{
			return {{0, 1, 2}, {0, 2, 3}};
		}
		return {{0, 1, 3}, {1, 2, 3}};
	}

	// 耳を切り落としていく。
	std::vector<std::array<std::uint32_t, 3>> out;
	std::vector<std::uint32_t> left(count);
	for (std::uint32_t i = 0; i < count; ++i)
	{
		left[i] = i;
	}
	while (left.size() > 3)
	{
		const std::size_t n = left.size();
		std::size_t best = 0;
		float best_quality = -1.0f;
		for (std::size_t i = 0; i < n; ++i)
		{
			const std::uint32_t a = left[(i + n - 1) % n];
			const std::uint32_t b = left[i];
			const std::uint32_t c = left[(i + 1) % n];
			const float twice = Area2(flat[a], flat[b], flat[c]) * sign;
			if (twice <= 0.0f)
			{
				continue;
			}
			const auto is_inside = [&](std::uint32_t p)
			{
				// 穴とつないだ多角形では、同じ頂点が 2 度出てくる。
				const auto same = [&](std::uint32_t q)
				{ return face.corners[p].vertex == face.corners[q].vertex; };
				return !same(a) && !same(b) && !same(c) &&
				       Area2(flat[a], flat[b], flat[p]) * sign >= 0 &&
				       Area2(flat[b], flat[c], flat[p]) * sign >= 0 &&
				       Area2(flat[c], flat[a], flat[p]) * sign >= 0;
			};
			if (std::ranges::any_of(left, is_inside))
			{
				continue;
			}
			// 細長い三角形を後回しにする。
			const auto square = [&flat](std::uint32_t p, std::uint32_t q)
			{
				const float x = flat[p].x - flat[q].x;
				const float y = flat[p].y - flat[q].y;
				return x * x + y * y;
			};
			const float quality = twice / std::max({square(a, b), square(b, c), square(c, a)});
			if (quality > best_quality)
			{
				best_quality = quality;
				best = i;
			}
		}
		out.push_back({left[(best + n - 1) % n], left[best], left[(best + 1) % n]});
		left.erase(left.begin() + static_cast<std::ptrdiff_t>(best));
	}
	out.push_back({left[0], left[1], left[2]});
	return out;
}

namespace
{

// シェイプをかけた形の法線を求めて、元の形との差にする。
Shape MakeShape(const EditMesh& mesh, std::size_t index)
{
	EditMesh moved = mesh;
	for (EditVertex& vertex : moved.vertices)
	{
		if (!vertex.shapes.empty())
		{
			vertex.position = vertex.position + vertex.shapes[index];
		}
	}
	RecalculateNormals(moved);
	std::vector<Vec3> change(mesh.vertices.size());
	std::vector<float> count(mesh.vertices.size(), 0.0f);
	for (std::size_t f = 0; f < mesh.faces.size(); ++f)
	{
		for (std::size_t c = 0; c < mesh.faces[f].corners.size(); ++c)
		{
			const EditCorner& corner = mesh.faces[f].corners[c];
			change[corner.vertex] =
			    change[corner.vertex] + (moved.faces[f].corners[c].normal - corner.normal);
			count[corner.vertex] += 1.0f;
		}
	}
	Shape shape{.name = mesh.shape_names[index], .has_normals = true};
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		const std::vector<Vec3>& shapes = mesh.vertices[v].shapes;
		const Vec3 position = shapes.empty() ? Vec3{} : shapes[index];
		const Vec3 normal = change[v] * (1.0f / std::max(count[v], 1.0f));
		if (position != Vec3{} || Length(normal) > 1e-4f)
		{
			shape.deltas.push_back({v, position, normal});
		}
	}
	return shape;
}

}  // namespace

void SetActiveShape(EditMesh& mesh, int shape)
{
	const auto count = static_cast<int>(mesh.shape_names.size());
	shape = shape >= 0 && shape < count ? shape : kNone;
	if (shape == mesh.active_shape)
	{
		return;
	}
	if (mesh.active_shape != kNone)
	{
		const auto s = static_cast<std::size_t>(mesh.active_shape);
		for (EditVertex& vertex : mesh.vertices)
		{
			// 直している間に、シェイプを持たずに足された頂点は、基本の形でも同じ所に置く。
			if (vertex.shapes.size() > s)
			{
				const Vec3 basis = vertex.shapes[s];
				vertex.shapes[s] = vertex.position - basis;
				vertex.position = basis;
			}
		}
	}
	mesh.active_shape = shape;
	if (shape != kNone)
	{
		const auto s = static_cast<std::size_t>(shape);
		for (EditVertex& vertex : mesh.vertices)
		{
			vertex.shapes.resize(mesh.shape_names.size());
			const Vec3 basis = vertex.position;
			vertex.position = basis + vertex.shapes[s];
			vertex.shapes[s] = basis;
		}
	}
}

int AddEditShape(EditMesh& mesh, const std::string& name)
{
	mesh.shape_names.push_back(name);
	for (EditVertex& vertex : mesh.vertices)
	{
		if (!vertex.shapes.empty())
		{
			vertex.shapes.resize(mesh.shape_names.size());
		}
	}
	return static_cast<int>(mesh.shape_names.size()) - 1;
}

Mesh ToMesh(const EditMesh& source)
{
	EditMesh mesh = source;
	SetActiveShape(mesh, kNone);
	mesh.Compact(false);
	RecalculateNormals(mesh);

	Mesh out;
	out.name = mesh.name;
	out.node = mesh.node;
	out.materials = mesh.materials;
	for (const EditVertex& vertex : mesh.vertices)
	{
		out.positions.push_back(vertex.position);
		if (mesh.has_outline)
		{
			out.outline_scales.push_back(vertex.outline);
		}
	}
	for (std::size_t s = 0; s < mesh.shape_names.size(); ++s)
	{
		out.shapes.push_back(MakeShape(mesh, s));
	}

	for (std::uint32_t f = 0; f < mesh.faces.size(); ++f)
	{
		const EditFace& face = mesh.faces[f];
		for (const auto& triangle : Triangulate(mesh, face))
		{
			out.triangle_materials.push_back(face.material);
			out.polygons.push_back(f);
			for (const std::uint32_t i : triangle)
			{
				const EditCorner& corner = face.corners[i];
				out.indices.push_back(corner.vertex);
				out.normals.push_back(corner.normal);
				for (int set = 0; set < kMaxUvSets; ++set)
				{
					if (mesh.has_uv[set])
					{
						out.uvs[set].push_back(corner.uv[set]);
					}
				}
				if (mesh.has_color)
				{
					out.colors.push_back(corner.color);
				}
			}
		}
	}
	for (const auto& [edge, flag] : mesh.marks)
	{
		out.edge_marks.push_back({EdgeA(edge), EdgeB(edge), flag.sharp, flag.seam});
	}
	std::ranges::sort(out.edge_marks, {},
	                  [](const EdgeMark& mark) { return MakeEdge(mark.a, mark.b); });

	for (const EditBone& bone : mesh.bones)
	{
		out.skin.push_back({bone.node, bone.inverse_bind, {}});
	}
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		for (const auto& [bone, weight] : mesh.vertices[v].weights)
		{
			if (weight > 0.0f)
			{
				out.skin[bone].weights.push_back({v, weight});
			}
		}
	}
	return out;
}

EditVertex Mix(const EditVertex& a, const EditVertex& b, float t)
{
	EditVertex out;
	out.position = Lerp(a.position, b.position, t);
	out.original = out.position;
	out.outline = a.outline + (b.outline - a.outline) * t;
	std::map<int, float> weights;
	for (const auto& [bone, weight] : a.weights)
	{
		weights[bone] += weight * (1.0f - t);
	}
	for (const auto& [bone, weight] : b.weights)
	{
		weights[bone] += weight * t;
	}
	for (const auto& [bone, weight] : weights)
	{
		if (weight > 0.0f)
		{
			out.weights.push_back({bone, weight});
		}
	}
	out.shapes.resize(std::max(a.shapes.size(), b.shapes.size()));
	for (std::size_t i = 0; i < out.shapes.size(); ++i)
	{
		out.shapes[i] = Lerp(a.shapes.empty() ? Vec3{} : a.shapes[i],
		                     b.shapes.empty() ? Vec3{} : b.shapes[i], t);
	}
	return out;
}

EditCorner Mix(const EditCorner& a, const EditCorner& b, float t)
{
	EditCorner out;
	out.vertex = a.vertex;
	out.normal = Normalize(Lerp(a.normal, b.normal, t), a.normal);
	for (int set = 0; set < kMaxUvSets; ++set)
	{
		out.uv[set] = Lerp(a.uv[set], b.uv[set], t);
	}
	out.color = Lerp(a.color, b.color, t);
	return out;
}

void FlushSelection(EditMesh& mesh, SelectMode mode)
{
	if (mode != SelectMode::kVertex)
	{
		for (EditVertex& vertex : mesh.vertices)
		{
			vertex.selected = false;
		}
	}
	if (mode != SelectMode::kEdge)
	{
		mesh.selected_edges.clear();
	}
	if (mode == SelectMode::kFace)
	{
		for (const EditFace& face : mesh.faces)
		{
			for (std::size_t i = 0; face.selected && i < face.corners.size(); ++i)
			{
				const std::uint32_t a = face.corners[i].vertex;
				mesh.vertices[a].selected = true;
				mesh.selected_edges.insert(
				    MakeEdge(a, face.corners[(i + 1) % face.corners.size()].vertex));
			}
		}
		return;
	}
	if (mode == SelectMode::kEdge)
	{
		for (const EdgeKey edge : mesh.selected_edges)
		{
			mesh.vertices[EdgeA(edge)].selected = true;
			mesh.vertices[EdgeB(edge)].selected = true;
		}
	}
	else
	{
		for (const EdgeKey wire : mesh.wires)
		{
			if (mesh.vertices[EdgeA(wire)].selected && mesh.vertices[EdgeB(wire)].selected)
			{
				mesh.selected_edges.insert(wire);
			}
		}
	}
	for (EditFace& face : mesh.faces)
	{
		face.selected = true;
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const std::uint32_t a = face.corners[i].vertex;
			const std::uint32_t b = face.corners[(i + 1) % face.corners.size()].vertex;
			if (mode == SelectMode::kVertex && mesh.vertices[a].selected &&
			    mesh.vertices[b].selected)
			{
				mesh.selected_edges.insert(MakeEdge(a, b));
			}
			face.selected = face.selected && mesh.selected_edges.contains(MakeEdge(a, b));
		}
	}
}

void SelectAll(EditMesh& mesh, bool selected)
{
	for (EditVertex& vertex : mesh.vertices)
	{
		vertex.selected = selected && !vertex.hidden;
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

bool HasSelection(const EditMesh& mesh)
{
	return std::ranges::any_of(mesh.vertices, &EditVertex::selected);
}

}  // namespace dxe
