#pragma once

#include <filesystem>

#include "dxe/model_document.h"
#include "dxe/recipe.h"
#include "dxe/result.h"

namespace dxe
{

// 編集したモデルを丸ごと入れておくファイル (.dxe)。.mv1 には残らない、多角形の面・辺の印・
// キーのイージングも入る。
struct Project
{
	ModelDocument document;
	Recipe recipe;
};

bool IsProject(const std::filesystem::path& path);
Result<Project> LoadProject(const std::filesystem::path& path);
Result<void> SaveProject(const Project& project, const std::filesystem::path& path);

}  // namespace dxe
