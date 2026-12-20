#pragma once

#include <cmath>
#include <numbers>

#include "dxe/model_document.h"

namespace dxe::test
{

// 1 辺 100 の、こちら (-Z) を向いた四角形。
inline ModelDocument MakeQuad()
{
	ModelDocument document;
	document.name = "quad";
	document.nodes.push_back({.name = "板"});

	Material material;
	material.name = "赤";
	material.diffuse = {1.0f, 0.25f, 0.125f, 1.0f};
	material.emissive = {0.5f, 0.0f, 0.0f, 0.0f};
	material.specular = {0.25f, 0.5f, 0.75f, 0.0f};
	material.power = 12.0f;
	document.materials.push_back(material);

	Mesh mesh;
	mesh.name = "quad";
	mesh.node = 0;
	mesh.positions = {{-50, 0, 0}, {50, 0, 0}, {50, 100, 0}, {-50, 100, 0}};
	// 右手系 (Z を反転する前) で見て反時計回り。
	mesh.indices = {0, 1, 2, 0, 2, 3};
	mesh.normals.assign(6, {0, 0, -1});
	mesh.uvs[0] = {{0, 1}, {1, 1}, {1, 0}, {0, 1}, {1, 0}, {0, 0}};
	mesh.materials = {0};
	mesh.triangle_materials = {0, 0};
	document.meshes.push_back(mesh);
	return document;
}

// 根元と先の 2 本の骨で曲がる帯。先の骨は高さ 100 にある。
inline ModelDocument MakeSkinnedStrip()
{
	ModelDocument document = MakeQuad();
	document.name = "strip";
	document.nodes = {{.name = "mesh"},
	                  {.name = "root"},
	                  {.name = "tip", .parent = 1, .translation = {0, 100, 0}}};
	Mesh& mesh = document.meshes[0];
	mesh.positions = {{-50, 0, 0},   {50, 0, 0},   {50, 100, 0},
	                  {-50, 100, 0}, {50, 200, 0}, {-50, 200, 0}};
	mesh.indices = {0, 1, 2, 0, 2, 3, 3, 2, 4, 3, 4, 5};
	mesh.normals.assign(12, {0, 0, -1});
	mesh.uvs[0].assign(12, {0, 0});
	mesh.triangle_materials.assign(4, 0);

	SkinBone root;
	root.node = 1;
	root.weights = {{0, 1.0f}, {1, 1.0f}, {2, 0.5f}, {3, 0.5f}};
	SkinBone tip;
	tip.node = 2;
	tip.inverse_bind = ComposeTransform({0, -100, 0}, {}, {1, 1, 1});
	tip.weights = {{2, 0.5f}, {3, 0.5f}, {4, 1.0f}, {5, 1.0f}};
	mesh.skin = {root, tip};
	return document;
}

// 先の骨を Z 軸で 90 度曲げ、根元を X に 30 動かす 30 フレームのクリップ。
inline Clip MakeBendClip()
{
	Clip clip;
	clip.name = "曲げる";
	clip.fps = 30.0f;
	clip.length = 30.0f;
	NodeTrack tip;
	tip.node = 2;
	tip.rotation = {{0.0f, {}},
	                {30.0f, FromAxisAngle({0, 0, 1}, std::numbers::pi_v<float> / 2.0f)}};
	NodeTrack root;
	root.node = 1;
	root.translation = {{0.0f, {0, 0, 0}}, {30.0f, {30, 0, 0}}};
	clip.tracks = {root, tip};
	return clip;
}

}  // namespace dxe::test
