#include "dxe/recipe.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <set>

#include "dxe/keys.h"
#include "dxe/text.h"

namespace dxe
{

namespace
{

template <class T>
std::vector<std::string> MakeKeys(const std::vector<T>& items)
{
	std::vector<std::string> keys;
	std::set<std::string> used;
	for (const T& item : items)
	{
		std::string key = item.name;
		for (int n = 2; !used.insert(key).second; ++n)
		{
			key = item.name + "#" + std::to_string(n);
		}
		keys.push_back(std::move(key));
	}
	return keys;
}

template <class T>
void ScaleValues(std::vector<Key<T>>& keys, float scale)
{
	for (Key<T>& key : keys)
	{
		key.value = key.value * scale;
	}
}

void ScaleTranslation(Mat4& m, float scale)
{
	for (int c = 0; c < 3; ++c)
	{
		m.m[3][c] *= scale;
	}
}

// 一番上のノードだけを回せば、全体が回る。
void RotateModel(ModelDocument& document, const Quat& rotation)
{
	for (Node& node : document.nodes)
	{
		if (node.parent == kNone)
		{
			node.translation = Rotate(node.translation, rotation);
			node.rotation = Normalize(rotation * node.rotation);
		}
	}
	for (Clip& clip : document.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			if (document.nodes[track.node].parent != kNone)
			{
				continue;
			}
			for (Key<Vec3>& key : track.translation)
			{
				key.value = Rotate(key.value, rotation);
			}
			for (Key<Quat>& key : track.rotation)
			{
				key.value = Normalize(rotation * key.value);
			}
		}
	}
}

void NormalizeWeights(Mesh& mesh)
{
	std::vector<float> total(mesh.positions.size(), 0.0f);
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& w : bone.weights)
		{
			total[w.vertex] += w.weight;
		}
	}
	for (SkinBone& bone : mesh.skin)
	{
		for (VertexWeight& w : bone.weights)
		{
			w.weight = total[w.vertex] > 0.0f ? w.weight / total[w.vertex] : 0.0f;
		}
	}
}

Vec3 Interpolate(const Vec3& a, const Vec3& b, float t) { return Lerp(a, b, t); }

Quat Interpolate(const Quat& a, const Quat& b, float t) { return Slerp(a, b, t); }

float Interpolate(float a, float b, float t) { return a + (b - a) * t; }

template <class T>
T ValueAt(const std::vector<Key<T>>& keys, float time)
{
	const auto next = std::upper_bound(keys.begin(), keys.end(), time,
	                                   [](float t, const Key<T>& key) { return t < key.time; });
	if (next == keys.begin())
	{
		return keys.front().value;
	}
	const auto previous = next - 1;
	if (next == keys.end() || previous->time == time)
	{
		return previous->value;
	}
	return Interpolate(previous->value, next->value,
	                   (time - previous->time) / (next->time - previous->time));
}

template <class T>
void TrimKeys(std::vector<Key<T>>& keys, float start, float end)
{
	if (keys.empty())
	{
		return;
	}
	// 途中で切ると曲線の形が変わるので、先にまっすぐな動きに直しておく。
	keys = BakeEasing(keys);
	std::vector<Key<T>> out;
	out.push_back({0.0f, ValueAt(keys, start)});
	for (const Key<T>& key : keys)
	{
		if (key.time > start && key.time < end)
		{
			out.push_back({key.time - start, key.value});
		}
	}
	if (keys.size() > 1 && end > start)
	{
		out.push_back({end - start, ValueAt(keys, end)});
	}
	keys = std::move(out);
}

class Applier
{
public:
	Applier(const ModelDocument& original,
	        const Recipe& recipe,
	        const std::filesystem::path& directory)
	    : recipe_(recipe), directory_(directory)
	{
		result_.document = original;
	}

	AppliedRecipe Apply()
	{
		// 画像を先に直す。マテリアルの直しは、新しい画像を後ろに足す。
		ReplaceTextures();
		EditMaterials();
		EditClips();
		if (recipe_.scale != 1.0f)
		{
			ScaleModel(result_.document, recipe_.scale);
		}
		if (recipe_.rotation != Vec3{})
		{
			RotateModel(result_.document, FromEulerDegrees(recipe_.rotation));
		}
		for (Mesh& mesh : result_.document.meshes)
		{
			// 9 本以上の骨が付いた頂点があると、DX ライブラリの中で落ちることがある。
			LimitBonesPerVertex(mesh, kMaxBonesPerVertex);
		}
		if (recipe_.normalize_weights)
		{
			std::ranges::for_each(result_.document.meshes, NormalizeWeights);
		}
		return std::move(result_);
	}

private:
	template <class Map, class Use>
	void ForEachEdit(const Map& edits,
	                 const std::vector<std::string>& keys,
	                 const char* kind,
	                 Use use)
	{
		for (const auto& [key, edit] : edits)
		{
			const auto it = std::find(keys.begin(), keys.end(), key);
			if (it == keys.end())
			{
				result_.warnings.push_back(
				    std::string(kind) + "「" + key +
				    "」がモデルの中に見つからないので、直しをかけませんでした");
				continue;
			}
			use(static_cast<int>(it - keys.begin()), edit);
		}
	}

	// 直しに書いたパスの画像。無ければ空。
	std::filesystem::path FindFile(const std::string& path) const
	{
		if (path.empty())
		{
			return {};
		}
		const auto file = (directory_ / Utf8ToPath(path)).lexically_normal();
		std::error_code error;
		return std::filesystem::is_regular_file(file, error) ? file : std::filesystem::path();
	}

	void SetFile(Texture& texture, const std::string& path)
	{
		texture.source_path = path;
		texture.embedded = nullptr;
		texture.file = FindFile(path);
	}

	void ReplaceTextures()
	{
		ForEachEdit(recipe_.textures, TextureKeys(result_.document), "テクスチャ",
		            [this](int index, const std::string& path)
		            { SetFile(result_.document.textures[index], path); });
		ForEachEdit(recipe_.texture_options, TextureKeys(result_.document), "テクスチャ",
		            [this](int index, const TextureOptions& options)
		            {
			            Texture& texture = result_.document.textures[index];
			            texture.wrap_u = options.wrap_u;
			            texture.wrap_v = options.wrap_v;
			            texture.height_map = options.height_map;
			            texture.filter = options.filter;
			            texture.uv_scale = options.uv_scale;
			            if (options.alpha != texture.alpha_source_path)
			            {
				            texture.alpha_source_path = options.alpha;
				            texture.alpha_file = FindFile(options.alpha);
			            }
		            });
	}

	int TextureFor(const std::string& path)
	{
		const auto [it, inserted] =
		    added_.try_emplace(path, static_cast<int>(result_.document.textures.size()));
		if (inserted)
		{
			Texture texture;
			texture.name = PathToUtf8(Utf8ToPath(path).stem());
			SetFile(texture, path);
			result_.document.textures.push_back(std::move(texture));
		}
		return it->second;
	}

	void EditMaterials()
	{
		if (recipe_.clear_emissive)
		{
			for (Material& material : result_.document.materials)
			{
				if (material.texture(TextureSlot::kEmissive) == kNone)
				{
					material.emissive = {};
				}
			}
		}
		if (recipe_.fill_ambient)
		{
			for (Material& material : result_.document.materials)
			{
				if (material.has_black_ambient())
				{
					const Vec4& d = material.diffuse;
					material.ambient = {d.x, d.y, d.z, material.ambient.w};
				}
			}
		}
		ForEachEdit(recipe_.materials, MaterialKeys(result_.document), "マテリアル",
		            [this](int index, const MaterialEdit& edit)
		            {
			            Material& material = result_.document.materials[index];
			            material.diffuse = edit.diffuse.value_or(material.diffuse);
			            material.ambient = edit.ambient.value_or(material.ambient);
			            material.specular = edit.specular.value_or(material.specular);
			            material.emissive = edit.emissive.value_or(material.emissive);
			            material.power = edit.power.value_or(material.power);
			            material.double_sided = edit.double_sided.value_or(material.double_sided);
			            for (int slot = 0; slot < kTextureSlotCount; ++slot)
			            {
				            if (edit.textures[slot])
				            {
					            const std::string& path = *edit.textures[slot];
					            material.textures[slot] = path.empty() ? kNone : TextureFor(path);
				            }
			            }
			            material.blend = edit.blend.value_or(material.blend);
			            material.blend_strength =
			                edit.blend_strength.value_or(material.blend_strength);
			            if (edit.toon)
			            {
				            const auto textures = material.toon.textures;
				            material.toon = *edit.toon;
				            material.toon.textures = textures;
			            }
			            for (int slot = 0; slot < kToonSlotCount; ++slot)
			            {
				            if (edit.toon_textures[slot])
				            {
					            const std::string& path = *edit.toon_textures[slot];
					            material.toon.textures[slot] =
					                path.empty() ? kNone : TextureFor(path);
				            }
			            }
		            });
	}

	void EditClips()
	{
		std::vector<Clip>& clips = result_.document.clips;
		std::vector<std::optional<std::vector<Clip>>> replaced(clips.size());
		ForEachEdit(recipe_.clips, ClipKeys(result_.document), "アニメーション",
		            [&](int index, const std::vector<ClipEdit>& edits)
		            {
			            replaced[index].emplace();
			            for (const ClipEdit& edit : edits)
			            {
				            const Clip& source = clips[index];
				            WarnIfOutside(edit, source);
				            Clip clip = TrimClip(source, edit.start.value_or(0.0f),
				                                 edit.end.value_or(source.length));
				            clip.name = edit.name;
				            clip.loop = edit.loop;
				            clip.additive = edit.additive;
				            replaced[index]->push_back(std::move(clip));
			            }
		            });
		std::vector<Clip> out;
		for (std::size_t i = 0; i < clips.size(); ++i)
		{
			if (!replaced[i])
			{
				out.push_back(std::move(clips[i]));
				continue;
			}
			std::ranges::move(*replaced[i], std::back_inserter(out));
		}
		clips = std::move(out);
	}

	// モデルを作り直してアニメーションが短くなると、切り出す範囲がはみ出す。
	void WarnIfOutside(const ClipEdit& edit, const Clip& source)
	{
		constexpr float kTolerance = 0.01f;
		const float start = edit.start.value_or(0.0f);
		const float end = edit.end.value_or(source.length);
		const bool starts_inside = start < source.length || source.length == 0.0f;
		if (starts_inside && end <= source.length + kTolerance)
		{
			return;
		}
		result_.warnings.push_back(
		    std::format("アニメーション「{}」の範囲 ({:.4g}〜{:.4g} フレーム) が、"
		                "元の長さ ({:.4g} フレーム) からはみ出しています",
		                edit.name, start, end, source.length));
	}

	const Recipe& recipe_;
	const std::filesystem::path& directory_;
	AppliedRecipe result_;
	std::map<std::string, int> added_;
};

}  // namespace

void ScaleModel(ModelDocument& document, float scale)
{
	for (Node& node : document.nodes)
	{
		node.translation = node.translation * scale;
	}
	for (Mesh& mesh : document.meshes)
	{
		for (Vec3& p : mesh.positions)
		{
			p = p * scale;
		}
		for (SkinBone& bone : mesh.skin)
		{
			ScaleTranslation(bone.inverse_bind, scale);
		}
		for (Shape& shape : mesh.shapes)
		{
			for (ShapeDelta& delta : shape.deltas)
			{
				delta.position = delta.position * scale;
			}
		}
	}
	for (Clip& clip : document.clips)
	{
		for (NodeTrack& track : clip.tracks)
		{
			ScaleValues(track.translation, scale);
		}
	}
}

TextureOptions OptionsOf(const Texture& texture)
{
	return {texture.wrap_u,       texture.wrap_v, texture.height_map, texture.filter,
	        texture.uv_scale, texture.alpha_source_path};
}

std::vector<std::string> MaterialKeys(const ModelDocument& document)
{
	return MakeKeys(document.materials);
}

std::vector<std::string> TextureKeys(const ModelDocument& document)
{
	return MakeKeys(document.textures);
}

std::vector<std::string> ClipKeys(const ModelDocument& document)
{
	return MakeKeys(document.clips);
}

std::filesystem::path RecipePathFor(const std::filesystem::path& model_path)
{
	std::filesystem::path path = model_path;
	// 書き出した .mv1 は元のモデルの隣に並ぶ。元のモデルの直しを読んだり、上書きしたりしないように分ける。
	if (_wcsicmp(path.extension().c_str(), L".mv1") == 0)
	{
		return path += ".dxe.json";
	}
	return path.replace_extension(".dxe.json");
}

std::filesystem::path OutputPathFor(const std::filesystem::path& model_path,
                                    const Recipe& recipe,
                                    const std::filesystem::path& recipe_path)
{
	if (!recipe.output.empty())
	{
		return (recipe_path.parent_path() / Utf8ToPath(recipe.output)).lexically_normal();
	}
	std::filesystem::path path = model_path;
	return path.replace_extension(".mv1");
}

std::string RelativeRecipePath(const std::filesystem::path& file,
                               const std::filesystem::path& directory)
{
	const auto relative = std::filesystem::absolute(file).lexically_normal().lexically_relative(
	    std::filesystem::absolute(directory).lexically_normal());
	const std::u8string text = (relative.empty() ? file : relative).generic_u8string();
	return {text.begin(), text.end()};
}

Clip TrimClip(const Clip& clip, float start, float end)
{
	Clip out = clip;
	start = std::clamp(start, 0.0f, clip.length);
	end = std::clamp(end, start, clip.length);
	if (start == 0.0f && end == clip.length)
	{
		return out;
	}
	out.length = end - start;
	for (NodeTrack& track : out.tracks)
	{
		TrimKeys(track.translation, start, end);
		TrimKeys(track.rotation, start, end);
		TrimKeys(track.scale, start, end);
	}
	for (ShapeTrack& track : out.shape_tracks)
	{
		TrimKeys(track.weight, start, end);
	}
	return out;
}

AppliedRecipe ApplyRecipe(const ModelDocument& original,
                          const Recipe& recipe,
                          const std::filesystem::path& directory)
{
	return Applier(original, recipe, directory).Apply();
}

Result<Recipe> LoadRecipe(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary);
	if (!in)
	{
		return Error{"直しのファイルを開けませんでした: " + PathToUtf8(path)};
	}
	const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	auto recipe = RecipeFromJson(text);
	if (!recipe)
	{
		return Error{PathToUtf8(path) + ": " + recipe.error()};
	}
	return recipe;
}

Result<void> SaveRecipe(const Recipe& recipe, const std::filesystem::path& path)
{
	// 途中で失敗しても元のファイルが残るように、別名で書いてから入れかえる。
	std::filesystem::path temporary = path;
	temporary += ".tmp";
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << RecipeToJson(recipe);
		out.flush();
		if (!out)
		{
			return Error{"直しのファイルを保存できませんでした: " + PathToUtf8(path)};
		}
	}
	std::error_code error;
	std::filesystem::rename(temporary, path, error);
	if (error)
	{
		return Error{"直しのファイルを保存できませんでした: " + PathToUtf8(path)};
	}
	return {};
}

}  // namespace dxe
