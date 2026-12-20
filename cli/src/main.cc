// dxlibeditor-cli: FBX・glTF を .mv1 に変換する。ウィンドウは出さない。

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <iostream>
#include <string>
#include <vector>

#include "DxLib.h"
#include "dxe/convert.h"
#include "dxe/diagnose.h"
#include "dxe/dxlib_runtime.h"
#include "dxe/text.h"
#include "nlohmann/json.hpp"

namespace
{

using namespace dxe;
using Json = nlohmann::ordered_json;

constexpr const char* kUsage = R"(使い方:
  dxlibeditor-cli convert <モデルかフォルダ>... [オプション]
  dxlibeditor-cli inspect <モデル>... [--json]

convert のオプション:
  -o, --output <パス>      書き出すファイル (.mv1) かフォルダ。無ければ、直しのファイルに
                           書かれた場所か、元と同じ場所
  --content <種類>         all (既定) / mesh / animation
  --recipe <ファイル>      直しのファイル。無ければ隣の「モデル名.dxe.json」を使う
  --no-recipe              直しのファイルを使わない
  --texture-folder <名前>  画像をコピーするフォルダ (既定は「モデル名_textures」)
  --scale <倍率>           大きさ。直しのファイルより優先する
  --source-scale <倍率>    元のモデルの単位を変える。直しの大きさは、この上にかかる
                           (Blender のアドオンは、1 m を 100 にするのに使う)
  --json                   結果を JSON で出す (ほかの道具から呼ぶとき)

フォルダを渡すと、下の階層まで探して FBX・glTF・GLB を全部変換する。
1 つでも失敗したら、終わりの値は 1 になる。
)";

struct Options
{
	std::vector<std::filesystem::path> inputs;
	std::filesystem::path output;
	std::filesystem::path recipe;
	bool use_recipe = true;
	bool json = false;
	std::optional<SaveContent> content;
	std::optional<std::string> texture_folder;
	std::optional<float> scale;
	float source_scale = 1.0f;
};

Result<Options> ParseOptions(const std::vector<std::wstring>& args)
{
	Options options;
	for (std::size_t i = 0; i < args.size(); ++i)
	{
		const std::wstring& arg = args[i];
		const auto next = [&]() -> const std::wstring*
		{ return i + 1 < args.size() ? &args[++i] : nullptr; };
		if (!arg.starts_with(L"-"))
		{
			options.inputs.emplace_back(arg);
			continue;
		}
		if (arg == L"--no-recipe")
		{
			options.use_recipe = false;
			continue;
		}
		if (arg == L"--json")
		{
			options.json = true;
			continue;
		}
		const std::wstring* value = next();
		if (value == nullptr)
		{
			return Error{"値が足りないか、知らないオプションです: " + WideToUtf8(arg)};
		}
		if (arg == L"-o" || arg == L"--output")
		{
			options.output = *value;
		}
		else if (arg == L"--recipe")
		{
			options.recipe = *value;
		}
		else if (arg == L"--texture-folder")
		{
			options.texture_folder = WideToUtf8(*value);
		}
		else if (arg == L"--scale" || arg == L"--source-scale")
		{
			wchar_t* end = nullptr;
			const float scale = std::wcstof(value->c_str(), &end);
			if (*end != L'\0' || !(scale > 0.0f))
			{
				return Error{WideToUtf8(arg) + " には 0 より大きい数を書いてください"};
			}
			if (arg == L"--scale")
			{
				options.scale = scale;
			}
			else
			{
				options.source_scale = scale;
			}
		}
		else if (arg == L"--content")
		{
			if (*value == L"all")
			{
				options.content = SaveContent::kAll;
			}
			else if (*value == L"mesh")
			{
				options.content = SaveContent::kMeshOnly;
			}
			else if (*value == L"animation")
			{
				options.content = SaveContent::kAnimationOnly;
			}
			else
			{
				return Error{"--content は all・mesh・animation のどれかです"};
			}
		}
		else
		{
			return Error{"知らないオプションです: " + WideToUtf8(arg)};
		}
	}
	if (options.inputs.empty())
	{
		return Error{"モデルのファイルを渡してください"};
	}
	return options;
}

struct Job
{
	std::filesystem::path input;
	// -o が無ければ空。そのときは、直しのファイルに書かれた場所か、元と同じ場所。
	std::filesystem::path output;
};

Result<std::vector<Job>> MakeJobs(const Options& options)
{
	std::error_code error;
	std::vector<Job> jobs;
	const bool output_is_file = IsMv1(options.output);
	const auto output_for =
	    [&](const std::filesystem::path& input, const std::filesystem::path& relative)
	{
		return options.output.empty() ? std::filesystem::path()
		                              : options.output / relative / input.stem().concat(L".mv1");
	};
	for (const auto& input : options.inputs)
	{
		if (!std::filesystem::is_directory(input, error))
		{
			jobs.push_back({input, output_is_file ? options.output : output_for(input, "")});
			continue;
		}
		// 順番が毎回同じになるように並べる。
		std::vector<std::filesystem::path> files;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(
		         input, std::filesystem::directory_options::skip_permission_denied, error))
		{
			if (entry.is_regular_file(error) && IsOpenable(entry.path()) && !IsMv1(entry.path()))
			{
				files.push_back(entry.path());
			}
		}
		std::ranges::sort(files);
		for (const auto& file : files)
		{
			jobs.push_back({file, output_for(file, file.parent_path().lexically_relative(input))});
		}
	}
	if (output_is_file && jobs.size() != 1)
	{
		return Error{"モデルがいくつもあるときは、-o にフォルダを渡してください"};
	}
	for (std::size_t i = 0; i < jobs.size(); ++i)
	{
		for (std::size_t k = 0; k < i; ++k)
		{
			if (!jobs[i].output.empty() && jobs[i].output == jobs[k].output)
			{
				return Error{"書き出し先が重なります: " + PathToUtf8(jobs[k].input) + " と " +
				             PathToUtf8(jobs[i].input)};
			}
		}
	}
	return jobs;
}

Result<Recipe> FindRecipe(const Options& options, const std::filesystem::path& path)
{
	Recipe recipe;
	std::error_code error;
	if (options.use_recipe && (!options.recipe.empty() || std::filesystem::exists(path, error)))
	{
		auto loaded = LoadRecipe(path);
		if (!loaded)
		{
			return loaded;
		}
		recipe = std::move(*loaded);
		if (!options.json)
		{
			std::printf("  直し: %s\n", PathToUtf8(path).c_str());
		}
	}
	recipe.save.content = options.content.value_or(recipe.save.content);
	recipe.texture_folder = options.texture_folder.value_or(recipe.texture_folder);
	recipe.scale = options.scale.value_or(recipe.scale);
	return recipe;
}

Result<ExportReport> Convert(const Options& options, const Job& job)
{
	if (!options.json)
	{
		std::printf("%s\n", PathToUtf8(job.input).c_str());
	}
	const auto recipe_path = std::filesystem::absolute(
	    options.recipe.empty() ? RecipePathFor(job.input) : options.recipe);
	const auto recipe = FindRecipe(options, recipe_path);
	if (!recipe)
	{
		return Error{recipe.error()};
	}
	auto document = OpenModel(job.input);
	if (!document)
	{
		return Error{document.error()};
	}
	if (options.source_scale != 1.0f)
	{
		if (IsMv1(job.input))
		{
			return Error{"--source-scale は .mv1 には使えません"};
		}
		ScaleModel(*document, options.source_scale);
	}
	const auto output =
	    job.output.empty() ? OutputPathFor(job.input, *recipe, recipe_path) : job.output;
	return ExportModel(*document, *recipe, recipe_path.parent_path(), output);
}

void PrintReport(const ExportReport& report)
{
	for (const std::string& warning : report.warnings)
	{
		std::printf("  注意: %s\n", warning.c_str());
	}
	std::printf("  -> %s (%.1f KB、画像のコピー %d 枚)\n", PathToUtf8(report.path).c_str(),
	            static_cast<double>(report.size) / 1024.0, report.copied_textures);
}

// --json のときの 1 件分。失敗したら error に理由が入る。
Json Describe(const Job& job, const Result<ExportReport>& result)
{
	Json json = {{"input", PathToUtf8(job.input)}};
	if (!result)
	{
		json["error"] = result.error();
		return json;
	}
	json["output"] = PathToUtf8(result->path);
	json["size"] = result->size;
	json["copied_textures"] = result->copied_textures;
	json["warnings"] = result->warnings;
	return json;
}

void PrintJson(const Json& json)
{
	std::printf("%s\n", json.dump(1, ' ', false, Json::error_handler_t::replace).c_str());
}

int RunConvert(const Options& options)
{
	const auto jobs = MakeJobs(options);
	if (!jobs)
	{
		std::fprintf(stderr, "エラー: %s\n", jobs.error().c_str());
		return 2;
	}
	if (jobs->empty())
	{
		std::fprintf(stderr, "エラー: 変換できるモデルが見つかりません\n");
		return 1;
	}
	int failed = 0;
	Json all = Json::array();
	for (const Job& job : *jobs)
	{
		const auto result = Convert(options, job);
		if (!result)
		{
			++failed;
		}
		if (options.json)
		{
			all.push_back(Describe(job, result));
		}
		else if (result)
		{
			PrintReport(*result);
		}
		else
		{
			std::fflush(stdout);
			std::fprintf(stderr, "  エラー: %s\n", result.error().c_str());
		}
	}
	if (options.json)
	{
		PrintJson(all);
	}
	else if (jobs->size() > 1)
	{
		std::printf("%zu 個のうち %zu 個を変換しました\n", jobs->size(), jobs->size() - failed);
	}
	return failed == 0 ? 0 : 1;
}

Json Describe(const ModelDocument& document)
{
	const Bounds bounds = ComputeBounds(document);
	const Vec3 size = bounds.size();
	Json json = {{"name", document.name},
	             {"triangles", document.triangle_count()},
	             {"vertices", document.vertex_count()},
	             {"size", {size.x, size.y, size.z}}};
	json["nodes"] = Json::array();
	for (const Node& node : document.nodes)
	{
		json["nodes"].push_back({{"name", node.name}, {"parent", node.parent}});
	}
	const auto color = [](const Vec4& v) { return Json{v.x, v.y, v.z, v.w}; };
	json["materials"] = Json::array();
	for (const Material& m : document.materials)
	{
		json["materials"].push_back({{"name", m.name},
		                             {"diffuse", color(m.diffuse)},
		                             {"ambient", color(m.ambient)},
		                             {"specular", color(m.specular)},
		                             {"emissive", color(m.emissive)},
		                             {"power", m.power},
		                             {"double_sided", m.double_sided},
		                             {"textures", m.textures}});
	}
	json["textures"] = Json::array();
	for (const Texture& t : document.textures)
	{
		json["textures"].push_back(
		    {{"name", t.name}, {"path", t.source_path}, {"found", t.available()}});
	}
	json["clips"] = Json::array();
	for (const Clip& clip : document.clips)
	{
		json["clips"].push_back({{"name", clip.name}, {"length", clip.length}});
	}
	json["issues"] = Json::array();
	for (const Issue& issue : Diagnose(document))
	{
		json["issues"].push_back(issue.message);
	}
	return json;
}

void Print(const std::filesystem::path& path, const ModelDocument& document)
{
	std::printf("%s\n", PathToUtf8(path).c_str());
	std::printf("  三角形 %zu、頂点 %zu、骨 (フレーム) %zu、大きさ %s\n", document.triangle_count(),
	            document.vertex_count(), document.nodes.size(),
	            FormatSize(ComputeBounds(document).size()).c_str());
	for (const Material& material : document.materials)
	{
		std::printf("  マテリアル: %s", material.name.c_str());
		for (const int texture : material.textures)
		{
			if (texture != kNone)
			{
				std::printf(" [%s]", document.textures[texture].source_path.empty()
				                         ? document.textures[texture].name.c_str()
				                         : document.textures[texture].source_path.c_str());
			}
		}
		std::printf("\n");
	}
	for (const Clip& clip : document.clips)
	{
		std::printf("  アニメーション: %s (%g フレーム)\n", clip.name.c_str(), clip.length);
	}
	for (const Issue& issue : Diagnose(document))
	{
		std::printf("  %s: %s\n", issue.severity == Severity::kWarning ? "注意" : "情報",
		            issue.message.c_str());
	}
}

int RunInspect(const Options& options)
{
	int failed = 0;
	Json all = Json::array();
	for (const auto& input : options.inputs)
	{
		const auto document = OpenModel(input);
		if (!document)
		{
			std::fflush(stdout);
			std::fprintf(stderr, "エラー: %s\n", document.error().c_str());
			++failed;
		}
		else if (options.json)
		{
			all.push_back(Describe(*document));
		}
		else
		{
			Print(input, *document);
		}
	}
	if (options.json)
	{
		PrintJson(all);
	}
	return failed == 0 ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
	SetConsoleOutputCP(CP_UTF8);
	const std::wstring command = argc > 1 ? argv[1] : L"";
	if (command != L"convert" && command != L"inspect")
	{
		std::printf("%s", kUsage);
		return command.empty() || command == L"--help" || command == L"-h" ? 0 : 2;
	}
	const auto options = ParseOptions({argv + 2, argv + argc});
	if (!options)
	{
		std::fprintf(stderr, "エラー: %s\n\n%s", options.error().c_str(), kUsage);
		return 2;
	}
	const auto runtime = DxLibRuntime::StartHidden();
	if (!runtime)
	{
		std::fprintf(stderr, "エラー: %s\n", runtime.error().c_str());
		return 1;
	}
	return command == L"convert" ? RunConvert(*options) : RunInspect(*options);
}
