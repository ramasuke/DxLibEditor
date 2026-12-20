#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "dxe/math.h"

namespace dxe
{

// 一番近い頂点を、マス目で区切って探す。
class NearestVertex
{
public:
	explicit NearestVertex(std::vector<Vec3> points) : points_(std::move(points))
	{
		Vec3 low{1e30f, 1e30f, 1e30f};
		Vec3 high{-1e30f, -1e30f, -1e30f};
		for (const Vec3& p : points_)
		{
			low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
			high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
		}
		const float longest = std::max({high.x - low.x, high.y - low.y, high.z - low.z, 1e-3f});
		cell_ = longest / std::clamp(std::cbrt(static_cast<float>(points_.size())), 1.0f, 64.0f);
		for (std::uint32_t i = 0; i < points_.size(); ++i)
		{
			grid_[Cell(points_[i])].push_back(i);
		}
	}

	std::optional<std::uint32_t> Find(const Vec3& p) const
	{
		const std::array<int, 3> home = Cell(p);
		std::optional<std::uint32_t> out;
		float best = 1e30f;
		for (int radius = 0; radius < 130; ++radius)
		{
			// 見つけたものより近いものが、外側の段にありえなくなったら終わる。
			if (out && best <= static_cast<float>(radius - 1) * cell_)
			{
				break;
			}
			for (int x = -radius; x <= radius; ++x)
			{
				for (int y = -radius; y <= radius; ++y)
				{
					const bool shell = std::abs(x) == radius || std::abs(y) == radius;
					for (int z = -radius; z <= radius; z += shell || radius == 0 ? 1 : radius * 2)
					{
						const auto it = grid_.find({home[0] + x, home[1] + y, home[2] + z});
						if (it == grid_.end())
						{
							continue;
						}
						for (const std::uint32_t i : it->second)
						{
							const float distance = Length(points_[i] - p);
							if (distance < best)
							{
								best = distance;
								out = i;
							}
						}
					}
				}
			}
		}
		return out;
	}

private:
	std::array<int, 3> Cell(const Vec3& p) const
	{
		const auto index = [this](float v) { return static_cast<int>(std::floor(v / cell_)); };
		return {index(p.x), index(p.y), index(p.z)};
	}

	std::vector<Vec3> points_;
	std::map<std::array<int, 3>, std::vector<std::uint32_t>> grid_;
	float cell_ = 1.0f;
};

}  // namespace dxe
