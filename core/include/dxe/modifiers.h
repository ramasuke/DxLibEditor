#pragma once

#include "dxe/edit_mesh.h"

namespace dxe
{

// メッシュ全体の形を作り直す加工。骨のウェイト・シェイプ・UV・頂点カラーも引き継ぐ。
// 何も変えられなかったときは false を返し、メッシュはそのまま。

// 角を丸めながら細かくする (Catmull-Clark の細分割曲面)。keep_sharp なら、シャープの辺は
// 丸めない。
bool SubdivideSurface(EditMesh& mesh, int levels, bool keep_sharp);

// 形をなるべく変えずに、三角形を ratio (0 から 1) まで減らす。UV の切れ目・マテリアルの境目・
// 端は、なるべくずれないようにする。
bool Decimate(EditMesh& mesh, float ratio);

// 厚みを付ける。offset は −1 で内側、+1 で外側、0 で両側へ半分ずつ。
bool Solidify(EditMesh& mesh, float thickness, float offset);

// axis (0:X 1:Y 2:Z) の向きに step ずつずらして、全部で count 個並べる。
bool ArrayLine(EditMesh& mesh, int axis, float step, int count);
// axis のまわりに、全部で count 個を等しく並べる。
bool ArrayRing(EditMesh& mesh, int axis, int count);

// 辺だけを残して、太さ thickness の骨組みにする。
bool MakeWireframe(EditMesh& mesh, float thickness);

// 全部の頂点を包む、へこみの無い一番小さい形にする。当たり判定用の形を作るときに使う。
bool MakeConvexHull(EditMesh& mesh);

enum class DeformKind
{
	// どれも axis に沿って、端から端までで amount だけ変わる。
	kTwist,
	kBend,
	kTaper,
};
// 選んだ頂点を変形する。amount は、ねじりと曲げでは角度 (ラジアン)、先細りでは先の大きさの増減。
bool DeformSelected(EditMesh& mesh, DeformKind kind, int axis, float amount);
// 選んだ頂点を、面の向きに −amount から amount までばらばらに動かす。
bool RandomizeSelected(EditMesh& mesh, float amount, int seed);

enum class BooleanKind
{
	kUnion,
	kSubtract,
	kIntersect,
};
// 閉じた形どうしを足す・引く・重なりだけにする。other は transform で mesh の座標に直す。
// 交わっていない面は、元の多角形のまま残る。
bool Boolean(EditMesh& mesh, const EditMesh& other, const Mat4& transform, BooleanKind kind);

}  // namespace dxe
