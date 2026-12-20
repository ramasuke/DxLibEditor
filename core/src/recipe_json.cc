#include <cstdio>
#include <cstdlib>
#include <limits>

#include "dxe/recipe.h"
#include "nlohmann/json.hpp"

namespace dxe
{

namespace
{

using Json = nlohmann::ordered_json;

constexpr const char* kFormat = "dxlibeditor-recipe";
constexpr int kVersion = 1;
constexpr std::array<const char*, kTextureSlotCount> kSlotNames = {"diffuse", "specular", "normal",
                                                                   "emissive", "roughness",
                                                                   "metallic"};
constexpr std::array<const char*, kToonSlotCount> kToonSlotNames = {"diffuse_ramp", "specular_ramp",
                                                                    "sphere_map"};
constexpr std::array<const char*, 5> kBlendNames = {"none", "alpha", "add", "subtract", "multiply"};
constexpr std::array<const char*, 3> kLayerNames = {"replace", "multiply", "add"};
constexpr std::array<const char*, 3> kFilterNames = {"nearest", "linear", "anisotropic"};
constexpr std::array<const char*, 3> kContentNames = {"all", "mesh", "animation"};

// float をそのまま double にすると 0.1 が 0.10000000149 になるので、短く書ける値に直す。
double Shorten(float value)
{
	char buffer[32];
	std::snprintf(buffer, sizeof(buffer), "%.7g", value);
	return std::strtod(buffer, nullptr);
}

Json ToJson(const Vec4& v) { return {Shorten(v.x), Shorten(v.y), Shorten(v.z), Shorten(v.w)}; }

Vec4 ToVec4(const Json& json)
{
	const auto v = json.get<std::array<float, 4>>();
	return {v[0], v[1], v[2], v[3]};
}

template <class T>
void Read(const Json& json, const char* key, T& out)
{
	if (json.contains(key))
	{
		out = json.at(key).get<T>();
	}
}

template <class T>
void Read(const Json& json, const char* key, std::optional<T>& out)
{
	if (json.contains(key))
	{
		out = json.at(key).get<T>();
	}
}

void Read(const Json& json, const char* key, std::optional<Vec4>& out)
{
	if (json.contains(key))
	{
		out = ToVec4(json.at(key));
	}
}

// 知らない名前なら、値を変えない。
template <class T, std::size_t N>
void ReadName(const Json& json, const char* key, const std::array<const char*, N>& names, T& out)
{
	const std::string text = json.value(key, std::string());
	for (std::size_t i = 0; i < N; ++i)
	{
		if (text == names[i])
		{
			out = static_cast<T>(i);
		}
	}
}

template <class T, std::size_t N>
const char* NameOf(const std::array<const char*, N>& names, T value)
{
	return names[static_cast<std::size_t>(value)];
}

Json ToJson(const Toon& toon)
{
	Json json = {{"enabled", toon.enabled}};
	for (int slot = 0; slot < kToonSlotCount; ++slot)
	{
		json["blends"].push_back(NameOf(kLayerNames, toon.blends[slot]));
	}
	json["outline_width"] = Shorten(toon.outline_width);
	json["outline_dots"] = Shorten(toon.outline_dots);
	json["outline_color"] = ToJson(toon.outline_color);
	return json;
}

Toon ToToon(const Json& json)
{
	Toon toon;
	Read(json, "enabled", toon.enabled);
	if (json.contains("blends"))
	{
		const Json& blends = json.at("blends");
		for (std::size_t slot = 0; slot < blends.size() && slot < toon.blends.size(); ++slot)
		{
			ReadName(Json{{"name", blends[slot]}}, "name", kLayerNames, toon.blends[slot]);
		}
	}
	Read(json, "outline_width", toon.outline_width);
	Read(json, "outline_dots", toon.outline_dots);
	if (json.contains("outline_color"))
	{
		toon.outline_color = ToVec4(json.at("outline_color"));
	}
	return toon;
}

Json ToJson(const TextureOptions& options)
{
	Json json = {{"wrap_u", options.wrap_u},
	             {"wrap_v", options.wrap_v},
	             {"height_map", options.height_map},
	             {"filter", NameOf(kFilterNames, options.filter)},
	             {"uv_scale", {Shorten(options.uv_scale.x), Shorten(options.uv_scale.y)}}};
	if (!options.alpha.empty())
	{
		json["alpha"] = options.alpha;
	}
	return json;
}

TextureOptions ToTextureOptions(const Json& json)
{
	TextureOptions options;
	Read(json, "wrap_u", options.wrap_u);
	Read(json, "wrap_v", options.wrap_v);
	Read(json, "height_map", options.height_map);
	Read(json, "alpha", options.alpha);
	ReadName(json, "filter", kFilterNames, options.filter);
	if (json.contains("uv_scale"))
	{
		const auto v = json.at("uv_scale").get<std::array<float, 2>>();
		options.uv_scale = {v[0], v[1]};
	}
	return options;
}

Json ToJson(const MaterialEdit& edit)
{
	Json json = Json::object();
	const auto color = [&json](const char* key, const std::optional<Vec4>& value)
	{
		if (value)
		{
			json[key] = ToJson(*value);
		}
	};
	color("diffuse", edit.diffuse);
	color("ambient", edit.ambient);
	color("specular", edit.specular);
	color("emissive", edit.emissive);
	if (edit.power)
	{
		json["power"] = Shorten(*edit.power);
	}
	if (edit.double_sided)
	{
		json["double_sided"] = *edit.double_sided;
	}
	for (int slot = 0; slot < kTextureSlotCount; ++slot)
	{
		if (edit.textures[slot])
		{
			json["textures"][kSlotNames[slot]] = *edit.textures[slot];
		}
	}
	if (edit.blend)
	{
		json["blend"] = NameOf(kBlendNames, *edit.blend);
	}
	if (edit.blend_strength)
	{
		json["blend_strength"] = *edit.blend_strength;
	}
	if (edit.toon)
	{
		json["toon"] = ToJson(*edit.toon);
	}
	for (int slot = 0; slot < kToonSlotCount; ++slot)
	{
		if (edit.toon_textures[slot])
		{
			json["toon_textures"][kToonSlotNames[slot]] = *edit.toon_textures[slot];
		}
	}
	return json;
}

MaterialEdit ToMaterialEdit(const Json& json)
{
	MaterialEdit edit;
	Read(json, "diffuse", edit.diffuse);
	Read(json, "ambient", edit.ambient);
	Read(json, "specular", edit.specular);
	Read(json, "emissive", edit.emissive);
	Read(json, "power", edit.power);
	Read(json, "double_sided", edit.double_sided);
	if (json.contains("textures"))
	{
		for (int slot = 0; slot < kTextureSlotCount; ++slot)
		{
			Read(json.at("textures"), kSlotNames[slot], edit.textures[slot]);
		}
	}
	if (json.contains("blend"))
	{
		ReadName(json, "blend", kBlendNames, edit.blend.emplace());
	}
	Read(json, "blend_strength", edit.blend_strength);
	if (json.contains("toon"))
	{
		edit.toon = ToToon(json.at("toon"));
	}
	if (json.contains("toon_textures"))
	{
		for (int slot = 0; slot < kToonSlotCount; ++slot)
		{
			Read(json.at("toon_textures"), kToonSlotNames[slot], edit.toon_textures[slot]);
		}
	}
	return edit;
}

Json ToJson(const ClipEdit& edit)
{
	Json json = {{"name", edit.name}};
	if (edit.start)
	{
		json["start"] = Shorten(*edit.start);
	}
	if (edit.end)
	{
		json["end"] = Shorten(*edit.end);
	}
	if (edit.loop)
	{
		json["loop"] = true;
	}
	if (edit.additive)
	{
		json["additive"] = true;
	}
	return json;
}

Recipe ToRecipe(const Json& json)
{
	Recipe recipe;
	Read(json, "scale", recipe.scale);
	if (json.contains("rotation"))
	{
		const auto v = json.at("rotation").get<std::array<float, 3>>();
		recipe.rotation = {v[0], v[1], v[2]};
	}
	Read(json, "rebuild_normals", recipe.rebuild_normals);
	Read(json, "smoothing_angle", recipe.smoothing_angle);
	Read(json, "normalize_weights", recipe.normalize_weights);
	Read(json, "clear_emissive", recipe.clear_emissive);
	Read(json, "fill_ambient", recipe.fill_ambient);
	if (json.contains("materials"))
	{
		for (const auto& [key, value] : json.at("materials").items())
		{
			recipe.materials[key] = ToMaterialEdit(value);
		}
	}
	Read(json, "textures", recipe.textures);
	if (json.contains("texture_options"))
	{
		for (const auto& [key, value] : json.at("texture_options").items())
		{
			recipe.texture_options[key] = ToTextureOptions(value);
		}
	}
	if (json.contains("clips"))
	{
		for (const auto& [key, list] : json.at("clips").items())
		{
			std::vector<ClipEdit>& edits = recipe.clips[key];
			for (const Json& item : list)
			{
				ClipEdit& edit = edits.emplace_back();
				edit.name = item.at("name").get<std::string>();
				Read(item, "start", edit.start);
				Read(item, "end", edit.end);
				Read(item, "loop", edit.loop);
				Read(item, "additive", edit.additive);
			}
		}
	}
	if (json.contains("export"))
	{
		const Json& save = json.at("export");
		std::string content = kContentNames[0];
		Read(save, "content", content);
		for (std::size_t i = 0; i < kContentNames.size(); ++i)
		{
			if (content == kContentNames[i])
			{
				recipe.save.content = static_cast<SaveContent>(i);
			}
		}
		Read(save, "normal_8bit", recipe.save.normal_8bit);
		Read(save, "position_16bit", recipe.save.position_16bit);
		Read(save, "weight_8bit", recipe.save.weight_8bit);
		Read(save, "animation_16bit", recipe.save.animation_16bit);
		Read(save, "texture_folder", recipe.texture_folder);
		Read(save, "output", recipe.output);
	}
	return recipe;
}

}  // namespace

// 初期値のままの項目は書かない。手で読んで、何を直したのかが分かるようにする。
std::string RecipeToJson(const Recipe& recipe)
{
	const Recipe initial;
	Json json = {{"format", kFormat}, {"version", kVersion}};
	if (recipe.scale != initial.scale)
	{
		json["scale"] = Shorten(recipe.scale);
	}
	if (recipe.rotation != initial.rotation)
	{
		json["rotation"] = {Shorten(recipe.rotation.x), Shorten(recipe.rotation.y),
		                    Shorten(recipe.rotation.z)};
	}
	if (recipe.rebuild_normals)
	{
		json["rebuild_normals"] = true;
	}
	if (recipe.smoothing_angle != initial.smoothing_angle)
	{
		json["smoothing_angle"] = Shorten(recipe.smoothing_angle);
	}
	if (!recipe.normalize_weights)
	{
		json["normalize_weights"] = false;
	}
	if (recipe.clear_emissive)
	{
		json["clear_emissive"] = true;
	}
	if (recipe.fill_ambient)
	{
		json["fill_ambient"] = true;
	}
	for (const auto& [key, edit] : recipe.materials)
	{
		if (!edit.empty())
		{
			json["materials"][key] = ToJson(edit);
		}
	}
	for (const auto& [key, path] : recipe.textures)
	{
		json["textures"][key] = path;
	}
	for (const auto& [key, options] : recipe.texture_options)
	{
		json["texture_options"][key] = ToJson(options);
	}
	for (const auto& [key, edits] : recipe.clips)
	{
		Json list = Json::array();
		for (const ClipEdit& edit : edits)
		{
			list.push_back(ToJson(edit));
		}
		json["clips"][key] = std::move(list);
	}
	Json save = Json::object();
	if (recipe.save.content != initial.save.content)
	{
		save["content"] = kContentNames[static_cast<int>(recipe.save.content)];
	}
	const auto flag = [&save](const char* key, bool value)
	{
		if (value)
		{
			save[key] = true;
		}
	};
	flag("normal_8bit", recipe.save.normal_8bit);
	flag("position_16bit", recipe.save.position_16bit);
	flag("weight_8bit", recipe.save.weight_8bit);
	flag("animation_16bit", recipe.save.animation_16bit);
	if (!recipe.texture_folder.empty())
	{
		save["texture_folder"] = recipe.texture_folder;
	}
	if (!recipe.output.empty())
	{
		save["output"] = recipe.output;
	}
	if (!save.empty())
	{
		json["export"] = std::move(save);
	}
	return json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

Result<Recipe> RecipeFromJson(const std::string& text)
{
	try
	{
		const Json json = Json::parse(text);
		if (json.value("format", std::string()) != kFormat)
		{
			return Error{"DxLibEditor の直しのファイルではありません"};
		}
		if (json.value("version", 0) > kVersion)
		{
			return Error{"新しい版の DxLibEditor で作られたファイルです"};
		}
		return ToRecipe(json);
	}
	catch (const nlohmann::json::exception& e)
	{
		return Error{std::string("JSON の中身が正しくありません (") + e.what() + ")"};
	}
}

}  // namespace dxe
