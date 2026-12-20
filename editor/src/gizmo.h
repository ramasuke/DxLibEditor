#pragma once

#include <array>
#include <optional>

#include "imgui.h"
#include "view_math.h"

namespace dxe
{

// 選んだものの上に出す、軸の取っ手。つかむと ModalTransform を始める。
struct GizmoHandle
{
	TransformKind kind = TransformKind::kMove;
	// -1 なら、画面に沿って自由に動かす。
	int axis = -1;
	bool plane = false;
};

ImU32 AxisColor(int axis, bool bright);

// 描いて、マウスの下にある取っ手を返す。origin は絵の左上。
std::optional<GizmoHandle> DrawGizmo(ImDrawList* draw,
                                     const ImVec2& origin,
                                     const Projection& view,
                                     const Vec3& pivot,
                                     const std::array<Vec3, 3>& axes,
                                     TransformKind kind,
                                     bool interactive);
// 動かしている軸の線。
void DrawAxisLine(ImDrawList* draw,
                  const ImVec2& origin,
                  const Projection& view,
                  const ModalTransform& modal);

}  // namespace dxe
