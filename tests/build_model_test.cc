#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <numbers>
#include <string>

#include <gtest/gtest.h>

#include "DxLib.h"
#include "dxe/animation.h"
#include "dxe/import.h"
#include "dxe/mv1_model.h"
#include "dxe/physics.h"
#include "dxe/shape_keys.h"
#include "dxe/skeleton.h"
#include "dxe/text.h"
#include "test_models.h"

namespace
{

using namespace dxe;

// テストの出力は、公式ビューアーでも開けるように残しておく。
std::filesystem::path OutputPath(const char* name)
{
	const auto directory = std::filesystem::current_path() / "test_output";
	std::filesystem::create_directories(directory);
	return directory / name;
}

Mv1Model SaveAndReload(const ModelDocument& document,
                       const char* name,
                       const SaveOptions& options = {})
{
	const auto path = OutputPath(name);
	std::filesystem::remove(path);
	auto built = BuildModel(document, {});
	EXPECT_TRUE(built) << built.error();
	if (!built)
	{
		return {};
	}
	const auto saved = SaveModel(*built, path, options);
	EXPECT_TRUE(saved) << saved.error();
	auto loaded = LoadModel(path);
	EXPECT_TRUE(loaded) << loaded.error();
	return loaded ? std::move(*loaded) : Mv1Model();
}

void ExpectNear(const VECTOR& actual, const Vec3& expected, float tolerance = 1e-2f)
{
	EXPECT_NEAR(actual.x, expected.x, tolerance);
	EXPECT_NEAR(actual.y, expected.y, tolerance);
	EXPECT_NEAR(actual.z, expected.z, tolerance);
}

TEST(BuildModelTest, SavesQuadWithMaterial)
{
	const Mv1Model model = SaveAndReload(test::MakeQuad(), "quad.mv1");
	ASSERT_TRUE(model);
	const int handle = model.handle();

	ASSERT_EQ(MV1GetFrameNum(handle), 1);
	EXPECT_EQ(WideToUtf8(MV1GetFrameName(handle, 0)), "板");
	EXPECT_EQ(MV1GetTriangleListPolygonNum(handle, 0), 2);

	ASSERT_EQ(MV1GetMaterialNum(handle), 1);
	EXPECT_EQ(WideToUtf8(MV1GetMaterialName(handle, 0)), "赤");
	EXPECT_FLOAT_EQ(MV1GetMaterialDifColor(handle, 0).g, 0.25f);
	EXPECT_FLOAT_EQ(MV1GetMaterialEmiColor(handle, 0).r, 0.5f);
	EXPECT_FLOAT_EQ(MV1GetMaterialSpcColor(handle, 0).b, 0.75f);
	EXPECT_FLOAT_EQ(MV1GetMaterialSpcPower(handle, 0), 12.0f);

	MV1SetupReferenceMesh(handle, -1, TRUE);
	const MV1_REF_POLYGONLIST mesh = MV1GetReferenceMesh(handle, -1, TRUE);
	EXPECT_EQ(mesh.PolygonNum, 2);
	ExpectNear(mesh.MinPosition, {-50, 0, 0});
	ExpectNear(mesh.MaxPosition, {50, 100, 0});
	for (int i = 0; i < mesh.VertexNum; ++i)
	{
		ExpectNear(mesh.Vertexs[i].Normal, {0, 0, -1});
	}
}

// target を正面から見て描いたときの、画面の中心の赤。
int DrawAndReadRed(int handle, const Vec3& target, float camera_z)
{
	SetDrawScreen(DX_SCREEN_BACK);
	ClearDrawScreen();
	SetCameraPositionAndTarget_UpVecY(VGet(target.x, target.y, camera_z),
	                                  VGet(target.x, target.y, target.z));
	MV1DrawModel(handle);
	int r = 0;
	int g = 0;
	int b = 0;
	GetColor2(GetPixel(320, 240), &r, &g, &b);
	return r;
}

// 白い色の画像 (アルファ付きかどうか) に、赤・青・白のアルファ用の画像を重ねて黒の上に描き、
// それぞれの明るさ (= 透明度) を返す。モデルのテクスチャも、読み込むときに同じ関数で作られる。
std::array<int, 3> DrawWithAlphaImage(bool color_has_alpha)
{
	BASEIMAGE color = {};
	BASEIMAGE alpha = {};
	if (color_has_alpha)
	{
		CreateARGB8ColorBaseImage(3, 1, &color);
	}
	else
	{
		CreateXRGB8ColorBaseImage(3, 1, &color);
	}
	CreateXRGB8ColorBaseImage(3, 1, &alpha);
	const int colors[3][3] = {{255, 0, 0}, {0, 0, 255}, {255, 255, 255}};
	for (int x = 0; x < 3; ++x)
	{
		SetPixelBaseImage(&color, x, 0, 255, 255, 255, 255);
		SetPixelBaseImage(&alpha, x, 0, colors[x][0], colors[x][1], colors[x][2], 255);
	}
	const int graph = CreateGraphFromGraphImage(&color, &alpha);
	ReleaseBaseImage(&color);
	ReleaseBaseImage(&alpha);
	SetDrawScreen(DX_SCREEN_BACK);
	SetBackgroundColor(0, 0, 0);
	ClearDrawScreen();
	SetDrawMode(DX_DRAWMODE_NEAREST);
	DrawExtendGraph(0, 0, 300, 100, graph, TRUE);
	SetDrawMode(DX_DRAWMODE_BILINEAR);
	DeleteGraph(graph);
	std::array<int, 3> bright{};
	for (int x = 0; x < 3; ++x)
	{
		int g = 0;
		int b = 0;
		GetColor2(GetPixel(50 + x * 100, 50), &bright[x], &g, &b);
	}
	return bright;
}

// アルファ用の画像は、赤の濃さが透明度になる。色の画像がもうアルファを持っていれば使われない。
TEST(BuildModelTest, AlphaImageUsesItsRed)
{
	EXPECT_EQ(DrawWithAlphaImage(false), (std::array<int, 3>{255, 0, 255}));
	EXPECT_EQ(DrawWithAlphaImage(true), (std::array<int, 3>{255, 255, 255}));
}

// 正面から描いたときの、板の左寄りと右寄りの赤。
std::array<int, 2> DrawAndReadSides(int handle)
{
	SetDrawScreen(DX_SCREEN_BACK);
	SetBackgroundColor(0, 0, 0);
	ClearDrawScreen();
	SetCameraPositionAndTarget_UpVecY(VGet(0, 50, -200), VGet(0, 50, 0));
	MV1DrawModel(handle);
	std::array<int, 2> red{};
	for (int i = 0; i < 2; ++i)
	{
		int g = 0;
		int b = 0;
		GetColor2(GetPixel(i == 0 ? 270 : 370, 240), &red[i], &g, &b);
	}
	return red;
}

// 板に白い画像を張り、左半分が黒のアルファ用の画像を付けると、左半分が透ける。
// .mv1 に書いて DX ライブラリに読ませても、画面のように画像を自分で合わせて渡しても同じ。
// マテリアルの描き方は、DX ライブラリの既定と同じ DX_BLENDMODE_ALPHA でないといけない。
TEST(BuildModelTest, AlphaImageMakesTheTextureTransparent)
{
	BASEIMAGE white = {};
	BASEIMAGE mask = {};
	CreateXRGB8ColorBaseImage(4, 4, &white);
	CreateXRGB8ColorBaseImage(4, 4, &mask);
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			const int v = x < 2 ? 0 : 255;
			SetPixelBaseImage(&white, x, y, 255, 255, 255, 255);
			SetPixelBaseImage(&mask, x, y, v, v, v, 255);
		}
	}
	ASSERT_EQ(SaveBaseImageToPng(OutputPath("white.png").c_str(), &white, 0), 0);
	ASSERT_EQ(SaveBaseImageToPng(OutputPath("half_mask.png").c_str(), &mask, 0), 0);

	ModelDocument document = test::MakeQuad();
	document.textures.push_back({.name = "white"});
	document.materials[0].texture(TextureSlot::kDiffuse) = 0;
	document.materials[0].emissive = {1, 1, 1, 0};
	BuildOptions options;
	options.base_directory = OutputPath("white.png").parent_path();
	options.texture_paths = {"white.png"};
	options.alpha_paths = {"half_mask.png"};
	auto built = BuildModel(document, options);
	ASSERT_TRUE(built) << built.error();
	const auto path = OutputPath("alpha_image.mv1");
	ASSERT_TRUE(SaveModel(*built, path, {}));
	const auto loaded = LoadModel(path);
	ASSERT_TRUE(loaded);
	const std::array<int, 2> from_file = DrawAndReadSides(loaded->handle());
	EXPECT_EQ(from_file[0], 0);
	EXPECT_GT(from_file[1], 200);

	options.load_textures = false;
	options.alpha_paths.clear();
	auto shown = BuildModel(document, options);
	ASSERT_TRUE(shown) << shown.error();
	const int graph = CreateGraphFromGraphImage(&white, &mask);
	MV1SetTextureGraphHandle(shown->handle(), 0, graph, TRUE);
	const std::array<int, 2> from_graph = DrawAndReadSides(shown->handle());
	shown->reset();

	// 描き方が NOBLEND だと、アルファがあっても透けない。
	document.materials[0].blend = BlendMode::kNone;
	auto opaque = BuildModel(document, options);
	ASSERT_TRUE(opaque) << opaque.error();
	MV1SetTextureGraphHandle(opaque->handle(), 0, graph, TRUE);
	EXPECT_GT(DrawAndReadSides(opaque->handle())[0], 200);
	opaque->reset();
	DeleteGraph(graph);
	ReleaseBaseImage(&white);
	ReleaseBaseImage(&mask);
	EXPECT_EQ(from_graph, from_file);
}

TEST(BuildModelTest, FrontFaceIsVisibleFromItsNormalSide)
{
	const Mv1Model model = SaveAndReload(test::MakeQuad(), "quad_facing.mv1");
	ASSERT_TRUE(model);
	EXPECT_GT(DrawAndReadRed(model.handle(), {0, 50, 0}, -200.0f), 0);
	EXPECT_EQ(DrawAndReadRed(model.handle(), {0, 50, 0}, 200.0f), 0);
}

TEST(BuildModelTest, AnimatesSkinnedMesh)
{
	ModelDocument document = test::MakeSkinnedStrip();
	document.clips = {test::MakeBendClip()};
	const Mv1Model model = SaveAndReload(document, "strip.mv1");
	ASSERT_TRUE(model);
	const int handle = model.handle();

	ASSERT_EQ(MV1GetFrameNum(handle), 3);
	ASSERT_EQ(MV1GetAnimNum(handle), 1);
	EXPECT_EQ(WideToUtf8(MV1GetAnimName(handle, 0)), "曲げる");

	const int attached = MV1AttachAnim(handle, 0);
	ASSERT_GE(attached, 0);
	EXPECT_FLOAT_EQ(MV1GetAttachAnimTotalTime(handle, attached), 30.0f);

	// 頂点の並びは変わるので、初めの位置で右上の角 (50, 200, 0) を見つける。
	MV1SetAttachAnimTime(handle, attached, 0.0f);
	MV1SetupReferenceMesh(handle, -1, TRUE);
	int corner = -1;
	const MV1_REF_POLYGONLIST rest = MV1GetReferenceMesh(handle, -1, TRUE);
	for (int i = 0; i < rest.VertexNum; ++i)
	{
		const VECTOR& p = rest.Vertexs[i].Position;
		corner = std::abs(p.x - 50) < 0.1f && std::abs(p.y - 200) < 0.1f ? i : corner;
	}
	ASSERT_NE(corner, -1);
	const auto top_corner = [&](float time)
	{
		MV1SetAttachAnimTime(handle, attached, time);
		MV1RefreshReferenceMesh(handle, -1, TRUE);
		return MV1GetReferenceMesh(handle, -1, TRUE).Vertexs[corner].Position;
	};
	// 先の骨 (高さ 100) を中心に 90 度。(50, 100) が (-100, 50) になり、X に +30。
	ExpectNear(top_corner(30.0f), {-70, 150, 0});
	// 途中は球面線形補間なので、ちょうど 45 度。
	const float s = std::numbers::sqrt2_v<float> / 2.0f;
	ExpectNear(top_corner(15.0f), {15 + (50 - 100) * s, 100 + (50 + 100) * s, 0});
}

TEST(BuildModelTest, SavesMeshAndAnimationSeparately)
{
	ModelDocument document = test::MakeSkinnedStrip();
	document.clips = {test::MakeBendClip()};
	const Mv1Model mesh =
	    SaveAndReload(document, "strip_mesh.mv1", {.content = SaveContent::kMeshOnly});
	const Mv1Model anim =
	    SaveAndReload(document, "strip_anim.mv1", {.content = SaveContent::kAnimationOnly});
	ASSERT_TRUE(mesh);
	ASSERT_TRUE(anim);
	EXPECT_EQ(MV1GetAnimNum(mesh.handle()), 0);
	EXPECT_EQ(MV1GetMeshNum(anim.handle()), 0);
	ASSERT_EQ(MV1GetAnimNum(anim.handle()), 1);

	const int attached = MV1AttachAnim(mesh.handle(), 0, anim.handle(), TRUE);
	ASSERT_GE(attached, 0);
	MV1SetAttachAnimTime(mesh.handle(), attached, 30.0f);
	ExpectNear(MV1GetFramePosition(mesh.handle(), 2), {30, 100, 0});
}

TEST(BuildModelTest, SavesShapesAndTheirAnimation)
{
	ModelDocument document = test::MakeQuad();
	Shape shape;
	shape.name = "伸びる";
	shape.deltas = {{2, {0, 40, 0}, {}}, {3, {0, 40, 0}, {}}};
	document.meshes[0].shapes = {shape};
	Clip clip;
	clip.name = "stretch";
	clip.length = 10.0f;
	clip.shape_tracks = {{0, 0, {{0.0f, 0.0f}, {10.0f, 1.0f}}}};
	document.clips = {clip};
	const Mv1Model model = SaveAndReload(document, "shape.mv1");
	ASSERT_TRUE(model);
	const int handle = model.handle();

	ASSERT_EQ(MV1GetShapeNum(handle), 1);
	EXPECT_EQ(WideToUtf8(MV1GetShapeName(handle, 0)), "伸びる");
	const int attached = MV1AttachAnim(handle, 0);
	ASSERT_GE(attached, 0);
	// 元の上端は 100、伸びきると 140。高さ 120 が見えるかどうかで確かめる。
	MV1SetAttachAnimTime(handle, attached, 0.0f);
	EXPECT_EQ(DrawAndReadRed(handle, {0, 120, 0}, -200.0f), 0);
	MV1SetAttachAnimTime(handle, attached, 10.0f);
	EXPECT_FLOAT_EQ(MV1GetShapeApplyRate(handle, 0), 1.0f);
	EXPECT_GT(DrawAndReadRed(handle, {0, 120, 0}, -200.0f), 0);
}

// 画面のつまみは、Mv1ShapeOrder の順に DX ライブラリのシェイプへ渡す。
TEST(BuildModelTest, ShapesAreNumberedLikeMv1ShapeOrder)
{
	ModelDocument document = test::MakeQuad();
	document.nodes.push_back({.name = "後ろ"});
	Mesh other = document.meshes[0];
	document.meshes[0].node = 1;
	document.meshes[0].shapes = {{.name = "空"}, {"一", false, {{0, {0, 5, 0}, {}}}}};
	other.shapes = {{"二", false, {{1, {0, 5, 0}, {}}}}, {"三", false, {{2, {0, 5, 0}, {}}}}};
	document.meshes.push_back(other);

	// アニメの対象は、フレームの中での番号で指す。
	Clip clip;
	clip.name = "face";
	clip.length = 10.0f;
	clip.shape_tracks = {{0, 1, {{0.0f, 1.0f}, {10.0f, 1.0f}}},
	                     {1, 1, {{0.0f, 0.5f}, {10.0f, 0.5f}}}};
	document.clips = {clip};

	const Mv1Model model = SaveAndReload(document, "shape_order.mv1");
	ASSERT_TRUE(model);
	const int handle = model.handle();
	const auto order = Mv1ShapeOrder(document);
	ASSERT_EQ(MV1GetShapeNum(handle), static_cast<int>(order.size()));
	for (int i = 0; i < static_cast<int>(order.size()); ++i)
	{
		const auto [mesh, shape] = order[i];
		EXPECT_EQ(WideToUtf8(MV1GetShapeName(handle, i)), document.meshes[mesh].shapes[shape].name);
	}
	const int attached = MV1AttachAnim(handle, 0);
	ASSERT_GE(attached, 0);
	MV1SetAttachAnimTime(handle, attached, 5.0f);
	const std::map<std::string, float> expected = {{"一", 1.0f}, {"二", 0.0f}, {"三", 0.5f}};
	for (int i = 0; i < MV1GetShapeNum(handle); ++i)
	{
		const std::string name = WideToUtf8(MV1GetShapeName(handle, i));
		EXPECT_NEAR(MV1GetShapeApplyRate(handle, i), expected.at(name), 1e-4f) << name;
	}
}

// 横に伸ばした骨の連なりに物理を付けると、DX ライブラリの物理で垂れ下がること。
// 剛体の位置と向き、ジョイントの位置の読み方が、DX ライブラリと合っているかを確かめる。
// 根元 (1) の下に、物理で揺れる骨 a (2)・b (3)・c (4) の連なり。
ModelDocument MakeChain()
{
	ModelDocument document = test::MakeQuad();
	// Blender の FBX のように、骨の根元に 100 倍の拡大を付けておく。DX ライブラリの物理は
	// 拡大の付いた骨を扱えない (剛体が飛んでいく) ので、物理を付けてから焼き込む。
	document.nodes.push_back({.name = "根", .translation = {0, 200, 0}, .scale = {100, 100, 100}});
	// 骨は回しておく。剛体の位置と向きは骨の座標で見る。
	document.nodes.push_back({.name = "a",
	                          .parent = 1,
	                          .translation = {0.2f, 0, 0},
	                          .rotation = FromAxisAngle({0, 1, 0}, 0.7f)});
	document.nodes.push_back({.name = "b", .parent = 2, .translation = {0, 0, -0.2f}});
	document.nodes.push_back({.name = "c", .parent = 3, .translation = {0, 0, -0.2f}});
	EXPECT_EQ(AddChainPhysics(document, {2}, {}), 4);
	EXPECT_TRUE(BakeNodeScale(document));
	return document;
}

TEST(BuildModelTest, ChainPhysicsHangsDown)
{
	const ModelDocument document = MakeChain();
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	const Vec3 rest{world[4].m[3][0], world[4].m[3][1], world[4].m[3][2]};

	const auto path = OutputPath("chain_physics.mv1");
	auto built = BuildModel(document, {});
	ASSERT_TRUE(built) << built.error();
	ASSERT_TRUE(SaveModel(*built, path, {}));
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_REALTIME);
	auto loaded = LoadModel(path);
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_LOADCALC);
	ASSERT_TRUE(loaded) << loaded.error();
	const int handle = loaded->handle();
	ExpectNear(MV1GetFramePosition(handle, 4), rest, 0.1f);
	for (int i = 0; i < 180; ++i)
	{
		MV1PhysicsCalculation(handle, 1000.0f / 60.0f);
	}
	const VECTOR root = MV1GetFramePosition(handle, 2);
	const VECTOR middle = MV1GetFramePosition(handle, 3);
	const VECTOR tip = MV1GetFramePosition(handle, 4);
	// 根元は動かず、先は下がる。骨の長さは変わらない。
	ExpectNear(root, {world[2].m[3][0], world[2].m[3][1], world[2].m[3][2]}, 0.5f);
	EXPECT_LT(tip.y, rest.y - 10.0f);
	EXPECT_NEAR(VSize(VSub(middle, root)), 20.0f, 1.0f);
	EXPECT_NEAR(VSize(VSub(tip, middle)), 20.0f, 1.0f);
}

// 編集している途中の姿勢は、骨ごとの行列で渡す。それでも物理は動き、根元は行列に付いていく。
TEST(BuildModelTest, ChainPhysicsFollowsUserMatrices)
{
	const ModelDocument document = MakeChain();
	const std::vector<Mat4> world = ComputeWorldMatrices(document);
	// 画面と同じく、ファイルに書かずに組み立てたモデルで動かす。
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_REALTIME);
	auto built = BuildModel(document, {});
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_LOADCALC);
	ASSERT_TRUE(built) << built.error();
	const int handle = built->handle();
	const std::vector<Mat4> locals = LocalMatrices(RestPose(document));
	for (int i = 0; i < static_cast<int>(locals.size()); ++i)
	{
		Mat4 local = locals[i];
		if (i == 1)
		{
			local.m[3][0] += 50.0f;
		}
		MATRIX m;
		std::memcpy(m.m, local.m.data(), sizeof(m.m));
		MV1SetFrameUserLocalMatrix(handle, i, m);
	}
	MV1PhysicsResetState(handle);
	for (int i = 0; i < 180; ++i)
	{
		MV1PhysicsCalculation(handle, 1000.0f / 60.0f);
	}
	const VECTOR root = MV1GetFramePosition(handle, 2);
	const VECTOR tip = MV1GetFramePosition(handle, 4);
	ExpectNear(root, {world[2].m[3][0] + 50.0f, world[2].m[3][1], world[2].m[3][2]}, 0.5f);
	EXPECT_LT(tip.y, world[4].m[3][1] - 10.0f);
}

// 腰から斜め下へ広がるスカート。横につなぐと、輪が縮まないので広がったまま。つながないと、
// 重さで内へ垂れる。横のジョイントの位置の読み方が DX ライブラリと合っているかを確かめる。
float SkirtTipRadius(bool sides)
{
	ModelDocument document = test::MakeQuad();
	document.nodes.push_back({.name = "腰", .translation = {0, 100, 0}});
	std::vector<int> starts;
	for (int i = 0; i < 8; ++i)
	{
		const float angle = static_cast<float>(i) * std::numbers::pi_v<float> / 4.0f;
		const Vec3 out{std::cos(angle), 0, std::sin(angle)};
		const int start = static_cast<int>(document.nodes.size());
		starts.push_back(start);
		const std::string name = std::to_string(i);
		document.nodes.push_back({.name = name + "a", .parent = 1, .translation = out * 10.0f});
		document.nodes.push_back(
		    {.name = name + "b", .parent = start, .translation = out * 10.0f + Vec3{0, -10, 0}});
		document.nodes.push_back(
		    {.name = name + "c", .parent = start + 1, .translation = out * 10.0f + Vec3{0, -10, 0}});
	}
	ChainPhysicsOptions options;
	options.turn_limit = 60.0f;
	EXPECT_EQ(AddChainPhysics(document, starts, options), 1 + 8 * 3);
	if (sides)
	{
		EXPECT_EQ(ConnectChainSides(document, starts, true, 60.0f), 8 * 3);
	}
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_REALTIME);
	auto built = BuildModel(document, {});
	MV1SetLoadModelUsePhysicsMode(DX_LOADMODEL_PHYSICS_LOADCALC);
	EXPECT_TRUE(built) << built.error();
	if (!built)
	{
		return 0.0f;
	}
	const int handle = built->handle();
	for (int i = 0; i < 180; ++i)
	{
		MV1PhysicsCalculation(handle, 1000.0f / 60.0f);
	}
	float radius = 0.0f;
	for (const int start : starts)
	{
		const VECTOR tip = MV1GetFramePosition(handle, start + 2);
		EXPECT_TRUE(std::isfinite(tip.x) && std::isfinite(tip.y) && std::isfinite(tip.z));
		radius += std::sqrt(tip.x * tip.x + tip.z * tip.z) / 8.0f;
	}
	return radius;
}

TEST(BuildModelTest, SkirtSideJointsKeepItsShape)
{
	// 初めの裾の半径は 30。手元では、つなぐと 24、つながないと 17 になった。
	const float joined = SkirtTipRadius(true);
	const float loose = SkirtTipRadius(false);
	EXPECT_LT(joined, 31.0f);
	EXPECT_GT(joined, loose + 4.0f);
}

// 鏡に写した歩きを DX ライブラリで再生すると、キーの間の時刻でも、骨の行列が SamplePose と合うこと。
TEST(BuildModelTest, MirroredWalkPlaysAsSampled)
{
	auto document = ImportModel(std::filesystem::path(DXE_TEST_DATA) / ".." / ".." / "samples" / "robot.fbx");
	ASSERT_TRUE(document) << document.error();
	for (const bool mirror : {false, true})
	{
		ModelDocument copy = *document;
		if (mirror)
		{
			copy.clips[0] = MirrorClip(copy, copy.clips[0]);
		}
		auto built = BuildModel(copy, {});
		ASSERT_TRUE(built) << built.error();
		const int handle = built->handle();
		const int attached = MV1AttachAnim(handle, 0);
		ASSERT_GE(attached, 0);
		for (const float time : {3.5f, 3.9f, 5.0f, 12.4f})
		{
			MV1SetAttachAnimTime(handle, attached, time);
			const auto world = WorldMatrices(copy, SamplePose(copy, 0, time));
			for (int i = 0; i < static_cast<int>(copy.nodes.size()); ++i)
			{
				// 位置だけでなく、骨の軸まわりのねじれも見るために、行列で比べる。
				const MATRIX m = MV1GetFrameLocalWorldMatrix(handle, i);
				for (int r = 0; r < 4; ++r)
				{
					const Vec3 expected{world[i].m[r][0], world[i].m[r][1], world[i].m[r][2]};
					const float tolerance = r == 3 ? 0.5f : Length(expected) * 1e-3f + 1e-5f;
					ExpectNear(VGet(m.m[r][0], m.m[r][1], m.m[r][2]), expected, tolerance);
				}
			}
		}
	}
}

TEST(BuildModelTest, KeepsThePathOfAMissingTexture)
{
	ModelDocument document = test::MakeQuad();
	document.textures.push_back({.name = "body", .source_path = "body.png"});
	document.materials[0].texture(TextureSlot::kDiffuse) = 0;

	BuildOptions options;
	options.texture_paths = {"textures\\体.png"};
	options.load_textures = false;
	auto built = BuildModel(document, options);
	ASSERT_TRUE(built) << built.error();
	const auto path = OutputPath("missing_texture.mv1");
	ASSERT_TRUE(SaveModel(*built, path, {}));
	const auto model = LoadModel(path);
	ASSERT_TRUE(model);
	ASSERT_EQ(MV1GetTextureNum(model->handle()), 1);
	EXPECT_EQ(WideToUtf8(MV1GetTextureColorFilePath(model->handle(), 0)), "textures\\体.png");
	EXPECT_EQ(MV1GetMaterialDifMapTexture(model->handle(), 0), 0);
}

TEST(BuildModelTest, RejectsADocumentWithoutNodes) { EXPECT_FALSE(BuildModel({}, {})); }

}  // namespace
