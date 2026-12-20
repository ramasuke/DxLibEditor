// 画像に直接塗るモード。
#include <algorithm>
#include <cmath>
#include <format>

#include "dxe/text.h"
#include "imgui_layer.h"
#include "mesh_editor.h"

namespace dxe
{

// ---- PaintCanvas ----

PaintCanvas::PaintCanvas(PaintCanvas&& other) noexcept
    : base_(std::exchange(other.base_, BASEIMAGE{})),
      graph_(std::exchange(other.graph_, -1)),
      view_(std::exchange(other.view_, nullptr)),
      viewed_texture_(std::exchange(other.viewed_texture_, nullptr))
{
}

PaintCanvas& PaintCanvas::operator=(PaintCanvas&& other) noexcept
{
	if (this != &other)
	{
		Reset();
		base_ = std::exchange(other.base_, BASEIMAGE{});
		graph_ = std::exchange(other.graph_, -1);
		view_ = std::exchange(other.view_, nullptr);
		viewed_texture_ = std::exchange(other.viewed_texture_, nullptr);
	}
	return *this;
}

ID3D11ShaderResourceView* PaintCanvas::view()
{
	if (graph_ < 0)
	{
		return nullptr;
	}
	const void* texture = DxLib::GetGraphID3D11Texture2D(graph_);
	if (view_ == nullptr || texture != viewed_texture_)
	{
		ReleaseViewLater(std::exchange(view_, nullptr));
		view_ = CreateView(graph_);
		viewed_texture_ = texture;
	}
	return view_;
}

void PaintCanvas::Reset()
{
	ReleaseViewLater(std::exchange(view_, nullptr));
	viewed_texture_ = nullptr;
	if (graph_ >= 0)
	{
		DxLib::DeleteGraph(graph_);
		graph_ = -1;
	}
	if (base_.GraphData != nullptr)
	{
		DxLib::ReleaseBaseImage(&base_);
	}
	base_ = {};
}

void PaintCanvas::Update(const RgbaImage& image, const PixelRect& rect)
{
	PixelRect copy = rect;
	if (base_.Width != image.width || base_.Height != image.height)
	{
		Reset();
		if (DxLib::CreateARGB8ColorBaseImage(image.width, image.height, &base_) < 0)
		{
			base_ = {};
			return;
		}
		copy = {0, 0, image.width, image.height};
	}
	for (int y = copy.top; y < copy.bottom; ++y)
	{
		auto* row = static_cast<std::uint8_t*>(base_.GraphData) + y * base_.Pitch + copy.left * 4;
		const std::uint8_t* from =
		    &image.pixels[(static_cast<std::size_t>(y) * image.width + copy.left) * 4];
		for (int x = copy.left; x < copy.right; ++x, row += 4, from += 4)
		{
			row[0] = from[2];
			row[1] = from[1];
			row[2] = from[0];
			row[3] = from[3];
		}
	}
	if (graph_ < 0)
	{
		graph_ = DxLib::CreateGraphFromBaseImage(&base_);
	}
	else
	{
		DxLib::ReCreateGraphFromBaseImage(&base_, graph_);
	}
}

// ---- MeshEditor ----

std::vector<int> MeshEditor::PaintableTextures(const ModelDocument& document) const
{
	std::vector<int> out;
	for (const int material : mesh_.materials)
	{
		if (material < 0 || material >= static_cast<int>(document.materials.size()))
		{
			continue;
		}
		const int texture = document.materials[material].texture(TextureSlot::kDiffuse);
		if (texture != kNone && std::ranges::find(out, texture) == out.end())
		{
			out.push_back(texture);
		}
	}
	return out;
}

void MeshEditor::SetupTexturePaint(const ModelDocument& document)
{
	paint_ready_ = true;
	painter_.reset();
	paint_triangles_.clear();
	paint_problem_.clear();
	canvas_.Reset();
	const std::vector<int> textures = PaintableTextures(document);
	if (textures.empty())
	{
		paint_texture_ = kNone;
		paint_problem_ = "このメッシュのマテリアルには画像がありません。下の「画像を作る」で作ってから塗ってください";
		return;
	}
	if (std::ranges::find(textures, paint_texture_) == textures.end())
	{
		paint_texture_ = textures.front();
	}
	const Texture& texture = document.textures[paint_texture_];
	auto image = DecodeImage(texture);
	if (!image)
	{
		paint_problem_ =
		    texture.available()
		        ? "この形式の画像には塗れません。PNG などに直してから塗ってください"
		        : "画像が見つからないので塗れません。「画像」のパネルでつないでください";
		return;
	}
	painter_.emplace(std::move(*image));
	upload_rect_ = {0, 0, painter_->image().width, painter_->image().height};
	RefreshPaintTriangles(document);
}

void MeshEditor::RefreshPaintTriangles(const ModelDocument& document)
{
	paint_mesh_version_ = version_;
	paint_problem_.clear();
	std::vector<bool> faces(mesh_.faces.size(), false);
	bool has_uv = false;
	for (std::size_t f = 0; f < mesh_.faces.size(); ++f)
	{
		const EditFace& face = mesh_.faces[f];
		const int material =
		    face.material < mesh_.materials.size() ? mesh_.materials[face.material] : kNone;
		faces[f] = material != kNone &&
		           document.materials[material].texture(TextureSlot::kDiffuse) == paint_texture_;
		if (faces[f] && !has_uv)
		{
			const Vec2 first = face.corners.front().uv[0];
			has_uv = std::ranges::any_of(face.corners, [&first](const EditCorner& corner)
			                             { return !(corner.uv[0] == first); });
		}
	}
	if (!has_uv)
	{
		paint_problem_ = "UV がありません。形の編集で UV を展開してから塗ってください";
	}
	paint_triangles_ = MakePaintTriangles(mesh_, faces, 0);
	if (has_uv && UvOverlap(paint_triangles_) > 1.05f)
	{
		paint_problem_ = "UV が重なっています。重なった所に塗ると、ほかの場所にも同じ色が付きます。"
		                 "形の編集で UV を展開すると直ります";
	}
}

void MeshEditor::PaintStroke(const BrushTip& tip, const Vec3& normal)
{
	if (!painter_)
	{
		return;
	}
	// 筆の大きさの 1/4 ごとに押す。止めている間は塗り重ねない。
	const float spacing = std::max(tip.radius * 0.25f, 1e-5f);
	std::vector<Vec3> centers;
	if (!last_dab_)
	{
		centers.push_back(tip.center);
	}
	else
	{
		const Vec3 move = tip.center - *last_dab_;
		const float length = Length(move);
		if (length < spacing)
		{
			return;
		}
		const int steps = std::min(static_cast<int>(length / spacing), 256);
		for (int i = 1; i <= steps; ++i)
		{
			centers.push_back(*last_dab_ + move * (static_cast<float>(i) / steps));
		}
	}
	if (!stroke_before_)
	{
		stroke_before_ = painter_->image();
	}
	for (const Vec3& center : centers)
	{
		BrushTip at = tip;
		at.center = center;
		PixelRect painted = painter_->Dab(paint_triangles_, at, normal, brush_color_);
		if (mirror_x_)
		{
			at.center.x = -at.center.x;
			painted.Include(
			    painter_->Dab(paint_triangles_, at, {-normal.x, normal.y, normal.z}, brush_color_));
		}
		stroke_rect_.Include(painted);
		upload_rect_.Include(painted);
	}
	last_dab_ = tip.center;
}

void MeshEditor::FinishPaintStroke()
{
	if (!stroke_rect_.empty() && painter_ && stroke_before_)
	{
		auto patch = std::make_shared<ImagePatch>();
		patch->rect = stroke_rect_;
		patch->before = CopyPixels(*stroke_before_, stroke_rect_);
		patch->after = painter_->Copy(stroke_rect_);
		Push("画像に塗る", std::move(patch));
		++paint_version_;
	}
	stroke_before_.reset();
	stroke_rect_ = {};
	last_dab_.reset();
	last_uv_dab_.reset();
}

void MeshEditor::SyncCanvas()
{
	if (painter_ && !upload_rect_.empty())
	{
		canvas_.Update(painter_->image(), upload_rect_);
		upload_rect_ = {};
	}
}

void MeshEditor::HandleUvPaint(const ImVec2& origin, const ImVec2& size, bool hovered)
{
	if (!painter_)
	{
		return;
	}
	const ImGuiIO& io = ImGui::GetIO();
	const Vec2 uv{uv_center_.x + (io.MousePos.x - origin.x - size.x * 0.5f) / uv_zoom_,
	              uv_center_.y + (io.MousePos.y - origin.y - size.y * 0.5f) / uv_zoom_};
	const int width = painter_->image().width;
	const int height = painter_->image().height;
	if (hovered && !io.WantTextInput)
	{
		if (ImGui::IsKeyPressed(ImGuiKey_S, false) && (io.KeyMods & ImGuiMod_Mask_) == 0)
		{
			brush_color_ = painter_->ColorAt(uv);
		}
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			uv_painting_ = true;
			last_uv_dab_.reset();
		}
	}
	if (uv_painting_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		uv_painting_ = false;
		FinishPaintStroke();
		return;
	}
	if (!uv_painting_)
	{
		return;
	}
	// 筆の大きさは画面の画素で、3D のビューと同じ。画像の画素に直す。
	const float radius = brush_pixels_ / uv_zoom_ * static_cast<float>(width);
	const Vec2 at{uv.x * width, uv.y * height};
	std::vector<Vec2> centers;
	if (!last_uv_dab_)
	{
		centers.push_back(at);
	}
	else
	{
		const float spacing = std::max(radius * 0.25f, 0.5f);
		const Vec2 move{at.x - last_uv_dab_->x, at.y - last_uv_dab_->y};
		const float length = std::hypot(move.x, move.y);
		if (length < spacing)
		{
			return;
		}
		const int steps = std::min(static_cast<int>(length / spacing), 256);
		for (int i = 1; i <= steps; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(steps);
			centers.push_back({last_uv_dab_->x + move.x * t, last_uv_dab_->y + move.y * t});
		}
	}
	if (!stroke_before_)
	{
		stroke_before_ = painter_->image();
	}
	for (const Vec2& center : centers)
	{
		const PixelRect painted =
		    painter_->DabUv({center.x / width, center.y / height}, radius, brush_strength_,
		                    brush_color_);
		stroke_rect_.Include(painted);
		upload_rect_.Include(painted);
	}
	last_uv_dab_ = at;
}

void MeshEditor::ApplyPatch(const ImagePatch& patch, bool after)
{
	if (!painter_)
	{
		return;
	}
	painter_->Paste(patch.rect, after ? patch.after : patch.before);
	upload_rect_.Include(patch.rect);
	++paint_version_;
}

std::optional<MeshEditor::PaintedImage> MeshEditor::painted_image() const
{
	if (!painter_ || paint_texture_ == kNone || paint_version_ == paint_committed_version_)
	{
		return std::nullopt;
	}
	return PaintedImage{paint_texture_, &painter_->image()};
}

void MeshEditor::RestartPaint(int texture)
{
	// 渡した分は、もう元に戻せない (モデルの元に戻すで戻る)。
	for (Step& step : history_)
	{
		step.patch.reset();
	}
	paint_texture_ = texture;
	paint_ready_ = false;
	painter_.reset();
	canvas_.Reset();
	stroke_before_.reset();
	stroke_rect_ = {};
	upload_rect_ = {};
	last_dab_.reset();
}

void MeshEditor::DrawTexturePaintSection(const ModelDocument& document)
{
	ImGui::SeparatorText("塗る画像");
	const std::vector<int> textures = PaintableTextures(document);
	const auto label = [&document](int texture)
	{
		const Texture& t = document.textures[texture];
		const std::string& path = t.source_path.empty() ? t.name : t.source_path;
		const std::size_t slash = path.find_last_of("/\\");
		return slash == std::string::npos ? path : path.substr(slash + 1);
	};
	if (!textures.empty())
	{
		ImGui::SetNextItemWidth(-1);
		const std::string current = paint_texture_ == kNone ? std::string() : label(paint_texture_);
		if (ImGui::BeginCombo("##paint_texture", current.c_str()))
		{
			for (const int texture : textures)
			{
				ImGui::PushID(texture);
				if (ImGui::Selectable(label(texture).c_str(), texture == paint_texture_) &&
				    texture != paint_texture_)
				{
					paint_request_ = PaintRequest{PaintRequest::Kind::kSwitch, texture};
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		if (painter_)
		{
			ImGui::TextDisabled("%d x %d", painter_->image().width, painter_->image().height);
		}
	}
	if (!paint_problem_.empty())
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored({0.98f, 0.55f, 0.35f, 1.0f}, "%s", paint_problem_.c_str());
		ImGui::PopTextWrapPos();
	}
	// 画像の無いマテリアルがあれば、白い画像を作って付けられる。
	const bool missing = std::ranges::any_of(
	    mesh_.materials,
	    [&document](int material)
	    {
		    return material >= 0 && material < static_cast<int>(document.materials.size()) &&
		           document.materials[material].texture(TextureSlot::kDiffuse) == kNone;
	    });
	if (missing)
	{
		constexpr int kSizes[] = {256, 512, 1024, 2048};
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
		if (ImGui::BeginCombo("##size", std::format("{} x {}", new_image_size_, new_image_size_).c_str()))
		{
			for (const int size : kSizes)
			{
				if (ImGui::Selectable(std::format("{} x {}", size, size).c_str(),
				                      size == new_image_size_))
				{
					new_image_size_ = size;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		if (ImGui::Button("画像を作る"))
		{
			paint_request_ = PaintRequest{PaintRequest::Kind::kNewImage, kNone, new_image_size_};
		}
		ImGui::SetItemTooltip("画像の無いマテリアルに、白い画像を作って付けます");
	}
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextDisabled("塗った分は、モードを出るか保存すると、モデルに入ります");
	ImGui::PopTextWrapPos();
}

}  // namespace dxe
