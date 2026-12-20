#include "mesh_operators.h"

#include <algorithm>
#include <numbers>
#include <string_view>

#include "dxe/modifiers.h"
#include "dxe/uv_ops.h"
#include "imgui.h"

namespace dxe
{

namespace
{

using P = MeshOpParams;

ParamInfo LengthParam(const char* label, float P::*member, float min = -1e6f)
{
	return {.label = label, .kind = ParamKind::kLength, .number = member, .min = min, .max = 1e6f};
}
ParamInfo FactorParam(const char* label, float P::*member, float min, float max)
{
	return {.label = label, .kind = ParamKind::kFactor, .number = member, .min = min, .max = max};
}
ParamInfo AngleParam(const char* label)
{
	return {.label = label, .kind = ParamKind::kAngle, .number = &P::angle, .min = -360, .max = 360};
}
ParamInfo CountParam(const char* label, int max)
{
	return {.label = label,
	        .kind = ParamKind::kCount,
	        .integer = &P::count,
	        .min = 1,
	        .max = static_cast<float>(max)};
}
ParamInfo AxisParam() { return {.label = "軸", .kind = ParamKind::kAxis, .integer = &P::axis}; }
ParamInfo FlagParam(const char* label)
{
	return {.label = label, .kind = ParamKind::kFlag, .flag = &P::flag};
}

Vec3 AxisVector(int axis)
{
	return {axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f};
}

Vec3 SelectionCenter(const EditMesh& mesh)
{
	Vec3 sum;
	float count = 0.0f;
	for (const EditVertex& vertex : mesh.vertices)
	{
		if (vertex.selected)
		{
			sum = sum + vertex.position;
			count += 1.0f;
		}
	}
	return sum * (1.0f / std::max(count, 1.0f));
}

constexpr float kRadians = std::numbers::pi_v<float> / 180.0f;

// 選んだ所と、残りの所を、別々の形とみなして足す・引く・重なりだけにする。
bool BooleanWithSelected(EditMesh& mesh, BooleanKind kind)
{
	EditMesh rest = mesh;
	const EditMesh tool = TakeSelected(rest);
	if (!Boolean(rest, tool, {}, kind))
	{
		return false;
	}
	mesh = std::move(rest);
	return true;
}

// 引数の要らない操作。
template <class F>
auto Plain(F function)
{
	return [function](EditMesh& mesh, const P&, const MeshOpContext&) { return function(mesh); };
}

void Hide(EditMesh& mesh, bool selected)
{
	for (EditFace& face : mesh.faces)
	{
		face.hidden = face.hidden || face.selected == selected;
	}
	std::vector<bool> shown(mesh.vertices.size(), false);
	for (const EditFace& face : mesh.faces)
	{
		for (const EditCorner& corner : face.corners)
		{
			shown[corner.vertex] = shown[corner.vertex] || !face.hidden;
		}
	}
	for (std::size_t v = 0; v < shown.size(); ++v)
	{
		mesh.vertices[v].hidden = !shown[v];
		mesh.vertices[v].selected = mesh.vertices[v].selected && shown[v];
	}
	FlushSelection(mesh, SelectMode::kVertex);
}

// 頂点をまわりの面の向きに沿って動かす。
bool Shrink(EditMesh& mesh, float amount)
{
	std::vector<Vec3> normals(mesh.vertices.size());
	for (const EditFace& face : mesh.faces)
	{
		const Vec3 normal = FaceNormal(mesh, face);
		for (const EditCorner& corner : face.corners)
		{
			normals[corner.vertex] = normals[corner.vertex] + normal;
		}
	}
	for (std::size_t v = 0; v < normals.size(); ++v)
	{
		if (mesh.vertices[v].selected)
		{
			mesh.vertices[v].position =
			    mesh.vertices[v].position + Normalize(normals[v], {}) * amount;
		}
	}
	return HasSelection(mesh);
}

// 選んだ頂点を、真ん中から同じ距離に近づける。
bool ToSphere(EditMesh& mesh, float amount)
{
	const Vec3 center = SelectionCenter(mesh);
	float radius = 0.0f;
	float count = 0.0f;
	for (const EditVertex& vertex : mesh.vertices)
	{
		radius += vertex.selected ? Length(vertex.position - center) : 0.0f;
		count += vertex.selected ? 1.0f : 0.0f;
	}
	if (count == 0.0f)
	{
		return false;
	}
	radius /= count;
	for (EditVertex& vertex : mesh.vertices)
	{
		if (vertex.selected)
		{
			const Vec3 round = center + Normalize(vertex.position - center) * radius;
			vertex.position = Lerp(vertex.position, round, amount);
		}
	}
	return true;
}

std::vector<MeshOperator> MakeOperators()
{
	constexpr int kCtrl = ImGuiMod_Ctrl;
	constexpr int kShift = ImGuiMod_Shift;
	constexpr int kAlt = ImGuiMod_Alt;
	const auto relative = [](float amount, int count = 1, bool flag = false)
	{
		return [=](float size) { return P{.amount = size * amount, .count = count, .flag = flag}; };
	};
	const auto fixed = [](P params) { return [params](float) { return params; }; };

	return {
	    // ---- 選ぶ ----
	    {.id = "select_all", .name = "全部", .menu = "選ぶ", .shortcut = ImGuiKey_A,
	     .run = Plain([](EditMesh& m) { SelectAll(m, true); return true; })},
	    {.id = "select_none", .name = "選ばない", .menu = "選ぶ", .shortcut = kAlt | ImGuiKey_A,
	     .run = Plain([](EditMesh& m) { SelectAll(m, false); return true; })},
	    {.id = "select_invert", .name = "反対にする", .menu = "選ぶ", .shortcut = kCtrl | ImGuiKey_I,
	     .run = [](EditMesh& m, const P&, const MeshOpContext& c) { InvertSelection(m, c.mode); return true; }},
	    {.id = "select_linked", .name = "つながっている全部", .menu = "選ぶ", .shortcut = kCtrl | ImGuiKey_L,
	     .run = Plain([](EditMesh& m) { SelectLinked(m); return true; })},
	    {.id = "select_more", .name = "広げる", .menu = "選ぶ", .shortcut = kCtrl | ImGuiKey_KeypadAdd,
	     .run = Plain([](EditMesh& m) { SelectMore(m); return true; })},
	    {.id = "select_less", .name = "縮める", .menu = "選ぶ", .shortcut = kCtrl | ImGuiKey_KeypadSubtract,
	     .run = Plain([](EditMesh& m) { SelectLess(m); return true; })},
	    {.id = "select_boundary", .name = "穴と端の辺", .menu = "選ぶ",
	     .run = Plain([](EditMesh& m) { SelectBoundary(m); return true; })},
	    {.id = "select_outline", .name = "選んだ面のふち", .menu = "選ぶ",
	     .run = Plain([](EditMesh& m) { SelectRegionOutline(m); return true; })},
	    {.id = "select_no_outline", .name = "輪郭線を出さない頂点", .menu = "選ぶ",
	     .run = Plain([](EditMesh& m) { SelectNoOutline(m); return true; })},

	    // ---- 面 ----
	    {.id = "extrude", .name = "押し出し", .menu = "面", .shortcut = ImGuiKey_E,
	     .follow_up = OpFollowUp::kMoveAlongNormal, .run = Plain(ExtrudeSelected)},
	    {.id = "extrude_individual", .name = "1 枚ずつ押し出し", .menu = "面",
	     .follow_up = OpFollowUp::kDragAmount, .params = {LengthParam("長さ", &P::amount)},
	     .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return ExtrudeFacesIndividually(m, p.amount); }},
	    {.id = "inset", .name = "差し込み", .menu = "面", .shortcut = ImGuiKey_I,
	     .follow_up = OpFollowUp::kDragAmount,
	     .params = {LengthParam("幅", &P::amount, 0.0f), LengthParam("高さ", &P::second), FlagParam("1 枚ずつ")},
	     .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return InsetSelected(m, p.amount, p.second, p.flag); }},
	    {.id = "poke", .name = "真ん中に頂点を足す", .menu = "面", .run = Plain(PokeSelected)},
	    {.id = "triangulate", .name = "三角形にする", .menu = "面", .shortcut = kCtrl | ImGuiKey_T,
	     .run = Plain(TriangulateSelected)},
	    {.id = "quads", .name = "四角形にまとめる", .menu = "面", .shortcut = kAlt | ImGuiKey_J,
	     .params = {AngleParam("角度の上限")}, .defaults = fixed({.angle = 40.0f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return TrianglesToQuads(m, p.angle); }},
	    {.id = "fill", .name = "面か辺を張る", .menu = "面", .shortcut = ImGuiKey_F, .run = Plain(FillSelected)},
	    {.id = "split", .name = "切り離す", .menu = "面", .shortcut = ImGuiKey_Y, .run = Plain(SplitSelected)},

	    // ---- 辺 ----
	    {.id = "bevel", .name = "ベベル", .menu = "辺", .shortcut = kCtrl | ImGuiKey_B,
	     .follow_up = OpFollowUp::kDragAmount,
	     .params = {LengthParam("幅", &P::amount, 0.0f), CountParam("分け方", 32)}, .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return BevelSelected(m, p.amount, p.count); }},
	    {.id = "bridge", .name = "橋渡し", .menu = "辺", .run = Plain(BridgeSelected)},
	    {.id = "subdivide", .name = "細分化", .menu = "辺", .params = {CountParam("分け方", 16)},
	     .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return SubdivideSelected(m, p.count); }},
	    {.id = "spin", .name = "スピン", .menu = "辺",
	     .params = {AngleParam("角度"), CountParam("回数", 128), AxisParam()},
	     .defaults = fixed({.angle = 90.0f, .count = 9, .axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&)
	     { return SpinSelected(m, {}, AxisVector(p.axis), p.angle * kRadians, p.count); }},
	    {.id = "sharp", .name = "シャープにする", .menu = "辺",
	     .run = Plain([](EditMesh& m) { return SetSharp(m, true); })},
	    {.id = "soft", .name = "シャープを消す", .menu = "辺",
	     .run = Plain([](EditMesh& m) { return SetSharp(m, false); })},
	    {.id = "seam", .name = "UV の切れ目にする", .menu = "辺",
	     .run = Plain([](EditMesh& m) { return SetSeam(m, true); })},
	    {.id = "clear_seam", .name = "UV の切れ目を消す", .menu = "辺",
	     .run = Plain([](EditMesh& m) { return SetSeam(m, false); })},

	    // ---- 頂点 ----
	    {.id = "connect", .name = "つなぐ", .menu = "頂点", .shortcut = ImGuiKey_J, .run = Plain(ConnectSelected)},
	    {.id = "merge_center", .name = "真ん中にまとめる", .menu = "頂点", .shortcut = ImGuiKey_M,
	     .run = Plain([](EditMesh& m) { return MergeSelected(m, MergeTo::kCenter); })},
	    {.id = "merge_collapse", .name = "かたまりごとにまとめる", .menu = "頂点",
	     .run = Plain([](EditMesh& m) { return MergeSelected(m, MergeTo::kCollapse); })},
	    {.id = "merge_distance", .name = "近い頂点をまとめる", .menu = "頂点",
	     .params = {LengthParam("距離", &P::amount, 0.0f)}, .defaults = relative(0.0001f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return MergeByDistance(m, p.amount, true) > 0; }},
	    {.id = "smooth", .name = "なめらかにする", .menu = "頂点",
	     .params = {FactorParam("強さ", &P::amount, 0.0f, 1.0f), CountParam("回数", 100)},
	     .defaults = fixed({.amount = 0.5f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return SmoothSelected(m, p.amount, p.count); }},
	    {.id = "shrink", .name = "ふくらませる・縮める", .menu = "頂点", .shortcut = kAlt | ImGuiKey_S,
	     .follow_up = OpFollowUp::kDragAmount, .params = {LengthParam("長さ", &P::amount)},
	     .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return Shrink(m, p.amount); }},
	    {.id = "outline_off", .name = "輪郭線を出さない", .menu = "頂点",
	     .run = Plain([](EditMesh& m) { return SetOutlineShown(m, false); })},
	    {.id = "outline_on", .name = "輪郭線を出す", .menu = "頂点",
	     .run = Plain([](EditMesh& m) { return SetOutlineShown(m, true); })},
	    {.id = "to_sphere", .name = "丸くする", .menu = "頂点", .shortcut = kShift | kAlt | ImGuiKey_S,
	     .params = {FactorParam("強さ", &P::amount, 0.0f, 1.0f)}, .defaults = fixed({.amount = 1.0f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return ToSphere(m, p.amount); }},

	    // ---- メッシュ ----
	    {.id = "duplicate", .name = "複製", .menu = "メッシュ", .shortcut = kShift | ImGuiKey_D,
	     .follow_up = OpFollowUp::kMove, .run = Plain(DuplicateSelected)},
	    {.id = "symmetrize", .name = "左右対称にする", .menu = "メッシュ",
	     .params = {AxisParam(), FlagParam("− 側を写す")}, .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c)
	     { return Symmetrize(m, p.axis, !p.flag, c.mirrored_bones); }},
	    {.id = "bisect", .name = "平面で切る", .menu = "メッシュ",
	     .params = {AxisParam(), LengthParam("位置", &P::amount), CountParam("1:切れ目 2:＋側を消す 3:−側を消す", 3),
	                FlagParam("切り口にふたをする")},
	     .defaults = relative(0.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&)
	     {
		     const Vec3 axis = AxisVector(p.axis);
		     if (p.count == 1)
		     {
			     return CutByPlane(m, axis * p.amount, axis, {});
		     }
		     return BisectByPlane(m, axis * p.amount, p.count == 2 ? axis : axis * -1.0f, p.flag);
	     }},
	    {.id = "hide", .name = "隠す", .menu = "メッシュ", .shortcut = ImGuiKey_H,
	     .run = Plain([](EditMesh& m) { Hide(m, true); return true; })},
	    {.id = "hide_others", .name = "ほかを隠す", .menu = "メッシュ", .shortcut = kShift | ImGuiKey_H,
	     .run = Plain([](EditMesh& m) { Hide(m, false); return true; })},
	    {.id = "show", .name = "隠したものを出す", .menu = "メッシュ", .shortcut = kAlt | ImGuiKey_H,
	     .run = Plain([](EditMesh& m)
	     {
		     for (EditVertex& v : m.vertices) { v.hidden = false; }
		     for (EditFace& f : m.faces) { f.hidden = false; }
		     return true;
	     })},

	    // ---- 加工 ----
	    {.id = "subdivision_surface", .name = "なめらかに細かくする (細分割曲面)", .menu = "加工",
	     .params = {CountParam("回数", 5), FlagParam("シャープの辺は残す")},
	     .defaults = fixed({.count = 1, .flag = true}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return SubdivideSurface(m, p.count, p.flag); }},
	    {.id = "decimate", .name = "面を減らす", .menu = "加工",
	     .params = {FactorParam("残す割合", &P::amount, 0.0f, 1.0f)}, .defaults = fixed({.amount = 0.5f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return Decimate(m, p.amount); }},
	    {.id = "solidify", .name = "厚みを付ける", .menu = "加工",
	     .params = {LengthParam("厚み", &P::amount), FactorParam("外へ", &P::second, -1.0f, 1.0f)},
	     .defaults = [](float size) { return P{.amount = size * 0.02f, .second = -1.0f}; },
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return Solidify(m, p.amount, p.second); }},
	    {.id = "array_line", .name = "まっすぐ並べる", .menu = "加工",
	     .params = {CountParam("個数", 200), AxisParam(), LengthParam("間隔", &P::amount)},
	     .defaults = relative(1.1f, 3),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return ArrayLine(m, p.axis, p.amount, p.count); }},
	    {.id = "array_ring", .name = "丸く並べる", .menu = "加工",
	     .params = {CountParam("個数", 200), AxisParam()}, .defaults = fixed({.count = 6, .axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return ArrayRing(m, p.axis, p.count); }},
	    {.id = "wireframe", .name = "辺だけの骨組みにする", .menu = "加工",
	     .params = {LengthParam("太さ", &P::amount, 0.0f)}, .defaults = relative(0.02f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return MakeWireframe(m, p.amount); }},
	    {.id = "convex_hull", .name = "包む形にする (当たり判定用)", .menu = "加工", .run = Plain(MakeConvexHull)},
	    {.id = "boolean_subtract", .name = "選んだ形で引く", .menu = "加工",
	     .run = Plain([](EditMesh& m) { return BooleanWithSelected(m, BooleanKind::kSubtract); })},
	    {.id = "boolean_union", .name = "選んだ形と足す", .menu = "加工",
	     .run = Plain([](EditMesh& m) { return BooleanWithSelected(m, BooleanKind::kUnion); })},
	    {.id = "boolean_intersect", .name = "選んだ形との重なりだけにする", .menu = "加工",
	     .run = Plain([](EditMesh& m) { return BooleanWithSelected(m, BooleanKind::kIntersect); })},
	    {.id = "twist", .name = "ねじる", .menu = "加工", .params = {AngleParam("角度"), AxisParam()},
	     .defaults = fixed({.angle = 90.0f, .axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&)
	     { return DeformSelected(m, DeformKind::kTwist, p.axis, p.angle * kRadians); }},
	    {.id = "bend", .name = "曲げる", .menu = "加工", .params = {AngleParam("角度"), AxisParam()},
	     .defaults = fixed({.angle = 90.0f, .axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&)
	     { return DeformSelected(m, DeformKind::kBend, p.axis, p.angle * kRadians); }},
	    {.id = "taper", .name = "先を細くする", .menu = "加工",
	     .params = {FactorParam("先の大きさ", &P::amount, 0.0f, 3.0f), AxisParam()},
	     .defaults = fixed({.amount = 0.5f, .axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&)
	     { return DeformSelected(m, DeformKind::kTaper, p.axis, p.amount - 1.0f); }},
	    {.id = "randomize", .name = "でこぼこにする", .menu = "加工",
	     .params = {LengthParam("高さ", &P::amount, 0.0f), CountParam("並び", 100)}, .defaults = relative(0.05f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { return RandomizeSelected(m, p.amount, p.count); }},

	    // ---- UV ----
	    {.id = "uv_unwrap", .name = "切れ目で開く", .menu = "UV", .shortcut = ImGuiKey_U,
	     .params = {FactorParam("島の間", &P::amount, 0.0f, 0.1f)}, .defaults = fixed({.amount = 0.01f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c) { return UnwrapUv(m, c.uv_set, p.amount); }},
	    {.id = "uv_smart", .name = "自動で開く", .menu = "UV",
	     .params = {AngleParam("角度"), FactorParam("島の間", &P::amount, 0.0f, 0.1f)},
	     .defaults = fixed({.amount = 0.01f, .angle = 66.0f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c)
	     { return SmartProjectUv(m, c.uv_set, std::clamp(p.angle, 1.0f, 89.0f), p.amount); }},
	    {.id = "uv_view", .name = "見ている向きから", .menu = "UV",
	     .run = [](EditMesh& m, const P&, const MeshOpContext& c)
	     { return ProjectUv(m, c.uv_set, {.right = c.view_right, .up = c.view_up}); }},
	    {.id = "uv_box", .name = "箱の 6 方向から", .menu = "UV",
	     .params = {LengthParam("画像 1 枚の長さ", &P::amount, 1e-4f)}, .defaults = relative(1.0f),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c)
	     { return ProjectUv(m, c.uv_set, {.kind = UvProjection::kBox, .size = p.amount}); }},
	    {.id = "uv_cylinder", .name = "円柱に巻く", .menu = "UV", .params = {AxisParam()},
	     .defaults = fixed({.axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c)
	     { return ProjectUv(m, c.uv_set, {.kind = UvProjection::kCylinder, .axis = p.axis}); }},
	    {.id = "uv_sphere", .name = "球に巻く", .menu = "UV", .params = {AxisParam()},
	     .defaults = fixed({.axis = 1}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c)
	     { return ProjectUv(m, c.uv_set, {.kind = UvProjection::kSphere, .axis = p.axis}); }},
	    {.id = "uv_pack", .name = "島を並べ直す", .menu = "UV",
	     .params = {FactorParam("島の間", &P::amount, 0.0f, 0.1f), FlagParam("回してよい")},
	     .defaults = fixed({.amount = 0.01f, .flag = true}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c) { return PackUv(m, c.uv_set, p.amount, p.flag); }},
	    {.id = "uv_average", .name = "島の細かさをそろえる", .menu = "UV",
	     .run = [](EditMesh& m, const P&, const MeshOpContext& c) { return AverageUvScale(m, c.uv_set); }},
	    {.id = "uv_relax", .name = "ゆがみをならす", .menu = "UV", .params = {CountParam("回数", 200)},
	     .defaults = fixed({.count = 20}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext& c) { return RelaxUv(m, c.uv_set, p.count); }},
	    {.id = "uv_seams", .name = "今の島のふちを切れ目にする", .menu = "UV",
	     .run = [](EditMesh& m, const P&, const MeshOpContext& c) { return SeamsFromUv(m, c.uv_set); }},
	    {.id = "uv_seams_sharp", .name = "シャープの辺を切れ目にする", .menu = "UV", .run = Plain(SeamsFromSharp)},

	    // ---- 法線 ----
	    {.id = "outside", .name = "外側を表にする", .menu = "法線", .shortcut = kShift | ImGuiKey_N,
	     .run = Plain(FaceOutside)},
	    {.id = "flip", .name = "裏返す", .menu = "法線", .shortcut = kAlt | ImGuiKey_N, .run = Plain(FlipSelected)},
	    {.id = "sharpen_angle", .name = "角度でシャープを決める", .menu = "法線", .params = {AngleParam("角度")},
	     .defaults = fixed({.angle = 30.0f}),
	     .run = [](EditMesh& m, const P& p, const MeshOpContext&) { SharpenByAngle(m, p.angle); return true; }},

	    // ---- 消す ----
	    {.id = "delete_vertices", .name = "頂点", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DeleteSelected(m, DeleteKind::kVertices); })},
	    {.id = "delete_edges", .name = "辺", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DeleteSelected(m, DeleteKind::kEdges); })},
	    {.id = "delete_faces", .name = "面", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DeleteSelected(m, DeleteKind::kFaces); })},
	    {.id = "delete_only_faces", .name = "面だけ (辺は残す)", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DeleteSelected(m, DeleteKind::kOnlyFaces); })},
	    {.id = "dissolve_vertices", .name = "頂点を溶かす", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DissolveSelected(m, SelectMode::kVertex); })},
	    {.id = "dissolve_edges", .name = "辺を溶かす", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DissolveSelected(m, SelectMode::kEdge); })},
	    {.id = "dissolve_faces", .name = "面を溶かす", .menu = "消す",
	     .run = Plain([](EditMesh& m) { return DissolveSelected(m, SelectMode::kFace); })},
	};
}

}  // namespace

std::span<const MeshOperator> MeshOperators()
{
	static const std::vector<MeshOperator> kOperators = MakeOperators();
	return kOperators;
}

const MeshOperator* FindMeshOperator(std::string_view id)
{
	for (const MeshOperator& op : MeshOperators())
	{
		if (id == op.id)
		{
			return &op;
		}
	}
	return nullptr;
}

}  // namespace dxe
