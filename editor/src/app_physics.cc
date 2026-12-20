// 物理 (剛体とジョイント) のパネルと、ビューに重ねる線。

#include <algorithm>
#include <format>
#include <limits>
#include <numbers>

#include "app.h"
#include "dxe/animation.h"
#include "dxe/physics.h"
#include "dxe/skeleton.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "physics_view.h"

namespace dxe
{

namespace
{

float Unit() { return ImGui::GetFontSize(); }

constexpr float kDegrees = 180.0f / std::numbers::pi_v<float>;
const char* const kShapeNames[] = {"球", "箱", "カプセル"};
const char* const kMotionNames[] = {"骨に付いて動く", "物理で動く", "物理で動く (骨の位置に合わせる)"};

// 左にラベルを置いて、次の部品を右の端まで広げる。
void Label(const char* text)
{
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(text);
	ImGui::SameLine(Unit() * 6.5f);
	ImGui::SetNextItemWidth(-1);
}

// 度で見せて、ラジアンで持つ。
bool DragDegrees(const char* id, Vec3& radians)
{
	Vec3 degrees = radians * kDegrees;
	if (!ImGui::DragFloat3(id, &degrees.x, 0.5f, -360.0f, 360.0f, "%.4g°"))
	{
		return false;
	}
	radians = degrees * (1.0f / kDegrees);
	return true;
}

std::string BodyName(const ModelDocument& document, int body)
{
	return body >= 0 && body < static_cast<int>(document.rigid_bodies.size())
	           ? document.rigid_bodies[body].name
	           : std::string("(無し)");
}

}  // namespace

void App::DrawPhysicsPanel()
{
	// 前の版の並べ方を覚えている人にも、初めはアニメの隣に出す。
	const ImGuiWindow* clips = ImGui::FindWindowByName(kClipWindow);
	if (ImGui::FindWindowSettingsByID(ImHashStr(kPhysicsWindow)) == nullptr && clips != nullptr &&
	    clips->DockId != 0)
	{
		ImGui::SetNextWindowDockID(clips->DockId, ImGuiCond_FirstUseEver);
	}
	physics_shown_ = ImGui::Begin(kPhysicsWindow);
	if (!physics_shown_ || !session_.is_open())
	{
		ImGui::End();
		return;
	}
	// 操作はモデルを作り直すので、描き終わってから 1 つだけする。
	std::function<void()> action;
	const auto body_count = static_cast<int>(applied_.rigid_bodies.size());
	const auto joint_count = static_cast<int>(applied_.joints.size());
	selected_body_ = selected_body_ < body_count ? selected_body_ : kNone;
	selected_joint_ = selected_joint_ < joint_count ? selected_joint_ : kNone;
	// 一覧で選びなおしたら、そのフレームのうちに打つ値も入れかえる。
	const auto sync = [this]
	{
		if (physics_revision_ != session_.revision() || body_edit_for_ != selected_body_ ||
		    joint_edit_for_ != selected_joint_)
		{
			physics_revision_ = session_.revision();
			body_edit_for_ = selected_body_;
			joint_edit_for_ = selected_joint_;
			body_edit_ = selected_body_ == kNone ? RigidBody{} : applied_.rigid_bodies[selected_body_];
			joint_edit_ = selected_joint_ == kNone ? Joint{} : applied_.joints[selected_joint_];
		}
	};
	sync();

	const std::vector<Vec3> scales = WorldScales(applied_);
	if (std::ranges::any_of(scales, [](const Vec3& s)
	                        { return std::abs(s.x - 1.0f) > 1e-3f || std::abs(s.y - 1.0f) > 1e-3f ||
	                                 std::abs(s.z - 1.0f) > 1e-3f; }))
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored({0.98f, 0.75f, 0.35f, 1.0f},
		                   "骨に拡大が付いています。DX ライブラリの物理は拡大の付いた骨を扱えず、剛体が飛んでいきます");
		ImGui::PopTextWrapPos();
		if (ImGui::Button("骨の拡大を焼き込む"))
		{
			action = [this] { EditDocument("骨の拡大を焼き込む", BakeNodeScale); };
		}
		ImGui::SetItemTooltip("見た目と動きは変えずに、拡大を子の位置とメッシュの形に移して、どの骨も拡大 1 にします");
	}

	ImGui::Checkbox("ビューに出す", &show_physics_);
	ImGui::SameLine();
	ImGui::TextColored(ImColor(BodyColor(BodyMotion::kFollowBone)), "骨に付く");
	ImGui::SameLine();
	ImGui::TextColored(ImColor(BodyColor(BodyMotion::kPhysics)), "物理");
	ImGui::SameLine();
	ImGui::TextColored(ImColor(BodyColor(BodyMotion::kPhysicsAligned)), "物理 (骨の位置)");
	bool running = preview_.physics();
	ImGui::BeginDisabled(body_count == 0 && !running);
	if (ImGui::Checkbox("動かして見る", &running))
	{
		SetPhysicsRunning(running);
	}
	ImGui::SetItemTooltip("DX ライブラリの物理で、その場で揺らします。アニメを再生すると、動きに合わせて揺れます");
	ImGui::SameLine();
	ImGui::BeginDisabled(!running);
	if (ImGui::Button("揺れを止める"))
	{
		preview_.ResetPhysics();
	}
	ImGui::EndDisabled();
	ImGui::EndDisabled();

	// ---- 剛体 ----
	ImGui::SeparatorText(std::format("剛体 {}", body_count).c_str());
	if (ImGui::BeginListBox("##bodies", {-1, Unit() * 6.5f}))
	{
		for (int i = 0; i < body_count; ++i)
		{
			const RigidBody& body = applied_.rigid_bodies[i];
			ImGui::PushID(i);
			ImGui::TextColored(ImColor(BodyColor(body.motion)), "●");
			ImGui::SameLine();
			const std::string bone =
			    body.node >= 0 && body.node < static_cast<int>(applied_.nodes.size())
			        ? applied_.nodes[body.node].name
			        : std::string("?");
			if (ImGui::Selectable(std::format("{}  ({})", body.name, bone).c_str(),
			                      selected_body_ == i))
			{
				selected_body_ = i;
			}
			ImGui::PopID();
		}
		ImGui::EndListBox();
	}
	std::vector<int> bones;
	for (const int node : selected_nodes_)
	{
		if (MeshOfNode(node) == kNone)
		{
			bones.push_back(node);
		}
	}
	ImGui::BeginDisabled(bones.empty());
	if (ImGui::Button("選んだ骨に足す"))
	{
		action = [this, bones]
		{
			EditDocument("剛体を足す",
			             [&](ModelDocument& document)
			             {
				             for (const int node : bones)
				             {
					             AddBodyToBone(document, node, BodyMotion::kFollowBone, 0.0f);
				             }
				             return true;
			             });
			selected_body_ = static_cast<int>(applied_.rigid_bodies.size()) - 1;
		};
	}
	ImGui::SetItemTooltip("骨に付いて動く剛体を、骨に沿って足す (体の当たり判定など)。\n骨は左の一覧か、ポーズのモードで選びます");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(selected_body_ == kNone);
	if (ImGui::Button("消す##body"))
	{
		action = [this, body = selected_body_]
		{
			EditDocument("剛体を消す",
			             [&](ModelDocument& document)
			             {
				             DeleteRigidBody(document, body);
				             return true;
			             });
			selected_body_ = kNone;
		};
	}
	ImGui::EndDisabled();

	if (ImGui::CollapsingHeader("骨の連なりにまとめて付ける"))
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextDisabled("髪やスカートの、揺らしたい骨の連なりの最初の骨を選んでから押します (Shift+クリックで、いくつも選べます)。選んだ骨の親は、骨に付いて動く根元になります");
		ImGui::PopTextWrapPos();
		ChainPhysicsOptions& options = chain_options_;
		Label("太さ");
		ImGui::DragFloat("##radius", &options.radius, 0.05f, 0.0f, 1e5f,
		                 options.radius > 0.0f ? "%.3g" : "骨の長さから決める");
		Label("曲がる角度");
		ImGui::DragFloat("##limit", &options.turn_limit, 0.5f, 0.0f, 180.0f, "%.1f°");
		Label("重さ");
		ImGui::DragFloat("##mass", &options.mass, 0.01f, 0.001f, 1e5f, "%.3g");
		Label("移動の減衰");
		ImGui::SliderFloat("##linear", &options.linear_damping, 0.0f, 1.0f, "%.2f");
		Label("回転の減衰");
		ImGui::SliderFloat("##angular", &options.angular_damping, 0.0f, 1.0f, "%.2f");
		Label("グループ");
		ImGui::SliderInt("##group", &options.group, 0, 15);
		Label("横のつなぎ");
		const char* const sides[] = {"つながない", "隣どうしをつなぐ (前髪など)",
		                             "輪にしてつなぐ (スカートなど)"};
		ImGui::Combo("##sides", &chain_sides_, sides, IM_ARRAYSIZE(sides));
		ImGui::SetItemTooltip("いくつも選んだ連なりを、同じ深さの剛体どうしで横にもつなぎます。\n並びは、根元のまわりの角度で決めます。\n隣どうしでは、いちばん間の空いたところはつなぎません");
		ImGui::BeginDisabled(bones.empty());
		if (ImGui::Button("選んだ骨から先に付ける"))
		{
			action = [this, bones, options, sides = chain_sides_]
			{
				int added = 0;
				int joined = 0;
				EditDocument("骨の連なりに物理を付ける",
				             [&](ModelDocument& document)
				             {
					             added = AddChainPhysics(document, bones, options);
					             if (sides != 0)
					             {
						             joined = ConnectChainSides(document, bones, sides == 2,
						                                        options.turn_limit);
					             }
					             return added + joined > 0;
				             });
				std::string message =
				    added > 0 ? std::format("剛体を {} 個足しました", added)
				              : std::string("選んだ骨には、もう剛体が付いています");
				if (joined > 0)
				{
					message += std::format("。横のジョイントを {} 個足しました", joined);
				}
				else if (sides != 0 && bones.size() < 2)
				{
					message += "。横につなぐには、連なりの最初の骨を 2 つ以上選びます";
				}
				Notify(MessageKind::kInfo, message);
			};
		}
		ImGui::EndDisabled();
	}

	sync();
	if (selected_body_ != kNone)
	{
		ImGui::SeparatorText("選んだ剛体");
		RigidBody& body = body_edit_;
		bool commit = false;
		const auto done = [&commit] { commit = ImGui::IsItemDeactivatedAfterEdit() || commit; };
		ImGui::PushID("body");
		Label("名前");
		ImGui::InputText("##name", &body.name);
		done();
		Label("骨");
		if (ImGui::BeginCombo("##node", applied_.nodes[body.node].name.c_str()))
		{
			for (int i = 0; i < static_cast<int>(applied_.nodes.size()); ++i)
			{
				ImGui::PushID(i);
				if (ImGui::Selectable(applied_.nodes[i].name.c_str(), body.node == i))
				{
					body.node = i;
					commit = true;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		Label("形");
		int shape = static_cast<int>(body.shape);
		if (ImGui::Combo("##shape", &shape, kShapeNames, 3))
		{
			body.shape = static_cast<BodyShape>(shape);
			commit = true;
		}
		Label("動き方");
		int motion = static_cast<int>(body.motion);
		if (ImGui::Combo("##motion", &motion, kMotionNames, 3))
		{
			body.motion = static_cast<BodyMotion>(motion);
			commit = true;
		}
		const float step = std::max(Length(bounds_.size()) * 0.001f, 1e-4f);
		switch (body.shape)
		{
			case BodyShape::kSphere:
				Label("半径");
				ImGui::DragFloat("##r", &body.size.x, step, 1e-4f, 1e6f, "%.4g");
				done();
				break;
			case BodyShape::kCapsule:
				Label("半径");
				ImGui::DragFloat("##r", &body.size.x, step, 1e-4f, 1e6f, "%.4g");
				done();
				Label("長さ");
				ImGui::DragFloat("##h", &body.size.y, step, 0.0f, 1e6f, "%.4g");
				done();
				ImGui::SetItemTooltip("丸い端を除いた長さ");
				break;
			case BodyShape::kBox:
				Label("半分の大きさ");
				ImGui::DragFloat3("##half", &body.size.x, step, 1e-4f, 1e6f, "%.4g");
				done();
				break;
		}
		Label("位置");
		ImGui::DragFloat3("##position", &body.position.x, step, 0.0f, 0.0f, "%.4g");
		done();
		ImGui::SetItemTooltip("骨から見た位置");
		Label("回転");
		DragDegrees("##rotation", body.rotation);
		done();
		Label("重さ");
		ImGui::DragFloat("##mass", &body.mass, 0.01f, 0.0f, 1e5f, "%.3g");
		done();
		Label("移動の減衰");
		ImGui::SliderFloat("##linear", &body.linear_damping, 0.0f, 1.0f, "%.2f");
		done();
		Label("回転の減衰");
		ImGui::SliderFloat("##angular", &body.angular_damping, 0.0f, 1.0f, "%.2f");
		done();
		Label("反発");
		ImGui::SliderFloat("##restitution", &body.restitution, 0.0f, 1.0f, "%.2f");
		done();
		Label("摩擦");
		ImGui::SliderFloat("##friction", &body.friction, 0.0f, 1.0f, "%.2f");
		done();
		Label("グループ");
		ImGui::SliderInt("##group", &body.group, 0, 15);
		done();
		ImGui::TextUnformatted("ぶつかるグループ");
		for (int group = 0; group < 16; ++group)
		{
			ImGui::PushID(group);
			bool on = (body.collides_with & (1u << group)) != 0;
			if (ImGui::Checkbox(std::format("{:>2}", group).c_str(), &on))
			{
				body.collides_with = static_cast<std::uint16_t>(on ? body.collides_with | (1u << group)
				                                                   : body.collides_with & ~(1u << group));
				commit = true;
			}
			if (group % 8 != 7)
			{
				ImGui::SameLine();
			}
			ImGui::PopID();
		}
		ImGui::PopID();
		if (commit)
		{
			action = [this, index = selected_body_, edited = body]
			{
				EditDocument("剛体の値を変える",
				             [&](ModelDocument& document)
				             {
					             RigidBody& target = document.rigid_bodies[index];
					             const bool changed = !(target == edited);
					             target = edited;
					             return changed;
				             });
			};
		}
	}

	// ---- ジョイント ----
	ImGui::SeparatorText(std::format("ジョイント {}", joint_count).c_str());
	if (ImGui::BeginListBox("##joints", {-1, Unit() * 5.0f}))
	{
		for (int i = 0; i < joint_count; ++i)
		{
			const Joint& joint = applied_.joints[i];
			ImGui::PushID(i);
			if (ImGui::Selectable(std::format("{}  ({} → {})", joint.name,
			                                  BodyName(applied_, joint.body_a),
			                                  BodyName(applied_, joint.body_b))
			                          .c_str(),
			                      selected_joint_ == i))
			{
				selected_joint_ = i;
			}
			ImGui::PopID();
		}
		ImGui::EndListBox();
	}
	ImGui::BeginDisabled(selected_body_ == kNone);
	if (ImGui::Button("選んだ剛体を親の剛体とつなぐ"))
	{
		// 骨の親をたどって、最初に剛体の付いた骨を探す。
		int parent_body = kNone;
		for (int node = applied_.nodes[applied_.rigid_bodies[selected_body_].node].parent;
		     node != kNone && parent_body == kNone; node = applied_.nodes[node].parent)
		{
			parent_body = FindBodyOfNode(applied_, node);
		}
		if (parent_body == kNone)
		{
			Notify(MessageKind::kWarning, "親の骨に剛体がありません。先に親の骨に剛体を足してください");
		}
		else
		{
			action = [this, parent_body, body = selected_body_]
			{
				int made = kNone;
				EditDocument("ジョイントを足す", [&](ModelDocument& document)
				             { return (made = AddJoint(document, parent_body, body)) != kNone; });
				selected_joint_ = made;
			};
		}
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(selected_joint_ == kNone);
	if (ImGui::Button("消す##joint"))
	{
		action = [this, joint = selected_joint_]
		{
			EditDocument("ジョイントを消す",
			             [&](ModelDocument& document)
			             {
				             DeleteJoint(document, joint);
				             return true;
			             });
			selected_joint_ = kNone;
		};
	}
	ImGui::EndDisabled();

	sync();
	if (selected_joint_ != kNone)
	{
		ImGui::SeparatorText("選んだジョイント");
		Joint& joint = joint_edit_;
		bool commit = false;
		const auto done = [&commit] { commit = ImGui::IsItemDeactivatedAfterEdit() || commit; };
		ImGui::PushID("joint");
		Label("名前");
		ImGui::InputText("##name", &joint.name);
		done();
		for (int* end : {&joint.body_a, &joint.body_b})
		{
			ImGui::PushID(end);
			Label(end == &joint.body_a ? "剛体 A" : "剛体 B");
			if (ImGui::BeginCombo("##body", BodyName(applied_, *end).c_str()))
			{
				for (int i = 0; i < body_count; ++i)
				{
					ImGui::PushID(i);
					if (ImGui::Selectable(applied_.rigid_bodies[i].name.c_str(), *end == i))
					{
						*end = i;
						commit = true;
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			ImGui::PopID();
		}
		const float step = std::max(Length(bounds_.size()) * 0.001f, 1e-4f);
		Label("位置");
		ImGui::DragFloat3("##position", &joint.position.x, step, 0.0f, 0.0f, "%.4g");
		done();
		ImGui::SetItemTooltip("初期の姿勢での、モデル全体の座標");
		Label("回転");
		DragDegrees("##rotation", joint.rotation);
		done();
		Label("動ける (最小)");
		ImGui::DragFloat3("##move_min", &joint.move_min.x, step, 0.0f, 0.0f, "%.4g");
		done();
		Label("動ける (最大)");
		ImGui::DragFloat3("##move_max", &joint.move_max.x, step, 0.0f, 0.0f, "%.4g");
		done();
		Label("曲がる (最小)");
		DragDegrees("##turn_min", joint.turn_min);
		done();
		Label("曲がる (最大)");
		DragDegrees("##turn_max", joint.turn_max);
		done();
		Label("ばね (移動)");
		ImGui::DragFloat3("##move_spring", &joint.move_spring.x, 0.1f, 0.0f, 1e5f, "%.4g");
		done();
		Label("ばね (回転)");
		ImGui::DragFloat3("##turn_spring", &joint.turn_spring.x, 0.1f, 0.0f, 1e5f, "%.4g");
		done();
		ImGui::PopID();
		if (commit)
		{
			action = [this, index = selected_joint_, edited = joint]
			{
				EditDocument("ジョイントの値を変える",
				             [&](ModelDocument& document)
				             {
					             Joint& target = document.joints[index];
					             const bool changed = !(target == edited);
					             target = edited;
					             return changed;
				             });
			};
		}
	}
	ImGui::End();
	if (action)
	{
		action();
	}
}

// 剛体とジョイントを、今の姿勢で線にして重ねる。ジョイントは剛体 B について動く。
void App::SetPhysicsRunning(bool on)
{
	preview_.SetPhysics(on);
	physics_clip_ = clip_;
	physics_time_ = time_;
	if (session_.is_open())
	{
		RefreshPreview();
	}
}

std::vector<Mat4> App::PhysicsWorld()
{
	std::vector<Mat4> world;
	if (preview_.physics())
	{
		// 揺れている骨は、DX ライブラリの結果を使う。
		world = preview_.WorldMatrices();
	}
	if (world.size() != applied_.nodes.size())
	{
		const Pose pose = pose_editor_.active() ? pose_editor_.Displayed(BoneScene())
		                                        : SamplePose(applied_, clip_, time_);
		world = WorldMatrices(applied_, pose);
	}
	return world;
}

int App::PickRigidBody(float x, float y)
{
	if (!physics_shown_ || !show_physics_ || applied_.rigid_bodies.empty())
	{
		return kNone;
	}
	const std::vector<Mat4> world = PhysicsWorld();
	const Ray ray = projection_.RayAt(x, y);
	int best = kNone;
	float nearest = std::numeric_limits<float>::max();
	for (int i = 0; i < static_cast<int>(applied_.rigid_bodies.size()); ++i)
	{
		const RigidBody& body = applied_.rigid_bodies[i];
		if (body.node < 0 || body.node >= static_cast<int>(world.size()))
		{
			continue;
		}
		const auto hit =
		    IntersectRigidBody(body, BodyMatrix(body, world[body.node]), ray.origin, ray.direction);
		if (hit && *hit < nearest)
		{
			nearest = *hit;
			best = i;
		}
	}
	return best;
}

void App::DrawPhysicsOverlay()
{
	if (!physics_shown_ || !show_physics_ || mesh_editor_.active() ||
	    (applied_.rigid_bodies.empty() && applied_.joints.empty()))
	{
		return;
	}
	const auto node_count = static_cast<int>(applied_.nodes.size());
	const std::vector<Mat4> world = PhysicsWorld();
	const std::vector<Mat4> rest = ComputeWorldMatrices(applied_);
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const auto shown_body = [this](int i) -> const RigidBody&
	{ return i == selected_body_ && body_edit_for_ == i ? body_edit_ : applied_.rigid_bodies[i]; };
	for (int i = 0; i < static_cast<int>(applied_.rigid_bodies.size()); ++i)
	{
		const RigidBody& body = shown_body(i);
		if (body.node < 0 || body.node >= node_count || i == selected_body_)
		{
			continue;
		}
		DrawRigidBody(draw, view_area_.origin, projection_, body, BodyMatrix(body, world[body.node]),
		              BodyColor(body.motion), 1.2f);
	}
	for (int i = 0; i < static_cast<int>(applied_.joints.size()); ++i)
	{
		const Joint& joint = i == selected_joint_ && joint_edit_for_ == i ? joint_edit_ : applied_.joints[i];
		Mat4 placed = JointMatrix(joint);
		if (joint.body_b >= 0 && joint.body_b < static_cast<int>(applied_.rigid_bodies.size()))
		{
			const RigidBody& b = shown_body(joint.body_b);
			if (b.node >= 0 && b.node < node_count)
			{
				placed = placed * InverseAffine(BodyMatrix(b, rest[b.node])) *
				         BodyMatrix(b, world[b.node]);
			}
		}
		const bool selected = i == selected_joint_;
		DrawJointMark(draw, view_area_.origin, projection_, placed,
		              selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(120, 220, 120, 230),
		              selected ? 2.5f : 1.5f);
	}
	// 選んだものは、ほかの線に隠れないように最後に描く。
	if (selected_body_ != kNone)
	{
		const RigidBody& body = shown_body(selected_body_);
		if (body.node >= 0 && body.node < node_count)
		{
			DrawRigidBody(draw, view_area_.origin, projection_, body,
			              BodyMatrix(body, world[body.node]), IM_COL32(255, 255, 255, 255), 2.5f);
		}
	}
}

}  // namespace dxe
