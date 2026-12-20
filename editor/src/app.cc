#include "app.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "DxLib.h"
#include "dxe/keys.h"
#include "dxe/project_file.h"
#include "dxe/text.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"
#include "platform.h"
#include "window_names.h"

namespace dxe
{

namespace
{

constexpr const char* kVersion = DXE_VERSION;
constexpr const char* kDiscardPopup = "保存していない直しがあります";
constexpr double kToastSeconds = 5.0;
constexpr const char* kCameraItem = "camera";

const std::vector<FileFilter> kModelFilters = {
    {L"モデルとプロジェクト (FBX・glTF・GLB・MV1・DXE)", L"*.fbx;*.gltf;*.glb;*.mv1;*.dxe"},
    {L"すべてのファイル", L"*.*"},
};

std::filesystem::file_time_type TimeOf(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::last_write_time(path, error);
}

// 色などのマテリアルの値だけが違うか。画像の差しかえは含まない。
// クリップのほかは、まったく同じか。
bool SameExceptClips(const ModelDocument& a, const ModelDocument& b)
{
	return a.source == b.source && a.nodes == b.nodes && a.meshes == b.meshes &&
	       a.materials == b.materials && a.textures == b.textures &&
	       a.rigid_bodies == b.rigid_bodies && a.joints == b.joints;
}

bool OnlyMaterialValuesDiffer(Recipe a, Recipe b)
{
	for (Recipe* recipe : {&a, &b})
	{
		for (auto& [key, edit] : recipe->materials)
		{
			const auto textures = edit.textures;
			edit = {};
			edit.textures = textures;
		}
		std::erase_if(recipe->materials, [](const auto& item) { return item.second.empty(); });
		recipe->clear_emissive = false;
		recipe->fill_ambient = false;
		// 書き出すときにだけ使う設定は、見た目に関係ない。
		recipe->save = {};
		recipe->output.clear();
		recipe->texture_folder.clear();
	}
	return a == b;
}

}  // namespace

App::App(const std::filesystem::path& settings_folder)
    : settings_folder_(settings_folder),
      settings_(settings_folder.empty() ? Settings() : LoadSettings(settings_folder)),
      gui_(settings_folder)
{
}

App::~App()
{
	if (!settings_folder_.empty())
	{
		SaveSettings(settings_, settings_folder_);
	}
}

void App::Notify(MessageKind kind, std::string text)
{
	messages_.push_back({kind, std::move(text), ImGui::GetTime()});
	if (messages_.size() > 100)
	{
		messages_.erase(messages_.begin());
	}
}

void App::Open(const std::filesystem::path& path,
               const std::filesystem::path& recipe_file,
               float source_scale)
{
	if (!IsOpenable(path) && !IsProject(path))
	{
		Notify(MessageKind::kError, "開けない形式です: " + PathToUtf8(path.filename()));
		return;
	}
	const auto opened = session_.Open(path, recipe_file, source_scale);
	if (opened)
	{
		mesh_editor_.End();
		pose_editor_.End();
		timeline_ = {};
		shape_weights_.clear();
		last_primitive_.reset();
	}
	if (!opened)
	{
		Notify(MessageKind::kError, opened.error());
		return;
	}
	const std::filesystem::path& source = session_.original().source;
	settings_.AddRecentFile(source);
	source_time_ = TimeOf(source);
	ResetView();
	Rebuild();
	FrameModel();
	Notify(MessageKind::kInfo, "開きました: " + PathToUtf8(source.filename()));
}

void App::FrameModel()
{
	viewport_.camera().Frame(bounds_);
	framed_size_ = Length(bounds_.size());
}

void App::ResetView()
{
	SelectOnly(kNone);
	selected_material_ = 0;
	selected_body_ = kNone;
	selected_joint_ = kNone;
	clip_ = session_.original().clips.empty() ? kNone : 0;
	time_ = 0.0f;
	viewport_.camera() = {};
}

void App::Play(int clip, float time, bool playing)
{
	clip_ = clip >= 0 && clip < static_cast<int>(applied_.clips.size()) ? clip : kNone;
	time_ = time;
	playing_ = playing;
}

void App::EditFirstMesh(MeshTool tool)
{
	if (!applied_.meshes.empty())
	{
		SelectOnly(applied_.meshes[0].node);
		EnterMeshMode(tool);
	}
}

void App::FindIssues()
{
	issues_ = Diagnose(applied_);
	// 骨の数は直しをかけると減っているので、元のモデルで調べたものを出す。
	for (Issue& issue : Diagnose(session_.original()))
	{
		if (issue.kind == IssueKind::kTooManyBones)
		{
			issues_.push_back(std::move(issue));
		}
	}
}

// 直しをかけ直して、画面のモデルを作り直す。
void App::Rebuild()
{
	needs_rebuild_ = false;
	AppliedRecipe applied = session_.Apply();
	const bool only_clips = preview_.has_model() && session_.recipe() == previewed_ &&
	                        SameExceptClips(applied.document, applied_);
	previewed_ = session_.recipe();
	applied_ = std::move(applied.document);
	apply_warnings_ = std::move(applied.warnings);
	FindIssues();
	bounds_ = ComputeBounds(applied_);
	// 100 倍にしたときなど、モデルの中に入ったり、小さすぎて見えなくなったりするなら合わせ直す。
	const float ratio = framed_size_ > 0.0f ? Length(bounds_.size()) / framed_size_ : 1.0f;
	if (ratio > 3.0f || ratio < 1.0f / 3.0f)
	{
		FrameModel();
	}
	if (clip_ >= static_cast<int>(applied_.clips.size()))
	{
		clip_ = applied_.clips.empty() ? kNone : 0;
		time_ = 0.0f;
	}
	timeline_.CheckSelection(applied_, clip_);
	if (only_clips)
	{
		// 組み直すのは重いので、続けて編集している間は、動きを自分で計算して見せる。
		preview_stale_ = true;
		refresh_at_ = ImGui::GetTime() + 1.0;
		return;
	}
	RefreshPreview();
}

void App::RefreshPreview()
{
	preview_stale_ = false;
	const auto built = preview_.Build(applied_, session_.recipe());
	if (!built)
	{
		preview_.Clear();
		Notify(MessageKind::kError, built.error());
	}
}

void App::CommitEdits()
{
	if (!session_.is_open())
	{
		return;
	}
	if (session_.recipe() != previewed_)
	{
		if (OnlyMaterialValuesDiffer(session_.recipe(), previewed_))
		{
			previewed_ = session_.recipe();
			const ModelDocument light = session_.ApplyMaterialsOnly();
			applied_.materials = light.materials;
			preview_.UpdateMaterials(applied_.materials);
			FindIssues();
		}
		else
		{
			previewed_ = session_.recipe();
			needs_rebuild_ = true;
		}
	}
	// つまみを動かしたり文字を打ったりしている間は待って、終わったら作り直す。
	if (!ImGui::IsAnyItemActive())
	{
		session_.Commit();
		if (needs_rebuild_)
		{
			Rebuild();
		}
	}
}

// ほかのソフトでモデルを作り直したら、直しをかけたまま読み直す。
void App::CheckSourceFile()
{
	if (!session_.is_open() || session_.is_edited() || !settings_.reload_when_changed ||
	    ImGui::GetTime() < next_file_check_)
	{
		return;
	}
	next_file_check_ = ImGui::GetTime() + 1.0;
	const auto time = TimeOf(session_.original().source);
	if (time == source_time_ || time == std::filesystem::file_time_type::min())
	{
		return;
	}
	// 書いている途中なら失敗するので、次の回にもう一度試す。
	if (session_.Reload())
	{
		source_time_ = time;
		Rebuild();
		Notify(MessageKind::kInfo, "モデルが更新されたので、直しをかけたまま読み直しました");
	}
}

void App::AskOpen()
{
	const auto folder = session_.is_open() ? session_.original().source.parent_path()
	                    : settings_.recent_files.empty()
	                        ? std::filesystem::path()
	                        : settings_.recent_files.front().parent_path();
	const auto path = AskOpenFile(kModelFilters, folder);
	if (path)
	{
		ConfirmDiscard(*path);
	}
}

void App::AskOutput()
{
	const std::filesystem::path suggested =
	    session_.output_path().empty() ? L"untitled.mv1" : session_.output_path();
	const auto path = AskSaveFile({{L"DX ライブラリのモデル", L"*.mv1"}}, suggested);
	if (path)
	{
		session_.recipe().output = RelativeRecipePath(*path, session_.recipe_directory());
	}
}

Result<void> App::SaveProject(const std::filesystem::path& path)
{
	CommitMeshEdit();
	const auto saved = session_.SaveProjectAs(path);
	if (saved)
	{
		Rebuild();
	}
	return saved;
}

void App::SaveAs()
{
	CommitMeshEdit();
	std::filesystem::path suggested = session_.project_path();
	if (suggested.empty())
	{
		suggested = session_.original().source;
		suggested = suggested.empty() ? std::filesystem::path(L"untitled.dxe")
		                              : suggested.replace_extension(".dxe");
	}
	const auto path = AskSaveFile({{L"DxLibEditor のプロジェクト", L"*.dxe"}}, suggested);
	if (!path)
	{
		return;
	}
	const auto saved = SaveProject(*path);
	if (!saved)
	{
		Notify(MessageKind::kError, saved.error());
		return;
	}
	settings_.AddRecentFile(*path);
	Notify(MessageKind::kInfo, "保存しました: " + PathToUtf8(path->filename()));
}

void App::Undo()
{
	if (mesh_editor_.active() && mesh_editor_.CanUndo())
	{
		mesh_editor_.Undo();
		return;
	}
	mesh_editor_.End();
	if (pose_editor_.is_busy() || timeline_.is_busy())
	{
		return;
	}
	if (session_.Undo())
	{
		Rebuild();
		CheckSelection();
	}
}

void App::Redo()
{
	if (mesh_editor_.active())
	{
		mesh_editor_.Redo();
		return;
	}
	if (session_.Redo())
	{
		Rebuild();
		CheckSelection();
	}
}

void App::Save()
{
	CommitMeshEdit();
	if (session_.is_edited() && session_.project_path().empty())
	{
		SaveAs();
		return;
	}
	const auto saved = session_.Save();
	if (saved)
	{
		const auto& path =
		    session_.is_edited() ? session_.project_path() : session_.recipe_path();
		Notify(MessageKind::kInfo, "保存しました: " + PathToUtf8(path.filename()));
	}
	else
	{
		Notify(MessageKind::kError, saved.error());
	}
}

void App::Export()
{
	CommitMeshEdit();
	session_.Commit();
	if (session_.output_path().empty())
	{
		AskOutput();
		if (session_.output_path().empty())
		{
			return;
		}
	}
	const auto report = session_.Export();
	if (!report)
	{
		Notify(MessageKind::kError, report.error());
		return;
	}
	char size[32];
	std::snprintf(size, sizeof(size), "%.1f KB", static_cast<double>(report->size) / 1024.0);
	std::string text = "書き出しました: " + PathToUtf8(report->path) + " (" + size;
	if (report->copied_textures > 0)
	{
		text += "、画像 " + std::to_string(report->copied_textures) + " 枚";
	}
	Notify(MessageKind::kInfo, text + ")");
	for (const std::string& warning : report->warnings)
	{
		Notify(MessageKind::kWarning, warning);
	}
}

void App::RequestClose()
{
	close_requested_ = true;
	ConfirmDiscard({});
}

void App::ConfirmDiscard(std::filesystem::path open_next)
{
	CommitMeshEdit();
	open_next_ = std::move(open_next);
	if (session_.has_unsaved_changes())
	{
		open_discard_popup_ = true;
		return;
	}
	if (close_requested_)
	{
		quit_ = true;
	}
	else
	{
		OpenNext();
	}
}

// open_next_ が空なら、新しく作る。
void App::OpenNext()
{
	if (open_next_.empty())
	{
		NewProject();
	}
	else
	{
		Open(open_next_);
	}
}

void App::DrawDiscardPopup()
{
	if (open_discard_popup_)
	{
		ImGui::OpenPopup(kDiscardPopup);
		open_discard_popup_ = false;
	}
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
	                        {0.5f, 0.5f});
	if (!ImGui::BeginPopupModal(kDiscardPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}
	const std::string target =
	    !session_.is_edited()             ? PathToUtf8(session_.recipe_path().filename())
	    : session_.project_path().empty() ? "プロジェクト"
	                                      : PathToUtf8(session_.project_path().filename());
	ImGui::Text("%s に保存しますか？", target.c_str());
	ImGui::Spacing();
	const auto proceed = [this]
	{
		ImGui::CloseCurrentPopup();
		if (close_requested_)
		{
			quit_ = true;
		}
		else
		{
			OpenNext();
		}
	};
	if (ImGui::Button("保存する"))
	{
		Save();
		if (!session_.has_unsaved_changes())
		{
			proceed();
		}
	}
	ImGui::SameLine();
	if (ImGui::Button("保存しない"))
	{
		proceed();
	}
	ImGui::SameLine();
	if (ImGui::Button("やめる") || ImGui::IsKeyPressed(ImGuiKey_Escape))
	{
		close_requested_ = false;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}

void App::HandleShortcuts()
{
	constexpr ImGuiInputFlags kGlobal = ImGuiInputFlags_RouteGlobal;
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, kGlobal))
	{
		AskOpen();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, kGlobal))
	{
		ConfirmDiscard({});
	}
	if (!session_.is_open())
	{
		return;
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, kGlobal))
	{
		SaveAs();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, kGlobal))
	{
		Save();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_E, kGlobal))
	{
		Export();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, kGlobal | ImGuiInputFlags_Repeat))
	{
		Undo();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, kGlobal | ImGuiInputFlags_Repeat) ||
	    ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z,
	                    kGlobal | ImGuiInputFlags_Repeat))
	{
		Redo();
	}
	if (ImGui::GetIO().WantTextInput)
	{
		return;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && ImGui::GetIO().KeyMods == 0)
	{
		if (mesh_editor_.active())
		{
			LeaveMeshMode();
		}
		else if (pose_editor_.active())
		{
			LeaveBoneMode();
		}
		else
		{
			EnterMeshMode(MeshTool::kEdit);
		}
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && ImGui::GetIO().KeyMods == ImGuiMod_Ctrl)
	{
		EnterBoneMode(BoneTool::kPose);
	}
	HandleViewKeys();
	if (!mesh_editor_.active() && ImGui::Shortcut(ImGuiKey_F, kGlobal))
	{
		FrameModel();
	}
	if (!mesh_editor_.active() && ImGui::Shortcut(ImGuiKey_Space, kGlobal))
	{
		playing_ = !playing_;
	}
}

// テンキーで視点を変える。Blender と同じ。
void App::HandleViewKeys()
{
	const ImGuiIO& io = ImGui::GetIO();
	if (object_modal_.active() || mesh_editor_.is_busy() || pose_editor_.is_busy())
	{
		return;
	}
	OrbitCamera& camera = viewport_.camera();
	constexpr float kQuarter = 1.5707963f;
	const float flip = io.KeyCtrl ? 1.0f : 0.0f;
	const auto look = [&camera](float yaw, float pitch)
	{
		camera.yaw = yaw;
		camera.pitch = pitch;
	};
	if (ImGui::IsKeyPressed(ImGuiKey_Keypad1, false))
	{
		look(flip * kQuarter * 2.0f, 0.0f);
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Keypad3, false))
	{
		look(kQuarter - flip * kQuarter * 2.0f, 0.0f);
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Keypad7, false))
	{
		look(0.0f, (kQuarter - 0.001f) * (1.0f - flip * 2.0f));
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Keypad5, false))
	{
		camera.orthographic = !camera.orthographic;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal, false))
	{
		if (mesh_editor_.active())
		{
			camera.Frame(mesh_editor_.SelectedBounds());
		}
		else
		{
			FrameModel();
		}
	}
}

void App::DrawMenuBar()
{
	if (!ImGui::BeginMainMenuBar())
	{
		return;
	}
	const bool open = session_.is_open();
	if (ImGui::BeginMenu("ファイル"))
	{
		if (ImGui::MenuItem("新しく作る", "Ctrl+N"))
		{
			ConfirmDiscard({});
		}
		if (ImGui::MenuItem("開く…", "Ctrl+O"))
		{
			AskOpen();
		}
		if (ImGui::BeginMenu("最近のファイル", !settings_.recent_files.empty()))
		{
			std::filesystem::path chosen;
			for (const auto& path : settings_.recent_files)
			{
				if (ImGui::MenuItem(PathToUtf8(path).c_str()))
				{
					chosen = path;
				}
			}
			if (!chosen.empty())
			{
				ConfirmDiscard(chosen);
			}
			ImGui::EndMenu();
		}
		if (ImGui::MenuItem("別のモデルから動きを移す…", nullptr, false, open))
		{
			ImportMotion();
		}
		ImGui::Separator();
		if (ImGui::MenuItem(session_.is_edited() ? "プロジェクトを保存" : "直しを保存", "Ctrl+S", false, open))
		{
			Save();
		}
		if (ImGui::MenuItem("名前を付けてプロジェクトを保存…", "Ctrl+Shift+S", false, open))
		{
			SaveAs();
		}
		if (ImGui::MenuItem(".mv1 に書き出す", "Ctrl+E", false, open))
		{
			Export();
		}
		if (ImGui::MenuItem("書き出し先を決める…", nullptr, false, open))
		{
			AskOutput();
		}
		ImGui::Separator();
		if (ImGui::MenuItem("終わる", "Alt+F4"))
		{
			RequestClose();
		}
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("編集"))
	{
		const bool in_mesh = mesh_editor_.active();
		const std::string undo = in_mesh ? mesh_editor_.undo_name() : session_.undo_name();
		const std::string redo = in_mesh ? mesh_editor_.redo_name() : session_.redo_name();
		const auto label = [](const char* text, const std::string& name)
		{ return name.empty() ? std::string(text) : std::string(text) + ": " + name; };
		if (ImGui::MenuItem(label("元に戻す", undo).c_str(), "Ctrl+Z", false,
		                    open && (in_mesh || session_.CanUndo())))
		{
			Undo();
		}
		if (ImGui::MenuItem(label("やり直す", redo).c_str(), "Ctrl+Y", false,
		                    open && (in_mesh ? mesh_editor_.CanRedo() : session_.CanRedo())))
		{
			Redo();
		}
		ImGui::Separator();
		if (ImGui::MenuItem("直しを全部消す", nullptr, false,
		                    open && session_.recipe() != Recipe{}))
		{
			session_.recipe() = {};
		}
		ImGui::EndMenu();
	}
	if (open && mesh_editor_.active())
	{
		mesh_editor_.DrawMenus();
	}
	else if (open && pose_editor_.active())
	{
		pose_editor_.DrawMenus(BoneScene());
	}
	else if (open)
	{
		if (ImGui::BeginMenu("足す"))
		{
			DrawAddMenu();
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("オブジェクト"))
		{
			DrawObjectMenu();
			ImGui::EndMenu();
		}
	}
	if (ImGui::BeginMenu("表示"))
	{
		ImGui::MenuItem("平行投影", "テンキー 5", &viewport_.camera().orthographic);
		if (ImGui::MenuItem("全体が見える位置にする", "F", false, open))
		{
			FrameModel();
		}
		ImGui::Separator();
		ImGui::MenuItem("骨", nullptr, &settings_.show_skeleton);
		ImGui::MenuItem("ワイヤーフレーム", nullptr, &settings_.show_wireframe);
		ImGui::MenuItem("格子", nullptr, &settings_.show_grid);
		ImGui::MenuItem("身長 160 の目安", nullptr, &settings_.show_human_scale);
		ImGui::MenuItem("カメラの向きから照らす", nullptr, &settings_.light_from_camera);
		ImGui::Separator();
		ImGui::MenuItem("モデルが更新されたら読み直す", nullptr, &settings_.reload_when_changed);
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("ヘルプ"))
	{
		ImGui::TextDisabled("DxLibEditor %s", kVersion);
		ImGui::TextDisabled("DX ライブラリの公式のツールではありません");
		ImGui::EndMenu();
	}
	if (open)
	{
		const std::string title =
		    DocumentName() +
		    (session_.has_unsaved_changes() || mesh_editor_.has_changes() ? " *" : "");
		ImGui::SameLine(0.0f, ImGui::GetFontSize() * 2.0f);
		ImGui::TextDisabled("%s", title.c_str());
	}
	ImGui::EndMainMenuBar();

	const std::wstring window_title =
	    open ? Utf8ToWide(DocumentName()) + L" - DxLibEditor" : L"DxLibEditor";
	if (window_title != window_title_)
	{
		window_title_ = window_title;
		SetMainWindowText(window_title_.c_str());
	}
}

void App::DrawDockSpace()
{
	const ImGuiID dock = ImGui::GetID("dock");
	if (ImGui::DockBuilderGetNode(dock) == nullptr)
	{
		const ImVec2 size = ImGui::GetMainViewport()->WorkSize;
		ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dock, size);
		ImGuiID center = dock;
		const ImGuiID left =
		    ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.19f, nullptr, &center);
		const ImGuiID right =
		    ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.34f, nullptr, &center);
		const ImGuiID bottom =
		    ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.3f, nullptr, &center);
		ImGui::DockBuilderDockWindow(kOutlineWindow, left);
		ImGui::DockBuilderDockWindow(kViewWindow, center);
		ImGui::DockBuilderDockWindow(kTimelineWindow, bottom);
		ImGui::DockBuilderDockWindow(kIssueWindow, bottom);
		for (const char* name : {kEditWindow, kWholeWindow, kMaterialWindow, kTextureWindow,
		                         kClipWindow, kPhysicsWindow, kExportWindow})
		{
			ImGui::DockBuilderDockWindow(name, right);
		}
		ImGui::DockBuilderGetNode(center)->LocalFlags |= ImGuiDockNodeFlags_AutoHideTabBar;
		ImGui::DockBuilderFinish(dock);
	}
	ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport());
}

// 編集しているファイルの名前。
std::string App::DocumentName() const
{
	if (!session_.is_edited())
	{
		return PathToUtf8(session_.original().source.filename());
	}
	return session_.project_path().empty() ? session_.original().name + " (未保存のプロジェクト)"
	                                       : PathToUtf8(session_.project_path().filename());
}

void App::HandleCamera(const ImVec2& size, bool use_wheel)
{
	// 絵の上で始めたドラッグだけを受け取る。操作は Blender と同じ。右ドラッグでも回せる。
	ImGui::InvisibleButton(kCameraItem, size,
	                       ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
	                           ImGuiButtonFlags_MouseButtonMiddle);
	const ImGuiIO& io = ImGui::GetIO();
	OrbitCamera& camera = viewport_.camera();
	if (ImGui::IsItemActive() && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
	{
		const bool middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
		const bool right = ImGui::IsMouseDown(ImGuiMouseButton_Right);
		if ((middle || right) && io.KeyShift)
		{
			camera.Pan(io.MouseDelta.x, io.MouseDelta.y, size.y);
		}
		else if ((middle || right) && io.KeyCtrl)
		{
			camera.Zoom(-io.MouseDelta.y * 0.05f);
		}
		else if (middle || right)
		{
			camera.Rotate(io.MouseDelta.x, io.MouseDelta.y);
		}
	}
	if (use_wheel && ImGui::IsItemHovered() && io.MouseWheel != 0.0f)
	{
		camera.Zoom(io.MouseWheel);
	}
}

void App::DrawOverlay(const ImVec2& origin, const ImVec2& size)
{
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const float margin = ImGui::GetFontSize() * 0.6f;
	if (!session_.is_open())
	{
		const char* lines[] = {"FBX・glTF・GLB・MV1 を、ここにドラッグして開く",
		                       "または Ctrl+O で開く、Ctrl+N で新しく作る"};
		float y = origin.y + size.y * 0.45f;
		for (const char* line : lines)
		{
			const ImVec2 text = ImGui::CalcTextSize(line);
			draw->AddText({origin.x + (size.x - text.x) * 0.5f, y},
			              ImGui::GetColorU32(ImGuiCol_TextDisabled), line);
			y += text.y * 1.6f;
		}
		return;
	}
	if (!mesh_editor_.active())
	{
		const std::string text =
		    std::format("三角形 {}\n頂点 {}\n骨 {}\n大きさ {}", applied_.triangle_count(),
		                applied_.vertex_count(), applied_.nodes.size(), FormatSize(bounds_.size()));
		draw->AddText({origin.x + margin, origin.y + margin}, IM_COL32(200, 202, 208, 220),
		              text.c_str());
	}
	else if (mesh_editor_.shape() != kNone)
	{
		const std::string text =
		    "シェイプ「" + mesh_editor_.mesh().shape_names[mesh_editor_.shape()] + "」を直しています";
		draw->AddText({origin.x + margin, origin.y + margin}, IM_COL32(250, 190, 90, 255),
		              text.c_str());
	}
	const std::string status =
	    mesh_editor_.active()    ? mesh_editor_.StatusText()
	    : pose_editor_.active()  ? pose_editor_.StatusText()
	    : object_modal_.active() ? object_modal_.Describe() +
	                                   "    X・Y・Z:軸  数字:値  クリック:決める  右クリック:やめる"
	                             : std::string();
	if (!status.empty())
	{
		const ImVec2 area = ImGui::CalcTextSize(status.c_str());
		const ImVec2 at(origin.x + (size.x - area.x) * 0.5f, origin.y + size.y - area.y - margin);
		draw->AddRectFilled({at.x - margin, at.y - margin * 0.4f},
		                    {at.x + area.x + margin, at.y + area.y + margin * 0.4f},
		                    IM_COL32(20, 20, 23, 210), margin * 0.5f);
		draw->AddText(at, IM_COL32(215, 217, 223, 255), status.c_str());
	}
}

void App::DrawViewport()
{
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	const bool visible = ImGui::Begin(
	    kViewWindow, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar();
	if (visible)
	{
		if (session_.is_open())
		{
			const ImVec2 padding = ImGui::GetStyle().WindowPadding;
			ImGui::SetCursorPos({padding.x, ImGui::GetCursorPosY() + padding.y * 0.5f});
			DrawViewHeader();
		}
		ImVec2 size = ImGui::GetContentRegionAvail();
		const bool has_clips = !applied_.clips.empty() && !mesh_editor_.active();
		if (has_clips)
		{
			size.y -= ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
		}
		if (size.x >= 8.0f && size.y >= 8.0f)
		{
			const ImVec2 origin = ImGui::GetCursorScreenPos();
			view_area_ = {origin, size, false};
			projection_ = viewport_.camera().MakeProjection(size.x, size.y);
			// 前のフレームの形で、今のフレームの入力を受け取る。
			// ボタンを押している間は、カメラ用の部品がマウスをつかんでいる。
			const ImGuiID active = ImGui::GetActiveID();
			const bool free = active == 0 || active == ImGui::GetID(kCameraItem);
			view_area_.hovered = free &&
			                     ImGui::IsWindowHovered(
			                         ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
			                     ImGui::IsMouseHoveringRect(
			                         origin, {origin.x + size.x, origin.y + size.y});
			bool use_wheel = true;
			if (mesh_editor_.active())
			{
				use_wheel = !mesh_editor_.HandleInput(view_area_, projection_);
				const std::string message = mesh_editor_.TakeMessage();
				if (!message.empty())
				{
					Notify(MessageKind::kWarning, message);
				}
			}
			else if (session_.is_open() && pose_editor_.active())
			{
				use_wheel = !pose_editor_.HandleInput(view_area_, projection_, BoneScene());
			}
			else if (session_.is_open())
			{
				HandleObjectInput(view_area_.hovered);
			}
			HandleCamera(size, use_wheel);
			projection_ = viewport_.camera().MakeProjection(size.x, size.y);
			Settings shown = settings_;
			Viewport::Scene scene{preview_.handle(), bounds_, selected_node_, &shown};
			if (pose_editor_.active())
			{
				// 骨は、つかめる形で上に描く。
				shown.show_skeleton = false;
				scene.selected_node = kNone;
			}
			if (mesh_editor_.active())
			{
				scene.hidden_node = applied_.meshes[mesh_editor_.mesh_index()].node;
				scene.draw_more = [this] { mesh_editor_.Draw3D(applied_, preview_.images()); };
			}
			ID3D11ShaderResourceView* view =
			    viewport_.Draw(static_cast<int>(size.x), static_cast<int>(size.y), scene);
			if (view != nullptr)
			{
				ImGui::GetWindowDrawList()->AddImage(ToTextureId(view), origin,
				                                     {origin.x + size.x, origin.y + size.y});
			}
			DrawOverlay(origin, size);
			if (mesh_editor_.active())
			{
				mesh_editor_.DrawOverlay(view_area_, projection_);
			}
			else if (session_.is_open() && pose_editor_.active())
			{
				pose_editor_.DrawOverlay(view_area_, projection_, BoneScene());
			}
			else if (session_.is_open())
			{
				DrawObjectOverlay(view_area_.hovered);
				DrawObjectPopups();
			}
			if (session_.is_open())
			{
				DrawPhysicsOverlay();
			}
		}
		if (has_clips)
		{
			DrawPlaybackBar();
		}
	}
	ImGui::End();
}

void App::DrawPlaybackBar()
{
	const ImVec2 padding = ImGui::GetStyle().WindowPadding;
	ImGui::SetCursorPos({padding.x, ImGui::GetCursorPosY() + padding.y * 0.5f});
	const float unit = ImGui::GetFontSize();
	ImGui::SetNextItemWidth(unit * 11.0f);
	const char* current = clip_ == kNone ? "(初期の姿勢)" : applied_.clips[clip_].name.c_str();
	if (ImGui::BeginCombo("##clip", current))
	{
		if (ImGui::Selectable("(初期の姿勢)", clip_ == kNone))
		{
			clip_ = kNone;
		}
		for (int i = 0; i < static_cast<int>(applied_.clips.size()); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(applied_.clips[i].name.c_str(), clip_ == i))
			{
				clip_ = i;
				time_ = 0.0f;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(clip_ == kNone);
	if (ImGui::Button(playing_ ? "止める" : "再生", {unit * 4.2f, 0}))
	{
		playing_ = !playing_;
	}
	ImGui::SameLine();
	const float length = clip_ == kNone ? 0.0f : applied_.clips[clip_].length;
	// 狭いときは、つまみを優先して、速さとくり返しを隠す。
	const bool wide = ImGui::GetContentRegionAvail().x > unit * 20.0f;
	ImGui::SetNextItemWidth(wide ? -unit * 11.5f : -padding.x);
	if (ImGui::SliderFloat("##time", &time_, 0.0f, length, "%.1f フレーム"))
	{
		playing_ = false;
	}
	if (wide)
	{
		ImGui::SameLine();
		ImGui::SetNextItemWidth(unit * 4.5f);
		ImGui::DragFloat("##speed", &speed_, 0.01f, 0.0f, 4.0f, "%.2f 倍");
		ImGui::SameLine();
		ImGui::Checkbox("くり返す", &loop_);
	}
	ImGui::EndDisabled();
}

void App::AdvanceAnimation()
{
	// 形は、骨に付けたときの姿勢で編集する。
	if (mesh_editor_.active())
	{
		if (preview_.physics())
		{
			SetPhysicsRunning(false);
		}
		preview_.SetAnimation(kNone, 0.0f);
		return;
	}
	if (clip_ != kNone)
	{
		const Clip& clip = applied_.clips[clip_];
		if (playing_)
		{
			time_ += ImGui::GetIO().DeltaTime * clip.fps * speed_;
			if (time_ > clip.length)
			{
				time_ = loop_ && clip.length > 0.0f ? std::fmod(time_, clip.length) : clip.length;
			}
		}
		time_ = std::clamp(time_, 0.0f, clip.length);
	}
	const bool sampled =
	    pose_editor_.active() || timeline_.is_busy() || preview_stale_ || HasManualShapeWeights();
	if (!sampled)
	{
		preview_.SetAnimation(clip_, time_);
	}
	else
	{
		const Pose pose = pose_editor_.active() ? pose_editor_.Displayed(BoneScene())
		                                        : SamplePose(applied_, clip_, time_);
		preview_.SetPose(LocalMatrices(pose), ShapeWeights());
	}
	if (preview_.physics())
	{
		// 時間を飛ばしたら、揺れを止めて、その姿勢から始め直す。
		if (clip_ != physics_clip_ || (!playing_ && time_ != physics_time_))
		{
			preview_.ResetPhysics();
		}
		physics_clip_ = clip_;
		physics_time_ = time_;
		preview_.StepPhysics(ImGui::GetIO().DeltaTime * (playing_ ? speed_ : 1.0f));
	}
}

// 最後の知らせを、しばらくの間だけ画面の下に出す。
void App::DrawToast()
{
	if (messages_.empty() || ImGui::GetTime() - messages_.back().time > kToastSeconds)
	{
		return;
	}
	const Message& message = messages_.back();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const float unit = ImGui::GetFontSize();
	ImGui::SetNextWindowPos({viewport->GetCenter().x, viewport->Pos.y + viewport->Size.y - unit},
	                        ImGuiCond_Always, {0.5f, 1.0f});
	ImGui::SetNextWindowBgAlpha(0.95f);
	const ImVec4 color = message.kind == MessageKind::kError     ? ImVec4(0.95f, 0.36f, 0.33f, 1)
	                     : message.kind == MessageKind::kWarning ? ImVec4(0.95f, 0.75f, 0.30f, 1)
	                                                             : ImVec4(0.45f, 0.78f, 0.52f, 1);
	ImGui::PushStyleColor(ImGuiCol_Border, color);
	if (ImGui::Begin("##toast", nullptr,
	                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
	                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDocking |
	                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing))
	{
		ImGui::PushTextWrapPos(viewport->Size.x * 0.6f);
		ImGui::TextUnformatted(message.text.c_str());
		ImGui::PopTextWrapPos();
		ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
	}
	ImGui::End();
	ImGui::PopStyleColor();
}

bool App::Update()
{
	preview_.images().ReleaseRetired();
	wchar_t dropped[2048] = {};
	if (GetDragFileNum() > 0 && GetDragFilePath(dropped) == 0)
	{
		DragFileInfoClear();
		ConfirmDiscard(dropped);
	}
	if (GetWindowUserCloseFlag(TRUE) != 0)
	{
		RequestClose();
	}
	const float scale = ImGui_ImplWin32_GetDpiScaleForHwnd(GetMainWindowHandle());
	if (scale != gui_.scale())
	{
		gui_.SetScale(scale);
	}

	int width = 0;
	int height = 0;
	GetWindowSize(&width, &height);
	if (width <= 0 || height <= 0)
	{
		// 最小化している間は描かない。
		WaitTimer(50);
		return !quit_;
	}
	gui_.BeginFrame(width, height);
	CheckSourceFile();
	HandleShortcuts();
	DrawMenuBar();
	DrawDockSpace();
	AdvanceAnimation();
	DrawViewport();
	if (mesh_editor_.active())
	{
		mesh_editor_.DrawLastOperator(view_area_);
	}
	DrawLastPrimitive();
	DrawUvWindow();
	DrawTimeline();
	TakeBoneEdits();
	DrawOutline();
	DrawObjectPanel();
	DrawWholePanel();
	DrawMaterialPanel();
	DrawTexturePanel();
	DrawClipPanel();
	DrawPhysicsPanel();
	DrawMotionImport();
	DrawExportPanel();
	DrawIssuePanel();
	DrawDiscardPopup();
	DrawToast();
	CommitEdits();
	// 編集が落ち着いたら、DX ライブラリでの本当の動きに戻す。
	if (preview_stale_ && !pose_editor_.active() && !timeline_.is_busy() &&
	    !mesh_editor_.active() && ImGui::GetTime() >= refresh_at_)
	{
		RefreshPreview();
	}

	SetDrawScreen(DX_SCREEN_BACK);
	ClearDrawScreen();
	gui_.EndFrame();
	return !quit_;
}

}  // namespace dxe
