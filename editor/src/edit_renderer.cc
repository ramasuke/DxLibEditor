#include "edit_renderer.h"

#include <algorithm>
#include <cmath>

#include "dxe/brush.h"

namespace dxe
{

namespace
{

// 1 回の描画で渡す三角形と線の数。
constexpr int kMaxPolygons = 10000;

VECTOR ToDx(const Vec3& v) { return {v.x, v.y, v.z}; }

COLOR_U8 ToColor(const Vec4& c)
{
	const auto byte = [](float v)
	{ return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
	return GetColorU8(byte(c.x), byte(c.y), byte(c.z), byte(c.w));
}

VERTEX3D MakeVertex(const Vec3& position, const Vec3& normal, const COLOR_U8& color)
{
	VERTEX3D vertex = {};
	vertex.pos = ToDx(position);
	vertex.norm = ToDx(normal);
	vertex.dif = color;
	vertex.spc = GetColorU8(0, 0, 0, 0);
	return vertex;
}

// 0 が青、0.5 が緑、1 が赤。
Vec4 WeightColor(float weight)
{
	const float w = std::clamp(weight, 0.0f, 1.0f);
	return {std::clamp(w * 4.0f - 2.0f, 0.0f, 1.0f),
	        std::clamp(2.0f - std::abs(w * 4.0f - 2.0f), 0.0f, 1.0f),
	        std::clamp(2.0f - w * 4.0f, 0.0f, 1.0f), 1.0f};
}

void DrawTriangles(const std::vector<VERTEX3D>& vertices, int texture, bool transparent)
{
	const auto total = static_cast<int>(vertices.size() / 3);
	for (int first = 0; first < total; first += kMaxPolygons)
	{
		DrawPolygon3D(vertices.data() + static_cast<std::size_t>(first) * 3,
		              std::min(kMaxPolygons, total - first), texture, transparent ? TRUE : FALSE);
	}
}

void DrawLines(const std::vector<VERTEX3D>& vertices)
{
	const auto total = static_cast<int>(vertices.size());
	for (int first = 0; first < total; first += kMaxPolygons * 2)
	{
		DrawPrimitive3D(vertices.data() + first, std::min(kMaxPolygons * 2, total - first),
		                DX_PRIMTYPE_LINELIST, DX_NONE_GRAPH, TRUE);
	}
}

}  // namespace

void EditRenderer::Rebuild(const EditMesh& mesh, const Mat4& to_world, const Options& options)
{
	batches_.clear();
	lines_.clear();
	selected_faces_.clear();
	batches_.resize(std::max<std::size_t>(mesh.materials.size(), 1));
	for (std::size_t i = 0; i < mesh.materials.size(); ++i)
	{
		batches_[i].material = mesh.materials[i];
	}
	std::vector<Vec3> world;
	world.reserve(mesh.vertices.size());
	for (const EditVertex& vertex : mesh.vertices)
	{
		world.push_back(TransformPoint(vertex.position, to_world));
	}
	const COLOR_U8 white = GetColorU8(255, 255, 255, 255);
	const COLOR_U8 highlight = GetColorU8(255, 150, 50, 80);
	const COLOR_U8 edge_color = GetColorU8(10, 10, 12, 190);
	const COLOR_U8 edge_selected = GetColorU8(255, 165, 60, 255);
	const COLOR_U8 edge_sharp = GetColorU8(60, 190, 230, 255);
	const COLOR_U8 edge_seam = GetColorU8(230, 60, 60, 255);

	const auto add_line = [&](std::uint32_t a, std::uint32_t b)
	{
		const EdgeKey key = MakeEdge(a, b);
		const EdgeFlags& flags = mesh.flags(key);
		const bool selected = options.show_selection && mesh.selected_edges.contains(key);
		const COLOR_U8 color = selected     ? edge_selected
		                       : flags.seam  ? edge_seam
		                       : flags.sharp ? edge_sharp
		                                     : edge_color;
		// 頂点で選ぶときは、選んだ頂点に向かって色が変わるようにする。
		const bool blend = options.show_selection && options.mode == SelectMode::kVertex;
		const auto end = [&](std::uint32_t v)
		{ return blend && mesh.vertices[v].selected ? edge_selected : color; };
		lines_.push_back(MakeVertex(world[a], {}, end(a)));
		lines_.push_back(MakeVertex(world[b], {}, end(b)));
	};
	std::unordered_set<EdgeKey> drawn;
	drawn.reserve(mesh.faces.size() * 2);
	for (const EditFace& face : mesh.faces)
	{
		if (face.hidden)
		{
			continue;
		}
		Batch& batch = batches_[std::min<std::size_t>(face.material, batches_.size() - 1)];
		for (const auto& triangle : Triangulate(mesh, face))
		{
			for (const std::uint32_t i : triangle)
			{
				const EditCorner& corner = face.corners[i];
				COLOR_U8 color = white;
				if (options.weight_bone != kNone)
				{
					color = ToColor(
					    WeightColor(WeightOf(mesh.vertices[corner.vertex], options.weight_bone)));
				}
				else if (options.show_colors || mesh.has_color)
				{
					color = ToColor(corner.color);
				}
				if (options.show_colors || options.weight_bone != kNone)
				{
					// 光を当てずに描くので、形が分かるくらいに下の面を暗くする。
					const float up = Normalize(TransformDirection(corner.normal, to_world)).y;
					const float shade = 0.82f + 0.18f * up;
					color.r = static_cast<BYTE>(color.r * shade);
					color.g = static_cast<BYTE>(color.g * shade);
					color.b = static_cast<BYTE>(color.b * shade);
				}
				VERTEX3D vertex =
				    MakeVertex(world[corner.vertex],
				               Normalize(TransformDirection(corner.normal, to_world)), color);
				vertex.u = vertex.su = corner.uv[0].x;
				vertex.v = vertex.sv = corner.uv[0].y;
				batch.vertices.push_back(vertex);
				if (options.show_selection && face.selected)
				{
					selected_faces_.push_back(MakeVertex(world[corner.vertex], {}, highlight));
				}
			}
		}
		for (std::size_t i = 0; options.show_edges && i < face.corners.size(); ++i)
		{
			const std::uint32_t a = face.corners[i].vertex;
			const std::uint32_t b = face.corners[(i + 1) % face.corners.size()].vertex;
			if (drawn.insert(MakeEdge(a, b)).second)
			{
				add_line(a, b);
			}
		}
	}
	for (const EdgeKey wire : mesh.wires)
	{
		add_line(EdgeA(wire), EdgeB(wire));
	}
}

void EditRenderer::Draw(const EditMesh& mesh,
                        int version,
                        const Mat4& to_world,
                        const ModelDocument& document,
                        ImageCache& images,
                        const Options& options)
{
	const bool same = version == version_ && options.mode == built_.mode &&
	                  options.show_edges == built_.show_edges &&
	                  options.show_selection == built_.show_selection &&
	                  options.show_colors == built_.show_colors &&
	                  options.weight_bone == built_.weight_bone;
	if (!same)
	{
		Rebuild(mesh, to_world, options);
		version_ = version;
		built_ = options;
	}

	const bool plain = options.show_colors || options.weight_bone != kNone;
	SetUseLighting(plain ? FALSE : TRUE);
	SetMaterialUseVertDifColor(plain || mesh.has_color ? TRUE : FALSE);
	SetMaterialUseVertSpcColor(FALSE);
	SetDrawMode(DX_DRAWMODE_BILINEAR);
	SetTextureAddressMode(DX_TEXADDRESS_WRAP);
	SetZBias3D(0);
	for (const Batch& batch : batches_)
	{
		const Material material = batch.material == kNone
		                              ? Material{.diffuse = {0.8f, 0.8f, 0.8f, 1}}
		                              : document.materials[batch.material];
		int texture = DX_NONE_GRAPH;
		bool transparent = material.diffuse.w < 1.0f;
		const int index = material.texture(TextureSlot::kDiffuse);
		if (index != kNone && !plain)
		{
			const ImageCache::Image& image = images.Get(document.textures[index]);
			texture = index == options.texture_override && options.override_graph >= 0
			              ? options.override_graph
			              : image.handle;
			transparent = transparent || image.transparent;
		}
		MATERIALPARAM param = {};
		// 塗っている間は、マテリアルの色が混ざらないように白にする。
		const Vec4 diffuse = plain ? Vec4{1, 1, 1, 1} : material.diffuse;
		const Vec4 ambient = plain ? Vec4{0.6f, 0.6f, 0.6f, 0} : material.ambient;
		param.Diffuse = GetColorF(diffuse.x, diffuse.y, diffuse.z, diffuse.w);
		param.Ambient = GetColorF(ambient.x, ambient.y, ambient.z, ambient.w);
		param.Specular = GetColorF(0, 0, 0, 0);
		param.Emissive = plain ? GetColorF(0, 0, 0, 0)
		                       : GetColorF(material.emissive.x, material.emissive.y,
		                                   material.emissive.z, material.emissive.w);
		param.Power = 1.0f;
		SetMaterialParam(param);
		SetUseBackCulling(material.double_sided ? DX_CULLING_NONE : DX_CULLING_RIGHT);
		if (options.xray)
		{
			SetWriteZBuffer3D(FALSE);
			SetDrawBlendMode(DX_BLENDMODE_ALPHA, 110);
		}
		else
		{
			SetDrawBlendMode(transparent ? DX_BLENDMODE_ALPHA : DX_BLENDMODE_NOBLEND, 255);
		}
		DrawTriangles(batch.vertices, texture, transparent || options.xray);
	}

	SetUseLighting(FALSE);
	SetMaterialUseVertDifColor(TRUE);
	SetUseBackCulling(DX_CULLING_NONE);
	SetWriteZBuffer3D(FALSE);
	SetDrawBlendMode(DX_BLENDMODE_ALPHA, 255);
	DrawTriangles(selected_faces_, DX_NONE_GRAPH, true);
	// 面と同じ深さなので、少し手前にして線が途切れないようにする。
	SetZBias3D(16);
	DrawLines(lines_);
	SetZBias3D(0);
	SetDrawBlendMode(DX_BLENDMODE_NOBLEND, 0);
	SetWriteZBuffer3D(TRUE);
	SetUseLighting(TRUE);
	SetDrawMode(DX_DRAWMODE_NEAREST);
}

}  // namespace dxe
