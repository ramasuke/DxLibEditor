#pragma once

#include <string>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

// ---- 姿勢 ----

// ノードごとの、親から見た位置・回転・大きさ。
using Pose = std::vector<Transform>;

Pose RestPose(const ModelDocument& document);
// clip が kNone なら初期の姿勢。
Pose SamplePose(const ModelDocument& document, int clip, float time);
std::vector<Mat4> LocalMatrices(const Pose& pose);
std::vector<Mat4> WorldMatrices(const ModelDocument& document, const Pose& pose);

// 全体の座標で delta だけ動かす。選んだノードの先祖も選んであれば、先祖と一緒に動く。
void MovePose(const ModelDocument& document, Pose& pose, const std::vector<int>& nodes, const Mat4& delta);
// 選んだノードを、それぞれの付け根を中心に回す。つながった骨を全部選ぶと、丸まるように曲がる。
void TurnPoseEach(const ModelDocument& document,
                  Pose& pose,
                  const std::vector<int>& nodes,
                  const Quat& turn);
// tip が target に届くように、親を chain 本だけさかのぼって曲げる (IK)。tip の向きは変えない。
bool SolveIk(const ModelDocument& document, Pose& pose, int tip, const Vec3& target, int chain);
// 左右を入れかえた姿勢。mirrored は MirroredNodes のもの。
Pose MirrorPose(const ModelDocument& document, const Pose& pose, const std::vector<int>& mirrored);
// pose を初期の姿勢にする。メッシュは、その姿勢で曲がった形になる。クリップの動きは変わらない。
bool ApplyPose(ModelDocument& document, const Pose& pose);

// ---- キー ----

enum class Channel
{
	kTranslation,
	kRotation,
	kScale,
	// Clip::shape_tracks の重み。KeyId::target はトラックの番号。
	kShape,
};
// キーを打つ所。足し合わせて使う。
constexpr int kMoveKeys = 1;
constexpr int kTurnKeys = 2;
constexpr int kScaleKeys = 4;

struct KeyId
{
	Channel channel = Channel::kTranslation;
	// ノードの番号か、shape_tracks の番号。
	int target = kNone;
	int index = 0;

	auto operator<=>(const KeyId&) const = default;
};

// time にキーを打つ。もうあれば値だけを変える。クリップが短ければ延ばす。
void SetPoseKeys(Clip& clip, const Pose& pose, const std::vector<int>& nodes, float time, int channels);
void SetShapeKey(Clip& clip, int mesh, int shape, float time, float value);
// クリップの全部のキー。
std::vector<KeyId> AllKeys(const Clip& clip);
float KeyTime(const Clip& clip, const KeyId& key);
const Easing& KeyEasing(const Clip& clip, const KeyId& key);
void SetEasing(Clip& clip, const std::vector<KeyId>& keys, const Easing& easing);
bool DeleteKeys(Clip& clip, const std::vector<KeyId>& keys);
// 選んだキーの時刻を、center を中心に scale 倍して offset だけずらす。行き先にあるほかのキーは
// 置きかわる。返すのは、動かしたあとの同じキー。copy なら、元のキーも残す。
std::vector<KeyId> MoveKeys(Clip& clip,
                            const std::vector<KeyId>& keys,
                            float center,
                            float scale,
                            float offset,
                            bool copy);
// 値を軸ごとにずらす。回転は、X・Y・Z の角度 (度) で足す。
// reference_degrees はキーごとの、画面に出している回転の角度 (度)。同じ回転にも角度の表し方は
// いくつかあるので、それに近い表し方で axis を変える。空なら ToEulerXyz の表し方。
void ShiftKeyValues(Clip& clip,
                    const std::vector<KeyId>& keys,
                    int axis,
                    float amount,
                    const std::vector<Vec3>& reference_degrees = {});

// ---- クリップ ----

int AddClip(ModelDocument& document, const std::string& name, float length, float fps);
int DuplicateClip(ModelDocument& document, int clip);
void DeleteClip(ModelDocument& document, int clip);
// 全体の長さを変えて、速さを変える。
void RetimeClip(Clip& clip, float length);
// 1 秒あたりのフレーム数だけを変える。見た目の速さは変わらない。
void ChangeFps(Clip& clip, float fps);
void ReverseClip(Clip& clip);
// 左右を入れかえた動き。
Clip MirrorClip(const ModelDocument& document, const Clip& clip);
// 最後の blend フレームを、始めの姿勢へなめらかにつなぐ。
void MakeSeamless(const ModelDocument& document, Clip& clip, float blend);
// 2 つの動きを、blend フレームだけ重ねてつなぐ。
Clip JoinClips(const ModelDocument& document, const Clip& first, const Clip& second, float blend);
// node の横の移動を消して、その場で動くようにする。keep_height なら上下の動きは残す。
bool MakeInPlace(const ModelDocument& document, Clip& clip, int node, bool keep_height);
// 全部のフレームにキーを打ち直してから、ほとんど変わらないキーを除く。
void SimplifyClip(const ModelDocument& document, Clip& clip, float tolerance);
// 人の骨の呼び方をそろえたもの (「upperleg.l」など)。Mixamo の「LeftUpLeg」、Blender の
// 「UpperLeg.L」、MMD の「左足」は、どれも同じになる。人の骨でなければ空。
std::string HumanoidBoneKey(const std::string& name);
// to の骨ごとに、from のどの骨の動きを移すか。まず名前 (大文字小文字や「mixamorig:」の
// ような頭は見ない) で、合わなければ人の骨の呼び方で合わせる。無ければ kNone。
std::vector<int> MatchBones(const ModelDocument& from, const ModelDocument& to);
// 別のモデルの動きを、source_of (to の骨ごとの from の骨) で移す。初期の姿勢の違いは、
// 向きの差で合わせる。対応する骨が 1 本も無ければ、トラックの無いクリップになる。
Clip RetargetClip(const ModelDocument& from,
                  const Clip& clip,
                  const ModelDocument& to,
                  const std::vector<int>& source_of);
// MatchBones で対応づけて移す。
Clip RetargetClip(const ModelDocument& from, const Clip& clip, const ModelDocument& to);

}  // namespace dxe
