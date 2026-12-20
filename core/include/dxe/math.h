#pragma once

#include <array>

namespace dxe
{

struct Vec2
{
	float x = 0.0f;
	float y = 0.0f;

	bool operator==(const Vec2&) const = default;
};

struct Vec3
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;

	bool operator==(const Vec3&) const = default;
};

struct Vec4
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 0.0f;

	bool operator==(const Vec4&) const = default;
};

struct Quat
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 1.0f;

	bool operator==(const Quat&) const = default;
};

// DX ライブラリと同じ行ベクトルの行列 (v * M)。平行移動は 4 行目。
struct Mat4
{
	std::array<std::array<float, 4>, 4> m = {
	    {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

	bool operator==(const Mat4&) const = default;
};

Vec3 operator+(const Vec3& a, const Vec3& b);
Vec3 operator-(const Vec3& a, const Vec3& b);
Vec3 operator*(const Vec3& a, float s);
float Dot(const Vec3& a, const Vec3& b);
Vec3 Cross(const Vec3& a, const Vec3& b);
float Length(const Vec3& v);
// 長さがほぼ 0 のときは fallback を返す。
Vec3 Normalize(const Vec3& v, const Vec3& fallback = {0, 1, 0});

// a のあとに b をかける (v * a * b)。
Mat4 operator*(const Mat4& a, const Mat4& b);
// 4 列目が (0, 0, 0, 1) の行列の逆行列。つぶれた行列なら単位行列を返す。
Mat4 InverseAffine(const Mat4& m);
Vec3 TransformPoint(const Vec3& v, const Mat4& m);
Vec3 TransformDirection(const Vec3& v, const Mat4& m);

// a のあとに b を回す。
Quat operator*(const Quat& b, const Quat& a);
Quat Normalize(const Quat& q);
Quat Conjugate(const Quat& q);
Vec3 Rotate(const Vec3& v, const Quat& q);
Vec3 Lerp(const Vec3& a, const Vec3& b, float t);
Quat Slerp(const Quat& a, const Quat& b, float t);
Quat FromAxisAngle(const Vec3& axis, float radians);

// 拡大 → 回転 → 平行移動。
Mat4 ComposeTransform(const Vec3& translation, const Quat& rotation, const Vec3& scale);

struct Transform
{
	Vec3 translation;
	Quat rotation;
	Vec3 scale{1, 1, 1};
};
// 上の逆。ゆがみは表せないので落ちる。
Transform Decompose(const Mat4& m);

// DX ライブラリの CreateRotationXYZMatrix (X → Y → Z の順) に渡す角度。
Vec3 ToEulerXyz(const Quat& q);
// 画面に出す度の値。打ち込んだ値がそのまま見えるように、細かい桁は丸める。
Vec3 EulerDegrees(const Quat& q);
Quat FromEulerDegrees(const Vec3& degrees);
// degrees (X → Y → Z の順の角度、度) と同じ回転の表し方のうち、reference にいちばん近いもの。
// 360 度ずらしたものと、(x + 180, 180 - y, z + 180) から選ぶ。カーブを 180 度で折り返さずに
// 続けて描くときに使う。
Vec3 NearestEulerDegrees(const Vec3& degrees, const Vec3& reference);

}  // namespace dxe
