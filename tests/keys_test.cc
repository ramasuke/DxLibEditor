#include "dxe/keys.h"

#include <gtest/gtest.h>

#include "dxe/recipe.h"

namespace
{

using namespace dxe;

Easing Smooth() { return {Interpolation::kBezier}; }

TEST(KeysTest, EasesInAndOut)
{
	EXPECT_FLOAT_EQ(EaseProgress({}, 0.3f), 0.3f);
	EXPECT_FLOAT_EQ(EaseProgress({Interpolation::kConstant}, 0.99f), 0.0f);
	EXPECT_FLOAT_EQ(EaseProgress({Interpolation::kConstant}, 1.0f), 1.0f);
	EXPECT_NEAR(EaseProgress(Smooth(), 0.5f), 0.5f, 1e-4f);
	EXPECT_LT(EaseProgress(Smooth(), 0.1f), 0.05f);
	EXPECT_GT(EaseProgress(Smooth(), 0.9f), 0.95f);
	// 行きすぎて戻る動き。
	EXPECT_GT(EaseProgress({Interpolation::kBezier, {0.3f, 0.0f}, {0.5f, 1.8f}}, 0.7f), 1.0f);
}

TEST(KeysTest, SamplesBetweenKeys)
{
	const std::vector<Key<float>> keys = {{0, 1}, {10, 3, {Interpolation::kConstant}}, {20, 5}};
	EXPECT_FLOAT_EQ(SampleKeys(keys, -5, 0.0f), 1.0f);
	EXPECT_FLOAT_EQ(SampleKeys(keys, 5, 0.0f), 2.0f);
	EXPECT_FLOAT_EQ(SampleKeys(keys, 19, 0.0f), 3.0f);
	EXPECT_FLOAT_EQ(SampleKeys(keys, 20, 0.0f), 5.0f);
	EXPECT_FLOAT_EQ(SampleKeys(keys, 30, 0.0f), 5.0f);
	EXPECT_FLOAT_EQ(SampleKeys(std::vector<Key<float>>(), 3, 7.0f), 7.0f);
}

TEST(KeysTest, BakingKeepsTheMotion)
{
	const std::vector<Key<Vec3>> keys = {
	    {0, {0, 0, 0}, Smooth()}, {30, {10, 0, 0}, {Interpolation::kConstant}}, {40, {20, 5, 0}}};
	const std::vector<Key<Vec3>> baked = BakeEasing(keys);
	for (float time = 0.0f; time <= 40.0f; time += 0.5f)
	{
		EXPECT_LT(Length(SampleKeys(baked, time, {}) - SampleKeys(keys, time, {})), 0.05f) << time;
	}
	for (const Key<Vec3>& key : baked)
	{
		EXPECT_EQ(key.easing.mode, Interpolation::kLinear);
	}
}

TEST(KeysTest, TrimmingKeepsTheEasedMotion)
{
	Clip clip;
	clip.length = 40.0f;
	clip.tracks.push_back({.node = 0, .translation = {{0, {}, Smooth()}, {40, {100, 0, 0}}}});
	const Clip cut = TrimClip(clip, 10.0f, 30.0f);
	for (float time = 0.0f; time <= 20.0f; time += 1.0f)
	{
		const Vec3 expected = SampleKeys(clip.tracks[0].translation, time + 10.0f, {});
		EXPECT_NEAR(SampleKeys(cut.tracks[0].translation, time, {}).x, expected.x, 0.1f);
	}
}

}  // namespace
