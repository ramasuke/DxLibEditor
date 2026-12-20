#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace dxe
{

struct Point2
{
	double x = 0.0;
	double y = 0.0;
};

// 平面の上の線分で囲まれた領域を、全部取り出す。領域のふちは左回りの点の番号で、穴のある領域は、
// 穴との間を行き来する辺でつないで 1 本にする (そのときは同じ番号が 2 度出てくる)。
//
// tolerance より近い点は同じ点とみなす。線分が途中で交わっていれば、points に点を足す。
std::vector<std::vector<std::uint32_t>> FindRegions(
    std::vector<Point2>& points,
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& segments,
    double tolerance);

}  // namespace dxe
