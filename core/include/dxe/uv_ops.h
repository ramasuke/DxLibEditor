#pragma once

#include "dxe/edit_mesh.h"

namespace dxe
{

// UV の操作。どれも選んでいる面に働く (set は UV の組の番号)。何も変えられなかったら false。
// UV は画像の左上が (0, 0)、右下が (1, 1)。

// 切れ目 (シーム) で切り開いて、ゆがみが小さくなるように広げ、0 から 1 に並べる。
// 切れ目が足りず広げられないかたまりは、面の向きごとに分ける。
bool UnwrapUv(EditMesh& mesh, int set, float margin);

// 面の向きが近いものどうしを 1 つの島にして投影し、0 から 1 に並べる。
bool SmartProjectUv(EditMesh& mesh, int set, float angle_degrees, float margin);

enum class UvProjection
{
	// right と up の向きで見たまま。
	kPlane,
	// 面ごとに、一番近い軸の向きから。
	kBox,
	// axis のまわりに巻き付ける。
	kCylinder,
	kSphere,
};
struct UvProjectOptions
{
	UvProjection kind = UvProjection::kPlane;
	Vec3 right{1, 0, 0};
	Vec3 up{0, 1, 0};
	int axis = 1;
	// 画像 1 枚分の長さ。0 なら、選んだ形がちょうど 0 から 1 に収まるようにする。
	float size = 0.0f;
};
bool ProjectUv(EditMesh& mesh, int set, const UvProjectOptions& options);

// 島を重ならないように 0 から 1 に並べる。rotate なら、場所を取らない向きに回す。
bool PackUv(EditMesh& mesh, int set, float margin, bool rotate);
// 島ごとの細かさ (画像の点の密度) をそろえる。
bool AverageUvScale(EditMesh& mesh, int set);
// UV のゆがみを減らす。島のふちは動かさない。
bool RelaxUv(EditMesh& mesh, int set, int iterations);

// 今の島のふちを切れ目にする。
bool SeamsFromUv(EditMesh& mesh, int set);
// シャープの辺を切れ目にする。
bool SeamsFromSharp(EditMesh& mesh);

// UV がつながっている面のまとまり。面ごとの番号で、選んでいない面は -1。
std::vector<int> UvIslands(const EditMesh& mesh, int set);

// ---- UV の画面で選んだ角 (EditCorner::uv_selected) への操作 ----

struct UvTransform
{
	Vec2 center;
	Vec2 move;
	float radians = 0.0f;
	Vec2 scale{1, 1};
};
bool TransformUv(EditMesh& mesh, int set, const UvTransform& transform);
// 近い UV どうしを 1 つにする。同じ頂点の角だけがくっつく。
bool StitchUv(EditMesh& mesh, int set, float distance);
// 選んだ所を、横か縦の一直線にそろえる。
bool AlignUv(EditMesh& mesh, int set, bool horizontal);
// 選んだ角につながっている島全部を選ぶ。
void SelectUvIslands(EditMesh& mesh, int set);

}  // namespace dxe
