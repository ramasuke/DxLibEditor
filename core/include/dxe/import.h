#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/result.h"

namespace dxe
{

// 拡張子 (.fbx・.gltf・.glb) を見て読み込む。
Result<ModelDocument> ImportModel(const std::filesystem::path& path);
bool IsImportable(const std::filesystem::path& path);

// 元のファイルに書かれたパスから、実際の画像を探す。そのままの場所に無ければ、
// モデルの隣・textures・*.fbm などを、ファイル名で探す。無ければ空を返す。
std::filesystem::path FindTextureFile(const std::filesystem::path& model_path,
                                      const std::vector<std::string>& candidates);

}  // namespace dxe
