#include "dxe/texture_files.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <set>

#include "dxe/text.h"
#include "import_internal.h"
#include "stb_image.h"
#include "stb_image_write.h"

namespace dxe
{

namespace
{

// Windows のファイル名に使えない字を直す。
std::string CleanFileName(std::string name)
{
	for (char& c : name)
	{
		if (static_cast<unsigned char>(c) < 0x20 ||
		    std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
		{
			c = '_';
		}
	}
	while (!name.empty() && (name.back() == '.' || name.back() == ' '))
	{
		name.pop_back();
	}
	return name;
}

std::string FileNameOf(const std::string& path)
{
	const std::size_t slash = path.find_last_of("/\\");
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool HasExtension(const std::filesystem::path& path, std::initializer_list<const char*> list)
{
	const std::string extension = ToLowerAscii(PathToUtf8(path.extension()));
	return std::ranges::find(list, extension) != list.end();
}

bool IsLoadable(const std::filesystem::path& path)
{
	return HasExtension(
	    path, {".bmp", ".jpg", ".jpeg", ".png", ".dds", ".tga", ".tif", ".tiff", ".argb"});
}

bool IsConvertible(const std::filesystem::path& path)
{
	return HasExtension(path, {".psd", ".gif", ".pic", ".ppm", ".pgm"});
}

std::string NameFor(const Texture& texture, int index)
{
	if (!texture.file.empty())
	{
		return PathToUtf8(texture.file.filename());
	}
	std::string name = CleanFileName(FileNameOf(texture.source_path));
	if (name.empty())
	{
		name = CleanFileName(texture.name);
	}
	if (name.empty())
	{
		name = "texture" + std::to_string(index);
	}
	// 埋め込まれた画像は、名前の拡張子と中身が違うことがある。
	const std::string extension =
	    texture.embedded != nullptr ? ImageExtension(*texture.embedded) : "";
	if (!extension.empty())
	{
		const std::string current = ToLowerAscii(PathToUtf8(Utf8ToPath(name).extension()));
		const bool same = current == extension || (current == ".jpeg" && extension == ".jpg");
		if (!same)
		{
			const bool known = IsLoadable(Utf8ToPath(name)) || IsConvertible(Utf8ToPath(name));
			name = (known ? PathToUtf8(Utf8ToPath(name).stem()) : name) + extension;
		}
	}
	return name;
}

bool SaveAsPng(const Texture& texture, const std::filesystem::path& destination)
{
	const auto image = DecodeImage(texture);
	if (!image)
	{
		return false;
	}
	std::ofstream out(destination, std::ios::binary | std::ios::trunc);
	const auto write = [](void* context, void* data, int size)
	{ static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), size); };
	const int written = stbi_write_png_to_func(write, &out, image->width, image->height, 4,
	                                           image->pixels.data(), image->width * 4);
	out.flush();
	return written != 0 && out.good();
}

}  // namespace

Result<std::vector<std::uint8_t>> ReadImageBytes(const Texture& texture)
{
	if (!texture.file.empty())
	{
		return ReadFile(texture.file);
	}
	if (texture.embedded != nullptr)
	{
		return *texture.embedded;
	}
	return Error{"画像が見つかりません: " + texture.source_path};
}

std::vector<std::uint8_t> EncodePng(const RgbaImage& image)
{
	std::vector<std::uint8_t> out;
	const auto write = [](void* context, void* data, int size)
	{
		auto* bytes = static_cast<std::vector<std::uint8_t>*>(context);
		const auto* begin = static_cast<const std::uint8_t*>(data);
		bytes->insert(bytes->end(), begin, begin + size);
	};
	stbi_write_png_to_func(write, &out, image.width, image.height, 4, image.pixels.data(),
	                       image.width * 4);
	return out;
}

Result<RgbaImage> DecodeImage(const Texture& texture)
{
	const auto bytes = ReadImageBytes(texture);
	if (!bytes)
	{
		return Error{bytes.error()};
	}
	RgbaImage image;
	stbi_uc* pixels = stbi_load_from_memory(bytes->data(), static_cast<int>(bytes->size()),
	                                        &image.width, &image.height, nullptr, 4);
	if (pixels == nullptr)
	{
		return Error{"画像を読めませんでした: " + PathToUtf8(texture.file)};
	}
	const std::size_t size = static_cast<std::size_t>(image.width) * image.height * 4;
	image.pixels.assign(pixels, pixels + size);
	stbi_image_free(pixels);
	return image;
}

ImageSupport GetImageSupport(const Texture& texture)
{
	const std::filesystem::path path =
	    !texture.file.empty() || texture.embedded == nullptr
	        ? texture.file
	        : std::filesystem::path("image" + ImageExtension(*texture.embedded));
	if (IsLoadable(path))
	{
		return ImageSupport::kLoadable;
	}
	return IsConvertible(path) ? ImageSupport::kConvertible : ImageSupport::kUnsupported;
}

std::string ImageExtension(const std::vector<std::uint8_t>& bytes)
{
	const auto starts = [&bytes](std::initializer_list<int> magic, std::size_t offset = 0)
	{
		return bytes.size() >= offset + magic.size() &&
		       std::equal(magic.begin(), magic.end(), bytes.begin() + offset);
	};
	if (starts({0x89, 'P', 'N', 'G'}))
	{
		return ".png";
	}
	if (starts({0xff, 0xd8, 0xff}))
	{
		return ".jpg";
	}
	if (starts({'B', 'M'}))
	{
		return ".bmp";
	}
	if (starts({'D', 'D', 'S', ' '}))
	{
		return ".dds";
	}
	if (starts({'I', 'I', 0x2a, 0}) || starts({'M', 'M', 0, 0x2a}))
	{
		return ".tif";
	}
	if (starts({'8', 'B', 'P', 'S'}))
	{
		return ".psd";
	}
	if (starts({'G', 'I', 'F', '8'}))
	{
		return ".gif";
	}
	if (starts({'R', 'I', 'F', 'F'}) && starts({'W', 'E', 'B', 'P'}, 8))
	{
		return ".webp";
	}
	return "";
}

TexturePlan PlanTextures(const ModelDocument& document,
                         const std::filesystem::path& output_directory,
                         const std::filesystem::path& folder)
{
	TexturePlan plan;
	plan.paths.resize(document.textures.size());
	plan.alpha_paths.resize(document.textures.size());

	std::set<int> used;
	for (const Material& material : document.materials)
	{
		used.insert(material.textures.begin(), material.textures.end());
	}
	used.erase(kNone);

	const auto root = std::filesystem::absolute(output_directory).lexically_normal();
	std::map<std::filesystem::path, std::string> by_file;
	std::map<std::string, std::string> by_missing_path;
	std::set<std::string> taken;
	// 1 枚の画像の置き場所を決めて、.mv1 に書く相対パスを out に入れる。
	const auto place = [&](const Texture& texture, int index, bool alpha, std::string& out)
	{
		const ImageSupport support = GetImageSupport(texture);
		if (texture.available() && support == ImageSupport::kUnsupported)
		{
			return;
		}
		const bool convert = texture.available() && support == ImageSupport::kConvertible;
		if (!texture.file.empty())
		{
			const auto file = std::filesystem::absolute(texture.file).lexically_normal();
			const auto [known, is_new] = by_file.try_emplace(file);
			if (!is_new)
			{
				out = known->second;
				return;
			}
			const auto relative = file.lexically_relative(root);
			if (!convert && !relative.empty() && *relative.begin() != L"..")
			{
				known->second = PathToUtf8(relative);
				out = known->second;
				taken.insert(ToLowerAscii(known->second));
				return;
			}
		}
		else if (texture.embedded == nullptr)
		{
			if (!alpha)
			{
				plan.missing.push_back(index);
			}
			const auto known = by_missing_path.find(texture.source_path);
			if (known != by_missing_path.end())
			{
				out = known->second;
				return;
			}
		}

		std::filesystem::path name = Utf8ToPath(NameFor(texture, index));
		if (convert)
		{
			name.replace_extension(".png");
		}
		std::filesystem::path relative = folder / name;
		for (int n = 2; !taken.insert(ToLowerAscii(PathToUtf8(relative))).second; ++n)
		{
			relative = folder / name.stem();
			relative += "_" + std::to_string(n);
			relative += name.extension();
		}
		out = PathToUtf8(relative);
		if (texture.available())
		{
			plan.copies.push_back({index, root / relative, convert, alpha});
		}
		if (!texture.file.empty())
		{
			by_file[std::filesystem::absolute(texture.file).lexically_normal()] = out;
		}
		else if (texture.embedded == nullptr)
		{
			by_missing_path[texture.source_path] = out;
		}
	};
	for (const int index : used)
	{
		place(document.textures[index], index, false, plan.paths[index]);
	}
	// 色の画像を開けないときは、アルファ用の画像も書かない。
	for (const int index : used)
	{
		const Texture& texture = document.textures[index];
		if (texture.has_alpha_image() && !plan.paths[index].empty())
		{
			place(AlphaImageOf(texture), index, true, plan.alpha_paths[index]);
		}
	}
	return plan;
}

Result<void> CopyTextures(const ModelDocument& document, const TexturePlan& plan)
{
	for (const TexturePlan::Copy& copy : plan.copies)
	{
		const Texture texture = copy.alpha ? AlphaImageOf(document.textures[copy.texture])
		                                   : document.textures[copy.texture];
		std::error_code error;
		std::filesystem::create_directories(copy.destination.parent_path(), error);
		bool ok = false;
		if (copy.convert_to_png)
		{
			ok = SaveAsPng(texture, copy.destination);
		}
		else if (!texture.file.empty())
		{
			std::filesystem::copy_file(texture.file, copy.destination,
			                           std::filesystem::copy_options::overwrite_existing, error);
			ok = !error;
		}
		else
		{
			std::ofstream out(copy.destination, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(texture.embedded->data()),
			          static_cast<std::streamsize>(texture.embedded->size()));
			out.flush();
			ok = out.good();
		}
		if (!ok)
		{
			return Error{"画像をコピーできませんでした: " + PathToUtf8(copy.destination)};
		}
	}
	return {};
}

}  // namespace dxe
