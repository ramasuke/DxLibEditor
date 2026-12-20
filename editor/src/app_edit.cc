// オブジェクトモードの操作と、形の編集への出入り。

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "DxLib.h"
#include "app.h"
#include "dxe/document_ops.h"
#include "dxe/import.h"
#include "dxe/skeleton.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "platform.h"

namespace dxe
{

namespace
{

float Unit() { return ImGui::GetFontSize(); }

bool Pressed(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }

constexpr const char* kBoneLabels[] = {"ポーズ", "骨の編集"};

const char* ToolLabel(std::optional<MeshTool> tool)
{
	if (!tool)
	{
		return "オブジェクト";
	}
	constexpr const char* kNames[] = {"形の編集", "スカルプト", "頂点カラー", "ウェイト",
	                                  "画像に塗る"};
	return kNames[static_cast<int>(*tool)];
}

}  // namespace

void App::NewProject()
{
	mesh_editor_.End();
	pose_editor_.End();
	shape_weights_.clear();
	session_.New();
	source_time_ = {};
	last_primitive_.reset();
	ResetView();
	EditDocument("新しく作る",
	             [](ModelDocument& document)
	             {
		             EnsureMaterial(document);
		             AddMeshObject(document, MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube)),
		                           {0, 50, 0});
		             return true;
	             });
	SelectOnly(0);
	FrameModel();
}

void App::SelectOnly(int node)
{
	selected_node_ = node;
	selected_nodes_.clear();
	if (node != kNone)
	{
		selected_nodes_.push_back(node);
	}
}

void App::ToggleSelected(int node)
{
	const auto it = std::ranges::find(selected_nodes_, node);
	if (it == selected_nodes_.end())
	{
		selected_nodes_.push_back(node);
		selected_node_ = node;
		return;
	}
	selected_nodes_.erase(it);
	selected_node_ = selected_nodes_.empty() ? kNone : selected_nodes_.back();
}

// 元に戻したあとなどに、無くなったノードを外す。
void App::CheckSelection()
{
	const auto count = static_cast<int>(applied_.nodes.size());
	std::erase_if(selected_nodes_, [count](int node) { return node >= count; });
	if (selected_node_ >= count)
	{
		selected_node_ = selected_nodes_.empty() ? kNone : selected_nodes_.back();
	}
}

int App::MeshOfNode(int node) const
{
	const auto it = std::ranges::find(applied_.meshes, node, &Mesh::node);
	return it == applied_.meshes.end() ? kNone : static_cast<int>(it - applied_.meshes.begin());
}

// モデルを書きかえて、画面を作り直す。select は、終わったあとに選ぶノードを返す。
bool App::EditDocument(const std::string& name,
                       const std::function<bool(ModelDocument&)>& change,
                       bool merge)
{
	const bool was_edited = session_.is_edited();
	const auto result = session_.Edit(name, change, merge);
	if (!result)
	{
		Notify(MessageKind::kError, result.error());
		return false;
	}
	if (!*result)
	{
		return false;
	}
	if (!was_edited)
	{
		Notify(MessageKind::kInfo,
		       "元のファイルから離れて、プロジェクト (.dxe) として編集しています。元のファイルは変わりません");
	}
	Rebuild();
	CheckSelection();
	return true;
}

// ---- 形の編集 ----

void App::EnterMeshMode(MeshTool tool)
{
	if (mesh_editor_.active())
	{
		mesh_editor_.SetTool(tool);
		return;
	}
	int mesh = selected_node_ == kNone ? kNone : MeshOfNode(selected_node_);
	if (mesh == kNone && applied_.meshes.size() == 1)
	{
		mesh = 0;
	}
	if (mesh == kNone)
	{
		Notify(MessageKind::kWarning, "編集するメッシュを選んでください");
		return;
	}
	LeaveBoneMode();
	SelectOnly(applied_.meshes[mesh].node);
	playing_ = false;
	mesh_editor_.Begin(applied_, mesh, tool);
}

void App::LeaveMeshMode()
{
	if (mesh_editor_.active())
	{
		CommitMeshEdit();
		mesh_editor_.End();
	}
}

// ---- 骨とポーズ ----

void App::EnterBoneMode(BoneTool tool)
{
	LeaveMeshMode();
	const auto has_mesh = [this](int node) { return MeshOfNode(node) != kNone; };
	if (std::ranges::all_of(applied_.nodes, [&](const Node& node)
	                        { return has_mesh(static_cast<int>(&node - applied_.nodes.data())); }) &&
	    tool == BoneTool::kPose)
	{
		Notify(MessageKind::kWarning, "まだ骨がありません。「骨の編集」で E を押すと足せます");
		tool = BoneTool::kRest;
	}
	std::erase_if(selected_nodes_, has_mesh);
	selected_node_ = selected_nodes_.empty() ? kNone : selected_nodes_.back();
	if (tool == BoneTool::kRest)
	{
		playing_ = false;
		clip_ = kNone;
	}
	pose_editor_.Begin(tool);
}

void App::LeaveBoneMode()
{
	pose_editor_.End();
	// 待たずに、次のフレームで本当の動きに戻す。
	refresh_at_ = 0.0;
}

PoseEditor::Scene App::BoneScene() { return {applied_, clip_, time_, selected_nodes_, selected_node_}; }

void App::TakeBoneEdits()
{
	for (auto& edit : {pose_editor_.TakeEdit(), timeline_.TakeEdit()})
	{
		if (!edit)
		{
			continue;
		}
		const std::size_t clips = applied_.clips.size();
		EditDocument(edit->name, edit->change);
		if (applied_.clips.size() > clips)
		{
			// 複製したものは元のすぐ後ろに、新しく作ったものは最後に入る。
			clip_ = edit->name == "クリップを複製" ? clip_ + 1
			                                       : static_cast<int>(applied_.clips.size()) - 1;
			time_ = std::min(time_, applied_.clips[clip_].length);
		}
		if (edit->select)
		{
			SelectOnly(*edit->select);
		}
	}
	for (const std::string& message : {pose_editor_.TakeMessage(), timeline_.TakeMessage()})
	{
		if (!message.empty())
		{
			Notify(MessageKind::kInfo, message);
		}
	}
	if (timeline_.TakeImportRequest())
	{
		ImportMotion();
	}
	if (const auto request = mesh_editor_.TakePaintRequest())
	{
		HandlePaintRequest(*request);
	}
}

void App::DrawTimeline()
{
	if (ImGui::Begin(kTimelineWindow, nullptr,
	                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse) &&
	    session_.is_open())
	{
		timeline_.Draw({applied_, clip_, time_, playing_, loop_, speed_, selected_nodes_});
	}
	ImGui::End();
}

// 編集中の形をモデルに反映する。編集は続けられる。
void App::CommitMeshEdit()
{
	if (!mesh_editor_.active() || !mesh_editor_.has_changes())
	{
		return;
	}
	Mesh edited = ToMesh(mesh_editor_.mesh());
	const int index = mesh_editor_.mesh_index();
	// 塗った画像は PNG にして、モデルに埋め込む。
	std::optional<std::pair<int, std::vector<std::uint8_t>>> painted;
	if (const auto image = mesh_editor_.painted_image())
	{
		painted.emplace(image->texture, EncodePng(*image->image));
	}
	mesh_editor_.MarkCommitted();
	EditDocument(painted ? "画像に塗る" : "形の編集",
	             [&](ModelDocument& document)
	             {
		             bool changed = false;
		             if (!(document.meshes[index] == edited))
		             {
			             document.meshes[index] = std::move(edited);
			             changed = true;
		             }
		             if (painted && painted->first < static_cast<int>(document.textures.size()))
		             {
			             Texture& texture = document.textures[painted->first];
			             const std::string& path =
			                 texture.source_path.empty() ? texture.name : texture.source_path;
			             const std::string stem = PathToUtf8(Utf8ToPath(path).stem());
			             texture.source_path = (stem.empty() ? std::string("texture") : stem) + ".png";
			             texture.file.clear();
			             texture.embedded = std::make_shared<const std::vector<std::uint8_t>>(
			                 std::move(painted->second));
			             changed = true;
		             }
		             return changed;
	             });
}

void App::HandlePaintRequest(const PaintRequest& request)
{
	CommitMeshEdit();
	int texture = request.texture;
	if (request.kind == PaintRequest::Kind::kNewImage && mesh_editor_.active())
	{
		const int index = mesh_editor_.mesh_index();
		const std::vector<int> materials = mesh_editor_.mesh().materials;
		const RgbaImage white{request.size, request.size,
		                      std::vector<std::uint8_t>(
		                          static_cast<std::size_t>(request.size) * request.size * 4, 255)};
		EditDocument("画像を作る",
		             [&](ModelDocument& document)
		             {
			             Texture added;
			             const Mesh& mesh = document.meshes[index];
			             added.name = UniqueTextureName(document, document.nodes[mesh.node].name + "_塗り");
			             added.source_path = added.name + ".png";
			             added.embedded =
			                 std::make_shared<const std::vector<std::uint8_t>>(EncodePng(white));
			             texture = static_cast<int>(document.textures.size());
			             bool used = false;
			             for (const int material : materials)
			             {
				             int& slot = document.materials[material].texture(TextureSlot::kDiffuse);
				             if (slot == kNone)
				             {
					             slot = texture;
					             used = true;
				             }
			             }
			             if (!used)
			             {
				             return false;
			             }
			             document.textures.push_back(std::move(added));
			             return true;
		             });
	}
	mesh_editor_.RestartPaint(texture);
}

void App::SeparateSelection()
{
	const auto taken = mesh_editor_.Separate();
	if (!taken)
	{
		return;
	}
	const int index = mesh_editor_.mesh_index();
	Mesh left = ToMesh(mesh_editor_.mesh());
	mesh_editor_.End();
	EditDocument("分ける",
	             [&](ModelDocument& document)
	             {
		             const Node source = document.nodes[left.node];
		             document.meshes[index] = std::move(left);
		             Node node = source;
		             node.name = UniqueNodeName(document, source.name);
		             Mesh made = ToMesh(*taken);
		             made.name = node.name;
		             made.node = static_cast<int>(document.nodes.size());
		             document.nodes.push_back(std::move(node));
		             document.meshes.push_back(std::move(made));
		             SortNodesDepthFirst(document);
		             return true;
	             });
	SelectOnly(applied_.meshes.back().node);
}

// ---- オブジェクト ----

void App::RunObjectOperator(const std::string& name,
                            const PrimitiveOptions& options,
                            const std::function<bool(ModelDocument&, const PrimitiveOptions&)>& run)
{
	if (EditDocument(name, [&](ModelDocument& document) { return run(document, options); }))
	{
		last_primitive_ = LastPrimitive{name, options, run, session_.revision()};
	}
}

void App::AddPrimitive(PrimitiveKind kind)
{
	const PrimitiveOptions options = DefaultPrimitive(kind);
	RunObjectOperator(std::string(PrimitiveName(kind)) + "を足す", options,
	                  [](ModelDocument& document, const PrimitiveOptions& chosen)
	                  {
		                  EditMesh mesh = MakePrimitive(chosen);
		                  mesh.materials = {EnsureMaterial(document)};
		                  AddMeshObject(document, mesh, {});
		                  return true;
	                  });
	if (!applied_.meshes.empty())
	{
		SelectOnly(applied_.meshes.back().node);
	}
}

void App::AddEmptyNode()
{
	const int parent = selected_node_;
	int made = kNone;
	EditDocument("骨を足す",
	             [&](ModelDocument& document)
	             {
		             const Vec3 place =
		                 parent == kNone
		                     ? Vec3{}
		                     : TransformPoint({}, ComputeWorldMatrices(document)[parent]);
		             made = AddNode(document, "Bone", parent, place);
		             return true;
	             });
	SelectOnly(made);
}

void App::ImportInto()
{
	const auto path = AskOpenFile({{L"モデル (FBX・glTF・GLB)", L"*.fbx;*.gltf;*.glb"}},
	                              session_.is_open() ? session_.original().source.parent_path()
	                                                 : std::filesystem::path());
	if (!path)
	{
		return;
	}
	if (!session_.is_open())
	{
		Open(*path);
		return;
	}
	const auto document = ImportModel(*path);
	if (!document)
	{
		Notify(MessageKind::kError, document.error());
		return;
	}
	EditDocument("モデルを足す",
	             [&](ModelDocument& target)
	             {
		             AppendDocument(target, *document);
		             return true;
	             });
}

void App::ImportMotion()
{
	const auto path = AskOpenFile({{L"動きの入ったモデル (FBX・glTF・GLB・MV1)", L"*.fbx;*.gltf;*.glb;*.mv1"}},
	                              session_.original().source.parent_path());
	if (path)
	{
		ImportMotionFrom(*path);
	}
}

void App::ImportMotionFrom(const std::filesystem::path& path)
{
	if (!session_.is_open())
	{
		return;
	}
	auto source = OpenModel(path);
	if (!source)
	{
		Notify(MessageKind::kError, source.error());
		return;
	}
	if (source->clips.empty())
	{
		Notify(MessageKind::kWarning, "このファイルにはアニメーションがありません: " + PathToUtf8(path.filename()));
		return;
	}
	MotionImport import;
	import.path = path;
	import.mapping = MatchBones(*source, applied_);
	import.clips.assign(source->clips.size(), 1);
	import.source = std::move(*source);
	motion_import_ = std::move(import);
}

void App::DrawMotionImport()
{
	constexpr const char* kTitle = "別のモデルから動きを移す";
	if (!motion_import_)
	{
		return;
	}
	MotionImport& import = *motion_import_;
	if (std::exchange(import.opening, false))
	{
		ImGui::OpenPopup(kTitle);
	}
	if (import.mapping.size() != applied_.nodes.size())
	{
		import.mapping = MatchBones(import.source, applied_);
	}
	const float unit = Unit();
	ImGui::SetNextWindowSize({unit * 30.0f, unit * 36.0f}, ImGuiCond_Appearing);
	if (!ImGui::BeginPopupModal(kTitle))
	{
		motion_import_.reset();
		return;
	}
	ImGui::TextUnformatted((PathToUtf8(import.path.filename()) + " から").c_str());
	ImGui::SeparatorText("クリップ");
	for (std::size_t i = 0; i < import.source.clips.size(); ++i)
	{
		ImGui::PushID(static_cast<int>(i));
		bool on = import.clips[i] != 0;
		const Clip& clip = import.source.clips[i];
		if (ImGui::Checkbox(std::format("{} ({:.0f} フレーム)", clip.name, clip.length).c_str(), &on))
		{
			import.clips[i] = on ? 1 : 0;
		}
		ImGui::PopID();
	}

	// 骨だけを並べる (メッシュの付いたノードは除く)。
	std::vector<char> source_mesh(import.source.nodes.size(), 0);
	for (const Mesh& mesh : import.source.meshes)
	{
		if (mesh.node >= 0 && mesh.node < static_cast<int>(source_mesh.size()))
		{
			source_mesh[mesh.node] = 1;
		}
	}
	std::vector<int> bones;
	for (int i = 0; i < static_cast<int>(applied_.nodes.size()); ++i)
	{
		if (MeshOfNode(i) == kNone)
		{
			bones.push_back(i);
		}
	}
	const auto matched = std::ranges::count_if(bones, [&](int i) { return import.mapping[i] != kNone; });
	ImGui::SeparatorText(std::format("骨の対応 ({} / {})", matched, bones.size()).c_str());
	if (ImGui::Button("自動で合わせ直す"))
	{
		import.mapping = MatchBones(import.source, applied_);
	}
	ImGui::SetItemTooltip("名前と、人の骨の呼び方 (左右・腕・脚など) で合わせます");
	ImGui::SameLine();
	if (ImGui::Button("全部外す"))
	{
		std::ranges::fill(import.mapping, kNone);
	}
	const float footer = ImGui::GetFrameHeightWithSpacing() * 1.6f;
	if (ImGui::BeginTable("##bones", 2,
	                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
	                          ImGuiTableFlags_BordersInnerV,
	                      {0, -footer}))
	{
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("この骨");
		ImGui::TableSetupColumn("動きを取る骨");
		ImGui::TableHeadersRow();
		for (const int bone : bones)
		{
			ImGui::PushID(bone);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(applied_.nodes[bone].name.c_str());
			ImGui::TableNextColumn();
			int& from = import.mapping[bone];
			ImGui::SetNextItemWidth(-1);
			const char* shown = from == kNone ? "(なし)" : import.source.nodes[from].name.c_str();
			if (ImGui::BeginCombo("##from", shown))
			{
				if (ImGui::Selectable("(なし)", from == kNone))
				{
					from = kNone;
				}
				for (int i = 0; i < static_cast<int>(import.source.nodes.size()); ++i)
				{
					if (source_mesh[i])
					{
						continue;
					}
					ImGui::PushID(i);
					if (ImGui::Selectable(import.source.nodes[i].name.c_str(), from == i))
					{
						from = i;
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	const bool any_clip = std::ranges::any_of(import.clips, [](char c) { return c != 0; });
	ImGui::BeginDisabled(!any_clip || matched == 0);
	const bool run = ImGui::Button("移す", {unit * 6.0f, 0});
	ImGui::EndDisabled();
	ImGui::SameLine();
	const bool cancel = ImGui::Button("やめる", {unit * 6.0f, 0});
	if (run || cancel)
	{
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	if (run)
	{
		FinishMotionImport();
	}
	if (run || cancel)
	{
		motion_import_.reset();
	}
}

void App::FinishMotionImport()
{
	const MotionImport& import = *motion_import_;
	std::vector<Clip> made;
	std::size_t bones = 0;
	for (std::size_t i = 0; i < import.source.clips.size(); ++i)
	{
		if (!import.clips[i])
		{
			continue;
		}
		Clip moved = RetargetClip(import.source, import.source.clips[i], applied_, import.mapping);
		if (!moved.tracks.empty())
		{
			bones = std::max(bones, moved.tracks.size());
			made.push_back(std::move(moved));
		}
	}
	if (made.empty())
	{
		Notify(MessageKind::kWarning, "対応した骨が動かないので、移せる動きがありませんでした");
		return;
	}
	const std::size_t before = applied_.clips.size();
	if (!EditDocument("別のモデルから動きを移す",
	                  [&](ModelDocument& document)
	                  {
		                  for (Clip& clip : made)
		                  {
			                  // 同じ名前のクリップがあれば、後ろに番号を付ける。
			                  const std::string name = clip.name;
			                  for (int i = 2; std::ranges::find(document.clips, clip.name, &Clip::name) !=
			                                  document.clips.end();
			                       ++i)
			                  {
				                  clip.name = std::format("{} {}", name, i);
			                  }
			                  document.clips.push_back(std::move(clip));
		                  }
		                  return true;
	                  }))
	{
		return;
	}
	clip_ = static_cast<int>(before);
	time_ = 0.0f;
	playing_ = true;
	Notify(MessageKind::kInfo, std::format("{} 個のクリップを移しました (骨 {} 本で対応しました)",
	                                       applied_.clips.size() - before, bones));
}

void App::DeleteSelectedNodes(bool with_children)
{
	if (selected_nodes_.empty())
	{
		return;
	}
	const std::vector<int> nodes = selected_nodes_;
	SelectOnly(kNone);
	EditDocument("消す",
	             [&](ModelDocument& document)
	             {
		             DeleteNodes(document, nodes, with_children);
		             return true;
	             });
}

void App::DuplicateSelectedNodes()
{
	std::vector<int> made;
	const bool done = EditDocument("複製",
	                               [&](ModelDocument& document)
	                               {
		                               made = DuplicateNodes(document, selected_nodes_);
		                               return !made.empty();
	                               });
	if (done)
	{
		selected_nodes_ = made;
		selected_node_ = made.back();
		BeginObjectModal(TransformKind::kMove);
		duplicating_ = object_modal_.active();
	}
}

void App::JoinSelectedMeshes()
{
	std::vector<int> meshes;
	for (const int node : selected_nodes_)
	{
		const int mesh = MeshOfNode(node);
		if (mesh != kNone)
		{
			meshes.push_back(mesh);
		}
	}
	const int target = selected_node_ == kNone ? kNone : MeshOfNode(selected_node_);
	if (meshes.size() < 2 || target == kNone)
	{
		Notify(MessageKind::kWarning, "まとめるメッシュを 2 つ以上選んでください (Shift+クリック)");
		return;
	}
	const std::string name = applied_.meshes[target].name;
	EditDocument("メッシュをまとめる", [&](ModelDocument& document)
	             { return JoinMeshes(document, meshes, target); });
	const auto it = std::ranges::find(applied_.meshes, name, &Mesh::name);
	SelectOnly(it == applied_.meshes.end() ? kNone : it->node);
}

void App::BooleanSelected(BooleanKind kind)
{
	const int target = selected_node_ == kNone ? kNone : MeshOfNode(selected_node_);
	std::vector<int> others;
	for (const int node : selected_nodes_)
	{
		const int mesh = MeshOfNode(node);
		if (node != selected_node_ && mesh != kNone)
		{
			others.push_back(mesh);
		}
	}
	if (target == kNone || others.empty())
	{
		Notify(MessageKind::kWarning,
		       "メッシュを 2 つ以上選んでください (Shift+クリック)。最後に選んだものが残ります");
		return;
	}
	constexpr const char* kNames[] = {"足す", "引く", "重なりだけにする"};
	int failed = 0;
	EditDocument(std::format("オブジェクトを{}", kNames[static_cast<int>(kind)]),
	             [&](ModelDocument& document)
	             {
		             const Mesh& source = document.meshes[target];
		             EditMesh mesh = ToEditMesh(source);
		             const Mat4 to_target = InverseAffine(MeshToWorld(document, source));
		             bool any = false;
		             for (const int other : others)
		             {
			             const Mesh& tool = document.meshes[other];
			             if (!Boolean(mesh, ToEditMesh(tool), MeshToWorld(document, tool) * to_target, kind))
			             {
				             ++failed;
				             continue;
			             }
			             document.nodes[tool.node].visible = false;
			             any = true;
		             }
		             if (any)
		             {
			             document.meshes[target] = ToMesh(mesh);
		             }
		             return any;
	             });
	if (failed > 0)
	{
		Notify(MessageKind::kWarning, std::format("{} 個のメッシュとは計算できませんでした。閉じた形 (穴の無い形) どうしでないと計算できません", failed));
	}
	else
	{
		Notify(MessageKind::kInfo, "使ったメッシュは隠しました。要らなければ消してください");
	}
	SelectOnly(applied_.meshes[target].node);
}

void App::ParentSelected(bool clear)
{
	// 並べ替えで番号が変わるので、名前で覚えておく。
	const std::string parent =
	    selected_node_ == kNone ? std::string() : applied_.nodes[selected_node_].name;
	std::vector<std::string> names;
	for (const int node : selected_nodes_)
	{
		if (clear || node != selected_node_)
		{
			names.push_back(applied_.nodes[node].name);
		}
	}
	EditDocument(clear ? "親を外す" : "親を付ける",
	             [&](ModelDocument& document)
	             {
		             const auto find = [&document](const std::string& name)
		             {
			             return static_cast<int>(
			                 std::ranges::find(document.nodes, name, &Node::name) -
			                 document.nodes.begin());
		             };
		             bool any = false;
		             for (const std::string& name : names)
		             {
			             any = SetParent(document, find(name), clear ? kNone : find(parent)) || any;
		             }
		             return any;
	             });
	selected_nodes_.clear();
	for (int i = 0; i < static_cast<int>(applied_.nodes.size()); ++i)
	{
		const std::string& name = applied_.nodes[i].name;
		if (name == parent || std::ranges::find(names, name) != names.end())
		{
			selected_nodes_.push_back(i);
			selected_node_ = name == parent ? i : selected_node_;
		}
	}
}

void App::ApplySelectedTransforms()
{
	EditDocument("回転と拡大を形に焼き込む",
	             [&](ModelDocument& document)
	             {
		             bool any = false;
		             for (const int node : selected_nodes_)
		             {
			             any = ApplyNodeTransform(document, node) || any;
		             }
		             return any;
	             });
}

Vec3 App::SelectedPivot() const
{
	const std::vector<Mat4> world = ComputeWorldMatrices(applied_);
	Vec3 sum;
	for (const int node : selected_nodes_)
	{
		const int mesh = MeshOfNode(node);
		const bool skinned = mesh != kNone && !applied_.meshes[mesh].skin.empty();
		sum = sum + (skinned ? bounds_.center() : TransformPoint({}, world[node]));
	}
	return sum * (1.0f / static_cast<float>(std::max<std::size_t>(selected_nodes_.size(), 1)));
}

void App::BeginObjectModal(TransformKind kind)
{
	if (selected_nodes_.empty())
	{
		return;
	}
	// 動いている姿勢ではなく、初期の姿勢を動かす。
	playing_ = false;
	clip_ = kNone;
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	object_modal_.Begin(kind, SelectedPivot(), projection_, mouse.x - view_area_.origin.x,
	                    mouse.y - view_area_.origin.y,
	                    {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}});
	const float size = std::max(Length(bounds_.size()), 1e-3f);
	object_modal_.SetSnapStep(std::pow(10.0f, std::floor(std::log10(size * 0.2f))));
	object_release_ = false;
	duplicating_ = false;
}

void App::UpdateObjectModal()
{
	const ImGuiIO& io = ImGui::GetIO();
	object_modal_.MovePointer(projection_,
	                          {io.MousePos.x - view_area_.origin.x,
	                           io.MousePos.y - view_area_.origin.y, io.KeyCtrl, io.KeyShift});
	constexpr ImGuiKey kAxes[] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
	for (int i = 0; i < 3; ++i)
	{
		if (Pressed(kAxes[i]))
		{
			object_modal_.ToggleAxis(i, io.KeyShift);
		}
	}
	TypeNumber(object_modal_.number());

	// 決めるまでは、DX ライブラリのモデルの行列だけを変える。
	ModelDocument moved;
	moved.nodes = applied_.nodes;
	TransformNodes(moved, selected_nodes_, object_modal_.matrix());
	preview_.SetPose(LocalMatrices(RestPose(moved)), ShapeWeights());

	const bool released = object_release_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
	const bool clicked = !object_release_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool confirmed = released || clicked || Pressed(ImGuiKey_Enter);
	const bool cancelled =
	    ImGui::IsMouseClicked(ImGuiMouseButton_Right) || Pressed(ImGuiKey_Escape);
	if (!confirmed && !cancelled)
	{
		return;
	}
	ignore_click_ = clicked;
	object_modal_.End();
	const bool duplicating = std::exchange(duplicating_, false);
	if (confirmed)
	{
		constexpr const char* kNames[] = {"移動", "回転", "拡大"};
		const Mat4 matrix = object_modal_.matrix();
		EditDocument(duplicating ? "複製" : kNames[static_cast<int>(object_modal_.kind())],
		             [&](ModelDocument& document)
		             {
			             TransformNodes(document, selected_nodes_, matrix);
			             return true;
		             },
		             duplicating);
	}
}

// 画面のモデルの、マウスの下にあるメッシュのノード。
int App::PickNode(float x, float y) const
{
	const int handle = preview_.handle();
	if (handle < 0)
	{
		return kNone;
	}
	const Ray ray = projection_.RayAt(x, y);
	const float reach = viewport_.camera().distance * 20.0f + Length(bounds_.size()) * 20.0f;
	const Vec3 end = ray.origin + ray.direction * reach;
	MV1SetupCollInfo(handle, -1, 8, 8, 8);
	MV1RefreshCollInfo(handle, -1);
	const MV1_COLL_RESULT_POLY hit = MV1CollCheck_Line(
	    handle, -1, VGet(ray.origin.x, ray.origin.y, ray.origin.z), VGet(end.x, end.y, end.z));
	return hit.HitFlag != 0 ? hit.FrameIndex : kNone;
}

void App::HandleObjectInput(bool hovered)
{
	const ImGuiIO& io = ImGui::GetIO();
	const float x = io.MousePos.x - view_area_.origin.x;
	const float y = io.MousePos.y - view_area_.origin.y;
	if (object_modal_.active())
	{
		UpdateObjectModal();
		return;
	}
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && object_handle_)
	{
		const GizmoHandle handle = *object_handle_;
		BeginObjectModal(handle.kind);
		object_release_ = true;
		if (handle.axis >= 0)
		{
			object_modal_.ToggleAxis(handle.axis, handle.plane);
		}
		return;
	}
	if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
	    !std::exchange(ignore_click_, false) && io.MouseDragMaxDistanceSqr[0] < 16.0f)
	{
		// 物理のパネルを見ているときは、剛体を先に選ぶ。
		if (const int body = PickRigidBody(x, y); body != kNone && !io.KeyShift)
		{
			selected_body_ = body;
			selected_joint_ = kNone;
			SelectOnly(applied_.rigid_bodies[body].node);
			return;
		}
		const int node = PickNode(x, y);
		if (io.KeyShift && node != kNone)
		{
			ToggleSelected(node);
		}
		else if (!io.KeyShift)
		{
			SelectOnly(node);
		}
	}
	if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
	    io.MouseDragMaxDistanceSqr[1] < 16.0f)
	{
		ImGui::OpenPopup("##object_menu");
	}
	if (!hovered || io.WantTextInput)
	{
		return;
	}
	const int mods = io.KeyMods & ImGuiMod_Mask_;
	const auto chord = [mods](int wanted, ImGuiKey key) { return mods == wanted && Pressed(key); };
	if (chord(0, ImGuiKey_G))
	{
		BeginObjectModal(TransformKind::kMove);
	}
	else if (chord(0, ImGuiKey_R))
	{
		BeginObjectModal(TransformKind::kRotate);
	}
	else if (chord(0, ImGuiKey_S))
	{
		BeginObjectModal(TransformKind::kScale);
	}
	else if (chord(0, ImGuiKey_X) || chord(0, ImGuiKey_Delete))
	{
		DeleteSelectedNodes(false);
	}
	else if (chord(ImGuiMod_Shift, ImGuiKey_D))
	{
		DuplicateSelectedNodes();
	}
	else if (chord(ImGuiMod_Shift, ImGuiKey_A))
	{
		ImGui::OpenPopup("##add_menu");
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_J))
	{
		JoinSelectedMeshes();
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_P))
	{
		ParentSelected(false);
	}
	else if (chord(ImGuiMod_Alt, ImGuiKey_P))
	{
		ParentSelected(true);
	}
	else if (chord(ImGuiMod_Ctrl, ImGuiKey_A))
	{
		ApplySelectedTransforms();
	}
	else if (chord(0, ImGuiKey_A))
	{
		selected_nodes_.clear();
		for (const Mesh& mesh : applied_.meshes)
		{
			selected_nodes_.push_back(mesh.node);
		}
		selected_node_ = selected_nodes_.empty() ? kNone : selected_nodes_.back();
	}
	else if (chord(ImGuiMod_Alt, ImGuiKey_A))
	{
		SelectOnly(kNone);
	}
}

void App::DrawAddMenu()
{
	for (int i = 0; i < kPrimitiveKindCount; ++i)
	{
		const auto kind = static_cast<PrimitiveKind>(i);
		if (ImGui::MenuItem(PrimitiveName(kind)))
		{
			AddPrimitive(kind);
		}
	}
	ImGui::Separator();
	if (ImGui::MenuItem("骨 (選んだ骨の先に)"))
	{
		AddEmptyNode();
	}
	if (ImGui::MenuItem("ファイルのモデル…"))
	{
		ImportInto();
	}
}

void App::DrawObjectMenu()
{
	const bool any = !selected_nodes_.empty();
	if (ImGui::MenuItem("移動", "G", false, any))
	{
		BeginObjectModal(TransformKind::kMove);
	}
	if (ImGui::MenuItem("回転", "R", false, any))
	{
		BeginObjectModal(TransformKind::kRotate);
	}
	if (ImGui::MenuItem("拡大", "S", false, any))
	{
		BeginObjectModal(TransformKind::kScale);
	}
	ImGui::Separator();
	if (ImGui::MenuItem("複製", "Shift+D", false, any))
	{
		DuplicateSelectedNodes();
	}
	if (ImGui::MenuItem("消す", "X", false, any))
	{
		DeleteSelectedNodes(false);
	}
	if (ImGui::MenuItem("子も一緒に消す", nullptr, false, any))
	{
		DeleteSelectedNodes(true);
	}
	ImGui::Separator();
	if (ImGui::MenuItem("メッシュをまとめる", "Ctrl+J", false, selected_nodes_.size() > 1))
	{
		JoinSelectedMeshes();
	}
	if (ImGui::BeginMenu("形どうしの計算", selected_nodes_.size() > 1))
	{
		ImGui::TextDisabled("最後に選んだものに、ほかの選んだものを");
		if (ImGui::MenuItem("引く"))
		{
			BooleanSelected(BooleanKind::kSubtract);
		}
		if (ImGui::MenuItem("足す"))
		{
			BooleanSelected(BooleanKind::kUnion);
		}
		if (ImGui::MenuItem("重なりだけにする"))
		{
			BooleanSelected(BooleanKind::kIntersect);
		}
		ImGui::EndMenu();
	}
	if (ImGui::MenuItem("最後に選んだものを親にする", "Ctrl+P", false, selected_nodes_.size() > 1))
	{
		ParentSelected(false);
	}
	if (ImGui::MenuItem("親を外す", "Alt+P", false, any))
	{
		ParentSelected(true);
	}
	if (ImGui::MenuItem("回転と拡大を形に焼き込む", "Ctrl+A", false, any))
	{
		ApplySelectedTransforms();
	}
}

void App::DrawObjectPopups()
{
	if (ImGui::BeginPopup("##object_menu"))
	{
		DrawObjectMenu();
		ImGui::EndPopup();
	}
	if (ImGui::BeginPopup("##add_menu"))
	{
		ImGui::TextDisabled("足す");
		DrawAddMenu();
		ImGui::EndPopup();
	}
}

void App::DrawObjectOverlay(bool hovered)
{
	ImDrawList* draw = ImGui::GetWindowDrawList();
	object_handle_.reset();
	if (object_modal_.active())
	{
		DrawAxisLine(draw, view_area_.origin, projection_, object_modal_);
		return;
	}
	if (selected_nodes_.empty() || playing_shown())
	{
		return;
	}
	object_handle_ = DrawGizmo(draw, view_area_.origin, projection_, SelectedPivot(),
	                           {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}, object_gizmo_, hovered);
}

// ビューの上の、モードと道具の並び。
void App::DrawViewHeader()
{
	const std::optional<MeshTool> tool =
	    mesh_editor_.active() ? std::optional(mesh_editor_.tool()) : std::nullopt;
	const bool bones = pose_editor_.active();
	ImGui::SetNextItemWidth(Unit() * 7.5f);
	if (ImGui::BeginCombo("##mode", bones ? kBoneLabels[static_cast<int>(pose_editor_.tool())]
	                                      : ToolLabel(tool)))
	{
		if (ImGui::Selectable("オブジェクト", !tool && !bones))
		{
			LeaveMeshMode();
			LeaveBoneMode();
		}
		for (int i = 0; i < kMeshToolCount; ++i)
		{
			const auto kind = static_cast<MeshTool>(i);
			if (ImGui::Selectable(ToolLabel(kind), tool == kind))
			{
				EnterMeshMode(kind);
			}
		}
		for (const BoneTool kind : {BoneTool::kPose, BoneTool::kRest})
		{
			if (ImGui::Selectable(kBoneLabels[static_cast<int>(kind)],
			                      bones && pose_editor_.tool() == kind))
			{
				EnterBoneMode(kind);
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("モードを変える (Tab:形の編集に出入り  Ctrl+Tab:ポーズ)");
	ImGui::SameLine();
	if (mesh_editor_.active())
	{
		mesh_editor_.DrawToolbar();
		return;
	}
	if (bones)
	{
		pose_editor_.DrawToolbar();
		return;
	}
	if (ImGui::Button("足す…"))
	{
		ImGui::OpenPopup("##add_menu");
	}
	ImGui::SameLine();
	const char* names[] = {"移動", "回転", "拡大"};
	for (int i = 0; i < 3; ++i)
	{
		const auto kind = static_cast<TransformKind>(i);
		ImGui::PushStyleColor(ImGuiCol_Button,
		                      ImGui::GetStyleColorVec4(object_gizmo_ == kind ? ImGuiCol_ButtonActive
		                                                                     : ImGuiCol_Button));
		if (ImGui::Button(names[i]))
		{
			object_gizmo_ = kind;
		}
		ImGui::PopStyleColor();
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	ImGui::NewLine();
}

void App::DrawLastPrimitive()
{
	if (!last_primitive_ || last_primitive_->revision != session_.revision() ||
	    mesh_editor_.active() || pose_editor_.active() || object_modal_.active())
	{
		return;
	}
	const float margin = Unit() * 0.6f;
	ImGui::SetNextWindowPos(
	    {view_area_.origin.x + margin, view_area_.origin.y + view_area_.size.y - margin},
	    ImGuiCond_Always, {0.0f, 1.0f});
	ImGui::SetNextWindowBgAlpha(0.92f);
	constexpr ImGuiWindowFlags kFlags =
	    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
	    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking |
	    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
	if (ImGui::Begin("##last_primitive", nullptr, kFlags))
	{
		PrimitiveOptions& options = last_primitive_->options;
		const PrimitiveKind kind = options.kind;
		ImGui::TextUnformatted(last_primitive_->name.c_str());
		ImGui::Separator();
		ImGui::PushItemWidth(Unit() * 8.0f);
		bool changed = ImGui::DragFloat("幅", &options.size, 1.0f, 0.001f, 1e6f, "%.4g");
		const bool tall = kind == PrimitiveKind::kCylinder || kind == PrimitiveKind::kCone ||
		                  kind == PrimitiveKind::kCapsule;
		if (tall)
		{
			changed = ImGui::DragFloat("高さ", &options.height, 1.0f, 0.001f, 1e6f, "%.4g") || changed;
		}
		if (kind == PrimitiveKind::kCone)
		{
			changed = ImGui::DragFloat("上の幅", &options.top, 1.0f, 0.0f, 1e6f, "%.4g") || changed;
		}
		if (kind == PrimitiveKind::kTorus)
		{
			changed = ImGui::DragFloat("管の太さ", &options.tube, 1.0f, 0.001f, 1e6f, "%.4g") || changed;
		}
		const bool flat = kind == PrimitiveKind::kPlane || kind == PrimitiveKind::kCube;
		if (!flat && kind != PrimitiveKind::kIcoSphere)
		{
			changed = ImGui::SliderInt("まわりの分け方", &options.segments, 3, 128) || changed;
		}
		if (!flat && kind != PrimitiveKind::kCylinder && kind != PrimitiveKind::kCone &&
		    kind != PrimitiveKind::kCircle)
		{
			const bool ico = kind == PrimitiveKind::kIcoSphere;
			changed = ImGui::SliderInt(ico ? "細かさ" : "縦の分け方", &options.rings, ico ? 0 : 1,
			                           ico ? 5 : 64) ||
			          changed;
		}
		ImGui::PopItemWidth();
		if (changed)
		{
			const LastPrimitive last = *last_primitive_;
			session_.Undo();
			RunObjectOperator(last.name, last.options, last.run);
			if (!applied_.meshes.empty())
			{
				SelectOnly(applied_.meshes.back().node);
			}
		}
	}
	ImGui::End();
}

void App::DrawUvWindow()
{
	const bool uv_tool =
	    mesh_editor_.tool() == MeshTool::kEdit || mesh_editor_.tool() == MeshTool::kTexturePaint;
	if (!mesh_editor_.active() || !uv_tool || !mesh_editor_.uv_open())
	{
		return;
	}
	const ImGuiWindow* view = ImGui::FindWindowByName(kViewWindow);
	if (view != nullptr && view->DockNode != nullptr &&
	    ImGui::FindWindowSettingsByID(ImHashStr(kUvWindow)) == nullptr &&
	    ImGui::FindWindowByName(kUvWindow) == nullptr)
	{
		// 初めて出すときは、ビューの右半分に置く。
		const ImGuiID right =
		    ImGui::DockBuilderSplitNode(view->DockNode->ID, ImGuiDir_Right, 0.5f, nullptr, nullptr);
		ImGui::DockBuilderDockWindow(kUvWindow, right);
		ImGui::DockBuilderFinish(ImGui::GetID("dock"));
	}
	bool open = true;
	if (ImGui::Begin(kUvWindow, &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
	{
		mesh_editor_.DrawUvView(applied_, preview_.images());
	}
	ImGui::End();
	mesh_editor_.SetUvOpen(open);
}

void App::DrawWeightTools(int mesh)
{
	std::vector<int> sources;
	for (int i = 0; i < static_cast<int>(applied_.meshes.size()); ++i)
	{
		if (i != mesh && !applied_.meshes[i].skin.empty())
		{
			sources.push_back(i);
		}
	}
	const bool skinned = !applied_.meshes[mesh].skin.empty();
	if (!skinned && sources.empty())
	{
		return;
	}
	ImGui::SeparatorText("ウェイト");
	// 押したらパネルを描き終えてからする (モデルを作り直すので)。
	std::function<void()> action;
	ImGui::BeginDisabled(!skinned);
	for (const bool positive : {true, false})
	{
		if (ImGui::Button(positive ? "左右に写す (+X → −X)" : "(−X → +X)"))
		{
			action = [this, mesh, positive]
			{
				if (!EditDocument("ウェイトを左右に写す", [&](ModelDocument& document)
				                  { return MirrorWeights(document, mesh, positive); }))
				{
					Notify(MessageKind::kWarning, "写せる頂点がありませんでした");
				}
			};
		}
		ImGui::SetItemTooltip("反対側の同じ位置の頂点に、左右を入れかえた骨のウェイトを写す");
		if (positive)
		{
			ImGui::SameLine();
		}
	}
	ImGui::EndDisabled();
	if (!sources.empty())
	{
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##transfer", "ほかのメッシュから写す…"))
		{
			for (const int source : sources)
			{
				ImGui::PushID(source);
				if (ImGui::Selectable(applied_.meshes[source].name.c_str()))
				{
					action = [this, mesh, source]
					{
						EditDocument("ウェイトを写す", [&](ModelDocument& document)
						             { return TransferWeights(document, source, mesh); });
					};
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::SetItemTooltip("近い所の頂点のウェイトを写す。服を体に合わせるときに使います");
	}
	if (action)
	{
		action();
	}
}

// 選んだものの、名前と位置・回転・大きさ。
void App::DrawObjectPanel()
{
	if (!ImGui::Begin(kEditWindow) || !session_.is_open())
	{
		ImGui::End();
		return;
	}
	if (pose_editor_.active())
	{
		pose_editor_.DrawSidePanel(BoneScene());
		ImGui::End();
		return;
	}
	if (mesh_editor_.active())
	{
		mesh_editor_.DrawSidePanel(applied_);
		if (mesh_editor_.tool() == MeshTool::kEdit)
		{
			ImGui::SeparatorText("メッシュ");
			if (ImGui::Button("選んだ面を別のメッシュに分ける"))
			{
				SeparateSelection();
			}
		}
		ImGui::End();
		return;
	}
	if (selected_node_ == kNone)
	{
		ImGui::TextDisabled("ビューか左の一覧で選ぶと、ここで直せます");
		ImGui::End();
		return;
	}
	if (panel_node_ != selected_node_ || panel_revision_ != session_.revision())
	{
		panel_node_ = selected_node_;
		panel_revision_ = session_.revision();
		panel_edit_ = applied_.nodes[selected_node_];
		panel_angles_ = EulerDegrees(panel_edit_.rotation);
	}
	bool done = false;
	ImGui::SeparatorText("名前");
	ImGui::SetNextItemWidth(-1);
	ImGui::InputText("##name", &panel_edit_.name);
	done = ImGui::IsItemDeactivatedAfterEdit() || done;
	ImGui::SeparatorText("変形 (親から見て)");
	const float speed = std::max(Length(bounds_.size()) * 0.002f, 1e-4f);
	const auto row = [&done](const char* label, float* value, float step, const char* format)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::SameLine(Unit() * 4.0f);
		ImGui::SetNextItemWidth(-1);
		ImGui::PushID(label);
		ImGui::DragFloat3("##value", value, step, 0, 0, format);
		done = ImGui::IsItemDeactivatedAfterEdit() || done;
		ImGui::PopID();
	};
	row("位置", &panel_edit_.translation.x, speed, "%.4g");
	row("回転", &panel_angles_.x, 1.0f, "%.4g");
	row("大きさ", &panel_edit_.scale.x, 0.01f, "%.4g");
	if (ImGui::Checkbox("表示する", &panel_edit_.visible))
	{
		done = true;
	}
	if (done)
	{
		Node edited = panel_edit_;
		edited.rotation = Normalize(FromEulerDegrees(panel_angles_));
		const int node = selected_node_;
		EditDocument("値を入れる",
		             [&](ModelDocument& document)
		             {
			             Node& target = document.nodes[node];
			             const std::string name = edited.name.empty() ? target.name : edited.name;
			             edited.name = name == target.name ? name : UniqueNodeName(document, name);
			             edited.parent = target.parent;
			             const bool changed = !(target == edited);
			             target = edited;
			             return changed;
		             });
	}

	const int mesh = MeshOfNode(selected_node_);
	if (mesh != kNone)
	{
		const Mesh& shown = applied_.meshes[mesh];
		ImGui::SeparatorText("メッシュ");
		ImGui::Text("三角形 %zu   頂点 %zu   骨 %zu", shown.triangle_count(), shown.positions.size(),
		            shown.skin.size());
		if (ImGui::Button("形を編集する (Tab)"))
		{
			EnterMeshMode(MeshTool::kEdit);
		}
		DrawWeightTools(mesh);
		DrawShapePanel(mesh);
	}
	ImGui::End();
}

}  // namespace dxe
