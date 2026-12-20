#pragma once

#include <array>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

// 次のキーまでの進みぐあい。t は、今のキーが 0 で次のキーが 1。
float EaseProgress(const Easing& easing, float t);

// time での値。キーの外なら端の値、キーが無ければ fallback。
float SampleKeys(const std::vector<Key<float>>& keys, float time, float fallback);
Vec3 SampleKeys(const std::vector<Key<Vec3>>& keys, float time, const Vec3& fallback);
Quat SampleKeys(const std::vector<Key<Quat>>& keys, float time, const Quat& fallback);

// ゆっくり動く・止まるなどの動きを、まっすぐな動きだけのキーに直す。.mv1 にはこの形で入れる。
std::vector<Key<float>> BakeEasing(const std::vector<Key<float>>& keys);
std::vector<Key<Vec3>> BakeEasing(const std::vector<Key<Vec3>>& keys);
std::vector<Key<Quat>> BakeEasing(const std::vector<Key<Quat>>& keys);

// 前後のキーからの補間で tolerance 以内に収まるキーを取り除く。全部同じ値なら 1 つになる。
// 取り除いたキーは残ったキーと必ず比べるので、誤差はたまらない。
std::vector<Key<float>> ReduceKeys(const std::vector<Key<float>>& keys, float tolerance);
// こちらの tolerance は、向きのずれ (ラジアン) の上限。
std::vector<Key<Quat>> ReduceKeys(const std::vector<Key<Quat>>& keys, float tolerance);

// X・Y・Z に分けて、それぞれ減らす。tolerance は値の大きさに対する割合。
std::array<std::vector<Key<float>>, 3> SplitAndReduce(const std::vector<Key<Vec3>>& keys,
                                                      float tolerance);

}  // namespace dxe
