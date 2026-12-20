#include "dxe/read_mv1.h"

#include <algorithm>
#include <filesystem>

#include <gtest/gtest.h>

#include "dxe/convert.h"
#include "dxe/document_ops.h"
#include "dxe/keys.h"
#include "dxe/mesh_ops.h"
#include "dxe/mv1_model.h"
#include "dxe/primitives.h"
#include "dxe/skeleton.h"
#include "test_models.h"

namespace
{

using namespace dxe;

std::filesystem::path Folder()
{
	const auto folder = std::filesystem::current_path() / "test_output" / "read_mv1";
	std::filesystem::create_directories(folder);
	return folder;
}

ModelDocument SaveAndRead(const ModelDocument& document, const char* name)
{
	const std::filesystem::path path = Folder() / name;
	const auto report = ExportModel(document, {}, Folder(), path);
	EXPECT_TRUE(report) << report.error();
	auto read = OpenModel(path);
	EXPECT_TRUE(read) << read.error();
	if (!read)
	{
		return {};
	}
	const auto checked = CheckConsistency(*read);
	EXPECT_TRUE(checked) << checked.error();
	return *read;
}

// 骨の付いた円柱と、骨の無い箱。
ModelDocument MakeArm()
{
	ModelDocument document;
	const int material = EnsureMaterial(document);
	document.materials[material].diffuse = {1.0f, 0.5f, 0.25f, 1.0f};
	PrimitiveOptions options = DefaultPrimitive(PrimitiveKind::kCylinder);
	options.size = 20.0f;
	options.height = 200.0f;
	EditMesh cylinder = MakePrimitive(options);
	for (const float y : {-60.0f, -20.0f, 20.0f, 60.0f})
	{
		CutByPlane(cylinder, {0, y, 0}, {0, 1, 0}, {});
	}
	AddMeshObject(document, cylinder, {0, 100, 0});
	AddMeshObject(document, MakePrimitive(DefaultPrimitive(PrimitiveKind::kCube)), {200, 50, 0});
	const int lower = AddBone(document, "Lower", kNone, {0, 0, 0});
	const int upper = AddBone(document, "Upper", lower, {0, 100, 0});
	EXPECT_TRUE(AutoWeights(document, 0, {lower, upper}, {}));
	return document;
}

float WeightOf(const Mesh& mesh, int node, std::uint32_t vertex)
{
	float sum = 0.0f;
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& weight : bone.weights)
		{
			sum += bone.node == node && weight.vertex == vertex ? weight.weight : 0.0f;
		}
	}
	return sum;
}

TEST(ReadMv1Test, KeepsGeometryAndWeights)
{
	const ModelDocument source = MakeArm();
	const ModelDocument read = SaveAndRead(source, "arm.mv1");
	ASSERT_EQ(read.nodes.size(), source.nodes.size());
	ASSERT_EQ(read.meshes.size(), source.meshes.size());
	for (std::size_t m = 0; m < read.meshes.size(); ++m)
	{
		const Mesh& a = source.meshes[m];
		const Mesh& b = read.meshes[m];
		EXPECT_EQ(b.node, a.node);
		ASSERT_EQ(b.positions.size(), a.positions.size());
		ASSERT_EQ(b.triangle_count(), a.triangle_count());
		for (std::uint32_t v = 0; v < a.positions.size(); ++v)
		{
			EXPECT_LT(Length(a.positions[v] - b.positions[v]), 1e-3f);
			for (int node = 0; node < static_cast<int>(source.nodes.size()) && !a.skin.empty();
			     ++node)
			{
				EXPECT_NEAR(WeightOf(a, node, v), WeightOf(b, node, v), 1e-3f);
			}
		}
		// 面の表と裏が変わっていないこと。法線と同じ側を向いていれば表。
		const EditMesh edit = ToEditMesh(b);
		for (const EditFace& face : edit.faces)
		{
			EXPECT_GT(Dot(FaceNormal(edit, face), face.corners[0].normal), 0.0f);
		}
	}
	const Bounds x = ComputeBounds(source);
	const Bounds y = ComputeBounds(read);
	EXPECT_LT(Length(x.min - y.min) + Length(x.max - y.max), 1e-2f);
}

TEST(ReadMv1Test, KeepsMotion)
{
	ModelDocument source = MakeArm();
	const int upper = static_cast<int>(source.nodes.size()) - 1;
	Clip clip;
	clip.name = "bend";
	clip.length = 30.0f;
	clip.loop = true;
	NodeTrack track;
	track.node = upper;
	track.rotation = {{0, {}, {Interpolation::kBezier}},
	                  {20, FromAxisAngle({0, 0, 1}, 1.2f)},
	                  {30, {}}};
	track.translation = {{0, {0, 100, 0}}, {30, {0, 120, 0}}};
	clip.tracks.push_back(track);
	source.clips.push_back(clip);

	const ModelDocument read = SaveAndRead(source, "bend.mv1");
	ASSERT_EQ(read.clips.size(), 1u);
	EXPECT_TRUE(read.clips[0].loop);
	EXPECT_FALSE(read.clips[0].additive);
	ASSERT_EQ(read.clips[0].tracks.size(), 1u);
	const NodeTrack& result = read.clips[0].tracks[0];
	EXPECT_EQ(result.node, upper);
	for (float time = 0.0f; time <= 30.0f; time += 1.0f)
	{
		const Quat a = SampleKeys(track.rotation, time, {});
		const Quat b = SampleKeys(result.rotation, time, {});
		EXPECT_GT(std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w), 0.9999f) << time;
		const Vec3 p = SampleKeys(track.translation, time, {});
		const Vec3 q = SampleKeys(result.translation, time, {});
		EXPECT_LT(Length(p - q), 0.01f) << time;
	}
}

// 初期の姿勢と違う骨が、位置 0・回転なし・大きさ 1 を通っても、初期の姿勢に戻らないこと。
TEST(ReadMv1Test, NeutralValuesAreStillPlayed)
{
	ModelDocument source = MakeArm();
	const int upper = static_cast<int>(source.nodes.size()) - 1;
	source.nodes[upper].rotation = FromAxisAngle({0, 0, 1}, 1.0f);
	source.nodes[upper].scale = {2, 2, 2};
	Clip clip;
	clip.name = "neutral";
	clip.length = 20.0f;
	NodeTrack track;
	track.node = upper;
	track.translation = {{0, {}}, {20, {}}};
	track.rotation = {{0, {}}, {20, {}}};
	track.scale = {{0, {1, 1, 1}}, {20, {1, 1, 1}}};
	clip.tracks.push_back(track);
	source.clips.push_back(clip);

	const ModelDocument read = SaveAndRead(source, "neutral.mv1");
	ASSERT_EQ(read.clips.size(), 1u);
	ASSERT_EQ(read.clips[0].tracks.size(), 1u);
	const NodeTrack& result = read.clips[0].tracks[0];
	const Node& rest = read.nodes[upper];
	for (const float time : {0.0f, 10.0f, 20.0f})
	{
		EXPECT_LT(Length(SampleKeys(result.translation, time, rest.translation)), 1e-3f);
		EXPECT_GT(SampleKeys(result.rotation, time, rest.rotation).w, 0.99999f);
		EXPECT_LT(Length(SampleKeys(result.scale, time, rest.scale) - Vec3{1, 1, 1}), 1e-3f);
	}
}

TEST(ReadMv1Test, KeepsColorsShapesAndOutlines)
{
	ModelDocument source = MakeArm();
	Mesh& box = source.meshes[1];
	box.colors.assign(box.indices.size(), {0.5f, 1.0f, 0.5f, 1.0f});
	box.outline_scales.assign(box.positions.size(), 1.0f);
	box.outline_scales[0] = 0.0f;
	box.shapes.push_back({"smile", false, {{0, {0, 10, 0}, {}}, {3, {5, 0, 0}, {}}}});
	Clip clip;
	clip.name = "face";
	clip.length = 10.0f;
	clip.shape_tracks.push_back({1, 0, {{0, 0.0f}, {10, 1.0f}}});
	source.clips.push_back(clip);

	const ModelDocument read = SaveAndRead(source, "face.mv1");
	ASSERT_EQ(read.meshes.size(), 2u);
	EXPECT_TRUE(read.meshes[0].colors.empty());
	const Mesh& result = read.meshes[1];
	ASSERT_EQ(result.colors.size(), box.colors.size());
	EXPECT_NEAR(result.colors[0].x, 0.5f, 0.01f);
	EXPECT_NEAR(result.colors[0].y, 1.0f, 0.01f);
	ASSERT_EQ(result.outline_scales.size(), box.outline_scales.size());
	EXPECT_EQ(result.outline_scales, box.outline_scales);
	ASSERT_EQ(result.shapes.size(), 1u);
	EXPECT_EQ(result.shapes[0].name, "smile");
	ASSERT_EQ(result.shapes[0].deltas.size(), 2u);
	EXPECT_LT(Length(result.shapes[0].deltas[0].position - Vec3{0, 10, 0}), 1e-3f);
	ASSERT_EQ(read.clips.size(), 1u);
	ASSERT_EQ(read.clips[0].shape_tracks.size(), 1u);
	EXPECT_NEAR(SampleKeys(read.clips[0].shape_tracks[0].weight, 5.0f, 0.0f), 0.5f, 1e-3f);
}

TEST(ReadMv1Test, KeepsMaterialsAndPhysics)
{
	ModelDocument source = MakeArm();
	Texture texture;
	texture.name = "ramp";
	texture.file = std::filesystem::path(DXE_TEST_DATA) / "cloth.png";
	texture.source_path = "cloth.png";
	texture.filter = TextureFilter::kAnisotropic;
	texture.uv_scale = {2.0f, 0.5f};
	texture.wrap_v = false;
	source.textures.push_back(texture);
	Material& material = source.materials[0];
	material.texture(TextureSlot::kDiffuse) = 0;
	material.texture(TextureSlot::kRoughness) = 0;
	material.blend = BlendMode::kAdd;
	material.blend_strength = 200;
	material.toon.enabled = true;
	material.toon.textures = {0, kNone, 0};
	material.toon.blends = {LayerBlend::kMultiply, LayerBlend::kAdd, LayerBlend::kReplace};
	material.toon.outline_width = 0.5f;
	material.toon.outline_dots = 1.5f;
	material.toon.outline_color = {0.25f, 0.0f, 0.0f, 1.0f};
	RigidBody body;
	body.name = "胴";
	body.node = 2;
	body.size = {10, 50, 0};
	body.position = {0, 50, 0};
	body.collides_with = 0xfffe;
	RigidBody tip = body;
	tip.name = "先";
	tip.node = 3;
	tip.motion = BodyMotion::kPhysics;
	tip.group = 1;
	source.rigid_bodies = {body, tip};
	Joint joint;
	joint.name = "つなぎ";
	joint.body_a = 0;
	joint.body_b = 1;
	joint.position = {0, 100, 0};
	joint.turn_min = {-0.5f, 0, -0.5f};
	joint.turn_max = {0.5f, 0, 0.5f};
	joint.turn_spring = {1, 2, 3};
	source.joints = {joint};

	const ModelDocument read = SaveAndRead(source, "toon.mv1");
	ASSERT_EQ(read.materials.size(), 1u);
	const Material& result = read.materials[0];
	EXPECT_EQ(result.textures, material.textures);
	EXPECT_EQ(result.blend, material.blend);
	EXPECT_EQ(result.blend_strength, material.blend_strength);
	EXPECT_EQ(result.toon, material.toon);
	ASSERT_EQ(read.textures.size(), 1u);
	EXPECT_EQ(read.textures[0].filter, texture.filter);
	EXPECT_EQ(read.textures[0].uv_scale, texture.uv_scale);
	EXPECT_TRUE(read.textures[0].wrap_u);
	EXPECT_FALSE(read.textures[0].wrap_v);
	EXPECT_EQ(read.rigid_bodies, source.rigid_bodies);
	EXPECT_EQ(read.joints, source.joints);
}

// シェイプを持つフレームが 2 つ以上あっても、アニメが同じ名前のシェイプを動かすこと。
// DX ライブラリのアニメは、シェイプをフレームの中での番号で指す。
TEST(ReadMv1Test, ShapeTracksOfSeveralFrames)
{
	ModelDocument source = MakeArm();
	std::swap(source.meshes[0], source.meshes[1]);
	source.meshes[0].shapes.push_back({"箱", false, {{0, {0, 10, 0}, {}}}});
	source.meshes[1].shapes.push_back({"筒", false, {{0, {10, 0, 0}, {}}}});
	Clip clip;
	clip.name = "face";
	clip.length = 10.0f;
	clip.shape_tracks.push_back({0, 0, {{0, 0.25f}, {10, 0.25f}}});
	clip.shape_tracks.push_back({1, 0, {{0, 0.75f}, {10, 0.75f}}});
	source.clips.push_back(clip);

	const ModelDocument read = SaveAndRead(source, "shape_order.mv1");
	ASSERT_EQ(read.clips.size(), 1u);
	ASSERT_EQ(read.clips[0].shape_tracks.size(), 2u);
	for (const ShapeTrack& track : read.clips[0].shape_tracks)
	{
		const std::string& name = read.meshes[track.mesh].shapes[track.shape].name;
		EXPECT_NEAR(SampleKeys(track.weight, 5.0f, 0.0f), name == "箱" ? 0.25f : 0.75f, 1e-3f)
		    << name;
	}
}

// 読み戻したものをもう一度書き出しても、変わらないこと。
TEST(ReadMv1Test, SurvivesASecondTrip)
{
	const ModelDocument first = SaveAndRead(MakeArm(), "first.mv1");
	ModelDocument again = first;
	again.source = Folder() / "again.dxe";
	const ModelDocument second = SaveAndRead(again, "second.mv1");
	ASSERT_EQ(second.meshes.size(), first.meshes.size());
	for (std::size_t m = 0; m < first.meshes.size(); ++m)
	{
		EXPECT_EQ(second.meshes[m].positions, first.meshes[m].positions);
		EXPECT_EQ(second.meshes[m].indices, first.meshes[m].indices);
	}
}

}  // namespace
