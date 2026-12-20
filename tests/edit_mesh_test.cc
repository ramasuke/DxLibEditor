#include "dxe/edit_mesh.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <gtest/gtest.h>

#include "dxe/import.h"
#include "dxe/project_file.h"
#include "test_models.h"

namespace
{

using namespace dxe;
using namespace dxe::test;

const std::filesystem::path kData = DXE_TEST_DATA;

Vec3 Sum(const std::vector<Vec3>& list)
{
	Vec3 total;
	for (const Vec3& v : list)
	{
		total = total + v;
	}
	return total;
}

TEST(EditMeshTest, JoinsTrianglesOfOnePolygon)
{
	Mesh mesh = MakeQuad().meshes[0];
	EXPECT_EQ(ToEditMesh(mesh).faces.size(), 2u);
	mesh.polygons = {7, 7};
	const EditMesh edit = ToEditMesh(mesh);
	ASSERT_EQ(edit.faces.size(), 1u);
	EXPECT_EQ(edit.faces[0].corners.size(), 4u);
	EXPECT_FLOAT_EQ(FaceNormal(edit, edit.faces[0]).z, -1.0f);
}

TEST(EditMeshTest, RoundTripKeepsImportedModels)
{
	for (const char* name : {"flag.fbx", "flag.glb"})
	{
		const auto document = ImportModel(kData / name);
		ASSERT_TRUE(document) << document.error();
		for (const Mesh& mesh : document->meshes)
		{
			const Mesh back = ToMesh(ToEditMesh(mesh));
			EXPECT_EQ(back.positions.size(), mesh.positions.size());
			EXPECT_EQ(back.triangle_count(), mesh.triangle_count());
			ASSERT_EQ(back.skin.size(), mesh.skin.size());
			EXPECT_EQ(back.shapes.size(), mesh.shapes.size());
			for (std::size_t i = 0; i < back.skin.size(); ++i)
			{
				EXPECT_EQ(back.skin[i].weights.size(), mesh.skin[i].weights.size());
			}
			// 触っていないので、元の法線がそのまま残る。
			const float difference = Length(Sum(back.normals) - Sum(mesh.normals));
			EXPECT_LT(difference, 0.05f * static_cast<float>(mesh.normals.size()));
		}
	}
}

TEST(EditMeshTest, MovingAVertexUpdatesNormalsAroundIt)
{
	EditMesh edit = ToEditMesh(MakeSkinnedStrip().meshes[0]);
	edit.vertices[4].position.z = -100.0f;
	edit.vertices[5].position.z = -100.0f;
	const Mesh mesh = ToMesh(edit);
	const float diagonal = std::sqrt(0.5f);
	for (std::size_t i = 0; i < mesh.indices.size(); ++i)
	{
		const Vec3& n = mesh.normals[i];
		if (mesh.indices[i] == 0)
		{
			// まわりの面が変わっていない頂点は元のまま。
			EXPECT_FLOAT_EQ(n.z, -1.0f);
		}
		if (mesh.indices[i] == 5)
		{
			EXPECT_NEAR(n.z, -diagonal, 1e-4f);
			EXPECT_NEAR(n.y, -diagonal, 1e-4f);
		}
	}
}

TEST(EditMeshTest, SharpEdgesSplitNormals)
{
	EditMesh edit = ToEditMesh(MakeSkinnedStrip().meshes[0]);
	edit.vertices[4].position.z = -100.0f;
	edit.vertices[5].position.z = -100.0f;
	edit.marks[MakeEdge(2, 3)].sharp = true;
	const Mesh mesh = ToMesh(edit);
	EXPECT_EQ(mesh.edge_marks.size(), 1u);
	for (std::size_t t = 0; t < mesh.triangle_count(); ++t)
	{
		for (std::size_t c = 0; c < 3; ++c)
		{
			EXPECT_NEAR(mesh.normals[t * 3 + c].z, t < 2 ? -1.0f : -std::sqrt(0.5f), 1e-4f);
		}
	}
	EXPECT_TRUE(ToEditMesh(mesh).flags(MakeEdge(2, 3)).sharp);
}

TEST(EditMeshTest, TriangulatesConcavePolygons)
{
	// 右上が欠けた L の形。
	EditMesh edit;
	EditFace face;
	const Vec2 points[] = {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3}};
	for (const Vec2& p : points)
	{
		face.corners.push_back({.vertex = static_cast<std::uint32_t>(edit.vertices.size())});
		edit.vertices.push_back({.position = {p.x, p.y, 0}});
	}
	const auto triangles = Triangulate(edit, face);
	ASSERT_EQ(triangles.size(), 4u);
	float area = 0.0f;
	for (const auto& t : triangles)
	{
		const Vec3 a = edit.vertices[t[0]].position;
		const Vec3 cross =
		    Cross(edit.vertices[t[1]].position - a, edit.vertices[t[2]].position - a);
		EXPECT_GT(cross.z, 0.0f);
		area += cross.z * 0.5f;
	}
	EXPECT_FLOAT_EQ(area, 5.0f);
}

Project MakeProject()
{
	Project project;
	ModelDocument& document = project.document;
	document = MakeSkinnedStrip();
	document.clips = {MakeBendClip()};
	document.clips[0].loop = true;
	document.clips[0].tracks[0].translation[0].easing.mode = Interpolation::kBezier;
	document.meshes[0].polygons = {0, 0, 1, 1};
	document.meshes[0].edge_marks = {{2, 3, true, false}};
	document.meshes[0].shapes = {{"笑う", true, {{4, {1, 2, 3}, {0, 1, 0}}}}};
	document.materials[0].toon.enabled = true;
	document.materials[0].toon.outline_width = 2.5f;
	document.rigid_bodies = {{.name = "髪", .node = 2, .mass = 3.0f}};
	document.joints = {{.name = "つなぎ", .body_a = 0, .turn_max = {1, 2, 3}}};
	document.textures = {{.name = "顔"}};
	document.textures[0].alpha_source_path = "顔_透明.png";
	document.textures[0].alpha_file = std::filesystem::path(u8"C:/モデル/顔_透明.png");
	document.textures[0].embedded =
	    std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{1, 2, 3});
	project.recipe.scale = 2.0f;
	return project;
}

TEST(ProjectTest, RoundTripKeepsEverything)
{
	const auto folder = std::filesystem::current_path() / "test_output" / "project";
	std::filesystem::create_directories(folder);
	const Project project = MakeProject();
	const auto path = folder / "strip.dxe";
	const auto saved = SaveProject(project, path);
	ASSERT_TRUE(saved) << saved.error();
	auto loaded = LoadProject(path);
	ASSERT_TRUE(loaded) << loaded.error();
	EXPECT_EQ(loaded->recipe, project.recipe);
	const auto& embedded = loaded->document.textures[0].embedded;
	ASSERT_NE(embedded, nullptr);
	EXPECT_EQ(*embedded, *project.document.textures[0].embedded);
	// 画像は中身を比べたので、ほかと場所をそろえてから全体を比べる。
	loaded->document.textures[0].embedded = project.document.textures[0].embedded;
	loaded->document.source = project.document.source;
	EXPECT_EQ(loaded->document, project.document);
}

TEST(ProjectTest, RejectsTruncatedFiles)
{
	const auto folder = std::filesystem::current_path() / "test_output" / "project_broken";
	std::filesystem::create_directories(folder);
	const auto path = folder / "whole.dxe";
	ASSERT_TRUE(SaveProject(MakeProject(), path));
	std::ifstream in(path, std::ios::binary);
	const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	for (std::size_t size = 0; size < bytes.size(); size += 37)
	{
		const auto broken = folder / "broken.dxe";
		std::ofstream(broken, std::ios::binary | std::ios::trunc)
		    .write(bytes.data(), static_cast<std::streamsize>(size));
		EXPECT_FALSE(LoadProject(broken)) << size;
	}
}

}  // namespace
