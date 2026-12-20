#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dxe/animation.h"
#include "gizmo.h"
#include "imgui.h"
#include "mesh_editor.h"
#include "view_math.h"

namespace dxe
{

// モデルへの 1 回分の変更。App が Session に渡す。
struct DocumentEdit
{
	std::string name;
	std::function<bool(ModelDocument&)> change;
	// 終わったあとに選ぶノード。change の中で書く。
	std::shared_ptr<int> select;
};

enum class BoneTool
{
	// 骨を動かして、今のフレームにキーを打つ。
	kPose,
	// 初期の姿勢での骨の場所を直す。メッシュの形は変わらない。
	kRest,
};

// 骨を画面の上でつかんで動かすモード。
class PoseEditor
{
public:
	struct Scene
	{
		const ModelDocument& document;
		// kNone なら、まだクリップが無い。
		int clip = kNone;
		float time = 0.0f;
		std::vector<int>& selected;
		// 最後に選んだもの。
		int& current;
	};

	void Begin(BoneTool tool);
	void End();
	bool active() const { return active_; }
	BoneTool tool() const { return tool_; }
	bool is_busy() const { return modal_.active(); }
	bool auto_key() const { return auto_key_; }
	void SetAutoKey(bool on) { auto_key_ = on; }

	// 今、画面に出す姿勢。
	Pose Shown(const ModelDocument& document, int clip, float time) const;
	// 動かしている途中なら、動かしたあとの姿勢。
	Pose Displayed(Scene scene) const;
	// カメラに使わせないときは true。
	bool HandleInput(const MeshEditor::Area& area, const Projection& view, Scene scene);
	void DrawOverlay(const MeshEditor::Area& area, const Projection& view, Scene scene);
	void DrawToolbar();
	void DrawMenus(Scene scene);
	void DrawSidePanel(Scene scene);
	std::string StatusText() const;

	std::optional<DocumentEdit> TakeEdit() { return std::exchange(edit_, std::nullopt); }
	std::string TakeMessage() { return std::exchange(message_, {}); }

private:
	// 選んだ骨の姿勢をキーにする。channels は kMoveKeys などの組み合わせ。
	void KeySelected(const Scene& scene, int channels);
	void KeyPose(const Scene& scene,
	             const Pose& pose,
	             const std::vector<int>& nodes,
	             int channels,
	             std::string name);
	// 打たないときは、フレームを変えるまでの間だけ覚えておく。
	void HoldPose(const Scene& scene, Pose pose);
	void BeginModal(TransformKind kind, const Scene& scene);
	void BeginExtrude(const Scene& scene);
	Pose MovedPose(const Scene& scene) const;
	// IK で一緒に動く、親の骨も入れたもの。
	std::vector<int> MovingNodes(const Scene& scene) const;
	void FinishModal(const Scene& scene);
	void UpdateModal(const Scene& scene);
	void HandleShortcuts(const Scene& scene);
	void ResetSelected(const Scene& scene);
	void PastePose(const Scene& scene, bool mirrored);
	int PickBone(const Scene& scene, const Projection& view, float x, float y) const;
	Vec3 HeadOf(const Scene& scene, int node) const;
	void DrawRestMenu(const Scene& scene);
	std::vector<bool> Bones(const ModelDocument& document) const;

	bool active_ = false;
	BoneTool tool_ = BoneTool::kPose;
	bool auto_key_ = true;
	bool local_axes_ = true;
	bool ik_ = false;
	int ik_chain_ = 2;
	TransformKind gizmo_ = TransformKind::kRotate;

	Projection view_;
	float mouse_x_ = 0.0f;
	float mouse_y_ = 0.0f;
	ModalTransform modal_;
	bool extruding_ = false;
	bool finish_on_release_ = false;
	bool ignore_click_ = false;
	bool pressed_ = false;
	std::optional<GizmoHandle> handle_;

	// キーにしていない姿勢と、それを作ったクリップとフレーム。
	std::optional<Pose> held_;
	int held_clip_ = kNone;
	float held_time_ = 0.0f;
	// コピーした姿勢。
	Pose copied_;
	std::vector<int> copied_nodes_;

	// 数字を打っている途中の値。
	std::optional<Transform> typing_;

	std::optional<DocumentEdit> edit_;
	std::string message_;
};

}  // namespace dxe
