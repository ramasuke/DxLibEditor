#include "dxe/import.h"

#include <array>
#include <fstream>

#include "dxe/text.h"
#include "import_internal.h"

namespace dxe
{

Result<std::vector<std::uint8_t>> ReadFile(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary | std::ios::ate);
	if (!in)
	{
		return Error{"ファイルを開けませんでした: " + PathToUtf8(path)};
	}
	std::vector<std::uint8_t> bytes(static_cast<std::size_t>(in.tellg()));
	in.seekg(0);
	in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	if (!in)
	{
		return Error{"ファイルを読めませんでした: " + PathToUtf8(path)};
	}
	return bytes;
}

bool IsImportable(const std::filesystem::path& path)
{
	const std::string extension = ToLowerAscii(PathToUtf8(path.extension()));
	return extension == ".fbx" || extension == ".gltf" || extension == ".glb";
}

Result<ModelDocument> ImportModel(const std::filesystem::path& path)
{
	if (!IsImportable(path))
	{
		return Error{"対応していない形式です (FBX・glTF・GLB だけ): " + PathToUtf8(path)};
	}
	const bool is_fbx = ToLowerAscii(PathToUtf8(path.extension())) == ".fbx";
	auto document = is_fbx ? ImportFbx(path) : ImportGltf(path);
	if (document)
	{
		document->name = PathToUtf8(path.stem());
		document->source = path;
		SortNodesDepthFirst(*document);
	}
	return document;
}

std::filesystem::path FindTextureFile(const std::filesystem::path& model_path,
                                      const std::vector<std::string>& candidates)
{
	const std::filesystem::path directory = model_path.parent_path();
	std::error_code error;
	const auto is_file = [&error](const std::filesystem::path& p)
	{ return std::filesystem::is_regular_file(p, error); };
	for (const std::string& candidate : candidates)
	{
		if (candidate.empty())
		{
			continue;
		}
		// 絶対パスなら directory は無視される。
		const auto path = directory / Utf8ToPath(candidate);
		if (is_file(path))
		{
			return path.lexically_normal();
		}
	}

	std::vector<std::filesystem::path> folders = {directory};
	constexpr std::array kNames = {L"textures", L"texture", L"tex", L"images", L"maps"};
	for (const wchar_t* name : kNames)
	{
		folders.push_back(directory / name);
		folders.push_back(directory.parent_path() / name);
	}
	for (const auto& entry : std::filesystem::directory_iterator(directory, error))
	{
		if (entry.is_directory(error) &&
		    ToLowerAscii(PathToUtf8(entry.path().extension())) == ".fbm")
		{
			folders.push_back(entry.path());
		}
	}
	for (const std::string& candidate : candidates)
	{
		// 別の OS で作られたファイルもあるので、どちらの区切りも見る。
		const std::size_t slash = candidate.find_last_of("/\\");
		const std::string name =
		    slash == std::string::npos ? candidate : candidate.substr(slash + 1);
		if (name.empty())
		{
			continue;
		}
		for (const auto& folder : folders)
		{
			const auto path = folder / Utf8ToPath(name);
			if (is_file(path))
			{
				return path.lexically_normal();
			}
		}
	}
	return {};
}

}  // namespace dxe
