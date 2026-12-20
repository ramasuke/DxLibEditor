#include "planar_regions.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "mesh_tools.h"

namespace dxe
{

namespace
{

using Loop = std::vector<std::uint32_t>;

Point2 operator-(const Point2& a, const Point2& b) { return {a.x - b.x, a.y - b.y}; }
double Cross(const Point2& a, const Point2& b) { return a.x * b.y - a.y * b.x; }
double Dot(const Point2& a, const Point2& b) { return a.x * b.x + a.y * b.y; }
double Length(const Point2& a) { return std::hypot(a.x, a.y); }

class Arrangement
{
public:
	Arrangement(std::vector<Point2>& points, double tolerance)
	    : points_(points), tolerance_(tolerance)
	{
		for (std::uint32_t i = 0; i < points.size(); ++i)
		{
			same_.push_back(i);
			for (std::uint32_t j = 0; j < i; ++j)
			{
				if (same_[j] == j && Length(points[i] - points[j]) <= tolerance)
				{
					same_[i] = j;
					break;
				}
			}
		}
	}

	std::vector<Loop> Run(const std::vector<std::pair<std::uint32_t, std::uint32_t>>& segments)
	{
		std::set<EdgeKey> whole;
		for (const auto& [a, b] : segments)
		{
			if (same_[a] != same_[b])
			{
				whole.insert(MakeEdge(same_[a], same_[b]));
			}
		}
		Split({whole.begin(), whole.end()});
		Prune();
		TraceLoops();
		return AttachHoles();
	}

private:
	const Point2& At(std::uint32_t i) const { return points_[i]; }

	void AddCrossing(const Point2& point)
	{
		for (std::uint32_t i = 0; i < points_.size(); ++i)
		{
			if (Length(points_[i] - point) <= tolerance_)
			{
				return;
			}
		}
		same_.push_back(static_cast<std::uint32_t>(points_.size()));
		points_.push_back(point);
	}

	// 交わる所と、途中に点のある所で、線分を分ける。
	void Split(const std::vector<EdgeKey>& whole)
	{
		for (std::size_t i = 0; i < whole.size(); ++i)
		{
			const Point2 a = At(EdgeA(whole[i]));
			const Point2 along = At(EdgeB(whole[i])) - a;
			for (std::size_t j = i + 1; j < whole.size(); ++j)
			{
				const Point2 c = At(EdgeA(whole[j]));
				const Point2 other = At(EdgeB(whole[j])) - c;
				const double area = Cross(along, other);
				if (std::abs(area) <= 1e-9 * Length(along) * Length(other))
				{
					continue;
				}
				const double s = Cross(c - a, other) / area;
				const double t = Cross(c - a, along) / area;
				if (s > 0.0 && s < 1.0 && t > 0.0 && t < 1.0)
				{
					AddCrossing({a.x + along.x * s, a.y + along.y * s});
				}
			}
		}
		for (const EdgeKey edge : whole)
		{
			const Point2 a = At(EdgeA(edge));
			const Point2 along = At(EdgeB(edge)) - a;
			const double length = Length(along);
			std::vector<std::pair<double, std::uint32_t>> stops;
			for (std::uint32_t i = 0; i < points_.size(); ++i)
			{
				const Point2 offset = At(i) - a;
				const double t = Dot(offset, along) / length;
				if (same_[i] == i && t > 0.0 && t < length && i != EdgeA(edge) &&
				    i != EdgeB(edge) && std::abs(Cross(along, offset)) <= tolerance_ * length)
				{
					stops.push_back({t, i});
				}
			}
			std::ranges::sort(stops);
			stops.push_back({length, EdgeB(edge)});
			std::uint32_t previous = EdgeA(edge);
			for (const auto& [t, next] : stops)
			{
				neighbors_[previous].insert(next);
				neighbors_[next].insert(previous);
				previous = next;
			}
		}
	}

	// 行き止まりの線は、領域を区切らないので取り除く。
	void Prune()
	{
		std::vector<std::uint32_t> ends;
		for (const auto& [v, around] : neighbors_)
		{
			if (around.size() == 1)
			{
				ends.push_back(v);
			}
		}
		while (!ends.empty())
		{
			const std::uint32_t v = ends.back();
			ends.pop_back();
			if (neighbors_[v].size() != 1)
			{
				continue;
			}
			const std::uint32_t other = *neighbors_[v].begin();
			neighbors_[v].clear();
			neighbors_[other].erase(v);
			if (neighbors_[other].size() == 1)
			{
				ends.push_back(other);
			}
		}
	}

	double SignedArea(const Loop& loop) const
	{
		double sum = 0.0;
		for (std::size_t i = 0; i < loop.size(); ++i)
		{
			sum += Cross(At(loop[i]) - At(loop[0]), At(loop[(i + 1) % loop.size()]) - At(loop[0]));
		}
		return sum * 0.5;
	}

	// 線の左側にある領域のふちを、1 周ずつたどる。
	void TraceLoops()
	{
		std::map<std::uint32_t, std::vector<std::uint32_t>> sorted;
		for (const auto& [v, around] : neighbors_)
		{
			std::vector<std::uint32_t>& list = sorted[v];
			list.assign(around.begin(), around.end());
			std::ranges::sort(list, {},
			                  [&, v = v](std::uint32_t other)
			                  {
				                  const Point2 d = At(other) - At(v);
				                  return std::atan2(d.y, d.x);
			                  });
		}
		std::set<std::pair<std::uint32_t, std::uint32_t>> used;
		for (const auto& [start, around] : sorted)
		{
			for (const std::uint32_t first : around)
			{
				Loop loop;
				std::uint32_t from = start;
				std::uint32_t to = first;
				while (used.insert({from, to}).second)
				{
					loop.push_back(from);
					const std::vector<std::uint32_t>& list = sorted[to];
					const auto at = std::ranges::find(list, from) - list.begin();
					const auto count = static_cast<std::ptrdiff_t>(list.size());
					from = to;
					to = list[static_cast<std::size_t>((at + count - 1) % count)];
				}
				if (!loop.empty())
				{
					(SignedArea(loop) > 0.0 ? regions_ : holes_).push_back(std::move(loop));
				}
			}
		}
	}

	bool IsInside(const Loop& loop, const Point2& p) const
	{
		bool inside = false;
		for (std::size_t i = 0; i < loop.size(); ++i)
		{
			const Point2& a = At(loop[i]);
			const Point2& b = At(loop[(i + 1) % loop.size()]);
			if ((a.y > p.y) != (b.y > p.y) &&
			    p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y))
			{
				inside = !inside;
			}
		}
		return inside;
	}

	std::vector<Loop> AttachHoles()
	{
		DisjointSets parts(points_.size());
		for (const auto& [v, around] : neighbors_)
		{
			for (const std::uint32_t other : around)
			{
				parts.Join(v, other);
			}
		}
		// 右回りの輪は、つながった線の一番外側。ほかの領域の中にあれば、その領域の穴になる。
		std::vector<std::vector<Loop>> holes_of(regions_.size());
		for (Loop& hole : holes_)
		{
			std::size_t best = regions_.size();
			double best_area = std::numeric_limits<double>::infinity();
			for (std::size_t r = 0; r < regions_.size(); ++r)
			{
				const double area = SignedArea(regions_[r]);
				if (area < best_area && parts.Find(hole[0]) != parts.Find(regions_[r][0]) &&
				    IsInside(regions_[r], At(hole[0])))
				{
					best = r;
					best_area = area;
				}
			}
			if (best < regions_.size())
			{
				holes_of[best].push_back(std::move(hole));
			}
		}
		for (std::size_t r = 0; r < regions_.size(); ++r)
		{
			while (!holes_of[r].empty())
			{
				Bridge(regions_[r], holes_of[r]);
			}
		}
		return std::move(regions_);
	}

	bool IsBlocked(const Loop& loop, std::uint32_t a, std::uint32_t b) const
	{
		const Point2 along = At(b) - At(a);
		for (std::size_t i = 0; i < loop.size(); ++i)
		{
			const std::uint32_t c = loop[i];
			const std::uint32_t d = loop[(i + 1) % loop.size()];
			if (c == a || c == b || d == a || d == b)
			{
				continue;
			}
			const Point2 other = At(d) - At(c);
			if (Cross(along, At(c) - At(a)) * Cross(along, At(d) - At(a)) <= 0.0 &&
			    Cross(other, At(a) - At(c)) * Cross(other, At(b) - At(c)) <= 0.0)
			{
				return true;
			}
		}
		return false;
	}

	// 穴の 1 つを、一番近い所でふちとつなぐ。
	void Bridge(Loop& outline, std::vector<Loop>& holes) const
	{
		struct Link
		{
			double length;
			std::size_t hole;
			std::size_t from;
			std::size_t to;
		};
		std::vector<Link> links;
		for (std::size_t h = 0; h < holes.size(); ++h)
		{
			for (std::size_t i = 0; i < holes[h].size(); ++i)
			{
				for (std::size_t j = 0; j < outline.size(); ++j)
				{
					// もう橋のかかっている点は、どちらの側か分からなくなるので使わない。
					if (std::ranges::count(outline, outline[j]) == 1)
					{
						links.push_back(
						    {Length(At(holes[h][i]) - At(outline[j])), h, i, j});
					}
				}
			}
		}
		std::ranges::sort(links, {}, &Link::length);
		const auto found = std::ranges::find_if(
		    links,
		    [&](const Link& link)
		    {
			    const std::uint32_t a = holes[link.hole][link.from];
			    const std::uint32_t b = outline[link.to];
			    return !IsBlocked(outline, a, b) &&
			           std::ranges::none_of(holes, [&](const Loop& loop)
			                                { return IsBlocked(loop, a, b); });
		    });
		if (found == links.end())
		{
			holes.pop_back();
			return;
		}
		Loop hole = std::move(holes[found->hole]);
		holes.erase(holes.begin() + static_cast<std::ptrdiff_t>(found->hole));
		std::ranges::rotate(hole, hole.begin() + static_cast<std::ptrdiff_t>(found->from));
		hole.push_back(hole.front());
		hole.push_back(outline[found->to]);
		outline.insert(outline.begin() + static_cast<std::ptrdiff_t>(found->to) + 1, hole.begin(),
		               hole.end());
	}

	std::vector<Point2>& points_;
	double tolerance_;
	// 近すぎる点を 1 つにまとめた先。
	std::vector<std::uint32_t> same_;
	std::map<std::uint32_t, std::set<std::uint32_t>> neighbors_;
	std::vector<Loop> regions_;
	std::vector<Loop> holes_;
};

}  // namespace

std::vector<std::vector<std::uint32_t>> FindRegions(
    std::vector<Point2>& points,
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& segments,
    double tolerance)
{
	return Arrangement(points, tolerance).Run(segments);
}

}  // namespace dxe
