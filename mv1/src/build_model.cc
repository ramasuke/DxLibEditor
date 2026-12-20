// DX ライブラリの内部の中間モデル (MV1_MODEL_R) を組み立てる。
//
// 公式の X・FBX などのローダーと同じ入口を使う。公開されている API ではないので、
// DX ライブラリの版は scripts/fetch_dxlib.ps1 で固定し、
// 内部のヘッダーを使うのはこのファイルだけにする。

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

#include "DxModelRead.h"
#include "dxe/keys.h"
#include "dxe/mv1_model.h"
#include "dxe/text.h"

namespace DxLib
{

extern int Graphics_Hardware_Shader_ModelCode_Init_PF(void);

}  // namespace DxLib

namespace dxe
{

namespace
{

// 1 m の物が 0.01 mm ずれるくらい。
constexpr float kKeyTolerance = 1e-5f;

// DX ライブラリは、アニメーションの値が「動かさない」のと同じ (位置 0・回転なし・大きさ 1) に
// なった瞬間だけ、アニメーションが無いものとみなして初期の姿勢に戻してしまう (3.25a)。
// ぴったりの値にならないように、見えないくらいずらしておく。
constexpr float kNudge = 1e-6f;

VECTOR ToDx(const Vec3& v) { return {v.x, v.y, v.z}; }

COLOR_F ToDxColor(const Vec4& v) { return {v.x, v.y, v.z, v.w}; }

MATRIX ToDx(const Mat4& m)
{
	MATRIX out;
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			out.m[r][c] = m.m[r][c];
		}
	}
	return out;
}

int ToDxBlend(LayerBlend blend)
{
	constexpr int kTypes[] = {DX_MATERIAL_BLENDTYPE_TRANSLUCENT, DX_MATERIAL_BLENDTYPE_MODULATE,
	                          DX_MATERIAL_BLENDTYPE_ADDITIVE};
	return kTypes[static_cast<int>(blend)];
}

// 相対パスのテクスチャは作業フォルダから探されるので、その間だけ移す。
class ScopedCurrentDirectory
{
public:
	explicit ScopedCurrentDirectory(const std::filesystem::path& directory)
	{
		std::error_code error;
		previous_ = std::filesystem::current_path(error);
		if (!directory.empty())
		{
			std::filesystem::current_path(directory, error);
		}
	}
	~ScopedCurrentDirectory()
	{
		std::error_code error;
		std::filesystem::current_path(previous_, error);
	}
	ScopedCurrentDirectory(const ScopedCurrentDirectory&) = delete;
	ScopedCurrentDirectory& operator=(const ScopedCurrentDirectory&) = delete;

private:
	std::filesystem::path previous_;
};

class Builder
{
public:
	Builder(const ModelDocument& document, const BuildOptions& options)
	    : document_(document), options_(options)
	{
		DxLib::MV1InitReadModel(&model_);
		model_.CharCodeFormat = DX_CHARCODEFORMAT_UTF8;
		model_.MeshFaceRightHand = TRUE;
	}
	~Builder() { DxLib::MV1TermReadModel(&model_); }
	Builder(const Builder&) = delete;
	Builder& operator=(const Builder&) = delete;

	// 組み立てた基本データのハンドルを返す。失敗したら -1。
	int Build()
	{
		if (!SetNames() || !AddTextures() || !AddMaterials() || !AddFrames() || !AddMeshes() ||
		    !AddClips() || !AddPhysics())
		{
			return -1;
		}
		DxLib::MV1LOADMODEL_GPARAM param;
		DxLib::InitMV1LoadModelGParam(&param);
		param.LoadModelToNotTextureLoad = options_.load_textures ? FALSE : TRUE;
		param.LoadModelToReMakeNormal = options_.rebuild_normals ? TRUE : FALSE;
		param.LoadModelToReMakeNormalSmoothingAngle =
		    options_.smoothing_angle_degrees * std::numbers::pi_v<float> / 180.0f;
		const std::wstring directory = options_.base_directory.wstring();
		return DxLib::MV1LoadModelToReadModel(
		    &param, &model_, directory.empty() ? nullptr : directory.c_str(), nullptr, FALSE);
	}

private:
	template <class T>
	T* Allocate(std::size_t count)
	{
		return static_cast<T*>(
		    ADDMEMAREA(sizeof(T) * std::max<std::size_t>(count, 1), &model_.Mem));
	}

	// MV1TermReadModel が DXFREE で消すので、DXALLOC で確保する。
	static wchar_t* Duplicate(const std::wstring& text)
	{
		auto* out = static_cast<wchar_t*>(DXALLOC((text.size() + 1) * sizeof(wchar_t)));
		if (out != nullptr)
		{
			std::copy_n(text.c_str(), text.size() + 1, out);
		}
		return out;
	}

	bool SetNames()
	{
		model_.FilePath = Duplicate(document_.source.wstring());
		model_.Name = Duplicate(Utf8ToWide(document_.name));
		return model_.FilePath != nullptr && model_.Name != nullptr;
	}

	bool AddTextures()
	{
		textures_.assign(document_.textures.size(), nullptr);
		for (std::size_t i = 0; i < document_.textures.size(); ++i)
		{
			if (i >= options_.texture_paths.size() || options_.texture_paths[i].empty())
			{
				continue;
			}
			const Texture& source = document_.textures[i];
			const std::wstring path = Utf8ToPath(options_.texture_paths[i]).wstring();
			const std::wstring alpha = i < options_.alpha_paths.size()
			                               ? Utf8ToPath(options_.alpha_paths[i]).wstring()
			                               : std::wstring();
			DxLib::MV1_TEXTURE_R* texture = DxLib::MV1RAddTextureW(
			    &model_, Utf8ToWide(source.name).c_str(), path.c_str(),
			    alpha.empty() ? nullptr : alpha.c_str(), source.height_map ? TRUE : FALSE, 0.1f,
			    false);
			if (texture == nullptr)
			{
				return false;
			}
			texture->AddressModeU = source.wrap_u ? DX_TEXADDRESS_WRAP : DX_TEXADDRESS_CLAMP;
			texture->AddressModeV = source.wrap_v ? DX_TEXADDRESS_WRAP : DX_TEXADDRESS_CLAMP;
			texture->FilterMode = static_cast<int>(source.filter);
			texture->ScaleU = source.uv_scale.x;
			texture->ScaleV = source.uv_scale.y;
			textures_[i] = texture;
		}
		return true;
	}

	bool AddMaterials()
	{
		const auto assign = [this](const Material& material, TextureSlot slot, int& count,
		                           DxLib::MV1_TEXTURE_R** list)
		{
			const int index = material.texture(slot);
			if (index != kNone && textures_[index] != nullptr)
			{
				list[count++] = textures_[index];
			}
		};
		for (const Material& source : document_.materials)
		{
			DxLib::MV1_MATERIAL_R* material =
			    DxLib::MV1RAddMaterialW(&model_, Utf8ToWide(source.name).c_str());
			if (material == nullptr)
			{
				return false;
			}
			material->Diffuse = ToDxColor(source.diffuse);
			material->Ambient = ToDxColor(source.ambient);
			material->Specular = ToDxColor(source.specular);
			material->Emissive = ToDxColor(source.emissive);
			material->Power = source.power;
			material->DisableBackCulling = source.double_sided ? TRUE : FALSE;
			assign(source, TextureSlot::kDiffuse, material->DiffuseTexNum, material->DiffuseTexs);
			assign(source, TextureSlot::kSpecular, material->SpecularTexNum,
			       material->SpecularTexs);
			assign(source, TextureSlot::kNormal, material->NormalTexNum, material->NormalTexs);
			assign(source, TextureSlot::kEmissive, material->EmissiveTexNum,
			       material->EmissiveTexs);
			assign(source, TextureSlot::kRoughness, material->ShininessTexNum,
			       material->ShininessTexs);
			assign(source, TextureSlot::kMetallic, material->ReflectionFactorTexNum,
			       material->ReflectionFactorTexs);
			material->DrawBlendMode = static_cast<int>(source.blend);
			material->DrawBlendParam = source.blend_strength;
			SetToon(source.toon, *material);
			materials_.push_back(material);
		}
		return true;
	}

	void SetToon(const Toon& source, DxLib::MV1_MATERIAL_R& material)
	{
		if (!source.enabled)
		{
			return;
		}
		material.Type = DX_MATERIAL_TYPE_TOON;
		DxLib::MV1_TEXTURE_R** textures[kToonSlotCount] = {&material.DiffuseGradTexture,
		                                                   &material.SpecularGradTexture,
		                                                   &material.SphereMapTexture};
		int* blends[kToonSlotCount] = {&material.DiffuseGradBlendType,
		                               &material.SpecularGradBlendType,
		                               &material.SphereMapBlendType};
		for (int slot = 0; slot < kToonSlotCount; ++slot)
		{
			const int index = source.textures[slot];
			if (index != kNone)
			{
				*textures[slot] = textures_[index];
			}
			*blends[slot] = ToDxBlend(source.blends[slot]);
		}
		material.OutLineWidth = source.outline_width;
		material.OutLineDotWidth = source.outline_dots;
		material.OutLineColor = ToDxColor(source.outline_color);
	}

	bool AddFrames()
	{
		for (const Node& source : document_.nodes)
		{
			DxLib::MV1_FRAME_R* parent = source.parent == kNone ? nullptr : frames_[source.parent];
			DxLib::MV1_FRAME_R* frame =
			    DxLib::MV1RAddFrameW(&model_, Utf8ToWide(source.name).c_str(), parent);
			if (frame == nullptr)
			{
				return false;
			}
			frame->Translate = ToDx(source.translation);
			frame->Scale = ToDx(source.scale);
			frame->Rotate = ToDx(ToEulerXyz(source.rotation));
			frame->RotateOrder = MV1_ROTATE_ORDER_XYZ;
			frame->Visible = source.visible ? 1 : 0;
			frames_.push_back(frame);
		}
		return true;
	}

	bool AddMeshes()
	{
		shapes_.resize(document_.meshes.size());
		for (std::size_t i = 0; i < document_.meshes.size(); ++i)
		{
			const Mesh& source = document_.meshes[i];
			if (source.triangle_count() == 0)
			{
				continue;
			}
			DxLib::MV1_MESH_R* mesh = DxLib::MV1RAddMesh(&model_, frames_[source.node]);
			if (mesh == nullptr || !FillGeometry(source, *mesh) || !FillSkin(source, *mesh) ||
			    !FillShapes(source, *mesh, shapes_[i]))
			{
				return false;
			}
		}
		return true;
	}

	bool FillGeometry(const Mesh& source, DxLib::MV1_MESH_R& mesh)
	{
		const std::size_t corners = source.indices.size();
		const auto triangles = static_cast<int>(source.triangle_count());
		if (DxLib::MV1RSetupMeshFaceBuffer(&model_, &mesh, triangles, 3) < 0)
		{
			return false;
		}

		mesh.PositionNum = static_cast<DWORD>(source.positions.size());
		mesh.Positions = Allocate<VECTOR>(source.positions.size());
		if (mesh.Positions == nullptr)
		{
			return false;
		}
		std::transform(source.positions.begin(), source.positions.end(), mesh.Positions,
		               [](const Vec3& v) { return ToDx(v); });

		if (!source.outline_scales.empty())
		{
			mesh.PositionToonOutLineScale = Allocate<float>(source.positions.size());
			if (mesh.PositionToonOutLineScale == nullptr)
			{
				return false;
			}
			std::ranges::copy(source.outline_scales, mesh.PositionToonOutLineScale);
		}

		if (!source.normals.empty())
		{
			mesh.NormalNum = static_cast<DWORD>(corners);
			mesh.Normals = Allocate<VECTOR>(corners);
			if (mesh.Normals == nullptr)
			{
				return false;
			}
			std::transform(source.normals.begin(), source.normals.end(), mesh.Normals,
			               [](const Vec3& v) { return ToDx(v); });
		}
		if (!source.colors.empty())
		{
			mesh.VertexColorNum = static_cast<DWORD>(corners);
			mesh.VertexColors = Allocate<COLOR_F>(corners);
			if (mesh.VertexColors == nullptr)
			{
				return false;
			}
			// DX ライブラリは頂点カラーを使うとマテリアルの色を見ないので、先にかけておく。
			for (std::size_t i = 0; i < corners; ++i)
			{
				const std::uint32_t slot =
				    source.triangle_materials.empty() ? 0 : source.triangle_materials[i / 3];
				const Vec4 base = source.materials.empty()
				                      ? Vec4{1, 1, 1, 1}
				                      : document_.materials[source.materials[slot]].diffuse;
				const Vec4& color = source.colors[i];
				mesh.VertexColors[i] = {color.x * base.x, color.y * base.y, color.z * base.z,
				                        color.w * base.w};
			}
		}
		for (int set = 0; set < kMaxUvSets; ++set)
		{
			const std::vector<Vec2>& uvs = source.uvs[set];
			if (uvs.empty())
			{
				continue;
			}
			mesh.UVNum[set] = static_cast<DWORD>(corners);
			mesh.UVs[set] = Allocate<FLOAT4>(corners);
			if (mesh.UVs[set] == nullptr)
			{
				return false;
			}
			std::transform(uvs.begin(), uvs.end(), mesh.UVs[set],
			               [](const Vec2& v) {
				               return FLOAT4{v.x, v.y, 0.0f, 0.0f};
			               });
		}

		for (int material : source.materials)
		{
			if (mesh.MaterialNum >= MV1_READ_MAX_MESH_MATERIAL_NUM)
			{
				return false;
			}
			mesh.Materials[mesh.MaterialNum++] = materials_[material];
		}

		for (DWORD t = 0; t < mesh.FaceNum; ++t)
		{
			DxLib::MV1_MESHFACE_R& face = mesh.Faces[t];
			face.IndexNum = 3;
			face.MaterialIndex =
			    source.triangle_materials.empty() ? 0 : source.triangle_materials[t];
			for (DWORD c = 0; c < 3; ++c)
			{
				const DWORD corner = t * 3 + c;
				face.VertexIndex[c] = source.indices[corner];
				face.NormalIndex[c] = corner;
				face.VertexColorIndex[c] = corner;
				for (int set = 0; set < kMaxUvSets; ++set)
				{
					face.UVIndex[set][c] = corner;
				}
			}
		}
		return true;
	}

	bool AddSkinWeight(DxLib::MV1_MESH_R& mesh,
	                   int frame,
	                   const Mat4& inverse_bind,
	                   std::span<const VertexWeight> weights)
	{
		if (weights.empty())
		{
			return true;
		}
		if (mesh.SkinWeightsNum >= MV1_READ_MAX_MESH_SKINWEIGHT_NUM)
		{
			return false;
		}
		DxLib::MV1_SKIN_WEIGHT_R* skin = DxLib::MV1RAddSkinWeight(&model_);
		if (skin == nullptr)
		{
			return false;
		}
		skin->ModelLocalMatrix = ToDx(inverse_bind);
		skin->TargetFrame = static_cast<DWORD>(frame);
		skin->DataNum = static_cast<DWORD>(weights.size());
		skin->Data = Allocate<DxLib::MV1_SKIN_WEIGHT_ONE_R>(weights.size());
		if (skin->Data == nullptr)
		{
			return false;
		}
		std::transform(weights.begin(), weights.end(), skin->Data,
		               [](const VertexWeight& w) {
			               return DxLib::MV1_SKIN_WEIGHT_ONE_R{w.vertex, w.weight};
		               });
		mesh.SkinWeights[mesh.SkinWeightsNum++] = skin;
		return true;
	}

	bool FillSkin(const Mesh& source, DxLib::MV1_MESH_R& mesh)
	{
		if (source.skin.empty())
		{
			return true;
		}
		std::vector<bool> weighted(source.positions.size(), false);
		for (const SkinBone& bone : source.skin)
		{
			if (!AddSkinWeight(mesh, bone.node, bone.inverse_bind, bone.weights))
			{
				return false;
			}
			for (const VertexWeight& w : bone.weights)
			{
				weighted[w.vertex] = true;
			}
		}
		// どのボーンにも付いていない頂点は、メッシュのノードに付いて動かす。
		std::vector<VertexWeight> rest;
		for (std::uint32_t v = 0; v < weighted.size(); ++v)
		{
			if (!weighted[v])
			{
				rest.push_back({v, 1.0f});
			}
		}
		return AddSkinWeight(mesh, source.node, {}, rest);
	}

	// shapes には、シェイプごとの、フレームの中での番号を入れる。書き出さないものは kNone。
	bool FillShapes(const Mesh& source, DxLib::MV1_MESH_R& mesh, std::vector<int>& shapes)
	{
		for (const Shape& shape : source.shapes)
		{
			shapes.push_back(kNone);
			if (shape.deltas.empty())
			{
				continue;
			}
			DxLib::MV1_SHAPE_R* out =
			    DxLib::MV1RAddShapeW(&model_, Utf8ToWide(shape.name).c_str(), frames_[source.node]);
			if (out == nullptr)
			{
				return false;
			}
			out->TargetMesh = &mesh;
			out->ValidVertexNormal = shape.has_normals ? TRUE : FALSE;
			out->VertexNum = static_cast<int>(shape.deltas.size());
			out->Vertex = Allocate<DxLib::MV1_SHAPE_VERTEX_R>(shape.deltas.size());
			if (out->Vertex == nullptr)
			{
				return false;
			}
			std::transform(shape.deltas.begin(), shape.deltas.end(), out->Vertex,
			               [](const ShapeDelta& d)
			               {
				               return DxLib::MV1_SHAPE_VERTEX_R{static_cast<int>(d.vertex),
				                                                ToDx(d.position), ToDx(d.normal)};
			               });
			shapes.back() = frames_[source.node]->ShapeNum - 1;
		}
		return true;
	}

	// キーの値と時刻を 1 つの領域に並べる。DX ライブラリのローダーと同じ置き方。
	template <class Out, class T, class Convert>
	bool AddKeys(DxLib::MV1_ANIM_R& anim,
	             int data_type,
	             int key_type,
	             const std::vector<Key<T>>& keys,
	             float length,
	             Out*& values,
	             float*& times,
	             DxLib::MV1_ANIMKEYSET_R*& set,
	             Convert convert)
	{
		set = DxLib::MV1RAddAnimKeySet(&model_, &anim);
		if (set == nullptr)
		{
			return false;
		}
		const std::size_t bytes = (sizeof(Out) + sizeof(float)) * keys.size();
		auto* buffer = Allocate<unsigned char>(bytes);
		if (buffer == nullptr)
		{
			return false;
		}
		values = reinterpret_cast<Out*>(buffer);
		times = reinterpret_cast<float*>(buffer + sizeof(Out) * keys.size());
		for (std::size_t i = 0; i < keys.size(); ++i)
		{
			values[i] = convert(keys[i].value);
			times[i] = keys[i].time;
		}
		set->DataType = static_cast<char>(data_type);
		set->Type = static_cast<char>(key_type);
		set->TimeType = MV1_ANIMKEY_TIME_TYPE_KEY;
		set->Num = static_cast<int>(keys.size());
		set->TotalTime = length;
		set->KeyTime = times;
		model_.AnimKeyDataSize += static_cast<DWORD>(bytes);
		return true;
	}

	bool AddLinearKeys(DxLib::MV1_ANIM_R& anim,
	                   int data_type,
	                   const std::vector<Key<float>>& keys,
	                   float length,
	                   DxLib::MV1_ANIMKEYSET_R*& set)
	{
		float* values = nullptr;
		float* times = nullptr;
		if (!AddKeys(anim, data_type, MV1_ANIMKEY_TYPE_LINEAR, keys, length, values, times, set,
		             [](float v) { return v; }))
		{
			return false;
		}
		set->KeyLinear = values;
		return true;
	}

	// X・Y・Z をまとめた形で渡すと、DX ライブラリが自分で分けてキーを減らすが、
	// 等間隔のキーを減らしたときに時刻が壊れる (3.25a)。先に分けて、減らしておく。
	// x_type は X の種類。Y と Z はその次に並んでいる。
	// neutral は、アニメーションが無いとみなされる値。
	bool AddVectorKeys(DxLib::MV1_ANIM_R& anim,
	                   int x_type,
	                   const std::vector<Key<Vec3>>& keys,
	                   float neutral,
	                   float length)
	{
		if (keys.empty())
		{
			return true;
		}
		auto axes = SplitAndReduce(BakeEasing(keys), kKeyTolerance);
		for (Key<float>& key : axes[0])
		{
			key.value += key.value == neutral ? kNudge : 0.0f;
		}
		for (int i = 0; i < 3; ++i)
		{
			DxLib::MV1_ANIMKEYSET_R* set = nullptr;
			if (!AddLinearKeys(anim, x_type + i, axes[i], length, set))
			{
				return false;
			}
		}
		return true;
	}

	bool AddRotationKeys(DxLib::MV1_ANIM_R& anim, const std::vector<Key<Quat>>& keys, float length)
	{
		if (keys.empty())
		{
			return true;
		}
		FLOAT4* values = nullptr;
		float* times = nullptr;
		DxLib::MV1_ANIMKEYSET_R* set = nullptr;
		// VMD のクォータニオンは球面線形補間される。X ファイルの型は行列の線形補間。
		if (!AddKeys(anim, MV1_ANIMKEY_DATATYPE_ROTATE, MV1_ANIMKEY_TYPE_QUATERNION_VMD, keys,
		             length, values, times, set,
		             [](const Quat& q)
		             {
			             const bool still = q.x == 0.0f && q.y == 0.0f && q.z == 0.0f;
			             return FLOAT4{still ? kNudge : q.x, q.y, q.z, q.w};
		             }))
		{
			return false;
		}
		set->KeyFloat4 = values;
		return true;
	}

	// shape_index は、アニメの対象のフレームの中での番号 (モデル全体での番号ではない)。
	bool AddShapeKeys(DxLib::MV1_ANIM_R& anim,
	                  int shape_index,
	                  const std::vector<Key<float>>& keys,
	                  float length)
	{
		DxLib::MV1_ANIMKEYSET_R* set = nullptr;
		if (!AddLinearKeys(anim, MV1_ANIMKEY_DATATYPE_SHAPE,
		                   ReduceKeys(BakeEasing(keys), kKeyTolerance), length, set))
		{
			return false;
		}
		set->TargetShapeIndex = shape_index;
		return true;
	}

	bool AddClips()
	{
		for (const Clip& clip : document_.clips)
		{
			DxLib::MV1_ANIMSET_R* animation =
			    DxLib::MV1RAddAnimSetW(&model_, Utf8ToWide(clip.name).c_str());
			if (animation == nullptr)
			{
				return false;
			}
			animation->StartTime = 0.0f;
			animation->EndTime = clip.length;
			animation->IsLoopAnim = clip.loop ? 1 : 0;
			animation->IsAddAnim = clip.additive ? 1 : 0;

			// 1 つのノードの動きは、シェイプも含めて 1 つにまとめる。
			std::vector<DxLib::MV1_ANIM_R*> anims(frames_.size(), nullptr);
			const auto anim_of = [&](int node)
			{
				DxLib::MV1_ANIM_R*& anim = anims[node];
				if (anim == nullptr)
				{
					anim = DxLib::MV1RAddAnim(&model_, animation);
					if (anim != nullptr)
					{
						anim->TargetFrameIndex = node;
						anim->MaxTime = clip.length;
						anim->RotateOrder = MV1_ROTATE_ORDER_XYZ;
					}
				}
				return anim;
			};
			for (const NodeTrack& track : clip.tracks)
			{
				if (track.empty())
				{
					continue;
				}
				DxLib::MV1_ANIM_R* anim = anim_of(track.node);
				if (anim == nullptr ||
				    !AddVectorKeys(*anim, MV1_ANIMKEY_DATATYPE_TRANSLATE_X, track.translation,
				                   0.0f, clip.length) ||
				    !AddRotationKeys(*anim,
				                     ReduceKeys(BakeEasing(track.rotation), kKeyTolerance),
				                     clip.length) ||
				    !AddVectorKeys(*anim, MV1_ANIMKEY_DATATYPE_SCALE_X, track.scale, 1.0f,
				                   clip.length))
				{
					return false;
				}
			}
			for (const ShapeTrack& track : clip.shape_tracks)
			{
				const int shape =
				    shapes_[track.mesh].empty() ? kNone : shapes_[track.mesh][track.shape];
				if (shape == kNone || track.weight.empty())
				{
					continue;
				}
				DxLib::MV1_ANIM_R* anim = anim_of(document_.meshes[track.mesh].node);
				if (anim == nullptr || !AddShapeKeys(*anim, shape, track.weight, clip.length))
				{
					return false;
				}
			}
		}
		return true;
	}

	bool AddPhysics()
	{
		for (const RigidBody& source : document_.rigid_bodies)
		{
			DxLib::MV1_PHYSICS_RIGIDBODY_R* body = DxLib::MV1RAddPhysicsRididBodyW(
			    &model_, Utf8ToWide(source.name).c_str(), frames_[source.node]);
			if (body == nullptr)
			{
				return false;
			}
			body->RigidBodyGroupIndex = source.group;
			body->RigidBodyGroupTarget = source.collides_with;
			body->ShapeType = static_cast<int>(source.shape);
			body->ShapeW = source.size.x;
			body->ShapeH = source.size.y;
			body->ShapeD = source.size.z;
			body->Position = ToDx(source.position);
			body->Rotation = ToDx(source.rotation);
			body->RigidBodyWeight = source.mass;
			body->RigidBodyPosDim = source.linear_damping;
			body->RigidBodyRotDim = source.angular_damping;
			body->RigidBodyRecoil = source.restitution;
			body->RigidBodyFriction = source.friction;
			body->RigidBodyType = static_cast<int>(source.motion);
			body->NoCopyToBone = FALSE;
		}
		for (const Joint& source : document_.joints)
		{
			DxLib::MV1_PHYSICS_JOINT_R* joint =
			    DxLib::MV1RAddPhysicsJointW(&model_, Utf8ToWide(source.name).c_str());
			if (joint == nullptr)
			{
				return false;
			}
			joint->RigidBodyA = static_cast<DWORD>(source.body_a);
			joint->RigidBodyB = static_cast<DWORD>(source.body_b);
			joint->Position = ToDx(source.position);
			joint->Rotation = ToDx(source.rotation);
			joint->ConstrainPosition1 = ToDx(source.move_min);
			joint->ConstrainPosition2 = ToDx(source.move_max);
			joint->ConstrainRotation1 = ToDx(source.turn_min);
			joint->ConstrainRotation2 = ToDx(source.turn_max);
			joint->SpringPosition = ToDx(source.move_spring);
			joint->SpringRotation = ToDx(source.turn_spring);
		}
		return true;
	}

	const ModelDocument& document_;
	const BuildOptions& options_;
	DxLib::MV1_MODEL_R model_;
	std::vector<DxLib::MV1_TEXTURE_R*> textures_;
	std::vector<DxLib::MV1_MATERIAL_R*> materials_;
	std::vector<DxLib::MV1_FRAME_R*> frames_;
	// メッシュとシェイプの番号ごとの、フレームの中での番号。書き出さないシェイプは kNone。
	std::vector<std::vector<int>> shapes_;
};

}  // namespace

Result<Mv1Model> BuildModel(const ModelDocument& document, const BuildOptions& options)
{
	if (document.nodes.empty())
	{
		return Error{"モデルにノードが 1 つもありません"};
	}
	if (DxLib::Graphics_Hardware_Shader_ModelCode_Init_PF() < 0)
	{
		return Error{"モデル用のシェーダーを用意できませんでした"};
	}
	const ScopedCurrentDirectory directory(options.base_directory);
	const int base = Builder(document, options).Build();
	if (base < 0)
	{
		return Error{"DX ライブラリのモデルを組み立てられませんでした"};
	}
	DxLib::MV1_SetupVertexBufferBase_PF(base, 1, FALSE);

	const int handle = DxLib::MV1AddModel(FALSE);
	if (handle < 0 || DxLib::MV1MakeModel(handle, base, FALSE) < 0)
	{
		if (handle >= 0)
		{
			DxLib::MV1SubModel(handle);
		}
		DxLib::MV1SubModelBase(base);
		return Error{"DX ライブラリのモデルハンドルを作れませんでした"};
	}
	for (const Mesh& mesh : document.meshes)
	{
		// 全部が白なら、マテリアルの色をそのまま使う。
		const bool colored = std::ranges::any_of(mesh.colors, [](const Vec4& color)
		                                         { return color != Vec4{1, 1, 1, 1}; });
		for (int i = 0; colored && i < DxLib::MV1GetFrameMeshNum(handle, mesh.node); ++i)
		{
			DxLib::MV1SetMeshUseVertDifColor(handle, DxLib::MV1GetFrameMesh(handle, mesh.node, i),
			                                 TRUE);
		}
	}
	return Mv1Model(handle);
}

}  // namespace dxe
