// 編集モードの、画面と入力。

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>

#include "dxe/text.h"
#include "mesh_editor.h"

namespace dxe
{

namespace
{

constexpr float kPickRadius = 18.0f;
constexpr float kDragThreshold = 4.0f;

float Unit() { return ImGui::GetFontSize(); }

// 次の部品が右の端からはみ出すなら、下の行に送る。
void WrapFor(const char* label)
{
	const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
	if (ImGui::GetContentRegionAvail().x < width)
	{
		ImGui::NewLine();
		ImGui::SetCursorPosX(ImGui::GetStyle().WindowPadding.x);
	}
}

// 選んでいる方を目立たせる、並べて使うボタン。
bool Toggle(const char* label, bool on, const char* help = nullptr)
{
	WrapFor(label);
	ImGui::PushStyleColor(ImGuiCol_Button,
	                      ImGui::GetStyleColorVec4(on ? ImGuiCol_ButtonActive : ImGuiCol_Button));
	const bool pressed = ImGui::Button(label);
	ImGui::PopStyleColor();
	if (help != nullptr)
	{
		ImGui::SetItemTooltip("%s", help);
	}
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	return pressed;
}

bool Pressed(ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); }

std::string ShortcutText(int chord)
{
	std::string out;
	out += chord & ImGuiMod_Ctrl ? "Ctrl+" : "";
	out += chord & ImGuiMod_Shift ? "Shift+" : "";
	out += chord & ImGuiMod_Alt ? "Alt+" : "";
	const auto key = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
	if (key == ImGuiKey_KeypadAdd)
	{
		return out + "テンキー +";
	}
	if (key == ImGuiKey_KeypadSubtract)
	{
		return out + "テンキー −";
	}
	return out + ImGui::GetKeyName(key);
}

bool EditParam(const ParamInfo& info, MeshOpParams& params, float size)
{
	bool changed = false;
	ImGui::SetNextItemWidth(Unit() * 8.0f);
	switch (info.kind)
	{
		case ParamKind::kLength:
			changed = ImGui::DragFloat(info.label, &(params.*info.number), size * 0.001f, info.min,
			                           info.max, "%.4g");
			break;
		case ParamKind::kFactor:
			changed = ImGui::SliderFloat(info.label, &(params.*info.number), info.min, info.max, "%.2f");
			break;
		case ParamKind::kAngle:
			changed = ImGui::DragFloat(info.label, &(params.*info.number), 1.0f, info.min, info.max,
			                           "%.1f 度");
			break;
		case ParamKind::kCount:
			changed = ImGui::SliderInt(info.label, &(params.*info.integer), static_cast<int>(info.min),
			                           static_cast<int>(info.max), "%d", ImGuiSliderFlags_AlwaysClamp);
			break;
		case ParamKind::kAxis:
			changed = ImGui::Combo(info.label, &(params.*info.integer), "X\0Y\0Z\0");
			break;
		case ParamKind::kFlag:
			changed = ImGui::Checkbox(info.label, &(params.*info.flag));
			break;
	}
	return changed;
}

}  // namespace

void MeshEditor::Draw3D(const ModelDocument& document, ImageCache& images)
{
	EditRenderer::Options options;
	options.mode = mode_;
	options.xray = xray_;
	options.show_edges = tool_ == MeshTool::kEdit || show_wire_;
	options.show_selection = tool_ == MeshTool::kEdit;
	options.show_colors = tool_ == MeshTool::kVertexPaint;
	options.weight_bone = tool_ == MeshTool::kWeightPaint ? brush_bone_ : kNone;
	if (painter_ || tool_ == MeshTool::kTexturePaint)
	{
		if (tool_ == MeshTool::kTexturePaint && !paint_ready_)
		{
			SetupTexturePaint(document);
		}
		else if (tool_ == MeshTool::kTexturePaint && painter_ && paint_mesh_version_ != version_)
		{
			RefreshPaintTriangles(document);
		}
		SyncCanvas();
		options.texture_override = painter_ ? paint_texture_ : kNone;
		options.override_graph = canvas_.graph();
	}
	renderer_.Draw(mesh_, version_, to_world_, document, images, options);
}

const ScreenMesh& MeshEditor::screen()
{
	if (!screen_ || screen_version_ != version_ || !(screen_view_ == view_) || screen_xray_ != xray_)
	{
		screen_view_ = view_;
		screen_xray_ = xray_;
		screen_version_ = version_;
		screen_ = std::make_unique<ScreenMesh>(mesh_, to_world_, screen_view_, xray_);
	}
	return *screen_;
}

void MeshEditor::DrawToolbar()
{
	if (tool_ != MeshTool::kEdit)
	{
		if (tool_ == MeshTool::kSculpt)
		{
			for (int i = 0; i < kSculptKindCount; ++i)
			{
				const auto kind = static_cast<SculptKind>(i);
				if (Toggle(SculptName(kind), sculpt_ == kind))
				{
					sculpt_ = kind;
				}
			}
		}
		if (tool_ == MeshTool::kWeightPaint)
		{
			constexpr const char* kNames[] = {"足す", "引く", "値にする", "ぼかす"};
			for (int i = 0; i < 4; ++i)
			{
				const auto kind = static_cast<WeightBrush>(i);
				if (Toggle(kNames[i], weight_brush_ == kind))
				{
					weight_brush_ = kind;
				}
			}
		}
		if (Toggle("左右対称", mirror_x_, "X の反対側にも同じことをする"))
		{
			mirror_x_ = !mirror_x_;
		}
		if (Toggle("線", show_wire_, "メッシュの辺を出す"))
		{
			show_wire_ = !show_wire_;
		}
		if (tool_ == MeshTool::kTexturePaint &&
		    Toggle("UV", uv_open_, "塗っている画像を UV の画面にも出す。UV の画面でも塗れます"))
		{
			uv_open_ = !uv_open_;
		}
		ImGui::NewLine();
		return;
	}
	const auto mode = [this](const char* label, SelectMode kind, const char* help)
	{
		if (Toggle(label, mode_ == kind, help))
		{
			ChangeSelectMode(kind);
		}
	};
	mode("頂点", SelectMode::kVertex, "頂点で選ぶ (1)");
	mode("辺", SelectMode::kEdge, "辺で選ぶ (2)");
	mode("面", SelectMode::kFace, "面で選ぶ (3)");
	ImGui::SameLine(0.0f, Unit() * 0.6f);
	if (Toggle("移動", gizmo_ == TransformKind::kMove, "動かす取っ手を出す (G ですぐ動かす)"))
	{
		gizmo_ = TransformKind::kMove;
	}
	if (Toggle("回転", gizmo_ == TransformKind::kRotate, "回す取っ手を出す (R ですぐ回す)"))
	{
		gizmo_ = TransformKind::kRotate;
	}
	if (Toggle("拡大", gizmo_ == TransformKind::kScale, "大きさの取っ手を出す (S ですぐ変える)"))
	{
		gizmo_ = TransformKind::kScale;
	}
	ImGui::SameLine(0.0f, Unit() * 0.6f);
	if (Toggle("透かす", xray_, "隠れているところも選べるようにする (Alt+Z)"))
	{
		xray_ = !xray_;
	}
	if (Toggle("対称", mirror_x_, "X の反対側の頂点も一緒に動かす"))
	{
		mirror_x_ = !mirror_x_;
	}
	if (Toggle("なだらか", proportional_, "近くの頂点も一緒に、なだらかに動かす (O)。広さはホイール"))
	{
		proportional_ = !proportional_;
	}
	ImGui::SameLine(0.0f, Unit() * 0.6f);
	if (Toggle("ループカット", loop_cut_, "輪の形に辺を足す (Ctrl+R)。本数はホイール"))
	{
		loop_cut_ = !loop_cut_;
	}
	if (Toggle("ナイフ", knife_, "線を引いて切る (K)。Enter で決める"))
	{
		knife_ = !knife_;
		knife_points_.clear();
	}
	ImGui::SameLine(0.0f, Unit() * 0.6f);
	if (Toggle("UV", uv_open_, "画像の張り方を直す画面を出す"))
	{
		uv_open_ = !uv_open_;
	}
	ImGui::NewLine();
}

void MeshEditor::DrawMenus()
{
	if (tool_ != MeshTool::kEdit)
	{
		return;
	}
	for (const char* menu : {"選ぶ", "メッシュ", "頂点", "辺", "面", "加工", "UV", "法線", "消す"})
	{
		if (ImGui::BeginMenu(menu))
		{
			DrawOperatorItems(menu);
			ImGui::EndMenu();
		}
	}
}

void MeshEditor::DrawOperatorItems(std::string_view menu)
{
	for (const MeshOperator& op : MeshOperators())
	{
		if (menu == op.menu &&
		    ImGui::MenuItem(op.name, op.shortcut != 0 ? ShortcutText(op.shortcut).c_str() : nullptr))
		{
			Run(op);
		}
	}
}

void MeshEditor::ChangeSelectMode(SelectMode mode)
{
	if (mode == mode_)
	{
		return;
	}
	// 面から辺・頂点へは、その面の辺と頂点が選ばれたままになる。逆は、全部そろっているものだけ。
	FlushSelection(mesh_, mode_);
	mode_ = mode;
	FlushSelection(mesh_, mode_);
	Touch();
}

bool MeshEditor::HandleInput(const Area& area, const Projection& view)
{
	area_ = area;
	view_ = view;
	const ImGuiIO& io = ImGui::GetIO();
	mouse_x_ = io.MousePos.x - area.origin.x;
	mouse_y_ = io.MousePos.y - area.origin.y;
	const bool typing = io.WantTextInput;
	const bool popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);

	if (modal_.active())
	{
		modal_.MovePointer(view, {mouse_x_, mouse_y_, io.KeyCtrl, io.KeyShift});
		HandleModalKeys();
		return true;
	}
	if (dragging_)
	{
		const std::vector<ParamInfo>& params = last_.op->params;
		for (const ParamInfo& info : params)
		{
			if (info.kind == ParamKind::kCount && io.MouseWheel != 0.0f)
			{
				int& count = last_.params.*info.integer;
				count = std::clamp(count + (io.MouseWheel > 0.0f ? 1 : -1), static_cast<int>(info.min),
				                   static_cast<int>(info.max));
			}
			if (info.kind == ParamKind::kFlag && Pressed(ImGuiKey_I))
			{
				last_.params.*info.flag = !(last_.params.*info.flag);
			}
		}
		UpdateDrag();
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || Pressed(ImGuiKey_Enter))
		{
			FinishDrag(true);
		}
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape))
		{
			FinishDrag(false);
		}
		return true;
	}
	if (popup || typing)
	{
		return false;
	}
	if (tool_ != MeshTool::kEdit)
	{
		return UpdateBrush();
	}
	if (loop_cut_)
	{
		return UpdateLoopCut();
	}
	if (knife_)
	{
		return UpdateKnife();
	}
	if (circling_)
	{
		return UpdateCircle();
	}
	if (area.hovered)
	{
		HandleShortcuts();
	}
	if (modal_.active() || dragging_ || loop_cut_ || knife_ || circling_)
	{
		return true;
	}
	UpdatePointer();
	return false;
}

void MeshEditor::HandleModalKeys()
{
	const ImGuiIO& io = ImGui::GetIO();
	constexpr ImGuiKey kAxes[] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
	for (int i = 0; i < 3; ++i)
	{
		if (Pressed(kAxes[i]))
		{
			modal_.ToggleAxis(i, io.KeyShift);
		}
	}
	TypeNumber(modal_.number());
	if (proportional_ && io.MouseWheel != 0.0f)
	{
		proportional_radius_ *= io.MouseWheel > 0.0f ? 1.15f : 1.0f / 1.15f;
	}
	UpdateModal();
	const bool released = finish_on_release_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
	const bool clicked = !finish_on_release_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	if (released || clicked || Pressed(ImGuiKey_Enter) || Pressed(ImGuiKey_KeypadEnter))
	{
		FinishModal(true);
		// 決めたクリックで、別のものを選ばないようにする。
		ignore_click_ = clicked;
	}
	else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape))
	{
		FinishModal(false);
	}
}

void TypeNumber(NumberText& number)
{
	for (int i = 0; i < 10; ++i)
	{
		if (Pressed(static_cast<ImGuiKey>(ImGuiKey_0 + i)) ||
		    Pressed(static_cast<ImGuiKey>(ImGuiKey_Keypad0 + i)))
		{
			number.Type(static_cast<char>('0' + i));
		}
	}
	if (Pressed(ImGuiKey_Minus) || Pressed(ImGuiKey_KeypadSubtract))
	{
		number.Type('-');
	}
	if (Pressed(ImGuiKey_Period) || Pressed(ImGuiKey_KeypadDecimal))
	{
		number.Type('.');
	}
	if (Pressed(ImGuiKey_Backspace, true))
	{
		number.Type('\b');
	}
}

void MeshEditor::HandleShortcuts()
{
	const ImGuiIO& io = ImGui::GetIO();
	const int mods = io.KeyMods & ImGuiMod_Mask_;
	if (mods == 0)
	{
		if (Pressed(ImGuiKey_G))
		{
			BeginModal(TransformKind::kMove, "移動", false);
			return;
		}
		if (Pressed(ImGuiKey_R))
		{
			BeginModal(TransformKind::kRotate, "回転", false);
			return;
		}
		if (Pressed(ImGuiKey_S))
		{
			BeginModal(TransformKind::kScale, "拡大", false);
			return;
		}
		constexpr ImGuiKey kModes[] = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3};
		for (int i = 0; i < 3; ++i)
		{
			if (Pressed(kModes[i]))
			{
				ChangeSelectMode(static_cast<SelectMode>(i));
			}
		}
		if (Pressed(ImGuiKey_X) || Pressed(ImGuiKey_Delete))
		{
			open_delete_ = true;
		}
		if (Pressed(ImGuiKey_K))
		{
			knife_ = true;
			knife_points_.clear();
			return;
		}
		if (Pressed(ImGuiKey_C))
		{
			circling_ = true;
			return;
		}
		if (Pressed(ImGuiKey_O))
		{
			proportional_ = !proportional_;
		}
		if (Pressed(ImGuiKey_L))
		{
			SelectLinkedUnderMouse();
		}
	}
	if (mods == ImGuiMod_Ctrl && Pressed(ImGuiKey_R))
	{
		loop_cut_ = true;
		loop_edge_.reset();
		return;
	}
	if (mods == ImGuiMod_Alt && Pressed(ImGuiKey_Z))
	{
		xray_ = !xray_;
	}
	if (Pressed(ImGuiKey_F3))
	{
		open_search_ = true;
	}
	for (const MeshOperator& op : MeshOperators())
	{
		const int wanted = op.shortcut & ImGuiMod_Mask_;
		const auto key = static_cast<ImGuiKey>(op.shortcut & ~ImGuiMod_Mask_);
		if (op.shortcut != 0 && wanted == mods && Pressed(key))
		{
			Run(op);
			return;
		}
	}
}

void MeshEditor::SelectLinkedUnderMouse()
{
	const auto hit = screen().PickFace(mouse_x_, mouse_y_);
	if (!hit)
	{
		return;
	}
	EditMesh part = mesh_;
	SelectAll(part, false);
	part.vertices[part.faces[hit->face].corners[0].vertex].selected = true;
	SelectLinked(part);
	for (std::size_t v = 0; v < mesh_.vertices.size(); ++v)
	{
		mesh_.vertices[v].selected = mesh_.vertices[v].selected || part.vertices[v].selected;
	}
	FlushSelection(mesh_, SelectMode::kVertex);
	Push("つながっている全部");
}

// クリックと囲みで選ぶ。取っ手をつかんだら、動かし始める。
void MeshEditor::UpdatePointer()
{
	const ImGuiIO& io = ImGui::GetIO();
	if (area_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		if (hovered_handle_)
		{
			BeginModal(hovered_handle_->kind, hovered_handle_->kind == TransformKind::kMove ? "移動"
			                                  : hovered_handle_->kind == TransformKind::kRotate
			                                      ? "回転"
			                                      : "拡大",
			           false);
			if (modal_.active())
			{
				finish_on_release_ = true;
				if (hovered_handle_->axis >= 0)
				{
					modal_.ToggleAxis(hovered_handle_->axis, hovered_handle_->plane);
				}
			}
			return;
		}
		pressed_ = true;
		boxing_ = false;
		box_start_ = {mouse_x_, mouse_y_};
	}
	if (area_.hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
	    std::hypot(io.MouseDragMaxDistanceSqr[1], 0.0f) < kDragThreshold * kDragThreshold)
	{
		open_context_ = true;
	}
	if (!pressed_)
	{
		return;
	}
	if (std::hypot(mouse_x_ - box_start_.x, mouse_y_ - box_start_.y) > kDragThreshold)
	{
		boxing_ = true;
	}
	if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		return;
	}
	pressed_ = false;
	if (std::exchange(ignore_click_, false))
	{
		boxing_ = false;
		return;
	}
	if (boxing_)
	{
		boxing_ = false;
		if (!io.KeyShift && !io.KeyCtrl)
		{
			SelectAll(mesh_, false);
		}
		const bool removing = io.KeyCtrl;
		screen().SelectBox(mesh_, mode_, box_start_.x, box_start_.y, mouse_x_, mouse_y_, !removing);
		FlushSelection(mesh_, mode_);
		Push("囲んで選ぶ");
		return;
	}
	Click();
}

void MeshEditor::Click()
{
	const ImGuiIO& io = ImGui::GetIO();
	const ScreenMesh& view = screen();
	const float radius = kPickRadius * Unit() / 17.0f;
	if (io.KeyAlt)
	{
		// Alt でループ、Ctrl+Alt でリング。
		const auto edge = view.PickEdge(mouse_x_, mouse_y_, radius * 1.5f);
		if (!edge)
		{
			return;
		}
		const Topology& links = topology();
		const std::vector<EdgeKey> found =
		    io.KeyCtrl ? FindEdgeRing(mesh_, links, *edge) : FindEdgeLoop(links, *edge);
		if (!io.KeyShift)
		{
			SelectAll(mesh_, false);
		}
		if (mode_ == SelectMode::kFace)
		{
			// 面で選んでいるときは、その帯の面を選ぶ。
			for (const EdgeKey ring : FindEdgeRing(mesh_, links, *edge))
			{
				for (const FaceCorner& fc : links.edges.at(ring))
				{
					mesh_.faces[fc.face].selected = true;
				}
			}
		}
		else
		{
			mesh_.selected_edges.insert(found.begin(), found.end());
			for (const EdgeKey e : mesh_.selected_edges)
			{
				mesh_.vertices[EdgeA(e)].selected = true;
				mesh_.vertices[EdgeB(e)].selected = true;
			}
		}
		FlushSelection(mesh_, mode_);
		Push(io.KeyCtrl ? "リングを選ぶ" : "ループを選ぶ");
		return;
	}
	const bool add = io.KeyShift;
	bool changed = false;
	const auto clear = [&]
	{
		if (!add)
		{
			SelectAll(mesh_, false);
		}
		changed = true;
	};
	if (mode_ == SelectMode::kVertex)
	{
		if (const auto vertex = view.PickVertex(mouse_x_, mouse_y_, radius))
		{
			const bool was = mesh_.vertices[*vertex].selected;
			clear();
			mesh_.vertices[*vertex].selected = !(add && was);
		}
	}
	else if (mode_ == SelectMode::kEdge)
	{
		if (const auto edge = view.PickEdge(mouse_x_, mouse_y_, radius))
		{
			const bool was = mesh_.selected_edges.contains(*edge);
			clear();
			if (add && was)
			{
				mesh_.selected_edges.erase(*edge);
			}
			else
			{
				mesh_.selected_edges.insert(*edge);
			}
		}
	}
	else if (const auto face = view.PickFace(mouse_x_, mouse_y_))
	{
		const bool was = mesh_.faces[face->face].selected;
		clear();
		mesh_.faces[face->face].selected = !(add && was);
	}
	if (!changed && !add && HasSelection(mesh_))
	{
		// 何も無いところを押したら、選ぶのをやめる。
		clear();
	}
	if (changed)
	{
		FlushSelection(mesh_, mode_);
		Push("選ぶ");
	}
}

bool MeshEditor::UpdateLoopCut()
{
	const ImGuiIO& io = ImGui::GetIO();
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape))
	{
		loop_cut_ = false;
		loop_preview_.clear();
		return true;
	}
	const int cuts = std::clamp(loop_cuts_ + (io.MouseWheel > 0.0f   ? 1
	                                          : io.MouseWheel < 0.0f ? -1
	                                                                 : 0),
	                            1, 64);
	std::optional<EdgeKey> edge;
	if (area_.hovered)
	{
		edge = screen().PickEdge(mouse_x_, mouse_y_, Unit() * 2.5f);
	}
	if (edge != loop_edge_ || cuts != loop_cuts_)
	{
		loop_edge_ = edge;
		loop_cuts_ = cuts;
		PreviewLoopCut();
	}
	if (area_.hovered && loop_edge_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		ApplyLoopCut();
	}
	return true;
}

bool MeshEditor::UpdateKnife()
{
	if (Pressed(ImGuiKey_Escape) || (ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
	                                 ImGui::GetIO().MouseDragMaxDistanceSqr[1] < 16.0f))
	{
		knife_ = false;
		knife_points_.clear();
		return true;
	}
	if (area_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		knife_points_.push_back({mouse_x_, mouse_y_});
	}
	if (Pressed(ImGuiKey_Enter) || Pressed(ImGuiKey_KeypadEnter) || Pressed(ImGuiKey_Space))
	{
		ApplyKnife();
	}
	return false;
}

bool MeshEditor::UpdateCircle()
{
	const ImGuiIO& io = ImGui::GetIO();
	circle_radius_ = std::clamp(circle_radius_ * std::pow(1.15f, io.MouseWheel), 4.0f, 600.0f);
	const bool left = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	const bool middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
	if (area_.hovered && (left || middle))
	{
		screen().SelectCircle(mesh_, mode_, mouse_x_, mouse_y_, circle_radius_,
		                      left && !io.KeyShift);
		FlushSelection(mesh_, mode_);
		Touch();
	}
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape) ||
	    Pressed(ImGuiKey_Enter))
	{
		circling_ = false;
		Push("円で選ぶ");
	}
	return true;
}

bool MeshEditor::UpdateBrush()
{
	const ImGuiIO& io = ImGui::GetIO();
	if (Pressed(ImGuiKey_LeftBracket, true))
	{
		brush_pixels_ = std::max(brush_pixels_ / 1.15f, 3.0f);
	}
	if (Pressed(ImGuiKey_RightBracket, true))
	{
		brush_pixels_ = std::min(brush_pixels_ * 1.15f, 800.0f);
	}
	const bool resizing = io.KeyAlt && io.MouseWheel != 0.0f;
	if (resizing)
	{
		brush_pixels_ = std::clamp(brush_pixels_ * std::pow(1.15f, io.MouseWheel), 3.0f, 800.0f);
	}
	const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (!down)
	{
		EndStroke();
	}
	const bool grabbing = stroking_ && tool_ == MeshTool::kSculpt && sculpt_ == SculptKind::kGrab;
	if (!grabbing)
	{
		brush_center_.reset();
		if (area_.hovered || stroking_)
		{
			if (const auto hit = screen().PickFace(mouse_x_, mouse_y_))
			{
				brush_center_ = hit->point;
				brush_face_ = hit->face;
			}
		}
	}
	// スポイト: マウスの下の画像の色を、塗る色にする。
	if (tool_ == MeshTool::kTexturePaint && painter_ && area_.hovered && brush_center_ &&
	    brush_face_ < mesh_.faces.size() && Pressed(ImGuiKey_S) && (io.KeyMods & ImGuiMod_Mask_) == 0)
	{
		const Vec3 point = TransformPoint(*brush_center_, to_mesh_);
		if (const auto uv =
		        UvAtPoint(paint_triangles_, point, FaceNormal(mesh_, mesh_.faces[brush_face_])))
		{
			brush_color_ = painter_->ColorAt(*uv);
		}
	}
	if (area_.hovered && brush_center_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		stroking_ = true;
		last_brush_x_ = mouse_x_;
		last_brush_y_ = mouse_y_;
	}
	if (!stroking_ || !brush_center_)
	{
		return resizing;
	}
	Vec3 drag;
	if (grabbing)
	{
		const float pixel = view_.PixelSize(*brush_center_);
		drag = view_.right() * ((mouse_x_ - last_brush_x_) * pixel) +
		       view_.up() * ((last_brush_y_ - mouse_y_) * pixel);
	}
	last_brush_x_ = mouse_x_;
	last_brush_y_ = mouse_y_;
	if (!grabbing || drag != Vec3{})
	{
		StrokeAt(*brush_center_, drag, io.KeyCtrl, io.KeyShift);
		*brush_center_ = *brush_center_ + drag;
	}
	return resizing;
}

void MeshEditor::DrawOverlay(const Area& area, const Projection& view)
{
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const ImVec2 origin = area.origin;
	const auto pixel = [&](const Vec3& world) -> std::optional<ImVec2>
	{
		const auto point = view.ToScreen(world);
		return point ? std::optional(ImVec2(origin.x + point->x, origin.y + point->y)) : std::nullopt;
	};
	const ImVec2 mouse(origin.x + mouse_x_, origin.y + mouse_y_);
	constexpr ImU32 kAccent = IM_COL32(255, 165, 60, 255);
	constexpr ImU32 kWhite = IM_COL32(240, 242, 248, 230);

	if (tool_ != MeshTool::kEdit)
	{
		if (brush_center_)
		{
			if (const auto center = pixel(*brush_center_))
			{
				draw->AddCircle(*center, brush_pixels_, kWhite, 0, 1.5f);
				draw->AddCircleFilled(*center, 2.0f, kWhite);
			}
		}
		return;
	}
	if (mode_ == SelectMode::kVertex)
	{
		const ScreenMesh& points = screen();
		const float half = Unit() * 0.13f;
		for (std::uint32_t v = 0; v < mesh_.vertices.size(); ++v)
		{
			if (!points.IsVertexVisible(v))
			{
				continue;
			}
			const ScreenPoint& p = *points.vertex(v);
			const ImVec2 at(origin.x + p.x, origin.y + p.y);
			const bool selected = mesh_.vertices[v].selected;
			const float size = selected ? half * 1.5f : half;
			draw->AddRectFilled({at.x - size, at.y - size}, {at.x + size, at.y + size},
			                    selected ? kAccent : IM_COL32(12, 12, 14, 255));
		}
	}
	for (const auto& [a, b] : loop_preview_)
	{
		const auto from = pixel(a);
		const auto to = pixel(b);
		if (from && to)
		{
			draw->AddLine(*from, *to, IM_COL32(255, 230, 60, 255), 2.5f);
		}
	}
	if (knife_)
	{
		std::vector<ImVec2> line;
		for (const ImVec2& p : knife_points_)
		{
			line.push_back({origin.x + p.x, origin.y + p.y});
			draw->AddCircleFilled(line.back(), 4.0f, IM_COL32(90, 230, 120, 255));
		}
		line.push_back(mouse);
		draw->AddPolyline(line.data(), static_cast<int>(line.size()), IM_COL32(90, 230, 120, 255),
		                  2.0f);
	}
	if (circling_)
	{
		draw->AddCircle(mouse, circle_radius_, kWhite, 0, 1.5f);
	}
	if (boxing_)
	{
		const ImVec2 start(origin.x + box_start_.x, origin.y + box_start_.y);
		draw->AddRectFilled(start, mouse, IM_COL32(255, 165, 60, 30));
		draw->AddRect(start, mouse, kAccent);
	}
	if (modal_.active())
	{
		DrawAxisLine(draw, origin, view, modal_);
		if (proportional_)
		{
			if (const auto center = pixel(modal_.pivot()))
			{
				const float scale = Length(TransformDirection({1, 0, 0}, to_world_));
				draw->AddCircle(*center,
				                proportional_radius_ * scale / view.PixelSize(modal_.pivot()), kWhite,
				                0, 1.0f);
			}
		}
	}
	hovered_handle_.reset();
	const bool busy = modal_.active() || dragging_ || loop_cut_ || knife_ || circling_ || pressed_;
	if (!busy && HasSelection(mesh_))
	{
		hovered_handle_ = DrawGizmo(draw, origin, view, SelectedCenter(),
		                            {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}, gizmo_,
		                            area.hovered);
	}
	DrawPopups();
}

void MeshEditor::DrawPopups()
{
	if (std::exchange(open_delete_, false))
	{
		ImGui::OpenPopup("##delete");
	}
	if (std::exchange(open_context_, false))
	{
		ImGui::OpenPopup("##context");
	}
	if (std::exchange(open_search_, false))
	{
		search_[0] = '\0';
		ImGui::OpenPopup("##search");
	}
	if (ImGui::BeginPopup("##delete"))
	{
		ImGui::TextDisabled("消す");
		DrawOperatorItems("消す");
		ImGui::EndPopup();
	}
	if (ImGui::BeginPopup("##context"))
	{
		const char* menu = mode_ == SelectMode::kVertex ? "頂点"
		                   : mode_ == SelectMode::kEdge ? "辺"
		                                                : "面";
		ImGui::TextDisabled("%s", menu);
		DrawOperatorItems(menu);
		ImGui::EndPopup();
	}
	ImGui::SetNextWindowPos({area_.origin.x + area_.size.x * 0.5f, area_.origin.y + Unit() * 2.0f},
	                        ImGuiCond_Appearing, {0.5f, 0.0f});
	ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, area_.size.y * 0.8f});
	if (ImGui::BeginPopup("##search"))
	{
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(Unit() * 16.0f);
		const bool entered = ImGui::InputTextWithHint("##text", "操作の名前", search_, sizeof(search_),
		                                              ImGuiInputTextFlags_EnterReturnsTrue);
		const std::string wanted = ToLowerAscii(search_);
		const MeshOperator* chosen = nullptr;
		bool first = true;
		for (const MeshOperator& op : MeshOperators())
		{
			const std::string text = std::string(op.name) + " " + op.menu + " " + op.id;
			if (text.find(wanted) == std::string::npos)
			{
				continue;
			}
			const std::string label = std::format("{}  ({})", op.name, op.menu);
			if (ImGui::MenuItem(label.c_str(),
			                    op.shortcut != 0 ? ShortcutText(op.shortcut).c_str() : nullptr) ||
			    (entered && first))
			{
				chosen = &op;
			}
			first = false;
		}
		if (first)
		{
			ImGui::TextDisabled("見つかりません");
		}
		if (chosen != nullptr)
		{
			ImGui::CloseCurrentPopup();
			Run(*chosen);
		}
		ImGui::EndPopup();
	}
}

void MeshEditor::DrawLastOperator(const Area& area)
{
	if (!last_.op || dragging_ || modal_.active() || last_.position != position_)
	{
		return;
	}
	const float margin = Unit() * 0.6f;
	// 下の端には操作の説明を出すので、その上に置く。
	ImGui::SetNextWindowPos({area.origin.x + margin, area.origin.y + area.size.y - Unit() * 2.4f},
	                        ImGuiCond_Always, {0.0f, 1.0f});
	ImGui::SetNextWindowBgAlpha(0.92f);
	constexpr ImGuiWindowFlags kFlags =
	    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
	    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking |
	    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
	if (ImGui::Begin("##last_operator", nullptr, kFlags))
	{
		ImGui::TextUnformatted(last_.op->name);
		ImGui::Separator();
		bool changed = false;
		for (const ParamInfo& info : last_.op->params)
		{
			changed = EditParam(info, last_.params, Size()) || changed;
		}
		if (changed)
		{
			RerunLast();
		}
	}
	ImGui::End();
}

void MeshEditor::DrawSidePanel(const ModelDocument& document)
{
	if (tool_ == MeshTool::kEdit)
	{
		const auto vertices = std::ranges::count_if(mesh_.vertices, &EditVertex::selected);
		const auto faces = std::ranges::count_if(mesh_.faces, &EditFace::selected);
		ImGui::TextDisabled("頂点 %lld / %zu   辺 %zu   面 %lld / %zu",
		                    static_cast<long long>(vertices), mesh_.vertices.size(),
		                    mesh_.selected_edges.size(), static_cast<long long>(faces),
		                    mesh_.faces.size());
		if (vertices > 0)
		{
			ImGui::SeparatorText("選んだ頂点の真ん中");
			const Vec3 center = SelectedCenter();
			Vec3 edited = center;
			ImGui::SetNextItemWidth(-1);
			if (ImGui::DragFloat3("##center", &edited.x, Size() * 0.002f, 0, 0, "%.4g"))
			{
				const Vec3 offset = TransformDirection(edited - center, to_mesh_);
				for (EditVertex& vertex : mesh_.vertices)
				{
					if (vertex.selected)
					{
						vertex.position = vertex.position + offset;
					}
				}
				Touch();
			}
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RecalculateNormals(mesh_);
				Push("位置を入れる");
			}
		}
		ImGui::SeparatorText("マテリアル");
		for (std::uint32_t slot = 0; slot < mesh_.materials.size(); ++slot)
		{
			ImGui::PushID(static_cast<int>(slot));
			ImGui::BeginDisabled(faces == 0);
			if (ImGui::SmallButton("付ける"))
			{
				AssignMaterial(slot, mesh_.materials[slot]);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::SmallButton("選ぶ"))
			{
				SelectByMaterial(mesh_, slot);
				mode_ = SelectMode::kFace;
				Push("マテリアルで選ぶ");
			}
			ImGui::SameLine();
			ImGui::TextUnformatted(document.materials[mesh_.materials[slot]].name.c_str());
			ImGui::PopID();
		}
		ImGui::BeginDisabled(faces == 0);
		if (ImGui::BeginCombo("##other", "ほかのマテリアルを付ける…"))
		{
			for (int i = 0; i < static_cast<int>(document.materials.size()); ++i)
			{
				const bool used = std::ranges::find(mesh_.materials, i) != mesh_.materials.end();
				if (!used && ImGui::Selectable(document.materials[i].name.c_str()))
				{
					AssignMaterial(static_cast<std::uint32_t>(mesh_.materials.size()), i);
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		DrawShapeSection();
		return;
	}

	ImGui::SeparatorText("ブラシ");
	ImGui::SliderFloat("大きさ", &brush_pixels_, 3.0f, 400.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
	ImGui::SliderFloat("強さ", &brush_strength_, 0.01f, 1.0f, "%.2f");
	if (tool_ == MeshTool::kTexturePaint)
	{
		DrawTexturePaintSection(document);
	}
	if (tool_ == MeshTool::kVertexPaint || tool_ == MeshTool::kTexturePaint)
	{
		ImGui::ColorPicker4("##color", &brush_color_.x,
		                    ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoSidePreview);
	}
	if (tool_ == MeshTool::kWeightPaint)
	{
		ImGui::SliderFloat("値", &brush_weight_, 0.0f, 1.0f, "%.2f");
		ImGui::SeparatorText("骨");
		for (int i = 0; i < static_cast<int>(bone_names_.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(bone_names_[i].c_str(), brush_bone_ == i))
			{
				brush_bone_ = i;
			}
			ImGui::PopID();
		}
	}
	if (tool_ == MeshTool::kSculpt)
	{
		DrawShapeSection();
	}
}

// どの形を直すか。シェイプを選ぶと、基本の形は変えずに、そのシェイプの動きだけを直す。
void MeshEditor::DrawShapeSection()
{
	ImGui::SeparatorText("シェイプ");
	const int active = mesh_.active_shape;
	const char* basis = "基本の形";
	ImGui::SetNextItemWidth(-1);
	if (ImGui::BeginCombo("##shape", active == kNone ? basis : mesh_.shape_names[active].c_str()))
	{
		if (ImGui::Selectable(basis, active == kNone))
		{
			SetShape(kNone);
		}
		for (int i = 0; i < static_cast<int>(mesh_.shape_names.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(mesh_.shape_names[i].c_str(), active == i))
			{
				SetShape(i);
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("直す形を選ぶ");
	if (active != kNone)
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored({0.98f, 0.75f, 0.35f, 1.0f},
		                   "「%s」の動きを直しています。基本の形は変わりません",
		                   mesh_.shape_names[active].c_str());
		ImGui::PopTextWrapPos();
	}
	if (ImGui::Button("新しいシェイプを作って直す"))
	{
		AddShape("シェイプ");
	}
}

std::string MeshEditor::StatusText() const
{
	if (modal_.active())
	{
		return modal_.Describe() +
		       "    X・Y・Z:軸  Shift+X:面  数字:値  Ctrl:きりよく  クリック:決める  右クリック:やめる";
	}
	if (dragging_)
	{
		return std::format("{}  {:.4g}    マウス:量  ホイール:分け方  クリック:決める  右クリック:やめる",
		                   last_.op->name, last_.params.amount);
	}
	if (loop_cut_)
	{
		return std::format("ループカット  {} 本    ホイール:本数  クリック:決める  右クリック:やめる",
		                   loop_cuts_);
	}
	if (knife_)
	{
		return "ナイフ    クリック:点を置く  Enter:切る  Esc:やめる";
	}
	if (circling_)
	{
		return "円で選ぶ    ドラッグ:選ぶ  Shift+ドラッグ:外す  ホイール:大きさ  右クリック:終わる";
	}
	if (tool_ == MeshTool::kTexturePaint)
	{
		return "ドラッグ:塗る (UV の画面でも)  S:色を拾う  [ ]:大きさ  Tab:終わる";
	}
	if (tool_ != MeshTool::kEdit)
	{
		return "ドラッグ:塗る  Ctrl:逆  Shift:なめらか  [ ]:大きさ  Tab:終わる";
	}
	return "クリック:選ぶ  ドラッグ:囲む  Alt+クリック:ループ  G・R・S:動かす  E:押し出し  F3:操作を探す  Tab:終わる";
}

}  // namespace dxe
