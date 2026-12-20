#include "dxe/convert.h"

#include "dxe/diagnose.h"
#include "dxe/import.h"
#include "dxe/mv1_model.h"
#include "dxe/read_mv1.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"

namespace dxe
{

namespace
{

// 頂点とアニメーションは元のファイルから引き継ぐので、読み直した .mv1 に直しを書く。
Result<Mv1Model> EditMv1(const ModelDocument& document, const TexturePlan& plan)
{
	auto model = LoadModel(document.source);
	if (!model)
	{
		return model;
	}
	const auto written = WriteMaterials(*model, document, plan.paths, plan.alpha_paths);
	if (!written)
	{
		return Error{written.error()};
	}
	return model;
}

bool HasGeometryEdits(const Recipe& recipe)
{
	return recipe.scale != 1.0f || recipe.rotation != Vec3{} || recipe.rebuild_normals ||
	       !recipe.clips.empty();
}

}  // namespace

bool IsMv1(const std::filesystem::path& path)
{
	return ToLowerAscii(PathToUtf8(path.extension())) == ".mv1";
}

bool IsOpenable(const std::filesystem::path& path) { return IsMv1(path) || IsImportable(path); }

Result<ModelDocument> OpenModel(const std::filesystem::path& path)
{
	if (!IsMv1(path))
	{
		return ImportModel(path);
	}
	const auto full = std::filesystem::absolute(path).lexically_normal();
	const auto model = LoadModel(full, false);
	if (!model)
	{
		return Error{model.error()};
	}
	return ReadMv1(*model, full);
}

Result<ExportReport> ExportModel(const ModelDocument& original,
                                 const Recipe& recipe,
                                 const std::filesystem::path& recipe_directory,
                                 const std::filesystem::path& output)
{
	AppliedRecipe applied = ApplyRecipe(original, recipe, recipe_directory);
	const ModelDocument& document = applied.document;
	const bool from_mv1 = IsMv1(document.source);
	ExportReport report;
	report.path = output;
	report.warnings = std::move(applied.warnings);
	if (from_mv1 && HasGeometryEdits(recipe))
	{
		report.warnings.push_back("既存の .mv1 では、マテリアルとテクスチャの直しだけがかかります");
	}

	const bool with_mesh = recipe.save.content != SaveContent::kAnimationOnly;
	if (document.triangle_count() == 0 && document.clips.empty())
	{
		return Error{"書き出すメッシュもアニメーションもありません"};
	}
	if (!with_mesh && document.clips.empty())
	{
		return Error{"書き出すアニメーションがありません"};
	}

	const std::filesystem::path directory =
	    std::filesystem::absolute(output).parent_path().lexically_normal();
	std::error_code error;
	std::filesystem::create_directories(directory, error);
	if (error)
	{
		return Error{"フォルダを作れませんでした: " + PathToUtf8(directory)};
	}

	TexturePlan plan;
	plan.paths.resize(document.textures.size());
	plan.alpha_paths.resize(document.textures.size());
	if (with_mesh)
	{
		const std::filesystem::path folder =
		    recipe.texture_folder.empty()
		        ? std::filesystem::path(output.stem().wstring() + L"_textures")
		        : Utf8ToPath(recipe.texture_folder);
		plan = PlanTextures(document, directory, folder);
		const auto copied = CopyTextures(document, plan);
		if (!copied)
		{
			return Error{copied.error()};
		}
		report.copied_textures = static_cast<int>(plan.copies.size());
		for (const Issue& issue : Diagnose(document))
		{
			if (issue.severity == Severity::kWarning)
			{
				report.warnings.push_back(issue.message);
			}
		}
	}

	BuildOptions options;
	options.base_directory = directory;
	options.texture_paths = plan.paths;
	options.alpha_paths = plan.alpha_paths;
	options.load_textures = false;
	options.rebuild_normals = recipe.rebuild_normals;
	options.smoothing_angle_degrees = recipe.smoothing_angle;
	const auto model = from_mv1 ? EditMv1(document, plan) : BuildModel(document, options);
	if (!model)
	{
		return Error{model.error()};
	}
	const auto saved = SaveModel(*model, output, recipe.save);
	if (!saved)
	{
		return Error{saved.error()};
	}
	// 画像が壊れているなどで、書けたのに読めないことがある。渡す前に確かめる。
	if (!LoadModel(output))
	{
		return Error{"書き出しましたが、DX ライブラリで読み込めませんでした: " +
		             PathToUtf8(output)};
	}
	report.size = std::filesystem::file_size(output, error);
	return report;
}

}  // namespace dxe
