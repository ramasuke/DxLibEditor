#pragma once

#include "dxe/edit_mesh.h"

namespace dxe
{

// スカルプトと、頂点カラー・ウェイトを塗るブラシ。1 回の呼び出しが、ブラシを 1 回押した分。

enum class SculptKind
{
	kDraw,
	kGrab,
	kSmooth,
	kInflate,
	kFlatten,
	kPinch,
	kCrease,
};
constexpr int kSculptKindCount = 7;
const char* SculptName(SculptKind kind);

struct BrushTip
{
	// メッシュの座標での、ブラシの真ん中。
	Vec3 center;
	float radius = 10.0f;
	// 0 から 1。
	float strength = 0.5f;
	bool invert = false;
	// 選んでいるところだけに効かせる。
	bool selected_only = false;
};

// 真ん中が 1 で、ふちが 0 になる、なめらかな山。
float BrushFalloff(float distance, float radius);

// drag は kGrab で動かす長さ。topology は mesh から作ったもの。
void Sculpt(EditMesh& mesh,
            const Topology& topology,
            SculptKind kind,
            const BrushTip& tip,
            const Vec3& drag);
void PaintColor(EditMesh& mesh, const BrushTip& tip, const Vec4& color);

enum class WeightBrush
{
	kAdd,
	kSubtract,
	// 決めた値に近づける。
	kSet,
	kSmooth,
};
// 塗ったあと、その頂点の合計が 1 になるように、ほかの骨のウェイトを同じ割合で変える。
void PaintWeight(EditMesh& mesh,
                 const Topology& topology,
                 WeightBrush kind,
                 const BrushTip& tip,
                 int bone,
                 float value);
float WeightOf(const EditVertex& vertex, int bone);
void SetWeight(EditVertex& vertex, int bone, float weight);
void NormalizeWeights(EditVertex& vertex);

}  // namespace dxe
