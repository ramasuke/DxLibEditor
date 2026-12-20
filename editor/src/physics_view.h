#pragma once

#include "dxe/model_document.h"
#include "imgui.h"
#include "view_math.h"

namespace dxe
{

// 剛体とジョイントを、ビューの上に線で描く。world は BodyMatrix・JointMatrix のもの。

ImU32 BodyColor(BodyMotion motion);
void DrawRigidBody(ImDrawList* draw,
                   const ImVec2& origin,
                   const Projection& view,
                   const RigidBody& body,
                   const Mat4& world,
                   ImU32 color,
                   float thickness);
void DrawJointMark(ImDrawList* draw,
                   const ImVec2& origin,
                   const Projection& view,
                   const Mat4& world,
                   ImU32 color,
                   float thickness);

}  // namespace dxe
