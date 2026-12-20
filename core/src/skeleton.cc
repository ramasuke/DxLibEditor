#include "dxe/skeleton.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>

#include "dxe/brush.h"
#include "dxe/document_ops.h"
#include "nearest_vertex.h"

namespace dxe
{

namespace
{

bool IsLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

void SetLocal(Node& node, const Mat4& local)
{
	const Transform transform = Decompose(local);
	node.translation = transform.translation;
	node.rotation = transform.rotation;
	node.scale = transform.scale;
}

Vec3 Place(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

float DistanceToSegment(const Vec3& p, const Vec3& a, const Vec3& b)
{
	const Vec3 ab = b - a;
	const float square = Dot(ab, ab);
	const float t = square > 0.0f ? std::clamp(Dot(p - a, ab) / square, 0.0f, 1.0f) : 0.0f;
	return Length(p - (a + ab * t));
}

int FindByName(const ModelDocument& document, const std::string& name)
{
	const auto it = std::ranges::find(document.nodes, name, &Node::name);
	return it == document.nodes.end() ? kNone : static_cast<int>(it - document.nodes.begin());
}

// X で反対にした位置と向き。骨の軸が左手系のままになるように、回転は X を軸に写す。
Mat4 MirrorMatrix(const Mat4& m)
{
	Transform t = Decompose(m);
	t.translation.x = -t.translation.x;
	t.rotation = {t.rotation.x, -t.rotation.y, -t.rotation.z, t.rotation.w};
	return ComposeTransform(t.translation, t.rotation, t.scale);
}

}  // namespace

std::string MirroredName(const std::string& name)
{
	struct Pair
	{
		const char* left;
		const char* right;
	};
	constexpr std::array<Pair, 5> kWords = {
	    {{"Left", "Right"}, {"left", "right"}, {"LEFT", "RIGHT"}, {"左", "右"}, {"ひだり", "みぎ"}}};
	for (const Pair& pair : kWords)
	{
		for (const auto& [from, to] : {std::pair(pair.left, pair.right), {pair.right, pair.left}})
		{
			const std::size_t at = name.find(from);
			if (at != std::string::npos)
			{
				return name.substr(0, at) + to + name.substr(at + std::string(from).size());
			}
		}
	}
	// 前後が文字でない、1 文字の l・r・L・R。
	constexpr std::array<std::pair<char, char>, 4> kLetters = {
	    {{'L', 'R'}, {'R', 'L'}, {'l', 'r'}, {'r', 'l'}}};
	for (std::size_t i = 0; i < name.size(); ++i)
	{
		const bool starts = i == 0 || !IsLetter(name[i - 1]);
		const bool ends = i + 1 == name.size() || !IsLetter(name[i + 1]);
		// 1 文字だけの名前は、左右ではなく普通の名前とみなす。
		if (!starts || !ends || name.size() == 1)
		{
			continue;
		}
		for (const auto& [from, to] : kLetters)
		{
			if (name[i] == from)
			{
				std::string out = name;
				out[i] = to;
				return out;
			}
		}
	}
	return name;
}

std::vector<int> MirroredNodes(const ModelDocument& document)
{
	std::map<std::string, int> places;
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		places.try_emplace(document.nodes[i].name, i);
	}
	std::vector<int> out;
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		const auto it = places.find(MirroredName(document.nodes[i].name));
		out.push_back(it == places.end() ? i : it->second);
	}
	return out;
}

std::vector<int> MirroredBones(const ModelDocument& document, const std::vector<EditBone>& bones)
{
	const std::vector<int> nodes = MirroredNodes(document);
	std::vector<int> out;
	for (int i = 0; i < static_cast<int>(bones.size()); ++i)
	{
		const auto it = std::ranges::find(bones, nodes[bones[i].node], &EditBone::node);
		out.push_back(it == bones.end() ? i : static_cast<int>(it - bones.begin()));
	}
	return out;
}

std::vector<bool> FindBones(const ModelDocument& document)
{
	std::vector<bool> bones(document.nodes.size(), false);
	std::vector<bool> has_mesh(document.nodes.size(), false);
	for (const Mesh& mesh : document.meshes)
	{
		has_mesh[mesh.node] = true;
		for (const SkinBone& bone : mesh.skin)
		{
			for (int node = bone.node; node != kNone; node = document.nodes[node].parent)
			{
				bones[node] = true;
			}
		}
	}
	// 骨の先に付いている、ウェイトの無いノードも骨の続きとみなす。
	for (std::size_t i = 0; i < bones.size(); ++i)
	{
		const int parent = document.nodes[i].parent;
		bones[i] = bones[i] || (parent != kNone && bones[parent] && !has_mesh[i]);
	}
	// メッシュの無いノードだけでできたモデル (アニメーションだけのファイル) は、全部が骨。
	if (document.meshes.empty())
	{
		bones.assign(bones.size(), true);
	}
	return bones;
}

int AddBone(ModelDocument& document, const std::string& name, int parent, const Vec3& position)
{
	return AddNode(document, name, parent, position);
}

bool SubdivideBone(ModelDocument& document, int node, int parts)
{
	int child = kNone;
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		if (document.nodes[i].parent == node)
		{
			if (child != kNone)
			{
				return false;
			}
			child = i;
		}
	}
	if (child == kNone || parts < 2)
	{
		return false;
	}
	const std::string base = document.nodes[node].name;
	const Vec3 step = document.nodes[child].translation * (1.0f / static_cast<float>(parts));
	int parent = node;
	for (int i = 1; i < parts; ++i)
	{
		Node made;
		made.name = UniqueNodeName(document, base);
		made.parent = parent;
		made.translation = step;
		parent = static_cast<int>(document.nodes.size());
		document.nodes.push_back(std::move(made));
	}
	document.nodes[child].parent = parent;
	document.nodes[child].translation = step;
	SortNodesDepthFirst(document);
	return true;
}

bool MirrorBones(ModelDocument& document, int node)
{
	std::vector<int> chain;
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		for (int p = i; p != kNone; p = document.nodes[p].parent)
		{
			if (p == node)
			{
				chain.push_back(i);
				break;
			}
		}
	}
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	std::map<int, int> made;
	std::map<int, Mat4> made_world;
	bool any = false;
	for (const int source : chain)
	{
		const std::string name = MirroredName(document.nodes[source].name);
		if (name == document.nodes[source].name || FindByName(document, name) != kNone)
		{
			continue;
		}
		const int old_parent = document.nodes[source].parent;
		int parent = old_parent;
		if (made.contains(old_parent))
		{
			parent = made[old_parent];
		}
		else if (old_parent != kNone)
		{
			const int other = FindByName(document, MirroredName(document.nodes[old_parent].name));
			parent = other == kNone ? old_parent : other;
		}
		const Mat4 target = MirrorMatrix(world[source]);
		Node copy;
		copy.name = name;
		copy.parent = parent;
		const Mat4 parent_world = parent == kNone              ? Mat4{}
		                          : made_world.contains(parent) ? made_world[parent]
		                                                        : world[parent];
		SetLocal(copy, target * InverseAffine(parent_world));
		const auto index = static_cast<int>(document.nodes.size());
		made[source] = index;
		made_world[index] = target;
		document.nodes.push_back(std::move(copy));
		any = true;
	}
	SortNodesDepthFirst(document);
	return any;
}

void RebindSkins(ModelDocument& document, const std::vector<Node>& old_nodes)
{
	ModelDocument before;
	before.nodes = old_nodes;
	const std::vector<Mat4> old_world = ComputeWorldMatrices(before);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	for (Mesh& mesh : document.meshes)
	{
		for (SkinBone& bone : mesh.skin)
		{
			bone.inverse_bind =
			    bone.inverse_bind * old_world[bone.node] * InverseAffine(world[bone.node]);
		}
	}
	for (Clip& clip : document.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			const Node& from = old_nodes[track.node];
			const Node& to = document.nodes[track.node];
			const Quat turn = to.rotation * Conjugate(from.rotation);
			for (Key<Quat>& key : track.rotation)
			{
				key.value = Normalize(turn * key.value);
			}
			for (Key<Vec3>& key : track.translation)
			{
				key.value = to.translation + Rotate(key.value - from.translation, turn);
			}
			for (Key<Vec3>& key : track.scale)
			{
				const auto ratio = [](float a, float b) { return b != 0.0f ? a / b : 1.0f; };
				key.value = {key.value.x * ratio(to.scale.x, from.scale.x),
				             key.value.y * ratio(to.scale.y, from.scale.y),
				             key.value.z * ratio(to.scale.z, from.scale.z)};
			}
		}
	}
}

bool AutoWeights(ModelDocument& document,
                 int mesh_index,
                 const std::vector<int>& bones,
                 const AutoWeightOptions& options)
{
	if (bones.empty())
	{
		return false;
	}
	const Mesh& source = document.meshes[mesh_index];
	const Mat4 to_world = MeshToWorld(document, source);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	EditMesh mesh = ToEditMesh(source);
	mesh.bones.clear();
	struct Segment
	{
		Vec3 a;
		Vec3 b;
		int bone = 0;
	};
	std::vector<Segment> segments;
	for (const int node : bones)
	{
		const auto index = static_cast<int>(mesh.bones.size());
		mesh.bones.push_back({node, to_world * InverseAffine(world[node])});
		const Vec3 start = Place(world[node]);
		bool has_child = false;
		for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
		{
			if (document.nodes[i].parent == node)
			{
				segments.push_back({start, Place(world[i]), index});
				has_child = true;
			}
		}
		if (!has_child)
		{
			segments.push_back({start, start, index});
		}
	}

	for (EditVertex& vertex : mesh.vertices)
	{
		const Vec3 p = TransformPoint(vertex.position, to_world);
		std::map<int, float> distances;
		float nearest = 1e30f;
		for (const Segment& segment : segments)
		{
			const float distance = std::max(DistanceToSegment(p, segment.a, segment.b), 1e-4f);
			const auto [it, inserted] = distances.try_emplace(segment.bone, distance);
			it->second = std::min(it->second, distance);
			nearest = std::min(nearest, distance);
		}
		vertex.weights.clear();
		for (const auto& [bone, distance] : distances)
		{
			const float weight = std::pow(nearest / distance, options.sharpness);
			if (weight > 0.01f)
			{
				vertex.weights.push_back({bone, weight});
			}
		}
	}

	const auto limit = [&options](EditVertex& vertex)
	{
		std::ranges::sort(vertex.weights, std::greater{}, &std::pair<int, float>::second);
		if (vertex.weights.size() > static_cast<std::size_t>(options.max_bones))
		{
			vertex.weights.resize(options.max_bones);
		}
		NormalizeWeights(vertex);
	};
	std::ranges::for_each(mesh.vertices, limit);
	// 骨の境目で急に変わらないように、となりの頂点とならす。
	const Topology topology(mesh);
	for (int pass = 0; pass < options.smoothing; ++pass)
	{
		std::vector<std::vector<std::pair<int, float>>> next(mesh.vertices.size());
		for (std::uint32_t v = 0; v < mesh.vertices.size(); ++v)
		{
			std::map<int, float> sum;
			const auto add = [&](std::uint32_t from, float amount)
			{
				for (const auto& [bone, weight] : mesh.vertices[from].weights)
				{
					sum[bone] += weight * amount;
				}
			};
			const std::vector<EdgeKey>& edges = topology.vertex_edges[v];
			add(v, edges.empty() ? 1.0f : 0.5f);
			for (const EdgeKey edge : edges)
			{
				add(EdgeA(edge) == v ? EdgeB(edge) : EdgeA(edge),
				    0.5f / static_cast<float>(edges.size()));
			}
			next[v] = {sum.begin(), sum.end()};
		}
		for (std::size_t v = 0; v < next.size(); ++v)
		{
			mesh.vertices[v].weights = std::move(next[v]);
			limit(mesh.vertices[v]);
		}
	}
	Mesh made = ToMesh(mesh);
	std::erase_if(made.skin, [](const SkinBone& bone) { return bone.weights.empty(); });
	document.meshes[mesh_index] = std::move(made);
	return true;
}

std::vector<Vec3> WorldScales(const ModelDocument& document)
{
	std::vector<Vec3> out(document.nodes.size(), Vec3{1, 1, 1});
	for (std::size_t i = 0; i < document.nodes.size(); ++i)
	{
		const Node& node = document.nodes[i];
		const Vec3 parent = node.parent == kNone ? Vec3{1, 1, 1} : out[node.parent];
		out[i] = {parent.x * node.scale.x, parent.y * node.scale.y, parent.z * node.scale.z};
	}
	return out;
}

bool BakeNodeScale(ModelDocument& document)
{
	const auto is_one = [](const Vec3& v)
	{ return std::abs(v.x - 1.0f) < 1e-5f && std::abs(v.y - 1.0f) < 1e-5f && std::abs(v.z - 1.0f) < 1e-5f; };
	if (std::ranges::all_of(document.nodes, [&](const Node& node) { return is_one(node.scale); }))
	{
		return false;
	}
	// ノードは親が先に並んでいる。
	const std::vector<Vec3> world = WorldScales(document);
	const auto times = [](const Vec3& a, const Vec3& b) { return Vec3{a.x * b.x, a.y * b.y, a.z * b.z}; };
	const auto over = [](const Vec3& a, const Vec3& b) { return Vec3{a.x / b.x, a.y / b.y, a.z / b.z}; };
	const auto parent_scale = [&](int node)
	{
		const int parent = document.nodes[node].parent;
		return parent == kNone ? Vec3{1, 1, 1} : world[parent];
	};
	const auto scaling = [](const Vec3& s) { return ComposeTransform({}, {}, s); };

	for (Mesh& mesh : document.meshes)
	{
		const Vec3 s = world[mesh.node];
		const Vec3 inverse = over({1, 1, 1}, s);
		for (Vec3& p : mesh.positions)
		{
			p = times(p, s);
		}
		for (Vec3& n : mesh.normals)
		{
			n = Normalize(times(n, inverse), n);
		}
		for (Shape& shape : mesh.shapes)
		{
			for (ShapeDelta& delta : shape.deltas)
			{
				delta.position = times(delta.position, s);
			}
		}
		// 頂点を s 倍したので先に戻し、骨の座標の縮みも戻す。
		for (SkinBone& bone : mesh.skin)
		{
			bone.inverse_bind = scaling(inverse) * bone.inverse_bind * scaling(world[bone.node]);
		}
	}
	for (Clip& clip : document.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			const Vec3 parent = parent_scale(track.node);
			const Vec3 rest = document.nodes[track.node].scale;
			for (Key<Vec3>& key : track.translation)
			{
				key.value = times(key.value, parent);
			}
			// 拡大のキーは、初期の姿勢からの割合にする。
			for (Key<Vec3>& key : track.scale)
			{
				key.value = over(key.value, rest);
			}
		}
	}
	for (RigidBody& body : document.rigid_bodies)
	{
		if (body.node >= 0 && body.node < static_cast<int>(world.size()))
		{
			body.position = times(body.position, world[body.node]);
		}
	}
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		Node& node = document.nodes[i];
		node.translation = times(node.translation, parent_scale(i));
	}
	for (Node& node : document.nodes)
	{
		node.scale = {1, 1, 1};
	}
	return true;
}

bool MirrorWeights(ModelDocument& document, int mesh_index, bool positive)
{
	EditMesh mesh = ToEditMesh(document.meshes[mesh_index]);
	if (mesh.bones.empty() || mesh.vertices.empty())
	{
		return false;
	}
	// 対になる骨がまだ使われていなければ、足しておく。
	const std::vector<int> nodes = MirroredNodes(document);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const Mat4 to_world = MeshToWorld(document, document.meshes[mesh_index]);
	const std::size_t count = mesh.bones.size();
	for (std::size_t i = 0; i < count; ++i)
	{
		const int other = nodes[mesh.bones[i].node];
		if (std::ranges::find(mesh.bones, other, &EditBone::node) == mesh.bones.end())
		{
			mesh.bones.push_back({other, to_world * InverseAffine(world[other])});
		}
	}
	const std::vector<int> mirrored = MirroredBones(document, mesh.bones);
	std::vector<Vec3> points;
	for (const EditVertex& vertex : mesh.vertices)
	{
		points.push_back(vertex.position);
	}
	const NearestVertex nearest(points);
	const std::vector<EditVertex> before = mesh.vertices;
	bool any = false;
	for (EditVertex& vertex : mesh.vertices)
	{
		const float x = vertex.position.x;
		if (positive ? x >= 0.0f : x <= 0.0f)
		{
			continue;
		}
		const auto source = nearest.Find({-x, vertex.position.y, vertex.position.z});
		if (!source)
		{
			continue;
		}
		vertex.weights = before[*source].weights;
		for (auto& [bone, weight] : vertex.weights)
		{
			bone = mirrored[bone];
		}
		any = true;
	}
	if (any)
	{
		Mesh made = ToMesh(mesh);
		std::erase_if(made.skin, [](const SkinBone& bone) { return bone.weights.empty(); });
		document.meshes[mesh_index] = std::move(made);
	}
	return any;
}

bool TransferWeights(ModelDocument& document, int from, int to)
{
	const EditMesh source = ToEditMesh(document.meshes[from]);
	if (source.bones.empty() || source.vertices.empty() || from == to)
	{
		return false;
	}
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const Mat4 from_world = MeshToWorld(document, document.meshes[from]);
	const Mat4 to_world = MeshToWorld(document, document.meshes[to]);
	std::vector<Vec3> points;
	for (const EditVertex& vertex : source.vertices)
	{
		points.push_back(TransformPoint(vertex.position, from_world));
	}
	const NearestVertex nearest(std::move(points));
	EditMesh target = ToEditMesh(document.meshes[to]);
	target.bones.clear();
	for (const EditBone& bone : source.bones)
	{
		target.bones.push_back(
		    {bone.node, to_world * InverseAffine(from_world) * bone.inverse_bind});
	}
	for (EditVertex& vertex : target.vertices)
	{
		const auto found = nearest.Find(TransformPoint(vertex.position, to_world));
		vertex.weights = found ? source.vertices[*found].weights
		                       : std::vector<std::pair<int, float>>{};
	}
	Mesh made = ToMesh(target);
	std::erase_if(made.skin, [](const SkinBone& bone) { return bone.weights.empty(); });
	document.meshes[to] = std::move(made);
	return true;
}

}  // namespace dxe
