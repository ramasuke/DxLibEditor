#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace dxe
{

// Windows の「開く」の画面など。

struct FileFilter
{
	const wchar_t* name;
	const wchar_t* pattern;
};

// directory は最初に開くフォルダ。やめたときは何も返さない。
std::optional<std::filesystem::path> AskOpenFile(const std::vector<FileFilter>& filters,
                                                 const std::filesystem::path& directory);
std::optional<std::filesystem::path> AskSaveFile(const std::vector<FileFilter>& filters,
                                                 const std::filesystem::path& initial);
std::optional<std::filesystem::path> AskFolder(const std::filesystem::path& directory);

// エクスプローラーで、そのファイルを選んだ状態で開く。
void ShowInExplorer(const std::filesystem::path& path);

// 設定を置くフォルダ (%APPDATA%\DxLibEditor)。無ければ作る。
std::filesystem::path SettingsFolder();

}  // namespace dxe
