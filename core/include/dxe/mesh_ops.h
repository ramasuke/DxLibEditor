#pragma once

#include <functional>
#include <vector>

#include "dxe/edit_mesh.h"

namespace dxe
{

// 形の編集の操作。どれも選んでいるところに働き、新しくできたところを選んだ状態にする。
// 何も変えられなかったときは false を返し、メッシュはそのまま。

// ---- 選ぶ ----

void InvertSelection(EditMesh& mesh, SelectMode mode);
// 選んでいるところとつながっている全部。
void SelectLinked(EditMesh& mesh);
void SelectMore(EditMesh& mesh);
void SelectLess(EditMesh& mesh);
// 辺から続く輪 (ループ) と、はしごのように並ぶ辺 (リング)。
std::vector<EdgeKey> FindEdgeLoop(const Topology& topology, EdgeKey start);
std::vector<EdgeKey> FindEdgeRing(const EditMesh& mesh, const Topology& topology, EdgeKey start);
// 穴や端の辺。
void SelectBoundary(EditMesh& mesh);
// 選んでいる面のまわりの辺だけにする。
void SelectRegionOutline(EditMesh& mesh);
void SelectByMaterial(EditMesh& mesh, std::uint32_t material);
// トゥーンの輪郭線を出さない頂点を選ぶ。
void SelectNoOutline(EditMesh& mesh);

// ---- 輪郭線 ----

// 選んでいる頂点に、トゥーンの輪郭線を出すか。.mv1 には頂点ごとに出す・出さないだけが残る
// (太さは 1 ビット)。全部の頂点で出すなら、頂点ごとの値は持たない。
bool SetOutlineShown(EditMesh& mesh, bool shown);

// ---- 消す・まとめる ----

enum class DeleteKind
{
	kVertices,
	kEdges,
	kFaces,
	// 面だけを消して、辺は残す。
	kOnlyFaces,
};
bool DeleteSelected(EditMesh& mesh, DeleteKind kind);
// 形をなるべく変えずに、まわりの面を 1 枚にまとめて消す。
bool DissolveSelected(EditMesh& mesh, SelectMode mode);

enum class MergeTo
{
	kCenter,
	// つながったかたまりごとに、その真ん中へ。
	kCollapse,
};
bool MergeSelected(EditMesh& mesh, MergeTo target);
// 近い頂点どうしを 1 つにする。減った数を返す。
int MergeByDistance(EditMesh& mesh, float distance, bool selected_only);

// ---- 増やす ----

// 選んだ面 (無ければ辺、それも無ければ頂点) を押し出す。新しい所は元と同じ位置にできるので、
// このあと動かす。
bool ExtrudeSelected(EditMesh& mesh);
// 面を 1 枚ずつ、面の向きに distance だけ押し出す。
bool ExtrudeFacesIndividually(EditMesh& mesh, float distance);
bool InsetSelected(EditMesh& mesh, float thickness, float depth, bool individual);
// 選んだ辺の角を、幅 width で segments 段に丸める。
bool BevelSelected(EditMesh& mesh, float width, int segments);
// start からリングになった辺を cuts 本の輪で切る。slide は -1 から 1 で、0 なら等分。
bool LoopCut(EditMesh& mesh, EdgeKey start, int cuts, float slide);
bool SubdivideSelected(EditMesh& mesh, int cuts);
// 選んだ頂点どうしを、面を横切る辺でつなぐ。
bool ConnectSelected(EditMesh& mesh);
bool DuplicateSelected(EditMesh& mesh);
// 選んだ面を、まわりから切り離す。
bool SplitSelected(EditMesh& mesh);
// 選んだ頂点から面か辺を張る。
bool FillSelected(EditMesh& mesh);
// 選んだ 2 つの辺の輪 (または 2 か所の面) を、面の帯でつなぐ。
bool BridgeSelected(EditMesh& mesh);
bool PokeSelected(EditMesh& mesh);
// 選んだ面か辺を、axis のまわりに回しながら steps 回押し出す。
bool SpinSelected(EditMesh& mesh, const Vec3& center, const Vec3& axis, float radians, int steps);

// ---- 切る ----

struct CutFilter
{
	// 切ってよい面か。空ならどの面でもよい。
	std::function<bool(std::uint32_t)> face;
	// 切り口がここを通ってよいか。空ならどこでもよい。
	std::function<bool(const Vec3&)> point;
};
// 平面で切れ目を入れる。切れ目の辺が選ばれる。
bool CutByPlane(EditMesh& mesh, const Vec3& point, const Vec3& normal, const CutFilter& filter);
// 平面で切って、normal の向いている側を消す。fill なら切り口にふたをする。
bool BisectByPlane(EditMesh& mesh, const Vec3& point, const Vec3& normal, bool fill);

// ---- 整える ----

bool FlipSelected(EditMesh& mesh);
// 選んだ面の裏表を、外側が表になるようにそろえる。
bool FaceOutside(EditMesh& mesh);
bool SmoothSelected(EditMesh& mesh, float amount, int iterations);
bool TrianglesToQuads(EditMesh& mesh, float max_angle_degrees);
bool TriangulateSelected(EditMesh& mesh);
bool SetSharp(EditMesh& mesh, bool sharp);
bool SetSeam(EditMesh& mesh, bool seam);
// 面どうしの角度が大きい辺だけをシャープにする。
void SharpenByAngle(EditMesh& mesh, float degrees);
bool SetMaterial(EditMesh& mesh, std::uint32_t material);

// positive なら axis (0:X 1:Y 2:Z) の + 側を、逆側へ写す。mirrored_bones は、
// 左右で対になる骨の、EditMesh::bones の番号 (空なら同じ骨)。
bool Symmetrize(EditMesh& mesh, int axis, bool positive, const std::vector<int>& mirrored_bones);

// ---- メッシュどうし ----

// 選んだ面を取り出して、元からは消す。
EditMesh TakeSelected(EditMesh& mesh);
// from を transform で動かして足す。骨・シェイプ・マテリアルは、同じものならまとめる。
void Append(EditMesh& to, const EditMesh& from, const Mat4& transform);

}  // namespace dxe
