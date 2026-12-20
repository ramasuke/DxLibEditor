// 2 つの .mv1 を比べて、違うところを出す。公式のビューアーで変換したものと、
// DxLibEditor で変換したものを比べるのに使う。バイト単位では比べない。
//
//   dxe_compare_mv1 <基準.mv1> <比べる.mv1>
//   dxe_compare_mv1 --rewrite <.mv1 の一覧のファイル> <出力フォルダ>
//       .mv1 を読み戻して書き直し、元と比べる。

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>

#include "DxLib.h"
#include "dxe/convert.h"
#include "dxe/dxlib_runtime.h"
#include "dxe/mv1_model.h"
#include "dxe/read_mv1.h"
#include "dxe/text.h"

namespace
{

using namespace dxe;

int g_differences = 0;

template <class... Args>
void Report(const char* format, Args... args)
{
	++g_differences;
	std::printf("  ");
	std::printf(format, args...);
	std::printf("\n");
}

std::string FileName(const std::string& path)
{
	const std::size_t slash = path.find_last_of("/\\");
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

float Distance(const VECTOR& a, const VECTOR& b) { return VSize(VSub(a, b)); }

void CompareMaterials(const ModelDocument& a, const ModelDocument& b)
{
	if (a.materials.size() != b.materials.size())
	{
		Report("マテリアルの数 %zu / %zu", a.materials.size(), b.materials.size());
	}
	for (const Material& x : a.materials)
	{
		const auto y = std::ranges::find(b.materials, x.name, &Material::name);
		if (y == b.materials.end())
		{
			Report("マテリアル %s が無い", x.name.c_str());
			continue;
		}
		const auto color = [&x](const char* what, const Vec4& p, const Vec4& q)
		{
			const float d =
			    std::max({std::abs(p.x - q.x), std::abs(p.y - q.y), std::abs(p.z - q.z)});
			if (d > 0.005f)
			{
				Report("%s の %s (%.3f %.3f %.3f) / (%.3f %.3f %.3f)", x.name.c_str(), what, p.x,
				       p.y, p.z, q.x, q.y, q.z);
			}
		};
		color("diffuse", x.diffuse, y->diffuse);
		color("ambient", x.ambient, y->ambient);
		color("specular", x.specular, y->specular);
		color("emissive", x.emissive, y->emissive);
		if (std::abs(x.power - y->power) > 0.01f)
		{
			Report("%s の power %g / %g", x.name.c_str(), x.power, y->power);
		}
		for (int slot = 0; slot < kTextureSlotCount; ++slot)
		{
			const auto name = [slot](const ModelDocument& d, const Material& m)
			{
				return m.textures[slot] == kNone
				           ? std::string("-")
				           : FileName(d.textures[m.textures[slot]].source_path);
			};
			if (name(a, x) != name(b, *y))
			{
				Report("%s のテクスチャ %d: %s / %s", x.name.c_str(), slot, name(a, x).c_str(),
				       name(b, *y).c_str());
			}
		}
	}
}

// 法線が面の裏を向いている角の割合。正しいモデルならほぼ 0 になる。
float BackfacingNormals(const MV1_REF_POLYGONLIST& list)
{
	int back = 0;
	for (int i = 0; i < list.PolygonNum; ++i)
	{
		const MV1_REF_VERTEX* v[3];
		for (int k = 0; k < 3; ++k)
		{
			v[k] = &list.Vertexs[list.Polygons[i].VIndex[k]];
		}
		const VECTOR face =
		    VCross(VSub(v[1]->Position, v[0]->Position), VSub(v[2]->Position, v[0]->Position));
		for (const MV1_REF_VERTEX* corner : v)
		{
			back += VDot(face, corner->Normal) < 0.0f ? 1 : 0;
		}
	}
	return static_cast<float>(back) / static_cast<float>(std::max(list.PolygonNum * 3, 1));
}

// 三角形の並びは同じでも頂点の並びは違うので、三角形の角どうしを比べる。
void CompareMeshes(int a, int b, const char* when)
{
	MV1SetupReferenceMesh(a, -1, TRUE);
	MV1SetupReferenceMesh(b, -1, TRUE);
	const MV1_REF_POLYGONLIST x = MV1GetReferenceMesh(a, -1, TRUE);
	const MV1_REF_POLYGONLIST y = MV1GetReferenceMesh(b, -1, TRUE);
	if (x.PolygonNum != y.PolygonNum)
	{
		Report("%s: 三角形の数 %d / %d", when, x.PolygonNum, y.PolygonNum);
	}
	const float size = std::max(VSize(VSub(x.MaxPosition, x.MinPosition)), 1e-6f);
	if (Distance(x.MinPosition, y.MinPosition) > size * 0.001f ||
	    Distance(x.MaxPosition, y.MaxPosition) > size * 0.001f)
	{
		Report(
		    "%s: 範囲 (%.2f %.2f %.2f)-(%.2f %.2f %.2f) / (%.2f %.2f "
		    "%.2f)-(%.2f %.2f %.2f)",
		    when, x.MinPosition.x, x.MinPosition.y, x.MinPosition.z, x.MaxPosition.x,
		    x.MaxPosition.y, x.MaxPosition.z, y.MinPosition.x, y.MinPosition.y, y.MinPosition.z,
		    y.MaxPosition.x, y.MaxPosition.y, y.MaxPosition.z);
	}

	// 同じ位置・同じ UV の角の法線を比べる。
	using Place = std::array<int, 5>;
	const auto place = [size](const MV1_REF_VERTEX& v)
	{
		const float step = size * 0.0005f;
		// きりのよい値が丸めの境目に来ないように、少しずらす。
		const auto round = [](float value) { return static_cast<int>(std::floor(value + 0.137f)); };
		return Place{round(v.Position.x / step), round(v.Position.y / step),
		             round(v.Position.z / step), round(v.TexCoord[0].u * 1000.0f),
		             round(v.TexCoord[0].v * 1000.0f)};
	};
	std::multimap<Place, VECTOR> normals;
	for (int i = 0; i < x.VertexNum; ++i)
	{
		normals.emplace(place(x.Vertexs[i]), x.Vertexs[i].Normal);
	}
	int unmatched = 0;
	int different = 0;
	int z_flipped = 0;
	for (int i = 0; i < y.VertexNum; ++i)
	{
		const VECTOR n = y.Vertexs[i].Normal;
		const auto [begin, end] = normals.equal_range(place(y.Vertexs[i]));
		if (begin == end)
		{
			++unmatched;
			continue;
		}
		float best = 2.0f;
		float best_flipped = 2.0f;
		for (auto it = begin; it != end; ++it)
		{
			best = std::min(best, Distance(it->second, n));
			best_flipped = std::min(best_flipped,
			                        Distance(VGet(it->second.x, it->second.y, -it->second.z), n));
		}
		if (best > 0.1f)
		{
			++different;
			z_flipped += best_flipped < 0.1f ? 1 : 0;
		}
	}
	if (unmatched * 50 > y.VertexNum)
	{
		Report("%s: 位置か UV の合わない頂点 %d / %d", when, unmatched, y.VertexNum);
	}
	if (different * 50 > y.VertexNum)
	{
		Report(
		    "%s: 法線の違う頂点 %d / %d (うち Z を反転すると合うもの "
		    "%d)。面の裏を向く割合 "
		    "%.3f / %.3f",
		    when, different, y.VertexNum, z_flipped, BackfacingNormals(x), BackfacingNormals(y));
	}
}

// 骨の数が違っても比べられるように、名前で対応させる。
void CompareFrames(int a, int b, const char* when)
{
	std::map<std::string, int> by_name;
	for (int i = 0; i < MV1GetFrameNum(b); ++i)
	{
		by_name.emplace(WideToUtf8(MV1GetFrameName(b, i)), i);
	}
	float size = 1e-3f;
	float worst = 0.0f;
	std::string worst_name;
	VECTOR worst_a = {};
	VECTOR worst_b = {};
	for (int i = 0; i < MV1GetFrameNum(a); ++i)
	{
		const VECTOR p = MV1GetFramePosition(a, i);
		size = std::max(size, Distance(p, MV1GetFramePosition(a, 0)));
		const std::string name = WideToUtf8(MV1GetFrameName(a, i));
		const auto found = by_name.find(name);
		if (found == by_name.end())
		{
			continue;
		}
		const VECTOR q = MV1GetFramePosition(b, found->second);
		if (!(Distance(p, q) <= worst))
		{
			worst = Distance(p, q);
			worst_name = name;
			worst_a = p;
			worst_b = q;
		}
	}
	if (!(worst <= size * 0.005f))
	{
		Report(
		    "%s: 骨 %s のずれ %.3f (全体 %.1f): (%.2f %.2f %.2f) / (%.2f %.2f "
		    "%.2f)",
		    when, worst_name.c_str(), worst, size, worst_a.x, worst_a.y, worst_a.z, worst_b.x,
		    worst_b.y, worst_b.z);
	}
}

bool Compare(const std::filesystem::path& first, const std::filesystem::path& second)
{
	const auto a = LoadModel(first);
	const auto b = LoadModel(second);
	if (!a || !b)
	{
		Report("読み込めませんでした");
		return false;
	}
	const ModelDocument x = ReadMv1(*a, first);
	const ModelDocument y = ReadMv1(*b, second);

	if (x.nodes.size() != y.nodes.size())
	{
		Report("骨の数 %zu / %zu", x.nodes.size(), y.nodes.size());
	}
	for (std::size_t i = 0; i < std::min(x.nodes.size(), y.nodes.size()); ++i)
	{
		if (x.nodes[i].name != y.nodes[i].name || x.nodes[i].parent != y.nodes[i].parent)
		{
			Report("骨 %zu: %s (親 %d) / %s (親 %d)", i, x.nodes[i].name.c_str(), x.nodes[i].parent,
			       y.nodes[i].name.c_str(), y.nodes[i].parent);
			break;
		}
	}
	const bool both_meshes = x.triangle_count() > 0 && y.triangle_count() > 0;
	if (both_meshes)
	{
		CompareMaterials(x, y);
		CompareMeshes(a->handle(), b->handle(), "初期姿勢");
	}
	CompareFrames(a->handle(), b->handle(), "初期姿勢");

	if (x.clips.size() != y.clips.size())
	{
		Report("アニメーションの数 %zu / %zu", x.clips.size(), y.clips.size());
	}
	for (std::size_t i = 0; i < std::min(x.clips.size(), y.clips.size()); ++i)
	{
		if (x.clips[i].name != y.clips[i].name ||
		    std::abs(x.clips[i].length - y.clips[i].length) > 0.01f)
		{
			Report("アニメーション %zu: %s %g / %s %g", i, x.clips[i].name.c_str(),
			       x.clips[i].length, y.clips[i].name.c_str(), y.clips[i].length);
		}
		const int p = MV1AttachAnim(a->handle(), static_cast<int>(i));
		const int q = MV1AttachAnim(b->handle(), static_cast<int>(i));
		for (const float rate : {0.0f, 0.31f, 0.77f, 1.0f})
		{
			const float time = std::min(x.clips[i].length, y.clips[i].length) * rate;
			MV1SetAttachAnimTime(a->handle(), p, time);
			MV1SetAttachAnimTime(b->handle(), q, time);
			const std::string when = x.clips[i].name + " " + std::to_string(time);
			CompareFrames(a->handle(), b->handle(), when.c_str());
			if (both_meshes && rate > 0.3f && rate < 0.4f)
			{
				CompareMeshes(a->handle(), b->handle(), when.c_str());
			}
		}
		MV1DetachAnim(a->handle(), p);
		MV1DetachAnim(b->handle(), q);
	}
	return true;
}

// 読み戻して書き直したものが、元と同じに動くか。
void Rewrite(const std::filesystem::path& path, const std::filesystem::path& output)
{
	auto document = OpenModel(path);
	if (!document)
	{
		Report("%s", document.error().c_str());
		return;
	}
	const auto checked = CheckConsistency(*document);
	if (!checked)
	{
		Report("%s", checked.error().c_str());
		return;
	}
	if (document->triangle_count() == 0 && document->clips.empty())
	{
		return;
	}
	// 元のファイルを引き継がずに、頂点から組み立てさせる。
	document->source.replace_extension(".dxe");
	Recipe recipe;
	recipe.normalize_weights = false;
	const auto report = ExportModel(*document, recipe, path.parent_path(), output);
	if (!report)
	{
		Report("%s", report.error().c_str());
		return;
	}
	Compare(path, output);
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
	SetConsoleOutputCP(CP_UTF8);
	const bool rewrite = argc == 4 && std::wstring(argv[1]) == L"--rewrite";
	if (argc != 3 && !rewrite)
	{
		std::printf("dxe_compare_mv1 <基準.mv1> <比べる.mv1>\n");
		return 2;
	}
	const auto runtime = DxLibRuntime::StartHidden();
	if (!runtime)
	{
		std::printf("DX ライブラリを始められませんでした\n");
		return 2;
	}
	if (!rewrite)
	{
		Compare(argv[1], argv[2]);
		std::printf("%s: 違い %d 件\n", WideToUtf8(argv[2]).c_str(), g_differences);
		return g_differences == 0 ? 0 : 1;
	}
	std::ifstream list(argv[2]);
	int bad = 0;
	int index = 0;
	for (std::string line; std::getline(list, line); ++index)
	{
		g_differences = 0;
		Rewrite(Utf8ToPath(line),
		        std::filesystem::path(argv[3]) / (std::to_string(index) + ".mv1"));
		if (g_differences > 0)
		{
			std::printf("%s: 違い %d 件\n", line.c_str(), g_differences);
			++bad;
		}
		std::fflush(stdout);
	}
	std::printf("%d 個のうち %d 個に違いがあります\n", index, bad);
	return bad == 0 ? 0 : 1;
}
