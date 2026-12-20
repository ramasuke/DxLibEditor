#include "dxe/animation.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

#include "dxe/document_ops.h"
#include "dxe/keys.h"
#include "dxe/skeleton.h"
#include "dxe/text.h"

namespace dxe
{

namespace
{

// これより近いキーは、同じ時刻とみなす。
constexpr float kSameTime = 0.01f;

NodeTrack& TrackFor(Clip& clip, int node)
{
	const auto it = std::ranges::find(clip.tracks, node, &NodeTrack::node);
	if (it != clip.tracks.end())
	{
		return *it;
	}
	clip.tracks.push_back({.node = node});
	return clip.tracks.back();
}

template <class T>
void SetKey(std::vector<Key<T>>& keys, float time, const T& value)
{
	auto it = std::ranges::lower_bound(keys, time - kSameTime, {}, &Key<T>::time);
	if (it != keys.end() && std::abs(it->time - time) <= kSameTime)
	{
		it->value = value;
		return;
	}
	Key<T> key{.time = time, .value = value};
	if (it != keys.begin())
	{
		// 動き方は、分けた区間の前のキーに合わせる。
		key.easing = std::prev(it)->easing;
	}
	keys.insert(it, key);
}

// キーの並びに function をかける。無いトラックなら何もしない。
template <class TClip, class F>
void WithKeys(TClip& clip, Channel channel, int target, F function)
{
	if (channel == Channel::kShape)
	{
		if (target >= 0 && target < static_cast<int>(clip.shape_tracks.size()))
		{
			function(clip.shape_tracks[target].weight);
		}
		return;
	}
	const auto it = std::ranges::find(clip.tracks, target, &NodeTrack::node);
	if (it == clip.tracks.end())
	{
		return;
	}
	if (channel == Channel::kTranslation)
	{
		function(it->translation);
	}
	else if (channel == Channel::kRotation)
	{
		function(it->rotation);
	}
	else
	{
		function(it->scale);
	}
}

// クリップの、空でないキーの並びの全部。
std::vector<std::pair<Channel, int>> Rows(const Clip& clip)
{
	std::vector<std::pair<Channel, int>> out;
	for (const NodeTrack& track : clip.tracks)
	{
		for (const Channel channel : {Channel::kTranslation, Channel::kRotation, Channel::kScale})
		{
			out.push_back({channel, track.node});
		}
	}
	for (int i = 0; i < static_cast<int>(clip.shape_tracks.size()); ++i)
	{
		out.push_back({Channel::kShape, i});
	}
	return out;
}

std::map<std::pair<Channel, int>, std::set<int>> GroupKeys(const std::vector<KeyId>& keys)
{
	std::map<std::pair<Channel, int>, std::set<int>> out;
	for (const KeyId& key : keys)
	{
		out[{key.channel, key.target}].insert(key.index);
	}
	return out;
}

void DropEmptyTracks(Clip& clip)
{
	std::erase_if(clip.tracks, [](const NodeTrack& track) { return track.empty(); });
}

// 全部のキーの時刻を変える。
template <class F>
void MapTimes(Clip& clip, F function)
{
	for (const auto& [channel, target] : Rows(clip))
	{
		WithKeys(clip, channel, target,
		         [&](auto& keys)
		         {
			         for (auto& key : keys)
			         {
				         key.time = function(key.time);
			         }
		         });
	}
}

Quat RotationOf(const Mat4& m) { return Decompose(m).rotation; }

Quat RotationBetween(const Vec3& from, const Vec3& to)
{
	const Vec3 a = Normalize(from);
	const Vec3 b = Normalize(to);
	const float cosine = std::clamp(Dot(a, b), -1.0f, 1.0f);
	Vec3 axis = Cross(a, b);
	if (Length(axis) < 1e-6f)
	{
		if (cosine > 0.0f)
		{
			return {};
		}
		axis = Cross(a, std::abs(a.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
	}
	return FromAxisAngle(Normalize(axis), std::acos(cosine));
}

std::vector<Quat> WorldRotations(const ModelDocument& document, const Pose& pose)
{
	std::vector<Quat> out(pose.size());
	for (std::size_t i = 0; i < pose.size(); ++i)
	{
		const int parent = document.nodes[i].parent;
		out[i] = parent == kNone ? pose[i].rotation : out[parent] * pose[i].rotation;
	}
	return out;
}

bool HasSelectedAncestor(const ModelDocument& document, const std::vector<int>& nodes, int node)
{
	for (int p = document.nodes[node].parent; p != kNone; p = document.nodes[p].parent)
	{
		if (std::ranges::find(nodes, p) != nodes.end())
		{
			return true;
		}
	}
	return false;
}

// X で反対側に写す。
Transform Mirrored(const Transform& t)
{
	return {{-t.translation.x, t.translation.y, t.translation.z},
	        {t.rotation.x, -t.rotation.y, -t.rotation.z, t.rotation.w},
	        t.scale};
}

// 0 から length までの、きりのよいフレーム。最後は length ちょうど。
std::vector<float> Frames(float length)
{
	std::vector<float> out;
	for (float t = 0.0f; t < length - kSameTime; t += 1.0f)
	{
		out.push_back(t);
	}
	out.push_back(length);
	return out;
}

// frames の姿勢を、全部キーにしたトラック。
std::vector<NodeTrack> Bake(const std::vector<float>& frames, const std::vector<Pose>& poses)
{
	std::vector<NodeTrack> out(poses.empty() ? 0 : poses[0].size());
	for (std::size_t n = 0; n < out.size(); ++n)
	{
		out[n].node = static_cast<int>(n);
		for (std::size_t i = 0; i < frames.size(); ++i)
		{
			const Transform& t = poses[i][n];
			out[n].translation.push_back({frames[i], t.translation, {}});
			out[n].rotation.push_back({frames[i], t.rotation, {}});
			out[n].scale.push_back({frames[i], t.scale, {}});
		}
	}
	return out;
}

std::vector<Key<Vec3>> Join(const std::array<std::vector<Key<float>>, 3>& parts)
{
	std::set<float> times;
	for (const std::vector<Key<float>>& part : parts)
	{
		for (const Key<float>& key : part)
		{
			times.insert(key.time);
		}
	}
	std::vector<Key<Vec3>> out;
	for (const float time : times)
	{
		out.push_back({time,
		               {SampleKeys(parts[0], time, 0.0f), SampleKeys(parts[1], time, 0.0f),
		                SampleKeys(parts[2], time, 0.0f)},
		               {}});
	}
	return out;
}

// 動かないトラックを捨て、ほとんど変わらないキーを除く。
void Reduce(const ModelDocument& document, Clip& clip, float tolerance)
{
	const auto still = [](const std::vector<Key<Vec3>>& keys, const Vec3& rest, float limit)
	{
		return std::ranges::all_of(keys, [&](const Key<Vec3>& key)
		                           { return Length(key.value - rest) <= limit; });
	};
	const float size = std::max(Length(ComputeBounds(document).size()), 1e-3f);
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	for (NodeTrack& track : clip.tracks)
	{
		const Node& node = document.nodes[track.node];
		// 移動の値は親の座標なので、親の拡大 (Blender の FBX の 100 倍など) をかけると、全体の
		// 大きさになる。全体の大きさで比べないと、拡大の付いた親の下の小さな動きが消える。
		float parent_scale = 1.0f;
		if (node.parent != kNone)
		{
			const Mat4& m = world[node.parent];
			parent_scale = std::max(Length(Vec3{m.m[0][0], m.m[0][1], m.m[0][2]}), 1e-6f);
		}
		track.translation =
		    still(track.translation, node.translation, size * tolerance * 0.1f / parent_scale)
		        ? std::vector<Key<Vec3>>()
		        : Join(SplitAndReduce(track.translation, tolerance / std::max(parent_scale, 1.0f)));
		track.scale = still(track.scale, node.scale, tolerance)
		                  ? std::vector<Key<Vec3>>()
		                  : Join(SplitAndReduce(track.scale, tolerance));
		track.rotation = ReduceKeys(track.rotation, tolerance);
		const auto same = [&](const Key<Quat>& key)
		{
			const Quat& a = key.value;
			const Quat& b = node.rotation;
			return std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) >
			       1.0f - tolerance * tolerance * 0.125f;
		};
		if (std::ranges::all_of(track.rotation, same))
		{
			track.rotation.clear();
		}
	}
	DropEmptyTracks(clip);
}

Transform Blend(const Transform& a, const Transform& b, float t)
{
	return {Lerp(a.translation, b.translation, t), Slerp(a.rotation, b.rotation, t),
	        Lerp(a.scale, b.scale, t)};
}

std::string UniqueClipName(const ModelDocument& document, const std::string& name)
{
	std::string out = name;
	for (int i = 2; std::ranges::find(document.clips, out, &Clip::name) != document.clips.end(); ++i)
	{
		out = name + " " + std::to_string(i);
	}
	return out;
}

}  // namespace

Pose RestPose(const ModelDocument& document)
{
	Pose pose;
	for (const Node& node : document.nodes)
	{
		pose.push_back({node.translation, node.rotation, node.scale});
	}
	return pose;
}

Pose SamplePose(const ModelDocument& document, int clip, float time)
{
	Pose pose = RestPose(document);
	if (clip != kNone)
	{
		for (const NodeTrack& track : document.clips[clip].tracks)
		{
			Transform& t = pose[track.node];
			t.translation = SampleKeys(track.translation, time, t.translation);
			t.rotation = SampleKeys(track.rotation, time, t.rotation);
			t.scale = SampleKeys(track.scale, time, t.scale);
		}
	}
	return pose;
}

std::vector<Mat4> LocalMatrices(const Pose& pose)
{
	std::vector<Mat4> out;
	for (const Transform& t : pose)
	{
		out.push_back(ComposeTransform(t.translation, t.rotation, t.scale));
	}
	return out;
}

std::vector<Mat4> WorldMatrices(const ModelDocument& document, const Pose& pose)
{
	std::vector<Mat4> out = LocalMatrices(pose);
	for (std::size_t i = 0; i < out.size(); ++i)
	{
		const int parent = document.nodes[i].parent;
		if (parent != kNone)
		{
			out[i] = out[i] * out[parent];
		}
	}
	return out;
}

void MovePose(const ModelDocument& document, Pose& pose, const std::vector<int>& nodes, const Mat4& delta)
{
	const std::vector<Mat4> world = WorldMatrices(document, pose);
	for (const int node : nodes)
	{
		if (HasSelectedAncestor(document, nodes, node))
		{
			continue;
		}
		const int parent = document.nodes[node].parent;
		const Mat4 moved = world[node] * delta;
		pose[node] = Decompose(parent == kNone ? moved : moved * InverseAffine(world[parent]));
	}
}

void TurnPoseEach(const ModelDocument& document,
                  Pose& pose,
                  const std::vector<int>& nodes,
                  const Quat& turn)
{
	const std::vector<Quat> world = WorldRotations(document, pose);
	for (const int node : nodes)
	{
		const int parent = document.nodes[node].parent;
		const Quat base = parent == kNone ? Quat{} : world[parent];
		// 全体の座標での回転を、親から見た回転に直す。
		pose[node].rotation =
		    Normalize(Conjugate(base) * turn * base * pose[node].rotation);
	}
}

bool SolveIk(const ModelDocument& document, Pose& pose, int tip, const Vec3& target, int chain)
{
	// 付け根から先へ並べる。
	std::vector<int> joints = {tip};
	while (static_cast<int>(joints.size()) <= chain &&
	       document.nodes[joints.back()].parent != kNone)
	{
		joints.push_back(document.nodes[joints.back()].parent);
	}
	std::ranges::reverse(joints);
	const std::size_t n = joints.size();
	if (n < 2)
	{
		return false;
	}
	const std::vector<Mat4> world = WorldMatrices(document, pose);
	const Quat tip_rotation = WorldRotations(document, pose)[tip];
	std::vector<Vec3> points;
	std::vector<float> lengths;
	float total = 0.0f;
	for (const int joint : joints)
	{
		points.push_back(TransformPoint({}, world[joint]));
	}
	for (std::size_t i = 0; i + 1 < n; ++i)
	{
		lengths.push_back(Length(points[i + 1] - points[i]));
		total += lengths.back();
	}
	const Vec3 root = points[0];
	const std::vector<Vec3> before = points;
	const Vec3 direction = Normalize(target - root);
	if (Length(target - root) >= total * 0.9999f)
	{
		// 届かないときは、まっすぐ伸ばす。
		for (std::size_t i = 0; i + 1 < n; ++i)
		{
			points[i + 1] = points[i] + direction * lengths[i];
		}
	}
	else
	{
		// 伸びきっていると曲がる向きが決まらないので、ほんの少しだけ曲げておく。
		const Vec3 line = Normalize(points[n - 1] - points[0]);
		float bend = 0.0f;
		for (const Vec3& p : points)
		{
			bend = std::max(bend, Length(Cross(p - points[0], line)));
		}
		if (n > 2 && bend < total * 1e-3f)
		{
			const Vec3 side = std::abs(line.z) < 0.9f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
			const Vec3 push = Normalize(side - line * Dot(side, line)) * (total * 0.01f);
			for (std::size_t i = 1; i + 1 < n; ++i)
			{
				points[i] = points[i] + push;
			}
		}
		// FABRIK。先から付け根へ、付け根から先へ、骨の長さを守りながら寄せていく。
		for (int step = 0; step < 200 && Length(points[n - 1] - target) > total * 1e-5f; ++step)
		{
			points[n - 1] = target;
			for (std::size_t i = n - 1; i-- > 0;)
			{
				points[i] = points[i + 1] + Normalize(points[i] - points[i + 1]) * lengths[i];
			}
			points[0] = root;
			for (std::size_t i = 0; i + 1 < n; ++i)
			{
				points[i + 1] = points[i] + Normalize(points[i + 1] - points[i]) * lengths[i];
			}
		}
	}
	// 骨の向きの変わった分だけ、付け根から順に回す。
	for (std::size_t i = 0; i + 1 < n; ++i)
	{
		const std::vector<Mat4> now = WorldMatrices(document, pose);
		const Vec3 here = TransformPoint({}, now[joints[i]]);
		const Vec3 next = TransformPoint({}, now[joints[i + 1]]);
		if (lengths[i] > 0.0f)
		{
			TurnPoseEach(document, pose, {joints[i]},
			             RotationBetween(next - here, points[i + 1] - points[i]));
		}
	}
	const int parent = document.nodes[tip].parent;
	pose[tip].rotation =
	    Normalize(Conjugate(WorldRotations(document, pose)[parent]) * tip_rotation);
	return true;
}

Pose MirrorPose(const ModelDocument& document, const Pose& pose, const std::vector<int>& mirrored)
{
	// 骨の軸の向きは左右で違うことがあるので、初期の姿勢からの動きを全体の座標で写す。
	const Pose rest = RestPose(document);
	const std::vector<Quat> rest_world = WorldRotations(document, rest);
	const std::vector<Quat> pose_world = WorldRotations(document, pose);
	std::vector<Quat> world(pose.size());
	Pose out = pose;
	for (std::size_t i = 0; i < pose.size(); ++i)
	{
		const int source = mirrored[i];
		const int parent = document.nodes[i].parent;
		const Quat turn = pose_world[source] * Conjugate(rest_world[source]);
		world[i] = Mirrored({{}, turn, {1, 1, 1}}).rotation * rest_world[i];
		const Quat base = parent == kNone ? Quat{} : world[parent];
		out[i].rotation = Normalize(Conjugate(base) * world[i]);
		// 位置の動きは、親の初期の向きを通して写す。
		const int source_parent = document.nodes[source].parent;
		const Quat from = source_parent == kNone ? Quat{} : rest_world[source_parent];
		const Quat to = parent == kNone ? Quat{} : rest_world[parent];
		Vec3 move = Rotate(pose[source].translation - rest[source].translation, from);
		move.x = -move.x;
		out[i].translation = rest[i].translation + Rotate(move, Conjugate(to));
		out[i].scale = pose[source].scale;
	}
	return out;
}

bool ApplyPose(ModelDocument& document, const Pose& pose)
{
	const Pose rest = RestPose(document);
	const std::vector<Mat4> world = WorldMatrices(document, pose);
	for (Mesh& mesh : document.meshes)
	{
		if (mesh.skin.empty())
		{
			continue;
		}
		const Mat4 to_world = MeshToWorld(document, mesh);
		const Mat4 to_mesh = InverseAffine(to_world);
		std::vector<Mat4> blended(mesh.positions.size(), Mat4{{}});
		for (const SkinBone& bone : mesh.skin)
		{
			const Mat4 moved = bone.inverse_bind * world[bone.node] * to_mesh;
			for (const VertexWeight& weight : bone.weights)
			{
				for (int r = 0; r < 4; ++r)
				{
					for (int c = 0; c < 4; ++c)
					{
						blended[weight.vertex].m[r][c] += moved.m[r][c] * weight.weight;
					}
				}
			}
		}
		for (std::size_t v = 0; v < mesh.positions.size(); ++v)
		{
			mesh.positions[v] = TransformPoint(mesh.positions[v], blended[v]);
		}
		for (std::size_t i = 0; i < mesh.normals.size(); ++i)
		{
			mesh.normals[i] = Normalize(
			    TransformDirection(mesh.normals[i], blended[mesh.indices[i]]), mesh.normals[i]);
		}
		for (Shape& shape : mesh.shapes)
		{
			for (ShapeDelta& delta : shape.deltas)
			{
				delta.position = TransformDirection(delta.position, blended[delta.vertex]);
				delta.normal = TransformDirection(delta.normal, blended[delta.vertex]);
			}
		}
		for (SkinBone& bone : mesh.skin)
		{
			bone.inverse_bind = to_world * InverseAffine(world[bone.node]);
		}
	}
	// キーの無いところは初期の姿勢のままだったので、今までの値をキーにして残す。
	std::vector<int> changed;
	for (std::size_t i = 0; i < pose.size(); ++i)
	{
		const Transform& a = pose[i];
		const Transform& b = rest[i];
		if (!(a.translation == b.translation && a.rotation == b.rotation && a.scale == b.scale))
		{
			changed.push_back(static_cast<int>(i));
			document.nodes[i].translation = a.translation;
			document.nodes[i].rotation = a.rotation;
			document.nodes[i].scale = a.scale;
		}
	}
	for (Clip& clip : document.clips)
	{
		for (const int node : changed)
		{
			const NodeTrack& track = TrackFor(clip, node);
			const int missing = (track.translation.empty() ? kMoveKeys : 0) |
			                    (track.rotation.empty() ? kTurnKeys : 0) |
			                    (track.scale.empty() ? kScaleKeys : 0);
			SetPoseKeys(clip, rest, {node}, 0.0f, missing);
		}
	}
	return !changed.empty();
}

void SetPoseKeys(Clip& clip, const Pose& pose, const std::vector<int>& nodes, float time, int channels)
{
	for (const int node : nodes)
	{
		NodeTrack& track = TrackFor(clip, node);
		if (channels & kMoveKeys)
		{
			SetKey(track.translation, time, pose[node].translation);
		}
		if (channels & kTurnKeys)
		{
			SetKey(track.rotation, time, pose[node].rotation);
		}
		if (channels & kScaleKeys)
		{
			SetKey(track.scale, time, pose[node].scale);
		}
	}
	clip.length = std::max(clip.length, time);
}

void SetShapeKey(Clip& clip, int mesh, int shape, float time, float value)
{
	auto it = std::ranges::find_if(clip.shape_tracks, [=](const ShapeTrack& track)
	                               { return track.mesh == mesh && track.shape == shape; });
	if (it == clip.shape_tracks.end())
	{
		clip.shape_tracks.push_back({.mesh = mesh, .shape = shape});
		it = std::prev(clip.shape_tracks.end());
	}
	SetKey(it->weight, time, value);
	clip.length = std::max(clip.length, time);
}

std::vector<KeyId> AllKeys(const Clip& clip)
{
	std::vector<KeyId> out;
	for (const auto& [channel, target] : Rows(clip))
	{
		WithKeys(clip, channel, target,
		         [&, channel = channel, target = target](const auto& keys)
		         {
			         for (int i = 0; i < static_cast<int>(keys.size()); ++i)
			         {
				         out.push_back({channel, target, i});
			         }
		         });
	}
	return out;
}

float KeyTime(const Clip& clip, const KeyId& key)
{
	float out = 0.0f;
	WithKeys(clip, key.channel, key.target, [&](const auto& keys) { out = keys[key.index].time; });
	return out;
}

const Easing& KeyEasing(const Clip& clip, const KeyId& key)
{
	static const Easing kLinear;
	const Easing* out = &kLinear;
	WithKeys(clip, key.channel, key.target, [&](const auto& keys) { out = &keys[key.index].easing; });
	return *out;
}

void SetEasing(Clip& clip, const std::vector<KeyId>& keys, const Easing& easing)
{
	for (const KeyId& key : keys)
	{
		WithKeys(clip, key.channel, key.target, [&](auto& row) { row[key.index].easing = easing; });
	}
}

bool DeleteKeys(Clip& clip, const std::vector<KeyId>& keys)
{
	for (const auto& [row, indices] : GroupKeys(keys))
	{
		WithKeys(clip, row.first, row.second,
		         [&, &chosen = indices](auto& list)
		         {
			         for (auto it = chosen.rbegin(); it != chosen.rend(); ++it)
			         {
				         list.erase(list.begin() + *it);
			         }
		         });
	}
	DropEmptyTracks(clip);
	// 番号で指しているので、シェイプのトラックは全部のキーを消したときだけ、まとめて除く。
	std::erase_if(clip.shape_tracks, [](const ShapeTrack& track) { return track.weight.empty(); });
	return !keys.empty();
}

std::vector<KeyId> MoveKeys(Clip& clip,
                            const std::vector<KeyId>& keys,
                            float center,
                            float scale,
                            float offset,
                            bool copy)
{
	std::vector<KeyId> out;
	for (const auto& [row, indices] : GroupKeys(keys))
	{
		WithKeys(clip, row.first, row.second,
		         [&, &chosen = indices, &name = row](auto& list)
		         {
			         auto moved = list;
			         moved.clear();
			         for (const int i : chosen)
			         {
				         auto key = list[i];
				         key.time = std::max(center + (key.time - center) * scale + offset, 0.0f);
				         moved.push_back(key);
			         }
			         for (auto it = chosen.rbegin(); it != chosen.rend() && !copy; ++it)
			         {
				         list.erase(list.begin() + *it);
			         }
			         const auto is_taken = [&moved](const auto& key)
			         {
				         return std::ranges::any_of(moved, [&key](const auto& other)
				                                    { return std::abs(other.time - key.time) <= kSameTime; });
			         };
			         std::erase_if(list, is_taken);
			         std::ranges::stable_sort(moved, {}, [](const auto& key) { return key.time; });
			         const auto same = [](const auto& a, const auto& b)
			         { return std::abs(a.time - b.time) <= kSameTime; };
			         moved.erase(std::ranges::unique(moved, same).begin(), moved.end());
			         for (const auto& key : moved)
			         {
				         const auto at = std::ranges::lower_bound(
				             list, key.time, {}, [](const auto& other) { return other.time; });
				         list.insert(at, key);
				         clip.length = std::max(clip.length, key.time);
			         }
			         for (const auto& key : moved)
			         {
				         const auto at = std::ranges::lower_bound(
				             list, key.time, {}, [](const auto& other) { return other.time; });
				         out.push_back({name.first, name.second, static_cast<int>(at - list.begin())});
			         }
		         });
	}
	return out;
}

void ShiftKeyValues(Clip& clip,
                    const std::vector<KeyId>& keys,
                    int axis,
                    float amount,
                    const std::vector<Vec3>& reference_degrees)
{
	const auto component = [axis](Vec3& v) -> float&
	{ return axis == 0 ? v.x : axis == 1 ? v.y : v.z; };
	for (std::size_t i = 0; i < keys.size(); ++i)
	{
		const KeyId& key = keys[i];
		if (key.channel == Channel::kShape)
		{
			float& value = clip.shape_tracks[key.target].weight[key.index].value;
			value = std::clamp(value + amount, 0.0f, 1.0f);
			continue;
		}
		NodeTrack& track = TrackFor(clip, key.target);
		if (key.channel == Channel::kRotation)
		{
			constexpr float kDegrees = 180.0f / std::numbers::pi_v<float>;
			Quat& value = track.rotation[key.index].value;
			Vec3 angles = ToEulerXyz(value) * kDegrees;
			if (reference_degrees.size() == keys.size())
			{
				angles = NearestEulerDegrees(angles, reference_degrees[i]);
			}
			component(angles) += amount;
			value = FromEulerDegrees(angles);
			continue;
		}
		component((key.channel == Channel::kTranslation ? track.translation : track.scale)[key.index]
		              .value) += amount;
	}
}

int AddClip(ModelDocument& document, const std::string& name, float length, float fps)
{
	document.clips.push_back(
	    {.name = UniqueClipName(document, name), .fps = fps, .length = length});
	return static_cast<int>(document.clips.size()) - 1;
}

int DuplicateClip(ModelDocument& document, int clip)
{
	Clip copy = document.clips[clip];
	copy.name = UniqueClipName(document, copy.name);
	document.clips.insert(document.clips.begin() + clip + 1, std::move(copy));
	return clip + 1;
}

void DeleteClip(ModelDocument& document, int clip)
{
	document.clips.erase(document.clips.begin() + clip);
}

void RetimeClip(Clip& clip, float length)
{
	if (clip.length > 0.0f)
	{
		const float scale = length / clip.length;
		MapTimes(clip, [scale](float time) { return time * scale; });
	}
	clip.length = length;
}

void ChangeFps(Clip& clip, float fps)
{
	RetimeClip(clip, clip.length * fps / clip.fps);
	clip.fps = fps;
}

void ReverseClip(Clip& clip)
{
	for (const auto& [channel, target] : Rows(clip))
	{
		WithKeys(clip, channel, target,
		         [&clip](auto& keys)
		         {
			         std::ranges::reverse(keys);
			         for (std::size_t i = 0; i < keys.size(); ++i)
			         {
				         keys[i].time = clip.length - keys[i].time;
				         // 動き方は、逆向きに見た前の区間のものを使う。
				         keys[i].easing = i + 1 < keys.size() ? keys[i + 1].easing : Easing{};
				         const Easing old = keys[i].easing;
				         keys[i].easing.out = {1.0f - old.in.x, 1.0f - old.in.y};
				         keys[i].easing.in = {1.0f - old.out.x, 1.0f - old.out.y};
			         }
		         });
	}
}

Clip MirrorClip(const ModelDocument& document, const Clip& clip)
{
	const std::vector<int> mirrored = MirroredNodes(document);
	ModelDocument sampled;
	sampled.nodes = document.nodes;
	sampled.clips = {clip};
	const std::vector<float> frames = Frames(clip.length);
	std::vector<Pose> poses;
	for (const float time : frames)
	{
		poses.push_back(MirrorPose(document, SamplePose(sampled, 0, time), mirrored));
	}
	Clip out = clip;
	out.tracks = Bake(frames, poses);
	Reduce(document, out, 1e-3f);
	return out;
}

void MakeSeamless(const ModelDocument& document, Clip& clip, float blend)
{
	ModelDocument sampled;
	sampled.nodes = document.nodes;
	sampled.clips = {clip};
	blend = std::clamp(blend, 1.0f, std::max(clip.length, 1.0f));
	const Pose first = SamplePose(sampled, 0, 0.0f);
	const std::vector<float> frames = Frames(clip.length);
	std::vector<Pose> poses;
	for (const float time : frames)
	{
		Pose pose = SamplePose(sampled, 0, time);
		const float t = std::clamp((time - (clip.length - blend)) / blend, 0.0f, 1.0f);
		const float smooth = t * t * (3.0f - 2.0f * t);
		for (std::size_t i = 0; i < pose.size() && smooth > 0.0f; ++i)
		{
			pose[i] = Blend(pose[i], first[i], smooth);
		}
		poses.push_back(std::move(pose));
	}
	clip.tracks = Bake(frames, poses);
	for (ShapeTrack& track : clip.shape_tracks)
	{
		SetKey(track.weight, clip.length, SampleKeys(track.weight, 0.0f, 0.0f));
	}
	Reduce(document, clip, 1e-3f);
}

Clip JoinClips(const ModelDocument& document, const Clip& first, const Clip& second, float blend)
{
	ModelDocument sampled;
	sampled.nodes = document.nodes;
	sampled.clips = {first, second};
	ChangeFps(sampled.clips[1], first.fps);
	const Clip& next = sampled.clips[1];
	blend = std::clamp(blend, 0.0f, std::min(first.length, next.length));
	const float start = first.length - blend;
	Clip out = first;
	out.length = start + next.length;
	out.loop = false;
	const std::vector<float> frames = Frames(out.length);
	std::vector<Pose> poses;
	for (const float time : frames)
	{
		const float t = blend > 0.0f ? std::clamp((time - start) / blend, 0.0f, 1.0f)
		                : time >= start ? 1.0f
		                                : 0.0f;
		Pose pose = SamplePose(sampled, 0, std::min(time, first.length));
		if (t > 0.0f)
		{
			const Pose other = SamplePose(sampled, 1, time - start);
			for (std::size_t i = 0; i < pose.size(); ++i)
			{
				pose[i] = Blend(pose[i], other[i], t);
			}
		}
		poses.push_back(std::move(pose));
	}
	out.tracks = Bake(frames, poses);
	for (const ShapeTrack& track : next.shape_tracks)
	{
		for (const Key<float>& key : track.weight)
		{
			SetShapeKey(out, track.mesh, track.shape, key.time + start, key.value);
		}
	}
	Reduce(document, out, 1e-3f);
	return out;
}

bool MakeInPlace(const ModelDocument& document, Clip& clip, int node, bool keep_height)
{
	const auto it = std::ranges::find(clip.tracks, node, &NodeTrack::node);
	if (it == clip.tracks.end() || it->translation.empty())
	{
		return false;
	}
	// 親の向きが変わっていても、全体の座標での横の動きを消す。
	const int parent = document.nodes[node].parent;
	const Quat turn =
	    parent == kNone ? Quat{} : RotationOf(ComputeWorldMatrices(document)[parent]);
	const Vec3 start = it->translation.front().value;
	for (Key<Vec3>& key : it->translation)
	{
		Vec3 move = Rotate(key.value - start, turn);
		move = {0.0f, keep_height ? move.y : 0.0f, 0.0f};
		key.value = start + Rotate(move, Conjugate(turn));
	}
	return true;
}

void SimplifyClip(const ModelDocument& document, Clip& clip, float tolerance)
{
	for (NodeTrack& track : clip.tracks)
	{
		track.translation = BakeEasing(track.translation);
		track.rotation = BakeEasing(track.rotation);
		track.scale = BakeEasing(track.scale);
	}
	for (ShapeTrack& track : clip.shape_tracks)
	{
		track.weight = ReduceKeys(BakeEasing(track.weight), tolerance);
	}
	Reduce(document, clip, tolerance);
}

namespace
{

// 大文字小文字・区切り・「mixamorig:」のような頭を除いた名前。
std::string SimpleBoneName(const std::string& name)
{
	const std::size_t colon = name.rfind(':');
	std::string out = ToLowerAscii(colon == std::string::npos ? name : name.substr(colon + 1));
	std::erase_if(out, [](char c) { return c == ' ' || c == '_' || c == '.' || c == '-'; });
	return out;
}

}  // namespace

std::string HumanoidBoneKey(const std::string& name)
{
	const std::size_t colon = name.rfind(':');
	std::string text = ToLowerAscii(colon == std::string::npos ? name : name.substr(colon + 1));
	char side = 0;
	for (const auto& [mark, which] : {std::pair{"左", 'l'}, std::pair{"右", 'r'}})
	{
		if (text.starts_with(mark))
		{
			side = which;
			text.erase(0, std::string_view(mark).size());
		}
	}
	// 区切りで分けて、左右と、骨の名前によく付く頭を除く。
	std::vector<std::string> tokens;
	std::string token;
	for (const char c : text + " ")
	{
		if (c == ' ' || c == '_' || c == '.' || c == '-')
		{
			if (!token.empty())
			{
				tokens.push_back(std::exchange(token, {}));
			}
			continue;
		}
		token += c;
	}
	std::string body;
	for (std::string& t : tokens)
	{
		if (t == "l" || t == "left")
		{
			side = 'l';
			continue;
		}
		if (t == "r" || t == "right")
		{
			side = 'r';
			continue;
		}
		if (t == "j" || t == "bip" || t == "jbip" || t == "bip01" || t == "def" || t == "bone" ||
		    t == "c")
		{
			continue;
		}
		for (const auto& [prefix, which] : {std::pair{"left", 'l'}, std::pair{"right", 'r'}})
		{
			if (t.size() > std::string_view(prefix).size() && t.starts_with(prefix))
			{
				side = which;
				t.erase(0, std::string_view(prefix).size());
			}
		}
		body += t;
	}
	struct Part
	{
		const char* key;
		bool sided;
		std::initializer_list<const char*> names;
	};
	static const Part kParts[] = {
	    {"hips", false, {"hips", "hip", "pelvis", "下半身"}},
	    {"spine", false, {"spine", "上半身"}},
	    {"chest", false, {"chest", "spine1", "上半身2"}},
	    {"upperchest", false, {"upperchest", "spine2"}},
	    {"neck", false, {"neck", "首"}},
	    {"head", false, {"head", "頭"}},
	    {"shoulder", true, {"shoulder", "clavicle", "肩"}},
	    {"upperarm", true, {"upperarm", "arm", "腕"}},
	    {"lowerarm", true, {"lowerarm", "forearm", "elbow", "ひじ"}},
	    {"hand", true, {"hand", "wrist", "手首"}},
	    {"upperleg", true, {"upperleg", "upleg", "thigh", "足"}},
	    {"lowerleg", true, {"lowerleg", "leg", "shin", "calf", "knee", "ひざ"}},
	    {"foot", true, {"foot", "ankle", "足首"}},
	    {"toes", true, {"toes", "toe", "toebase", "つま先"}},
	};
	for (const Part& part : kParts)
	{
		if (std::ranges::find(part.names, body) == part.names.end() ||
		    part.sided != (side != 0))
		{
			continue;
		}
		return part.sided ? std::string(part.key) + "." + side : std::string(part.key);
	}
	return {};
}

std::vector<int> MatchBones(const ModelDocument& from, const ModelDocument& to)
{
	std::map<std::string, int> by_name;
	std::map<std::string, int> by_part;
	for (int i = 0; i < static_cast<int>(from.nodes.size()); ++i)
	{
		by_name.try_emplace(SimpleBoneName(from.nodes[i].name), i);
		const std::string part = HumanoidBoneKey(from.nodes[i].name);
		if (!part.empty())
		{
			by_part.try_emplace(part, i);
		}
	}
	std::vector<int> source_of(to.nodes.size(), kNone);
	for (std::size_t i = 0; i < to.nodes.size(); ++i)
	{
		const auto named = by_name.find(SimpleBoneName(to.nodes[i].name));
		if (named != by_name.end())
		{
			source_of[i] = named->second;
			continue;
		}
		const std::string part = HumanoidBoneKey(to.nodes[i].name);
		const auto found = part.empty() ? by_part.end() : by_part.find(part);
		source_of[i] = found == by_part.end() ? kNone : found->second;
	}
	return source_of;
}

Clip RetargetClip(const ModelDocument& from, const Clip& clip, const ModelDocument& to)
{
	return RetargetClip(from, clip, to, MatchBones(from, to));
}

Clip RetargetClip(const ModelDocument& from,
                  const Clip& clip,
                  const ModelDocument& to,
                  const std::vector<int>& source_of)
{
	Clip out{.name = clip.name, .fps = clip.fps, .length = clip.length, .loop = clip.loop};
	const auto from_count = static_cast<int>(from.nodes.size());
	if (source_of.size() != to.nodes.size() ||
	    std::ranges::any_of(source_of, [from_count](int s) { return s < kNone || s >= from_count; }) ||
	    std::ranges::all_of(source_of, [](int s) { return s == kNone; }))
	{
		return out;
	}
	ModelDocument sampled;
	sampled.nodes = from.nodes;
	sampled.clips = {clip};
	const Pose from_rest = RestPose(from);
	const Pose to_rest = RestPose(to);
	const std::vector<Quat> from_rest_world = WorldRotations(from, from_rest);
	const std::vector<Quat> to_rest_world = WorldRotations(to, to_rest);
	const std::vector<Mat4> from_places = WorldMatrices(from, from_rest);
	const std::vector<Mat4> to_places = WorldMatrices(to, to_rest);
	// 一番根元の対応する骨は、位置も移す。大きさの違いは、その骨の高さの比で合わせる。
	const auto root = static_cast<int>(std::ranges::find_if(source_of, [](int s) { return s != kNone; }) -
	                                   source_of.begin());
	int mover = root;
	for (std::size_t i = 0; i < to.nodes.size(); ++i)
	{
		const int s = source_of[i];
		const auto track = std::ranges::find(clip.tracks, s, &NodeTrack::node);
		if (s != kNone && track != clip.tracks.end() && track->translation.size() > 1)
		{
			mover = static_cast<int>(i);
			break;
		}
	}
	const float from_height = TransformPoint({}, from_places[source_of[mover]]).y;
	const float to_height = TransformPoint({}, to_places[mover]).y;
	const float scale = std::abs(from_height) > 1e-3f ? to_height / from_height : 1.0f;

	const std::vector<float> frames = Frames(clip.length);
	std::vector<Pose> poses;
	for (const float time : frames)
	{
		const Pose source = SamplePose(sampled, 0, time);
		const std::vector<Quat> source_world = WorldRotations(from, source);
		const std::vector<Mat4> source_places = WorldMatrices(from, source);
		Pose pose = to_rest;
		std::vector<Quat> world(pose.size());
		for (std::size_t i = 0; i < pose.size(); ++i)
		{
			const int parent = to.nodes[i].parent;
			const Quat base = parent == kNone ? Quat{} : world[parent];
			const int s = source_of[i];
			if (s != kNone)
			{
				// 初期の姿勢から全体の座標でどれだけ回ったかを、そのまま移す。
				world[i] = source_world[s] * Conjugate(from_rest_world[s]) * to_rest_world[i];
				pose[i].rotation = Normalize(Conjugate(base) * world[i]);
			}
			else
			{
				world[i] = base * pose[i].rotation;
			}
			if (static_cast<int>(i) == mover)
			{
				const Vec3 move = (TransformPoint({}, source_places[s]) -
				                   TransformPoint({}, from_places[s])) *
				                  scale;
				const Vec3 place = TransformPoint({}, to_places[i]) + move;
				const std::vector<Mat4> now = WorldMatrices(to, pose);
				pose[i].translation =
				    parent == kNone ? place : TransformPoint(place, InverseAffine(now[parent]));
			}
		}
		poses.push_back(std::move(pose));
	}
	out.tracks = Bake(frames, poses);
	Reduce(to, out, 1e-3f);
	return out;
}

}  // namespace dxe
