#include "dxe/primitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>

#include "dxe/mesh_ops.h"
#include "mesh_tools.h"

namespace dxe
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

class Builder
{
public:
	Builder()
	{
		mesh_.materials = {0};
		mesh_.has_uv[0] = true;
	}

	std::uint32_t Vertex(const Vec3& position)
	{
		return AddVertex(mesh_, EditVertex{.position = position});
	}

	void Face(const std::vector<std::uint32_t>& vertices, const std::vector<Vec2>& uvs)
	{
		EditFace face;
		face.selected = true;
		for (std::size_t i = 0; i < vertices.size(); ++i)
		{
			EditCorner corner{.vertex = vertices[i]};
			corner.uv[0] = uvs[i];
			face.corners.push_back(corner);
		}
		mesh_.faces.push_back(std::move(face));
	}

	// 横に segments、縦に rows.size() - 1 の帯をつくる。rows は上からの (半径, 高さ)。
	// 半径が 0 の段は 1 点になる。
	void Revolve(const std::vector<Vec2>& rows, const std::vector<float>& v, int segments)
	{
		std::vector<std::vector<std::uint32_t>> grid;
		for (const Vec2& row : rows)
		{
			std::vector<std::uint32_t> ring;
			for (int i = 0; i < segments; ++i)
			{
				if (row.x <= 0.0f && i > 0)
				{
					ring.push_back(ring[0]);
					continue;
				}
				const float angle =
				    2.0f * kPi * static_cast<float>(i) / static_cast<float>(segments);
				ring.push_back(
				    Vertex({std::sin(angle) * row.x, row.y, -std::cos(angle) * row.x}));
			}
			grid.push_back(std::move(ring));
		}
		for (std::size_t r = 0; r + 1 < grid.size(); ++r)
		{
			for (int i = 0; i < segments; ++i)
			{
				const int next = (i + 1) % segments;
				const float u0 = static_cast<float>(i) / static_cast<float>(segments);
				const float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);
				const float middle = (u0 + u1) * 0.5f;
				if (rows[r].x <= 0.0f)
				{
					Face({grid[r][0], grid[r + 1][i], grid[r + 1][next]},
					     {{middle, v[r]}, {u0, v[r + 1]}, {u1, v[r + 1]}});
				}
				else if (rows[r + 1].x <= 0.0f)
				{
					Face({grid[r][i], grid[r + 1][0], grid[r][next]},
					     {{u0, v[r]}, {middle, v[r + 1]}, {u1, v[r]}});
				}
				else
				{
					Face({grid[r][i], grid[r + 1][i], grid[r + 1][next], grid[r][next]},
					     {{u0, v[r]}, {u0, v[r + 1]}, {u1, v[r + 1]}, {u1, v[r]}});
				}
			}
		}
		rings_ = std::move(grid);
	}

	// Revolve の段に、円いふたをする。
	void Cap(std::size_t ring)
	{
		std::vector<Vec2> uvs;
		const auto count = static_cast<float>(rings_[ring].size());
		for (std::size_t i = 0; i < rings_[ring].size(); ++i)
		{
			const float angle = 2.0f * kPi * static_cast<float>(i) / count;
			uvs.push_back({0.5f + std::sin(angle) * 0.5f, 0.5f + std::cos(angle) * 0.5f});
		}
		Face(rings_[ring], uvs);
	}

	// 閉じた形なら、外側を表にそろえる。
	EditMesh Finish(bool closed)
	{
		FlushSelection(mesh_, SelectMode::kFace);
		if (closed)
		{
			FaceOutside(mesh_);
		}
		SharpenByAngle(mesh_, 30.0f);
		std::erase_if(mesh_.marks, [](const auto& item) { return item.second.empty(); });
		return std::move(mesh_);
	}

private:
	EditMesh mesh_;
	std::vector<std::vector<std::uint32_t>> rings_;
};

EditMesh MakeGrid(float size, int columns, int rows)
{
	Builder builder;
	std::vector<std::uint32_t> vertices;
	const auto part = [](int i, int count)
	{ return static_cast<float>(i) / static_cast<float>(count); };
	for (int z = 0; z <= rows; ++z)
	{
		for (int x = 0; x <= columns; ++x)
		{
			vertices.push_back(builder.Vertex(
			    {(part(x, columns) - 0.5f) * size, 0.0f, (0.5f - part(z, rows)) * size}));
		}
	}
	for (int z = 0; z < rows; ++z)
	{
		for (int x = 0; x < columns; ++x)
		{
			const int i = z * (columns + 1) + x;
			const float u0 = part(x, columns);
			const float u1 = part(x + 1, columns);
			const float v0 = part(z, rows);
			const float v1 = part(z + 1, rows);
			// 上から見て表になる並び。
			builder.Face({vertices[i], vertices[i + columns + 1], vertices[i + columns + 2],
			              vertices[i + 1]},
			             {{u0, v0}, {u0, v1}, {u1, v1}, {u1, v0}});
		}
	}
	return builder.Finish(false);
}

EditMesh MakeCube(float size)
{
	Builder builder;
	const float h = size * 0.5f;
	std::array<std::uint32_t, 8> v;
	for (int i = 0; i < 8; ++i)
	{
		v[i] = builder.Vertex({i & 1 ? h : -h, i & 2 ? h : -h, i & 4 ? h : -h});
	}
	const std::array<std::array<int, 4>, 6> sides = {{
	    {2, 0, 1, 3},
	    {3, 1, 5, 7},
	    {7, 5, 4, 6},
	    {6, 4, 0, 2},
	    {6, 2, 3, 7},
	    {0, 4, 5, 1},
	}};
	for (const auto& side : sides)
	{
		builder.Face({v[side[0]], v[side[1]], v[side[2]], v[side[3]]},
		             {{0, 0}, {0, 1}, {1, 1}, {1, 0}});
	}
	return builder.Finish(true);
}

EditMesh MakeIcoSphere(float radius, int levels)
{
	const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
	std::vector<Vec3> points = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0},
	                            {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t},
	                            {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
	std::vector<std::array<std::uint32_t, 3>> triangles = {
	    {0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
	    {11, 10, 2}, {10, 7, 6}, {7, 1, 8},   {3, 9, 4},  {3, 4, 2},   {3, 2, 6}, {3, 6, 8},
	    {3, 8, 9},  {4, 9, 5},  {2, 4, 11},  {6, 2, 10}, {8, 6, 7},   {9, 8, 1}};
	for (int level = 0; level < levels; ++level)
	{
		std::map<EdgeKey, std::uint32_t> middles;
		const auto middle = [&](std::uint32_t a, std::uint32_t b)
		{
			const auto [it, inserted] =
			    middles.try_emplace(MakeEdge(a, b), static_cast<std::uint32_t>(points.size()));
			if (inserted)
			{
				points.push_back((Normalize(points[a]) + Normalize(points[b])) * 0.5f);
			}
			return it->second;
		};
		std::vector<std::array<std::uint32_t, 3>> next;
		for (const auto& [a, b, c] : triangles)
		{
			const std::uint32_t ab = middle(a, b);
			const std::uint32_t bc = middle(b, c);
			const std::uint32_t ca = middle(c, a);
			next.insert(next.end(), {{a, ab, ca}, {b, bc, ab}, {c, ca, bc}, {ab, bc, ca}});
		}
		triangles = std::move(next);
	}
	Builder builder;
	std::vector<Vec3> directions;
	for (const Vec3& p : points)
	{
		directions.push_back(Normalize(p));
		builder.Vertex(directions.back() * radius);
	}
	for (const auto& triangle : triangles)
	{
		std::vector<Vec2> uvs;
		for (const std::uint32_t i : triangle)
		{
			const Vec3& d = directions[i];
			uvs.push_back({0.5f + std::atan2(d.x, -d.z) / (2.0f * kPi),
			               std::acos(std::clamp(d.y, -1.0f, 1.0f)) / kPi});
		}
		// 一周の継ぎ目をまたぐ三角形は、右側へそろえる。
		const float right = std::max({uvs[0].x, uvs[1].x, uvs[2].x});
		for (Vec2& uv : uvs)
		{
			uv.x += right - uv.x > 0.5f ? 1.0f : 0.0f;
		}
		builder.Face({triangle[0], triangle[1], triangle[2]}, uvs);
	}
	return builder.Finish(true);
}

}  // namespace

const char* PrimitiveName(PrimitiveKind kind)
{
	constexpr std::array<const char*, kPrimitiveKindCount> kNames = {
	    "板",   "箱",     "円",       "球",         "球 (三角形)",
	    "円柱", "円すい", "ドーナツ", "カプセル", "格子"};
	return kNames[static_cast<std::size_t>(kind)];
}

PrimitiveOptions DefaultPrimitive(PrimitiveKind kind)
{
	PrimitiveOptions options{.kind = kind};
	if (kind == PrimitiveKind::kIcoSphere)
	{
		options.rings = 2;
	}
	if (kind == PrimitiveKind::kGrid)
	{
		options.segments = 10;
		options.rings = 10;
	}
	if (kind == PrimitiveKind::kCapsule)
	{
		options.size = 50.0f;
		options.rings = 8;
	}
	return options;
}

EditMesh MakePrimitive(const PrimitiveOptions& options)
{
	const int segments = std::clamp(options.segments, 3, 512);
	const int rings = std::clamp(options.rings, 1, 256);
	const float radius = options.size * 0.5f;
	const float half = options.height * 0.5f;
	Builder builder;
	EditMesh mesh;
	switch (options.kind)
	{
		case PrimitiveKind::kPlane:
			mesh = MakeGrid(options.size, 1, 1);
			break;
		case PrimitiveKind::kGrid:
			mesh = MakeGrid(options.size, std::clamp(options.segments, 1, 512), rings);
			break;
		case PrimitiveKind::kCube:
			mesh = MakeCube(options.size);
			break;
		case PrimitiveKind::kCircle:
		{
			std::vector<std::uint32_t> ring;
			std::vector<Vec2> uvs;
			for (int i = 0; i < segments; ++i)
			{
				// 上から見て表になる向きに回す。
				const float angle =
				    -2.0f * kPi * static_cast<float>(i) / static_cast<float>(segments);
				const float x = std::sin(angle);
				const float z = std::cos(angle);
				ring.push_back(builder.Vertex({x * radius, 0.0f, z * radius}));
				uvs.push_back({0.5f + x * 0.5f, 0.5f - z * 0.5f});
			}
			builder.Face(ring, uvs);
			mesh = builder.Finish(false);
			break;
		}
		case PrimitiveKind::kUvSphere:
		case PrimitiveKind::kCapsule:
		{
			const bool capsule = options.kind == PrimitiveKind::kCapsule;
			const float straight = capsule ? std::max(half - radius, 0.0f) : 0.0f;
			const int steps = std::max(rings, 2) / (capsule ? 1 : 2) * 2;
			std::vector<Vec2> rows;
			std::vector<float> v;
			const auto add = [&](float angle, float offset)
			{
				rows.push_back({std::sin(angle) * radius, std::cos(angle) * radius + offset});
				const float total = 2.0f * (radius + straight);
				v.push_back((radius + straight - rows.back().y) / total);
			};
			for (int i = 0; i <= steps; ++i)
			{
				const float angle = kPi * static_cast<float>(i) / static_cast<float>(steps);
				if (i == 0 || i == steps)
				{
					rows.push_back({0.0f, (i == 0 ? 1.0f : -1.0f) * (radius + straight)});
					v.push_back(i == 0 ? 0.0f : 1.0f);
					continue;
				}
				if (i * 2 == steps && straight > 0.0f)
				{
					add(angle, straight);
					add(angle, -straight);
					continue;
				}
				add(angle, i * 2 < steps ? straight : -straight);
			}
			builder.Revolve(rows, v, segments);
			mesh = builder.Finish(true);
			break;
		}
		case PrimitiveKind::kIcoSphere:
			mesh = MakeIcoSphere(radius, std::clamp(options.rings, 0, 6));
			break;
		case PrimitiveKind::kCylinder:
		case PrimitiveKind::kCone:
		{
			const float top =
			    options.kind == PrimitiveKind::kCone ? std::max(options.top * 0.5f, 0.0f) : radius;
			builder.Revolve({{top, half}, {radius, -half}}, {0.0f, 1.0f}, segments);
			if (top > 0.0f)
			{
				builder.Cap(0);
			}
			builder.Cap(1);
			mesh = builder.Finish(true);
			break;
		}
		case PrimitiveKind::kTorus:
		{
			const float tube = std::min(options.tube, options.size) * 0.5f;
			const float center = radius - tube;
			const int sides = std::max(rings, 3);
			std::vector<std::vector<std::uint32_t>> grid(segments);
			const auto turn = [](int i, int count)
			{ return 2.0f * kPi * static_cast<float>(i) / static_cast<float>(count); };
			for (int i = 0; i < segments; ++i)
			{
				for (int j = 0; j < sides; ++j)
				{
					const float r = center + std::cos(turn(j, sides)) * tube;
					grid[i].push_back(builder.Vertex({std::sin(turn(i, segments)) * r,
					                                  std::sin(turn(j, sides)) * tube,
					                                  -std::cos(turn(i, segments)) * r}));
				}
			}
			for (int i = 0; i < segments; ++i)
			{
				for (int j = 0; j < sides; ++j)
				{
					const auto& a = grid[i];
					const auto& b = grid[(i + 1) % segments];
					const int k = (j + 1) % sides;
					const float u0 = static_cast<float>(i) / static_cast<float>(segments);
					const float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);
					const float v0 = static_cast<float>(j) / static_cast<float>(sides);
					const float v1 = static_cast<float>(j + 1) / static_cast<float>(sides);
					builder.Face({a[j], b[j], b[k], a[k]}, {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}});
				}
			}
			mesh = builder.Finish(true);
			break;
		}
	}
	mesh.name = PrimitiveName(options.kind);
	return mesh;
}

}  // namespace dxe
