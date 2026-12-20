#pragma once

#include <functional>
#include <span>

#include "dxe/mesh_ops.h"

namespace dxe
{

// 編集モードの操作の一覧。メニュー・ショートカット・検索 (F3)・「直前の操作」の画面は、
// どれもこの一覧から作る。操作を増やすときは mesh_operators.cc に 1 つ足すだけでよい。

struct MeshOpParams
{
	// 長さは、モデルの大きさを 1 とした割合ではなく、そのままの長さ。
	float amount = 0.0f;
	float second = 0.0f;
	float angle = 0.0f;
	int count = 1;
	int axis = 0;
	bool flag = false;
};

enum class ParamKind
{
	kLength,
	kFactor,
	kAngle,
	kCount,
	kAxis,
	kFlag,
};
struct ParamInfo
{
	const char* label;
	ParamKind kind;
	float MeshOpParams::*number = nullptr;
	int MeshOpParams::*integer = nullptr;
	bool MeshOpParams::*flag = nullptr;
	float min = 0.0f;
	float max = 0.0f;
};

struct MeshOpContext
{
	SelectMode mode = SelectMode::kVertex;
	// 見ている向き。
	Vec3 view_right{1, 0, 0};
	Vec3 view_up{0, 1, 0};
	// 直している UV の組。
	int uv_set = 0;
	// 左右で対になる骨。
	std::vector<int> mirrored_bones;
};

// 押したあとにすること。
enum class OpFollowUp
{
	kNone,
	// 続けてマウスで動かす。
	kMove,
	kMoveAlongNormal,
	// マウスを動かした分で amount を決める。ホイールで count を変える。
	kDragAmount,
};

struct MeshOperator
{
	// 設定やテストで使う、変えない名前。
	const char* id;
	const char* name;
	// 「面」「辺」など、入れるメニュー。
	const char* menu;
	// ImGuiKeyChord。無ければ 0。
	int shortcut = 0;
	OpFollowUp follow_up = OpFollowUp::kNone;
	std::vector<ParamInfo> params;
	// モデルの大きさ (一番長い辺) から決める、初めの値。
	std::function<MeshOpParams(float)> defaults;
	std::function<bool(EditMesh&, const MeshOpParams&, const MeshOpContext&)> run;
};

std::span<const MeshOperator> MeshOperators();
const MeshOperator* FindMeshOperator(std::string_view id);

}  // namespace dxe
