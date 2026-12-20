#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>

#include <gtest/gtest.h>

#include "dxe/animation.h"
#include "dxe/diagnose.h"
#include "dxe/document_ops.h"
#include "dxe/import.h"
#include "dxe/keys.h"
#include "dxe/recipe.h"
#include "dxe/skeleton.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"
#include "test_models.h"

namespace
{

using namespace dxe;

void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance = 1e-3f)
{
	EXPECT_NEAR(actual.x, expected.x, tolerance);
	EXPECT_NEAR(actual.y, expected.y, tolerance);
	EXPECT_NEAR(actual.z, expected.z, tolerance);
}

Quat FromEuler(const Vec3& angles)
{
	return FromAxisAngle({0, 0, 1}, angles.z) * FromAxisAngle({0, 1, 0}, angles.y) *
	       FromAxisAngle({1, 0, 0}, angles.x);
}

// 真上や真下を向く所でも、角度に直して戻したときに向きが変わらないこと。
TEST(MathTest, EulerAnglesKeepTheRotation)
{
	constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
	for (const float pole : {kQuarter, -kQuarter})
	{
		for (const float offset : {0.0f, 1e-5f, 3e-4f, 1e-3f, 0.1f, 1.0f})
		{
			const Quat q = FromEuler({0.3f, pole - std::copysign(offset, pole), -0.7f});
			const Quat back = FromEuler(ToEulerXyz(q));
			for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}})
			{
				EXPECT_LT(Length(Rotate(axis, q) - Rotate(axis, back)), 2e-6f) << offset;
			}
		}
	}
}

// カーブを続けて描くための角度は、同じ回転のまま、前の値に近い表し方になる。
TEST(MathTest, NearestEulerAnglesKeepTheRotation)
{
	ExpectNear(NearestEulerDegrees({10, 20, -179}, {10, 20, 179}), {10, 20, 181}, 1e-3f);
	ExpectNear(NearestEulerDegrees({10, 20, 30}, {190, 160, 210}), {190, 160, 210}, 1e-3f);
	ExpectNear(NearestEulerDegrees({10, 20, 30}, {0, 0, 0}), {10, 20, 30}, 1e-3f);
	for (const Vec3& reference : {Vec3{190, 160, 210}, Vec3{-350, 380, 30}, Vec3{100, 90, -90}})
	{
		const Vec3 angles{10, 20, 30};
		const Quat q = FromEulerDegrees(angles);
		const Quat other = FromEulerDegrees(NearestEulerDegrees(angles, reference));
		for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}})
		{
			EXPECT_LT(Length(Rotate(axis, q) - Rotate(axis, other)), 1e-5f);
		}
	}
}

// テストごとの空のフォルダ。
std::filesystem::path MakeFolder()
{
	const auto* info = testing::UnitTest::GetInstance()->current_test_info();
	const auto folder = std::filesystem::current_path() / "test_output" / "core" / info->name();
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

void WriteText(const std::filesystem::path& path, const std::string& text)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << text;
}

std::string ReadText(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// 時刻 time での、ノードの位置。
Vec3 NodePosition(ModelDocument document, const Clip& clip, int node, float time)
{
	const auto value = [time](const auto& keys, auto fallback)
	{
		if (keys.empty())
		{
			return fallback;
		}
		for (const auto& key : keys)
		{
			if (std::abs(key.time - time) < 1e-4f)
			{
				return key.value;
			}
		}
		return keys.back().value;
	};
	for (const NodeTrack& track : clip.tracks)
	{
		Node& target = document.nodes[track.node];
		target.translation = value(track.translation, target.translation);
		target.rotation = value(track.rotation, target.rotation);
		target.scale = value(track.scale, target.scale);
	}
	return TransformPoint({}, ComputeWorldMatrices(document)[node]);
}

TEST(MathTest, DecomposeIsInverseOfCompose)
{
	const Quat rotation = Normalize(Quat{0.3f, -0.5f, 0.2f, 0.7f});
	const Mat4 m = ComposeTransform({1, 2, 3}, rotation, {2, 3, 4});
	const Transform t = Decompose(m);
	ExpectNear(t.translation, {1, 2, 3});
	ExpectNear(t.scale, {2, 3, 4});
	ExpectNear(Rotate({1, 2, 3}, t.rotation), Rotate({1, 2, 3}, rotation));
}

TEST(KeysTest, RemovesOnlyRedundantKeys)
{
	std::vector<Key<float>> keys;
	for (int i = 0; i <= 10; ++i)
	{
		keys.push_back({static_cast<float>(i), i <= 5 ? i * 2.0f : 10.0f});
	}
	const auto reduced = ReduceKeys(keys, 1e-4f);
	ASSERT_EQ(reduced.size(), 3u);
	EXPECT_EQ(reduced[1].time, 5.0f);
	EXPECT_EQ(ReduceKeys(std::vector<Key<float>>(5, {1.0f, 3.0f}), 1e-4f).size(), 1u);
}

TEST(KeysTest, SlowDriftDoesNotAccumulateError)
{
	// 1 つずつの差は tolerance より小さいが、全体では大きく曲がる。
	std::vector<Key<float>> keys;
	for (int i = 0; i <= 1000; ++i)
	{
		const float t = static_cast<float>(i) / 1000.0f;
		keys.push_back({static_cast<float>(i), t * t});
	}
	const auto reduced = ReduceKeys(keys, 1e-3f);
	EXPECT_LT(reduced.size(), 60u);
	std::size_t next = 1;
	for (const Key<float>& key : keys)
	{
		while (reduced[next].time < key.time)
		{
			++next;
		}
		const Key<float>& a = reduced[next - 1];
		const Key<float>& b = reduced[next];
		const float t = (key.time - a.time) / (b.time - a.time);
		EXPECT_NEAR(a.value + (b.value - a.value) * t, key.value, 1.1e-3f);
	}
}

TEST(RecipeTest, JsonRoundTrip)
{
	Recipe recipe;
	recipe.scale = 0.1f;
	recipe.rotation = {90, 0, -45};
	recipe.rebuild_normals = true;
	recipe.clear_emissive = true;
	recipe.fill_ambient = true;
	recipe.materials["肌"].diffuse = Vec4{0.1f, 0.2f, 0.3f, 1};
	recipe.materials["肌"].double_sided = true;
	recipe.materials["肌"].textures[0] = "tex/肌.png";
	recipe.materials["肌"].textures[2] = "";
	recipe.textures["old"] = "new.png";
	recipe.texture_options["old"].alpha = "old_透明.png";
	recipe.texture_options["old"].wrap_u = false;
	recipe.clips["mixamo.com"] = {{"走る", 0.0f, 20.0f}, {"止まる", 20.0f, std::nullopt}};
	recipe.clips["消す"] = {};
	recipe.save.content = SaveContent::kMeshOnly;
	recipe.save.animation_16bit = true;
	recipe.texture_folder = "textures";
	recipe.output = "../モデル.mv1";

	const std::string json = RecipeToJson(recipe);
	EXPECT_NE(json.find("\"scale\": 0.1,"), std::string::npos) << json;
	const auto loaded = RecipeFromJson(json);
	ASSERT_TRUE(loaded) << loaded.error();
	EXPECT_EQ(*loaded, recipe) << json;
}

TEST(RecipeTest, RejectsBrokenFiles)
{
	EXPECT_FALSE(RecipeFromJson("{"));
	EXPECT_FALSE(RecipeFromJson("{}"));
	EXPECT_FALSE(RecipeFromJson(R"({"format": "dxlibeditor-recipe", "version": 99})"));
	EXPECT_FALSE(RecipeFromJson(R"({"format": "dxlibeditor-recipe", "scale": "big"})"));
}

TEST(RecipeTest, KeysAreUniqueForDuplicateNames)
{
	ModelDocument document;
	document.materials = {{.name = "a"}, {.name = "a"}, {.name = "b"}};
	EXPECT_EQ(MaterialKeys(document), (std::vector<std::string>{"a", "a#2", "b"}));
}

TEST(RecipeTest, ScaleAndRotationMoveTheWholeAnimation)
{
	ModelDocument original = test::MakeSkinnedStrip();
	original.clips.push_back(test::MakeBendClip());
	Recipe recipe;
	recipe.scale = 2.0f;
	recipe.rotation = {90, 0, 0};
	const ModelDocument edited = ApplyRecipe(original, recipe, "").document;

	const Quat turn = FromAxisAngle({1, 0, 0}, std::numbers::pi_v<float> / 2.0f);
	for (const float time : {0.0f, 30.0f})
	{
		for (int node = 0; node < 3; ++node)
		{
			const Vec3 before = NodePosition(original, original.clips[0], node, time);
			const Vec3 after = NodePosition(edited, edited.clips[0], node, time);
			ExpectNear(after, Rotate(before * 2.0f, turn));
		}
	}
	// 高さ 200・幅 100 の帯が、倍になって奥に倒れる。
	ExpectNear(ComputeBounds(edited).size(), {200, 0, 400}, 0.01f);
}

TEST(RecipeTest, ZUpModelStandsUpWithNinetyDegrees)
{
	// 右手系の +Z は、Z を反転したあとは -Z になる。
	const Quat turn = FromAxisAngle({1, 0, 0}, std::numbers::pi_v<float> / 2.0f);
	ExpectNear(Rotate({0, 0, -1}, turn), {0, 1, 0});
}

TEST(RecipeTest, EditsMaterialsAndReportsMissingNames)
{
	const auto folder = MakeFolder();
	WriteText(folder / "new.png", "x");
	ModelDocument original = test::MakeQuad();
	Recipe recipe;
	recipe.clear_emissive = true;
	recipe.materials["赤"].diffuse = Vec4{0, 1, 0, 1};
	recipe.materials["赤"].textures[0] = "new.png";
	recipe.materials["青"].power = 1.0f;
	const AppliedRecipe applied = ApplyRecipe(original, recipe, folder);
	const Material& material = applied.document.materials[0];
	EXPECT_EQ(material.diffuse, (Vec4{0, 1, 0, 1}));
	EXPECT_EQ(material.emissive, Vec4{});
	EXPECT_EQ(material.power, 12.0f);
	ASSERT_EQ(material.texture(TextureSlot::kDiffuse), 0);
	EXPECT_EQ(applied.document.textures[0].file, folder / "new.png");
	ASSERT_EQ(applied.warnings.size(), 1u);
	EXPECT_NE(applied.warnings[0].find("青"), std::string::npos);
}

TEST(RecipeTest, FillsOnlyBlackAmbient)
{
	ModelDocument original = test::MakeQuad();
	original.materials.push_back(original.materials[0]);
	original.materials[0].ambient = {};
	Recipe recipe;
	recipe.fill_ambient = true;
	const auto materials = ApplyRecipe(original, recipe, "").document.materials;
	EXPECT_EQ(materials[0].ambient, (Vec4{1.0f, 0.25f, 0.125f, 0.0f}));
	EXPECT_EQ(materials[1].ambient, original.materials[1].ambient);
}

TEST(RecipeTest, SplitsRenamesAndRemovesClips)
{
	ModelDocument original = test::MakeSkinnedStrip();
	original.clips = {test::MakeBendClip(), test::MakeBendClip()};
	original.clips[1].name = "いらない";
	Recipe recipe;
	recipe.clips["曲げる"] = {{"前半", std::nullopt, 15.0f}, {"後半", 15.0f, std::nullopt}};
	recipe.clips["いらない"] = {};
	const auto clips = ApplyRecipe(original, recipe, "").document.clips;
	ASSERT_EQ(clips.size(), 2u);
	EXPECT_EQ(clips[0].name, "前半");
	EXPECT_FLOAT_EQ(clips[0].length, 15.0f);
	EXPECT_EQ(clips[1].name, "後半");
	EXPECT_FLOAT_EQ(clips[1].length, 15.0f);
	// 切り口の値は、元の途中の値と同じ。
	const auto& first = clips[0].tracks[0].translation;
	const auto& second = clips[1].tracks[0].translation;
	EXPECT_FLOAT_EQ(first.back().value.x, 15.0f);
	EXPECT_FLOAT_EQ(second.front().time, 0.0f);
	EXPECT_FLOAT_EQ(second.front().value.x, 15.0f);
	EXPECT_FLOAT_EQ(second.back().value.x, 30.0f);
}

TEST(MathTest, FormatsSizesWithoutExponents)
{
	EXPECT_EQ(FormatSize({71.0f, 165.0f, 39.6f}), "71 x 165 x 39.6");
	EXPECT_EQ(FormatSize({16500.0f, 1234567.0f, 0.0125f}), "16500 x 1234567 x 0.0125");
}

TEST(RecipeTest, WarnsWhenAClipRangeIsOutside)
{
	ModelDocument original = test::MakeSkinnedStrip();
	original.clips = {test::MakeBendClip()};
	Recipe recipe;
	recipe.clips["曲げる"] = {{"中", 0.0f, 30.0f}, {"はみ出し", 20.0f, 40.0f}, {"外", 31.0f, {}}};
	const AppliedRecipe applied = ApplyRecipe(original, recipe, "");
	ASSERT_EQ(applied.warnings.size(), 2u);
	EXPECT_NE(applied.warnings[0].find("はみ出し"), std::string::npos);
	EXPECT_NE(applied.warnings[1].find("外"), std::string::npos);
}

TEST(MeshTest, LimitsBonesPerVertexKeepingTheStrongest)
{
	Mesh mesh;
	mesh.positions.resize(1);
	for (int i = 0; i < 12; ++i)
	{
		SkinBone bone;
		bone.node = i;
		bone.weights = {{0, (i + 1) / 78.0f}};
		mesh.skin.push_back(bone);
	}
	EXPECT_EQ(LimitBonesPerVertex(mesh, 8), 1);
	ASSERT_EQ(mesh.skin.size(), 8u);
	EXPECT_EQ(mesh.skin.front().node, 4);
	float total = 0.0f;
	for (const SkinBone& bone : mesh.skin)
	{
		total += bone.weights[0].weight;
	}
	EXPECT_NEAR(total, 1.0f, 1e-5f);
}

TEST(TextureTest, PlacesImagesNextToTheModel)
{
	const auto folder = MakeFolder();
	WriteText(folder / "source/a/body.png", "1");
	WriteText(folder / "source/b/body.png", "2");
	WriteText(folder / "out/tex/near.png", "3");
	WriteText(folder / "source/a/body_alpha.png", "4");
	ModelDocument document;
	document.textures.resize(6);
	document.textures[0].file = folder / "source/a/body.png";
	document.textures[0].alpha_source_path = "body_alpha.png";
	document.textures[0].alpha_file = folder / "source/a/body_alpha.png";
	// 隣にあるアルファ用の画像は、その場所のまま使う。
	document.textures[2].alpha_source_path = "near.png";
	document.textures[2].alpha_file = folder / "out/tex/near.png";
	// 色の画像を書かないなら、アルファ用の画像も書かない。
	document.textures[4].alpha_source_path = "lost_alpha.png";
	document.textures[1].file = folder / "source/b/body.png";
	document.textures[2].file = folder / "out/tex/near.png";
	document.textures[3].source_path = "C:\\old\\lost.png";
	document.textures[4].source_path = "image.webp";
	document.textures[4].embedded = std::make_shared<const std::vector<std::uint8_t>>(
	    std::vector<std::uint8_t>{'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'});
	document.textures[5].file = folder / "source/a/body.png";
	for (int i = 0; i < 5; ++i)
	{
		Material material;
		material.texture(TextureSlot::kDiffuse) = i;
		document.materials.push_back(material);
	}

	const TexturePlan plan = PlanTextures(document, folder / "out", "m_textures");
	EXPECT_EQ(plan.paths[0], "m_textures\\body.png");
	EXPECT_EQ(plan.paths[1], "m_textures\\body_2.png");
	// もう隣にある画像は、その場所のまま使う。
	EXPECT_EQ(plan.paths[2], "tex\\near.png");
	EXPECT_EQ(plan.paths[3], "m_textures\\lost.png");
	EXPECT_EQ(plan.missing, std::vector<int>{3});
	// 開けない形式の画像を指すと、.mv1 ごと読めなくなる。
	EXPECT_EQ(plan.paths[4], "");
	// 使われていない画像は書き出さない。
	EXPECT_EQ(plan.paths[5], "");
	EXPECT_EQ(plan.alpha_paths[0], "m_textures\\body_alpha.png");
	EXPECT_EQ(plan.alpha_paths[1], "");
	EXPECT_EQ(plan.alpha_paths[2], "tex\\near.png");
	EXPECT_EQ(plan.alpha_paths[4], "");
	EXPECT_EQ(plan.copies.size(), 3u);
	ASSERT_TRUE(CopyTextures(document, plan));
	EXPECT_TRUE(std::filesystem::exists(folder / "out/m_textures/body_2.png"));
	EXPECT_EQ(ReadText(folder / "out/m_textures/body_alpha.png"), "4");
}

TEST(DiagnoseTest, FindsProblems)
{
	ModelDocument document = test::MakeSkinnedStrip();
	document.textures.push_back({.name = "lost", .source_path = "C:\\old\\lost.png"});
	document.materials[0].texture(TextureSlot::kDiffuse) = 0;
	document.meshes[0].skin[0].weights[0].weight = 0.5f;
	const auto has = [issues = Diagnose(document)](IssueKind kind)
	{ return std::ranges::any_of(issues, [kind](const Issue& i) { return i.kind == kind; }); };
	EXPECT_TRUE(has(IssueKind::kMissingTexture));
	EXPECT_TRUE(has(IssueKind::kGreyEmissive));
	EXPECT_TRUE(has(IssueKind::kWeightSum));
	EXPECT_FALSE(has(IssueKind::kUnusualSize));
	EXPECT_FALSE(has(IssueKind::kNoNormals));
}

TEST(DiagnoseTest, FindsClipsThatDoNotMove)
{
	const Quat turned = FromAxisAngle({0, 1, 0}, 0.5f);
	NodeTrack still{.node = 0};
	still.translation = {{0.0f, {1, 2, 3}}, {10.0f, {1, 2, 3}}};
	// q と -q は同じ向きなので、動いていない。
	still.rotation = {{0.0f, turned}, {10.0f, {-turned.x, -turned.y, -turned.z, -turned.w}}};
	const Clip stopped{.name = "stopped", .length = 10.0f, .tracks = {still}};
	EXPECT_TRUE(IsStillClip(stopped));

	Clip moving = stopped;
	moving.tracks[0].translation[1].value.x = 1.1f;
	EXPECT_FALSE(IsStillClip(moving));
	// 1 フレームの姿勢と、中身を読めないアニメーションは知らせない。
	Clip pose = stopped;
	pose.length = 0.0f;
	EXPECT_FALSE(IsStillClip(pose));
	EXPECT_FALSE(IsStillClip({.name = "unknown", .length = 10.0f}));

	ModelDocument document;
	document.nodes = {{.name = "root"}};
	document.clips = {stopped, moving, stopped, stopped, stopped};
	const auto issues = Diagnose(document);
	const auto found = std::ranges::find(issues, IssueKind::kStillClips, &Issue::kind);
	ASSERT_NE(found, issues.end());
	EXPECT_NE(found->message.find("ほか 1 個"), std::string::npos);
}

TEST(ImportTest, FindsTexturesMovedNextToTheModel)
{
	const auto folder = MakeFolder();
	WriteText(folder / "model.fbm/body.png", "1");
	WriteText(folder / "textures/face.png", "1");
	const auto model = folder / "model.fbx";
	EXPECT_EQ(FindTextureFile(model, {"C:\\Users\\someone\\body.png"}),
	          folder / "model.fbm/body.png");
	EXPECT_EQ(FindTextureFile(model, {"/home/someone/face.png"}), folder / "textures/face.png");
	EXPECT_TRUE(FindTextureFile(model, {"none.png"}).empty());
}

// 鏡に写した動きで曲げたメッシュは、元の動きで曲げたメッシュを X で反転したものと重なる。
// (骨の位置だけでなく、骨の軸まわりのねじれも合っているか。)
TEST(ImportTest, MirroredWalkIsTheMirrorImage)
{
	auto document = ImportModel(std::filesystem::path(DXE_TEST_DATA) / ".." / ".." / "samples" / "robot.fbx");
	ASSERT_TRUE(document) << document.error();
	ASSERT_FALSE(document->clips.empty());
	document->clips.push_back(MirrorClip(*document, document->clips[0]));
	const int last = static_cast<int>(document->clips.size()) - 1;
	const auto posed = [&](int clip, float time)
	{
		ModelDocument copy = *document;
		EXPECT_TRUE(ApplyPose(copy, SamplePose(copy, clip, time)));
		std::vector<Vec3> points;
		for (const Mesh& mesh : copy.meshes)
		{
			const Mat4 to_world = MeshToWorld(copy, mesh);
			for (const Vec3& p : mesh.positions)
			{
				points.push_back(TransformPoint(p, to_world));
			}
		}
		return points;
	};
	for (const float time : {5.0f, 13.0f})
	{
		const std::vector<Vec3> a = posed(0, time);
		const std::vector<Vec3> b = posed(last, time);
		float worst = 0.0f;
		for (const Vec3& q : b)
		{
			float best = 1e30f;
			for (const Vec3& p : a)
			{
				best = std::min(best, Length(Vec3{-p.x, p.y, p.z} - q));
			}
			worst = std::max(worst, best);
		}
		EXPECT_LT(worst, 0.5f) << time;
	}
}

TEST(ImportTest, ReadsFbxMadeWithBlender)
{
	const auto document = ImportModel(std::filesystem::path(DXE_TEST_DATA) / "flag.fbx");
	ASSERT_TRUE(document) << document.error();
	EXPECT_EQ(document->triangle_count(), 16u);
	ASSERT_EQ(document->materials.size(), 1u);
	EXPECT_EQ(document->materials[0].name, "Cloth");
	EXPECT_EQ(document->materials[0].emissive, Vec4{});
	ASSERT_EQ(document->meshes.size(), 1u);
	EXPECT_EQ(document->meshes[0].skin.size(), 2u);
	ASSERT_EQ(document->meshes[0].shapes.size(), 1u);
	ASSERT_EQ(document->clips.size(), 1u);
	EXPECT_FLOAT_EQ(document->clips[0].length, 20.0f);
	EXPECT_TRUE(std::ranges::none_of(Diagnose(*document), [](const Issue& issue)
	                                 { return issue.severity == Severity::kWarning; }));
}

TEST(ImportTest, ReadsTheSameModelFromGlb)
{
	const auto fbx = ImportModel(std::filesystem::path(DXE_TEST_DATA) / "flag.fbx");
	const auto glb = ImportModel(std::filesystem::path(DXE_TEST_DATA) / "flag.glb");
	ASSERT_TRUE(fbx);
	ASSERT_TRUE(glb) << glb.error();
	EXPECT_EQ(glb->triangle_count(), fbx->triangle_count());
	EXPECT_EQ(glb->meshes[0].skin.size(), 2u);
	EXPECT_EQ(glb->meshes[0].shapes.size(), 1u);
	ASSERT_EQ(glb->clips.size(), 1u);
	EXPECT_NEAR(glb->clips[0].length, 20.0f, 0.01f);
	// FBX は cm、glTF は m で書かれている。
	const Vec3 a = ComputeBounds(*fbx).size();
	const Vec3 b = ComputeBounds(*glb).size() * 100.0f;
	ExpectNear(a, b, 0.5f);
	// 最後のフレームでの、先の骨の位置も合う。
	const auto tip = [](const ModelDocument& d)
	{
		const auto it = std::ranges::find(d.nodes, "Tip", &Node::name);
		return NodePosition(d, d.clips[0], static_cast<int>(it - d.nodes.begin()), 20.0f);
	};
	ExpectNear(tip(*fbx), tip(*glb) * 100.0f, 0.5f);
}

TEST(ImportTest, ReportsBrokenFiles)
{
	const auto folder = MakeFolder();
	WriteText(folder / "broken.fbx", "not a model");
	WriteText(folder / "broken.glb", "not a model");
	EXPECT_FALSE(ImportModel(folder / "broken.fbx"));
	EXPECT_FALSE(ImportModel(folder / "broken.glb"));
	EXPECT_FALSE(ImportModel(folder / "none.fbx"));
	EXPECT_FALSE(ImportModel(folder / "model.obj"));
}

}  // namespace
