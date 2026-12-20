#include "timeline.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>

#include "dxe/keys.h"
#include "misc/cpp/imgui_stdlib.h"

namespace dxe
{

namespace
{

constexpr float kPickRadius = 7.0f;
constexpr float kDegrees = 180.0f / std::numbers::pi_v<float>;
constexpr ImU32 kSelectedColor = IM_COL32(255, 165, 60, 255);
constexpr ImU32 kKeyColor = IM_COL32(205, 210, 220, 255);
constexpr ImU32 kAxisColors[] = {IM_COL32(235, 90, 85, 255), IM_COL32(120, 205, 90, 255),
                                 IM_COL32(90, 150, 240, 255)};

float Unit() { return ImGui::GetFontSize(); }
bool Pressed(ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); }

const char* ChannelName(Channel channel)
{
	constexpr const char* kNames[] = {"位置", "回転", "大きさ", "シェイプ"};
	return kNames[static_cast<int>(channel)];
}

void DrawDiamond(ImDrawList* draw, const ImVec2& p, float r, ImU32 color)
{
	draw->AddQuadFilled({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y}, color);
	draw->AddQuad({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y},
	              IM_COL32(20, 20, 24, 255));
}

// 次の部品を右に並べる。入りきらなければ、下の行に送る。
void NextItem(float width)
{
	ImGui::SameLine();
	if (ImGui::GetContentRegionAvail().x < width)
	{
		ImGui::NewLine();
	}
}

// 目盛りの間隔。だいたい wanted ピクセルごとになる、きりのよい数。
float TickStep(float zoom, float wanted)
{
	for (const float step : {1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f})
	{
		if (step * zoom >= wanted)
		{
			return step;
		}
	}
	return 1000.0f;
}

float Component(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

// カーブに出す値。回転は角度 (度)。
Vec3 ValueAt(const ModelDocument& document, const Clip& clip, Channel channel, int target, float time)
{
	if (channel == Channel::kShape)
	{
		const float value = SampleKeys(clip.shape_tracks[target].weight, time, 0.0f);
		return {value, value, value};
	}
	const auto it = std::ranges::find(clip.tracks, target, &NodeTrack::node);
	const Node& node = document.nodes[target];
	static const NodeTrack kEmpty;
	const NodeTrack& track = it == clip.tracks.end() ? kEmpty : *it;
	switch (channel)
	{
		case Channel::kTranslation:
			return SampleKeys(track.translation, time, node.translation);
		case Channel::kRotation:
			return ToEulerXyz(SampleKeys(track.rotation, time, node.rotation)) * kDegrees;
		default:
			return SampleKeys(track.scale, time, node.scale);
	}
}

}  // namespace

void Timeline::CheckSelection(const ModelDocument& document, int clip)
{
	if (clip == kNone)
	{
		selected_.clear();
		return;
	}
	const std::vector<KeyId> all = AllKeys(document.clips[clip]);
	const std::set<KeyId> known(all.begin(), all.end());
	std::erase_if(selected_, [&known](const KeyId& key) { return !known.contains(key); });
}

void Timeline::Commit(Scene& scene, std::string name)
{
	edit_ = DocumentEdit{std::move(name),
	                     [clip = scene.document.clips[scene.clip], index = scene.clip](
	                         ModelDocument& document)
	                     {
		                     if (document.clips[index] == clip)
		                     {
			                     return false;
		                     }
		                     document.clips[index] = clip;
		                     return true;
	                     },
	                     nullptr};
}

void Timeline::EditClip(Scene& scene,
                        std::string name,
                        std::function<bool(const ModelDocument&, Clip&)> change)
{
	edit_ = DocumentEdit{std::move(name),
	                     [change = std::move(change), index = scene.clip](ModelDocument& document)
	                     {
		                     Clip clip = document.clips[index];
		                     if (!change(document, clip))
		                     {
			                     return false;
		                     }
		                     document.clips[index] = std::move(clip);
		                     return true;
	                     },
	                     nullptr};
}

// ---- 道具の並び ----

void Timeline::DrawClipMenu(Scene& scene)
{
	const bool has = scene.clip != kNone;
	if (ImGui::MenuItem("新しいクリップ"))
	{
		edit_ = DocumentEdit{"クリップを作る",
		                     [](ModelDocument& document)
		                     {
			                     AddClip(document, "アニメ", 60.0f, 30.0f);
			                     return true;
		                     },
		                     nullptr};
	}
	if (ImGui::MenuItem("別のモデルから動きを移す…"))
	{
		import_requested_ = true;
	}
	if (ImGui::MenuItem("複製", nullptr, false, has))
	{
		edit_ = DocumentEdit{"クリップを複製",
		                     [index = scene.clip](ModelDocument& document)
		                     {
			                     DuplicateClip(document, index);
			                     return true;
		                     },
		                     nullptr};
	}
	if (ImGui::MenuItem("消す", nullptr, false, has))
	{
		edit_ = DocumentEdit{"クリップを消す",
		                     [index = scene.clip](ModelDocument& document)
		                     {
			                     DeleteClip(document, index);
			                     return true;
		                     },
		                     nullptr};
	}
	if (!has)
	{
		return;
	}
	const Clip& clip = scene.document.clips[scene.clip];
	ImGui::Separator();
	ImGui::SetNextItemWidth(Unit() * 12.0f);
	if (ImGui::IsWindowAppearing())
	{
		rename_ = clip.name;
	}
	ImGui::InputText("名前", &rename_);
	if (ImGui::IsItemDeactivatedAfterEdit() && !rename_.empty())
	{
		EditClip(scene, "クリップの名前", [name = rename_](const ModelDocument&, Clip& target)
		         { target.name = name; return true; });
	}
	ImGui::Separator();
	if (ImGui::MenuItem("左右を逆にする"))
	{
		EditClip(scene, "左右を逆にする", [](const ModelDocument& document, Clip& target)
		         { target = MirrorClip(document, target); return true; });
	}
	if (ImGui::MenuItem("逆向きに再生する動きにする"))
	{
		EditClip(scene, "逆再生にする", [](const ModelDocument&, Clip& target)
		         { ReverseClip(target); return true; });
	}
	if (ImGui::MenuItem("ほとんど変わらないキーを除く"))
	{
		EditClip(scene, "キーを減らす", [](const ModelDocument& document, Clip& target)
		         { SimplifyClip(document, target, 2e-3f); return true; });
	}
	if (ImGui::MenuItem("選んだ骨の横の移動を消す (その場で動く)", nullptr, false,
	                    !scene.selected_nodes.empty()))
	{
		EditClip(scene, "その場で動くようにする",
		         [node = scene.selected_nodes.back()](const ModelDocument& document, Clip& target)
		         { return MakeInPlace(document, target, node, true); });
	}
	ImGui::Separator();
	ImGui::SetNextItemWidth(Unit() * 6.0f);
	ImGui::DragFloat("つなぐ長さ", &blend_, 0.2f, 0.0f, 120.0f, "%.0f フレーム");
	if (ImGui::MenuItem("終わりを始めになめらかにつなぐ"))
	{
		EditClip(scene, "終わりを始めにつなぐ",
		         [blend = blend_](const ModelDocument& document, Clip& target)
		         { MakeSeamless(document, target, blend); return true; });
	}
	if (ImGui::BeginMenu("うしろに別のクリップをつなぐ"))
	{
		for (int i = 0; i < static_cast<int>(scene.document.clips.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::MenuItem(scene.document.clips[i].name.c_str()))
			{
				EditClip(scene, "クリップをつなぐ",
				         [i, blend = blend_](const ModelDocument& document, Clip& target)
				         {
					         target = JoinClips(document, target, document.clips[i], blend);
					         return true;
				         });
			}
			ImGui::PopID();
		}
		ImGui::EndMenu();
	}
}

void Timeline::DrawToolbar(Scene& scene)
{
	const float unit = Unit();
	ImGui::SetNextItemWidth(unit * 10.0f);
	const bool has = scene.clip != kNone;
	if (ImGui::BeginCombo("##clip", has ? scene.document.clips[scene.clip].name.c_str()
	                                    : "(初期の姿勢)"))
	{
		for (int i = kNone; i < static_cast<int>(scene.document.clips.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(i == kNone ? "(初期の姿勢)" : scene.document.clips[i].name.c_str(),
			                      scene.clip == i))
			{
				scene.clip = i;
				scene.time = 0.0f;
				selected_.clear();
				fit_ = true;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	if (ImGui::Button("クリップ…"))
	{
		ImGui::OpenPopup("##clip_menu");
	}
	if (ImGui::BeginPopup("##clip_menu"))
	{
		DrawClipMenu(scene);
		ImGui::EndPopup();
	}
	if (!has)
	{
		return;
	}
	Clip& clip = scene.document.clips[scene.clip];
	ImGui::SameLine(0.0f, unit * 0.8f);
	if (ImGui::Button(scene.playing ? "止める" : "再生", {unit * 4.2f, 0}))
	{
		scene.playing = !scene.playing;
	}
	ImGui::SetItemTooltip("Space");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(unit * 4.5f);
	if (ImGui::DragFloat("##time", &scene.time, 0.2f, 0.0f, clip.length, "%.1f"))
	{
		scene.playing = false;
	}
	ImGui::SetItemTooltip("今のフレーム");
	ImGui::SameLine();
	ImGui::TextUnformatted("/");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(unit * 4.5f);
	float length = clip.length;
	ImGui::InputFloat("##length", &length, 0, 0, "%.1f");
	ImGui::SetItemTooltip("長さ (フレーム)。キーはそのまま");
	if (ImGui::IsItemDeactivatedAfterEdit() && length > 0.0f)
	{
		float last = 0.0f;
		for (const KeyId& key : AllKeys(clip))
		{
			last = std::max(last, KeyTime(clip, key));
		}
		if (length < last)
		{
			message_ = "キーのある所より短くはできません。先にキーを消すか、S で縮めてください";
		}
		EditClip(scene, "クリップの長さ",
		         [length = std::max(length, last)](const ModelDocument&, Clip& target)
		         { target.length = length; return true; });
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(unit * 4.0f);
	float fps = clip.fps;
	ImGui::InputFloat("##fps", &fps, 0, 0, "%.0f fps");
	ImGui::SetItemTooltip("1 秒のフレーム数。見た目の速さは変わりません");
	if (ImGui::IsItemDeactivatedAfterEdit() && fps >= 1.0f)
	{
		EditClip(scene, "フレーム数を変える", [fps](const ModelDocument&, Clip& target)
		         { ChangeFps(target, fps); return true; });
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(unit * 4.0f);
	ImGui::DragFloat("##speed", &scene.speed, 0.01f, 0.0f, 4.0f, "%.2f 倍");
	ImGui::SetItemTooltip("再生の速さ (見るときだけ)");
	NextItem(unit * 6.0f);
	ImGui::Checkbox("くり返す", &scene.loop);
	NextItem(unit * 8.5f);
	if (ImGui::Button(view_ == View::kKeys ? "カーブを見る" : "キーの並びを見る"))
	{
		view_ = view_ == View::kKeys ? View::kCurves : View::kKeys;
	}
	NextItem(unit * 4.5f);
	ImGui::BeginDisabled(selected_.empty());
	if (ImGui::Button("動き方…"))
	{
		easing_ = selected_.empty() ? Easing{} : KeyEasing(clip, *selected_.begin());
		ImGui::OpenPopup("##easing");
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("選んだキーから次のキーまでの動き方 (T)");
	if (ImGui::BeginPopup("##easing"))
	{
		DrawEasingMenu(scene);
		ImGui::EndPopup();
	}
	if (view_ == View::kKeys)
	{
		NextItem(unit * 8.0f);
		ImGui::Checkbox("選んだ骨だけ", &only_selected_);
	}
	else
	{
		for (const Channel channel : {Channel::kTranslation, Channel::kRotation, Channel::kScale})
		{
			NextItem(unit * 5.0f);
			if (ImGui::RadioButton(ChannelName(channel), curve_ == channel))
			{
				curve_ = channel;
				selected_.clear();
			}
		}
		constexpr const char* kAxes[] = {"X", "Y", "Z"};
		for (int i = 0; i < 3; ++i)
		{
			NextItem(unit * 2.5f);
			ImGui::PushStyleColor(ImGuiCol_Text, kAxisColors[i]);
			if (ImGui::RadioButton(kAxes[i], curve_axis_ == i))
			{
				curve_axis_ = i;
			}
			ImGui::PopStyleColor();
		}
	}
}

void Timeline::DrawEasingMenu(Scene& scene)
{
	struct Preset
	{
		const char* name;
		Easing easing;
	};
	const Preset presets[] = {
	    {"まっすぐ", {}},
	    {"次のキーまで止める", {.mode = Interpolation::kConstant}},
	    {"ゆっくり始まって、ゆっくり止まる", {Interpolation::kBezier, {0.42f, 0.0f}, {0.58f, 1.0f}}},
	    {"ゆっくり始まる", {Interpolation::kBezier, {0.42f, 0.0f}, {1.0f, 1.0f}}},
	    {"ゆっくり止まる", {Interpolation::kBezier, {0.0f, 0.0f}, {0.58f, 1.0f}}},
	    {"行きすぎてから戻る", {Interpolation::kBezier, {0.34f, 1.4f}, {0.64f, 1.0f}}},
	    {"引いてから動く", {Interpolation::kBezier, {0.36f, 0.0f}, {0.66f, -0.4f}}},
	};
	const auto apply = [&]
	{
		EditClip(scene, "動き方を変える",
		         [keys = std::vector<KeyId>(selected_.begin(), selected_.end()),
		          easing = easing_](const ModelDocument&, Clip& target)
		         { SetEasing(target, keys, easing); return true; });
	};
	for (const Preset& preset : presets)
	{
		if (ImGui::MenuItem(preset.name, nullptr, easing_ == preset.easing))
		{
			easing_ = preset.easing;
			apply();
		}
	}
	// 2 つの点をつかんで、曲線を自分で決める。
	ImGui::Separator();
	const float size = Unit() * 12.0f;
	const float margin = size * 0.25f;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##curve", {size, size + margin * 2.0f});
	const auto at = [&](const Vec2& p)
	{ return ImVec2(origin.x + p.x * size, origin.y + margin + (1.0f - p.y) * size); };
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	if (ImGui::IsItemActive())
	{
		static int held = 0;
		const ImVec2 a = at(easing_.out);
		const ImVec2 b = at(easing_.in);
		if (ImGui::IsItemActivated())
		{
			held = std::hypot(a.x - mouse.x, a.y - mouse.y) <= std::hypot(b.x - mouse.x, b.y - mouse.y)
			           ? 0
			           : 1;
		}
		easing_.mode = Interpolation::kBezier;
		(held == 0 ? easing_.out : easing_.in) = {
		    std::clamp((mouse.x - origin.x) / size, 0.0f, 1.0f),
		    std::clamp(1.0f - (mouse.y - origin.y - margin) / size, -0.25f, 1.25f)};
	}
	if (ImGui::IsItemDeactivated())
	{
		apply();
	}
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(at({0, 1}), at({1, 0}), IM_COL32(30, 32, 38, 255));
	draw->AddRect(at({0, 1}), at({1, 0}), IM_COL32(120, 124, 134, 255));
	std::vector<ImVec2> line;
	for (int i = 0; i <= 48; ++i)
	{
		const float t = static_cast<float>(i) / 48.0f;
		line.push_back(at({t, EaseProgress(easing_, t)}));
	}
	draw->AddPolyline(line.data(), static_cast<int>(line.size()), kSelectedColor, 2.0f);
	if (easing_.mode == Interpolation::kBezier)
	{
		draw->AddLine(at({0, 0}), at(easing_.out), kKeyColor);
		draw->AddLine(at({1, 1}), at(easing_.in), kKeyColor);
		draw->AddCircleFilled(at(easing_.out), 5.0f, kKeyColor);
		draw->AddCircleFilled(at(easing_.in), 5.0f, kKeyColor);
	}
	ImGui::TextDisabled("点をつかんで形を変えられます");
}

// ---- キーの並び ----

std::vector<Timeline::Row> Timeline::Rows(const Scene& scene) const
{
	const Clip& clip = scene.document.clips[scene.clip];
	std::vector<Row> rows = {{.label = "全部"}};
	std::map<int, std::map<Channel, std::vector<KeyId>>> by_node;
	std::map<int, std::vector<KeyId>> by_shape;
	for (const KeyId& key : AllKeys(clip))
	{
		if (key.channel == Channel::kShape)
		{
			by_shape[key.target].push_back(key);
		}
		else if (!only_selected_ || std::ranges::find(scene.selected_nodes, key.target) !=
		                                scene.selected_nodes.end())
		{
			by_node[key.target][key.channel].push_back(key);
		}
	}
	for (const auto& [node, channels] : by_node)
	{
		Row row{.label = scene.document.nodes[node].name, .node = node};
		for (const auto& [channel, keys] : channels)
		{
			row.keys.insert(row.keys.end(), keys.begin(), keys.end());
		}
		rows[0].keys.insert(rows[0].keys.end(), row.keys.begin(), row.keys.end());
		rows.push_back(std::move(row));
		if (opened_.contains(node))
		{
			for (const auto& [channel, keys] : channels)
			{
				rows.push_back({.label = ChannelName(channel), .child = true, .keys = keys});
			}
		}
	}
	for (const auto& [track, keys] : by_shape)
	{
		const ShapeTrack& shape = clip.shape_tracks[track];
		rows.push_back({.label = "シェイプ: " +
		                         scene.document.meshes[shape.mesh].shapes[shape.shape].name,
		                .keys = keys});
		rows[0].keys.insert(rows[0].keys.end(), keys.begin(), keys.end());
	}
	return rows;
}

void Timeline::DrawRuler(Scene& scene, const ImVec2& origin, float width, float height)
{
	const Clip& clip = scene.document.clips[scene.clip];
	const ImGuiIO& io = ImGui::GetIO();
	ImGui::SetCursorScreenPos({left_, origin.y});
	ImGui::InvisibleButton("##ruler", {std::max(origin.x + width - left_, 1.0f), height});
	if (ImGui::IsItemActive())
	{
		// Ctrl で、フレームの間にも止められる。
		const float time = ToTime(io.MousePos.x);
		scene.time = std::clamp(io.KeyCtrl ? time : std::round(time), 0.0f, clip.length);
		scene.playing = false;
	}
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, IM_COL32(44, 46, 53, 255));
	const float step = TickStep(zoom_, Unit() * 3.0f);
	for (float t = std::max(std::floor(scroll_ / step) * step, 0.0f); ToX(t) < origin.x + width;
	     t += step)
	{
		if (ToX(t) < left_)
		{
			continue;
		}
		draw->AddLine({ToX(t), origin.y + height * 0.65f}, {ToX(t), origin.y + height},
		              IM_COL32(150, 154, 165, 255));
		draw->AddText({ToX(t) + 3.0f, origin.y + 1.0f}, IM_COL32(190, 194, 204, 255),
		              std::format("{:.0f}", t).c_str());
	}
}

void Timeline::BeginDrag(Scene& scene, Drag drag, bool copy)
{
	if (selected_.empty())
	{
		message_ = "タイムラインで、動かすキーを選んでください";
		return;
	}
	drag_ = drag;
	drag_copy_ = copy;
	drag_start_ = ImGui::GetIO().MousePos;
	drag_number_.Clear();
	before_ = scene.document.clips[scene.clip];
	dragged_.assign(selected_.begin(), selected_.end());
	scene.playing = false;
}

void Timeline::UpdateDrag(Scene& scene)
{
	Clip& clip = scene.document.clips[scene.clip];
	const ImGuiIO& io = ImGui::GetIO();
	clip = *before_;
	const float dx = (io.MousePos.x - drag_start_.x) / zoom_;
	TypeNumber(drag_number_);
	const std::optional<float> number = drag_number_.value();
	std::vector<KeyId> moved = dragged_;
	float amount = 0.0f;
	if (drag_ == Drag::kMove)
	{
		amount = number.value_or(io.KeyCtrl ? dx : std::round(dx));
		moved = MoveKeys(clip, dragged_, 0.0f, 1.0f, amount, drag_copy_);
	}
	else if (drag_ == Drag::kScale)
	{
		const float from = drag_start_.x - ToX(scene.time);
		const float scale =
		    std::abs(from) > 1.0f ? (io.MousePos.x - ToX(scene.time)) / from : 1.0f + dx * 0.02f;
		amount = std::max(number.value_or(scale), 0.0f);
		moved = MoveKeys(clip, dragged_, scene.time, amount, 0.0f, false);
	}
	else
	{
		const float height = ImGui::GetItemRectSize().y;
		const float value = (drag_start_.y - io.MousePos.y) / height * (value_high_ - value_low_);
		amount = number.value_or(value);
		ShiftKeyValues(clip, dragged_, curve_axis_, amount,
		               curve_ == Channel::kRotation ? drag_reference_ : std::vector<Vec3>{});
	}
	const bool released = drag_held_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
	const bool clicked = !drag_held_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool cancel = ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape);
	if (cancel)
	{
		clip = *before_;
	}
	else if (released || clicked || Pressed(ImGuiKey_Enter))
	{
		selected_ = {moved.begin(), moved.end()};
		constexpr const char* kNames[] = {"", "", "キーを動かす", "キーの間を伸ばす", "キーの値を変える"};
		Commit(scene, drag_copy_ ? "キーを複製" : kNames[static_cast<int>(drag_)]);
	}
	else
	{
		ImGui::SetTooltip("%s", (drag_ == Drag::kMove    ? std::format("{:+.4g} フレーム", amount)
		                          : drag_ == Drag::kScale ? std::format("{:.4g} 倍", amount)
		                                                  : std::format("{:+.4g}", amount))
		                            .c_str());
		return;
	}
	drag_ = Drag::kNone;
	before_.reset();
}

void Timeline::HandleKeys(Scene& scene, const std::vector<KeyId>& shown)
{
	const Clip& clip = scene.document.clips[scene.clip];
	const int mods = ImGui::GetIO().KeyMods & ImGuiMod_Mask_;
	const auto chord = [mods](int wanted, ImGuiKey key) { return mods == wanted && Pressed(key); };
	const std::vector<KeyId> chosen(selected_.begin(), selected_.end());
	drag_held_ = false;
	if (chord(0, ImGuiKey_G))
	{
		BeginDrag(scene, Drag::kMove, false);
	}
	else if (chord(0, ImGuiKey_S))
	{
		BeginDrag(scene, Drag::kScale, false);
	}
	else if (chord(ImGuiMod_Shift, ImGuiKey_D))
	{
		BeginDrag(scene, Drag::kMove, true);
	}
	else if (chord(0, ImGuiKey_A))
	{
		selected_ = {shown.begin(), shown.end()};
	}
	else if (chord(ImGuiMod_Alt, ImGuiKey_A))
	{
		selected_.clear();
	}
	else if ((chord(0, ImGuiKey_X) || chord(0, ImGuiKey_Delete)) && !chosen.empty())
	{
		selected_.clear();
		EditClip(scene, "キーを消す", [chosen](const ModelDocument&, Clip& target)
		         { return DeleteKeys(target, chosen); });
	}
	else if (chord(0, ImGuiKey_T) && !chosen.empty())
	{
		easing_ = KeyEasing(clip, chosen[0]);
		ImGui::OpenPopup("##easing_key");
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_C) && !chosen.empty())
	{
		copied_clip_ = clip;
		copied_ = chosen;
		message_ = std::format("{} 個のキーをコピーしました", chosen.size());
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_V) && copied_clip_)
	{
		// 一番早いキーが、今のフレームに来るように置く。
		float first = 1e30f;
		for (const KeyId& key : copied_)
		{
			first = std::min(first, KeyTime(*copied_clip_, key));
		}
		EditClip(scene, "キーを貼り付け",
		         [source = *copied_clip_, keys = copied_, offset = scene.time - first](
		             const ModelDocument& document, Clip& target)
		         {
			         ModelDocument from;
			         from.nodes = document.nodes;
			         from.clips = {source};
			         for (const KeyId& key : keys)
			         {
				         const float time = KeyTime(source, key);
				         if (key.channel == Channel::kShape)
				         {
					         const ShapeTrack& track = source.shape_tracks[key.target];
					         SetShapeKey(target, track.mesh, track.shape, time + offset,
					                     track.weight[key.index].value);
				         }
				         else if (key.target < static_cast<int>(document.nodes.size()))
				         {
					         SetPoseKeys(target, SamplePose(from, 0, time), {key.target},
					                     time + offset, 1 << static_cast<int>(key.channel));
				         }
			         }
			         return true;
		         });
	}
	else if (chord(0, ImGuiKey_Home))
	{
		fit_ = true;
	}
	if (mods == 0 && (Pressed(ImGuiKey_LeftArrow, true) || Pressed(ImGuiKey_RightArrow, true)))
	{
		const float step = Pressed(ImGuiKey_LeftArrow, true) ? -1.0f : 1.0f;
		scene.time = std::clamp(std::round(scene.time) + step, 0.0f, clip.length);
		scene.playing = false;
	}
	if (mods == 0 && (Pressed(ImGuiKey_UpArrow) || Pressed(ImGuiKey_DownArrow)))
	{
		// 前と次のキーへ。
		const bool next = Pressed(ImGuiKey_UpArrow);
		float best = scene.time;
		for (const KeyId& key : shown)
		{
			const float time = KeyTime(clip, key);
			const bool beyond = next ? time > scene.time + 0.01f : time < scene.time - 0.01f;
			const bool nearer = best == scene.time || (next ? time < best : time > best);
			best = beyond && nearer ? time : best;
		}
		scene.time = best;
		scene.playing = false;
	}
}

void Timeline::DrawKeys(Scene& scene, const ImVec2& origin, const ImVec2& size)
{
	const std::vector<Row> rows = Rows(scene);
	const Clip& clip = scene.document.clips[scene.clip];
	const ImGuiIO& io = ImGui::GetIO();
	const float height = ImGui::GetTextLineHeight() * 1.35f;
	const float limit = std::max(static_cast<float>(rows.size()) * height - size.y, 0.0f);
	const bool hovered = ImGui::IsItemHovered();
	if (hovered && !io.KeyCtrl)
	{
		row_scroll_ -= io.MouseWheel * height * 3.0f;
	}
	row_scroll_ = std::clamp(row_scroll_, 0.0f, limit);
	const auto row_y = [&](std::size_t i)
	{ return origin.y + (static_cast<float>(i) + 0.5f) * height - row_scroll_; };

	// マウスの下のキー。同じ時刻に重なっているキーは、まとめて選ぶ。
	std::vector<KeyId> under;
	for (std::size_t r = 0; r < rows.size() && hovered; ++r)
	{
		for (const KeyId& key : rows[r].keys)
		{
			const bool near_by = std::abs(ToX(KeyTime(clip, key)) - io.MousePos.x) <= kPickRadius &&
			                     std::abs(row_y(r) - io.MousePos.y) <= height * 0.5f;
			const bool same = under.empty() || std::abs(KeyTime(clip, key) -
			                                            KeyTime(clip, under[0])) < 0.5f / zoom_;
			if (near_by && same && io.MousePos.x >= left_)
			{
				under.push_back(key);
			}
		}
	}
	if (drag_ == Drag::kNone && hovered)
	{
		HandleKeys(scene, rows[0].keys);
	}
	if (hovered && drag_ == Drag::kNone && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		drag_start_ = io.MousePos;
		if (io.MousePos.x < left_)
		{
			const auto r = static_cast<std::size_t>((io.MousePos.y - origin.y + row_scroll_) / height);
			if (r < rows.size() && rows[r].node != kNone && !opened_.erase(rows[r].node))
			{
				opened_.insert(rows[r].node);
			}
		}
		else if (!under.empty())
		{
			const bool known = std::ranges::all_of(under, [this](const KeyId& key)
			                                       { return selected_.contains(key); });
			if (io.KeyShift && known)
			{
				std::ranges::for_each(under, [this](const KeyId& key) { selected_.erase(key); });
			}
			else
			{
				if (!known && !io.KeyShift)
				{
					selected_.clear();
				}
				selected_.insert(under.begin(), under.end());
				BeginDrag(scene, Drag::kMove, false);
				drag_held_ = true;
			}
		}
		else
		{
			drag_ = Drag::kBox;
		}
	}
	else if (drag_ == Drag::kMove || drag_ == Drag::kScale)
	{
		UpdateDrag(scene);
	}

	ImDrawList* draw = ImGui::GetWindowDrawList();
	const ImVec2 end(origin.x + size.x, origin.y + size.y);
	draw->PushClipRect(origin, end, true);
	for (std::size_t r = 0; r < rows.size(); ++r)
	{
		const float y = row_y(r);
		if (y < origin.y - height || y > end.y + height)
		{
			continue;
		}
		const bool chosen = rows[r].node != kNone &&
		                    std::ranges::find(scene.selected_nodes, rows[r].node) !=
		                        scene.selected_nodes.end();
		const ImU32 back = chosen       ? IM_COL32(92, 60, 36, 255)
		                   : r % 2 == 0 ? IM_COL32(36, 38, 43, 255)
		                                : IM_COL32(32, 34, 39, 255);
		draw->AddRectFilled({origin.x, y - height * 0.5f}, {end.x, y + height * 0.5f}, back);
	}
	const float step = TickStep(zoom_, Unit() * 3.0f);
	for (float t = std::max(std::floor(scroll_ / step) * step, 0.0f); ToX(t) < end.x; t += step)
	{
		draw->AddLine({ToX(t), origin.y}, {ToX(t), end.y}, IM_COL32(255, 255, 255, 14));
	}
	draw->AddRectFilled({ToX(clip.length), origin.y}, end, IM_COL32(0, 0, 0, 90));
	const float radius = height * 0.26f;
	for (std::size_t r = 0; r < rows.size(); ++r)
	{
		const float y = row_y(r);
		if (y < origin.y - height || y > end.y + height)
		{
			continue;
		}
		for (const KeyId& key : rows[r].keys)
		{
			const bool selected = selected_.contains(key);
			DrawDiamond(draw, {ToX(KeyTime(clip, key)), y}, selected ? radius * 1.15f : radius,
			            selected ? kSelectedColor : kKeyColor);
		}
	}
	// 名前の列は、キーの上に重ねる。
	draw->AddRectFilled(origin, {left_, end.y}, IM_COL32(40, 42, 48, 255));
	for (std::size_t r = 0; r < rows.size(); ++r)
	{
		const float y = row_y(r) - ImGui::GetTextLineHeight() * 0.5f;
		const float indent = rows[r].child ? Unit() * 2.2f : Unit() * 1.2f;
		if (rows[r].node != kNone)
		{
			draw->AddText({origin.x + Unit() * 0.3f, y}, IM_COL32(150, 154, 165, 255),
			              opened_.contains(rows[r].node) ? "-" : "+");
		}
		draw->PushClipRect(origin, {left_ - 4.0f, end.y}, true);
		draw->AddText({origin.x + indent, y},
		              rows[r].child ? IM_COL32(170, 174, 184, 255) : IM_COL32(225, 228, 236, 255),
		              rows[r].label.c_str());
		draw->PopClipRect();
	}
	if (drag_ == Drag::kBox)
	{
		const ImVec2 a(std::min(drag_start_.x, io.MousePos.x), std::min(drag_start_.y, io.MousePos.y));
		const ImVec2 b(std::max(drag_start_.x, io.MousePos.x), std::max(drag_start_.y, io.MousePos.y));
		draw->AddRectFilled(a, b, IM_COL32(255, 165, 60, 30));
		draw->AddRect(a, b, kSelectedColor);
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			if (!io.KeyShift)
			{
				selected_.clear();
			}
			for (std::size_t r = 0; r < rows.size(); ++r)
			{
				for (const KeyId& key : rows[r].keys)
				{
					const float x = ToX(KeyTime(clip, key));
					if (x >= a.x && x <= b.x && row_y(r) >= a.y && row_y(r) <= b.y)
					{
						selected_.insert(key);
					}
				}
			}
			drag_ = Drag::kNone;
		}
	}
	draw->PopClipRect();
}

// ---- カーブ ----

void Timeline::DrawCurves(Scene& scene, const ImVec2& origin, const ImVec2& size)
{
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const ImGuiIO& io = ImGui::GetIO();
	const ImVec2 end(origin.x + size.x, origin.y + size.y);
	draw->AddRectFilled(origin, end, IM_COL32(32, 34, 39, 255));
	if (scene.selected_nodes.empty())
	{
		draw->AddText({origin.x + Unit(), origin.y + Unit()}, IM_COL32(170, 174, 184, 255),
		              "ビューかモデルの一覧で骨を選ぶと、その動きのカーブが出ます");
		return;
	}
	const int node = scene.selected_nodes.back();
	Clip& clip = scene.document.clips[scene.clip];
	std::vector<KeyId> keys;
	for (const KeyId& key : AllKeys(clip))
	{
		if (key.channel == curve_ && key.target == node)
		{
			keys.push_back(key);
		}
	}
	const auto raw = [&](float time) { return ValueAt(scene.document, clip, curve_, node, time); };
	// 回転の角度は、そのままでは 180 度で折り返して飛ぶ。クリップの頭から細かくたどって、前の値に
	// 近い表し方でつないでおき、それに近い表し方で出す。
	std::vector<std::pair<float, Vec3>> path;
	if (curve_ == Channel::kRotation)
	{
		constexpr int kSamples = 256;
		std::vector<float> times;
		for (int i = 0; i <= kSamples; ++i)
		{
			times.push_back(clip.length * static_cast<float>(i) / kSamples);
		}
		for (const KeyId& key : keys)
		{
			times.push_back(KeyTime(clip, key));
		}
		std::ranges::sort(times);
		Vec3 previous = raw(times.front());
		for (const float time : times)
		{
			previous = NearestEulerDegrees(raw(time), previous);
			path.emplace_back(time, previous);
		}
	}
	const auto value = [&](float time)
	{
		const Vec3 v = raw(time);
		if (path.empty())
		{
			return v;
		}
		auto it = std::ranges::lower_bound(path, time, {}, &std::pair<float, Vec3>::first);
		if (it == path.end() || (it != path.begin() && time - std::prev(it)->first < it->first - time))
		{
			it = std::prev(it);
		}
		return NearestEulerDegrees(v, it->second);
	};
	if (drag_ == Drag::kNone)
	{
		// 選んでいる軸の全部が入る高さに合わせる (ほかの軸は薄く出すだけ)。つかんでいる間は、
		// 高さを変えない。
		value_low_ = 1e30f;
		value_high_ = -1e30f;
		for (int i = 0; i <= 64; ++i)
		{
			const float v = Component(value(clip.length * static_cast<float>(i) / 64.0f), curve_axis_);
			value_low_ = std::min(value_low_, v);
			value_high_ = std::max(value_high_, v);
		}
		const float margin = std::max((value_high_ - value_low_) * 0.12f, curve_ == Channel::kScale ? 0.1f : 1.0f);
		value_low_ -= margin;
		value_high_ += margin;
	}
	const auto to_y = [&](float v)
	{ return end.y - (v - value_low_) / (value_high_ - value_low_) * size.y; };
	draw->PushClipRect({left_, origin.y}, end, true);
	for (int i = 0; i <= 4; ++i)
	{
		const float v = value_low_ + (value_high_ - value_low_) * static_cast<float>(i) / 4.0f;
		draw->AddLine({left_, to_y(v)}, {end.x, to_y(v)}, IM_COL32(255, 255, 255, 18));
	}
	const float from = std::max(ToTime(left_), 0.0f);
	const float to = std::min(ToTime(end.x), clip.length);
	const int steps = std::clamp(static_cast<int>(end.x - left_) / 3, 2, 800);
	std::array<std::vector<ImVec2>, 3> lines;
	for (int i = 0; i <= steps; ++i)
	{
		const float time = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
		const Vec3 v = value(time);
		for (int axis = 0; axis < 3; ++axis)
		{
			lines[axis].push_back({ToX(time), to_y(Component(v, axis))});
		}
	}
	for (int axis = 0; axis < 3; ++axis)
	{
		const ImU32 color = axis == curve_axis_ ? kAxisColors[axis] : (kAxisColors[axis] & 0x60ffffff);
		draw->AddPolyline(lines[axis].data(), static_cast<int>(lines[axis].size()), color,
		                  axis == curve_axis_ ? 2.2f : 1.2f);
	}
	const bool hovered = ImGui::IsItemHovered();
	std::optional<KeyId> under;
	for (const KeyId& key : keys)
	{
		const float time = KeyTime(clip, key);
		const ImVec2 p(ToX(time), to_y(Component(value(time), curve_axis_)));
		const bool selected = selected_.contains(key);
		draw->AddCircleFilled(p, selected ? 6.0f : 4.5f,
		                      selected ? kSelectedColor : kAxisColors[curve_axis_]);
		if (hovered && std::hypot(p.x - io.MousePos.x, p.y - io.MousePos.y) < kPickRadius * 1.5f)
		{
			under = key;
		}
	}
	draw->PopClipRect();
	draw->AddRectFilled(origin, {left_, end.y}, IM_COL32(40, 42, 48, 255));
	draw->AddText({origin.x + Unit() * 0.5f, origin.y + Unit() * 0.4f}, IM_COL32(225, 228, 236, 255),
	              scene.document.nodes[node].name.c_str());
	draw->AddText({origin.x + Unit() * 0.5f, origin.y + Unit() * 1.8f}, IM_COL32(170, 174, 184, 255),
	              keys.empty() ? "キーがありません" : "点を上下にドラッグ:値");
	for (int i = 0; i <= 4; ++i)
	{
		const float v = value_low_ + (value_high_ - value_low_) * static_cast<float>(i) / 4.0f;
		const std::string text = std::format("{:.4g}", v);
		// 左の列には骨の名前と説明があるので、カーブの側の左端に描く。
		draw->AddText({left_ + 4.0f, std::clamp(to_y(v) - Unit() * 0.5f, origin.y, end.y - Unit())},
		              IM_COL32(140, 144, 154, 255), text.c_str());
	}
	if (drag_ == Drag::kValue || drag_ == Drag::kMove || drag_ == Drag::kScale)
	{
		UpdateDrag(scene);
		return;
	}
	if (hovered)
	{
		HandleKeys(scene, keys);
	}
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && drag_ == Drag::kNone)
	{
		if (!io.KeyShift && !(under && selected_.contains(*under)))
		{
			selected_.clear();
		}
		if (under)
		{
			selected_.insert(*under);
			BeginDrag(scene, Drag::kValue, false);
			drag_held_ = true;
			// 画面に出している角度の表し方で、値を変える。
			drag_reference_.clear();
			for (const KeyId& key : dragged_)
			{
				drag_reference_.push_back(key.channel == curve_ && key.target == node
				                              ? value(KeyTime(clip, key))
				                              : Vec3{});
			}
		}
	}
}

void Timeline::Draw(Scene scene)
{
	DrawToolbar(scene);
	if (scene.clip == kNone)
	{
		ImGui::TextDisabled(scene.document.clips.empty()
		                        ? "「クリップ…」から新しく作るか、ポーズのモードで骨を動かすと、動きを作れます"
		                        : "上で、見るクリップを選んでください");
		return;
	}
	const Clip& clip = scene.document.clips[scene.clip];
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 area = ImGui::GetContentRegionAvail();
	const float names = Unit() * 10.0f;
	const float ruler = ImGui::GetTextLineHeight() * 1.5f;
	if (area.x < names * 1.5f || area.y < ruler * 2.0f)
	{
		return;
	}
	left_ = origin.x + names;
	const float width = area.x - names;
	if (fit_)
	{
		zoom_ = width * 0.94f / std::max(clip.length, 1.0f);
		scroll_ = -width * 0.02f / zoom_;
	}
	DrawRuler(scene, origin, area.x, ruler);
	const ImVec2 body(origin.x, origin.y + ruler);
	const ImVec2 size(area.x, area.y - ruler);
	ImGui::SetCursorScreenPos(body);
	ImGui::InvisibleButton("##keys", size,
	                       ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
	                           ImGuiButtonFlags_MouseButtonRight);
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
	const ImGuiIO& io = ImGui::GetIO();
	const bool zooming = io.KeyCtrl || view_ == View::kCurves;
	if (ImGui::IsItemHovered() && zooming && io.MouseWheel != 0.0f)
	{
		const float time = ToTime(io.MousePos.x);
		zoom_ = std::clamp(zoom_ * std::pow(1.2f, io.MouseWheel), 0.05f, 200.0f);
		scroll_ = time - (io.MousePos.x - left_) / zoom_;
		fit_ = false;
	}
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))
	{
		fit_ = fit_ && io.MouseDelta.x == 0.0f;
		scroll_ -= io.MouseDelta.x / zoom_;
		row_scroll_ -= io.MouseDelta.y;
	}
	if (view_ == View::kKeys)
	{
		DrawKeys(scene, body, size);
	}
	else
	{
		DrawCurves(scene, body, size);
	}
	if (ImGui::BeginPopup("##easing_key"))
	{
		DrawEasingMenu(scene);
		ImGui::EndPopup();
	}
	// 今のフレームの線。
	const float x = ToX(scene.time);
	if (x >= left_)
	{
		ImDrawList* draw = ImGui::GetWindowDrawList();
		draw->AddLine({x, origin.y}, {x, origin.y + area.y}, IM_COL32(90, 170, 255, 255), 1.6f);
		draw->AddTriangleFilled({x - 6.0f, origin.y}, {x + 6.0f, origin.y}, {x, origin.y + 8.0f},
		                        IM_COL32(90, 170, 255, 255));
	}
}

}  // namespace dxe
