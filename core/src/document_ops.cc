#include "dxe/document_ops.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <set>

#include "dxe/mesh_ops.h"

namespace dxe
{

namespace
{

int Count(const ModelDocument& document) { return static_cast<int>(document.nodes.size()); }

bool IsAncestor(const ModelDocument& document, int ancestor, int node)
{
	while (node != kNone)
	{
		if (node == ancestor)
		{
			return true;
		}
		node = document.nodes[node].parent;
	}
	return false;
}

void SetLocal(Node& node, const Mat4& local)
{
	const Transform transform = Decompose(local);
	node.translation = transform.translation;
	node.rotation = transform.rotation;
	node.scale = transform.scale;
}

// 並べ替えのあとでも見つけられるように、目印の名前を付けて並べ直す。
std::vector<int> SortKeeping(ModelDocument& document, const std::vector<int>& watched)
{
	std::vector<std::string> names;
	for (std::size_t i = 0; i < watched.size(); ++i)
	{
		std::string mark = "\x01" + std::to_string(i);
		std::swap(document.nodes[watched[i]].name, mark);
		names.push_back(std::move(mark));
	}
	SortNodesDepthFirst(document);
	std::vector<int> out(watched.size(), kNone);
	for (int i = 0; i < Count(document); ++i)
	{
		std::string& name = document.nodes[i].name;
		if (name.starts_with('\x01'))
		{
			const auto index = static_cast<std::size_t>(std::stoi(name.substr(1)));
			out[index] = i;
			name = names[index];
		}
	}
	return out;
}

// 番号の振り直し。消すものは kNone。
void RemapBodies(ModelDocument& document, const std::vector<int>& remap)
{
	for (Joint& joint : document.joints)
	{
		joint.body_a = joint.body_a == kNone ? kNone : remap[joint.body_a];
		joint.body_b = joint.body_b == kNone ? kNone : remap[joint.body_b];
	}
	std::erase_if(document.joints,
	              [](const Joint& j) { return j.body_a == kNone || j.body_b == kNone; });
}

}  // namespace

std::string UniqueTextureName(const ModelDocument& document, const std::string& name)
{
	const auto taken = [&document](const std::string& candidate)
	{
		return std::ranges::find(document.textures, candidate, &Texture::name) !=
		       document.textures.end();
	};
	std::string out = name;
	for (int n = 2; taken(out); ++n)
	{
		out = name + "_" + std::to_string(n);
	}
	return out;
}

std::string UniqueNodeName(const ModelDocument& document, const std::string& name)
{
	const auto taken = [&document](const std::string& candidate)
	{ return std::ranges::find(document.nodes, candidate, &Node::name) != document.nodes.end(); };
	if (!taken(name))
	{
		return name;
	}
	// 「箱.001」を複製したら「箱.002」になるようにする。
	std::string stem = name;
	const std::size_t dot = name.find_last_of('.');
	if (dot != std::string::npos && dot + 4 == name.size() &&
	    name.find_first_not_of("0123456789", dot + 1) == std::string::npos)
	{
		stem = name.substr(0, dot);
	}
	for (int i = 1;; ++i)
	{
		std::string candidate = std::format("{}.{:03}", stem, i);
		if (!taken(candidate))
		{
			return candidate;
		}
	}
}

int EnsureMaterial(ModelDocument& document)
{
	if (document.materials.empty())
	{
		Material material;
		material.name = "Material";
		material.diffuse = {0.8f, 0.8f, 0.8f, 1.0f};
		material.ambient = {0.4f, 0.4f, 0.4f, 0.0f};
		document.materials.push_back(std::move(material));
	}
	return 0;
}

int AddNode(ModelDocument& document, const std::string& name, int parent, const Vec3& world)
{
	Node node;
	node.name = UniqueNodeName(document, name);
	node.parent = parent;
	node.translation =
	    parent == kNone
	        ? world
	        : TransformPoint(world, InverseAffine(ComputeWorldMatrices(document)[parent]));
	document.nodes.push_back(std::move(node));
	return SortKeeping(document, {Count(document) - 1})[0];
}

int AddMeshObject(ModelDocument& document, const EditMesh& mesh, const Vec3& position)
{
	const std::string name = UniqueNodeName(document, mesh.name);
	Mesh made = ToMesh(mesh);
	made.name = name;
	made.node = AddNode(document, name, kNone, position);
	document.meshes.push_back(std::move(made));
	return static_cast<int>(document.meshes.size()) - 1;
}

void DeleteMesh(ModelDocument& document, int mesh)
{
	document.meshes.erase(document.meshes.begin() + mesh);
	for (Clip& clip : document.clips)
	{
		std::erase_if(clip.shape_tracks, [mesh](const ShapeTrack& t) { return t.mesh == mesh; });
		for (ShapeTrack& track : clip.shape_tracks)
		{
			track.mesh -= track.mesh > mesh ? 1 : 0;
		}
	}
}

void DeleteNodes(ModelDocument& document, const std::vector<int>& nodes, bool with_children)
{
	std::vector<bool> removed(document.nodes.size(), false);
	for (const int node : nodes)
	{
		removed[node] = true;
	}
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	for (int i = 0; i < Count(document); ++i)
	{
		Node& node = document.nodes[i];
		if (with_children && node.parent != kNone && removed[node.parent])
		{
			removed[i] = true;
		}
		if (removed[i] || node.parent == kNone || !removed[node.parent])
		{
			continue;
		}
		int parent = node.parent;
		while (parent != kNone && removed[parent])
		{
			parent = document.nodes[parent].parent;
		}
		SetLocal(node, parent == kNone ? world[i] : world[i] * InverseAffine(world[parent]));
		node.parent = parent;
	}

	for (int m = static_cast<int>(document.meshes.size()) - 1; m >= 0; --m)
	{
		if (removed[document.meshes[m].node])
		{
			DeleteMesh(document, m);
		}
	}
	// 消した骨のウェイトは、残っている一番近い親に渡す。
	for (Mesh& mesh : document.meshes)
	{
		std::vector<SkinBone> kept;
		std::vector<SkinBone> orphans;
		for (SkinBone& bone : mesh.skin)
		{
			(removed[bone.node] ? orphans : kept).push_back(std::move(bone));
		}
		for (const SkinBone& orphan : orphans)
		{
			int parent = document.nodes[orphan.node].parent;
			while (parent != kNone && removed[parent])
			{
				parent = document.nodes[parent].parent;
			}
			if (parent == kNone)
			{
				continue;
			}
			auto it = std::ranges::find(kept, parent, &SkinBone::node);
			if (it == kept.end())
			{
				const Mat4 bind =
				    orphan.inverse_bind * world[orphan.node] * InverseAffine(world[parent]);
				kept.push_back({parent, bind, {}});
				it = std::prev(kept.end());
			}
			for (const VertexWeight& w : orphan.weights)
			{
				const auto same = std::ranges::find(it->weights, w.vertex, &VertexWeight::vertex);
				if (same == it->weights.end())
				{
					it->weights.push_back(w);
				}
				else
				{
					same->weight += w.weight;
				}
			}
		}
		mesh.skin = std::move(kept);
	}
	for (Clip& clip : document.clips)
	{
		std::erase_if(clip.tracks, [&removed](const NodeTrack& t) { return removed[t.node]; });
	}
	std::vector<int> bodies;
	int body_count = 0;
	for (const RigidBody& body : document.rigid_bodies)
	{
		bodies.push_back(body.node != kNone && removed[body.node] ? kNone : body_count++);
	}
	RemapBodies(document, bodies);
	std::erase_if(document.rigid_bodies, [&removed](const RigidBody& body)
	              { return body.node != kNone && removed[body.node]; });

	std::vector<int> remap(document.nodes.size(), kNone);
	std::vector<Node> left;
	for (std::size_t i = 0; i < removed.size(); ++i)
	{
		if (!removed[i])
		{
			remap[i] = static_cast<int>(left.size());
			left.push_back(std::move(document.nodes[i]));
		}
	}
	document.nodes = std::move(left);
	const auto fix = [&remap](int& node) { node = node == kNone ? kNone : remap[node]; };
	for (Node& node : document.nodes)
	{
		fix(node.parent);
	}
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
	SortNodesDepthFirst(document);
}

std::vector<int> DuplicateNodes(ModelDocument& document, const std::vector<int>& nodes)
{
	std::vector<int> copy_of(document.nodes.size(), kNone);
	std::vector<int> made;
	std::vector<int> sorted = nodes;
	std::ranges::sort(sorted);
	for (const int node : sorted)
	{
		Node copy = document.nodes[node];
		copy.name = UniqueNodeName(document, copy.name);
		// 親も一緒に複製しているなら、複製した方につなぐ。
		if (copy.parent != kNone && copy_of[copy.parent] != kNone)
		{
			copy.parent = copy_of[copy.parent];
		}
		copy_of[node] = Count(document);
		made.push_back(copy_of[node]);
		document.nodes.push_back(std::move(copy));
	}
	const std::size_t meshes = document.meshes.size();
	for (std::size_t m = 0; m < meshes; ++m)
	{
		if (copy_of[document.meshes[m].node] == kNone)
		{
			continue;
		}
		Mesh copy = document.meshes[m];
		copy.node = copy_of[copy.node];
		copy.name = document.nodes[copy.node].name;
		for (SkinBone& bone : copy.skin)
		{
			bone.node = copy_of[bone.node] == kNone ? bone.node : copy_of[bone.node];
		}
		document.meshes.push_back(std::move(copy));
	}
	for (Clip& clip : document.clips)
	{
		const std::size_t tracks = clip.tracks.size();
		for (std::size_t t = 0; t < tracks; ++t)
		{
			if (copy_of[clip.tracks[t].node] != kNone)
			{
				NodeTrack copy = clip.tracks[t];
				copy.node = copy_of[copy.node];
				clip.tracks.push_back(std::move(copy));
			}
		}
	}
	return SortKeeping(document, made);
}

Mat4 MeshToWorld(const ModelDocument& document, const Mesh& mesh)
{
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	if (mesh.skin.empty())
	{
		return world[mesh.node];
	}
	return mesh.skin[0].inverse_bind * world[mesh.skin[0].node];
}

bool JoinMeshes(ModelDocument& document, std::vector<int> meshes, int target)
{
	std::erase(meshes, target);
	if (meshes.empty())
	{
		return false;
	}
	EditMesh joined = ToEditMesh(document.meshes[target]);
	const Mat4 to_target = InverseAffine(MeshToWorld(document, document.meshes[target]));
	const bool skinned = !joined.bones.empty();
	std::ranges::sort(meshes);
	for (const int index : meshes)
	{
		const Mesh& source = document.meshes[index];
		const Mat4 world = MeshToWorld(document, source);
		EditMesh edit = ToEditMesh(source);
		if (edit.bones.empty() && skinned)
		{
			// 片方だけに骨があるときは、もう片方を元のノードに付けて動かす。
			const std::vector<Mat4> matrices = ComputeWorldMatrices(document);
			edit.bones.push_back({source.node, {}});
			for (EditVertex& vertex : edit.vertices)
			{
				vertex.weights = {{0, 1.0f}};
			}
		}
		Append(joined, edit, world * to_target);
	}
	const std::string name = document.meshes[target].name;
	std::vector<int> nodes;
	for (const int index : meshes)
	{
		nodes.push_back(document.meshes[index].node);
	}
	Mesh made = ToMesh(joined);
	made.name = name;
	document.meshes[target] = std::move(made);
	for (auto it = meshes.rbegin(); it != meshes.rend(); ++it)
	{
		DeleteMesh(document, *it);
	}
	// 中身の無くなったノードは消す。骨や親として使っているものは残す。
	std::erase_if(nodes,
	              [&document](int node)
	              {
		              const auto is_parent = [node](const Node& n) { return n.parent == node; };
		              const auto uses = [node](const Mesh& mesh)
		              {
			              return mesh.node == node ||
			                     std::ranges::any_of(mesh.skin, [node](const SkinBone& bone)
			                                         { return bone.node == node; });
		              };
		              return std::ranges::any_of(document.nodes, is_parent) ||
		                     std::ranges::any_of(document.meshes, uses);
	              });
	DeleteNodes(document, nodes, false);
	return true;
}

bool SetParent(ModelDocument& document, int node, int parent)
{
	if (document.nodes[node].parent == parent || (parent != kNone && IsAncestor(document, node, parent)))
	{
		return false;
	}
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	SetLocal(document.nodes[node],
	         parent == kNone ? world[node] : world[node] * InverseAffine(world[parent]));
	document.nodes[node].parent = parent;
	SortNodesDepthFirst(document);
	return true;
}

void TransformNodes(ModelDocument& document, const std::vector<int>& nodes, const Mat4& delta)
{
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const std::set<int> chosen(nodes.begin(), nodes.end());
	for (const int node : nodes)
	{
		bool parent_moves = false;
		for (int p = document.nodes[node].parent; p != kNone; p = document.nodes[p].parent)
		{
			parent_moves = parent_moves || chosen.contains(p);
		}
		if (!parent_moves)
		{
			const int parent = document.nodes[node].parent;
			const Mat4 moved = world[node] * delta;
			SetLocal(document.nodes[node],
			         parent == kNone ? moved : moved * InverseAffine(world[parent]));
		}
		for (Mesh& mesh : document.meshes)
		{
			if (mesh.node != node || mesh.skin.empty())
			{
				continue;
			}
			// 骨も一緒に動かすときは、形は骨に付いて動く。
			const bool bones_move = std::ranges::any_of(
			    mesh.skin,
			    [&](const SkinBone& bone)
			    {
				    return std::ranges::any_of(
				        nodes, [&](int moving) { return IsAncestor(document, moving, bone.node); });
			    });
			if (bones_move)
			{
				continue;
			}
			const Mat4 to_world = mesh.skin[0].inverse_bind * world[mesh.skin[0].node];
			EditMesh edit;
			Append(edit, ToEditMesh(mesh), to_world * delta * InverseAffine(to_world));
			edit.name = mesh.name;
			edit.node = mesh.node;
			// Append は骨の行列も動かすので、元のものに戻す。
			for (std::size_t i = 0; i < edit.bones.size(); ++i)
			{
				edit.bones[i].inverse_bind = mesh.skin[i].inverse_bind;
			}
			mesh = ToMesh(edit);
		}
	}
}

bool ApplyNodeTransform(ModelDocument& document, int node)
{
	Node& target = document.nodes[node];
	if (target.rotation == Quat{} && target.scale == Vec3{1, 1, 1})
	{
		return false;
	}
	const Mat4 baked = ComposeTransform({}, target.rotation, target.scale);
	for (Mesh& mesh : document.meshes)
	{
		if (mesh.node == node && mesh.skin.empty())
		{
			EditMesh edit;
			Append(edit, ToEditMesh(mesh), baked);
			edit.name = mesh.name;
			edit.node = mesh.node;
			mesh = ToMesh(edit);
		}
		for (SkinBone& bone : mesh.skin)
		{
			if (bone.node == node)
			{
				bone.inverse_bind = bone.inverse_bind * baked;
			}
		}
	}
	for (Node& child : document.nodes)
	{
		if (child.parent == node)
		{
			SetLocal(child, ComposeTransform(child.translation, child.rotation, child.scale) * baked);
		}
	}
	target.rotation = {};
	target.scale = {1, 1, 1};
	return true;
}

void AppendDocument(ModelDocument& document, const ModelDocument& other)
{
	const int nodes = Count(document);
	const auto meshes = static_cast<int>(document.meshes.size());
	const auto materials = static_cast<int>(document.materials.size());
	const auto textures = static_cast<int>(document.textures.size());
	const auto bodies = static_cast<int>(document.rigid_bodies.size());
	const auto shift = [](int& index, int by) { index += index == kNone ? 0 : by; };
	for (Node node : other.nodes)
	{
		shift(node.parent, nodes);
		node.name = UniqueNodeName(document, node.name);
		document.nodes.push_back(std::move(node));
	}
	document.textures.insert(document.textures.end(), other.textures.begin(), other.textures.end());
	for (Material material : other.materials)
	{
		for (int& texture : material.textures)
		{
			shift(texture, textures);
		}
		for (int& texture : material.toon.textures)
		{
			shift(texture, textures);
		}
		document.materials.push_back(std::move(material));
	}
	for (Mesh mesh : other.meshes)
	{
		shift(mesh.node, nodes);
		for (int& material : mesh.materials)
		{
			shift(material, materials);
		}
		for (SkinBone& bone : mesh.skin)
		{
			shift(bone.node, nodes);
		}
		document.meshes.push_back(std::move(mesh));
	}
	for (Clip clip : other.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			shift(track.node, nodes);
		}
		for (ShapeTrack& track : clip.shape_tracks)
		{
			shift(track.mesh, meshes);
		}
		document.clips.push_back(std::move(clip));
	}
	for (RigidBody body : other.rigid_bodies)
	{
		shift(body.node, nodes);
		document.rigid_bodies.push_back(std::move(body));
	}
	for (Joint joint : other.joints)
	{
		shift(joint.body_a, bodies);
		shift(joint.body_b, bodies);
		document.joints.push_back(std::move(joint));
	}
	SortNodesDepthFirst(document);
}

int RemoveUnusedMaterials(ModelDocument& document)
{
	std::set<int> used;
	for (Mesh& mesh : document.meshes)
	{
		// 面の付いていない枠も外す。
		std::set<std::uint32_t> slots(mesh.triangle_materials.begin(), mesh.triangle_materials.end());
		if (mesh.triangle_materials.empty())
		{
			slots.insert(0);
		}
		std::vector<std::uint32_t> remap(mesh.materials.size(), 0);
		std::vector<int> kept;
		for (const std::uint32_t slot : slots)
		{
			remap[slot] = static_cast<std::uint32_t>(kept.size());
			kept.push_back(mesh.materials[slot]);
			used.insert(mesh.materials[slot]);
		}
		for (std::uint32_t& slot : mesh.triangle_materials)
		{
			slot = remap[slot];
		}
		mesh.materials = std::move(kept);
	}
	std::vector<int> remap(document.materials.size(), kNone);
	std::vector<Material> kept;
	for (std::size_t i = 0; i < document.materials.size(); ++i)
	{
		if (used.contains(static_cast<int>(i)))
		{
			remap[i] = static_cast<int>(kept.size());
			kept.push_back(std::move(document.materials[i]));
		}
	}
	const auto removed = static_cast<int>(document.materials.size() - kept.size());
	document.materials = std::move(kept);
	for (Mesh& mesh : document.meshes)
	{
		for (int& material : mesh.materials)
		{
			material = remap[material];
		}
	}
	return removed;
}

int RemoveUnusedTextures(ModelDocument& document)
{
	std::vector<int> remap(document.textures.size(), kNone);
	std::vector<Texture> kept;
	const auto visit = [&](int& texture)
	{
		if (texture == kNone)
		{
			return;
		}
		if (remap[texture] == kNone)
		{
			remap[texture] = static_cast<int>(kept.size());
			kept.push_back(document.textures[texture]);
		}
		texture = remap[texture];
	};
	for (Material& material : document.materials)
	{
		std::ranges::for_each(material.textures, visit);
		for (int& texture : material.toon.textures)
		{
			visit(texture);
		}
	}
	const auto removed = static_cast<int>(document.textures.size() - kept.size());
	document.textures = std::move(kept);
	return removed;
}

}  // namespace dxe
