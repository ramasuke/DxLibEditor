#include "dxe/shape_keys.h"

#include <algorithm>
#include <format>
#include <map>

#include "nearest_vertex.h"

namespace dxe
{

std::string UniqueShapeName(const Mesh& mesh, const std::string& name)
{
	const auto taken = [&mesh](const std::string& candidate)
	{ return std::ranges::find(mesh.shapes, candidate, &Shape::name) != mesh.shapes.end(); };
	if (!taken(name))
	{
		return name;
	}
	for (int i = 2;; ++i)
	{
		std::string candidate = std::format("{}{}", name, i);
		if (!taken(candidate))
		{
			return candidate;
		}
	}
}

int AddShape(Mesh& mesh, const std::string& name)
{
	mesh.shapes.push_back({.name = UniqueShapeName(mesh, name)});
	return static_cast<int>(mesh.shapes.size()) - 1;
}

int AddShapeFromMix(Mesh& mesh, const std::string& name, std::span<const float> weights)
{
	std::map<std::uint32_t, ShapeDelta> sum;
	bool has_normals = false;
	for (std::size_t s = 0; s < std::min(weights.size(), mesh.shapes.size()); ++s)
	{
		if (weights[s] == 0.0f)
		{
			continue;
		}
		has_normals = has_normals || mesh.shapes[s].has_normals;
		for (const ShapeDelta& delta : mesh.shapes[s].deltas)
		{
			ShapeDelta& out = sum[delta.vertex];
			out.vertex = delta.vertex;
			out.position = out.position + delta.position * weights[s];
			out.normal = out.normal + delta.normal * weights[s];
		}
	}
	Shape shape{.name = UniqueShapeName(mesh, name), .has_normals = has_normals};
	for (const auto& [vertex, delta] : sum)
	{
		if (delta.position != Vec3{} || delta.normal != Vec3{})
		{
			shape.deltas.push_back(delta);
		}
	}
	mesh.shapes.push_back(std::move(shape));
	return static_cast<int>(mesh.shapes.size()) - 1;
}

int AddMirroredShape(Mesh& mesh, int shape, const std::string& name)
{
	const Shape& source = mesh.shapes[shape];
	std::vector<ShapeDelta> moves(mesh.positions.size());
	for (const ShapeDelta& delta : source.deltas)
	{
		moves[delta.vertex] = delta;
	}
	Vec3 low{1e30f, 1e30f, 1e30f};
	Vec3 high{-1e30f, -1e30f, -1e30f};
	for (const Vec3& p : mesh.positions)
	{
		low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
		high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
	}
	// 書き出しと読み込みで付く誤差は許す。
	const float tolerance = std::max(Length(high - low) * 1e-4f, 1e-5f);
	const NearestVertex nearest(mesh.positions);
	const auto flip = [](const Vec3& v) { return Vec3{-v.x, v.y, v.z}; };

	Shape made{.name = UniqueShapeName(mesh, name), .has_normals = source.has_normals};
	for (std::uint32_t v = 0; v < mesh.positions.size(); ++v)
	{
		const auto other = nearest.Find(flip(mesh.positions[v]));
		if (!other || Length(mesh.positions[*other] - flip(mesh.positions[v])) > tolerance)
		{
			continue;
		}
		const ShapeDelta& move = moves[*other];
		if (move.position != Vec3{} || move.normal != Vec3{})
		{
			made.deltas.push_back({v, flip(move.position), flip(move.normal)});
		}
	}
	mesh.shapes.push_back(std::move(made));
	return static_cast<int>(mesh.shapes.size()) - 1;
}

void DeleteShape(ModelDocument& document, int mesh, int shape)
{
	Mesh& target = document.meshes[mesh];
	target.shapes.erase(target.shapes.begin() + shape);
	for (Clip& clip : document.clips)
	{
		std::erase_if(clip.shape_tracks, [=](const ShapeTrack& track)
		              { return track.mesh == mesh && track.shape == shape; });
		for (ShapeTrack& track : clip.shape_tracks)
		{
			track.shape -= track.mesh == mesh && track.shape > shape ? 1 : 0;
		}
	}
}

bool MoveShape(ModelDocument& document, int mesh, int shape, int to)
{
	std::vector<Shape>& shapes = document.meshes[mesh].shapes;
	const auto count = static_cast<int>(shapes.size());
	if (shape < 0 || shape >= count || to < 0 || to >= count || shape == to)
	{
		return false;
	}
	std::vector<int> order(shapes.size());
	for (int i = 0; i < count; ++i)
	{
		order[i] = i;
	}
	order.erase(order.begin() + shape);
	order.insert(order.begin() + to, shape);
	// 古い番号から新しい番号へ。
	std::vector<int> moved(shapes.size());
	std::vector<Shape> sorted;
	for (int i = 0; i < count; ++i)
	{
		moved[order[i]] = i;
		sorted.push_back(std::move(shapes[order[i]]));
	}
	shapes = std::move(sorted);
	for (Clip& clip : document.clips)
	{
		for (ShapeTrack& track : clip.shape_tracks)
		{
			track.shape = track.mesh == mesh ? moved[track.shape] : track.shape;
		}
	}
	return true;
}

std::vector<std::pair<int, int>> Mv1ShapeOrder(const ModelDocument& document)
{
	std::vector<std::pair<int, int>> out;
	for (const int m : MeshesInFrameOrder(document))
	{
		const Mesh& mesh = document.meshes[m];
		if (mesh.triangle_count() == 0)
		{
			continue;
		}
		for (int s = 0; s < static_cast<int>(mesh.shapes.size()); ++s)
		{
			if (!mesh.shapes[s].deltas.empty())
			{
				out.emplace_back(m, s);
			}
		}
	}
	return out;
}

}  // namespace dxe
