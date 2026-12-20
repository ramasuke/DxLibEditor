// 読み込みから書き出しまでを通して確かめる。

#include "dxe/convert.h"

#include <filesystem>

#include <gtest/gtest.h>

#include "DxLib.h"
#include "dxe/mv1_model.h"
#include "dxe/recipe.h"
#include "dxe/text.h"

namespace
{

using namespace dxe;

const std::filesystem::path kData = DXE_TEST_DATA;

std::filesystem::path MakeFolder()
{
	const auto* info = testing::UnitTest::GetInstance()->current_test_info();
	const auto folder = std::filesystem::current_path() / "test_output" / "convert" / info->name();
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

VECTOR TipPosition(int handle, float time)
{
	const int attached = MV1AttachAnim(handle, 0);
	MV1SetAttachAnimTime(handle, attached, time);
	const VECTOR position = MV1GetFramePosition(handle, MV1SearchFrame(handle, L"Tip"));
	MV1DetachAnim(handle, attached);
	return position;
}

TEST(ConvertTest, FbxAndGlbGiveTheSameModel)
{
	const auto folder = MakeFolder();
	for (const char* name : {"flag.fbx", "flag.glb"})
	{
		const auto document = OpenModel(kData / name);
		ASSERT_TRUE(document) << document.error();
		Recipe recipe;
		recipe.scale = std::string(name) == "flag.glb" ? 100.0f : 1.0f;
		const auto output = folder / (std::string(name) + ".mv1");
		const auto report = ExportModel(*document, recipe, "", output);
		ASSERT_TRUE(report) << report.error();
		EXPECT_TRUE(report->warnings.empty());

		const auto model = LoadModel(output);
		ASSERT_TRUE(model) << model.error();
		const int handle = model->handle();
		EXPECT_EQ(MV1GetTriangleListPolygonNum(handle, 0), 16);
		EXPECT_EQ(MV1GetAnimNum(handle), 1);
		EXPECT_FLOAT_EQ(MV1GetAnimTotalTime(handle, 0), 20.0f);
		// 画像が隣に置かれて、読み込めている。
		ASSERT_EQ(MV1GetTextureNum(handle), 1);
		EXPECT_EQ(MV1GetTextureWidth(handle, 0), 16);
		// 根元の骨が X に 0.3 m 動き、25 度傾く。
		const VECTOR tip = TipPosition(handle, 20.0f);
		EXPECT_NEAR(tip.x, 30.0f, 0.1f);
		EXPECT_NEAR(tip.y, 90.63f, 0.1f);
		EXPECT_NEAR(std::abs(tip.z), 42.26f, 0.1f);
	}
}

TEST(ConvertTest, SavesMeshAndAnimationSeparately)
{
	const auto folder = MakeFolder();
	const auto document = OpenModel(kData / "flag.fbx");
	ASSERT_TRUE(document);
	Recipe recipe;
	recipe.save.content = SaveContent::kMeshOnly;
	ASSERT_TRUE(ExportModel(*document, recipe, "", folder / "mesh.mv1"));
	recipe.save.content = SaveContent::kAnimationOnly;
	const auto animation = ExportModel(*document, recipe, "", folder / "anim.mv1");
	ASSERT_TRUE(animation) << animation.error();
	EXPECT_EQ(animation->copied_textures, 0);

	const auto mesh = LoadModel(folder / "mesh.mv1");
	const auto anim = LoadModel(folder / "anim.mv1");
	ASSERT_TRUE(mesh && anim);
	EXPECT_EQ(MV1GetAnimNum(mesh->handle()), 0);
	const int attached = MV1AttachAnim(mesh->handle(), 0, anim->handle());
	ASSERT_GE(attached, 0);
	MV1SetAttachAnimTime(mesh->handle(), attached, 20.0f);
	const int tip = MV1SearchFrame(mesh->handle(), L"Tip");
	EXPECT_NEAR(MV1GetFramePosition(mesh->handle(), tip).x, 30.0f, 0.1f);
}

TEST(ConvertTest, SavesWithReducedPrecision)
{
	const auto folder = MakeFolder();
	const auto document = OpenModel(kData / "flag.fbx");
	ASSERT_TRUE(document);
	Recipe recipe;
	recipe.save = {SaveContent::kAll, true, true, true, true};
	ASSERT_TRUE(ExportModel(*document, recipe, "", folder / "small.mv1"));
	const auto model = LoadModel(folder / "small.mv1");
	ASSERT_TRUE(model);
	EXPECT_NEAR(TipPosition(model->handle(), 20.0f).x, 30.0f, 0.5f);
}

// アルファ用の画像は、色の画像と同じように隣に置いて、.mv1 にパスを書く。
TEST(ConvertTest, WritesAlphaImages)
{
	const auto folder = MakeFolder();
	const auto document = OpenModel(kData / "flag.fbx");
	ASSERT_TRUE(document);
	std::filesystem::copy_file(kData / "cloth.png", folder / "mask.png");
	const std::string key = TextureKeys(*document)[0];
	Recipe recipe;
	recipe.texture_options[key] = OptionsOf(document->textures[0]);
	recipe.texture_options[key].alpha = "mask.png";
	ASSERT_TRUE(ExportModel(*document, recipe, folder, folder / "out" / "flag.mv1"));
	EXPECT_TRUE(std::filesystem::exists(folder / "out" / "flag_textures" / "mask.png"));
	{
		const auto model = LoadModel(folder / "out" / "flag.mv1");
		ASSERT_TRUE(model);
		EXPECT_EQ(WideToUtf8(MV1GetTextureAlphaFilePath(model->handle(), 0)),
		          "flag_textures\\mask.png");
	}

	// 読み戻すと、アルファ用の画像も分かる。.mv1 の直しで外せる。
	const auto opened = OpenModel(folder / "out" / "flag.mv1");
	ASSERT_TRUE(opened) << opened.error();
	ASSERT_EQ(opened->textures.size(), 1u);
	EXPECT_EQ(opened->textures[0].alpha_source_path, "flag_textures\\mask.png");
	EXPECT_EQ(opened->textures[0].alpha_file,
	          (folder / "out" / "flag_textures" / "mask.png").lexically_normal());
	Recipe removing;
	const std::string opened_key = TextureKeys(*opened)[0];
	removing.texture_options[opened_key] = OptionsOf(opened->textures[0]);
	removing.texture_options[opened_key].alpha = "";
	ASSERT_TRUE(ExportModel(*opened, removing, folder / "out", folder / "out" / "plain.mv1"));
	const auto plain = OpenModel(folder / "out" / "plain.mv1");
	ASSERT_TRUE(plain) << plain.error();
	EXPECT_FALSE(plain->textures[0].has_alpha_image());
}

TEST(ConvertTest, EditsMaterialsOfExistingMv1)
{
	const auto folder = MakeFolder();
	const auto document = OpenModel(kData / "flag.fbx");
	ASSERT_TRUE(document);
	ASSERT_TRUE(ExportModel(*document, {}, "", folder / "flag.mv1"));
	std::filesystem::copy_file(kData / "cloth.png", folder / "other.png");

	const auto opened = OpenModel(folder / "flag.mv1");
	ASSERT_TRUE(opened) << opened.error();
	EXPECT_EQ(opened->triangle_count(), 16u);
	ASSERT_EQ(opened->materials.size(), 1u);
	Recipe recipe;
	recipe.materials["Cloth"].diffuse = Vec4{0.25f, 0.5f, 0.75f, 1.0f};
	recipe.materials["Cloth"].double_sided = true;
	recipe.materials["Cloth"].textures[0] = "other.png";
	recipe.materials["Cloth"].textures[2] = "other.png";
	const auto report = ExportModel(*opened, recipe, folder, folder / "edited.mv1");
	ASSERT_TRUE(report) << report.error();

	const auto edited = OpenModel(folder / "edited.mv1");
	ASSERT_TRUE(edited) << edited.error();
	const Material& material = edited->materials[0];
	EXPECT_EQ(material.diffuse, (Vec4{0.25f, 0.5f, 0.75f, 1.0f}));
	EXPECT_TRUE(material.double_sided);
	ASSERT_NE(material.texture(TextureSlot::kDiffuse), kNone);
	EXPECT_EQ(edited->textures[material.texture(TextureSlot::kDiffuse)].source_path, "other.png");
	EXPECT_NE(material.texture(TextureSlot::kNormal), kNone);
	// 触っていないところは、そのまま残る。
	ASSERT_EQ(edited->clips.size(), 1u);
	EXPECT_EQ(edited->clips[0].name, opened->clips[0].name);
	const auto model = LoadModel(folder / "edited.mv1");
	EXPECT_NEAR(TipPosition(model->handle(), 20.0f).x, 30.0f, 0.1f);
}

}  // namespace
