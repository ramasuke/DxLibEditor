#pragma once

#include "dxe/model_document.h"

namespace dxe
{

// 公開されている API では読めないもの (頂点ごとの骨・シェイプ・物理・アニメーションの印) を、
// 内部のデータから読む。document には、ノード・テクスチャ・マテリアル・クリップの名前と長さまで
// 入れておく。
void ReadGeometry(int handle, ModelDocument& document);

}  // namespace dxe
