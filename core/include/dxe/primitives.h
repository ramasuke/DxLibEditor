#pragma once

#include "dxe/edit_mesh.h"

namespace dxe
{

enum class PrimitiveKind
{
	kPlane,
	kCube,
	kCircle,
	kUvSphere,
	kIcoSphere,
	kCylinder,
	kCone,
	kTorus,
	kCapsule,
	kGrid,
};
constexpr int kPrimitiveKindCount = 10;

struct PrimitiveOptions
{
	PrimitiveKind kind = PrimitiveKind::kCube;
	// 幅。球や円柱では直径。
	float size = 100.0f;
	// 円柱・円すい・カプセルの高さ (カプセルは全体)。
	float height = 100.0f;
	// まわりの分け方と、縦の分け方。
	int segments = 32;
	int rings = 16;
	// ドーナツの管の直径。
	float tube = 25.0f;
	// 円すいの上の直径。
	float top = 0.0f;
};

// 日本語の名前。
const char* PrimitiveName(PrimitiveKind kind);
// 形ごとの、使いやすい初めの値。
PrimitiveOptions DefaultPrimitive(PrimitiveKind kind);
// UV と、角度で分けたシャープの印も付く。マテリアルは 0 番だけ。
EditMesh MakePrimitive(const PrimitiveOptions& options);

}  // namespace dxe
