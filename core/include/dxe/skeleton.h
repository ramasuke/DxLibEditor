#pragma once

#include <string>
#include <vector>

#include "dxe/edit_mesh.h"
#include "dxe/model_document.h"

namespace dxe
{

// 骨への操作。

// 左右の名前 (Left と Right、.L と .R、_l と _r、左と右など) を入れかえる。
// 左右の分からない名前ならそのまま返す。
std::string MirroredName(const std::string& name);
// 骨ごとの、左右で対になる骨の番号。対が無ければ自分。
std::vector<int> MirroredBones(const ModelDocument& document, const std::vector<EditBone>& bones);
std::vector<int> MirroredNodes(const ModelDocument& document);

// メッシュの付いていないノードのうち、骨として使われているもの、またはその先祖。
std::vector<bool> FindBones(const ModelDocument& document);

// 骨を足す。position は全体の座標。返すのは新しいノードの番号。
int AddBone(ModelDocument& document, const std::string& name, int parent, const Vec3& position);
// 骨を parts 本に分ける。先の骨が 1 本だけのときに使える。
bool SubdivideBone(ModelDocument& document, int node, int parts);
// 骨とその子孫を、X で反対側に写す。名前の左右も入れかえる。
bool MirrorBones(ModelDocument& document, int node);

// ノードごとの、全体の座標での拡大率 (軸ごと)。
std::vector<Vec3> WorldScales(const ModelDocument& document);
// ノード (骨) の拡大を、子の位置とメッシュの形に焼き込んで、どのノードも拡大 1 にする。
// 見た目と動きは変わらない。DX ライブラリの物理は、拡大の付いた骨を扱えない。
// 親の拡大が軸ごとに違うと、子の向きは近いものになる。拡大の付いたノードが無ければ false。
bool BakeNodeScale(ModelDocument& document);

// 初期の姿勢での骨の場所を直したあとに呼ぶ。メッシュは元の形のままで、アニメーションは、初期の
// 姿勢からの動きが変わらないようにする。old_nodes は直す前のもので、順番は同じであること。
void RebindSkins(ModelDocument& document, const std::vector<Node>& old_nodes);

struct AutoWeightOptions
{
	// 1 つの頂点に付ける骨の数。
	int max_bones = 4;
	// 大きいほど、近い骨だけに付く。
	float sharpness = 4.0f;
	// なめらかにする回数。
	int smoothing = 4;
};
// 骨からの距離で、ウェイトを自動で決める。骨は bones に入れたノードだけを使う。
bool AutoWeights(ModelDocument& document,
                 int mesh,
                 const std::vector<int>& bones,
                 const AutoWeightOptions& options);
// 左側のウェイトを右側へ写す (positive なら X の + 側から − 側へ)。
bool MirrorWeights(ModelDocument& document, int mesh, bool positive);
// 近い所のウェイトを、別のメッシュから写す。服を体に合わせるときに使う。
bool TransferWeights(ModelDocument& document, int from, int to);

}  // namespace dxe
