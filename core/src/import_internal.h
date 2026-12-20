#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/result.h"

namespace dxe
{

Result<std::vector<std::uint8_t>> ReadFile(const std::filesystem::path& path);

Result<ModelDocument> ImportFbx(const std::filesystem::path& path);
Result<ModelDocument> ImportGltf(const std::filesystem::path& path);

// 右手系から左手系へ。Z を反転する。
inline Vec3 FlipZ(const Vec3& v) { return {v.x, v.y, -v.z}; }

inline Quat FlipZ(const Quat& q) { return {-q.x, -q.y, q.z, q.w}; }

inline Mat4 FlipZ(Mat4 m)
{
	for (int i = 0; i < 4; ++i)
	{
		if (i != 2)
		{
			m.m[i][2] = -m.m[i][2];
			m.m[2][i] = -m.m[2][i];
		}
	}
	return m;
}

}  // namespace dxe
