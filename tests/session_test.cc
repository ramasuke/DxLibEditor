#include "session.h"

#include <cmath>
#include <filesystem>

#include <gtest/gtest.h>

#include "DxLib.h"
#include "dxe/mv1_model.h"

namespace
{

using namespace dxe;

const std::filesystem::path kData = DXE_TEST_DATA;

class SessionTest : public testing::Test
{
protected:
	void SetUp() override
	{
		const auto* info = testing::UnitTest::GetInstance()->current_test_info();
		folder_ = std::filesystem::current_path() / "test_output" / "session" / info->name();
		std::filesystem::remove_all(folder_);
		std::filesystem::create_directories(folder_);
		for (const char* name : {"flag.fbx", "cloth.png"})
		{
			std::filesystem::copy_file(kData / name, folder_ / name);
		}
		const auto opened = session_.Open(folder_ / "flag.fbx");
		ASSERT_TRUE(opened) << opened.error();
	}

	std::filesystem::path folder_;
	Session session_;
};

TEST_F(SessionTest, UndoAndRedo)
{
	EXPECT_FALSE(session_.CanUndo());
	session_.recipe().scale = 2.0f;
	session_.Commit();
	session_.recipe().scale = 3.0f;
	session_.recipe().clear_emissive = true;
	session_.Commit();
	// 変わっていなければ、履歴は増えない。
	session_.Commit();

	session_.Undo();
	EXPECT_EQ(session_.recipe().scale, 2.0f);
	EXPECT_FALSE(session_.recipe().clear_emissive);
	session_.Undo();
	EXPECT_EQ(session_.recipe(), Recipe{});
	EXPECT_FALSE(session_.CanUndo());
	session_.Redo();
	EXPECT_EQ(session_.recipe().scale, 2.0f);

	// 戻したあとに別の直しをすると、その先の履歴は消える。
	session_.recipe().scale = 5.0f;
	session_.Commit();
	EXPECT_FALSE(session_.CanRedo());
	session_.Undo();
	EXPECT_EQ(session_.recipe().scale, 2.0f);
}

TEST_F(SessionTest, UndoOfUncommittedEditReturnsToLastCommit)
{
	session_.recipe().scale = 2.0f;
	EXPECT_TRUE(session_.CanUndo());
	session_.Undo();
	EXPECT_EQ(session_.recipe().scale, 1.0f);
	session_.Redo();
	EXPECT_EQ(session_.recipe().scale, 2.0f);
}

TEST_F(SessionTest, EditsSurviveReopeningAndReplacingTheSource)
{
	session_.recipe().scale = 0.5f;
	session_.recipe().materials["Cloth"].diffuse = Vec4{0, 1, 0, 1};
	session_.recipe().clips[ClipKeys(session_.original())[0]] = {{"wave", 0.0f, 10.0f}};
	session_.Commit();
	EXPECT_TRUE(session_.has_unsaved_changes());
	const auto report = session_.Export();
	ASSERT_TRUE(report) << report.error();
	EXPECT_EQ(report->path, folder_ / "flag.mv1");
	// 画像はもう隣にあるので、コピーしない。
	EXPECT_EQ(report->copied_textures, 0);
	EXPECT_FALSE(session_.has_unsaved_changes());
	EXPECT_TRUE(std::filesystem::exists(folder_ / "flag.dxe.json"));

	// モデルを作り直した (ここでは同じものを置き直した) あとも、同じ直しがかかる。
	std::filesystem::copy_file(kData / "flag.fbx", folder_ / "flag.fbx",
	                           std::filesystem::copy_options::overwrite_existing);
	Session second;
	ASSERT_TRUE(second.Open(folder_ / "flag.fbx"));
	EXPECT_EQ(second.recipe(), session_.recipe());
	EXPECT_FALSE(second.has_unsaved_changes());
	ASSERT_TRUE(second.Export());

	const auto model = LoadModel(folder_ / "flag.mv1");
	ASSERT_TRUE(model);
	const int handle = model->handle();
	EXPECT_EQ(MV1GetMaterialDifColor(handle, 0).g, 1.0f);
	EXPECT_EQ(MV1GetMaterialDifColor(handle, 0).r, 0.0f);
	EXPECT_STREQ(MV1GetAnimName(handle, 0), L"wave");
	EXPECT_FLOAT_EQ(MV1GetAnimTotalTime(handle, 0), 10.0f);
	MV1SetupReferenceMesh(handle, -1, TRUE);
	EXPECT_NEAR(MV1GetReferenceMesh(handle, -1, TRUE).MaxPosition.y, 100.0f, 0.1f);
}

TEST_F(SessionTest, OutputPathFollowsTheRecipe)
{
	session_.recipe().output = "../out/result.mv1";
	EXPECT_EQ(session_.output_path(), folder_.parent_path() / "out" / "result.mv1");
}

// Blender のアドオンは、一時フォルダに書いたモデルを、.blend の隣の直しで開く。
TEST_F(SessionTest, RecipeFileCanLiveAwayFromTheModel)
{
	const auto temporary = folder_ / "temporary";
	const auto blend = folder_ / "blend";
	std::filesystem::create_directories(temporary);
	std::filesystem::create_directories(blend);
	std::filesystem::copy_file(kData / "flag.fbx", temporary / "flag.fbx");

	Session session;
	ASSERT_TRUE(session.Open(temporary / "flag.fbx", blend / "hero.dxe.json"));
	EXPECT_EQ(session.recipe_path(), blend / "hero.dxe.json");
	EXPECT_EQ(session.recipe_directory(), blend);
	// 書き出し先は、一時フォルダではなく直しの隣。
	EXPECT_EQ(session.output_path(), blend / "flag.mv1");

	session.recipe().scale = 0.5f;
	ASSERT_FALSE(TextureKeys(session.original()).empty());
	session.recipe().textures[TextureKeys(session.original())[0]] = "../cloth.png";
	session.Commit();
	ASSERT_TRUE(session.Save());
	EXPECT_TRUE(std::filesystem::exists(blend / "hero.dxe.json"));
	EXPECT_FALSE(std::filesystem::exists(temporary / "flag.dxe.json"));

	// 開き直すと、同じ直しを読む。画像のパスは直しのフォルダから。
	Session again;
	ASSERT_TRUE(again.Open(temporary / "flag.fbx", blend / "hero.dxe.json"));
	EXPECT_EQ(again.recipe().scale, 0.5f);
	const auto report = again.Export();
	ASSERT_TRUE(report) << report.error();
	EXPECT_EQ(report->path, blend / "flag.mv1");
	// 画像は直しのフォルダから見つかり、書き出し先の隣にコピーされる。
	EXPECT_EQ(report->copied_textures, 1);

	// 直しを決めずに開き直せば、元のとおりモデルの隣。
	ASSERT_TRUE(again.Open(temporary / "flag.fbx"));
	EXPECT_EQ(again.recipe_path(), temporary / "flag.dxe.json");
	EXPECT_EQ(again.recipe().scale, 1.0f);
}

// Blender の 1 m を 100 にして開く。直しの大きさは、その上にかかる。読み直しても同じ。
TEST_F(SessionTest, SourceScaleIsAppliedBeforeTheRecipe)
{
	const Vec3 plain = session_.original().meshes.at(0).positions.at(0);
	Session scaled;
	ASSERT_TRUE(scaled.Open(folder_ / "flag.fbx", {}, 100.0f));
	const Vec3 big = scaled.original().meshes.at(0).positions.at(0);
	EXPECT_NEAR(big.x, plain.x * 100.0f, 1e-3f * std::abs(big.x) + 1e-4f);
	EXPECT_NEAR(big.y, plain.y * 100.0f, 1e-3f * std::abs(big.y) + 1e-4f);
	EXPECT_EQ(scaled.recipe().scale, 1.0f);

	ASSERT_TRUE(scaled.Reload());
	EXPECT_EQ(scaled.original().meshes.at(0).positions.at(0), big);
	scaled.recipe().scale = 2.0f;
	EXPECT_NEAR(scaled.Apply().document.meshes.at(0).positions.at(0).y, big.y * 2.0f,
	            1e-3f * std::abs(big.y) + 1e-4f);
}

TEST_F(SessionTest, FailedOpenKeepsTheCurrentModel)
{
	session_.recipe().scale = 2.0f;
	EXPECT_FALSE(session_.Open(folder_ / "none.fbx"));
	EXPECT_TRUE(session_.is_open());
	EXPECT_EQ(session_.recipe().scale, 2.0f);
}

TEST_F(SessionTest, Mv1IsNotOverwrittenByDefault)
{
	ASSERT_TRUE(session_.Export());
	Session mv1;
	ASSERT_TRUE(mv1.Open(folder_ / "flag.mv1"));
	EXPECT_TRUE(mv1.is_mv1());
	EXPECT_EQ(mv1.output_path(), folder_ / "flag_edited.mv1");
}

TEST_F(SessionTest, Mv1DoesNotShareFixesWithItsSource)
{
	session_.recipe().scale = 2.0f;
	session_.Commit();
	ASSERT_TRUE(session_.Export());
	Session mv1;
	ASSERT_TRUE(mv1.Open(folder_ / "flag.mv1"));
	EXPECT_EQ(mv1.recipe(), Recipe{});
	EXPECT_EQ(mv1.recipe_path(), folder_ / "flag.mv1.dxe.json");
}

TEST_F(SessionTest, EditingLeavesTheSourceFile)
{
	session_.recipe().scale = 2.0f;
	session_.Commit();
	const Bounds scaled = ComputeBounds(session_.Apply().document);
	const auto edited = session_.Edit("名前",
	                                  [](ModelDocument& document)
	                                  {
		                                  document.nodes[0].name = "renamed";
		                                  return true;
	                                  });
	ASSERT_TRUE(edited) << edited.error();
	EXPECT_TRUE(*edited);
	EXPECT_TRUE(session_.is_edited());
	EXPECT_TRUE(session_.has_unsaved_changes());
	EXPECT_EQ(session_.undo_name(), "名前");
	// 大きさの直しは焼き込まれて、2 回はかからない。
	EXPECT_EQ(session_.recipe().scale, 1.0f);
	EXPECT_LT(Length(ComputeBounds(session_.Apply().document).size() - scaled.size()), 0.01f);

	EXPECT_TRUE(session_.Undo());
	EXPECT_FALSE(session_.is_edited());
	EXPECT_EQ(session_.recipe().scale, 2.0f);
	EXPECT_NE(session_.original().nodes[0].name, "renamed");
	EXPECT_TRUE(session_.Redo());
	EXPECT_EQ(session_.original().nodes[0].name, "renamed");
}

TEST_F(SessionTest, MergedEditsAreUndoneTogether)
{
	const std::string name = session_.original().nodes[0].name;
	const auto rename = [&](const std::string& to, bool merge)
	{
		return session_.Edit(
		    "名前",
		    [&](ModelDocument& document)
		    {
			    document.nodes[0].name = to;
			    return true;
		    },
		    merge);
	};
	ASSERT_TRUE(rename("a", false));
	ASSERT_TRUE(rename("b", true));
	EXPECT_EQ(session_.original().nodes[0].name, "b");
	EXPECT_TRUE(session_.Undo());
	EXPECT_EQ(session_.original().nodes[0].name, name);
	EXPECT_FALSE(session_.CanUndo());
	EXPECT_TRUE(session_.Redo());
	EXPECT_EQ(session_.original().nodes[0].name, "b");

	// 間に直しが入ったら、まとめない。
	session_.recipe().scale = 2.0f;
	ASSERT_TRUE(rename("c", true));
	EXPECT_TRUE(session_.Undo());
	EXPECT_EQ(session_.original().nodes[0].name, "b");
	EXPECT_EQ(session_.recipe().scale, 2.0f);
}

TEST_F(SessionTest, BrokenEditsAreRefused)
{
	const ModelDocument before = session_.original();
	const auto broken = session_.Edit("壊す",
	                                  [](ModelDocument& document)
	                                  {
		                                  document.meshes[0].node = 999;
		                                  return true;
	                                  });
	EXPECT_FALSE(broken);
	EXPECT_EQ(session_.original(), before);
	EXPECT_FALSE(session_.CanUndo());
	const auto nothing = session_.Edit("何もしない", [](ModelDocument&) { return false; });
	ASSERT_TRUE(nothing);
	EXPECT_FALSE(*nothing);
	EXPECT_FALSE(session_.CanUndo());
}

TEST_F(SessionTest, SavesAndOpensAProject)
{
	ASSERT_TRUE(session_.Edit("色",
	                          [](ModelDocument& document)
	                          {
		                          document.materials[0].toon.enabled = true;
		                          document.materials[0].toon.outline_width = 0.5f;
		                          document.rigid_bodies.push_back({.name = "body", .node = 0});
		                          return true;
	                          }));
	const std::filesystem::path file = folder_ / L"旗.dxe";
	const auto saved = session_.SaveProjectAs(file);
	ASSERT_TRUE(saved) << saved.error();
	EXPECT_FALSE(session_.has_unsaved_changes());
	const ModelDocument expected = session_.original();

	Session again;
	const auto opened = again.Open(file);
	ASSERT_TRUE(opened) << opened.error();
	EXPECT_TRUE(again.is_edited());
	EXPECT_EQ(again.project_path(), file);
	EXPECT_EQ(again.original().materials, expected.materials);
	EXPECT_EQ(again.original().meshes, expected.meshes);
	EXPECT_EQ(again.original().clips, expected.clips);
	EXPECT_EQ(again.original().rigid_bodies, expected.rigid_bodies);
}

TEST_F(SessionTest, StartsFromNothing)
{
	session_.New();
	EXPECT_TRUE(session_.is_open());
	EXPECT_TRUE(session_.is_edited());
	EXPECT_FALSE(session_.CanUndo());
	EXPECT_TRUE(session_.original().nodes.empty());
}

}  // namespace
