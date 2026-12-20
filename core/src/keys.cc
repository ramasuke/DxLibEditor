#include "dxe/keys.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dxe
{

namespace
{

float Interpolate(float a, float b, float t) { return a + (b - a) * t; }

Vec3 Interpolate(const Vec3& a, const Vec3& b, float t) { return Lerp(a, b, t); }

Quat Interpolate(const Quat& a, const Quat& b, float t) { return Slerp(a, b, t); }

template <class T>
T Sample(const std::vector<Key<T>>& keys, float time, const T& fallback)
{
	if (keys.empty())
	{
		return fallback;
	}
	const auto next = std::ranges::upper_bound(keys, time, {}, &Key<T>::time);
	if (next == keys.begin())
	{
		return keys.front().value;
	}
	const Key<T>& key = *(next - 1);
	if (next == keys.end())
	{
		return key.value;
	}
	const float t = (time - key.time) / (next->time - key.time);
	return Interpolate(key.value, next->value, EaseProgress(key.easing, t));
}

template <class T>
std::vector<Key<T>> Bake(const std::vector<Key<T>>& keys)
{
	constexpr float kStep = 1.0f;
	constexpr int kMinSteps = 8;
	// 止まっているところから次の値へ移る、ごく短い時間。
	constexpr float kJump = 0.001f;
	std::vector<Key<T>> out;
	for (std::size_t i = 0; i < keys.size(); ++i)
	{
		const Key<T>& key = keys[i];
		out.push_back({key.time, key.value});
		if (i + 1 == keys.size() || key.easing.mode == Interpolation::kLinear)
		{
			continue;
		}
		const Key<T>& next = keys[i + 1];
		const float span = next.time - key.time;
		if (key.easing.mode == Interpolation::kConstant)
		{
			out.push_back({next.time - std::min(kJump, span * 0.5f), key.value});
			continue;
		}
		const int steps = std::max(static_cast<int>(std::ceil(span / kStep)), kMinSteps);
		for (int s = 1; s < steps; ++s)
		{
			const float t = static_cast<float>(s) / static_cast<float>(steps);
			out.push_back({key.time + span * t,
			               Interpolate(key.value, next.value, EaseProgress(key.easing, t))});
		}
	}
	return out;
}

float Difference(float a, float b) { return std::abs(a - b); }

float Difference(const Quat& a, const Quat& b)
{
	// 小さい角度でも桁が落ちないように、差の回転のベクトル部分から求める。
	const Quat d = Conjugate(a) * b;
	return 2.0f * std::asin(std::min(Length({d.x, d.y, d.z}), 1.0f));
}

// Ramer-Douglas-Peucker 法。端どうしを結んで、一番ずれたキーを残すのを繰り返す。
template <class T>
std::vector<Key<T>> Reduce(const std::vector<Key<T>>& keys, float tolerance)
{
	if (keys.empty())
	{
		return {};
	}
	const bool constant =
	    std::ranges::all_of(keys, [&](const Key<T>& key)
	                        { return Difference(keys.front().value, key.value) <= tolerance; });
	if (constant)
	{
		return {{0.0f, keys.front().value}};
	}

	std::vector<bool> kept(keys.size(), false);
	kept.front() = true;
	kept.back() = true;
	std::vector<std::pair<std::size_t, std::size_t>> ranges = {{0, keys.size() - 1}};
	while (!ranges.empty())
	{
		const auto [begin, end] = ranges.back();
		ranges.pop_back();
		float worst = tolerance;
		std::size_t worst_index = begin;
		const float span = keys[end].time - keys[begin].time;
		for (std::size_t i = begin + 1; i < end; ++i)
		{
			const float t = span > 0.0f ? (keys[i].time - keys[begin].time) / span : 0.0f;
			const float difference =
			    Difference(Interpolate(keys[begin].value, keys[end].value, t), keys[i].value);
			if (difference > worst)
			{
				worst = difference;
				worst_index = i;
			}
		}
		if (worst_index != begin)
		{
			kept[worst_index] = true;
			ranges.push_back({begin, worst_index});
			ranges.push_back({worst_index, end});
		}
	}

	std::vector<Key<T>> out;
	for (std::size_t i = 0; i < keys.size(); ++i)
	{
		if (kept[i])
		{
			out.push_back(keys[i]);
		}
	}
	return out;
}

}  // namespace

float EaseProgress(const Easing& easing, float t)
{
	if (easing.mode == Interpolation::kLinear || t <= 0.0f || t >= 1.0f)
	{
		return std::clamp(t, 0.0f, 1.0f);
	}
	if (easing.mode == Interpolation::kConstant)
	{
		return 0.0f;
	}
	// 横の位置が t になるところを、2 分法で探す。
	const auto curve = [](float a, float b, float s)
	{
		const float r = 1.0f - s;
		return 3.0f * r * r * s * a + 3.0f * r * s * s * b + s * s * s;
	};
	const float x1 = std::clamp(easing.out.x, 0.0f, 1.0f);
	const float x2 = std::clamp(easing.in.x, 0.0f, 1.0f);
	float low = 0.0f;
	float high = 1.0f;
	for (int i = 0; i < 24; ++i)
	{
		const float middle = (low + high) * 0.5f;
		(curve(x1, x2, middle) < t ? low : high) = middle;
	}
	return curve(easing.out.y, easing.in.y, (low + high) * 0.5f);
}

float SampleKeys(const std::vector<Key<float>>& keys, float time, float fallback)
{
	return Sample(keys, time, fallback);
}
Vec3 SampleKeys(const std::vector<Key<Vec3>>& keys, float time, const Vec3& fallback)
{
	return Sample(keys, time, fallback);
}
Quat SampleKeys(const std::vector<Key<Quat>>& keys, float time, const Quat& fallback)
{
	return Sample(keys, time, fallback);
}

std::vector<Key<float>> BakeEasing(const std::vector<Key<float>>& keys) { return Bake(keys); }
std::vector<Key<Vec3>> BakeEasing(const std::vector<Key<Vec3>>& keys) { return Bake(keys); }
std::vector<Key<Quat>> BakeEasing(const std::vector<Key<Quat>>& keys) { return Bake(keys); }

std::vector<Key<float>> ReduceKeys(const std::vector<Key<float>>& keys, float tolerance)
{
	return Reduce(keys, tolerance);
}

std::vector<Key<Quat>> ReduceKeys(const std::vector<Key<Quat>>& keys, float tolerance)
{
	return Reduce(keys, tolerance);
}

std::array<std::vector<Key<float>>, 3> SplitAndReduce(const std::vector<Key<Vec3>>& keys,
                                                      float tolerance)
{
	std::array<std::vector<Key<float>>, 3> axes;
	float largest = 0.0f;
	for (const Key<Vec3>& key : keys)
	{
		axes[0].push_back({key.time, key.value.x});
		axes[1].push_back({key.time, key.value.y});
		axes[2].push_back({key.time, key.value.z});
		largest = std::max(
		    {largest, std::abs(key.value.x), std::abs(key.value.y), std::abs(key.value.z)});
	}
	for (std::vector<Key<float>>& axis : axes)
	{
		axis = Reduce(axis, largest * tolerance);
	}
	return axes;
}

}  // namespace dxe
