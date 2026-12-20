#include "pose_editor.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

#include "dxe/document_ops.h"
#include "dxe/skeleton.h"

namespace dxe
{

namespace
{

constexpr float kPickRadius = 14.0f;
constexpr ImU32 kSelectedColor = IM_COL32(255, 165, 60, 255);
constexpr ImU32 kCurrentColor = IM_COL32(255, 225, 150, 255);

float Unit() { return ImGui::GetFontSize(); }
bool Pressed(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }

bool Toggle(const char* label, bool on, const char* help)
{
	ImGui::PushStyleColor(ImGuiCol_Button,
	                      ImGui::GetStyleColorVec4(on ? ImGuiCol_ButtonActive : ImGuiCol_Button));
	const bool pressed = ImGui::Button(label);
	ImGui::PopStyleColor();
	ImGui::SetItemTooltip("%s", help);
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	return pressed;
}

float DistanceToSegment(const ImVec2& p, const ImVec2& a, const ImVec2& b)
{
	const ImVec2 along(b.x - a.x, b.y - a.y);
	const float length = along.x * along.x + along.y * along.y;
	const float t =
	    length > 0.0f
	        ? std::clamp(((p.x - a.x) * along.x + (p.y - a.y) * along.y) / length, 0.0f, 1.0f)
	        : 0.0f;
	return std::hypot(p.x - a.x - along.x * t, p.y - a.y - along.y * t);
}

// 骨ごとの、画面の上での付け根と先。先は子の付け根で、子が無ければ短く伸ばす。
struct ScreenBone
{
	int node = kNone;
	ImVec2 head;
	std::vector<ImVec2> tails;
};
std::vector<ScreenBone> ProjectBones(const ModelDocument& document,
                                     const std::vector<bool>& is_bone,
                                     const Pose& pose,
                                     const Projection& view)
{
	const std::vector<Mat4> world = WorldMatrices(document, pose);
	std::vector<std::optional<ImVec2>> heads(world.size());
	std::vector<std::vector<int>> children(world.size());
	for (std::size_t i = 0; i < world.size(); ++i)
	{
		const auto p = view.ToScreen(TransformPoint({}, world[i]));
		heads[i] = p && is_bone[i] ? std::optional(ImVec2(p->x, p->y)) : std::nullopt;
		const int parent = document.nodes[i].parent;
		if (heads[i] && parent != kNone)
		{
			children[parent].push_back(static_cast<int>(i));
		}
	}
	std::vector<ScreenBone> out;
	for (std::size_t i = 0; i < world.size(); ++i)
	{
		if (!heads[i])
		{
			continue;
		}
		ScreenBone bone{static_cast<int>(i), *heads[i], {}};
		for (const int child : children[i])
		{
			bone.tails.push_back(*heads[child]);
		}
		const int parent = document.nodes[i].parent;
		if (bone.tails.empty() && parent != kNone && heads[parent])
		{
			const ImVec2 from = *heads[parent];
			bone.tails.push_back({bone.head.x + (bone.head.x - from.x) * 0.35f,
			                      bone.head.y + (bone.head.y - from.y) * 0.35f});
		}
		out.push_back(std::move(bone));
	}
	return out;
}

void DrawBone(ImDrawList* draw, const ImVec2& head, const ImVec2& tail, ImU32 color, bool filled)
{
	const ImVec2 along(tail.x - head.x, tail.y - head.y);
	const float length = std::hypot(along.x, along.y);
	if (length < 2.0f)
	{
		return;
	}
	const float width = std::clamp(length * 0.09f, 2.0f, 10.0f);
	const ImVec2 side(-along.y / length * width, along.x / length * width);
	const ImVec2 middle(head.x + along.x * 0.15f, head.y + along.y * 0.15f);
	const ImVec2 points[] = {head, {middle.x + side.x, middle.y + side.y}, tail,
	                         {middle.x - side.x, middle.y - side.y}};
	draw->AddConvexPolyFilled(points, 4, (color & 0x00ffffff) | (filled ? 0x90000000 : 0x38000000));
	draw->AddPolyline(points, 4, color, 1.4f, ImDrawFlags_Closed);
}

}  // namespace

void PoseEditor::Begin(BoneTool tool)
{
	const bool was_active = active_;
	active_ = true;
	tool_ = tool;
	modal_.End();
	extruding_ = false;
	held_.reset();
	if (!was_active || tool == BoneTool::kRest)
	{
		gizmo_ = tool == BoneTool::kRest ? TransformKind::kMove : TransformKind::kRotate;
	}
}

void PoseEditor::End()
{
	active_ = false;
	modal_.End();
	extruding_ = false;
	held_.reset();
}

std::vector<bool> PoseEditor::Bones(const ModelDocument& document) const
{
	std::vector<bool> out = FindBones(document);
	std::vector<bool> has_mesh(document.nodes.size(), false);
	for (const Mesh& mesh : document.meshes)
	{
		has_mesh[mesh.node] = true;
	}
	for (std::size_t i = 0; i < out.size(); ++i)
	{
		out[i] = out[i] || !has_mesh[i];
	}
	return out;
}

Pose PoseEditor::Shown(const ModelDocument& document, int clip, float time) const
{
	if (tool_ == BoneTool::kRest)
	{
		return RestPose(document);
	}
	if (held_ && held_clip_ == clip && held_time_ == time && held_->size() == document.nodes.size())
	{
		return *held_;
	}
	return SamplePose(document, clip, time);
}

Pose PoseEditor::Displayed(Scene scene) const
{
	// 初期の姿勢を直している間は、メッシュを動かさない。
	return tool_ == BoneTool::kRest ? RestPose(scene.document) : MovedPose(scene);
}

Vec3 PoseEditor::HeadOf(const Scene& scene, int node) const
{
	return TransformPoint(
	    {}, WorldMatrices(scene.document, Shown(scene.document, scene.clip, scene.time))[node]);
}

// ---- キー ----

void PoseEditor::KeyPose(const Scene& scene,
                         const Pose& pose,
                         const std::vector<int>& nodes,
                         int channels,
                         std::string name)
{
	held_.reset();
	edit_ = DocumentEdit{std::move(name),
	                     [pose, nodes, channels, clip = scene.clip, time = scene.time](
	                         ModelDocument& document)
	                     {
		                     const int target =
		                         clip == kNone ? AddClip(document, "アニメ", 60.0f, 30.0f) : clip;
		                     SetPoseKeys(document.clips[target], pose, nodes, time, channels);
		                     return true;
	                     },
	                     nullptr};
}

void PoseEditor::KeySelected(const Scene& scene, int channels)
{
	if (scene.selected.empty())
	{
		message_ = "キーを打つ骨を選んでください";
		return;
	}
	KeyPose(scene, Shown(scene.document, scene.clip, scene.time), scene.selected, channels,
	        "キーを打つ");
}

void PoseEditor::HoldPose(const Scene& scene, Pose pose)
{
	held_ = std::move(pose);
	held_clip_ = scene.clip;
	held_time_ = scene.time;
}

// 動かしたあとの姿勢を、キーにするか、覚えておく。
void PoseEditor::FinishModal(const Scene& scene)
{
	const TransformKind kind = modal_.kind();
	constexpr const char* kNames[] = {"骨を動かす", "骨を回す", "骨の大きさを変える"};
	const std::string name = kNames[static_cast<int>(kind)];
	if (tool_ == BoneTool::kRest)
	{
		const auto made = std::make_shared<int>(kNone);
		if (extruding_)
		{
			const Vec3 place = TransformPoint(modal_.pivot(), modal_.matrix());
			edit_ = DocumentEdit{"骨を伸ばす",
			                     [place, parent = scene.current, made](ModelDocument& document)
			                     {
				                     *made = AddBone(document, "Bone", parent, place);
				                     return true;
			                     },
			                     made};
		}
		else
		{
			edit_ = DocumentEdit{name,
			                     [nodes = scene.selected, matrix = modal_.matrix()](
			                         ModelDocument& document)
			                     {
				                     const std::vector<Node> old = document.nodes;
				                     TransformNodes(document, nodes, matrix);
				                     RebindSkins(document, old);
				                     return true;
			                     },
			                     nullptr};
		}
		modal_.End();
		extruding_ = false;
		return;
	}
	Pose pose = MovedPose(scene);
	const std::vector<int> nodes = MovingNodes(scene);
	modal_.End();
	if (!auto_key_)
	{
		HoldPose(scene, std::move(pose));
		return;
	}
	const int channels = ik_ && kind == TransformKind::kMove ? kTurnKeys
	                     : kind == TransformKind::kMove      ? kMoveKeys
	                     : kind == TransformKind::kRotate    ? kTurnKeys
	                                                         : kScaleKeys;
	KeyPose(scene, pose, nodes, channels, name);
}

// ---- 動かす ----

std::vector<int> PoseEditor::MovingNodes(const Scene& scene) const
{
	std::vector<int> nodes = scene.selected;
	if (!ik_ || modal_.kind() != TransformKind::kMove || scene.current == kNone)
	{
		return nodes;
	}
	nodes = {scene.current};
	for (int i = 0; i < ik_chain_ && scene.document.nodes[nodes.back()].parent != kNone; ++i)
	{
		nodes.push_back(scene.document.nodes[nodes.back()].parent);
	}
	return nodes;
}

Pose PoseEditor::MovedPose(const Scene& scene) const
{
	Pose pose = Shown(scene.document, scene.clip, scene.time);
	if (!modal_.active())
	{
		return pose;
	}
	const Mat4 matrix = modal_.matrix();
	if (modal_.kind() == TransformKind::kMove)
	{
		if (ik_ && scene.current != kNone)
		{
			SolveIk(scene.document, pose, scene.current, TransformPoint(modal_.pivot(), matrix),
			        ik_chain_);
		}
		else
		{
			MovePose(scene.document, pose, scene.selected, matrix);
		}
	}
	else if (modal_.kind() == TransformKind::kRotate)
	{
		TurnPoseEach(scene.document, pose, scene.selected, Decompose(matrix).rotation);
	}
	else
	{
		const Vec3 amount = modal_.amount();
		for (const int node : scene.selected)
		{
			Vec3& scale = pose[node].scale;
			scale = {scale.x * amount.x, scale.y * amount.y, scale.z * amount.z};
		}
	}
	return pose;
}

void PoseEditor::BeginModal(TransformKind kind, const Scene& scene)
{
	if (scene.selected.empty() || scene.current == kNone)
	{
		message_ = "動かす骨を選んでください";
		return;
	}
	if (ik_ && kind == TransformKind::kMove && tool_ == BoneTool::kPose &&
	    scene.document.nodes[scene.current].parent == kNone)
	{
		message_ = "IK は、親のある骨 (手や足など) を選んで使ってください";
		return;
	}
	const std::vector<Mat4> world =
	    WorldMatrices(scene.document, Shown(scene.document, scene.clip, scene.time));
	const Mat4& m = world[scene.current];
	std::array<Vec3, 3> axes = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
	const bool local = tool_ == BoneTool::kPose && local_axes_;
	for (int i = 0; i < 3 && local; ++i)
	{
		axes[i] = Normalize(TransformDirection(axes[i], m), axes[i]);
	}
	modal_ = {};
	modal_.Begin(kind, TransformPoint({}, m), view_, mouse_x_, mouse_y_, axes);
	const float size = std::max(Length(ComputeBounds(scene.document).size()), 1e-3f);
	modal_.SetSnapStep(std::pow(10.0f, std::floor(std::log10(size * 0.2f))));
	finish_on_release_ = false;
}

void PoseEditor::BeginExtrude(const Scene& scene)
{
	const Vec3 place = scene.current == kNone ? Vec3{} : HeadOf(scene, scene.current);
	modal_ = {};
	modal_.Begin(TransformKind::kMove, place, view_, mouse_x_, mouse_y_,
	             {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}});
	extruding_ = true;
	finish_on_release_ = false;
}

void PoseEditor::UpdateModal(const Scene& scene)
{
	const ImGuiIO& io = ImGui::GetIO();
	modal_.MovePointer(view_, {mouse_x_, mouse_y_, io.KeyCtrl, io.KeyShift});
	constexpr ImGuiKey kAxes[] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
	for (int i = 0; i < 3; ++i)
	{
		if (Pressed(kAxes[i]))
		{
			modal_.ToggleAxis(i, io.KeyShift);
		}
	}
	TypeNumber(modal_.number());
	const bool released = finish_on_release_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
	const bool clicked = !finish_on_release_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	if (released || clicked || Pressed(ImGuiKey_Enter) || Pressed(ImGuiKey_KeypadEnter))
	{
		ignore_click_ = clicked;
		FinishModal(scene);
	}
	else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape))
	{
		modal_.End();
		extruding_ = false;
	}
}

int PoseEditor::PickBone(const Scene& scene, const Projection& view, float x, float y) const
{
	const ImVec2 mouse(x, y);
	float best = kPickRadius;
	int found = kNone;
	const Pose pose = Shown(scene.document, scene.clip, scene.time);
	for (const ScreenBone& bone :
	     ProjectBones(scene.document, Bones(scene.document), pose, view))
	{
		// 付け根の丸は、線より優先する。
		float distance = std::hypot(x - bone.head.x, y - bone.head.y) * 0.5f;
		for (const ImVec2& tail : bone.tails)
		{
			distance = std::min(distance, DistanceToSegment(mouse, bone.head, tail));
		}
		if (distance < best)
		{
			best = distance;
			found = bone.node;
		}
	}
	return found;
}

bool PoseEditor::HandleInput(const MeshEditor::Area& area, const Projection& view, Scene scene)
{
	view_ = view;
	const ImGuiIO& io = ImGui::GetIO();
	mouse_x_ = io.MousePos.x - area.origin.x;
	mouse_y_ = io.MousePos.y - area.origin.y;
	if (modal_.active())
	{
		UpdateModal(scene);
		return true;
	}
	if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) || io.WantTextInput || !area.hovered)
	{
		return false;
	}
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		if (handle_)
		{
			const GizmoHandle handle = *handle_;
			BeginModal(handle.kind, scene);
			finish_on_release_ = true;
			if (modal_.active() && handle.axis >= 0)
			{
				modal_.ToggleAxis(handle.axis, handle.plane);
			}
			return true;
		}
		pressed_ = true;
	}
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && std::exchange(pressed_, false) &&
	    !std::exchange(ignore_click_, false) && io.MouseDragMaxDistanceSqr[0] < 16.0f)
	{
		const int node = PickBone(scene, view, mouse_x_, mouse_y_);
		const auto it = std::ranges::find(scene.selected, node);
		if (!io.KeyShift)
		{
			scene.selected = node == kNone ? std::vector<int>() : std::vector{node};
			scene.current = node;
		}
		else if (node != kNone && it != scene.selected.end())
		{
			scene.selected.erase(it);
			scene.current = scene.selected.empty() ? kNone : scene.selected.back();
		}
		else if (node != kNone)
		{
			scene.selected.push_back(node);
			scene.current = node;
		}
	}
	HandleShortcuts(scene);
	return modal_.active();
}

void PoseEditor::HandleShortcuts(const Scene& scene)
{
	const int mods = ImGui::GetIO().KeyMods & ImGuiMod_Mask_;
	const auto chord = [mods](int wanted, ImGuiKey key) { return mods == wanted && Pressed(key); };
	if (chord(0, ImGuiKey_G))
	{
		BeginModal(TransformKind::kMove, scene);
	}
	else if (chord(0, ImGuiKey_R))
	{
		BeginModal(TransformKind::kRotate, scene);
	}
	else if (chord(0, ImGuiKey_S))
	{
		BeginModal(TransformKind::kScale, scene);
	}
	else if (chord(0, ImGuiKey_A) || chord(ImGuiMod_Alt, ImGuiKey_A))
	{
		scene.selected.clear();
		const std::vector<bool> bones = Bones(scene.document);
		for (int i = 0; mods == 0 && i < static_cast<int>(bones.size()); ++i)
		{
			if (bones[i])
			{
				scene.selected.push_back(i);
			}
		}
		scene.current = scene.selected.empty() ? kNone : scene.selected.back();
	}
	else if (tool_ == BoneTool::kRest)
	{
		if (chord(0, ImGuiKey_E))
		{
			BeginExtrude(scene);
		}
		else if ((chord(0, ImGuiKey_X) || chord(0, ImGuiKey_Delete)) && !scene.selected.empty())
		{
			edit_ = DocumentEdit{"骨を消す",
			                     [nodes = scene.selected](ModelDocument& document)
			                     {
				                     DeleteNodes(document, nodes, false);
				                     return true;
			                     },
			                     std::make_shared<int>(kNone)};
		}
	}
	else if (chord(0, ImGuiKey_I))
	{
		KeySelected(scene, kMoveKeys | kTurnKeys | kScaleKeys);
	}
	else if (chord(ImGuiMod_Alt, ImGuiKey_G) || chord(ImGuiMod_Alt, ImGuiKey_R) ||
	         chord(ImGuiMod_Alt, ImGuiKey_S))
	{
		ResetSelected(scene);
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_C))
	{
		copied_ = Shown(scene.document, scene.clip, scene.time);
		copied_nodes_ = scene.selected;
		message_ = std::format("{} 本の骨の姿勢をコピーしました", copied_nodes_.size());
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_V) || chord(ImGuiMod_Ctrl | ImGuiMod_Shift, ImGuiKey_V))
	{
		PastePose(scene, (mods & ImGuiMod_Shift) != 0);
	}
}

// 選んだ骨を、初期の姿勢に戻す。
void PoseEditor::ResetSelected(const Scene& scene)
{
	Pose pose = Shown(scene.document, scene.clip, scene.time);
	const Pose rest = RestPose(scene.document);
	for (const int node : scene.selected)
	{
		pose[node] = rest[node];
	}
	if (auto_key_ && !scene.selected.empty())
	{
		KeyPose(scene, pose, scene.selected, kMoveKeys | kTurnKeys | kScaleKeys, "初期の姿勢に戻す");
	}
	else
	{
		HoldPose(scene, std::move(pose));
	}
}

void PoseEditor::PastePose(const Scene& scene, bool mirrored)
{
	if (copied_.size() != scene.document.nodes.size() || copied_nodes_.empty())
	{
		message_ = "先に、骨を選んで Ctrl+C で姿勢をコピーしてください";
		return;
	}
	const std::vector<int> pairs = MirroredNodes(scene.document);
	const Pose source = mirrored ? MirrorPose(scene.document, copied_, pairs) : copied_;
	std::vector<int> nodes;
	Pose pose = Shown(scene.document, scene.clip, scene.time);
	for (const int node : copied_nodes_)
	{
		nodes.push_back(mirrored ? pairs[node] : node);
		pose[nodes.back()] = source[nodes.back()];
	}
	if (auto_key_)
	{
		KeyPose(scene, pose, nodes, kMoveKeys | kTurnKeys | kScaleKeys,
		        mirrored ? "左右を逆にして貼り付け" : "姿勢を貼り付け");
	}
	else
	{
		HoldPose(scene, std::move(pose));
	}
}

// ---- 画面 ----

void PoseEditor::DrawOverlay(const MeshEditor::Area& area, const Projection& view, Scene scene)
{
	ImDrawList* draw = ImGui::GetWindowDrawList();
	Pose pose = Shown(scene.document, scene.clip, scene.time);
	if (modal_.active() && tool_ == BoneTool::kPose)
	{
		pose = MovedPose(scene);
	}
	else if (modal_.active() && !extruding_)
	{
		ModelDocument moved;
		moved.nodes = scene.document.nodes;
		TransformNodes(moved, scene.selected, modal_.matrix());
		pose = RestPose(moved);
	}
	const ImVec2 o = area.origin;
	const auto at = [&o](const ImVec2& p) { return ImVec2(o.x + p.x, o.y + p.y); };
	const int under =
	    area.hovered && !modal_.active() && !handle_ ? PickBone(scene, view, mouse_x_, mouse_y_) : kNone;
	for (const ScreenBone& bone : ProjectBones(scene.document, Bones(scene.document), pose, view))
	{
		const bool selected =
		    std::ranges::find(scene.selected, bone.node) != scene.selected.end();
		const ImU32 color = bone.node == scene.current && selected ? kCurrentColor
		                    : selected                             ? kSelectedColor
		                    : bone.node == under ? IM_COL32(255, 255, 255, 255)
		                                         : IM_COL32(150, 190, 235, 220);
		for (const ImVec2& tail : bone.tails)
		{
			DrawBone(draw, at(bone.head), at(tail), color, selected);
		}
		draw->AddCircleFilled(at(bone.head), selected ? 4.5f : 3.0f, color);
		if (bone.node == under)
		{
			draw->AddText({o.x + bone.head.x + 10.0f, o.y + bone.head.y - Unit()},
			              IM_COL32(255, 255, 255, 255),
			              scene.document.nodes[bone.node].name.c_str());
		}
	}
	handle_.reset();
	if (modal_.active())
	{
		DrawAxisLine(draw, o, view, modal_);
		const auto from = view.ToScreen(modal_.pivot());
		const auto to = view.ToScreen(TransformPoint(modal_.pivot(), modal_.matrix()));
		if (extruding_ && from && to)
		{
			DrawBone(draw, at({from->x, from->y}), at({to->x, to->y}), kCurrentColor, true);
		}
		return;
	}
	if (scene.current == kNone || scene.selected.empty())
	{
		return;
	}
	const Mat4 world = WorldMatrices(scene.document, pose)[scene.current];
	std::array<Vec3, 3> axes = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
	for (int i = 0; i < 3 && tool_ == BoneTool::kPose && local_axes_; ++i)
	{
		axes[i] = Normalize(TransformDirection(axes[i], world), axes[i]);
	}
	handle_ = DrawGizmo(draw, o, view, TransformPoint({}, world), axes, gizmo_, area.hovered);
}

void PoseEditor::DrawToolbar()
{
	constexpr const char* kNames[] = {"移動", "回転", "拡大"};
	constexpr const char* kHelp[] = {"動かす取っ手を出す (G ですぐ動かす)", "回す取っ手を出す (R ですぐ回す)",
	                                 "大きさの取っ手を出す (S ですぐ変える)"};
	for (int i = 0; i < 3; ++i)
	{
		const auto kind = static_cast<TransformKind>(i);
		if (Toggle(kNames[i], gizmo_ == kind, kHelp[i]))
		{
			gizmo_ = kind;
		}
	}
	if (tool_ == BoneTool::kPose)
	{
		ImGui::SameLine(0.0f, Unit() * 0.6f);
		if (Toggle("骨の向き", local_axes_, "X・Y・Z を、全体ではなく骨の向きで決める"))
		{
			local_axes_ = !local_axes_;
		}
		if (Toggle("IK", ik_, "手や足を動かすと、親の骨が付いてくる"))
		{
			ik_ = !ik_;
		}
		if (ik_)
		{
			ImGui::SetNextItemWidth(Unit() * 5.0f);
			ImGui::SliderInt("##chain", &ik_chain_, 1, 10, "親 %d 本", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		}
		if (Toggle("自動キー", auto_key_, "骨を動かすたびに、今のフレームにキーを打つ"))
		{
			auto_key_ = !auto_key_;
		}
	}
	ImGui::NewLine();
}

void PoseEditor::DrawMenus(Scene scene)
{
	if (tool_ == BoneTool::kRest)
	{
		if (ImGui::BeginMenu("骨"))
		{
			DrawRestMenu(scene);
			ImGui::EndMenu();
		}
		return;
	}
	if (ImGui::BeginMenu("ポーズ"))
	{
		const bool any = !scene.selected.empty();
		if (ImGui::MenuItem("キーを打つ", "I", false, any))
		{
			KeySelected(scene, kMoveKeys | kTurnKeys | kScaleKeys);
		}
		if (ImGui::MenuItem("位置だけ", nullptr, false, any))
		{
			KeySelected(scene, kMoveKeys);
		}
		if (ImGui::MenuItem("回転だけ", nullptr, false, any))
		{
			KeySelected(scene, kTurnKeys);
		}
		if (ImGui::MenuItem("大きさだけ", nullptr, false, any))
		{
			KeySelected(scene, kScaleKeys);
		}
		ImGui::Separator();
		if (ImGui::MenuItem("姿勢をコピー", "Ctrl+C", false, any))
		{
			copied_ = Shown(scene.document, scene.clip, scene.time);
			copied_nodes_ = scene.selected;
		}
		if (ImGui::MenuItem("姿勢を貼り付け", "Ctrl+V", false, !copied_nodes_.empty()))
		{
			PastePose(scene, false);
		}
		if (ImGui::MenuItem("左右を逆にして貼り付け", "Ctrl+Shift+V", false, !copied_nodes_.empty()))
		{
			PastePose(scene, true);
		}
		ImGui::Separator();
		if (ImGui::MenuItem("選んだ骨を初期の姿勢に戻す", "Alt+R", false, any))
		{
			ResetSelected(scene);
		}
		if (ImGui::MenuItem("今の姿勢を、初期の姿勢にする"))
		{
			edit_ = DocumentEdit{"初期の姿勢を変える",
			                     [pose = Shown(scene.document, scene.clip, scene.time)](
			                         ModelDocument& document) { return ApplyPose(document, pose); },
			                     nullptr};
		}
		ImGui::EndMenu();
	}
}

void PoseEditor::DrawRestMenu(const Scene& scene)
{
	const bool one = scene.current != kNone;
	if (ImGui::MenuItem("伸ばす (先に足す)", "E"))
	{
		BeginExtrude(scene);
	}
	if (ImGui::BeginMenu("分ける", one))
	{
		for (int parts = 2; parts <= 8; ++parts)
		{
			if (ImGui::MenuItem(std::format("{} 本に", parts).c_str()))
			{
				edit_ = DocumentEdit{"骨を分ける", [node = scene.current, parts](ModelDocument& document)
				                     { return SubdivideBone(document, node, parts); }, nullptr};
			}
		}
		ImGui::EndMenu();
	}
	if (ImGui::MenuItem("左右の反対側に写す", nullptr, false, one))
	{
		edit_ = DocumentEdit{"骨を反対側に写す", [node = scene.current](ModelDocument& document)
		                     { return MirrorBones(document, node); }, nullptr};
	}
	if (ImGui::MenuItem("消す (子はつなぎ直す)", "X", false, one))
	{
		edit_ = DocumentEdit{"骨を消す",
		                     [nodes = scene.selected](ModelDocument& document)
		                     {
			                     DeleteNodes(document, nodes, false);
			                     return true;
		                     },
		                     std::make_shared<int>(kNone)};
	}
	ImGui::Separator();
	if (ImGui::BeginMenu("メッシュに自動でウェイトを付ける", !scene.document.meshes.empty()))
	{
		const std::vector<bool> is_bone = Bones(scene.document);
		std::vector<int> bones;
		for (int i = 0; i < static_cast<int>(is_bone.size()); ++i)
		{
			// 2 本以上選んであれば、その骨だけを使う。
			const bool chosen =
			    scene.selected.size() < 2 ||
			    std::ranges::find(scene.selected, i) != scene.selected.end();
			if (is_bone[i] && chosen)
			{
				bones.push_back(i);
			}
		}
		ImGui::TextDisabled("%s", scene.selected.size() < 2 ? "骨は全部を使います"
		                                                    : "選んだ骨だけを使います");
		for (int i = 0; i < static_cast<int>(scene.document.meshes.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::MenuItem(scene.document.meshes[i].name.c_str()))
			{
				edit_ = DocumentEdit{"自動でウェイトを付ける", [i, bones](ModelDocument& document)
				                     { return AutoWeights(document, i, bones, {}); }, nullptr};
			}
			ImGui::PopID();
		}
		ImGui::EndMenu();
	}
}

void PoseEditor::DrawSidePanel(Scene scene)
{
	if (scene.current == kNone)
	{
		ImGui::TextWrapped("%s", tool_ == BoneTool::kPose
		                             ? "ビューの骨をクリックして選び、R で回します。手や足は、上の IK を "
		                               "入れて G で引っ張れます。"
		                             : "ビューの骨をクリックして選び、G で動かします。E で先に骨を足します。"
		                               "メッシュの形は変わりません。");
		return;
	}
	const Node& node = scene.document.nodes[scene.current];
	ImGui::SeparatorText(node.name.c_str());
	const Pose pose = Shown(scene.document, scene.clip, scene.time);
	Transform shown = typing_.value_or(pose[scene.current]);
	Vec3 degrees = EulerDegrees(shown.rotation);
	const float size = std::max(Length(ComputeBounds(scene.document).size()), 1e-3f);
	bool changed = false;
	bool finished = false;
	const auto row = [&](const char* label, Vec3& value, float step, const char* format)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::SameLine(Unit() * 4.0f);
		ImGui::SetNextItemWidth(-1);
		ImGui::PushID(label);
		const bool now = ImGui::DragFloat3("##value", &value.x, step, 0.0f, 0.0f, format);
		finished = finished || ImGui::IsItemDeactivatedAfterEdit();
		changed = changed || now;
		ImGui::PopID();
		return now;
	};
	row("位置", shown.translation, size * 0.001f, "%.4g");
	if (row("回転", degrees, 0.5f, "%.4g"))
	{
		shown.rotation = FromEulerDegrees(degrees);
	}
	row("大きさ", shown.scale, 0.005f, "%.4g");
	if (changed)
	{
		typing_ = shown;
		if (tool_ == BoneTool::kPose)
		{
			Pose next = pose;
			next[scene.current] = shown;
			HoldPose(scene, std::move(next));
		}
	}
	if (finished && typing_)
	{
		const Transform value = *typing_;
		typing_.reset();
		if (tool_ == BoneTool::kRest)
		{
			edit_ = DocumentEdit{"骨の値を入れる",
			                     [value, target = scene.current](ModelDocument& document)
			                     {
				                     const std::vector<Node> old = document.nodes;
				                     document.nodes[target].translation = value.translation;
				                     document.nodes[target].rotation = value.rotation;
				                     document.nodes[target].scale = value.scale;
				                     RebindSkins(document, old);
				                     return true;
			                     },
			                     nullptr};
		}
		else if (auto_key_)
		{
			Pose next = pose;
			next[scene.current] = value;
			KeyPose(scene, next, {scene.current}, kMoveKeys | kTurnKeys | kScaleKeys, "骨の値を入れる");
		}
	}
	if (!ImGui::IsAnyItemActive())
	{
		typing_.reset();
	}
	if (tool_ == BoneTool::kPose)
	{
		ImGui::Spacing();
		if (ImGui::Button("キーを打つ"))
		{
			KeySelected(scene, kMoveKeys | kTurnKeys | kScaleKeys);
		}
		ImGui::SameLine();
		if (ImGui::Button("初期の姿勢に戻す"))
		{
			ResetSelected(scene);
		}
	}
}

std::string PoseEditor::StatusText() const
{
	if (modal_.active())
	{
		return modal_.Describe() +
		       "    X・Y・Z:軸  数字:値  Ctrl:きりよく  クリック:決める  右クリック:やめる";
	}
	if (tool_ == BoneTool::kRest)
	{
		return "クリック:骨を選ぶ  G:動かす  E:先に足す  X:消す  Tab:終わる";
	}
	return held_ ? "まだキーにしていない姿勢です。I でキーを打ちます (フレームを変えると消えます)"
	             : "クリック:骨を選ぶ  R:回す  G:動かす  I:キーを打つ  Ctrl+C・V:姿勢をコピー  Tab:終わる";
}

}  // namespace dxe
