// シェイプ (モーフ) のつまみと、足す・消す・キーを打つ操作。

#include <algorithm>
#include <cmath>

#include "app.h"
#include "dxe/animation.h"
#include "dxe/keys.h"
#include "dxe/shape_keys.h"
#include "dxe/skeleton.h"
#include "misc/cpp/imgui_stdlib.h"

namespace dxe
{

namespace
{

float Unit() { return ImGui::GetFontSize(); }

bool HasKeyAt(const ShapeTrack& track, float time)
{
	return std::ranges::any_of(track.weight, [time](const Key<float>& key)
	                           { return std::abs(key.time - time) < 1e-3f; });
}

}  // namespace

const ShapeTrack* App::ShapeTrackOf(int mesh, int shape) const
{
	if (clip_ == kNone)
	{
		return nullptr;
	}
	const std::vector<ShapeTrack>& tracks = applied_.clips[clip_].shape_tracks;
	const auto it = std::ranges::find_if(tracks, [=](const ShapeTrack& track)
	                                     { return track.mesh == mesh && track.shape == shape; });
	return it == tracks.end() ? nullptr : &*it;
}

float& App::ManualShapeWeight(int mesh, int shape)
{
	if (shape_weights_.size() <= static_cast<std::size_t>(mesh))
	{
		shape_weights_.resize(mesh + 1);
	}
	std::vector<float>& weights = shape_weights_[mesh];
	if (weights.size() <= static_cast<std::size_t>(shape))
	{
		weights.resize(shape + 1, 0.0f);
	}
	return weights[shape];
}

bool App::HasManualShapeWeights() const
{
	return std::ranges::any_of(shape_weights_, [](const std::vector<float>& weights)
	                           { return std::ranges::any_of(weights, [](float w) { return w != 0.0f; }); });
}

// つまみの値に、クリップの動きを足したもの。
float App::ShownShapeWeight(int mesh, int shape) const
{
	float value = 0.0f;
	if (static_cast<std::size_t>(mesh) < shape_weights_.size() &&
	    static_cast<std::size_t>(shape) < shape_weights_[mesh].size())
	{
		value = shape_weights_[mesh][shape];
	}
	if (const ShapeTrack* track = ShapeTrackOf(mesh, shape))
	{
		value += SampleKeys(track->weight, time_, 0.0f);
	}
	return value;
}

// 画面のモデルに渡す重み。DX ライブラリのシェイプの順。
std::vector<float> App::ShapeWeights() const
{
	std::vector<float> out;
	for (const auto& [mesh, shape] : Mv1ShapeOrder(applied_))
	{
		out.push_back(ShownShapeWeight(mesh, shape));
	}
	return out;
}

void App::KeyShape(int mesh, int shape, float value)
{
	const int clip = clip_;
	const float time = time_;
	const bool made = EditDocument("シェイプのキーを打つ",
	                               [&](ModelDocument& document)
	                               {
		                               const int target =
		                                   clip == kNone ? AddClip(document, "アニメ", 60.0f, 30.0f)
		                                                 : clip;
		                               SetShapeKey(document.clips[target], mesh, shape, time, value);
		                               return true;
	                               });
	if (!made)
	{
		return;
	}
	if (clip == kNone)
	{
		clip_ = static_cast<int>(applied_.clips.size()) - 1;
		time_ = time;
	}
	playing_ = false;
	ManualShapeWeight(mesh, shape) = 0.0f;
}

void App::EditShape(int mesh, int shape)
{
	SelectOnly(applied_.meshes[mesh].node);
	EnterMeshMode(mesh_editor_.active() ? mesh_editor_.tool() : MeshTool::kEdit);
	if (mesh_editor_.active() && mesh_editor_.mesh_index() == mesh)
	{
		mesh_editor_.SetShape(shape);
	}
}

// 「編集」のパネルの、選んだメッシュのシェイプの欄。
void App::DrawShapePanel(int mesh)
{
	// 操作はモデルを作り直すので、描き終わってから 1 つだけする。
	std::function<void()> action;
	const Mesh& shown = applied_.meshes[mesh];
	const auto count = static_cast<int>(shown.shapes.size());
	if (shape_mesh_ != mesh)
	{
		shape_mesh_ = mesh;
		selected_shape_ = kNone;
		shape_name_revision_ = -1;
	}
	selected_shape_ = std::min(selected_shape_, count - 1);

	ImGui::SeparatorText("シェイプ");
	if (count == 0)
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextDisabled("シェイプはまだありません。足して形を直すと、表情などの動き (モーフ) になります");
		ImGui::PopTextWrapPos();
	}
	else if (ImGui::BeginTable("##shapes", 3, ImGuiTableFlags_RowBg))
	{
		ImGui::TableSetupColumn("名前", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("重み", ImGuiTableColumnFlags_WidthFixed, Unit() * 7.0f);
		ImGui::TableSetupColumn("キー", ImGuiTableColumnFlags_WidthFixed, Unit() * 1.6f);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		if (ImGui::Selectable("基本の形", selected_shape_ == kNone))
		{
			selected_shape_ = kNone;
		}
		for (int s = 0; s < count; ++s)
		{
			ImGui::PushID(s);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			if (ImGui::Selectable(shown.shapes[s].name.c_str(), selected_shape_ == s))
			{
				selected_shape_ = s;
			}
			ImGui::TableNextColumn();
			const bool animated = ShapeTrackOf(mesh, s) != nullptr;
			const float before = ShownShapeWeight(mesh, s);
			float value = before;
			ImGui::SetNextItemWidth(-1);
			if (ImGui::SliderFloat("##weight", &value, 0.0f, 1.0f, "%.2f"))
			{
				ManualShapeWeight(mesh, s) += value - before;
				playing_ = false;
			}
			if (ImGui::IsItemActivated())
			{
				selected_shape_ = s;
			}
			// 動きの付いたシェイプは、動かした値を今のフレームのキーにする。
			if (ImGui::IsItemDeactivatedAfterEdit() && animated)
			{
				action = [this, mesh, s, value] { KeyShape(mesh, s, value); };
			}
			ImGui::SetItemTooltip(animated ? "動きの付いたシェイプは、動かすと今のフレームにキーが入ります"
			                               : "見るための重み。保存はされません。◆ でキーにします");
			ImGui::TableNextColumn();
			const ShapeTrack* track = ShapeTrackOf(mesh, s);
			const bool keyed = track != nullptr && HasKeyAt(*track, time_);
			ImGui::PushStyleColor(ImGuiCol_Text, keyed ? ImVec4(0.98f, 0.75f, 0.35f, 1.0f)
			                                           : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			if (ImGui::SmallButton("◆"))
			{
				action = [this, mesh, s, value] { KeyShape(mesh, s, value); };
			}
			ImGui::PopStyleColor();
			ImGui::SetItemTooltip(clip_ == kNone ? "キーを打つ (アニメのクリップを作ります)"
			                                     : "今のフレームにキーを打つ");
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	const int selected = selected_shape_;
	if (ImGui::Button("足す"))
	{
		action = [this, mesh]
		{
			int made = kNone;
			EditDocument("シェイプを足す", [&](ModelDocument& document)
			             { return (made = AddShape(document.meshes[mesh], "シェイプ")) != kNone; });
			selected_shape_ = made;
		};
	}
	ImGui::SetItemTooltip("動きの無いシェイプを足す。「このシェイプの形を直す」で動きを付けます");
	ImGui::SameLine();
	ImGui::BeginDisabled(count == 0);
	if (ImGui::Button("今の見た目から"))
	{
		std::vector<float> weights;
		for (int s = 0; s < count; ++s)
		{
			weights.push_back(ShownShapeWeight(mesh, s));
		}
		action = [this, mesh, weights]
		{
			int made = kNone;
			EditDocument("今の見た目からシェイプを作る",
			             [&](ModelDocument& document)
			             {
				             made = AddShapeFromMix(document.meshes[mesh], "まぜた形", weights);
				             return true;
			             });
			selected_shape_ = made;
		};
	}
	ImGui::SetItemTooltip("つまみで混ぜた今の形を、1 つのシェイプにする");
	ImGui::EndDisabled();

	ImGui::BeginDisabled(selected == kNone);
	if (ImGui::Button("左右逆を作る"))
	{
		const std::string name = shown.shapes[selected].name;
		const std::string mirrored = MirroredName(name);
		action = [this, mesh, selected, name = mirrored != name ? mirrored : name + "_左右逆"]
		{
			int made = kNone;
			EditDocument("左右逆のシェイプを作る",
			             [&](ModelDocument& document)
			             {
				             made = AddMirroredShape(document.meshes[mesh], selected, name);
				             return true;
			             });
			selected_shape_ = made;
		};
	}
	ImGui::SetItemTooltip("X の + と − を入れかえたシェイプを足す (左目を閉じる → 右目を閉じる)");
	ImGui::SameLine();
	if (ImGui::Button("消す"))
	{
		action = [this, mesh, selected, count]
		{
			if (!EditDocument("シェイプを消す", [&](ModelDocument& document)
			                  {
				                  DeleteShape(document, mesh, selected);
				                  return true;
			                  }))
			{
				return;
			}
			if (static_cast<std::size_t>(mesh) < shape_weights_.size() &&
			    static_cast<std::size_t>(selected) < shape_weights_[mesh].size())
			{
				shape_weights_[mesh].erase(shape_weights_[mesh].begin() + selected);
			}
			selected_shape_ = std::min(selected, count - 2);
		};
	}
	for (const int step : {-1, 1})
	{
		const int to = selected + step;
		ImGui::SameLine();
		ImGui::BeginDisabled(to < 0 || to >= count);
		if (ImGui::Button(step < 0 ? "↑" : "↓"))
		{
			action = [this, mesh, selected, to]
			{
				if (!EditDocument("シェイプの順を変える", [&](ModelDocument& document)
				                  { return MoveShape(document, mesh, selected, to); }))
				{
					return;
				}
				std::swap(ManualShapeWeight(mesh, selected), ManualShapeWeight(mesh, to));
				selected_shape_ = to;
			};
		}
		ImGui::SetItemTooltip(step < 0 ? "上へ" : "下へ");
		ImGui::EndDisabled();
	}

	if (selected != kNone)
	{
		if (shape_name_revision_ != session_.revision() || shape_name_for_ != selected)
		{
			shape_name_ = shown.shapes[selected].name;
			shape_name_revision_ = session_.revision();
			shape_name_for_ = selected;
		}
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("名前");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-1);
		ImGui::InputText("##shape_name", &shape_name_);
		if (ImGui::IsItemDeactivatedAfterEdit() && !shape_name_.empty() &&
		    shape_name_ != shown.shapes[selected].name)
		{
			action = [this, mesh, selected, name = shape_name_]
			{
				EditDocument("シェイプの名前を変える",
				             [&](ModelDocument& document)
				             {
					             Mesh& target = document.meshes[mesh];
					             target.shapes[selected].name.clear();
					             target.shapes[selected].name = UniqueShapeName(target, name);
					             return true;
				             });
			};
		}
	}
	ImGui::EndDisabled();

	if (ImGui::Button(selected == kNone ? "基本の形を直す" : "このシェイプの形を直す"))
	{
		action = [this, mesh, selected] { EditShape(mesh, selected); };
	}
	ImGui::SetItemTooltip("形の編集に入る。シェイプを直している間は、基本の形は変わりません");
	if (HasManualShapeWeights())
	{
		ImGui::SameLine();
		if (ImGui::Button("つまみを 0 に"))
		{
			shape_weights_.clear();
		}
	}
	if (action)
	{
		action();
	}
}

}  // namespace dxe
