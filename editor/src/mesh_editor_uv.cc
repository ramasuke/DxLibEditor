// UV の画面。画像の上に、選んでいる面の UV を重ねて出す。
//
// 中の計算では、UV の (u, v) を座標 (u, −v, 0) とみなし、ビューと同じ Projection と
// ModalTransform を使い回す。

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

#include "dxe/uv_ops.h"
#include "image_cache.h"
#include "imgui_layer.h"
#include "mesh_editor.h"

namespace dxe
{

namespace
{

constexpr float kPickRadius = 12.0f;
constexpr float kDragThreshold = 4.0f;
constexpr ImU32 kEdgeColor = IM_COL32(20, 20, 24, 255);
constexpr ImU32 kSelectedColor = IM_COL32(255, 165, 60, 255);

Vec3 ToPlane(const Vec2& uv) { return {uv.x, -uv.y, 0.0f}; }

bool IsSamePlace(const Vec2& a, const Vec2& b)
{
	return std::abs(a.x - b.x) < 1e-5f && std::abs(a.y - b.y) < 1e-5f;
}

bool Pressed(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }

}  // namespace

template <class F>
void MeshEditor::EditUv(const char* name, F change)
{
	if (change(mesh_))
	{
		Push(name);
		last_ = {};
	}
	else
	{
		message_ = std::string(name) + ": UV の画面で、直す所を選んでください";
	}
}

void MeshEditor::DrawUvView(const ModelDocument& document, ImageCache& images)
{
	// 塗っている間は UV を直さない (塗る三角形とずれる)。
	const bool painting_mode = tool_ == MeshTool::kTexturePaint;
	if (!painting_mode)
	{
		DrawUvToolbar(document);
	}
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 size = ImGui::GetContentRegionAvail();
	if (size.x < 16.0f || size.y < 16.0f)
	{
		return;
	}
	ImGui::InvisibleButton("##uv", size,
	                       ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
	                           ImGuiButtonFlags_MouseButtonRight);
	const bool hovered = ImGui::IsItemHovered();
	const bool active = ImGui::IsItemActive();
	const ImGuiIO& io = ImGui::GetIO();
	if (uv_zoom_ <= 0.0f)
	{
		uv_center_ = {0.5f, 0.5f};
		uv_zoom_ = std::min(size.x, size.y) * 0.9f;
	}
	if (hovered && io.MouseWheel != 0.0f && !uv_modal_.active())
	{
		// マウスの下の場所が動かないように拡大する。
		const float factor = std::pow(1.2f, io.MouseWheel);
		const float zoom = std::clamp(uv_zoom_ * factor, 10.0f, 1e6f);
		const float x = io.MousePos.x - origin.x - size.x * 0.5f;
		const float y = io.MousePos.y - origin.y - size.y * 0.5f;
		uv_center_.x += x / uv_zoom_ - x / zoom;
		uv_center_.y += y / uv_zoom_ - y / zoom;
		uv_zoom_ = zoom;
	}
	if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))
	{
		uv_center_.x -= io.MouseDelta.x / uv_zoom_;
		uv_center_.y -= io.MouseDelta.y / uv_zoom_;
	}
	const Vec3 target = ToPlane(uv_center_);
	uv_view_ = Projection(target - Vec3{0, 0, 1}, target, 2.0f * std::atan(size.y / uv_zoom_ * 0.5f),
	                      size.x, size.y, true);
	if (tool_ == MeshTool::kTexturePaint)
	{
		HandleUvPaint(origin, size, hovered);
	}
	else
	{
		HandleUvInput(origin, hovered);
	}

	ImDrawList* draw = ImGui::GetWindowDrawList();
	const auto pixel = [&](const Vec2& uv)
	{
		return ImVec2(origin.x + size.x * 0.5f + (uv.x - uv_center_.x) * uv_zoom_,
		              origin.y + size.y * 0.5f + (uv.y - uv_center_.y) * uv_zoom_);
	};
	draw->PushClipRect(origin, {origin.x + size.x, origin.y + size.y}, true);
	draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(40, 42, 48, 255));

	// 選んでいる面のマテリアルの画像を敷く。
	int texture = uv_image_;
	for (const EditFace& face : mesh_.faces)
	{
		if (uv_image_ == kNone && IsUvShown(face) && !mesh_.materials.empty())
		{
			const Material& material = document.materials[mesh_.materials[face.material]];
			texture = material.textures[static_cast<int>(TextureSlot::kDiffuse)];
			break;
		}
	}
	const ImVec2 corner = pixel({0, 0});
	const ImVec2 opposite = pixel({1, 1});
	ID3D11ShaderResourceView* painting = nullptr;
	if (painter_ && (painting_mode || texture == paint_texture_))
	{
		// 塗っている途中の画像を出す (形の編集に移っても、モードを出るまではモデルに渡していない)。
		SyncCanvas();
		painting = canvas_.view();
	}
	if (painting != nullptr)
	{
		draw->AddImage(ToTextureId(painting), corner, opposite);
	}
	else if (texture >= 0 && texture < static_cast<int>(document.textures.size()))
	{
		const ImageCache::Image& image = images.Get(document.textures[texture]);
		if (image.view != nullptr)
		{
			draw->AddImage(ToTextureId(image.view), corner, opposite);
		}
	}
	else
	{
		for (int i = 1; i < 8; ++i)
		{
			const float t = static_cast<float>(i) / 8.0f;
			draw->AddLine(pixel({t, 0}), pixel({t, 1}), IM_COL32(255, 255, 255, 22));
			draw->AddLine(pixel({0, t}), pixel({1, t}), IM_COL32(255, 255, 255, 22));
		}
	}
	draw->AddRect(corner, opposite, IM_COL32(220, 222, 230, 140), 0.0f, 1.5f);

	if (painting_mode)
	{
		// 塗る所が分かるように、UV の線だけを出す。
		for (const EditFace& face : mesh_.faces)
		{
			for (std::size_t i = 0; !face.hidden && i < face.corners.size(); ++i)
			{
				const std::size_t j = (i + 1) % face.corners.size();
				draw->AddLine(pixel(face.corners[i].uv[0]), pixel(face.corners[j].uv[0]),
				              IM_COL32(30, 32, 40, 120), 1.0f);
			}
		}
	}
	int shown = 0;
	for (const EditFace& face : mesh_.faces)
	{
		if (painting_mode || !IsUvShown(face) || !mesh_.has_uv[uv_set_])
		{
			continue;
		}
		++shown;
		std::vector<ImVec2> points;
		bool whole = true;
		for (const EditCorner& c : face.corners)
		{
			points.push_back(pixel(c.uv[uv_set_]));
			whole = whole && c.uv_selected;
		}
		draw->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()),
		                           whole ? IM_COL32(255, 165, 60, 60) : IM_COL32(170, 190, 230, 34));
		for (std::size_t i = 0; i < points.size(); ++i)
		{
			const std::size_t j = (i + 1) % points.size();
			const bool selected = face.corners[i].uv_selected && face.corners[j].uv_selected;
			draw->AddLine(points[i], points[j], selected ? kSelectedColor : kEdgeColor,
			              selected ? 2.0f : 1.2f);
		}
	}
	const float half = ImGui::GetFontSize() * 0.12f;
	for (const EditFace& face : mesh_.faces)
	{
		for (std::size_t i = 0;
		     !painting_mode && IsUvShown(face) && i < face.corners.size() && !uv_islands_; ++i)
		{
			const ImVec2 p = pixel(face.corners[i].uv[uv_set_]);
			const bool selected = face.corners[i].uv_selected;
			const float r = selected ? half * 1.5f : half;
			draw->AddRectFilled({p.x - r, p.y - r}, {p.x + r, p.y + r},
			                    selected ? kSelectedColor : kEdgeColor);
		}
	}
	if (uv_modal_.active())
	{
		DrawAxisLine(draw, origin, uv_view_, uv_modal_);
	}
	if (uv_boxing_)
	{
		draw->AddRectFilled(uv_box_start_, io.MousePos, IM_COL32(255, 165, 60, 30));
		draw->AddRect(uv_box_start_, io.MousePos, kSelectedColor);
	}
	if (painting_mode && painter_ && hovered)
	{
		draw->AddCircle(io.MousePos, brush_pixels_, IM_COL32(240, 242, 248, 230), 0, 1.5f);
	}
	const char* help = "クリック:選ぶ  ドラッグ:囲む  G・R・S:動かす  A:全部  L:島  ホイール:拡大  中ボタン:見る所を動かす";
	const std::string status =
	    painting_mode ? "ドラッグ:塗る  S:色を拾う  ホイール:拡大  中ボタン:見る所を動かす"
	    : uv_modal_.active()
	        ? uv_modal_.Describe() + "    X・Y:軸  数字:値  クリック:決める  右クリック:やめる"
	    : shown == 0 ? "ビューで面を選ぶと、その UV がここに出ます (A で全部)"
	                 : help;
	const ImVec2 text(origin.x + ImGui::GetFontSize() * 0.5f,
	                  origin.y + size.y - ImGui::GetFontSize() * 1.5f);
	draw->AddRectFilled({origin.x, text.y - 4.0f}, {origin.x + size.x, origin.y + size.y},
	                    IM_COL32(20, 22, 26, 200));
	draw->AddText(text, IM_COL32(225, 228, 236, 255), status.c_str());
	draw->PopClipRect();
}

void MeshEditor::DrawUvToolbar(const ModelDocument& document)
{
	const float unit = ImGui::GetFontSize();
	if (ImGui::Button("展開…"))
	{
		ImGui::OpenPopup("##uv_menu");
	}
	if (ImGui::BeginPopup("##uv_menu"))
	{
		DrawOperatorItems("UV");
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("選んだ所…"))
	{
		ImGui::OpenPopup("##uv_selected");
	}
	if (ImGui::BeginPopup("##uv_selected"))
	{
		if (ImGui::MenuItem("近い点をくっつける"))
		{
			EditUv("UV をくっつける", [this](EditMesh& m) { return StitchUv(m, uv_set_, 0.02f); });
		}
		if (ImGui::MenuItem("横にまっすぐ並べる"))
		{
			EditUv("UV をそろえる", [this](EditMesh& m) { return AlignUv(m, uv_set_, true); });
		}
		if (ImGui::MenuItem("縦にまっすぐ並べる"))
		{
			EditUv("UV をそろえる", [this](EditMesh& m) { return AlignUv(m, uv_set_, false); });
		}
		ImGui::Separator();
		const auto turn = [this](const char* name, float radians, const Vec2& scale)
		{
			if (!ImGui::MenuItem(name))
			{
				return;
			}
			Vec2 low{1e30f, 1e30f};
			Vec2 high{-1e30f, -1e30f};
			for (const EditFace& face : mesh_.faces)
			{
				for (const EditCorner& c : face.corners)
				{
					if (c.uv_selected && IsUvShown(face))
					{
						const Vec2& uv = c.uv[uv_set_];
						low = {std::min(low.x, uv.x), std::min(low.y, uv.y)};
						high = {std::max(high.x, uv.x), std::max(high.y, uv.y)};
					}
				}
			}
			const Vec2 center = {(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f};
			EditUv(name, [&](EditMesh& m)
			       { return TransformUv(m, uv_set_, {.center = center, .radians = radians, .scale = scale}); });
		};
		turn("右へ 90 度回す", 1.5707964f, {1, 1});
		turn("左へ 90 度回す", -1.5707964f, {1, 1});
		turn("左右を裏返す", 0.0f, {-1, 1});
		turn("上下を裏返す", 0.0f, {1, -1});
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	ImGui::Checkbox("島ごと", &uv_islands_);
	ImGui::SetItemTooltip("1 か所を選ぶと、つながっている島の全部を選ぶ");
	ImGui::SameLine();
	ImGui::Checkbox("隣も一緒", &uv_sticky_);
	ImGui::SetItemTooltip("同じ場所で重なっている、隣の面の点も一緒に選ぶ");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(unit * 4.5f);
	if (ImGui::BeginCombo("##uv_set", std::format("UV {}", uv_set_ + 1).c_str()))
	{
		for (int i = 0; i < kMaxUvSets; ++i)
		{
			const std::string label =
			    std::format("UV {}{}", i + 1, mesh_.has_uv[i] ? "" : " (まだ無い)");
			if (ImGui::Selectable(label.c_str(), uv_set_ == i))
			{
				uv_set_ = i;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x, unit * 4.0f));
	const bool chosen = uv_image_ >= 0 && uv_image_ < static_cast<int>(document.textures.size());
	if (ImGui::BeginCombo("##uv_image",
	                      chosen ? document.textures[uv_image_].name.c_str() : "面の画像"))
	{
		if (ImGui::Selectable("面の画像", uv_image_ == kNone))
		{
			uv_image_ = kNone;
		}
		for (int i = 0; i < static_cast<int>(document.textures.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(document.textures[i].name.c_str(), uv_image_ == i))
			{
				uv_image_ = i;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
}

void MeshEditor::HandleUvInput(const ImVec2& origin, bool hovered)
{
	const ImGuiIO& io = ImGui::GetIO();
	const float x = io.MousePos.x - origin.x;
	const float y = io.MousePos.y - origin.y;
	if (uv_modal_.active())
	{
		uv_modal_.MovePointer(uv_view_, {x, y, io.KeyCtrl, io.KeyShift});
		if (Pressed(ImGuiKey_X) || Pressed(ImGuiKey_Y))
		{
			uv_modal_.ToggleAxis(Pressed(ImGuiKey_X) ? 0 : 1, false);
		}
		TypeNumber(uv_modal_.number());
		const bool cancel = ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape);
		const bool done = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || Pressed(ImGuiKey_Enter) ||
		                  Pressed(ImGuiKey_KeypadEnter);
		const Mat4 move = uv_modal_.matrix();
		for (std::size_t f = 0; f < mesh_.faces.size(); ++f)
		{
			for (std::size_t i = 0; i < mesh_.faces[f].corners.size(); ++i)
			{
				EditCorner& corner = mesh_.faces[f].corners[i];
				if (corner.uv_selected && IsUvShown(mesh_.faces[f]))
				{
					const Vec3 p = TransformPoint(ToPlane(uv_before_[f][i]), move);
					corner.uv[uv_set_] = cancel ? uv_before_[f][i] : Vec2{p.x, -p.y};
				}
			}
		}
		Touch();
		if (cancel || done)
		{
			uv_modal_.End();
			if (done)
			{
				Push("UV を動かす");
				last_ = {};
			}
		}
		return;
	}
	if (hovered && !io.WantTextInput)
	{
		const int mods = io.KeyMods & ImGuiMod_Mask_;
		const bool none = mods == 0;
		if (none && Pressed(ImGuiKey_G))
		{
			BeginUvModal(TransformKind::kMove);
		}
		if (none && Pressed(ImGuiKey_R))
		{
			BeginUvModal(TransformKind::kRotate);
		}
		if (none && Pressed(ImGuiKey_S))
		{
			BeginUvModal(TransformKind::kScale);
		}
		if (uv_modal_.active())
		{
			uv_modal_.MovePointer(uv_view_, {x, y});
			return;
		}
		if (Pressed(ImGuiKey_A) && (none || mods == ImGuiMod_Alt))
		{
			const bool any_face = std::ranges::any_of(mesh_.faces, &EditFace::selected);
			for (EditFace& face : mesh_.faces)
			{
				// 面を 1 枚も選んでいないときは、メッシュの全部を出す。
				face.selected = face.selected || (!any_face && none && !face.hidden);
				for (EditCorner& corner : face.corners)
				{
					corner.uv_selected = none && IsUvShown(face);
				}
			}
			FlushSelection(mesh_, any_face ? mode_ : SelectMode::kFace);
			Touch();
		}
		if (none && Pressed(ImGuiKey_L))
		{
			SelectUvAt(x, y, true);
			SelectUvIslands(mesh_, uv_set_);
			Touch();
		}
		if (none && Pressed(ImGuiKey_Home))
		{
			uv_zoom_ = 0.0f;
		}
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			uv_box_start_ = io.MousePos;
		}
	}
	const bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, kDragThreshold))
	{
		uv_boxing_ = true;
	}
	if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
	{
		if (uv_boxing_)
		{
			SelectUvBox({uv_box_start_.x - origin.x, uv_box_start_.y - origin.y}, {x, y},
			            io.KeyShift);
		}
		else
		{
			SelectUvAt(x, y, io.KeyShift);
		}
		uv_boxing_ = false;
	}
}

void MeshEditor::BeginUvModal(TransformKind kind)
{
	Vec3 sum;
	float count = 0.0f;
	uv_before_.clear();
	for (const EditFace& face : mesh_.faces)
	{
		uv_before_.emplace_back();
		for (const EditCorner& corner : face.corners)
		{
			uv_before_.back().push_back(corner.uv[uv_set_]);
			if (corner.uv_selected && IsUvShown(face))
			{
				sum = sum + ToPlane(corner.uv[uv_set_]);
				count += 1.0f;
			}
		}
	}
	if (count == 0.0f)
	{
		message_ = "UV の画面で、動かす点を選んでください";
		return;
	}
	const ImGuiIO& io = ImGui::GetIO();
	const ImVec2 origin = ImGui::GetItemRectMin();
	uv_modal_ = {};
	uv_modal_.Begin(kind, sum * (1.0f / count), uv_view_, io.MousePos.x - origin.x,
	                io.MousePos.y - origin.y, {Vec3{1, 0, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}});
	uv_modal_.SetSnapStep(1.0f / 16.0f);
}

void MeshEditor::SelectUvAt(float x, float y, bool add)
{
	// 一番近い点を選ぶ。近くに点が無ければ、その場所の面を選ぶ。
	float best = kPickRadius;
	EditCorner* nearest = nullptr;
	EditFace* under = nullptr;
	for (EditFace& face : mesh_.faces)
	{
		if (!IsUvShown(face))
		{
			continue;
		}
		bool inside = false;
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			const auto a = uv_view_.ToScreen(ToPlane(face.corners[i].uv[uv_set_]));
			const auto b = uv_view_.ToScreen(
			    ToPlane(face.corners[(i + 1) % face.corners.size()].uv[uv_set_]));
			const float distance = std::hypot(a->x - x, a->y - y);
			if (distance < best)
			{
				best = distance;
				nearest = &face.corners[i];
			}
			if ((a->y > y) != (b->y > y) && x < a->x + (b->x - a->x) * (y - a->y) / (b->y - a->y))
			{
				inside = !inside;
			}
		}
		under = inside ? &face : under;
	}
	if (!add)
	{
		for (EditFace& face : mesh_.faces)
		{
			std::ranges::for_each(face.corners, [](EditCorner& c) { c.uv_selected = false; });
		}
	}
	std::vector<std::pair<std::uint32_t, Vec2>> chosen;
	if (nearest != nullptr && !uv_islands_)
	{
		nearest->uv_selected = !(add && nearest->uv_selected);
		if (nearest->uv_selected)
		{
			chosen.push_back({nearest->vertex, nearest->uv[uv_set_]});
		}
	}
	else if (under != nullptr)
	{
		for (EditCorner& corner : under->corners)
		{
			corner.uv_selected = true;
			chosen.push_back({corner.vertex, corner.uv[uv_set_]});
		}
	}
	for (EditFace& face : mesh_.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			const bool same = std::ranges::any_of(
			    chosen, [&](const auto& c)
			    { return c.first == corner.vertex && IsSamePlace(c.second, corner.uv[uv_set_]); });
			corner.uv_selected = corner.uv_selected || (uv_sticky_ && IsUvShown(face) && same);
		}
	}
	if (uv_islands_)
	{
		SelectUvIslands(mesh_, uv_set_);
	}
	Touch();
}

void MeshEditor::SelectUvBox(const ImVec2& from, const ImVec2& to, bool add)
{
	for (EditFace& face : mesh_.faces)
	{
		for (EditCorner& corner : face.corners)
		{
			const auto p = uv_view_.ToScreen(ToPlane(corner.uv[uv_set_]));
			const bool inside = IsUvShown(face) && p->x >= std::min(from.x, to.x) &&
			                    p->x <= std::max(from.x, to.x) && p->y >= std::min(from.y, to.y) &&
			                    p->y <= std::max(from.y, to.y);
			corner.uv_selected = inside || (add && corner.uv_selected);
		}
	}
	if (uv_islands_)
	{
		SelectUvIslands(mesh_, uv_set_);
	}
	Touch();
}

}  // namespace dxe
