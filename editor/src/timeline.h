#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "dxe/animation.h"
#include "imgui.h"
#include "pose_editor.h"

namespace dxe
{

// キーを並べて見せて、動かす画面。
class Timeline
{
public:
	struct Scene
	{
		// 動かしている間は、この中のクリップをその場で書きかえて、決まったら TakeEdit で渡す。
		ModelDocument& document;
		int& clip;
		float& time;
		bool& playing;
		bool& loop;
		float& speed;
		const std::vector<int>& selected_nodes;
	};
	void Draw(Scene scene);
	// モデルが変わったときに、無くなったキーを選択から外す。
	void CheckSelection(const ModelDocument& document, int clip);

	std::optional<DocumentEdit> TakeEdit() { return std::exchange(edit_, std::nullopt); }
	// 「別のモデルから動きを移す」が押されたか。ファイルを選ぶのは App がする。
	bool TakeImportRequest() { return std::exchange(import_requested_, false); }
	std::string TakeMessage() { return std::exchange(message_, {}); }
	// キーを動かしている途中か。
	bool is_busy() const { return drag_ != Drag::kNone; }

private:
	struct Row
	{
		std::string label;
		// 開いたときに出す、位置・回転・大きさの行か。
		bool child = false;
		// 開け閉めできる骨の行なら、そのノード。
		int node = kNone;
		std::vector<KeyId> keys;
	};
	enum class Drag
	{
		kNone,
		kBox,
		kMove,
		kScale,
		kValue,
	};
	enum class View
	{
		kKeys,
		kCurves,
	};

	void DrawToolbar(Scene& scene);
	void DrawClipMenu(Scene& scene);
	void DrawEasingMenu(Scene& scene);
	void DrawRuler(Scene& scene, const ImVec2& origin, float width, float height);
	void DrawKeys(Scene& scene, const ImVec2& origin, const ImVec2& size);
	void DrawCurves(Scene& scene, const ImVec2& origin, const ImVec2& size);
	std::vector<Row> Rows(const Scene& scene) const;
	void HandleKeys(Scene& scene, const std::vector<KeyId>& shown);
	// どちらもクリップの写しを取って始める。
	void BeginDrag(Scene& scene, Drag drag, bool copy);
	void UpdateDrag(Scene& scene);
	// 今のクリップの中身を、1 回分の変更として渡す。
	void Commit(Scene& scene, std::string name);
	void EditClip(Scene& scene, std::string name, std::function<bool(const ModelDocument&, Clip&)> change);
	float ToX(float time) const { return left_ + (time - scroll_) * zoom_; }
	float ToTime(float x) const { return (x - left_) / zoom_ + scroll_; }

	View view_ = View::kKeys;
	std::set<KeyId> selected_;
	std::set<int> opened_;
	bool only_selected_ = false;
	// 1 フレームが何ピクセルか。
	float zoom_ = 0.0f;
	// 自分で拡大するまでは、画面の大きさが変わるたびに全体が入るようにする。
	bool fit_ = true;
	float scroll_ = 0.0f;
	float left_ = 0.0f;
	float row_scroll_ = 0.0f;

	Drag drag_ = Drag::kNone;
	bool drag_copy_ = false;
	bool drag_held_ = false;
	ImVec2 drag_start_;
	NumberText drag_number_;
	std::optional<Clip> before_;
	std::vector<KeyId> dragged_;
	// カーブで値をドラッグしているキーの、画面に出している回転の角度 (度)。
	std::vector<Vec3> drag_reference_;

	// カーブの画面。出す値と、選んでいる軸。
	Channel curve_ = Channel::kRotation;
	int curve_axis_ = 0;
	float value_low_ = 0.0f;
	float value_high_ = 1.0f;

	// コピーしたキーの入ったクリップと、そのうちのどれか。
	std::optional<Clip> copied_clip_;
	std::vector<KeyId> copied_;

	Easing easing_;
	std::string rename_;
	float blend_ = 10.0f;

	std::optional<DocumentEdit> edit_;
	bool import_requested_ = false;
	std::string message_;
};

}  // namespace dxe
