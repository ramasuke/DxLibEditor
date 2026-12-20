#include "dxe/brush.h"

#include <algorithm>
#include <array>
#include <map>

namespace dxe
{

namespace
{

struct Touched
{
	std::uint32_t vertex = 0;
	float amount = 0.0f;
};

std::vector<Touched> VerticesUnder(const EditMesh& mesh, const BrushTip& tip)
{
	std::vector<Touched> out;
	for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
	{
		const EditVertex& vertex = mesh.vertices[v];
		const float falloff = BrushFalloff(Length(vertex.position - tip.center), tip.radius);
		if (falloff > 0.0f && !vertex.hidden && (!tip.selected_only || vertex.selected))
		{
			out.push_back({v, falloff});
		}
	}
	return out;
}

Vec3 VertexNormal(const EditMesh& mesh, const Topology& topology, std::uint32_t v)
{
	Vec3 sum;
	for (const FaceCorner& fc : topology.vertex_faces[v])
	{
		sum = sum + FaceNormal(mesh, mesh.faces[fc.face]);
	}
	return Normalize(sum, {});
}

std::uint32_t Other(EdgeKey edge, std::uint32_t v) { return EdgeA(edge) == v ? EdgeB(edge) : EdgeA(edge); }

}  // namespace

const char* SculptName(SculptKind kind)
{
	constexpr std::array<const char*, kSculptKindCount> kNames = {
	    "盛る", "つかむ", "なめらか", "ふくらませる", "平らにする", "つまむ", "溝をつける"};
	return kNames[static_cast<std::size_t>(kind)];
}

float BrushFalloff(float distance, float radius)
{
	if (distance >= radius || radius <= 0.0f)
	{
		return 0.0f;
	}
	const float t = 1.0f - distance / radius;
	return t * t * (3.0f - 2.0f * t);
}

void Sculpt(EditMesh& mesh,
            const Topology& topology,
            SculptKind kind,
            const BrushTip& tip,
            const Vec3& drag)
{
	const std::vector<Touched> touched = VerticesUnder(mesh, tip);
	if (touched.empty())
	{
		return;
	}
	const float sign = tip.invert ? -1.0f : 1.0f;
	// 1 回で動かす長さは、ブラシの大きさに合わせる。
	const float step = tip.radius * tip.strength * 0.1f;
	Vec3 normal;
	Vec3 center;
	float total = 0.0f;
	for (const Touched& t : touched)
	{
		normal = normal + VertexNormal(mesh, topology, t.vertex) * t.amount;
		center = center + mesh.vertices[t.vertex].position * t.amount;
		total += t.amount;
	}
	normal = Normalize(normal);
	center = center * (1.0f / total);

	std::vector<Vec3> moved;
	for (const Touched& t : touched)
	{
		const Vec3 p = mesh.vertices[t.vertex].position;
		Vec3 offset;
		switch (kind)
		{
			case SculptKind::kDraw:
				offset = normal * (step * sign * t.amount);
				break;
			case SculptKind::kGrab:
				offset = drag * t.amount;
				break;
			case SculptKind::kInflate:
				offset = VertexNormal(mesh, topology, t.vertex) * (step * sign * t.amount);
				break;
			case SculptKind::kFlatten:
				offset = normal * (-Dot(p - center, normal) * tip.strength * sign * t.amount);
				break;
			case SculptKind::kPinch:
			case SculptKind::kCrease:
			{
				const Vec3 to_center = tip.center - p;
				const Vec3 across = to_center - normal * Dot(to_center, normal);
				offset = across * (tip.strength * 0.25f * sign * t.amount);
				if (kind == SculptKind::kCrease)
				{
					// 中心に寄せながら、へこませる。
					offset = across * (tip.strength * 0.25f * t.amount) -
					         normal * (step * sign * t.amount * t.amount);
				}
				break;
			}
			case SculptKind::kSmooth:
			{
				Vec3 sum;
				const std::vector<EdgeKey>& edges = topology.vertex_edges[t.vertex];
				for (const EdgeKey edge : edges)
				{
					sum = sum + mesh.vertices[Other(edge, t.vertex)].position;
				}
				if (!edges.empty())
				{
					offset = (sum * (1.0f / static_cast<float>(edges.size())) - p) *
					         (tip.strength * t.amount);
				}
				break;
			}
		}
		moved.push_back(p + offset);
	}
	for (std::size_t i = 0; i < touched.size(); ++i)
	{
		mesh.vertices[touched[i].vertex].position = moved[i];
	}
}

void PaintColor(EditMesh& mesh, const BrushTip& tip, const Vec4& color)
{
	std::vector<float> amount(mesh.vertices.size(), 0.0f);
	for (const Touched& t : VerticesUnder(mesh, tip))
	{
		amount[t.vertex] = t.amount * tip.strength;
	}
	mesh.has_color = true;
	for (EditFace& face : mesh.faces)
	{
		if (tip.selected_only && !face.selected)
		{
			continue;
		}
		for (EditCorner& corner : face.corners)
		{
			const float t = amount[corner.vertex];
			Vec4& c = corner.color;
			c = {c.x + (color.x - c.x) * t, c.y + (color.y - c.y) * t, c.z + (color.z - c.z) * t,
			     c.w + (color.w - c.w) * t};
		}
	}
}

float WeightOf(const EditVertex& vertex, int bone)
{
	for (const auto& [index, weight] : vertex.weights)
	{
		if (index == bone)
		{
			return weight;
		}
	}
	return 0.0f;
}

void NormalizeWeights(EditVertex& vertex)
{
	float total = 0.0f;
	for (const auto& [bone, weight] : vertex.weights)
	{
		total += weight;
	}
	for (auto& [bone, weight] : vertex.weights)
	{
		weight = total > 0.0f ? weight / total : 0.0f;
	}
	std::erase_if(vertex.weights, [](const auto& w) { return w.second <= 1e-5f; });
}

void SetWeight(EditVertex& vertex, int bone, float weight)
{
	weight = std::clamp(weight, 0.0f, 1.0f);
	float others = 0.0f;
	for (const auto& [index, value] : vertex.weights)
	{
		others += index == bone ? 0.0f : value;
	}
	if (others <= 0.0f)
	{
		// ほかに骨が無いので、減らしても動くものが無くならないようにする。
		if (weight > 0.0f)
		{
			vertex.weights = {{bone, 1.0f}};
		}
		return;
	}
	bool found = false;
	for (auto& [index, value] : vertex.weights)
	{
		found = found || index == bone;
		value = index == bone ? weight : value * (1.0f - weight) / others;
	}
	if (!found)
	{
		vertex.weights.push_back({bone, weight});
	}
	std::erase_if(vertex.weights, [](const auto& w) { return w.second <= 1e-5f; });
}

void PaintWeight(EditMesh& mesh,
                 const Topology& topology,
                 WeightBrush kind,
                 const BrushTip& tip,
                 int bone,
                 float value)
{
	std::vector<std::pair<std::uint32_t, float>> next;
	std::map<std::uint32_t, std::vector<std::pair<int, float>>> smoothed;
	for (const Touched& t : VerticesUnder(mesh, tip))
	{
		const float now = WeightOf(mesh.vertices[t.vertex], bone);
		const float amount = t.amount * tip.strength;
		switch (kind)
		{
			case WeightBrush::kAdd:
				next.push_back({t.vertex, now + amount * (tip.invert ? -1.0f : 1.0f)});
				break;
			case WeightBrush::kSubtract:
				next.push_back({t.vertex, now - amount * (tip.invert ? -1.0f : 1.0f)});
				break;
			case WeightBrush::kSet:
				next.push_back({t.vertex, now + (value - now) * amount});
				break;
			case WeightBrush::kSmooth:
			{
				// まわりの平均に近づける。合計を保つために、全部の骨をまとめてならす。
				std::map<int, float> average;
				const std::vector<EdgeKey>& edges = topology.vertex_edges[t.vertex];
				for (const EdgeKey edge : edges)
				{
					for (const auto& [b, w] : mesh.vertices[Other(edge, t.vertex)].weights)
					{
						average[b] += w * amount / static_cast<float>(edges.size());
					}
				}
				for (const auto& [b, w] : mesh.vertices[t.vertex].weights)
				{
					average[b] += w * (edges.empty() ? 1.0f : 1.0f - amount);
				}
				smoothed[t.vertex] = {average.begin(), average.end()};
				break;
			}
		}
	}
	for (const auto& [vertex, weight] : next)
	{
		SetWeight(mesh.vertices[vertex], bone, weight);
	}
	for (auto& [vertex, weights] : smoothed)
	{
		mesh.vertices[vertex].weights = std::move(weights);
		NormalizeWeights(mesh.vertices[vertex]);
	}
}

}  // namespace dxe
