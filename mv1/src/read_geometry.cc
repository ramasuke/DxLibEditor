#include "read_geometry.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <span>

#include "DxModel.h"
#include "dxe/text.h"

namespace DxLib
{

static const MV1_MODEL_BASE* FindModelBase(int MHandle)
{
	MV1_MODEL* Model = nullptr;
	if (MV1MDLCHK(MHandle, Model))
	{
		return nullptr;
	}
	return Model->BaseData;
}

}  // namespace DxLib

namespace dxe
{

namespace
{

Vec3 ToVec3(const VECTOR& v) { return {v.x, v.y, v.z}; }

Vec4 ToVec4(const COLOR_U8& c)
{
	constexpr float kUnit = 1.0f / 255.0f;
	return {c.r * kUnit, c.g * kUnit, c.b * kUnit, c.a * kUnit};
}

Mat4 ToMat4(const DxLib::MATRIX_4X4CT_F& m)
{
	Mat4 out;
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 3; ++c)
		{
			out.m[r][c] = m.m[c][r];
		}
	}
	return out;
}

std::string ToUtf8(const wchar_t* text) { return text == nullptr ? std::string() : WideToUtf8(text); }

const DxLib::MV1_MESH_VERTEX& VertexOf(const DxLib::MV1_MESH_BASE& mesh, std::size_t index)
{
	const auto* bytes = reinterpret_cast<const std::byte*>(mesh.Vertex);
	return *reinterpret_cast<const DxLib::MV1_MESH_VERTEX*>(
	    bytes + index * static_cast<std::size_t>(mesh.VertUnitSize));
}

class Reader
{
public:
	Reader(const DxLib::MV1_MODEL_BASE& base, ModelDocument& document)
	    : base_(base), document_(document), shape_slots_(base.ShapeNum, {kNone, kNone})
	{
	}

	void Read()
	{
		for (int i = 0; i < base_.FrameNum; ++i)
		{
			if (base_.Frame[i].MeshNum > 0)
			{
				ReadFrame(i);
			}
		}
		for (int i = 0; i < base_.TextureNum; ++i)
		{
			const DxLib::MV1_TEXTURE_BASE& source = base_.Texture[i];
			document_.textures[i].uv_scale = {source.ScaleU, source.ScaleV};
			document_.textures[i].height_map = source.BumpImageFlag != FALSE;
		}
		for (int i = 0; i < base_.AnimSetNum; ++i)
		{
			ReadClip(base_.AnimSet[i], document_.clips[i]);
		}
		ReadPhysics();
	}

private:
	void ReadFrame(int index)
	{
		const DxLib::MV1_FRAME_BASE& frame = base_.Frame[index];
		Mesh mesh;
		mesh.name = document_.nodes[index].name;
		mesh.node = index;
		const auto* positions = reinterpret_cast<const std::byte*>(frame.Position);
		for (int i = 0; i < frame.PositionNum; ++i)
		{
			const auto& position = *reinterpret_cast<const DxLib::MV1_MESH_POSITION*>(
			    positions + static_cast<std::size_t>(i) * frame.PosUnitSize);
			mesh.positions.push_back(ToVec3(position.Position));
			ReadWeights(frame, position, static_cast<std::uint32_t>(i), mesh);
		}
		bool has_normals = false;
		bool has_colors = false;
		bool has_second_uv = false;
		bool has_outline = false;
		std::vector<float> outline(mesh.positions.size(), 1.0f);
		for (const DxLib::MV1_MESH_BASE& part : std::span(frame.Mesh, frame.MeshNum))
		{
			const int material =
			    part.Material == nullptr ? 0 : static_cast<int>(part.Material - base_.Material);
			const auto slot = std::ranges::find(mesh.materials, material);
			const auto slot_index = static_cast<std::uint32_t>(slot - mesh.materials.begin());
			if (slot == mesh.materials.end())
			{
				mesh.materials.push_back(material);
			}
			const Vec4 diffuse = document_.materials[material].diffuse;
			for (const DxLib::MV1_MESH_FACE& face : std::span(part.Face, part.FaceNum))
			{
				mesh.triangle_materials.push_back(slot_index);
				// 入っているのは DX ライブラリの並び (左手系) なので、こちらの並びに戻す。
				for (const int corner : {0, 2, 1})
				{
					const DxLib::MV1_MESH_VERTEX& vertex = VertexOf(part, face.VertexIndex[corner]);
					mesh.indices.push_back(vertex.PositionIndex);
					const Vec3 normal = ToVec3(frame.Normal[vertex.NormalIndex].Normal);
					has_normals = has_normals || Length(normal) > 0.0f;
					mesh.normals.push_back(normal);
					mesh.uvs[0].push_back({vertex.UVs[0][0], vertex.UVs[0][1]});
					const bool second = part.UVSetUnitNum > 1;
					has_second_uv = has_second_uv || second;
					const float* uv = reinterpret_cast<const float*>(vertex.UVs);
					mesh.uvs[1].push_back(second ? Vec2{uv[2], uv[3]} : Vec2{});
					// 書き出すときに、頂点カラーへマテリアルの色をかけてある。
					Vec4 color{1, 1, 1, 1};
					if (part.UseVertexDiffuseColor)
					{
						has_colors = true;
						color = Divide(ToVec4(vertex.DiffuseColor), diffuse);
					}
					mesh.colors.push_back(color);
					outline[vertex.PositionIndex] = vertex.ToonOutLineScale;
					has_outline = has_outline || vertex.ToonOutLineScale != 1.0f;
				}
			}
		}
		if (!has_normals)
		{
			mesh.normals.clear();
		}
		if (!has_colors)
		{
			mesh.colors.clear();
		}
		if (!has_second_uv)
		{
			mesh.uvs[1].clear();
		}
		if (has_outline)
		{
			mesh.outline_scales = std::move(outline);
		}
		for (const DxLib::MV1_SHAPE_BASE& shape : std::span(frame.Shape, frame.ShapeNum))
		{
			shape_slots_[&shape - base_.Shape] = {static_cast<int>(document_.meshes.size()),
			                                      static_cast<int>(mesh.shapes.size())};
			mesh.shapes.push_back(ReadShape(shape));
		}
		document_.meshes.push_back(std::move(mesh));
	}

	static Vec4 Divide(const Vec4& a, const Vec4& b)
	{
		const auto divide = [](float x, float y)
		{ return y > 0.0f ? std::clamp(x / y, 0.0f, 1.0f) : x; };
		return {divide(a.x, b.x), divide(a.y, b.y), divide(a.z, b.z), divide(a.w, b.w)};
	}

	void ReadWeights(const DxLib::MV1_FRAME_BASE& frame,
	                 const DxLib::MV1_MESH_POSITION& position,
	                 std::uint32_t vertex,
	                 Mesh& mesh)
	{
		for (int i = 0; i < frame.MaxBoneBlendNum; ++i)
		{
			const DxLib::MV1_SKINBONE_BLEND& blend = position.BoneWeight[i];
			if (blend.Index < 0)
			{
				break;
			}
			if (blend.Index >= frame.UseSkinBoneNum || blend.W <= 0.0f)
			{
				continue;
			}
			if (mesh.skin.empty())
			{
				for (const DxLib::MV1_SKIN_BONE* bone :
				     std::span(frame.UseSkinBone, frame.UseSkinBoneNum))
				{
					mesh.skin.push_back({bone->BoneFrame, ToMat4(bone->ModelLocalMatrix), {}});
				}
			}
			mesh.skin[blend.Index].weights.push_back({vertex, blend.W});
		}
	}

	Shape ReadShape(const DxLib::MV1_SHAPE_BASE& source)
	{
		Shape shape;
		shape.name = ToUtf8(source.NameW);
		std::map<std::uint32_t, ShapeDelta> deltas;
		for (const DxLib::MV1_SHAPE_MESH_BASE& part : std::span(source.Mesh, source.MeshNum))
		{
			for (const DxLib::MV1_SHAPE_VERTEX_BASE& vertex :
			     std::span(part.Vertex, part.VertexNum))
			{
				const std::uint32_t index =
				    VertexOf(*part.TargetMesh, vertex.TargetMeshVertex).PositionIndex;
				const Vec3 normal = ToVec3(vertex.Normal);
				deltas[index] = {index, ToVec3(vertex.Position), normal};
				shape.has_normals = shape.has_normals || Length(normal) > 0.0f;
			}
		}
		for (const auto& [index, delta] : deltas)
		{
			shape.deltas.push_back(delta);
		}
		return shape;
	}

	void ReadClip(const DxLib::MV1_ANIMSET_BASE& source, Clip& clip)
	{
		clip.loop = source.IsLoopAnim != 0;
		clip.additive = source.IsAddAnim != 0;
		for (const DxLib::MV1_ANIM_BASE& anim : std::span(source.Anim, source.AnimNum))
		{
			for (const DxLib::MV1_ANIM_KEYSET_BASE& keys : std::span(anim.KeySet, anim.KeySetNum))
			{
				// TargetShapeIndex は、対象のフレームの中での番号。
				const bool is_shape = keys.DataType == MV1_ANIMKEY_DATATYPE_SHAPE;
				if (!is_shape || anim.TargetFrame == nullptr || keys.TargetShapeIndex < 0 ||
				    keys.TargetShapeIndex >= anim.TargetFrame->ShapeNum)
				{
					continue;
				}
				const auto [mesh, shape] =
				    shape_slots_[&anim.TargetFrame->Shape[keys.TargetShapeIndex] - base_.Shape];
				if (mesh == kNone)
				{
					continue;
				}
				ShapeTrack track{mesh, shape, {}};
				for (int i = 0; i < keys.Num; ++i)
				{
					const float time = keys.TimeType == MV1_ANIMKEY_TIME_TYPE_KEY
					                       ? keys.KeyTime[i]
					                       : keys.StartTime + keys.UnitTime * static_cast<float>(i);
					track.weight.push_back({time, keys.KeyLinear[i]});
				}
				clip.shape_tracks.push_back(std::move(track));
			}
		}
	}

	void ReadPhysics()
	{
		for (const DxLib::MV1_PHYSICS_RIGIDBODY_BASE& source :
		     std::span(base_.PhysicsRigidBody, base_.PhysicsRigidBodyNum))
		{
			RigidBody body;
			body.name = ToUtf8(source.NameW);
			body.node = source.TargetFrame->Index;
			body.shape = static_cast<BodyShape>(std::clamp(source.ShapeType, 0, 2));
			body.motion = static_cast<BodyMotion>(std::clamp(source.RigidBodyType, 0, 2));
			body.size = {source.ShapeW, source.ShapeH, source.ShapeD};
			body.position = ToVec3(source.Position);
			body.rotation = ToVec3(source.Rotation);
			body.mass = source.RigidBodyWeight;
			body.linear_damping = source.RigidBodyPosDim;
			body.angular_damping = source.RigidBodyRotDim;
			body.restitution = source.RigidBodyRecoil;
			body.friction = source.RigidBodyFriction;
			body.group = std::clamp(source.RigidBodyGroupIndex, 0, 15);
			body.collides_with = static_cast<std::uint16_t>(source.RigidBodyGroupTarget);
			document_.rigid_bodies.push_back(std::move(body));
		}
		for (const DxLib::MV1_PHYSICS_JOINT_BASE& source :
		     std::span(base_.PhysicsJoint, base_.PhysicsJointNum))
		{
			Joint joint;
			joint.name = ToUtf8(source.NameW);
			joint.body_a = static_cast<int>(source.RigidBodyA - base_.PhysicsRigidBody);
			joint.body_b = static_cast<int>(source.RigidBodyB - base_.PhysicsRigidBody);
			joint.position = ToVec3(source.Position);
			joint.rotation = ToVec3(source.Rotation);
			joint.move_min = ToVec3(source.ConstrainPosition1);
			joint.move_max = ToVec3(source.ConstrainPosition2);
			joint.turn_min = ToVec3(source.ConstrainRotation1);
			joint.turn_max = ToVec3(source.ConstrainRotation2);
			joint.move_spring = ToVec3(source.SpringPosition);
			joint.turn_spring = ToVec3(source.SpringRotation);
			document_.joints.push_back(std::move(joint));
		}
	}

	const DxLib::MV1_MODEL_BASE& base_;
	ModelDocument& document_;
	// DX ライブラリのシェイプの番号ごとの、メッシュとその中の番号。
	std::vector<std::pair<int, int>> shape_slots_;
};

}  // namespace

void ReadGeometry(int handle, ModelDocument& document)
{
	if (const DxLib::MV1_MODEL_BASE* base = DxLib::FindModelBase(handle))
	{
		Reader(*base, document).Read();
	}
}

}  // namespace dxe
