#pragma once

#include <span>
#include <string>
#include <utility>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

// シェイプ (モーフ) への操作。シェイプの番号を使うクリップのトラックも、そろえて直す。

// 同じメッシュに同じ名前があれば、後ろに番号を付ける (「笑う」→「笑う2」)。
std::string UniqueShapeName(const Mesh& mesh, const std::string& name);
// 動きの無いシェイプを足す。返すのは番号。
int AddShape(Mesh& mesh, const std::string& name);
// シェイプを weights の重みで混ぜた形を、新しいシェイプにする。weights はシェイプの順で、
// 足りない分は 0 とみなす。返すのは番号。
int AddShapeFromMix(Mesh& mesh, const std::string& name, std::span<const float> weights);
// 左右 (X) を入れかえたシェイプを足す。反対側に頂点の無い頂点は動かさない。返すのは番号。
int AddMirroredShape(Mesh& mesh, int shape, const std::string& name);
// 消して、クリップのトラックも外す。
void DeleteShape(ModelDocument& document, int mesh, int shape);
// shape を to 番目へ動かす。動かせなければ false。
bool MoveShape(ModelDocument& document, int mesh, int shape, int to);

// DX ライブラリのシェイプの番号ごとの、(メッシュ, シェイプ)。DX ライブラリはシェイプを
// フレーム (ノード) の順に並べ直す。動きの無いシェイプと、三角形の無いメッシュのシェイプは
// 書き出さないので入らない。
std::vector<std::pair<int, int>> Mv1ShapeOrder(const ModelDocument& document);

}  // namespace dxe
