#include "image_cache.h"

#include <d3d11.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "DxLib.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"
#include "imgui_layer.h"

namespace dxe
{

namespace
{

// ファイルが変わったら、別の画像として扱う。
std::string KeyOf(const Texture& texture)
{
	const auto file_key = [](const std::filesystem::path& file)
	{
		std::error_code error;
		const auto time = std::filesystem::last_write_time(file, error);
		return PathToUtf8(file) + "|" + std::to_string(time.time_since_epoch().count());
	};
	std::string key =
	    texture.file.empty()
	        ? "embedded:" + std::to_string(reinterpret_cast<std::uintptr_t>(texture.embedded.get()))
	        : file_key(texture.file);
	if (!texture.alpha_file.empty())
	{
		key += "|alpha:" + file_key(texture.alpha_file);
	}
	return key;
}

bool ToBaseImage(const RgbaImage& source, BASEIMAGE& out)
{
	if (DxLib::CreateARGB8ColorBaseImage(source.width, source.height, &out) < 0)
	{
		return false;
	}
	for (int y = 0; y < source.height; ++y)
	{
		auto* row = static_cast<std::uint8_t*>(out.GraphData) + y * out.Pitch;
		const std::uint8_t* from =
		    source.pixels.data() + static_cast<std::size_t>(y) * source.width * 4;
		for (int x = 0; x < source.width; ++x, row += 4, from += 4)
		{
			row[0] = from[2];
			row[1] = from[1];
			row[2] = from[0];
			row[3] = from[3];
		}
	}
	return true;
}

// 画像を DX ライブラリの基本イメージにする。
bool LoadBaseImage(const Texture& texture, BASEIMAGE& out)
{
	if (GetImageSupport(texture) == ImageSupport::kConvertible)
	{
		const auto image = DecodeImage(texture);
		return image && ToBaseImage(*image, out);
	}
	const auto bytes = ReadImageBytes(texture);
	return bytes && !bytes->empty() &&
	       DxLib::CreateBaseImageToMem(bytes->data(), static_cast<int>(bytes->size()), &out) >= 0;
}

// image を width x height に、なめらかに引き伸ばす。
bool ScaleBaseImage(BASEIMAGE& image, int width, int height)
{
	if (image.Width == width && image.Height == height)
	{
		return true;
	}
	// アルファの有無は変えない。色の画像がアルファを持つと、アルファ用の画像は使われない。
	BASEIMAGE scaled = {};
	const int created = image.ColorData.AlphaWidth != 0
	                        ? DxLib::CreateARGB8ColorBaseImage(width, height, &scaled)
	                        : DxLib::CreateXRGB8ColorBaseImage(width, height, &scaled);
	if (created < 0)
	{
		return false;
	}
	const auto source = [&image](float at, int size, int& low, int& high, float& t)
	{
		at = std::clamp(at, 0.0f, static_cast<float>(size - 1));
		low = static_cast<int>(at);
		high = std::min(low + 1, size - 1);
		t = at - static_cast<float>(low);
	};
	for (int y = 0; y < height; ++y)
	{
		int y0 = 0;
		int y1 = 0;
		float ty = 0.0f;
		source((y + 0.5f) * image.Height / height - 0.5f, image.Height, y0, y1, ty);
		for (int x = 0; x < width; ++x)
		{
			int x0 = 0;
			int x1 = 0;
			float tx = 0.0f;
			source((x + 0.5f) * image.Width / width - 0.5f, image.Width, x0, x1, tx);
			const int corners[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
			const float weights[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
			float sum[4] = {};
			for (int i = 0; i < 4; ++i)
			{
				int c[4] = {};
				DxLib::GetPixelBaseImage(&image, corners[i][0], corners[i][1], &c[0], &c[1], &c[2],
				                         &c[3]);
				for (int k = 0; k < 4; ++k)
				{
					sum[k] += weights[i] * static_cast<float>(c[k]);
				}
			}
			const auto round = [](float v) { return static_cast<int>(std::lround(v)); };
			DxLib::SetPixelBaseImage(&scaled, x, y, round(sum[0]), round(sum[1]), round(sum[2]),
			                         round(sum[3]));
		}
	}
	DxLib::ReleaseBaseImage(&image);
	image = scaled;
	return true;
}

// モデルを読み込むときの DX ライブラリと同じく、アルファ用の画像を 2 の累乗の大きさにして
// から、色の画像と大きい方にそろえる。大きさが違うと、合わせて作れない。
bool MatchSizes(BASEIMAGE& color, BASEIMAGE& alpha)
{
	const auto power_of_two = [](int n)
	{
		int p = 1;
		while (p < n)
		{
			p <<= 1;
		}
		return p;
	};
	if (DxLib::ConvertNormalFormatBaseImage(&color) < 0 ||
	    DxLib::ConvertNormalFormatBaseImage(&alpha) < 0 ||
	    !ScaleBaseImage(alpha, power_of_two(alpha.Width), power_of_two(alpha.Height)))
	{
		return false;
	}
	if (color.Width > alpha.Width || color.Height > alpha.Height)
	{
		return ScaleBaseImage(alpha, color.Width, color.Height);
	}
	return ScaleBaseImage(color, alpha.Width, alpha.Height);
}

// alpha はアルファ用の画像。無ければ null。
ImageCache::Image Upload(BASEIMAGE& source, BASEIMAGE* alpha = nullptr)
{
	ImageCache::Image image;
	// DX ライブラリがモデルのテクスチャを半透明とみなす条件と同じ。アルファ用の画像があれば、
	// 中身によらず半透明になる。
	image.transparent = alpha != nullptr || DxLib::CheckPixelAlphaBaseImage(&source) > 1;
	// アルファ用の画像の合わせ方も、モデルを読み込むときと同じ関数に任せる。
	image.handle = alpha != nullptr ? DxLib::CreateGraphFromGraphImage(&source, alpha)
	                                : DxLib::CreateGraphFromBaseImage(&source);
	DxLib::ReleaseBaseImage(&source);
	if (alpha != nullptr)
	{
		DxLib::ReleaseBaseImage(alpha);
	}
	if (image.handle >= 0)
	{
		DxLib::GetGraphSize(image.handle, &image.width, &image.height);
		image.view = CreateView(image.handle);
	}
	return image;
}

RgbaImage MakeChecker()
{
	RgbaImage image{64, 64, std::vector<std::uint8_t>(64 * 64 * 4, 255)};
	for (int y = 0; y < 64; ++y)
	{
		for (int x = 0; x < 64; ++x)
		{
			if ((x / 8 + y / 8) % 2 == 0)
			{
				std::uint8_t* p = &image.pixels[static_cast<std::size_t>(y * 64 + x) * 4];
				p[0] = 225;
				p[1] = 60;
				p[2] = 200;
			}
		}
	}
	return image;
}

}  // namespace

ImageCache::ImageCache()
{
	BASEIMAGE base = {};
	if (ToBaseImage(MakeChecker(), base))
	{
		missing_ = Upload(base);
	}
}

ImageCache::~ImageCache()
{
	for (auto& [key, entry] : entries_)
	{
		Delete(entry.image);
	}
	ReleaseRetired();
	Delete(missing_);
}

void ImageCache::Delete(Image& image)
{
	if (image.view != nullptr)
	{
		image.view->Release();
	}
	if (image.handle >= 0)
	{
		DxLib::DeleteGraph(image.handle);
	}
	image = {};
}

ImageCache::Image ImageCache::Load(const Texture& texture)
{
	BASEIMAGE base = {};
	if (!LoadBaseImage(texture, base))
	{
		return {};
	}
	BASEIMAGE alpha = {};
	// アルファ用の画像が開けないときは、色の画像だけで見せる。
	if (texture.alpha_file.empty() || !LoadBaseImage(AlphaImageOf(texture), alpha))
	{
		return Upload(base);
	}
	if (!MatchSizes(base, alpha))
	{
		DxLib::ReleaseBaseImage(&alpha);
		return Upload(base);
	}
	return Upload(base, &alpha);
}

const ImageCache::Image& ImageCache::Get(const Texture& texture)
{
	if (!texture.available())
	{
		return missing_;
	}
	const auto [it, inserted] = entries_.try_emplace(KeyOf(texture));
	Entry& entry = it->second;
	entry.used = true;
	if (inserted)
	{
		entry.image = Load(texture);
	}
	return entry.image.handle >= 0 ? entry.image : missing_;
}

void ImageCache::BeginUse()
{
	for (auto& [key, entry] : entries_)
	{
		entry.used = false;
	}
}

void ImageCache::EndUse()
{
	std::erase_if(entries_,
	              [this](auto& item)
	              {
		              if (item.second.used)
		              {
			              return false;
		              }
		              retired_.push_back(item.second.image);
		              return true;
	              });
}

void ImageCache::ReleaseRetired()
{
	for (Image& image : retired_)
	{
		Delete(image);
	}
	retired_.clear();
}

}  // namespace dxe
