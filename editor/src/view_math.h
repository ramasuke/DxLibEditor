#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "dxe/edit_mesh.h"
#include "dxe/math.h"

namespace dxe
{

// 画面の計算。DX ライブラリにも ImGui にも依存しない。

struct Ray
{
	Vec3 origin;
	Vec3 direction;
};

struct ScreenPoint
{
	float x = 0.0f;
	float y = 0.0f;
	// カメラからの奥行き。
	float depth = 0.0f;
};

// カメラの見え方。画面の左上が (0, 0) で、単位はピクセル。
class Projection
{
public:
	Projection() = default;
	// fov は縦の画角 (ラジアン)。orthographic なら、target の所で同じ大きさに見える平行投影。
	Projection(const Vec3& eye,
	           const Vec3& target,
	           float fov,
	           float width,
	           float height,
	           bool orthographic);

	// カメラより後ろなら空。
	std::optional<ScreenPoint> ToScreen(const Vec3& world) const;
	Ray RayAt(float x, float y) const;
	// その場所で、画面の 1 ピクセルが何の長さになるか。
	float PixelSize(const Vec3& world) const;

	const Vec3& eye() const { return eye_; }
	const Vec3& right() const { return right_; }
	const Vec3& up() const { return up_; }
	const Vec3& forward() const { return forward_; }
	bool orthographic() const { return orthographic_; }
	float width() const { return width_; }
	float height() const { return height_; }
	// 平行投影のときの、画面の縦に入る長さ。
	float view_height() const { return view_height_; }
	bool operator==(const Projection&) const = default;

private:
	Vec3 eye_;
	Vec3 right_{1, 0, 0};
	Vec3 up_{0, 1, 0};
	Vec3 forward_{0, 0, 1};
	// 奥行き 1 の所の長さ 1 が、何ピクセルになるか。
	float scale_ = 1.0f;
	float width_ = 1.0f;
	float height_ = 1.0f;
	float view_height_ = 1.0f;
	bool orthographic_ = false;
};

// 三角形に当たるまでの距離。裏からも当たる。
std::optional<float> IntersectTriangle(const Ray& ray, const Vec3& a, const Vec3& b, const Vec3& c);

// 編集しているメッシュを画面に写したもの。クリックや囲みで選ぶときに使う。
class ScreenMesh
{
public:
	// xray なら、隠れている所も選べる。
	ScreenMesh(const EditMesh& mesh, const Mat4& to_world, const Projection& view, bool xray);

	struct Hit
	{
		Vec3 point;
		std::uint32_t face = 0;
	};
	// 一番手前の面。
	std::optional<Hit> PickFace(float x, float y) const;
	std::optional<std::uint32_t> PickVertex(float x, float y, float radius) const;
	std::optional<EdgeKey> PickEdge(float x, float y, float radius) const;

	bool IsVertexVisible(std::uint32_t vertex) const { return visible_[vertex]; }
	// 面で隠れていない所か。
	bool IsPointVisible(const Vec3& world) const;
	const std::optional<ScreenPoint>& vertex(std::uint32_t v) const { return points_[v]; }
	const Vec3& world(std::uint32_t v) const { return world_[v]; }
	// 四角の中の頂点・辺・面を選ぶ。辺は両端、面は真ん中が入っていれば選ぶ。
	void SelectBox(EditMesh& mesh,
	               SelectMode mode,
	               float x0,
	               float y0,
	               float x1,
	               float y1,
	               bool selected) const;
	// 円の中を選ぶ。
	void SelectCircle(
	    EditMesh& mesh, SelectMode mode, float x, float y, float radius, bool selected) const;

private:
	// 面で隠れていないか。
	bool IsVisible(const ScreenPoint& point) const;
	void Rasterize();
	template <class Inside>
	void SelectInside(EditMesh& mesh, SelectMode mode, bool selected, const Inside& inside) const;

	const EditMesh& mesh_;
	const Projection& view_;
	bool xray_;
	std::vector<Vec3> world_;
	std::vector<std::optional<ScreenPoint>> points_;
	std::vector<bool> visible_;
	// 画面を kCell ピクセルごとに区切った、一番手前の奥行き。
	int columns_ = 0;
	int rows_ = 0;
	std::vector<float> nearest_;
};

// 動かしている途中に、キーで打った数字。
class NumberText
{
public:
	// 数字・小数点・マイナス。'\b' で 1 文字消す。受け取れない文字なら false。
	bool Type(char c);
	void Clear() { text_.clear(); }
	std::optional<float> value() const;
	const std::string& text() const { return text_; }

private:
	std::string text_;
};

enum class TransformKind
{
	kMove,
	kRotate,
	kScale,
};

// G・R・S で始まる、マウスとキーで動かしている途中の変形。Blender と同じ操作にする。
class ModalTransform
{
public:
	// axes は、軸を決めるときの X・Y・Z の向き (全体か、選んだものの向き)。
	void Begin(TransformKind kind,
	           const Vec3& pivot,
	           const Projection& view,
	           float x,
	           float y,
	           const std::array<Vec3, 3>& axes);
	void End() { active_ = false; }
	bool active() const { return active_; }
	TransformKind kind() const { return kind_; }
	const Vec3& pivot() const { return pivot_; }

	struct Pointer
	{
		float x = 0.0f;
		float y = 0.0f;
		// Ctrl で、きりのよい値にそろえる。
		bool snap = false;
		// Shift で、ゆっくり動かす。
		bool precise = false;
	};
	void MovePointer(const Projection& view, const Pointer& pointer);
	// 0:X 1:Y 2:Z。plane なら、その軸だけを動かさない。もう一度同じものを選ぶと外れる。
	void ToggleAxis(int axis, bool plane);
	void SetAxis(int axis) { axis_ = axis; plane_ = false; }
	NumberText& number() { return number_; }
	// きりのよい値の間隔。移動は snap_step、回転は 5 度、拡大は 0.1。
	void SetSnapStep(float step) { snap_step_ = step; }

	// 今の変形。全体の座標にかける。
	Mat4 matrix() const;
	// 「移動 X 12.5」の形。
	std::string Describe() const;
	int axis() const { return axis_; }
	bool plane() const { return plane_; }
	const std::array<Vec3, 3>& axes() const { return axes_; }
	// 動かした量。移動は軸ごとの長さ、回転は度 (x だけ)、拡大は倍率。
	Vec3 amount() const;

private:
	bool active_ = false;
	TransformKind kind_ = TransformKind::kMove;
	Vec3 pivot_;
	std::array<Vec3, 3> axes_{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
	int axis_ = -1;
	bool plane_ = false;
	NumberText number_;
	float snap_step_ = 10.0f;

	float start_x_ = 0.0f;
	float start_y_ = 0.0f;
	// Shift でゆっくり動かしても飛ばないように、動いた分を足していく。
	float last_x_ = 0.0f;
	float last_y_ = 0.0f;
	float x_ = 0.0f;
	float y_ = 0.0f;
	bool snap_ = false;
	Projection view_;
	float angle_ = 0.0f;
};

}  // namespace dxe
