#pragma once

#include <filesystem>

#include "dxe/model_document.h"
#include "dxe/mv1_model.h"
#include "dxe/recipe.h"
#include "dxe/result.h"

namespace dxe
{

// .mv1 から読めるもの (骨・マテリアル・テクスチャ・アニメーションの名前と長さ・三角形の数)
// を取り出す。頂点とキーは入らないので、書き出しには使えない。
ModelDocument ReadMv1(const Mv1Model& model, const std::filesystem::path& path);

// 読み込んだ .mv1 のマテリアルとテクスチャを、document の内容に書きかえる。
// document は ReadMv1 の結果に直しをかけたもの。texture_paths と alpha_paths は .mv1 に書く
// パスで、今のパスと違うものだけを開き直す。
Result<void> WriteMaterials(const Mv1Model& model,
                            const ModelDocument& document,
                            const std::vector<std::string>& texture_paths,
                            const std::vector<std::string>& alpha_paths);

// 色・光沢・両面表示だけを書きかえる。書き出さずに、見た目だけをすぐ変えるときに使う。
void WriteMaterialValues(const Mv1Model& model, const std::vector<Material>& materials);

}  // namespace dxe
