#include "dxe/read_mv1.h"

#include <algorithm>
#include <cmath>

#include "DxLib.h"
#include "dxe/import.h"
#include "dxe/keys.h"
#include "dxe/text.h"
#include "read_geometry.h"

namespace dxe
{

namespace
{

Vec4 ToVec4(const COLOR_F& c) { return {c.r, c.g, c.b, c.a}; }

COLOR_F ToDxColor(const Vec4& v) { return {v.x, v.y, v.z, v.w}; }

Vec3 ToVec3(const VECTOR& v) { return {v.x, v.y, v.z}; }

Mat4 ToMat4(const MATRIX& m)
{
	Mat4 out;
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			out.m[r][c] = m.m[r][c];
		}
	}
	return out;
}

std::string ToUtf8(const TCHAR* text) { return text == nullptr ? std::string() : WideToUtf8(text); }

// マテリアルを使っているメッシュが、全部両面表示か。
bool IsDoubleSided(int handle, int material)
{
	bool found = false;
	for (int i = 0; i < MV1GetMeshNum(handle); ++i)
	{
		if (MV1GetMeshMaterial(handle, i) == material)
		{
			found = true;
			if (MV1GetMeshBackCulling(handle, i) != DX_CULLING_NONE)
			{
				return false;
			}
		}
	}
	return found;
}

// キーのある時刻。向きが角度や行列で入っているときは、間の動き方が違うので 1 フレームごとにも見る。
std::vector<float> SampleTimes(int handle, int clip, int target, float length)
{
	std::vector<float> times = {0.0f};
	bool every_frame = false;
	for (int k = 0; k < MV1GetAnimTargetFrameKeySetNum(handle, clip, target); ++k)
	{
		const int set = MV1GetAnimTargetFrameKeySet(handle, clip, target, k);
		const int type = MV1GetAnimKeySetType(handle, set);
		const bool simple = type == MV1_ANIMKEY_TYPE_QUATERNION_VMD ||
		                    type == MV1_ANIMKEY_TYPE_VECTOR || type == MV1_ANIMKEY_TYPE_LINEAR;
		every_frame = every_frame || !simple;
		for (int i = 0; i < MV1GetAnimKeySetDataNum(handle, set); ++i)
		{
			times.push_back(std::clamp(MV1GetAnimKeyDataTime(handle, set, i), 0.0f, length));
		}
	}
	for (float time = 1.0f; every_frame && time < length; time += 1.0f)
	{
		times.push_back(time);
	}
	times.push_back(length);
	std::ranges::sort(times);
	times.erase(std::ranges::unique(times).begin(), times.end());
	return times;
}

// 向きが同じでも符号が逆のことがあるので、前のキーにそろえる。
Quat Near(const Quat& q, const Quat& previous)
{
	const float dot = q.x * previous.x + q.y * previous.y + q.z * previous.z + q.w * previous.w;
	return dot < 0.0f ? Quat{-q.x, -q.y, -q.z, -q.w} : q;
}

float AngleBetween(const Quat& a, const Quat& b)
{
	const Quat d = Conjugate(a) * b;
	return 2.0f * std::asin(std::min(Length({d.x, d.y, d.z}), 1.0f));
}

// 角度で入っている回転は、途中の向きが球面の補間とずれる。ずれが大きい所だけ、間のキーを足す。
template <class PoseAt>
void AddBetween(const PoseAt& pose_at, std::vector<Key<Quat>>& keys, const Key<Quat>& next)
{
	constexpr float kTolerance = 5e-4f;
	constexpr float kShortest = 0.2f;
	const Key<Quat> last = keys.back();
	if (next.time - last.time < kShortest)
	{
		return;
	}
	const float time = (last.time + next.time) * 0.5f;
	const Quat middle = Near(pose_at(time).rotation, last.value);
	if (AngleBetween(Slerp(last.value, next.value, 0.5f), middle) > kTolerance)
	{
		AddBetween(pose_at, keys, {time, middle});
		keys.push_back({time, middle});
		AddBetween(pose_at, keys, next);
	}
}

std::vector<Key<Vec3>> Simplify(const std::vector<Key<Vec3>>& keys, const Vec3& rest)
{
	constexpr float kTolerance = 1e-5f;
	const auto axes = SplitAndReduce(keys, kTolerance);
	std::vector<float> times;
	for (const auto& axis : axes)
	{
		for (const Key<float>& key : axis)
		{
			times.push_back(key.time);
		}
	}
	std::ranges::sort(times);
	times.erase(std::ranges::unique(times).begin(), times.end());
	std::vector<Key<Vec3>> out;
	for (const float time : times)
	{
		out.push_back({time, SampleKeys(keys, time, rest)});
	}
	const bool still = out.size() == 1 && Length(out[0].value - rest) < 1e-4f;
	return still ? std::vector<Key<Vec3>>() : out;
}

// 実際に再生して、ノードごとの動きを読む。キーの入り方の種類によらずに読める。
void ReadTracks(int handle, int index, Clip& clip, const std::vector<Node>& nodes)
{
	const int attached = MV1AttachAnim(handle, index);
	if (attached < 0)
	{
		return;
	}
	for (int target = 0; target < MV1GetAnimTargetFrameNum(handle, index); ++target)
	{
		const int node = MV1GetAnimTargetFrame(handle, index, target);
		if (node < 0 || node >= static_cast<int>(nodes.size()))
		{
			continue;
		}
		std::vector<Key<Vec3>> translation;
		std::vector<Key<Quat>> rotation;
		std::vector<Key<Vec3>> scale;
		const auto pose_at = [&](float time)
		{
			MV1SetAttachAnimTime(handle, attached, time);
			return Decompose(ToMat4(MV1GetFrameLocalMatrix(handle, node)));
		};
		for (const float time : SampleTimes(handle, index, target, clip.length))
		{
			const Transform pose = pose_at(time);
			const Quat turn =
			    rotation.empty() ? pose.rotation : Near(pose.rotation, rotation.back().value);
			if (!rotation.empty())
			{
				AddBetween(pose_at, rotation, {time, turn});
			}
			translation.push_back({time, pose.translation});
			rotation.push_back({time, turn});
			scale.push_back({time, pose.scale});
		}
		NodeTrack track;
		track.node = node;
		track.translation = Simplify(translation, nodes[node].translation);
		track.rotation = ReduceKeys(rotation, 1e-5f);
		track.scale = Simplify(scale, nodes[node].scale);
		clip.tracks.push_back(std::move(track));
	}
	MV1DetachAnim(handle, attached);
}

struct SlotFunctions
{
	int (*get)(int, int);
	int (*set)(int, int, int);
};

constexpr std::array<SlotFunctions, kTextureSlotCount> kSlots = {{
    {MV1GetMaterialDifMapTexture, MV1SetMaterialDifMapTexture},
    {MV1GetMaterialSpcMapTexture, MV1SetMaterialSpcMapTexture},
    {MV1GetMaterialNormalMapTexture, MV1SetMaterialNormalMapTexture},
    {MV1GetMaterialEmissiveMapTexture, MV1SetMaterialEmissiveMapTexture},
    {MV1GetMaterialShininessMapTexture, MV1SetMaterialShininessMapTexture},
    {MV1GetMaterialReflectionFactorMapTexture, MV1SetMaterialReflectionFactorMapTexture},
}};

constexpr std::array<SlotFunctions, kToonSlotCount> kToonSlots = {{
    {MV1GetMaterialDifGradTexture, MV1SetMaterialDifGradTexture},
    {MV1GetMaterialSpcGradTexture, MV1SetMaterialSpcGradTexture},
    {MV1GetMaterialSphereMapTexture, MV1SetMaterialSphereMapTexture},
}};
constexpr std::array<SlotFunctions, kToonSlotCount> kToonBlends = {{
    {MV1GetMaterialDifGradBlendType, MV1SetMaterialDifGradBlendType},
    {MV1GetMaterialSpcGradBlendType, MV1SetMaterialSpcGradBlendType},
    {MV1GetMaterialSphereMapBlendType, MV1SetMaterialSphereMapBlendType},
}};

LayerBlend FromDxBlend(int blend)
{
	return blend == DX_MATERIAL_BLENDTYPE_ADDITIVE   ? LayerBlend::kAdd
	       : blend == DX_MATERIAL_BLENDTYPE_MODULATE ? LayerBlend::kMultiply
	                                                 : LayerBlend::kReplace;
}

int ToDxBlend(LayerBlend blend)
{
	return blend == LayerBlend::kAdd        ? DX_MATERIAL_BLENDTYPE_ADDITIVE
	       : blend == LayerBlend::kMultiply ? DX_MATERIAL_BLENDTYPE_MODULATE
	                                        : DX_MATERIAL_BLENDTYPE_TRANSLUCENT;
}

bool IsToon(int type) { return type == DX_MATERIAL_TYPE_TOON || type == DX_MATERIAL_TYPE_TOON_2; }

Toon ReadToon(int handle, int material, int texture_count)
{
	Toon toon;
	toon.enabled = IsToon(MV1GetMaterialType(handle, material));
	if (!toon.enabled)
	{
		return toon;
	}
	for (int slot = 0; slot < kToonSlotCount; ++slot)
	{
		// DX ライブラリに入っている画像は、マイナスなどの特別な番号になる。
		const int texture = kToonSlots[slot].get(handle, material);
		toon.textures[slot] = texture >= 0 && texture < texture_count ? texture : kNone;
		toon.blends[slot] = FromDxBlend(kToonBlends[slot].get(handle, material));
	}
	toon.outline_width = MV1GetMaterialOutLineWidth(handle, material);
	toon.outline_dots = MV1GetMaterialOutLineDotWidth(handle, material);
	toon.outline_color = ToVec4(MV1GetMaterialOutLineColor(handle, material));
	return toon;
}

}  // namespace

ModelDocument ReadMv1(const Mv1Model& model, const std::filesystem::path& path)
{
	const int handle = model.handle();
	ModelDocument document;
	document.name = PathToUtf8(path.stem());
	document.source = path;

	for (int i = 0; i < MV1GetFrameNum(handle); ++i)
	{
		const Transform transform = Decompose(ToMat4(MV1GetFrameBaseLocalMatrix(handle, i)));
		Node node;
		node.name = ToUtf8(MV1GetFrameName(handle, i));
		node.parent = std::max(MV1GetFrameParent(handle, i), kNone);
		node.translation = transform.translation;
		node.rotation = transform.rotation;
		node.scale = transform.scale;
		node.visible = MV1GetFrameVisible(handle, i) != FALSE;
		document.nodes.push_back(std::move(node));
	}

	for (int i = 0; i < MV1GetTextureNum(handle); ++i)
	{
		Texture texture;
		texture.name = ToUtf8(MV1GetTextureName(handle, i));
		texture.source_path = ToUtf8(MV1GetTextureColorFilePath(handle, i));
		texture.file = FindTextureFile(path, {texture.source_path});
		texture.alpha_source_path = ToUtf8(MV1GetTextureAlphaFilePath(handle, i));
		if (texture.has_alpha_image())
		{
			texture.alpha_file = FindTextureFile(path, {texture.alpha_source_path});
		}
		texture.wrap_u = MV1GetTextureAddressModeU(handle, i) == DX_TEXADDRESS_WRAP;
		texture.wrap_v = MV1GetTextureAddressModeV(handle, i) == DX_TEXADDRESS_WRAP;
		texture.filter = static_cast<TextureFilter>(
		    std::clamp(MV1GetTextureSampleFilterMode(handle, i), 0, 2));
		document.textures.push_back(std::move(texture));
	}

	for (int i = 0; i < MV1GetMaterialNum(handle); ++i)
	{
		Material material;
		material.name = ToUtf8(MV1GetMaterialName(handle, i));
		material.diffuse = ToVec4(MV1GetMaterialDifColor(handle, i));
		material.ambient = ToVec4(MV1GetMaterialAmbColor(handle, i));
		material.specular = ToVec4(MV1GetMaterialSpcColor(handle, i));
		material.emissive = ToVec4(MV1GetMaterialEmiColor(handle, i));
		material.power = MV1GetMaterialSpcPower(handle, i);
		material.double_sided = IsDoubleSided(handle, i);
		for (int slot = 0; slot < kTextureSlotCount; ++slot)
		{
			material.textures[slot] = std::max(kSlots[slot].get(handle, i), kNone);
		}
		const int blend = MV1GetMaterialDrawBlendMode(handle, i);
		material.blend = blend >= 0 && blend <= static_cast<int>(BlendMode::kMultiply)
		                     ? static_cast<BlendMode>(blend)
		                     : BlendMode::kNone;
		material.blend_strength = MV1GetMaterialDrawBlendParam(handle, i);
		material.toon = ReadToon(handle, i, static_cast<int>(document.textures.size()));
		document.materials.push_back(std::move(material));
	}

	for (int i = 0; i < MV1GetAnimNum(handle); ++i)
	{
		Clip clip;
		clip.name = ToUtf8(MV1GetAnimName(handle, i));
		clip.length = MV1GetAnimTotalTime(handle, i);
		ReadTracks(handle, i, clip, document.nodes);
		document.clips.push_back(std::move(clip));
	}
	ReadGeometry(handle, document);
	return document;
}

Result<void> WriteMaterials(const Mv1Model& model,
                            const ModelDocument& document,
                            const std::vector<std::string>& texture_paths,
                            const std::vector<std::string>& alpha_paths)
{
	const int handle = model.handle();
	const int texture_count = MV1GetTextureNum(handle);
	std::vector<int> textures;
	for (std::size_t i = 0; i < document.textures.size(); ++i)
	{
		const Texture& texture = document.textures[i];
		const std::wstring path = texture.file.wstring();
		const int index = static_cast<int>(i);
		if (index >= texture_count)
		{
			// 足した画像の番号は返らないが、必ず最後に付く。
			const int added = MV1GetTextureNum(handle);
			const std::wstring alpha = texture.alpha_file.wstring();
			if (path.empty() || MV1AddTexture(handle, Utf8ToWide(texture.name).c_str(), path.c_str(),
			                                  alpha.empty() ? nullptr : alpha.c_str()) < 0)
			{
				return Error{"画像を開けませんでした: " + texture.source_path};
			}
			textures.push_back(added);
			continue;
		}
		textures.push_back(index);
		if (ToUtf8(MV1GetTextureColorFilePath(handle, index)) != texture_paths[i] &&
		    !path.empty() && MV1SetTextureColorFilePath(handle, index, path.c_str()) != 0)
		{
			return Error{"画像を開けませんでした: " + texture.source_path};
		}
		const std::string alpha = i < alpha_paths.size() ? alpha_paths[i] : std::string();
		if (ToUtf8(MV1GetTextureAlphaFilePath(handle, index)) != alpha)
		{
			// 見つからない画像は付けない。外すときは null を渡す。
			const std::wstring file = texture.alpha_file.wstring();
			if ((alpha.empty() || !file.empty()) &&
			    MV1SetTextureAlphaFilePath(handle, index, alpha.empty() ? nullptr : file.c_str()) != 0)
			{
				return Error{"画像を開けませんでした: " + texture.alpha_source_path};
			}
		}
		const auto address = [](bool wrap) { return wrap ? DX_TEXADDRESS_WRAP : DX_TEXADDRESS_CLAMP; };
		if ((MV1GetTextureAddressModeU(handle, index) == DX_TEXADDRESS_WRAP) != texture.wrap_u ||
		    (MV1GetTextureAddressModeV(handle, index) == DX_TEXADDRESS_WRAP) != texture.wrap_v)
		{
			MV1SetTextureAddressMode(handle, index, address(texture.wrap_u),
			                         address(texture.wrap_v));
		}
		MV1SetTextureSampleFilterMode(handle, index, static_cast<int>(texture.filter));
	}

	for (int i = 0; i < static_cast<int>(document.materials.size()); ++i)
	{
		const Material& material = document.materials[i];
		for (int slot = 0; slot < kTextureSlotCount; ++slot)
		{
			const int texture = material.textures[slot];
			const int wanted = texture == kNone ? -1 : textures[texture];
			kSlots[slot].set(handle, i, wanted);
			if (std::max(kSlots[slot].get(handle, i), -1) != wanted)
			{
				return Error{
				    "既存の .mv1 "
				    "のテクスチャは、差しかえはできますが外せません: " +
				    material.name};
			}
		}
		for (int slot = 0; slot < kToonSlotCount; ++slot)
		{
			const int texture = material.toon.textures[slot];
			if (material.toon.enabled && texture != kNone)
			{
				kToonSlots[slot].set(handle, i, textures[texture]);
			}
		}
	}
	WriteMaterialValues(model, document.materials);
	return {};
}

void WriteMaterialValues(const Mv1Model& model, const std::vector<Material>& materials)
{
	const int handle = model.handle();
	const int count = std::min(static_cast<int>(materials.size()), MV1GetMaterialNum(handle));
	for (int i = 0; i < count; ++i)
	{
		const Material& material = materials[i];
		MV1SetMaterialDifColor(handle, i, ToDxColor(material.diffuse));
		MV1SetMaterialAmbColor(handle, i, ToDxColor(material.ambient));
		MV1SetMaterialSpcColor(handle, i, ToDxColor(material.specular));
		MV1SetMaterialEmiColor(handle, i, ToDxColor(material.emissive));
		MV1SetMaterialSpcPower(handle, i, material.power);
		// MMD 互換など、ここで選べない種類と混ぜ方は、元のままにする。
		const int type = MV1GetMaterialType(handle, i);
		if (material.toon.enabled != IsToon(type))
		{
			MV1SetMaterialType(handle, i,
			                   material.toon.enabled ? DX_MATERIAL_TYPE_TOON
			                                         : DX_MATERIAL_TYPE_NORMAL);
		}
		if (material.toon.enabled)
		{
			for (int slot = 0; slot < kToonSlotCount; ++slot)
			{
				kToonBlends[slot].set(handle, i, ToDxBlend(material.toon.blends[slot]));
			}
			MV1SetMaterialOutLineWidth(handle, i, material.toon.outline_width);
			MV1SetMaterialOutLineDotWidth(handle, i, material.toon.outline_dots);
			MV1SetMaterialOutLineColor(handle, i, ToDxColor(material.toon.outline_color));
		}
		if (MV1GetMaterialDrawBlendMode(handle, i) <= static_cast<int>(BlendMode::kMultiply))
		{
			MV1SetMaterialDrawBlendMode(handle, i, static_cast<int>(material.blend));
			MV1SetMaterialDrawBlendParam(handle, i, material.blend_strength);
		}
		if (material.double_sided == IsDoubleSided(handle, i))
		{
			continue;
		}
		for (int m = 0; m < MV1GetMeshNum(handle); ++m)
		{
			if (MV1GetMeshMaterial(handle, m) == i)
			{
				MV1SetMeshBackCulling(handle, m,
				                      material.double_sided ? DX_CULLING_NONE : DX_CULLING_LEFT);
			}
		}
	}
}

}  // namespace dxe
