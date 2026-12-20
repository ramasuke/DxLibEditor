#include "dxe/mv1_model.h"

#include <d3d11.h>

#include <utility>

#include "DxLib.h"
#include "dxe/text.h"

namespace dxe
{

Mv1Model::Mv1Model(Mv1Model&& other) noexcept : handle_(std::exchange(other.handle_, -1)) {}

Mv1Model& Mv1Model::operator=(Mv1Model&& other) noexcept
{
	std::swap(handle_, other.handle_);
	return *this;
}

Mv1Model::~Mv1Model() { reset(); }

void Mv1Model::reset()
{
	if (handle_ >= 0)
	{
		DxLib::MV1DeleteModel(handle_);
		handle_ = -1;
		// Direct3D は、捨てた画像のメモリを次に画面を出すときまで返さない。画面を出さずに
		// たくさんのモデルを続けて扱うと足りなくなるので、ここで返させる。
		auto* context = static_cast<ID3D11DeviceContext*>(
		    const_cast<void*>(DxLib::GetUseDirect3D11DeviceContext()));
		if (context != nullptr)
		{
			context->Flush();
		}
	}
}

Result<Mv1Model> LoadModel(const std::filesystem::path& path, bool load_textures)
{
	DxLib::MV1SetLoadModelTextureLoad(load_textures ? TRUE : FALSE);
	Mv1Model model(DxLib::MV1LoadModel(path.c_str()));
	DxLib::MV1SetLoadModelTextureLoad(TRUE);
	if (!model)
	{
		return Error{"モデルを読み込めませんでした: " + PathToUtf8(path)};
	}
	return model;
}

Result<void> SaveModel(const Mv1Model& model,
                       const std::filesystem::path& path,
                       const SaveOptions& options)
{
	int type = MV1_SAVETYPE_NORMAL;
	if (options.content == SaveContent::kMeshOnly)
	{
		type = MV1_SAVETYPE_MESH;
	}
	else if (options.content == SaveContent::kAnimationOnly)
	{
		type = MV1_SAVETYPE_ANIM;
	}
	const int result = DxLib::MV1SaveModelToMV1File(model.handle(), path.c_str(), type, -1, TRUE,
	                                                options.normal_8bit, options.position_16bit,
	                                                options.weight_8bit, options.animation_16bit);
	// 失敗しても 0 が返ることがあるので、ファイルができたかも見る。
	std::error_code error;
	if (result != 0 || std::filesystem::file_size(path, error) == 0 || error)
	{
		return Error{"保存できませんでした: " + PathToUtf8(path)};
	}
	return {};
}

}  // namespace dxe
