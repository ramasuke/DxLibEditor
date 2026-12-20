#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dxe/brush.h"
#include "dxe/edit_mesh.h"
#include "dxe/texture_paint.h"
#include "edit_renderer.h"
#include "gizmo.h"
#include "imgui.h"
#include "mesh_operators.h"
#include "view_math.h"

struct ID3D11ShaderResourceView;

namespace dxe
{

enum class MeshTool
{
	kEdit,
	kSculpt,
	kVertexPaint,
	kWeightPaint,
	// 画像に直接塗る。
	kTexturePaint,
};
constexpr int kMeshToolCount = 5;

// 塗っている画像を、DX ライブラリのグラフィックにしたもの。塗った所だけを写し直す。
class PaintCanvas
{
public:
	PaintCanvas() = default;
	~PaintCanvas() { Reset(); }
	PaintCanvas(PaintCanvas&& other) noexcept;
	PaintCanvas& operator=(PaintCanvas&& other) noexcept;
	PaintCanvas(const PaintCanvas&) = delete;
	PaintCanvas& operator=(const PaintCanvas&) = delete;

	void Reset();
	// image の rect の所を写して、グラフィックを作り直す。
	void Update(const RgbaImage& image, const PixelRect& rect);
	int graph() const { return graph_; }
	// ImGui で出すためのビュー (UV の画面)。グラフィックが無ければ nullptr。
	ID3D11ShaderResourceView* view();

private:
	BASEIMAGE base_ = {};
	int graph_ = -1;
	ID3D11ShaderResourceView* view_ = nullptr;
	// view_ を作ったときのテクスチャ。作り直されていたら、ビューも作り直す。
	const void* viewed_texture_ = nullptr;
};

// 画像に塗るモードから App に頼むこと。どちらも、塗った分をモデルに渡してから行う。
struct PaintRequest
{
	enum class Kind
	{
		// 塗る画像を変える。
		kSwitch,
		// 画像の無いマテリアルに、白い画像を作って付ける。
		kNewImage,
	};
	Kind kind = Kind::kSwitch;
	int texture = kNone;
	int size = 1024;
};

// 数字のキーを、動かす量の入力にする。
void TypeNumber(NumberText& number);

// 1 つのメッシュを編集している間の、状態と画面。
//
// 元に戻すは、編集している間はここの履歴をたどる。終わると Session に 1 回分として渡す。
class MeshEditor
{
public:
	void Begin(const ModelDocument& document, int mesh, MeshTool tool);
	void End();
	bool active() const { return active_; }
	int mesh_index() const { return index_; }
	MeshTool tool() const { return tool_; }
	void SetTool(MeshTool tool);
	// Session に渡していない変更があるか。渡したら MarkCommitted を呼ぶ。
	bool has_changes() const
	{
		return version_ != committed_version_ || paint_version_ != paint_committed_version_;
	}
	void MarkCommitted()
	{
		committed_version_ = version_;
		paint_committed_version_ = paint_version_;
	}
	// 塗った画像のうち、Session に渡していないもの。
	struct PaintedImage
	{
		int texture = kNone;
		const RgbaImage* image = nullptr;
	};
	std::optional<PaintedImage> painted_image() const;
	std::optional<PaintRequest> TakePaintRequest() { return std::exchange(paint_request_, {}); }
	// 塗った分をモデルに渡したあとで、塗る画像を texture にして作り直す。
	void RestartPaint(int texture);
	const EditMesh& mesh() const { return mesh_; }
	// マウスやキーで動かしている途中か。
	bool is_busy() const
	{
		return modal_.active() || dragging_ || loop_cut_ || knife_ || circling_ || uv_modal_.active();
	}

	bool CanUndo() const { return position_ > 0; }
	bool CanRedo() const { return position_ + 1 < history_.size(); }
	std::string undo_name() const { return CanUndo() ? history_[position_].name : std::string(); }
	std::string redo_name() const { return CanRedo() ? history_[position_ + 1].name : std::string(); }
	void Undo();
	void Redo();

	// 操作を実行する。何も変わらなければ、その理由を message に入れる。
	void Run(const MeshOperator& op);
	// 選んだ面を取り出す (別のメッシュに分けるとき)。
	std::optional<EditMesh> Separate();
	void AssignMaterial(std::uint32_t slot, int material);
	// 形を直すシェイプを変える。kNone なら基本の形。元に戻すの 1 回分になる。
	void SetShape(int shape);
	int shape() const { return mesh_.active_shape; }
	// 動きの無いシェイプを足して、その形を直し始める。
	void AddShape(const std::string& name);

	// ---- 画面。mesh_editor_ui.cc ----

	struct Area
	{
		ImVec2 origin;
		ImVec2 size;
		bool hovered = false;
	};
	// ビューの上の、道具の並び。
	void DrawToolbar();
	void DrawMenus();
	// マウスとキーを受け取る。カメラに使わせないときは true。
	bool HandleInput(const Area& area, const Projection& view);
	void DrawOverlay(const Area& area, const Projection& view);
	void DrawLastOperator(const Area& area);
	void DrawSidePanel(const ModelDocument& document);
	// 展開した UV の画面の中身。mesh_editor_uv.cc
	void DrawUvView(const ModelDocument& document, ImageCache& images);
	bool uv_open() const { return uv_open_; }
	void SetUvOpen(bool open) { uv_open_ = open; }
	// SetDrawScreen のあとで呼ぶ。
	void Draw3D(const ModelDocument& document, ImageCache& images);

	// 選んだものが入る箱 (全体の座標)。F で近づくときに使う。
	Bounds SelectedBounds() const;
	// 画面の下に出す、操作の説明。
	std::string StatusText() const;
	// 失敗した理由など。読むと消える。
	std::string TakeMessage() { return std::exchange(message_, {}); }

private:
	static constexpr std::uint32_t kNoMirror = 0xffffffff;

	// 塗った範囲の、塗る前と後の画素。
	struct ImagePatch
	{
		PixelRect rect;
		std::vector<std::uint8_t> before;
		std::vector<std::uint8_t> after;
	};
	struct Step
	{
		std::string name;
		std::shared_ptr<const EditMesh> mesh;
		// 前の段からの、画像の変化。
		std::shared_ptr<const ImagePatch> patch;
	};
	// 今の形を履歴に足す。
	void Push(std::string name, std::shared_ptr<const ImagePatch> patch = nullptr);
	// 塗る画像を document から用意する。
	void SetupTexturePaint(const ModelDocument& document);
	std::vector<int> PaintableTextures(const ModelDocument& document) const;
	void PaintStroke(const BrushTip& tip, const Vec3& normal);
	// 塗る三角形を、今のメッシュ (形と UV) から作り直す。
	void RefreshPaintTriangles(const ModelDocument& document);
	// UV の画面で塗る・色を拾う。
	void HandleUvPaint(const ImVec2& origin, const ImVec2& size, bool hovered);
	// 塗り終わった 1 回分を、元に戻すの履歴に入れる。
	void FinishPaintStroke();
	// 塗った所を、画面に出すグラフィックに写す。
	void SyncCanvas();
	void ApplyPatch(const ImagePatch& patch, bool after);
	void DrawTexturePaintSection(const ModelDocument& document);
	void Restore(const EditMesh& mesh);
	void Touch();
	const Topology& topology();
	MeshOpContext Context() const;
	float Size() const;
	Vec3 SelectedCenter() const;
	Vec3 SelectedNormal() const;

	void BeginModal(TransformKind kind, std::string name, bool along_normal);
	void UpdateModal();
	void FinishModal(bool confirmed);
	void BeginDrag(const MeshOperator& op);
	void UpdateDrag();
	void FinishDrag(bool confirmed);
	// 直前の操作を、今の値でやり直す。
	void RerunLast();
	void PreviewLoopCut();
	void ApplyLoopCut();
	void ApplyKnife();
	// ブラシを 1 回押す。どちらも全体の座標。
	void StrokeAt(const Vec3& world, const Vec3& world_drag, bool invert, bool smooth);
	void EndStroke();

	const ScreenMesh& screen();
	void DrawOperatorItems(std::string_view menu);
	void DrawUvToolbar(const ModelDocument& document);
	void HandleUvInput(const ImVec2& origin, bool hovered);
	void BeginUvModal(TransformKind kind);
	void SelectUvAt(float x, float y, bool add);
	void SelectUvBox(const ImVec2& from, const ImVec2& to, bool add);
	// UV の画面に出す面。
	bool IsUvShown(const EditFace& face) const { return face.selected && !face.hidden; }
	// 操作が終わったあと、選び方を残して履歴に足す。
	template <class F>
	void EditUv(const char* name, F change);
	void DrawPopups();
	void DrawShapeSection();
	void ChangeSelectMode(SelectMode mode);
	void HandleModalKeys();
	void HandleShortcuts();
	void SelectLinkedUnderMouse();
	void UpdatePointer();
	void Click();
	// どれも、ホイールをカメラに使わせないときに true。
	bool UpdateLoopCut();
	bool UpdateKnife();
	bool UpdateCircle();
	bool UpdateBrush();

	bool active_ = false;
	int index_ = kNone;
	MeshTool tool_ = MeshTool::kEdit;
	EditMesh mesh_;
	Mat4 to_world_;
	Mat4 to_mesh_;
	std::vector<std::string> bone_names_;
	std::vector<int> mirrored_bones_;

	std::vector<Step> history_;
	std::size_t position_ = 0;
	// 変わるたびに増える番号。
	int version_ = 0;
	int committed_version_ = 0;
	std::optional<Topology> topology_;
	int topology_version_ = -1;
	EditRenderer renderer_;
	// 画面に写したメッシュ。形か見え方が変わったら作り直す。
	std::unique_ptr<ScreenMesh> screen_;
	Projection screen_view_;
	int screen_version_ = -1;
	bool screen_xray_ = false;

	SelectMode mode_ = SelectMode::kVertex;
	bool xray_ = false;
	bool mirror_x_ = false;
	bool proportional_ = false;
	float proportional_radius_ = 0.0f;

	// 今の入力。
	Projection view_;
	Area area_;
	float mouse_x_ = 0.0f;
	float mouse_y_ = 0.0f;

	ModalTransform modal_;
	std::string modal_name_;
	// 動かす頂点と、元の位置と、動く割合。
	struct Moving
	{
		std::uint32_t vertex = 0;
		Vec3 position;
		float amount = 1.0f;
		// 選んだ頂点までの距離。0 なら、選んだ頂点そのもの。
		float distance = 0.0f;
		// 左右対称のときに、一緒に動かす頂点。
		std::uint32_t mirror = kNoMirror;
	};
	std::vector<Moving> moving_;
	// ギズモから始めたときは、ボタンを離したら決まる。
	bool finish_on_release_ = false;

	// マウスで量を決めている途中。操作は last_ に入っている。
	bool dragging_ = false;
	float drag_x_ = 0.0f;
	float drag_y_ = 0.0f;

	// 直前の操作。値を変えると、操作の前からやり直す。
	struct LastOperator
	{
		std::optional<MeshOperator> op;
		MeshOpParams params;
		std::shared_ptr<const EditMesh> before;
		std::size_t position = 0;
	};
	LastOperator last_;

	bool loop_cut_ = false;
	int loop_cuts_ = 1;
	std::optional<EdgeKey> loop_edge_;
	std::vector<std::pair<Vec3, Vec3>> loop_preview_;

	bool knife_ = false;
	std::vector<ImVec2> knife_points_;

	TransformKind gizmo_ = TransformKind::kMove;
	std::optional<GizmoHandle> hovered_handle_;
	// 左ボタンを、選ぶために押している間。
	bool pressed_ = false;
	bool ignore_click_ = false;
	bool boxing_ = false;
	bool circling_ = false;
	float circle_radius_ = 40.0f;
	ImVec2 box_start_;

	SculptKind sculpt_ = SculptKind::kDraw;
	WeightBrush weight_brush_ = WeightBrush::kAdd;
	float brush_pixels_ = 60.0f;
	float brush_strength_ = 0.5f;
	Vec4 brush_color_{1, 0.2f, 0.1f, 1};
	float brush_weight_ = 1.0f;
	int brush_bone_ = 0;
	bool show_wire_ = false;
	bool stroking_ = false;
	std::optional<Vec3> brush_center_;
	float last_brush_x_ = 0.0f;
	float last_brush_y_ = 0.0f;

	// ---- UV の画面 ----
	bool uv_open_ = false;
	int uv_set_ = 0;
	// 1 点を選ぶと、つながっている島の全部を選ぶ。
	bool uv_islands_ = false;
	// 選んだ点にくっついている、ほかの面の点も一緒に選ぶ。
	bool uv_sticky_ = true;
	// 画面の真ん中に見えている所と、1 の長さが何ピクセルになるか。0 なら、全体が入るようにする。
	Vec2 uv_center_{0.5f, 0.5f};
	float uv_zoom_ = 0.0f;
	int uv_image_ = kNone;
	Projection uv_view_;
	ModalTransform uv_modal_;
	// 動かす前の UV。面ごと、角ごと。
	std::vector<std::vector<Vec2>> uv_before_;
	bool uv_boxing_ = false;
	ImVec2 uv_box_start_;

	// ---- 画像に塗る ----
	std::optional<TexturePainter> painter_;
	// ModelDocument::textures の番号。
	int paint_texture_ = kNone;
	bool paint_ready_ = false;
	std::string paint_problem_;
	std::vector<PaintTriangle> paint_triangles_;
	PaintCanvas canvas_;
	// まだグラフィックに写していない所。
	PixelRect upload_rect_;
	// 塗り始める前の画像と、この 1 回で塗った所。
	std::optional<RgbaImage> stroke_before_;
	PixelRect stroke_rect_;
	std::optional<Vec3> last_dab_;
	// UV の画面で塗っている。最後に押した所は画像の画素で持つ。
	bool uv_painting_ = false;
	// 塗る三角形を作ったときの version_。形や UV を直したら作り直す。
	int paint_mesh_version_ = -1;
	std::optional<Vec2> last_uv_dab_;
	std::uint32_t brush_face_ = 0;
	int paint_version_ = 0;
	int paint_committed_version_ = 0;
	std::optional<PaintRequest> paint_request_;
	int new_image_size_ = 1024;

	std::string message_;
	char search_[64] = {};
	bool open_search_ = false;
	bool open_delete_ = false;
	bool open_context_ = false;
};

}  // namespace dxe
