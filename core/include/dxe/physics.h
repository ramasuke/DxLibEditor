#pragma once

#include <optional>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

// 物理 (剛体とジョイント) への操作。
//
// DX ライブラリと同じく、剛体の位置と向きは、付いている骨の座標で見たもの。ジョイントの位置と
// 向きは、初期の姿勢でのモデル全体の座標。向きはラジアンで、X → Y → Z の順に回す。

Quat FromEulerRadians(const Vec3& radians);
// 剛体の、全体の座標での位置と向き。bone_world は付いている骨の行列 (姿勢を付けたものでもよい)。
// 骨の大きさは位置にだけかかり、形の大きさにはかからない。
Mat4 BodyMatrix(const RigidBody& body, const Mat4& bone_world);
Mat4 JointMatrix(const Joint& joint);
// placed (BodyMatrix) に置いた剛体の形に、origin から direction (長さ 1) に向かう光線が
// 当たるまでの距離。当たらなければ空。
std::optional<float> IntersectRigidBody(const RigidBody& body,
                                        const Mat4& placed,
                                        const Vec3& origin,
                                        const Vec3& direction);

// その骨に付いている最初の剛体。無ければ kNone。
int FindBodyOfNode(const ModelDocument& document, int node);
// 骨に、骨に沿ったカプセルの剛体を足す。骨の先 (子の骨) が無ければ球にする。
// radius が 0 なら、骨の長さから決める。返すのは番号。
int AddBodyToBone(ModelDocument& document, int node, BodyMotion motion, float radius);
// 消して、つながっているジョイントも消す。
void DeleteRigidBody(ModelDocument& document, int body);
// 2 つの剛体をつなぐジョイントを、b の骨の付け根に足す。返すのは番号。
int AddJoint(ModelDocument& document, int body_a, int body_b);
void DeleteJoint(ModelDocument& document, int joint);

struct ChainPhysicsOptions
{
	// 0 なら、骨の長さから決める。
	float radius = 0.0f;
	float mass = 1.0f;
	float linear_damping = 0.5f;
	float angular_damping = 0.5f;
	// ジョイントで曲がれる角度 (度)。
	float turn_limit = 30.0f;
	// 連なりの剛体のグループ (0 から 15)。同じグループどうしはぶつからない。
	int group = 1;
};
// 選んだ骨から先 (髪やスカートの骨の連なり) の全部の骨に、物理で動く剛体と、それをつなぐ
// ジョイントを付ける。選んだ骨の親には、骨に付いて動く剛体を付けて (無ければ)、連なりの根元にする。
// もう剛体の付いた骨には足さない。返すのは足した剛体の数。
int AddChainPhysics(ModelDocument& document,
                    const std::vector<int>& starts,
                    const ChainPhysicsOptions& options);
// スカートや前髪のように並んだ連なり (starts から先、それぞれ最初の子の骨をたどる) を、
// 同じ深さの剛体どうしで横にもジョイントでつなぐ。並びは、連なりの根元のまわりの角度で決める。
// ring なら輪にする (スカート)。そうでなければ、いちばん間の空いたところは、つながない (前髪)。
// 剛体の無い骨と、もうつながっている組は飛ばす。返すのは足したジョイントの数。
int ConnectChainSides(ModelDocument& document,
                      const std::vector<int>& starts,
                      bool ring,
                      float turn_limit);

}  // namespace dxe
