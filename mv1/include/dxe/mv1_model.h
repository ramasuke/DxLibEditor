#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/result.h"
#include "dxe/save_options.h"

namespace dxe
{

// DX ライブラリのモデルハンドルを持つ。
class Mv1Model
{
public:
	Mv1Model() = default;
	explicit Mv1Model(int handle) : handle_(handle) {}
	Mv1Model(Mv1Model&& other) noexcept;
	Mv1Model& operator=(Mv1Model&& other) noexcept;
	~Mv1Model();

	int handle() const { return handle_; }
	explicit operator bool() const { return handle_ >= 0; }
	void reset();

private:
	int handle_ = -1;
};

struct BuildOptions
{
	// テクスチャのパスの起点。
	std::filesystem::path base_directory;
	// ModelDocument::textures ごとの、base_directory からのパス。空のものは張らない。
	std::vector<std::string> texture_paths;
	// 同じく、アルファ用の画像のパス。空のものは付けない。
	std::vector<std::string> alpha_paths;
	// false のときは画像を開かず、パスだけを記録する。画像が見つからなくてもパスが残るので、
	// 書き出すときはこちらを使う。
	bool load_textures = true;
	// 読み込んだ法線を捨てて、面の形から作り直す。
	bool rebuild_normals = false;
	float smoothing_angle_degrees = 89.5f;
};

// DxLibRuntime を始めてから呼ぶ。
Result<Mv1Model> BuildModel(const ModelDocument& document, const BuildOptions& options);
// load_textures が false なら、画像を開かずに読む。
Result<Mv1Model> LoadModel(const std::filesystem::path& path, bool load_textures = true);
Result<void> SaveModel(const Mv1Model& model,
                       const std::filesystem::path& path,
                       const SaveOptions& options);

}  // namespace dxe
