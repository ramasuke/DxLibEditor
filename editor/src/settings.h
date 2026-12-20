#pragma once

#include <filesystem>
#include <vector>

namespace dxe
{

// 画面の設定。%APPDATA%\DxLibEditor\settings.json に残す。
struct Settings
{
	std::vector<std::filesystem::path> recent_files;
	bool show_grid = true;
	bool show_skeleton = true;
	bool show_wireframe = false;
	bool show_human_scale = false;
	bool light_from_camera = false;
	bool reload_when_changed = true;

	void AddRecentFile(const std::filesystem::path& path);
};

Settings LoadSettings(const std::filesystem::path& folder);
void SaveSettings(const Settings& settings, const std::filesystem::path& folder);

}  // namespace dxe
