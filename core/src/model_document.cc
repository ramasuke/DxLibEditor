#include "dxe/model_document.h"

#include <algorithm>
#include <format>
#include <functional>
#include <limits>

namespace dxe
{

std::size_t ModelDocument::triangle_count() const
{
	std::size_t count = 0;
	for (const Mesh& mesh : meshes)
	{
		count += mesh.triangle_count();
	}
	return count;
}

std::size_t ModelDocument::vertex_count() const
{
	std::size_t count = 0;
	for (const Mesh& mesh : meshes)
	{
		count += mesh.positions.size();
	}
	return count;
}

Result<void> CheckConsistency(const ModelDocument& document)
{
	const auto inside = [](int index, std::size_t count)
	{ return index >= 0 && static_cast<std::size_t>(index) < count; };
	const auto optional = [&inside](int index, std::size_t count)
	{ return index == kNone || inside(index, count); };

	const std::size_t nodes = document.nodes.size();
	for (std::size_t i = 0; i < nodes; ++i)
	{
		const int parent = document.nodes[i].parent;
		if (parent != kNone && !inside(parent, i))
		{
			return Error{"ノードの親の番号が正しくありません: " + document.nodes[i].name};
		}
	}
	for (const Material& material : document.materials)
	{
		const Toon& toon = material.toon;
		bool good = material.blend <= BlendMode::kMultiply &&
		            std::ranges::all_of(toon.blends, [](LayerBlend blend)
		                                { return blend <= LayerBlend::kAdd; });
		const auto found = [&](int texture) { return optional(texture, document.textures.size()); };
		good = good && std::ranges::all_of(material.textures, found) &&
		       std::ranges::all_of(toon.textures, found);
		if (!good)
		{
			return Error{"マテリアルの値が正しくありません: " + material.name};
		}
	}
	for (const Mesh& mesh : document.meshes)
	{
		const std::size_t corners = mesh.indices.size();
		const std::size_t triangles = mesh.triangle_count();
		const std::size_t vertices = mesh.positions.size();
		const auto same_or_empty = [](std::size_t size, std::size_t expected)
		{ return size == 0 || size == expected; };
		bool good = corners % 3 == 0 && inside(mesh.node, nodes) && !mesh.materials.empty() &&
		            same_or_empty(mesh.normals.size(), corners) &&
		            same_or_empty(mesh.colors.size(), corners) &&
		            same_or_empty(mesh.triangle_materials.size(), triangles) &&
		            same_or_empty(mesh.polygons.size(), triangles) &&
		            same_or_empty(mesh.outline_scales.size(), vertices);
		for (const std::vector<Vec2>& uvs : mesh.uvs)
		{
			good = good && same_or_empty(uvs.size(), corners);
		}
		good = good &&
		       std::ranges::all_of(mesh.indices, [&](std::uint32_t v) { return v < vertices; }) &&
		       std::ranges::all_of(mesh.materials, [&](int m)
		                           { return inside(m, document.materials.size()); }) &&
		       std::ranges::all_of(mesh.triangle_materials, [&](std::uint32_t slot)
		                           { return slot < mesh.materials.size(); }) &&
		       std::ranges::all_of(mesh.edge_marks, [&](const EdgeMark& mark)
		                           { return mark.a < mark.b && mark.b < vertices; });
		for (const SkinBone& bone : mesh.skin)
		{
			good = good && inside(bone.node, nodes) &&
			       std::ranges::all_of(bone.weights, [&](const VertexWeight& w)
			                           { return w.vertex < vertices; });
		}
		for (const Shape& shape : mesh.shapes)
		{
			good = good && std::ranges::all_of(shape.deltas, [&](const ShapeDelta& d)
			                                   { return d.vertex < vertices; });
		}
		if (!good)
		{
			return Error{"メッシュの番号が正しくありません: " + mesh.name};
		}
	}
	for (const Clip& clip : document.clips)
	{
		const bool good =
		    std::ranges::all_of(clip.tracks,
		                        [&](const NodeTrack& t) { return inside(t.node, nodes); }) &&
		    std::ranges::all_of(clip.shape_tracks,
		                        [&](const ShapeTrack& t)
		                        {
			                        return inside(t.mesh, document.meshes.size()) &&
			                               inside(t.shape, document.meshes[t.mesh].shapes.size());
		                        });
		if (!good)
		{
			return Error{"アニメーションの番号が正しくありません: " + clip.name};
		}
	}
	for (const RigidBody& body : document.rigid_bodies)
	{
		if (!optional(body.node, nodes) || body.shape > BodyShape::kCapsule ||
		    body.motion > BodyMotion::kPhysicsAligned)
		{
			return Error{"剛体の骨の番号が正しくありません: " + body.name};
		}
	}
	for (const Joint& joint : document.joints)
	{
		if (!optional(joint.body_a, document.rigid_bodies.size()) ||
		    !optional(joint.body_b, document.rigid_bodies.size()))
		{
			return Error{"ジョイントの剛体の番号が正しくありません: " + joint.name};
		}
	}
	return {};
}

std::vector<Mat4> ComputeWorldMatrices(const ModelDocument& document)
{
	std::vector<Mat4> world(document.nodes.size());
	for (std::size_t i = 0; i < document.nodes.size(); ++i)
	{
		const Node& node = document.nodes[i];
		const Mat4 local = ComposeTransform(node.translation, node.rotation, node.scale);
		world[i] = node.parent == kNone ? local : local * world[node.parent];
	}
	return world;
}

Bounds ComputeBounds(const ModelDocument& document)
{
	constexpr float kMax = std::numeric_limits<float>::max();
	Bounds bounds{{kMax, kMax, kMax}, {-kMax, -kMax, -kMax}, false};
	const auto add = [&bounds](const Vec3& p)
	{
		bounds.min = {std::min(bounds.min.x, p.x), std::min(bounds.min.y, p.y),
		              std::min(bounds.min.z, p.z)};
		bounds.max = {std::max(bounds.max.x, p.x), std::max(bounds.max.y, p.y),
		              std::max(bounds.max.z, p.z)};
		bounds.valid = true;
	};

	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	for (const Mesh& mesh : document.meshes)
	{
		if (mesh.skin.empty())
		{
			for (const Vec3& p : mesh.positions)
			{
				add(mesh.node == kNone ? p : TransformPoint(p, world[mesh.node]));
			}
			continue;
		}
		std::vector<Vec3> skinned(mesh.positions.size());
		std::vector<float> total(mesh.positions.size(), 0.0f);
		for (const SkinBone& bone : mesh.skin)
		{
			const Mat4 m = bone.inverse_bind * world[bone.node];
			for (const VertexWeight& w : bone.weights)
			{
				skinned[w.vertex] =
				    skinned[w.vertex] + TransformPoint(mesh.positions[w.vertex], m) * w.weight;
				total[w.vertex] += w.weight;
			}
		}
		for (std::size_t i = 0; i < skinned.size(); ++i)
		{
			if (total[i] > 0.0f)
			{
				add(skinned[i] * (1.0f / total[i]));
			}
			else
			{
				add(mesh.node == kNone ? mesh.positions[i]
				                       : TransformPoint(mesh.positions[i], world[mesh.node]));
			}
		}
	}
	if (!bounds.valid)
	{
		bounds.min = {};
		bounds.max = {};
	}
	return bounds;
}

std::string FormatSize(const Vec3& size)
{
	// 有効数字は 4 桁まで。大きな数が 1e+04 のような形にならないようにする。
	const auto number = [](float value)
	{ return value >= 1000.0f ? std::format("{:.0f}", value) : std::format("{:.4g}", value); };
	return number(size.x) + " x " + number(size.y) + " x " + number(size.z);
}

int CountVerticesOverBoneLimit(const Mesh& mesh, int max_bones)
{
	std::vector<int> count(mesh.positions.size(), 0);
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& w : bone.weights)
		{
			++count[w.vertex];
		}
	}
	return static_cast<int>(
	    std::ranges::count_if(count, [max_bones](int n) { return n > max_bones; }));
}

int LimitBonesPerVertex(Mesh& mesh, int max_bones)
{
	if (CountVerticesOverBoneLimit(mesh, max_bones) == 0)
	{
		return 0;
	}
	std::vector<std::vector<VertexWeight*>> by_vertex(mesh.positions.size());
	for (SkinBone& bone : mesh.skin)
	{
		for (VertexWeight& w : bone.weights)
		{
			by_vertex[w.vertex].push_back(&w);
		}
	}
	int reduced = 0;
	for (std::vector<VertexWeight*>& weights : by_vertex)
	{
		if (weights.size() <= static_cast<std::size_t>(max_bones))
		{
			continue;
		}
		++reduced;
		std::ranges::stable_sort(weights, std::greater{}, &VertexWeight::weight);
		float total = 0.0f;
		float kept = 0.0f;
		for (std::size_t i = 0; i < weights.size(); ++i)
		{
			total += weights[i]->weight;
			kept += i < static_cast<std::size_t>(max_bones) ? weights[i]->weight : 0.0f;
		}
		for (std::size_t i = 0; i < weights.size(); ++i)
		{
			weights[i]->weight =
			    i < static_cast<std::size_t>(max_bones) ? weights[i]->weight * total / kept : 0.0f;
		}
	}
	for (SkinBone& bone : mesh.skin)
	{
		std::erase_if(bone.weights, [](const VertexWeight& w) { return w.weight <= 0.0f; });
	}
	std::erase_if(mesh.skin, [](const SkinBone& bone) { return bone.weights.empty(); });
	return reduced;
}

void SortNodesDepthFirst(ModelDocument& document)
{
	const int count = static_cast<int>(document.nodes.size());
	std::vector<std::vector<int>> children(count);
	std::vector<int> stack;
	for (int i = count - 1; i >= 0; --i)
	{
		const int parent = document.nodes[i].parent;
		if (parent == kNone)
		{
			stack.push_back(i);
		}
		else
		{
			children[parent].push_back(i);
		}
	}

	std::vector<int> remap(count, kNone);
	std::vector<Node> sorted;
	sorted.reserve(count);
	while (!stack.empty())
	{
		const int old = stack.back();
		stack.pop_back();
		remap[old] = static_cast<int>(sorted.size());
		sorted.push_back(std::move(document.nodes[old]));
		// children は後ろの番号から入っているので、そのまま積むと若い番号が先に出る。
		stack.insert(stack.end(), children[old].begin(), children[old].end());
	}
	for (Node& node : sorted)
	{
		node.parent = node.parent == kNone ? kNone : remap[node.parent];
	}
	document.nodes = std::move(sorted);

	const auto fix = [&remap](int& node) { node = node == kNone ? kNone : remap[node]; };
	for (Mesh& mesh : document.meshes)
	{
		fix(mesh.node);
		for (SkinBone& bone : mesh.skin)
		{
			fix(bone.node);
		}
	}
	for (Clip& clip : document.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			fix(track.node);
		}
	}
	for (RigidBody& body : document.rigid_bodies)
	{
		fix(body.node);
	}
}

Texture AlphaImageOf(const Texture& texture)
{
	Texture out;
	const std::size_t slash = texture.alpha_source_path.find_last_of("/\\");
	out.name = slash == std::string::npos ? texture.alpha_source_path
	                                      : texture.alpha_source_path.substr(slash + 1);
	out.source_path = texture.alpha_source_path;
	out.file = texture.alpha_file;
	return out;
}

std::vector<int> MeshesInFrameOrder(const ModelDocument& document)
{
	std::vector<int> out(document.meshes.size());
	for (int i = 0; i < static_cast<int>(out.size()); ++i)
	{
		out[i] = i;
	}
	std::ranges::stable_sort(out, {}, [&document](int mesh) { return document.meshes[mesh].node; });
	return out;
}

}  // namespace dxe
