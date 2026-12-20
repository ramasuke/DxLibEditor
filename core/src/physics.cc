#include "dxe/physics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>


namespace dxe
{

namespace
{

Vec3 Place(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

// (0, 1, 0) を direction に向ける回転。
Quat TurnYTo(const Vec3& direction)
{
	const Vec3 up{0, 1, 0};
	const Vec3 to = Normalize(direction, up);
	const float cosine = std::clamp(Dot(up, to), -1.0f, 1.0f);
	if (cosine > 0.99999f)
	{
		return {};
	}
	const Vec3 axis = cosine < -0.99999f ? Vec3{1, 0, 0} : Normalize(Cross(up, to));
	return FromAxisAngle(axis, std::acos(cosine));
}

// 骨の子のうち、メッシュの付いていないもの。
std::vector<int> ChildBones(const ModelDocument& document, int node)
{
	std::vector<bool> has_mesh(document.nodes.size(), false);
	for (const Mesh& mesh : document.meshes)
	{
		has_mesh[mesh.node] = true;
	}
	std::vector<int> out;
	for (int i = 0; i < static_cast<int>(document.nodes.size()); ++i)
	{
		if (document.nodes[i].parent == node && !has_mesh[i])
		{
			out.push_back(i);
		}
	}
	return out;
}

// 骨の付け根から、子の骨の付け根の平均まで。子が無ければ長さ 0。
struct Segment
{
	Vec3 head;
	Vec3 tail;
	float length() const { return Length(tail - head); }
};

Segment SegmentOf(const ModelDocument& document, const std::vector<Mat4>& world, int node)
{
	Segment segment{Place(world[node]), Place(world[node])};
	const std::vector<int> children = ChildBones(document, node);
	if (!children.empty())
	{
		Vec3 sum;
		for (const int child : children)
		{
			sum = sum + Place(world[child]);
		}
		segment.tail = sum * (1.0f / static_cast<float>(children.size()));
	}
	return segment;
}

}  // namespace

Quat FromEulerRadians(const Vec3& radians)
{
	return FromAxisAngle({0, 0, 1}, radians.z) * FromAxisAngle({0, 1, 0}, radians.y) *
	       FromAxisAngle({1, 0, 0}, radians.x);
}

Mat4 BodyMatrix(const RigidBody& body, const Mat4& bone_world)
{
	const Mat4 placed =
	    ComposeTransform(body.position, FromEulerRadians(body.rotation), {1, 1, 1}) * bone_world;
	const Transform transform = Decompose(placed);
	return ComposeTransform(transform.translation, transform.rotation, {1, 1, 1});
}

std::optional<float> IntersectRigidBody(const RigidBody& body,
                                        const Mat4& placed,
                                        const Vec3& origin,
                                        const Vec3& direction)
{
	// 剛体の座標で調べる。placed は回転と移動だけなので、長さは変わらない。
	const Mat4 inverse = InverseAffine(placed);
	const Vec3 o = TransformPoint(origin, inverse);
	const Vec3 d = TransformDirection(direction, inverse);
	// 中心 c、半径 r の球に当たる距離。
	const auto sphere = [&o, &d](const Vec3& c, float r) -> std::optional<float>
	{
		const Vec3 m = o - c;
		const float b = Dot(m, d);
		const float q = Dot(m, m) - r * r;
		const float disc = b * b - q;
		if (disc < 0.0f || (q > 0.0f && b > 0.0f))
		{
			return std::nullopt;
		}
		return std::max(-b - std::sqrt(disc), 0.0f);
	};
	switch (body.shape)
	{
		case BodyShape::kSphere:
			return sphere({}, body.size.x);
		case BodyShape::kBox:
		{
			float near_t = 0.0f;
			float far_t = std::numeric_limits<float>::max();
			const float origins[3] = {o.x, o.y, o.z};
			const float directions[3] = {d.x, d.y, d.z};
			const float half[3] = {body.size.x, body.size.y, body.size.z};
			for (int i = 0; i < 3; ++i)
			{
				if (std::abs(directions[i]) < 1e-8f)
				{
					if (std::abs(origins[i]) > half[i])
					{
						return std::nullopt;
					}
					continue;
				}
				float t0 = (-half[i] - origins[i]) / directions[i];
				float t1 = (half[i] - origins[i]) / directions[i];
				if (t0 > t1)
				{
					std::swap(t0, t1);
				}
				near_t = std::max(near_t, t0);
				far_t = std::min(far_t, t1);
				if (near_t > far_t)
				{
					return std::nullopt;
				}
			}
			return near_t;
		}
		case BodyShape::kCapsule:
		{
			// Y の向きの線分のまわりの筒と、両端の球。
			const float r = body.size.x;
			const float h = body.size.y * 0.5f;
			std::optional<float> best;
			const auto keep = [&best](std::optional<float> t)
			{
				if (t && (!best || *t < *best))
				{
					best = t;
				}
			};
			keep(sphere({0, h, 0}, r));
			keep(sphere({0, -h, 0}, r));
			const float a = d.x * d.x + d.z * d.z;
			if (a > 1e-12f)
			{
				const float b = o.x * d.x + o.z * d.z;
				const float c = o.x * o.x + o.z * o.z - r * r;
				const float disc = b * b - a * c;
				if (disc >= 0.0f)
				{
					const float t = std::max((-b - std::sqrt(disc)) / a, 0.0f);
					const float y = o.y + d.y * t;
					if (y >= -h && y <= h && (c <= 0.0f || -b - std::sqrt(disc) >= 0.0f))
					{
						keep(t);
					}
				}
			}
			return best;
		}
	}
	return std::nullopt;
}

Mat4 JointMatrix(const Joint& joint)
{
	return ComposeTransform(joint.position, FromEulerRadians(joint.rotation), {1, 1, 1});
}

int FindBodyOfNode(const ModelDocument& document, int node)
{
	const auto it = std::ranges::find(document.rigid_bodies, node, &RigidBody::node);
	return it == document.rigid_bodies.end() ? kNone
	                                         : static_cast<int>(it - document.rigid_bodies.begin());
}

int AddBodyToBone(ModelDocument& document, int node, BodyMotion motion, float radius)
{
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const Segment segment = SegmentOf(document, world, node);
	const float length = segment.length();
	const Mat4 to_bone = InverseAffine(world[node]);

	RigidBody body;
	body.name = document.nodes[node].name;
	body.node = node;
	body.motion = motion;
	if (length > 1e-4f)
	{
		const float r = radius > 0.0f ? radius : length * 0.2f;
		body.shape = BodyShape::kCapsule;
		body.size = {r, length, r};
		body.position = TransformPoint((segment.head + segment.tail) * 0.5f, to_bone);
		body.rotation = ToEulerXyz(TurnYTo(TransformDirection(segment.tail - segment.head, to_bone)));
	}
	else
	{
		// 先の骨は、親の骨の長さから大きさを決める。
		const int parent = document.nodes[node].parent;
		const float parent_length =
		    parent == kNone ? 0.0f : Length(Place(world[node]) - Place(world[parent]));
		const float r = radius > 0.0f ? radius : std::max(parent_length * 0.2f, 1.0f);
		body.shape = BodyShape::kSphere;
		body.size = {r, r, r};
	}
	document.rigid_bodies.push_back(std::move(body));
	return static_cast<int>(document.rigid_bodies.size()) - 1;
}

void DeleteRigidBody(ModelDocument& document, int body)
{
	document.rigid_bodies.erase(document.rigid_bodies.begin() + body);
	std::erase_if(document.joints, [body](const Joint& joint)
	              { return joint.body_a == body || joint.body_b == body; });
	for (Joint& joint : document.joints)
	{
		joint.body_a -= joint.body_a > body ? 1 : 0;
		joint.body_b -= joint.body_b > body ? 1 : 0;
	}
}

int AddJoint(ModelDocument& document, int body_a, int body_b)
{
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const RigidBody& b = document.rigid_bodies[body_b];
	Joint joint;
	joint.name = b.name;
	joint.body_a = body_a;
	joint.body_b = body_b;
	joint.position = Place(world[b.node]);
	const float limit = 30.0f * std::numbers::pi_v<float> / 180.0f;
	joint.turn_min = {-limit, -limit, -limit};
	joint.turn_max = {limit, limit, limit};
	document.joints.push_back(std::move(joint));
	return static_cast<int>(document.joints.size()) - 1;
}

void DeleteJoint(ModelDocument& document, int joint)
{
	document.joints.erase(document.joints.begin() + joint);
}

int AddChainPhysics(ModelDocument& document,
                    const std::vector<int>& starts,
                    const ChainPhysicsOptions& options)
{
	const int group = std::clamp(options.group, 0, 15);
	const float limit = options.turn_limit * std::numbers::pi_v<float> / 180.0f;
	int added = 0;
	const auto setup = [&](int index, std::uint16_t collides)
	{
		RigidBody& body = document.rigid_bodies[index];
		body.mass = options.mass;
		body.linear_damping = options.linear_damping;
		body.angular_damping = options.angular_damping;
		body.group = group;
		body.collides_with = collides;
	};
	for (const int start : starts)
	{
		if (start < 0 || start >= static_cast<int>(document.nodes.size()))
		{
			continue;
		}
		// 根元の剛体とは、ぶつからないようにする。
		std::uint16_t collides = static_cast<std::uint16_t>(0xffff & ~(1u << group));
		int anchor = kNone;
		const int parent = document.nodes[start].parent;
		if (parent != kNone)
		{
			anchor = FindBodyOfNode(document, parent);
			if (anchor == kNone)
			{
				anchor = AddBodyToBone(document, parent, BodyMotion::kFollowBone, options.radius);
				setup(anchor, collides);
				++added;
			}
			collides &= static_cast<std::uint16_t>(~(1u << document.rigid_bodies[anchor].group));
		}
		std::vector<std::pair<int, int>> stack = {{start, anchor}};
		while (!stack.empty())
		{
			const auto [node, parent_body] = stack.back();
			stack.pop_back();
			const std::vector<int> children = ChildBones(document, node);
			int body = FindBodyOfNode(document, node);
			// DX ライブラリは、物理の結果を剛体の付いた骨にだけ書く。先の骨にも (球の) 剛体を
			// 付けないと、先の骨は親について動かない。
			if (body == kNone)
			{
				body = AddBodyToBone(document, node, BodyMotion::kPhysics, options.radius);
				setup(body, collides);
				++added;
				if (parent_body != kNone)
				{
					Joint& joint = document.joints[AddJoint(document, parent_body, body)];
					joint.turn_min = {-limit, -limit, -limit};
					joint.turn_max = {limit, limit, limit};
				}
			}
			for (const int child : children)
			{
				stack.emplace_back(child, body != kNone ? body : parent_body);
			}
		}
	}
	return added;
}

int ConnectChainSides(ModelDocument& document,
                      const std::vector<int>& starts,
                      bool ring,
                      float turn_limit)
{
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	struct Line
	{
		std::vector<int> bodies;
		float angle = 0.0f;
	};
	std::vector<Line> lines;
	Vec3 center{};
	int centers = 0;
	Vec3 axis{};
	for (const int start : starts)
	{
		if (start < 0 || start >= static_cast<int>(document.nodes.size()))
		{
			continue;
		}
		Line line;
		int last = start;
		for (int node = start; node != kNone;)
		{
			const int body = FindBodyOfNode(document, node);
			if (body == kNone)
			{
				break;
			}
			line.bodies.push_back(body);
			last = node;
			const std::vector<int> children = ChildBones(document, node);
			node = children.empty() ? kNone : children.front();
		}
		if (line.bodies.empty())
		{
			continue;
		}
		lines.push_back(std::move(line));
		// 根元のまわり。親の骨 (腰や頭) が無ければ、連なりの最初の骨の平均。
		const int parent = document.nodes[start].parent;
		center = center + Place(world[parent != kNone ? parent : start]);
		++centers;
		axis = axis + (Place(world[last]) - Place(world[start]));
	}
	if (lines.size() < 2)
	{
		return 0;
	}
	center = center * (1.0f / static_cast<float>(centers));
	// 連なりの伸びる向き (ふつうは下) を軸にして、そのまわりの角度で並べる。
	axis = Normalize(axis, {0, -1, 0});
	const Vec3 u = Normalize(Cross(std::abs(axis.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{0, 0, 1}, axis));
	const Vec3 v = Cross(axis, u);
	for (Line& line : lines)
	{
		const RigidBody& first = document.rigid_bodies[line.bodies.front()];
		const Vec3 offset = Place(world[first.node]) - center;
		line.angle = std::atan2(Dot(offset, v), Dot(offset, u));
	}
	std::ranges::sort(lines, {}, &Line::angle);
	const int count = static_cast<int>(lines.size());
	ring = ring && count >= 3;
	if (!ring)
	{
		// いちばん間の空いたところで切る。
		int cut = count - 1;
		float widest = lines.front().angle + 2.0f * std::numbers::pi_v<float> - lines.back().angle;
		for (int i = 0; i + 1 < count; ++i)
		{
			if (const float gap = lines[i + 1].angle - lines[i].angle; gap > widest)
			{
				widest = gap;
				cut = i;
			}
		}
		std::ranges::rotate(lines, lines.begin() + (cut + 1) % count);
	}

	const auto center_of = [&](int index)
	{
		const RigidBody& body = document.rigid_bodies[index];
		return Place(BodyMatrix(body, world[body.node]));
	};
	const auto joined = [&](int a, int b)
	{
		return std::ranges::any_of(document.joints, [a, b](const Joint& joint)
		                           { return (joint.body_a == a && joint.body_b == b) ||
		                                    (joint.body_a == b && joint.body_b == a); });
	};
	const float limit = turn_limit * std::numbers::pi_v<float> / 180.0f;
	int added = 0;
	for (int i = 0; i < (ring ? count : count - 1); ++i)
	{
		const Line& left = lines[i];
		const Line& right = lines[(i + 1) % count];
		const std::size_t depth = std::min(left.bodies.size(), right.bodies.size());
		for (std::size_t k = 0; k < depth; ++k)
		{
			const int a = left.bodies[k];
			const int b = right.bodies[k];
			// 骨に付いて動く剛体どうしは、つないでも意味が無い。
			if (a == b || joined(a, b) ||
			    (document.rigid_bodies[a].motion == BodyMotion::kFollowBone &&
			     document.rigid_bodies[b].motion == BodyMotion::kFollowBone))
			{
				continue;
			}
			Joint joint;
			joint.name = document.rigid_bodies[a].name + "-" + document.rigid_bodies[b].name;
			joint.body_a = a;
			joint.body_b = b;
			joint.position = (center_of(a) + center_of(b)) * 0.5f;
			joint.turn_min = {-limit, -limit, -limit};
			joint.turn_max = {limit, limit, limit};
			document.joints.push_back(std::move(joint));
			++added;
		}
	}
	return added;
}

}  // namespace dxe
