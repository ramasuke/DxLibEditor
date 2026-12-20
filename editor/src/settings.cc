#include "settings.h"

#include <algorithm>
#include <fstream>

#include "dxe/text.h"
#include "nlohmann/json.hpp"

namespace dxe
{

namespace
{

constexpr std::size_t kMaxRecentFiles = 12;

struct Flag
{
	const char* key;
	bool Settings::*value;
};
constexpr Flag kFlags[] = {
    {"show_grid", &Settings::show_grid},
    {"show_skeleton", &Settings::show_skeleton},
    {"show_wireframe", &Settings::show_wireframe},
    {"show_human_scale", &Settings::show_human_scale},
    {"light_from_camera", &Settings::light_from_camera},
    {"reload_when_changed", &Settings::reload_when_changed},
};

}  // namespace

void Settings::AddRecentFile(const std::filesystem::path& path)
{
	std::erase(recent_files, path);
	recent_files.insert(recent_files.begin(), path);
	recent_files.resize(std::min(recent_files.size(), kMaxRecentFiles));
}

Settings LoadSettings(const std::filesystem::path& folder)
{
	Settings settings;
	std::ifstream in(folder / L"settings.json", std::ios::binary);
	// 壊れていたら、初期の設定で始める。
	const auto json = nlohmann::json::parse(in, nullptr, false);
	if (!json.is_object())
	{
		return settings;
	}
	for (const Flag& flag : kFlags)
	{
		if (json.contains(flag.key) && json[flag.key].is_boolean())
		{
			settings.*flag.value = json[flag.key];
		}
	}
	if (json.contains("recent_files") && json["recent_files"].is_array())
	{
		for (const auto& path : json["recent_files"])
		{
			if (path.is_string())
			{
				settings.recent_files.push_back(Utf8ToPath(path.get<std::string>()));
			}
		}
	}
	return settings;
}

void SaveSettings(const Settings& settings, const std::filesystem::path& folder)
{
	nlohmann::ordered_json json;
	for (const Flag& flag : kFlags)
	{
		json[flag.key] = settings.*flag.value;
	}
	json["recent_files"] = nlohmann::ordered_json::array();
	for (const auto& path : settings.recent_files)
	{
		json["recent_files"].push_back(PathToUtf8(path));
	}
	std::ofstream(folder / L"settings.json", std::ios::binary | std::ios::trunc)
	    << json.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) << "\n";
}

}  // namespace dxe
