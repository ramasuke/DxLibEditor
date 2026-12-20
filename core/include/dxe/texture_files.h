#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/result.h"

namespace dxe
{

// 書き出す .mv1 の隣に、画像をどう置くか。
struct TexturePlan
{
	struct Copy
	{
		int texture = kNone;
		std::filesystem::path destination;
		// コピーではなく、PNG に直して置く。
		bool convert_to_png = false;
		// テクスチャのアルファ用の画像 (AlphaImageOf) を置く。
		bool alpha = false;
	};

	// ModelDocument::textures ごとの、.mv1 に書く相対パス。
	// どのマテリアルも使っていない画像と、DX ライブラリが開けない画像は空。
	std::vector<std::string> paths;
	// 同じく、アルファ用の画像の相対パス。無ければ空。
	std::vector<std::string> alpha_paths;
	std::vector<Copy> copies;
	// 見つからなかった画像。パスだけを書く。
	std::vector<int> missing;
};

// .mv1 と同じフォルダより下にもうある画像は、コピーせずにその場所を使う。
// それ以外は folder にコピーする。名前が重なるときは番号を付ける。
// 開けない形式の画像を指すと .mv1 ごと読み込めなくなるので、PNG に直すか、外す。
TexturePlan PlanTextures(const ModelDocument& document,
                         const std::filesystem::path& output_directory,
                         const std::filesystem::path& folder);
Result<void> CopyTextures(const ModelDocument& document, const TexturePlan& plan);

enum class ImageSupport
{
	// DX ライブラリがそのまま開ける。
	kLoadable,
	// 書き出すときに PNG に直せる。
	kConvertible,
	kUnsupported,
};

struct RgbaImage
{
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> pixels;
};
// kConvertible の画像を読む。PNG・JPEG・BMP・TGA も読める。
Result<RgbaImage> DecodeImage(const Texture& texture);
// PNG のファイルの中身にする。
std::vector<std::uint8_t> EncodePng(const RgbaImage& image);
// 画像のファイルか、埋め込まれた画像の中身。
Result<std::vector<std::uint8_t>> ReadImageBytes(const Texture& texture);

// ファイルは拡張子で、埋め込まれた画像は中身で見る。
ImageSupport GetImageSupport(const Texture& texture);
// 中身の先頭を見て、拡張子 (".png" など) を決める。分からなければ空。
std::string ImageExtension(const std::vector<std::uint8_t>& bytes);

}  // namespace dxe
