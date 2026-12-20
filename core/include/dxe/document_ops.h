#pragma once

#include <string>
#include <vector>

#include "dxe/edit_mesh.h"
#include "dxe/model_document.h"

namespace dxe
{

// モデル全体への操作。番号を使うところ (骨・ウェイト・アニメーション・物理) は、全部そろえて直す。

// 同じ名前があれば「名前.001」のように番号を付ける。
std::string UniqueNodeName(const ModelDocument& document, const std::string& name);
// 同じ名前の画像があれば「名前_2」のように番号を付ける。
std::string UniqueTextureName(const ModelDocument& document, const std::string& name);

// 新しいノードを作って、そこにメッシュを置く。返すのはメッシュの番号。
// マテリアルの番号は、mesh.materials が document のものを指していること。
int AddMeshObject(ModelDocument& document, const EditMesh& mesh, const Vec3& position);
// 新しいノードだけを作る。返すのはノードの番号。
int AddNode(ModelDocument& document, const std::string& name, int parent, const Vec3& world);
// 使えるマテリアルが無ければ作って、その番号を返す。
int EnsureMaterial(ModelDocument& document);

// ノードを消す。with_children でなければ、子は親につなぎ直して、その場に残す。
void DeleteNodes(ModelDocument& document, const std::vector<int>& nodes, bool with_children);
void DeleteMesh(ModelDocument& document, int mesh);
// 同じものをもう 1 つ作る。返すのは新しいノードの番号。
std::vector<int> DuplicateNodes(ModelDocument& document, const std::vector<int>& nodes);
// 選んだメッシュを、最後の 1 つにまとめる。見た目の位置は変わらない。
bool JoinMeshes(ModelDocument& document, std::vector<int> meshes, int target);

// 見た目の位置を変えずに親を変える。自分の子孫は親にできない。
bool SetParent(ModelDocument& document, int node, int parent);
// 全体の座標で delta だけ動かす。選んだ親の子は、親と一緒に 1 回だけ動く。骨で動くメッシュの
// ノードは、動かしても見た目が変わらないので、形の方を動かす。
void TransformNodes(ModelDocument& document, const std::vector<int>& nodes, const Mat4& delta);
// ノードの回転と拡大を形に焼き込んで、位置だけが残るようにする。
bool ApplyNodeTransform(ModelDocument& document, int node);
// メッシュの座標を全体の座標に直す行列。骨で動くメッシュは、骨に付けたときの形で見る。
Mat4 MeshToWorld(const ModelDocument& document, const Mesh& mesh);

// 別のモデルを足す。同じ名前の骨は重ねずに、そのまま並べる。
void AppendDocument(ModelDocument& document, const ModelDocument& other);

int RemoveUnusedMaterials(ModelDocument& document);
int RemoveUnusedTextures(ModelDocument& document);

}  // namespace dxe
