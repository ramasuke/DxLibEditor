#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/recipe.h"
#include "dxe/result.h"

namespace dxe
{

// どの関数も、DxLibRuntime を始めてから呼ぶ。

bool IsMv1(const std::filesystem::path& path);
bool IsOpenable(const std::filesystem::path& path);

// FBX・glTF・GLB・.mv1 を開く。.mv1 から読めるものは ReadMv1 を参照。
Result<ModelDocument> OpenModel(const std::filesystem::path& path);

struct ExportReport
{
	std::filesystem::path path;
	std::uintmax_t size = 0;
	int copied_textures = 0;
	std::vector<std::string> warnings;
};

// 直しをかけて .mv1 に書き出し、使う画像を隣に置く。recipe_directory は、
// 直しの中の画像のパスの起点。元が .mv1 のときは、マテリアルとテクスチャの直しだけがかかる。
Result<ExportReport> ExportModel(const ModelDocument& original,
                                 const Recipe& recipe,
                                 const std::filesystem::path& recipe_directory,
                                 const std::filesystem::path& output);

}  // namespace dxe
