#pragma once

#include <map>
#include <utility>

#include <gtest/gtest.h>

#include "dxe/edit_mesh.h"
#include "dxe/model_document.h"
#include "dxe/primitives.h"

namespace dxe::test
{

// 表を外に向けた立体なら、正の体積になる。
inline float Volume(const EditMesh& mesh)
{
	float volume = 0.0f;
	for (const EditFace& face : mesh.faces)
	{
		const Vec3 a = mesh.vertices[face.corners[0].vertex].position;
		for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
		{
			const Vec3 b = mesh.vertices[face.corners[i].vertex].position;
			const Vec3 c = mesh.vertices[face.corners[i + 1].vertex].position;
			volume += Dot(a, Cross(c, b)) / 6.0f;
		}
	}
	return volume;
}

inline float Area(const EditMesh& mesh)
{
	float area = 0.0f;
	for (const EditFace& face : mesh.faces)
	{
		const Vec3 a = mesh.vertices[face.corners[0].vertex].position;
		for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
		{
			area += 0.5f * Length(Cross(mesh.vertices[face.corners[i].vertex].position - a,
			                            mesh.vertices[face.corners[i + 1].vertex].position - a));
		}
	}
	return area;
}

// 穴がなく、隣の面と向きがそろっているか。
inline void ExpectClosed(const EditMesh& mesh)
{
	std::map<std::pair<std::uint32_t, std::uint32_t>, int> directed;
	for (const EditFace& face : mesh.faces)
	{
		for (std::size_t i = 0; i < face.corners.size(); ++i)
		{
			++directed[{face.corners[i].vertex,
			            face.corners[(i + 1) % face.corners.size()].vertex}];
		}
	}
	int bad = 0;
	for (const auto& [edge, count] : directed)
	{
		const auto reversed = directed.find({edge.second, edge.first});
		bad += count != 1 || reversed == directed.end() ? 1 : 0;
	}
	EXPECT_EQ(bad, 0) << "穴か、向きのそろわない辺の数";
}

// 頂点 - 辺 + 面。球と同じ形なら 2、ドーナツなら 0。
inline int Euler(const EditMesh& mesh)
{
	return static_cast<int>(mesh.vertices.size()) -
	       static_cast<int>(Topology(mesh).edges.size()) + static_cast<int>(mesh.faces.size());
}

inline void ExpectConsistent(const EditMesh& mesh)
{
	ModelDocument document;
	document.nodes = {{.name = "a"}, {.name = "b"}, {.name = "c"}};
	document.materials = {{.name = "m"}};
	Mesh out = ToMesh(mesh);
	out.node = 0;
	document.meshes = {out};
	const auto checked = CheckConsistency(document);
	EXPECT_TRUE(checked) << checked.error();
	for (const Vec3& n : out.normals)
	{
		ASSERT_NEAR(Length(n), 1.0f, 1e-3f);
	}
}

inline EditMesh Cube()
{
	return MakePrimitive({.kind = PrimitiveKind::kCube, .size = 100.0f});
}

}  // namespace dxe::test
