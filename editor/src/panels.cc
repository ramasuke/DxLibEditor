// 右と左のパネル。どれも Session の直し (Recipe) を書きかえるだけで、モデルには触らない。

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app.h"
#include "dxe/import.h"
#include "dxe/skeleton.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"
#include "misc/cpp/imgui_stdlib.h"
#include "platform.h"
#include "window_names.h"

namespace dxe
{

namespace
{

constexpr const char* kSlotNames[kTextureSlotCount] = {"色 (ディフューズ)", "スペキュラ", "法線",
                                                       "自己発光",          "ラフネス",   "メタリック"};
const std::vector<FileFilter> kImageFilters = {
    {L"画像", L"*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.dds;*.tif;*.tiff;*.psd;*.gif"},
    {L"すべてのファイル", L"*.*"},
};
const ImVec4 kWarningColor(0.95f, 0.75f, 0.30f, 1.0f);
const ImVec4 kErrorColor(0.95f, 0.45f, 0.40f, 1.0f);

float Unit() { return ImGui::GetFontSize(); }

void Help(const char* text)
{
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
	{
		ImGui::BeginTooltip();
		ImGui::PushTextWrapPos(Unit() * 24.0f);
		ImGui::TextUnformatted(text);
		ImGui::PopTextWrapPos();
		ImGui::EndTooltip();
	}
}

void Heading(const char* text)
{
	ImGui::Spacing();
	ImGui::SeparatorText(text);
}

bool GreyHeader(const char* label, bool open_at_first)
{
	ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
	                      ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
	ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
	const bool open = ImGui::CollapsingHeader(
	    label, open_at_first ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
	ImGui::PopStyleColor(3);
	return open;
}

// 左に名前、右に入力を置く行。次に描くものの幅を決めて返る。
void Row(const char* label)
{
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(label);
	ImGui::SameLine(Unit() * 7.6f);
	ImGui::SetNextItemWidth(-Unit() * 2.2f);
}

// 直してあるときだけ、行の右端に元へ戻すボタンを出す。
bool ResetButton(bool edited, const char* id)
{
	if (!edited)
	{
		return false;
	}
	ImGui::SameLine();
	ImGui::PushID(id);
	const bool pressed = ImGui::SmallButton("×");
	ImGui::PopID();
	Help("元の値に戻す");
	return pressed;
}

bool FixButton(const char* label)
{
	const bool pressed = ImGui::SmallButton(label);
	ImGui::SameLine();
	return pressed;
}

// 元の値と同じなら、直しとして残さない。
template <class T>
void Store(std::optional<T>& edit, const T& original, const T& value)
{
	if (value == original)
	{
		edit.reset();
	}
	else
	{
		edit = value;
	}
}

void ColorRow(const char* label, std::optional<Vec4>& edit, const Vec4& original, bool alpha)
{
	Row(label);
	Vec4 value = edit.value_or(original);
	ImGui::PushID(label);
	const ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float;
	const bool changed = alpha ? ImGui::ColorEdit4("##color", &value.x, flags)
	                           : ImGui::ColorEdit3("##color", &value.x, flags);
	if (changed)
	{
		Store(edit, original, value);
	}
	ImGui::PopID();
	if (ResetButton(edit.has_value(), label))
	{
		edit.reset();
	}
}

// パスは長いことが多いので、ファイル名だけを出す。
std::string NameOf(const Texture& texture)
{
	if (texture.source_path.empty())
	{
		return texture.name;
	}
	const std::size_t slash = texture.source_path.find_last_of("/\\");
	return slash == std::string::npos ? texture.source_path : texture.source_path.substr(slash + 1);
}

void ShowPath(const Texture& texture)
{
	if (!texture.source_path.empty())
	{
		Help(texture.source_path.c_str());
	}
}

}  // namespace

void App::DrawNode(int index, const std::vector<std::vector<int>>& children)
{
	const Node& node = applied_.nodes[index];
	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (children[index].empty())
	{
		flags |= ImGuiTreeNodeFlags_Leaf;
	}
	if (node.parent == kNone || children[index].size() == 1)
	{
		flags |= ImGuiTreeNodeFlags_DefaultOpen;
	}
	if (std::ranges::find(selected_nodes_, index) != selected_nodes_.end())
	{
		flags |= ImGuiTreeNodeFlags_Selected;
	}
	const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<std::intptr_t>(index)),
	                                    flags, "%s", node.name.c_str());
	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		if (ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl)
		{
			ToggleSelected(index);
		}
		else
		{
			SelectOnly(index);
		}
	}
	if (open)
	{
		for (const int child : children[index])
		{
			DrawNode(child, children);
		}
		ImGui::TreePop();
	}
}

void App::DrawOutline()
{
	if (ImGui::Begin(kOutlineWindow) && session_.is_open())
	{
		CheckSelection();
		if (!applied_.meshes.empty() &&
		    GreyHeader("メッシュ", applied_.meshes.size() <= 12))
		{
			for (const Mesh& mesh : applied_.meshes)
			{
				ImGui::PushID(&mesh);
				const bool chosen =
				    std::ranges::find(selected_nodes_, mesh.node) != selected_nodes_.end();
				if (ImGui::Selectable(mesh.name.c_str(), chosen, ImGuiSelectableFlags_AllowOverlap))
				{
					if (ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl)
					{
						ToggleSelected(mesh.node);
					}
					else
					{
						SelectOnly(mesh.node);
					}
				}
				ImGui::PopID();
				ImGui::SameLine();
				ImGui::TextDisabled("%zu", mesh.triangle_count());
				Help("三角形の数");
			}
		}
		if (GreyHeader("骨 (フレーム)", true))
		{
			std::vector<std::vector<int>> children(applied_.nodes.size());
			std::vector<int> roots;
			for (int i = 0; i < static_cast<int>(applied_.nodes.size()); ++i)
			{
				const int parent = applied_.nodes[i].parent;
				(parent == kNone ? roots : children[parent]).push_back(i);
			}
			for (const int root : roots)
			{
				DrawNode(root, children);
			}
		}
	}
	ImGui::End();
}

void App::DrawWholePanel()
{
	if (ImGui::Begin(kWholeWindow) && session_.is_open())
	{
		Recipe& recipe = session_.recipe();
		const bool is_mv1 = session_.is_mv1();
		if (is_mv1)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, kWarningColor);
			ImGui::TextWrapped(
			    ".mv1 を開いています。このままなら、マテリアルと画像だけを直して、ほかは元のまま"
			    "残ります。形や骨や動きも直すときは、下のボタンか、ビューで編集を始めてください。");
			ImGui::PopStyleColor();
			if (ImGui::Button("全部を編集できるようにする"))
			{
				EditDocument("編集できる形にする", [](ModelDocument&) { return true; });
			}
		}
		ImGui::BeginDisabled(is_mv1);

		Heading("大きさ");
		const Vec3 size = bounds_.size();
		ImGui::Text("いま %s", FormatSize(size).c_str());
		Row("倍率");
		ImGui::DragFloat("##scale", &recipe.scale, 0.01f, 0.0001f, 10000.0f, "%g",
		                 ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		if (ResetButton(recipe.scale != 1.0f, "scale"))
		{
			recipe.scale = 1.0f;
		}
		if (ImGui::Button("1/100"))
		{
			recipe.scale /= 100.0f;
		}
		ImGui::SameLine();
		if (ImGui::Button("100 倍"))
		{
			recipe.scale *= 100.0f;
		}
		ImGui::SameLine();
		if (ImGui::Button("高さを 160 に") && size.y > 0.0f)
		{
			recipe.scale *= 160.0f / size.y;
		}
		Help(
		    "DX ライブラリでは、1 を 1 cm とみて人を 160 "
		    "くらいにすると扱いやすい");

		Heading("向き (度)");
		Row("X・Y・Z");
		ImGui::DragFloat3("##rotation", &recipe.rotation.x, 1.0f, -360.0f, 360.0f, "%.4g");
		if (ResetButton(recipe.rotation != Vec3{}, "rotation"))
		{
			recipe.rotation = {};
		}
		const auto turn = [](float angle) { return std::fmod(angle, 360.0f); };
		if (ImGui::Button("起こす (X +90)"))
		{
			recipe.rotation.x = turn(recipe.rotation.x + 90.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("後ろを向ける (Y +180)"))
		{
			recipe.rotation.y = turn(recipe.rotation.y + 180.0f);
		}

		Heading("法線");
		ImGui::Checkbox("法線を作り直す", &recipe.rebuild_normals);
		Help(
		    "元の法線を捨てて、面の形から計算します。陰影がおかしいときに使いま"
		    "す");
		ImGui::BeginDisabled(!recipe.rebuild_normals);
		Row("なめらかさ");
		ImGui::SliderFloat("##smoothing", &recipe.smoothing_angle, 0.0f, 180.0f, "%.0f 度");
		Help("となりの面との角度がこれより小さいところは、なめらかにつなぎます");
		ImGui::EndDisabled();

		Heading("骨");
		ImGui::Checkbox("ウェイトの合計を 1 にそろえる", &recipe.normalize_weights);
		ImGui::EndDisabled();

		Heading("影の明るさ");
		ImGui::Checkbox("黒いアンビエントをディフューズと同じにする", &recipe.fill_ambient);
		Help("アンビエントが黒いと、光の当たらない面が真っ黒になります");
		ImGui::Checkbox("画像の無い自己発光を消す", &recipe.clear_emissive);
		Help(
		    "自己発光に灰色が入っていると、影の部分まで明るくなってのっぺり見え"
		    "ます。"
		    "自己発光の画像があるマテリアルは、そのまま残します");
	}
	ImGui::End();
}

std::string App::AskImage()
{
	const auto path = AskOpenFile(kImageFilters, session_.original().source.parent_path());
	return path ? RelativeRecipePath(*path, session_.recipe_directory()) : std::string();
}

// 画像を 1 つ選ぶ行。had は、元のモデルに画像があったか。
void App::DrawTextureRow(const char* label,
                         int texture,
                         std::optional<std::string>& edit,
                         bool had)
{
	ImGui::PushID(label);
	const float side = Unit() * 2.9f;
	if (texture != kNone)
	{
		const ImageCache::Image& image = preview_.images().Get(applied_.textures[texture]);
		ImGui::Image(ToTextureId(image.view), {side, side});
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && ImGui::BeginTooltip())
		{
			const float large = Unit() * 16.0f;
			const float ratio =
			    image.width > 0 ? static_cast<float>(image.height) / image.width : 1;
			ImGui::Image(ToTextureId(image.view), {large, large * ratio});
			ImGui::Text("%d x %d", image.width, image.height);
			ImGui::EndTooltip();
		}
	}
	else
	{
		ImGui::Dummy({side, side});
		ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
		                                    ImGui::GetColorU32(ImGuiCol_Border), 4.0f);
	}
	ImGui::SameLine();
	ImGui::BeginGroup();
	ImGui::TextUnformatted(label);
	ImGui::SameLine();
	if (texture == kNone)
	{
		ImGui::TextDisabled("なし");
	}
	else if (!applied_.textures[texture].available())
	{
		ImGui::TextColored(kErrorColor, "見つかりません: %s",
		                   NameOf(applied_.textures[texture]).c_str());
		ShowPath(applied_.textures[texture]);
	}
	else
	{
		ImGui::TextDisabled("%s", NameOf(applied_.textures[texture]).c_str());
		ShowPath(applied_.textures[texture]);
	}
	if (ImGui::SmallButton("選ぶ…"))
	{
		const std::string path = AskImage();
		if (!path.empty())
		{
			edit = path;
		}
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(texture == kNone || session_.is_mv1());
	if (ImGui::SmallButton("外す"))
	{
		edit = had ? std::optional<std::string>("") : std::nullopt;
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (edit && ImGui::SmallButton("元に戻す"))
	{
		edit.reset();
	}
	ImGui::EndGroup();
	ImGui::PopID();
}

// トゥーンの色と輪郭線。
void App::DrawToonEditor(const Material& original, const Material& shown, MaterialEdit& edit)
{
	constexpr const char* kLabels[kToonSlotCount] = {"明るさの色", "スペキュラの色", "スフィアマップ"};
	constexpr const char* kHelp[kToonSlotCount] = {
	    "左が暗い所、右が明るい所の色になる、横長の画像",
	    "左が弱い所、右が強い所の色になる、横長の画像",
	    "見る向きで映り込みが変わる、丸い画像",
	};
	Toon toon = edit.toon.value_or(original.toon);
	bool changed = ImGui::Checkbox("トゥーンで描く", &toon.enabled);
	if (toon.enabled)
	{
		for (int slot = 0; slot < kToonSlotCount; ++slot)
		{
			DrawTextureRow(kLabels[slot], shown.toon.textures[slot], edit.toon_textures[slot],
			               original.toon.textures[slot] != kNone);
			Help(kHelp[slot]);
			ImGui::PushID(slot);
			Row("重ね方");
			int blend = static_cast<int>(toon.blends[slot]);
			if (ImGui::Combo("##blend", &blend, "置きかえる\0かける\0足す\0"))
			{
				toon.blends[slot] = static_cast<LayerBlend>(blend);
				changed = true;
			}
			ImGui::PopID();
		}
		const float speed = std::max(Length(bounds_.size()) * 1e-4f, 1e-4f);
		Row("輪郭線の幅");
		changed |= ImGui::DragFloat("##outline", &toon.outline_width, speed, 0.0f, 1e5f, "%.4g");
		Help("モデルの大きさでの幅。近づくと太くなる");
		Row("ドットの幅");
		changed |= ImGui::DragFloat("##dots", &toon.outline_dots, 0.05f, 0.0f, 64.0f, "%.2f");
		Help("画面での幅。離れても同じ太さ。上の幅と足し合わせる");
		Row("輪郭線の色");
		changed |= ImGui::ColorEdit3("##outline_color", &toon.outline_color.x);
	}
	if (changed)
	{
		Store(edit.toon, original.toon, toon);
	}
	if (edit.toon && ImGui::SmallButton("トゥーンを元に戻す"))
	{
		edit.toon.reset();
		edit.toon_textures = {};
	}
}

void App::DrawMaterialEditor(int index)
{
	Recipe& recipe = session_.recipe();
	const std::string key = MaterialKeys(session_.original())[index];
	const Material& original = session_.original().materials[index];
	MaterialEdit& edit = recipe.materials[key];

	Heading("色");
	ColorRow("ディフューズ", edit.diffuse, original.diffuse, true);
	Vec4 ambient = original.ambient;
	if (recipe.fill_ambient && original.has_black_ambient())
	{
		ambient = {original.diffuse.x, original.diffuse.y, original.diffuse.z, ambient.w};
	}
	ColorRow("アンビエント", edit.ambient, ambient, false);
	ColorRow("スペキュラ", edit.specular, original.specular, false);
	Vec4 emissive = original.emissive;
	if (recipe.clear_emissive && original.texture(TextureSlot::kEmissive) == kNone)
	{
		emissive = {};
	}
	ColorRow("自己発光", edit.emissive, emissive, false);
	Row("光沢の鋭さ");
	float power = edit.power.value_or(original.power);
	if (ImGui::DragFloat("##power", &power, 0.2f, 0.0f, 500.0f, "%.1f"))
	{
		Store(edit.power, original.power, power);
	}
	if (ResetButton(edit.power.has_value(), "power"))
	{
		edit.power.reset();
	}
	bool double_sided = edit.double_sided.value_or(original.double_sided);
	if (ImGui::Checkbox("両面を描く (カリングしない)", &double_sided))
	{
		Store(edit.double_sided, original.double_sided, double_sided);
	}

	Heading("テクスチャ");
	for (int slot = 0; slot < kTextureSlotCount; ++slot)
	{
		// よく使わないものは、入っているか、開いたときだけ出す。
		const bool rare = slot >= static_cast<int>(TextureSlot::kRoughness);
		if (rare && slot == static_cast<int>(TextureSlot::kRoughness) &&
		    !ImGui::TreeNode("ラフネスとメタリック (自作のシェーダー用)"))
		{
			break;
		}
		DrawTextureRow(kSlotNames[slot], applied_.materials[index].textures[slot],
		               edit.textures[slot], original.textures[slot] != kNone);
		if (slot + 1 == kTextureSlotCount)
		{
			ImGui::TreePop();
		}
	}

	Heading("重ね方");
	Row("描き方");
	int blend = static_cast<int>(edit.blend.value_or(original.blend));
	if (ImGui::Combo("##blend", &blend,
	                 "透けない\0ふつう (画像のアルファで透ける)\0足す (光る)\0引く\0かける\0"))
	{
		Store(edit.blend, original.blend, static_cast<BlendMode>(blend));
	}
	if (ResetButton(edit.blend.has_value(), "blend"))
	{
		edit.blend.reset();
	}
	if (blend != 0)
	{
		Row("強さ");
		int strength = edit.blend_strength.value_or(original.blend_strength);
		if (ImGui::SliderInt("##strength", &strength, 0, 255))
		{
			Store(edit.blend_strength, original.blend_strength, strength);
		}
		if (ResetButton(edit.blend_strength.has_value(), "strength"))
		{
			edit.blend_strength.reset();
		}
	}

	Heading("トゥーン");
	DrawToonEditor(original, applied_.materials[index], edit);
	if (edit.empty())
	{
		recipe.materials.erase(key);
	}
	else
	{
		ImGui::Spacing();
		if (ImGui::Button("このマテリアルの直しを全部消す"))
		{
			recipe.materials.erase(key);
		}
	}
}

void App::DrawMaterialPanel()
{
	if (ImGui::Begin(kMaterialWindow) && session_.is_open())
	{
		const auto& materials = session_.original().materials;
		if (materials.empty())
		{
			ImGui::TextDisabled("マテリアルはありません");
		}
		else
		{
			selected_material_ =
			    std::clamp(selected_material_, 0, static_cast<int>(materials.size()) - 1);
			const std::vector<std::string> keys = MaterialKeys(session_.original());
			const float rows = std::min(static_cast<float>(materials.size()), 7.0f);
			const float height = ImGui::GetFrameHeight() * rows + ImGui::GetStyle().FramePadding.y;
			if (ImGui::BeginListBox("##materials", {-FLT_MIN, height}))
			{
				for (int i = 0; i < static_cast<int>(keys.size()); ++i)
				{
					ImGui::PushID(i);
					const Vec4& color = applied_.materials[i].diffuse;
					ImGui::ColorButton(
					    "##chip", {color.x, color.y, color.z, 1.0f},
					    ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
					    {Unit(), Unit()});
					ImGui::SameLine();
					const bool edited = session_.recipe().materials.contains(keys[i]);
					const std::string label = keys[i] + (edited ? " *" : "");
					if (ImGui::Selectable(label.c_str(), i == selected_material_))
					{
						selected_material_ = i;
					}
					ImGui::PopID();
				}
				ImGui::EndListBox();
			}
			DrawMaterialEditor(selected_material_);
		}
	}
	ImGui::End();
}

// 選んだフォルダとその下から、見つからない画像と同じ名前のファイルを探してつなぐ。
void App::FindMissingTextures()
{
	const auto folder = AskFolder(session_.original().source.parent_path());
	if (!folder)
	{
		return;
	}
	std::map<std::string, std::filesystem::path> files;
	std::error_code error;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(
	         *folder, std::filesystem::directory_options::skip_permission_denied, error))
	{
		if (entry.is_regular_file(error))
		{
			files.emplace(ToLowerAscii(PathToUtf8(entry.path().filename())), entry.path());
		}
	}
	const std::vector<std::string> keys = TextureKeys(session_.original());
	int found = 0;
	int missing = 0;
	for (std::size_t i = 0; i < keys.size(); ++i)
	{
		const Texture& texture = applied_.textures[i];
		if (texture.available())
		{
			continue;
		}
		++missing;
		const auto it = files.find(ToLowerAscii(NameOf(texture)));
		if (it != files.end())
		{
			session_.recipe().textures[keys[i]] =
			    RelativeRecipePath(it->second, session_.recipe_directory());
			++found;
		}
	}
	Notify(found == missing ? MessageKind::kInfo : MessageKind::kWarning,
	       "見つからなかった画像 " + std::to_string(missing) + " 枚のうち " +
	           std::to_string(found) + " 枚をつなぎました");
}

void App::DrawTexturePanel()
{
	if (ImGui::Begin(kTextureWindow) && session_.is_open())
	{
		const auto& textures = session_.original().textures;
		const std::vector<std::string> keys = TextureKeys(session_.original());
		const bool any_missing =
		    std::any_of(applied_.textures.begin(), applied_.textures.end(),
		                [](const Texture& texture) { return !texture.available(); });
		if (textures.empty())
		{
			ImGui::TextDisabled("モデルに画像はありません");
		}
		ImGui::BeginDisabled(!any_missing);
		if (ImGui::Button("見つからない画像をフォルダから探す…"))
		{
			FindMissingTextures();
		}
		ImGui::EndDisabled();
		Help("選んだフォルダの中から、同じ名前の画像を探してつなぎます");
		ImGui::Spacing();
		const float side = Unit() * 3.4f;
		for (std::size_t i = 0; i < textures.size(); ++i)
		{
			ImGui::PushID(static_cast<int>(i));
			const Texture& texture = applied_.textures[i];
			const ImageCache::Image& image = preview_.images().Get(texture);
			ImGui::Image(ToTextureId(image.view), {side, side});
			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::TextUnformatted(NameOf(texture).c_str());
			ShowPath(texture);
			if (!texture.available())
			{
				ImGui::TextColored(kErrorColor, "見つかりません");
			}
			else
			{
				ImGui::TextDisabled("%d x %d%s", image.width, image.height,
				                    texture.file.empty() ? "  (埋め込み)" : "");
			}
			if (ImGui::SmallButton("差しかえる…"))
			{
				const std::string path = AskImage();
				if (!path.empty())
				{
					session_.recipe().textures[keys[i]] = path;
				}
			}
			if (session_.recipe().textures.contains(keys[i]))
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("元に戻す"))
				{
					session_.recipe().textures.erase(keys[i]);
				}
			}
			DrawAlphaImageRow(texture, textures[i], keys[i]);
			ImGui::EndGroup();
			DrawTextureOptions(texture, textures[i], keys[i]);
			ImGui::PopID();
		}
	}
	ImGui::End();
}

// アルファ用の画像。透明度だけを、別の白黒の画像で渡す。
void App::DrawAlphaImageRow(const Texture& shown, const Texture& original, const std::string& key)
{
	TextureOptions options = OptionsOf(shown);
	if (shown.has_alpha_image())
	{
		ImGui::TextUnformatted(("アルファ: " + AlphaImageOf(shown).name).c_str());
		Help(shown.alpha_source_path.c_str());
		if (shown.alpha_file.empty())
		{
			ImGui::SameLine();
			ImGui::TextColored(kErrorColor, "見つかりません");
		}
	}
	bool changed = false;
	if (ImGui::SmallButton(shown.has_alpha_image() ? "アルファ用の画像を変える…"
	                                               : "アルファ用の画像を付ける…"))
	{
		const std::string path = AskImage();
		if (!path.empty())
		{
			options.alpha = path;
			changed = true;
		}
	}
	ImGui::SetItemTooltip(
	    "透明度だけを別の白黒の画像で渡します。白が見え、黒が透けます (色の付いた画像なら赤の"
	    "濃さを使います)。付けると、DX ライブラリはこの画像を半透明として扱います。色の画像が"
	    "もうアルファを持っているときと、マテリアルの描き方が「透けない」のときは効きません");
	if (shown.has_alpha_image())
	{
		ImGui::SameLine();
		if (ImGui::SmallButton("外す"))
		{
			options.alpha.clear();
			changed = true;
		}
	}
	if (changed)
	{
		if (options == OptionsOf(original))
		{
			session_.recipe().texture_options.erase(key);
		}
		else
		{
			session_.recipe().texture_options[key] = options;
		}
	}
}

// 画像の張り方。
void App::DrawTextureOptions(const Texture& shown, const Texture& original, const std::string& key)
{
	if (!ImGui::TreeNode("張り方"))
	{
		return;
	}
	TextureOptions options = OptionsOf(shown);
	bool changed = ImGui::Checkbox("横にくり返す", &options.wrap_u);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("縦にくり返す", &options.wrap_v);
	// 既存の .mv1 では変えられないもの。
	ImGui::BeginDisabled(session_.is_mv1());
	changed |= ImGui::Checkbox("白黒の高さの画像 (法線に直して使う)", &options.height_map);
	Row("くり返す回数");
	changed |= ImGui::DragFloat2("##scale", &options.uv_scale.x, 0.01f, -100.0f, 100.0f, "%.4g");
	ImGui::EndDisabled();
	Row("ぼかし方");
	int filter = static_cast<int>(options.filter);
	if (ImGui::Combo("##filter", &filter, "しない (ドット絵)\0なめらか\0斜めもきれいに\0"))
	{
		options.filter = static_cast<TextureFilter>(filter);
		changed = true;
	}
	if (changed)
	{
		if (options == OptionsOf(original))
		{
			session_.recipe().texture_options.erase(key);
		}
		else
		{
			session_.recipe().texture_options[key] = options;
		}
	}
	ImGui::TreePop();
}

void App::DrawClipEditor(int index)
{
	Recipe& recipe = session_.recipe();
	const Clip& original = session_.original().clips[index];
	const std::string key = ClipKeys(session_.original())[index];
	const auto found = recipe.clips.find(key);
	const bool edited = found != recipe.clips.end();
	const ClipEdit unchanged{original.name, {}, {}, original.loop, original.additive};
	std::vector<ClipEdit> edits =
	    edited ? found->second : std::vector<ClipEdit>{unchanged};

	ImGui::PushID(index);
	ImGui::SeparatorText(key.c_str());
	ImGui::TextDisabled("%g フレーム、%.2f 秒", original.length, original.length / original.fps);
	if (edits.empty())
	{
		ImGui::SameLine();
		ImGui::TextColored(kWarningColor, "書き出しません");
	}
	int remove = kNone;
	bool changed = false;
	ImGui::SameLine();
	if (ImGui::SmallButton("切り出しを足す"))
	{
		ClipEdit added = unchanged;
		added.name += "_" + std::to_string(edits.size() + 1);
		edits.push_back(std::move(added));
		changed = true;
	}
	if (edited)
	{
		ImGui::SameLine();
		if (ImGui::SmallButton("元に戻す"))
		{
			recipe.clips.erase(key);
			ImGui::PopID();
			return;
		}
	}
	for (int i = 0; i < static_cast<int>(edits.size()); ++i)
	{
		ClipEdit& edit = edits[i];
		ImGui::PushID(i);
		ImGui::SetNextItemWidth(Unit() * 9.0f);
		changed |= ImGui::InputText("##name", &edit.name);
		Help("DX ライブラリで使うアニメーションの名前");
		ImGui::SameLine();
		float range[2] = {edit.start.value_or(0.0f), edit.end.value_or(original.length)};
		ImGui::SetNextItemWidth(-Unit() * 5.6f);
		if (ImGui::DragFloatRange2("##range", &range[0], &range[1], 0.5f, 0.0f, original.length,
		                           "%.1f から", "%.1f まで", ImGuiSliderFlags_AlwaysClamp))
		{
			edit.start = range[0] <= 0.0f ? std::nullopt : std::optional<float>(range[0]);
			edit.end = range[1] >= original.length ? std::nullopt : std::optional<float>(range[1]);
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("見る"))
		{
			const auto it = std::ranges::find(applied_.clips, edit.name, &Clip::name);
			if (it != applied_.clips.end())
			{
				Play(static_cast<int>(it - applied_.clips.begin()), 0.0f, true);
			}
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("×"))
		{
			remove = i;
		}
		Help("この切り出しを消す");
		changed |= ImGui::Checkbox("くり返し用", &edit.loop);
		Help(".mv1 に付ける、くり返す動きの印");
		ImGui::SameLine();
		changed |= ImGui::Checkbox("ほかの動きに足す用", &edit.additive);
		ImGui::PopID();
	}
	if (remove != kNone)
	{
		edits.erase(edits.begin() + remove);
		changed = true;
	}
	if (changed)
	{
		if (edits == std::vector<ClipEdit>{unchanged})
		{
			recipe.clips.erase(key);
		}
		else
		{
			recipe.clips[key] = edits;
		}
	}
	ImGui::PopID();
}

void App::DrawClipPanel()
{
	if (ImGui::Begin(kClipWindow) && session_.is_open())
	{
		const auto& clips = session_.original().clips;
		if (clips.empty())
		{
			ImGui::TextDisabled("アニメーションはありません");
		}
		else if (session_.is_mv1())
		{
			for (const Clip& clip : clips)
			{
				ImGui::BulletText("%s (%g フレーム)", clip.name.c_str(), clip.length);
			}
		}
		else
		{
			ImGui::TextDisabled("名前を変えたり、1 つを何本かに切り分けたりできます");
			for (int i = 0; i < static_cast<int>(clips.size()); ++i)
			{
				DrawClipEditor(i);
			}
		}
	}
	ImGui::End();
}

void App::DrawExportPanel()
{
	if (ImGui::Begin(kExportWindow) && session_.is_open())
	{
		Recipe& recipe = session_.recipe();
		Heading("入れるもの");
		int content = static_cast<int>(recipe.save.content);
		ImGui::RadioButton("全部", &content, static_cast<int>(SaveContent::kAll));
		ImGui::SameLine();
		ImGui::RadioButton("メッシュだけ", &content, static_cast<int>(SaveContent::kMeshOnly));
		ImGui::SameLine();
		ImGui::RadioButton("アニメーションだけ", &content,
		                   static_cast<int>(SaveContent::kAnimationOnly));
		recipe.save.content = static_cast<SaveContent>(content);

		Heading("ファイルを小さくする");
		ImGui::Checkbox("位置を 16 ビットに", &recipe.save.position_16bit);
		Help("大きなモデルでは、すき間が見えることがあります");
		ImGui::Checkbox("法線を 8 ビットに", &recipe.save.normal_8bit);
		ImGui::Checkbox("ウェイトを 8 ビットに", &recipe.save.weight_8bit);
		ImGui::Checkbox("アニメーションを 16 ビットに", &recipe.save.animation_16bit);
		Help("ゆっくりした動きが、ふるえて見えることがあります");

		Heading("画像");
		const std::string folder = PathToUtf8(session_.output_path().stem()) + "_textures";
		Row("コピー先");
		ImGui::InputTextWithHint("##folder", folder.c_str(), &recipe.texture_folder);
		Help(
		    ".mv1 の隣に作るフォルダ。.mv1 "
		    "と同じフォルダの中にもうある画像は、コピーせずに"
		    "そのまま使います");

		Heading("書き出し先");
		ImGui::PushTextWrapPos();
		ImGui::TextUnformatted(PathToUtf8(session_.output_path()).c_str());
		ImGui::PopTextWrapPos();
		if (ImGui::Button("変える…"))
		{
			AskOutput();
		}
		if (!recipe.output.empty())
		{
			ImGui::SameLine();
			if (ImGui::Button("元と同じ場所に戻す"))
			{
				recipe.output.clear();
			}
		}
		std::error_code error;
		ImGui::SameLine();
		ImGui::BeginDisabled(!std::filesystem::exists(session_.output_path(), error));
		if (ImGui::Button("フォルダを開く"))
		{
			ShowInExplorer(session_.output_path());
		}
		ImGui::EndDisabled();

		ImGui::Spacing();
		ImGui::Spacing();
		ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab));
		if (ImGui::Button("書き出す (Ctrl+E)", {-FLT_MIN, Unit() * 2.4f}))
		{
			Export();
		}
		ImGui::PopStyleColor();
		ImGui::PushTextWrapPos();
		ImGui::TextDisabled(
		    "%s",
		    session_.is_edited()
		        ? "編集したモデルは、プロジェクト (.dxe) に保存します。.mv1 だけでは、面の分け方や"
		          "キーの曲がり方が残りません。"
		        : ("直しは " + PathToUtf8(session_.recipe_path().filename()) +
		           " にも保存されます。dxlibeditor-cli で変換するときも、同じ直しがかかります。")
		              .c_str());
		ImGui::PopTextWrapPos();
	}
	ImGui::End();
}

// その場で直せるものには、文の前にボタンを付ける。
void App::DrawIssueFix(const Issue& issue)
{
	Recipe& recipe = session_.recipe();
	switch (issue.kind)
	{
		case IssueKind::kMissingTexture:
		case IssueKind::kUnsupportedImage:
			// 直しで足した画像は、元のモデルの一覧に無い。
			if (issue.severity == Severity::kWarning &&
			    issue.index < static_cast<int>(session_.original().textures.size()) &&
			    FixButton("画像を選ぶ…"))
			{
				const std::string path = AskImage();
				if (!path.empty())
				{
					recipe.textures[TextureKeys(session_.original())[issue.index]] = path;
				}
			}
			break;
		case IssueKind::kMissingAlphaImage:
			if (issue.index < static_cast<int>(session_.original().textures.size()) &&
			    FixButton("画像を選ぶ…"))
			{
				const std::string path = AskImage();
				if (!path.empty())
				{
					const std::string key = TextureKeys(session_.original())[issue.index];
					TextureOptions options = OptionsOf(applied_.textures[issue.index]);
					options.alpha = path;
					recipe.texture_options[key] = options;
				}
			}
			break;
		case IssueKind::kGreyEmissive:
			if (FixButton("全部のマテリアルで消す"))
			{
				recipe.clear_emissive = true;
				for (auto& [key, edit] : recipe.materials)
				{
					edit.emissive.reset();
				}
			}
			break;
		case IssueKind::kBlackAmbient:
			if (FixButton("ディフューズと同じにする"))
			{
				recipe.fill_ambient = true;
			}
			break;
		case IssueKind::kNoNormals:
			if (!recipe.rebuild_normals && !session_.is_mv1() && FixButton("法線を作り直す"))
			{
				recipe.rebuild_normals = true;
			}
			break;
		case IssueKind::kWeightSum:
			if (FixButton("1 にそろえる"))
			{
				recipe.normalize_weights = true;
			}
			break;
		case IssueKind::kZUp:
			if (recipe.rotation.x == 0.0f && FixButton("起こす (X +90)"))
			{
				recipe.rotation.x = 90.0f;
			}
			break;
		case IssueKind::kUnusualSize:
		{
			const Vec3 size = bounds_.size();
			const bool is_small = std::max({size.x, size.y, size.z}) < 100.0f;
			if (!session_.is_mv1() && FixButton(is_small ? "100 倍にする" : "1/100 にする"))
			{
				recipe.scale *= is_small ? 100.0f : 0.01f;
			}
			break;
		}
		case IssueKind::kScaledPhysicsBones:
			if (FixButton("骨の拡大を焼き込む"))
			{
				EditDocument("骨の拡大を焼き込む", BakeNodeScale);
			}
			break;
		default:
			break;
	}
}

void App::DrawIssuePanel()
{
	if (ImGui::Begin(kIssueWindow))
	{
		int id = 0;
		for (const std::string& warning : apply_warnings_)
		{
			ImGui::TextColored(kWarningColor, "注意");
			ImGui::SameLine(Unit() * 3.0f);
			ImGui::TextWrapped("%s", warning.c_str());
		}
		// 直すボタンを押すと次のフレームで一覧が変わるので、写しを回す。
		const std::vector<Issue> issues = session_.is_open() ? issues_ : std::vector<Issue>();
		for (const Issue& issue : issues)
		{
			ImGui::PushID(id++);
			if (issue.severity == Severity::kWarning)
			{
				ImGui::TextColored(kWarningColor, "注意");
			}
			else
			{
				ImGui::TextDisabled("情報");
			}
			ImGui::SameLine(Unit() * 3.0f);
			DrawIssueFix(issue);
			ImGui::TextWrapped("%s", issue.message.c_str());
			ImGui::PopID();
		}
		if (session_.is_open() && issues.empty() && apply_warnings_.empty())
		{
			ImGui::TextDisabled("気になるところはありません");
		}
		if (!messages_.empty())
		{
			ImGui::SeparatorText("これまで");
			for (auto it = messages_.rbegin(); it != messages_.rend(); ++it)
			{
				const ImVec4 color = it->kind == MessageKind::kError ? kErrorColor
				                     : it->kind == MessageKind::kWarning
				                         ? kWarningColor
				                         : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
				ImGui::PushStyleColor(ImGuiCol_Text, color);
				ImGui::TextWrapped("%s", it->text.c_str());
				ImGui::PopStyleColor();
			}
		}
	}
	ImGui::End();
}

}  // namespace dxe
