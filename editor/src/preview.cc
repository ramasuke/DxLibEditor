#include "preview.h"

#include <algorithm>
#include <utility>

#include "DxLib.h"
#include "dxe/convert.h"
#include "dxe/read_mv1.h"

namespace dxe
{

Result<void> Preview::Build(const ModelDocument& document, const Recipe& recipe)
{
	// 物理の扱いは、読み込むときに決まる。
	DxLib::MV1SetLoadModelUsePhysicsMode(physics_ ? DX_LOADMODEL_PHYSICS_REALTIME
	                                              : DX_LOADMODEL_PHYSICS_LOADCALC);
	auto result = Make(document, recipe);
	DxLib::MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_LOADCALC);
	return result;
}

Result<void> Preview::Make(const ModelDocument& document, const Recipe& recipe)
{
	Mv1Model model;
	if (IsMv1(document.source))
	{
		auto loaded = LoadModel(document.source);
		if (!loaded)
		{
			return Error{loaded.error()};
		}
		std::vector<std::string> paths;
		std::vector<std::string> alpha_paths;
		for (const Texture& texture : document.textures)
		{
			paths.push_back(texture.source_path);
			alpha_paths.push_back(texture.alpha_source_path);
		}
		const auto written = WriteMaterials(*loaded, document, paths, alpha_paths);
		if (!written)
		{
			return written;
		}
		model = std::move(*loaded);
	}
	else
	{
		BuildOptions options;
		options.load_textures = false;
		options.rebuild_normals = recipe.rebuild_normals;
		options.smoothing_angle_degrees = recipe.smoothing_angle;
		for (std::size_t i = 0; i < document.textures.size(); ++i)
		{
			// 画像はこのあと自分で渡す。ここでは番号が変わらないように、名前だけを付ける。
			options.texture_paths.push_back("texture" + std::to_string(i));
		}
		auto built = BuildModel(document, options);
		if (!built)
		{
			return Error{built.error()};
		}
		model = std::move(*built);

		images_.BeginUse();
		for (std::size_t i = 0; i < document.textures.size(); ++i)
		{
			const ImageCache::Image& image = images_.Get(document.textures[i]);
			DxLib::MV1SetTextureGraphHandle(model.handle(), static_cast<int>(i), image.handle,
			                                image.transparent);
		}
		images_.EndUse();
	}
	model_ = std::move(model);
	attached_ = -1;
	clip_ = kNone;
	posed_ = false;
	return {};
}

void Preview::UpdateMaterials(const std::vector<Material>& materials)
{
	if (has_model())
	{
		WriteMaterialValues(model_, materials);
	}
}

void Preview::Clear()
{
	model_.reset();
	attached_ = -1;
	clip_ = kNone;
	images_.BeginUse();
	images_.EndUse();
}

void Preview::SetAnimation(int index, float time)
{
	if (!has_model())
	{
		return;
	}
	if (std::exchange(posed_, false))
	{
		for (int i = 0; i < DxLib::MV1GetFrameNum(handle()); ++i)
		{
			DxLib::MV1ResetFrameUserLocalMatrix(handle(), i);
		}
		for (int i = 0; i < DxLib::MV1GetShapeNum(handle()); ++i)
		{
			DxLib::MV1SetShapeRate(handle(), i, 0.0f, DX_MV1_SHAPERATE_ADD);
		}
	}
	if (index != clip_)
	{
		if (attached_ >= 0)
		{
			DxLib::MV1DetachAnim(handle(), attached_);
		}
		attached_ = index == kNone ? -1 : DxLib::MV1AttachAnim(handle(), index);
		clip_ = index;
	}
	if (attached_ >= 0)
	{
		DxLib::MV1SetAttachAnimTime(handle(), attached_, time);
	}
}

void Preview::StepPhysics(float seconds)
{
	if (physics_ && has_model())
	{
		// 止まっていた間の分を一度に進めると、剛体が飛ぶ。
		DxLib::MV1PhysicsCalculation(handle(), std::clamp(seconds, 0.0f, 0.1f) * 1000.0f);
	}
}

void Preview::ResetPhysics()
{
	if (physics_ && has_model())
	{
		DxLib::MV1PhysicsResetState(handle());
	}
}

std::vector<Mat4> Preview::WorldMatrices() const
{
	std::vector<Mat4> out;
	if (!has_model())
	{
		return out;
	}
	const int count = DxLib::MV1GetFrameNum(handle());
	out.resize(count);
	for (int i = 0; i < count; ++i)
	{
		const MATRIX m = DxLib::MV1GetFrameLocalWorldMatrix(handle(), i);
		for (int r = 0; r < 4; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				out[i].m[r][c] = m.m[r][c];
			}
		}
	}
	return out;
}

void Preview::SetPose(const std::vector<Mat4>& locals, const std::vector<float>& shape_weights)
{
	if (!has_model() || static_cast<int>(locals.size()) != DxLib::MV1GetFrameNum(handle()))
	{
		return;
	}
	SetAnimation(kNone, 0.0f);
	posed_ = true;
	for (int i = 0; i < static_cast<int>(locals.size()); ++i)
	{
		MATRIX m;
		for (int r = 0; r < 4; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				m.m[r][c] = locals[i].m[r][c];
			}
		}
		DxLib::MV1SetFrameUserLocalMatrix(handle(), i, m);
	}
	const int shapes = DxLib::MV1GetShapeNum(handle());
	for (int i = 0; i < std::min(shapes, static_cast<int>(shape_weights.size())); ++i)
	{
		DxLib::MV1SetShapeRate(handle(), i, shape_weights[i], DX_MV1_SHAPERATE_OVERWRITE);
	}
}

}  // namespace dxe
