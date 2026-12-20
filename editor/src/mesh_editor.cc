// 編集モードの、状態と操作。画面を描くところは mesh_editor_ui.cc にある。

#include "mesh_editor.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "dxe/document_ops.h"
#include "dxe/skeleton.h"

namespace dxe
{

namespace
{

constexpr std::size_t kMaxSteps = 64;

const char* ToolName(MeshTool tool)
{
	switch (tool)
	{
		case MeshTool::kSculpt:
			return "スカルプト";
		case MeshTool::kVertexPaint:
			return "頂点カラー";
		case MeshTool::kWeightPaint:
			return "ウェイト";
		case MeshTool::kTexturePaint:
			return "画像に塗る";
		default:
			return "編集";
	}
}

}  // namespace

void MeshEditor::Begin(const ModelDocument& document, int mesh, MeshTool tool)
{
	MeshEditor fresh;
	fresh.uv_open_ = uv_open_;
	fresh.mode_ = mode_;
	*this = std::move(fresh);
	active_ = true;
	index_ = mesh;
	const Mesh& source = document.meshes[mesh];
	mesh_ = ToEditMesh(source);
	to_world_ = MeshToWorld(document, source);
	to_mesh_ = InverseAffine(to_world_);
	for (const EditBone& bone : mesh_.bones)
	{
		bone_names_.push_back(document.nodes[bone.node].name);
	}
	mirrored_bones_ = MirroredBones(document, mesh_.bones);
	RecalculateNormals(mesh_);
	history_ = {{"", std::make_shared<const EditMesh>(mesh_)}};
	SetTool(tool);
}

void MeshEditor::End()
{
	// 画面の使い方は、次に編集するときまで覚えておく。
	MeshEditor fresh;
	fresh.uv_open_ = uv_open_;
	fresh.mode_ = mode_;
	*this = std::move(fresh);
}

void MeshEditor::SetTool(MeshTool tool)
{
	FinishModal(false);
	FinishDrag(false);
	loop_cut_ = knife_ = boxing_ = circling_ = stroking_ = false;
	last_ = {};
	if (tool == MeshTool::kWeightPaint && mesh_.bones.empty())
	{
		message_ = "このメッシュには骨が付いていません。先に骨を付けてください";
		tool = MeshTool::kEdit;
	}
	if (tool == MeshTool::kTexturePaint && tool_ != tool)
	{
		// 塗る画像は、次に描くときに用意する。
		paint_ready_ = painter_.has_value();
	}
	last_dab_.reset();
	tool_ = tool;
}

void MeshEditor::Touch() { ++version_; }

void MeshEditor::Push(std::string name, std::shared_ptr<const ImagePatch> patch)
{
	history_.resize(position_ + 1);
	history_.push_back(
	    {std::move(name), std::make_shared<const EditMesh>(mesh_), std::move(patch)});
	if (history_.size() > kMaxSteps)
	{
		history_.erase(history_.begin());
	}
	position_ = history_.size() - 1;
	Touch();
}

void MeshEditor::Restore(const EditMesh& mesh)
{
	mesh_ = mesh;
	Touch();
}

void MeshEditor::Undo()
{
	FinishModal(false);
	FinishDrag(false);
	if (CanUndo())
	{
		if (history_[position_].patch)
		{
			ApplyPatch(*history_[position_].patch, false);
		}
		Restore(*history_[--position_].mesh);
		last_ = {};
	}
}

void MeshEditor::Redo()
{
	if (CanRedo())
	{
		Restore(*history_[++position_].mesh);
		if (history_[position_].patch)
		{
			ApplyPatch(*history_[position_].patch, true);
		}
		last_ = {};
	}
}

void MeshEditor::SetShape(int shape)
{
	if (shape == mesh_.active_shape)
	{
		return;
	}
	FinishModal(false);
	FinishDrag(false);
	last_ = {};
	SetActiveShape(mesh_, shape);
	RecalculateNormals(mesh_);
	Push(mesh_.active_shape == kNone ? std::string("基本の形を直す")
	                                 : "シェイプ「" + mesh_.shape_names[mesh_.active_shape] + "」を直す");
}

void MeshEditor::AddShape(const std::string& name)
{
	std::string unique = name;
	for (int i = 2; std::ranges::find(mesh_.shape_names, unique) != mesh_.shape_names.end(); ++i)
	{
		unique = name + std::to_string(i);
	}
	FinishModal(false);
	FinishDrag(false);
	last_ = {};
	SetActiveShape(mesh_, AddEditShape(mesh_, unique));
	RecalculateNormals(mesh_);
	Push("シェイプ「" + unique + "」を足す");
}

const Topology& MeshEditor::topology()
{
	if (!topology_ || topology_version_ != version_)
	{
		topology_.emplace(mesh_);
		topology_version_ = version_;
	}
	return *topology_;
}

MeshOpContext MeshEditor::Context() const
{
	const Vec3 right = Normalize(TransformDirection(view_.right(), to_mesh_));
	const Vec3 up = Normalize(TransformDirection(view_.up(), to_mesh_));
	return {mode_, right, up, uv_set_, mirrored_bones_};
}

float MeshEditor::Size() const
{
	Vec3 low{1e30f, 1e30f, 1e30f};
	Vec3 high{-1e30f, -1e30f, -1e30f};
	for (const EditVertex& vertex : mesh_.vertices)
	{
		const Vec3& p = vertex.position;
		low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
		high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
	}
	return std::max({high.x - low.x, high.y - low.y, high.z - low.z, 1e-3f});
}

Vec3 MeshEditor::SelectedCenter() const
{
	Vec3 sum;
	float count = 0.0f;
	for (const EditVertex& vertex : mesh_.vertices)
	{
		if (vertex.selected)
		{
			sum = sum + vertex.position;
			count += 1.0f;
		}
	}
	return TransformPoint(sum * (1.0f / std::max(count, 1.0f)), to_world_);
}

Vec3 MeshEditor::SelectedNormal() const
{
	Vec3 sum;
	for (const EditFace& face : mesh_.faces)
	{
		const bool touches = face.selected || std::ranges::any_of(
		                                          face.corners, [this](const EditCorner& c)
		                                          { return mesh_.vertices[c.vertex].selected; });
		if (touches)
		{
			sum = sum + FaceNormal(mesh_, face) * (face.selected ? 100.0f : 1.0f);
		}
	}
	return Normalize(TransformDirection(sum, to_world_));
}

Bounds MeshEditor::SelectedBounds() const
{
	const bool any = HasSelection(mesh_);
	Bounds bounds;
	for (const EditVertex& vertex : mesh_.vertices)
	{
		if (any && !vertex.selected)
		{
			continue;
		}
		const Vec3 p = TransformPoint(vertex.position, to_world_);
		if (!bounds.valid)
		{
			bounds = {p, p, true};
		}
		bounds.min = {std::min(bounds.min.x, p.x), std::min(bounds.min.y, p.y),
		              std::min(bounds.min.z, p.z)};
		bounds.max = {std::max(bounds.max.x, p.x), std::max(bounds.max.y, p.y),
		              std::max(bounds.max.z, p.z)};
	}
	// 1 点だけを選んでいるときに、近づきすぎないようにする。
	const float margin = Size() * 0.02f;
	bounds.min = bounds.min - Vec3{margin, margin, margin};
	bounds.max = bounds.max + Vec3{margin, margin, margin};
	return bounds;
}

void MeshEditor::Run(const MeshOperator& op)
{
	const auto before = std::make_shared<const EditMesh>(mesh_);
	const MeshOpParams params = op.defaults ? op.defaults(Size()) : MeshOpParams{};
	if (op.follow_up == OpFollowUp::kDragAmount)
	{
		BeginDrag(op);
		return;
	}
	if (!op.run(mesh_, params, Context()))
	{
		mesh_ = *before;
		message_ = std::string(op.name) + ": 今選んでいるところには使えません";
		return;
	}
	const bool select_only = std::string_view(op.menu) == "選ぶ";
	if (!select_only)
	{
		RecalculateNormals(mesh_);
	}
	Push(op.name);
	last_ = op.params.empty() ? LastOperator{} : LastOperator{op, params, before, position_};
	if (op.follow_up != OpFollowUp::kNone)
	{
		BeginModal(TransformKind::kMove, op.name, op.follow_up == OpFollowUp::kMoveAlongNormal);
	}
}

std::optional<EditMesh> MeshEditor::Separate()
{
	const bool has_faces = std::ranges::any_of(mesh_.faces, &EditFace::selected);
	const bool all = std::ranges::all_of(mesh_.faces, &EditFace::selected);
	if (!has_faces || all)
	{
		message_ = all ? "全部を選んでいるので、分けるものがありません" : "分ける面を選んでください";
		return std::nullopt;
	}
	EditMesh taken = TakeSelected(mesh_);
	Push("分ける");
	return taken;
}

void MeshEditor::AssignMaterial(std::uint32_t slot, int material)
{
	if (slot >= mesh_.materials.size())
	{
		slot = static_cast<std::uint32_t>(mesh_.materials.size());
		mesh_.materials.push_back(material);
	}
	if (SetMaterial(mesh_, slot))
	{
		Push("マテリアルを付ける");
	}
}

// ---- 動かす・回す・拡大する ----

void MeshEditor::BeginModal(TransformKind kind, std::string name, bool along_normal)
{
	FinishDrag(false);
	moving_.clear();
	std::vector<Vec3> anchors;
	for (std::uint32_t v = 0; v < mesh_.vertices.size(); ++v)
	{
		if (mesh_.vertices[v].selected)
		{
			moving_.push_back({v, mesh_.vertices[v].position, 1.0f});
			anchors.push_back(mesh_.vertices[v].position);
		}
	}
	if (moving_.empty())
	{
		return;
	}
	if (mirror_x_)
	{
		// 反対側の、同じ場所にある頂点も一緒に動かす。
		const float tolerance = Size() * 1e-4f;
		const auto key = [tolerance](const Vec3& p)
		{
			return std::array{std::lround(p.x / tolerance / 4.0f), std::lround(p.y / tolerance / 4.0f),
			                  std::lround(p.z / tolerance / 4.0f)};
		};
		std::map<std::array<long, 3>, std::uint32_t> places;
		for (std::uint32_t v = 0; v < mesh_.vertices.size(); ++v)
		{
			places.try_emplace(key(mesh_.vertices[v].position), v);
		}
		for (Moving& moving : moving_)
		{
			const Vec3& p = moving.position;
			const auto it = places.find(key({-p.x, p.y, p.z}));
			if (it != places.end() && !mesh_.vertices[it->second].selected)
			{
				moving.mirror = it->second;
			}
		}
	}
	if (proportional_)
	{
		if (proportional_radius_ <= 0.0f)
		{
			proportional_radius_ = Size() * 0.15f;
		}
		for (std::uint32_t v = 0; v < mesh_.vertices.size(); ++v)
		{
			const EditVertex& vertex = mesh_.vertices[v];
			if (vertex.selected || vertex.hidden)
			{
				continue;
			}
			float nearest = 1e30f;
			for (const Vec3& anchor : anchors)
			{
				nearest = std::min(nearest, Length(vertex.position - anchor));
			}
			moving_.push_back({v, vertex.position, 0.0f});
			moving_.back().distance = nearest;
		}
	}
	std::array<Vec3, 3> axes = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
	if (along_normal)
	{
		axes[2] = SelectedNormal();
		axes[0] = Normalize(Cross(std::abs(axes[2].y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, axes[2]));
		axes[1] = Cross(axes[2], axes[0]);
	}
	modal_.Begin(kind, SelectedCenter(), view_, mouse_x_, mouse_y_, axes);
	modal_.SetSnapStep(std::pow(10.0f, std::floor(std::log10(Size() * 0.2f))));
	if (along_normal)
	{
		modal_.SetAxis(2);
	}
	modal_name_ = std::move(name);
	finish_on_release_ = false;
	UpdateModal();
}

void MeshEditor::UpdateModal()
{
	const Mat4 move = to_world_ * modal_.matrix() * to_mesh_;
	for (const Moving& moving : moving_)
	{
		const float amount = moving.distance > 0.0f
		                         ? BrushFalloff(moving.distance, proportional_radius_)
		                         : moving.amount;
		const Vec3 position =
		    Lerp(moving.position, TransformPoint(moving.position, move), amount);
		mesh_.vertices[moving.vertex].position = position;
		if (moving.mirror != kNoMirror)
		{
			mesh_.vertices[moving.mirror].position = {-position.x, position.y, position.z};
		}
	}
	Touch();
}

void MeshEditor::FinishModal(bool confirmed)
{
	if (!modal_.active())
	{
		return;
	}
	modal_.End();
	const bool part_of_operator = position_ > 0 && history_[position_].name == modal_name_;
	if (!confirmed)
	{
		// 押し出しなどのあとの移動をやめても、Blender と同じく操作そのものは残る。
		Restore(*history_[position_].mesh);
		return;
	}
	RecalculateNormals(mesh_);
	if (part_of_operator)
	{
		// 操作と移動を、元に戻すの 1 回分にまとめる。
		history_[position_].mesh = std::make_shared<const EditMesh>(mesh_);
		Touch();
	}
	else
	{
		Push(modal_name_);
	}
	last_ = {};
}

// ---- マウスで量を決める操作 (ベベル・差し込みなど) ----

void MeshEditor::BeginDrag(const MeshOperator& op)
{
	FinishModal(false);
	MeshOpParams params = op.defaults ? op.defaults(Size()) : MeshOpParams{};
	EditMesh trial = mesh_;
	MeshOpParams probe = params;
	probe.amount = Size() * 1e-3f;
	if (!op.run(trial, probe, Context()))
	{
		message_ = std::string(op.name) + ": 今選んでいるところには使えません";
		return;
	}
	last_ = {op, params, std::make_shared<const EditMesh>(mesh_), position_};
	dragging_ = true;
	drag_x_ = mouse_x_;
	drag_y_ = mouse_y_;
}

void MeshEditor::UpdateDrag()
{
	const float pixel = view_.PixelSize(SelectedCenter()) /
	                    std::max(Length(TransformDirection({1, 0, 0}, to_world_)), 1e-6f);
	const ParamInfo& info = last_.op->params[0];
	const float amount = (mouse_x_ - drag_x_) * pixel;
	last_.params.amount = std::max(amount, info.min);
	mesh_ = *last_.before;
	last_.op->run(mesh_, last_.params, Context());
	Touch();
}

void MeshEditor::FinishDrag(bool confirmed)
{
	if (!dragging_)
	{
		return;
	}
	dragging_ = false;
	if (!confirmed || last_.params.amount == 0.0f)
	{
		Restore(*last_.before);
		last_ = {};
		return;
	}
	RecalculateNormals(mesh_);
	Push(last_.op->name);
	last_.position = position_;
}

void MeshEditor::RerunLast()
{
	mesh_ = *last_.before;
	if (!last_.op->run(mesh_, last_.params, Context()))
	{
		mesh_ = *last_.before;
	}
	RecalculateNormals(mesh_);
	history_.resize(last_.position + 1);
	history_[last_.position].mesh = std::make_shared<const EditMesh>(mesh_);
	position_ = last_.position;
	Touch();
}

// ---- ループカットとナイフ ----

void MeshEditor::PreviewLoopCut()
{
	loop_preview_.clear();
	if (!loop_edge_)
	{
		return;
	}
	EditMesh trial = mesh_;
	if (LoopCut(trial, *loop_edge_, loop_cuts_, 0.0f))
	{
		for (const EdgeKey edge : trial.selected_edges)
		{
			loop_preview_.push_back(
			    {TransformPoint(trial.vertices[EdgeA(edge)].position, to_world_),
			     TransformPoint(trial.vertices[EdgeB(edge)].position, to_world_)});
		}
	}
}

void MeshEditor::ApplyLoopCut()
{
	const EdgeKey edge = *loop_edge_;
	MeshOperator op{.id = "loop_cut", .name = "ループカット", .menu = "辺"};
	op.params = {{.label = "本数", .kind = ParamKind::kCount, .integer = &MeshOpParams::count, .min = 1, .max = 64},
	             {.label = "ずらす", .kind = ParamKind::kFactor, .number = &MeshOpParams::amount, .min = -1, .max = 1}};
	op.run = [edge](EditMesh& mesh, const MeshOpParams& p, const MeshOpContext&)
	{ return LoopCut(mesh, edge, p.count, p.amount); };
	const auto before = std::make_shared<const EditMesh>(mesh_);
	const MeshOpParams params{.count = loop_cuts_};
	loop_cut_ = false;
	loop_preview_.clear();
	if (!op.run(mesh_, params, Context()))
	{
		message_ = "ここには輪を入れられません (四角形が続くところで使えます)";
		return;
	}
	mode_ = SelectMode::kEdge;
	RecalculateNormals(mesh_);
	Push(op.name);
	last_ = {op, params, before, position_};
}

void MeshEditor::ApplyKnife()
{
	knife_ = false;
	bool any = false;
	std::unordered_set<EdgeKey> cut;
	for (std::size_t i = 0; i + 1 < knife_points_.size(); ++i)
	{
		const ImVec2 a = knife_points_[i];
		const ImVec2 b = knife_points_[i + 1];
		const Ray first = view_.RayAt(a.x, a.y);
		const Ray second = view_.RayAt(b.x, b.y);
		const Vec3 normal = view_.orthographic()
		                        ? Cross(view_.forward(), second.origin - first.origin)
		                        : Cross(first.direction, second.direction);
		if (Length(normal) < 1e-9f)
		{
			continue;
		}
		const ScreenMesh screen(mesh_, to_world_, view_, xray_);
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		CutFilter filter;
		filter.point = [&](const Vec3& p)
		{
			const Vec3 world = TransformPoint(p, to_world_);
			const auto point = view_.ToScreen(world);
			if (!point)
			{
				return false;
			}
			const float t = ((point->x - a.x) * dx + (point->y - a.y) * dy) / (dx * dx + dy * dy);
			return t >= -0.01f && t <= 1.01f && screen.IsPointVisible(world);
		};
		filter.face = [&](std::uint32_t f)
		{
			if (xray_)
			{
				return true;
			}
			const EditFace& face = mesh_.faces[f];
			const Vec3 center = TransformPoint(FaceCenter(mesh_, face), to_world_);
			const Vec3 to_face =
			    view_.orthographic() ? view_.forward() : Normalize(center - view_.eye());
			return Dot(TransformDirection(FaceNormal(mesh_, face), to_world_), to_face) < 0.0f;
		};
		Vec3 mesh_normal;
		const auto& m = to_world_.m;
		mesh_normal.x = m[0][0] * normal.x + m[0][1] * normal.y + m[0][2] * normal.z;
		mesh_normal.y = m[1][0] * normal.x + m[1][1] * normal.y + m[1][2] * normal.z;
		mesh_normal.z = m[2][0] * normal.x + m[2][1] * normal.y + m[2][2] * normal.z;
		EditMesh work = mesh_;
		if (CutByPlane(work, TransformPoint(first.origin, to_mesh_), mesh_normal, filter))
		{
			cut.insert(work.selected_edges.begin(), work.selected_edges.end());
			mesh_ = std::move(work);
			any = true;
		}
	}
	knife_points_.clear();
	if (!any)
	{
		message_ = "切れるところがありませんでした。辺を横切るように線を引いてください";
		return;
	}
	mode_ = SelectMode::kEdge;
	mesh_.selected_edges = std::move(cut);
	const Topology after(mesh_);
	std::erase_if(mesh_.selected_edges, [&after](EdgeKey e) { return !after.edges.contains(e); });
	FlushSelection(mesh_, SelectMode::kEdge);
	RecalculateNormals(mesh_);
	Push("ナイフ");
	last_ = {};
}

// ---- ブラシ ----

void MeshEditor::StrokeAt(const Vec3& world, const Vec3& world_drag, bool invert, bool smooth)
{
	const float scale = std::max(Length(TransformDirection({1, 0, 0}, to_world_)), 1e-6f);
	BrushTip tip;
	tip.center = TransformPoint(world, to_mesh_);
	tip.radius = brush_pixels_ * view_.PixelSize(world) / scale;
	tip.strength = brush_strength_;
	tip.invert = invert;
	const Vec3 drag = TransformDirection(world_drag, to_mesh_);
	if (tool_ == MeshTool::kTexturePaint)
	{
		if (brush_face_ < mesh_.faces.size())
		{
			PaintStroke(tip, FaceNormal(mesh_, mesh_.faces[brush_face_]));
		}
		return;
	}
	// 頂点の数は変わらないので、つながりの表は使い回せる。
	const Topology& links = topology();
	const auto apply = [&](const BrushTip& at, const Vec3& move, int bone)
	{
		if (tool_ == MeshTool::kSculpt)
		{
			Sculpt(mesh_, links, smooth ? SculptKind::kSmooth : sculpt_, at, move);
		}
		else if (tool_ == MeshTool::kVertexPaint)
		{
			PaintColor(mesh_, at, brush_color_);
		}
		else
		{
			PaintWeight(mesh_, links, smooth ? WeightBrush::kSmooth : weight_brush_, at, bone,
			            brush_weight_);
		}
	};
	apply(tip, drag, brush_bone_);
	if (mirror_x_)
	{
		BrushTip other = tip;
		other.center.x = -other.center.x;
		const int bone = mirrored_bones_.empty() ? brush_bone_ : mirrored_bones_[brush_bone_];
		apply(other, {-drag.x, drag.y, drag.z}, bone);
	}
	Touch();
	topology_version_ = version_;
}

void MeshEditor::EndStroke()
{
	if (!stroking_)
	{
		return;
	}
	stroking_ = false;
	if (tool_ == MeshTool::kTexturePaint)
	{
		FinishPaintStroke();
		return;
	}
	if (tool_ == MeshTool::kSculpt)
	{
		RecalculateNormals(mesh_);
	}
	Push(ToolName(tool_));
}

}  // namespace dxe
