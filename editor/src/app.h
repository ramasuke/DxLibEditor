#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "dxe/diagnose.h"
#include "dxe/modifiers.h"
#include "dxe/physics.h"
#include "dxe/primitives.h"
#include "gizmo.h"
#include "imgui_layer.h"
#include "mesh_editor.h"
#include "pose_editor.h"
#include "preview.h"
#include "session.h"
#include "settings.h"
#include "timeline.h"
#include "viewport.h"
#include "window_names.h"

namespace dxe
{

// エディタの画面全体。
class App
{
public:
	// settings_folder が空なら、設定を読み書きしない (画面の自動の撮影用)。
	explicit App(const std::filesystem::path& settings_folder);
	~App();

	// recipe_file と source_scale は Session::Open を参照。
	void Open(const std::filesystem::path& path,
	          const std::filesystem::path& recipe_file = {},
	          float source_scale = 1.0f);
	// 1 フレーム分。終わるときは false を返す。
	bool Update();
	ImGuiLayer& gui() { return gui_; }

	// 撮影用に、選んでいるものを決める。
	void SelectMaterial(int index) { selected_material_ = index; }
	void Play(int clip, float time, bool playing);
	// 撮影用に、最初のメッシュを全部選んで編集モードに入る。
	void EditFirstMesh(MeshTool tool);
	void NewProject();
	Result<void> SaveProject(const std::filesystem::path& path);
	// 別のファイルのアニメーションを、骨の名前で対応づけて、このモデルのクリップにする。
	// 動きを移す窓を開く。
	void ImportMotionFrom(const std::filesystem::path& path);

private:
	enum class MessageKind
	{
		kInfo,
		kWarning,
		kError,
	};
	struct Message
	{
		MessageKind kind;
		std::string text;
		double time;
	};

	// app.cc
	void Notify(MessageKind kind, std::string text);
	void ResetView();
	void FrameModel();
	void FindIssues();
	void Rebuild();
	void RefreshPreview();
	void CommitEdits();
	void CheckSourceFile();
	void HandleShortcuts();
	void AskOpen();
	void AskOutput();
	void Save();
	void SaveAs();
	void Undo();
	void Redo();
	void Export();
	void RequestClose();
	// 保存していない直しがあれば聞いてから、action をする。
	void ConfirmDiscard(std::filesystem::path open_next);
	void OpenNext();
	std::string DocumentName() const;
	void DrawDiscardPopup();
	void DrawMenuBar();
	void DrawDockSpace();
	void DrawViewport();
	void DrawPlaybackBar();
	void DrawOverlay(const ImVec2& origin, const ImVec2& size);
	void DrawToast();
	void AdvanceAnimation();
	void HandleCamera(const ImVec2& size, bool use_wheel);
	void HandleViewKeys();

	// app_edit.cc
	void SelectOnly(int node);
	void ToggleSelected(int node);
	void CheckSelection();
	int MeshOfNode(int node) const;
	// merge なら、直前の編集と合わせて元に戻すの 1 回分にする。
	bool EditDocument(const std::string& name,
	                  const std::function<bool(ModelDocument&)>& change,
	                  bool merge = false);
	void EnterMeshMode(MeshTool tool);
	void LeaveMeshMode();
	void EnterBoneMode(BoneTool tool);
	void LeaveBoneMode();
	// 骨とタイムラインの画面が決めた変更を、モデルにかける。
	void TakeBoneEdits();
	PoseEditor::Scene BoneScene();
	void DrawTimeline();
	void CommitMeshEdit();
	void HandlePaintRequest(const PaintRequest& request);
	void SeparateSelection();
	void RunObjectOperator(
	    const std::string& name,
	    const PrimitiveOptions& options,
	    const std::function<bool(ModelDocument&, const PrimitiveOptions&)>& run);
	void AddPrimitive(PrimitiveKind kind);
	void AddEmptyNode();
	void ImportInto();
	// 動きを移すファイルを聞いて、ImportMotionFrom を呼ぶ。
	void ImportMotion();
	void DeleteSelectedNodes(bool with_children);
	void DuplicateSelectedNodes();
	void JoinSelectedMeshes();
	// 最後に選んだメッシュに、ほかの選んだメッシュを足す・引く・重なりだけにする。使ったものは隠す。
	void BooleanSelected(BooleanKind kind);
	void ParentSelected(bool clear);
	void ApplySelectedTransforms();
	Vec3 SelectedPivot() const;
	void BeginObjectModal(TransformKind kind);
	void UpdateObjectModal();
	int PickNode(float x, float y) const;
	void HandleObjectInput(bool hovered);
	void DrawAddMenu();
	void DrawObjectMenu();
	void DrawObjectPopups();
	void DrawObjectOverlay(bool hovered);
	void DrawViewHeader();
	void DrawLastPrimitive();
	void DrawObjectPanel();
	void DrawUvWindow();
	bool playing_shown() const { return clip_ != kNone; }

	// app_shapes.cc
	// 画面のモデルに渡す、DX ライブラリのシェイプの順の重み。
	std::vector<float> ShapeWeights() const;
	const ShapeTrack* ShapeTrackOf(int mesh, int shape) const;
	float ShownShapeWeight(int mesh, int shape) const;
	float& ManualShapeWeight(int mesh, int shape);
	bool HasManualShapeWeights() const;
	// 今のクリップの今のフレームにキーを打つ。クリップが無ければ作る。
	void KeyShape(int mesh, int shape, float value);
	// 形の編集に入って、そのシェイプの形を直す。
	void EditShape(int mesh, int shape);
	void DrawShapePanel(int mesh);
	// 「編集」のパネルの、ウェイトを写すボタン。app_edit.cc
	void DrawWeightTools(int mesh);

	// app_physics.cc
	void DrawPhysicsPanel();
	// ビューの上に、剛体とジョイントを線で描く。
	void DrawPhysicsOverlay();
	// 骨の今の全体の行列。物理を動かしていれば、その結果。
	std::vector<Mat4> PhysicsWorld();
	// 物理のパネルが見えているときに、ビューのその場所にある剛体。
	int PickRigidBody(float x, float y);
	// 別のモデルから動きを移す窓。
	void DrawMotionImport();
	void FinishMotionImport();
	// 画面のモデルを DX ライブラリの物理で動かすか。
	void SetPhysicsRunning(bool on);

	// panels.cc
	void DrawOutline();
	void DrawNode(int index, const std::vector<std::vector<int>>& children);
	void DrawWholePanel();
	void DrawMaterialPanel();
	void DrawMaterialEditor(int index);
	void DrawTextureRow(const char* label,
	                    int texture,
	                    std::optional<std::string>& edit,
	                    bool had);
	void DrawToonEditor(const Material& original, const Material& shown, MaterialEdit& edit);
	void DrawAlphaImageRow(const Texture& shown, const Texture& original, const std::string& key);
	void DrawTextureOptions(const Texture& shown, const Texture& original, const std::string& key);
	void DrawTexturePanel();
	void DrawClipPanel();
	void DrawClipEditor(int index);
	void DrawExportPanel();
	void DrawIssuePanel();
	void DrawIssueFix(const Issue& issue);
	void FindMissingTextures();
	std::string AskImage();

	std::filesystem::path settings_folder_;
	Settings settings_;
	ImGuiLayer gui_;
	Session session_;
	Preview preview_;
	Viewport viewport_;

	// 直しをかけたあとのモデル。
	ModelDocument applied_;
	std::vector<std::string> apply_warnings_;
	std::vector<Issue> issues_;
	Bounds bounds_;
	// 最後に全体が見える位置に合わせたときの大きさ。
	float framed_size_ = 0.0f;
	// 前のフレームの直し。変わったところだけを作り直すために比べる。
	Recipe previewed_;
	bool needs_rebuild_ = false;
	// クリップだけが変わって、画面のモデルをまだ組み直していない。組み直す時刻も覚えておく。
	bool preview_stale_ = false;
	double refresh_at_ = 0.0;

	MeshEditor mesh_editor_;
	PoseEditor pose_editor_;
	Timeline timeline_;
	// シェイプのつまみの値。メッシュごと、シェイプごと。クリップの動きに足して見せる。保存はしない。
	std::vector<std::vector<float>> shape_weights_;
	// 「編集」のパネルで選んでいるシェイプ。kNone なら基本の形。
	int shape_mesh_ = kNone;
	int selected_shape_ = kNone;
	// 打っている途中の、シェイプの名前。
	std::string shape_name_;
	int shape_name_for_ = kNone;
	int shape_name_revision_ = -1;

	// 物理のパネルが見えているか (前のフレーム)。見えている間だけ、ビューに剛体を描く。
	bool physics_shown_ = false;
	bool show_physics_ = true;
	int selected_body_ = kNone;
	int selected_joint_ = kNone;
	// パネルで打っている途中の値。
	RigidBody body_edit_;
	Joint joint_edit_;
	int body_edit_for_ = kNone;
	int joint_edit_for_ = kNone;
	int physics_revision_ = -1;
	ChainPhysicsOptions chain_options_;
	// 骨の連なりを横にもつなぐか。0: つながない、1: 並べてつなぐ、2: 輪にする。
	int chain_sides_ = 0;
	// 動きを移す窓で選んでいるもの。
	struct MotionImport
	{
		std::filesystem::path path;
		ModelDocument source;
		// applied_ の骨ごとの、source の骨。
		std::vector<int> mapping;
		std::vector<char> clips;
		bool opening = true;
	};
	std::optional<MotionImport> motion_import_;
	// 物理を最後に進めたときのクリップと時間。時間が飛んだら揺れを止める。
	int physics_clip_ = kNone;
	float physics_time_ = 0.0f;
	MeshEditor::Area view_area_;
	Projection projection_;
	ModalTransform object_modal_;
	// 複製した直後の移動。決めたら、複製と合わせて元に戻すの 1 回分にする。
	bool duplicating_ = false;
	TransformKind object_gizmo_ = TransformKind::kMove;
	std::optional<GizmoHandle> object_handle_;
	bool object_release_ = false;
	bool ignore_click_ = false;
	// 直前に足した形。大きさや分け方を、あとから変えられる。
	struct LastPrimitive
	{
		std::string name;
		PrimitiveOptions options;
		std::function<bool(ModelDocument&, const PrimitiveOptions&)> run;
		int revision = 0;
	};
	std::optional<LastPrimitive> last_primitive_;
	// 「編集」のパネルで、打っている途中の値。
	Node panel_edit_;
	Vec3 panel_angles_;
	int panel_node_ = kNone;
	int panel_revision_ = -1;

	// 選んでいるノードの全部と、そのうち最後に選んだもの。
	std::vector<int> selected_nodes_;
	int selected_node_ = kNone;
	int selected_material_ = 0;
	int clip_ = kNone;
	float time_ = 0.0f;
	float speed_ = 1.0f;
	bool playing_ = true;
	bool loop_ = true;

	std::vector<Message> messages_;
	std::filesystem::file_time_type source_time_;
	double next_file_check_ = 0.0;
	bool focus_issues_ = false;

	bool close_requested_ = false;
	bool quit_ = false;
	bool open_discard_popup_ = false;
	std::filesystem::path open_next_;
	std::wstring window_title_;
};

}  // namespace dxe
