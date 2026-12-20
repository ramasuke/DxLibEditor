#include "dxe/math.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dxe
{

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }

float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Cross(const Vec3& a, const Vec3& b)
{
	return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }

Vec3 Normalize(const Vec3& v, const Vec3& fallback)
{
	const float length = Length(v);
	return length > 1e-12f ? v * (1.0f / length) : fallback;
}

Mat4 operator*(const Mat4& a, const Mat4& b)
{
	Mat4 out;
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			out.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c] +
			              a.m[r][3] * b.m[3][c];
		}
	}
	return out;
}

Mat4 InverseAffine(const Mat4& in)
{
	const auto& m = in.m;
	const double c00 = double(m[1][1]) * m[2][2] - double(m[1][2]) * m[2][1];
	const double c01 = double(m[1][2]) * m[2][0] - double(m[1][0]) * m[2][2];
	const double c02 = double(m[1][0]) * m[2][1] - double(m[1][1]) * m[2][0];
	const double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
	if (std::abs(det) < 1e-30)
	{
		return {};
	}
	const double inv = 1.0 / det;

	double r[3][3];
	r[0][0] = c00 * inv;
	r[1][0] = c01 * inv;
	r[2][0] = c02 * inv;
	r[0][1] = (double(m[0][2]) * m[2][1] - double(m[0][1]) * m[2][2]) * inv;
	r[1][1] = (double(m[0][0]) * m[2][2] - double(m[0][2]) * m[2][0]) * inv;
	r[2][1] = (double(m[0][1]) * m[2][0] - double(m[0][0]) * m[2][1]) * inv;
	r[0][2] = (double(m[0][1]) * m[1][2] - double(m[0][2]) * m[1][1]) * inv;
	r[1][2] = (double(m[0][2]) * m[1][0] - double(m[0][0]) * m[1][2]) * inv;
	r[2][2] = (double(m[0][0]) * m[1][1] - double(m[0][1]) * m[1][0]) * inv;

	Mat4 out;
	for (int c = 0; c < 3; ++c)
	{
		for (int row = 0; row < 3; ++row)
		{
			out.m[row][c] = static_cast<float>(r[row][c]);
		}
		out.m[3][c] =
		    static_cast<float>(-(m[3][0] * r[0][c] + m[3][1] * r[1][c] + m[3][2] * r[2][c]));
	}
	return out;
}

Vec3 TransformPoint(const Vec3& v, const Mat4& m)
{
	return {v.x * m.m[0][0] + v.y * m.m[1][0] + v.z * m.m[2][0] + m.m[3][0],
	        v.x * m.m[0][1] + v.y * m.m[1][1] + v.z * m.m[2][1] + m.m[3][1],
	        v.x * m.m[0][2] + v.y * m.m[1][2] + v.z * m.m[2][2] + m.m[3][2]};
}

Vec3 TransformDirection(const Vec3& v, const Mat4& m)
{
	return {v.x * m.m[0][0] + v.y * m.m[1][0] + v.z * m.m[2][0],
	        v.x * m.m[0][1] + v.y * m.m[1][1] + v.z * m.m[2][1],
	        v.x * m.m[0][2] + v.y * m.m[1][2] + v.z * m.m[2][2]};
}

Quat operator*(const Quat& b, const Quat& a)
{
	return {b.w * a.x + b.x * a.w + b.y * a.z - b.z * a.y,
	        b.w * a.y - b.x * a.z + b.y * a.w + b.z * a.x,
	        b.w * a.z + b.x * a.y - b.y * a.x + b.z * a.w,
	        b.w * a.w - b.x * a.x - b.y * a.y - b.z * a.z};
}

Quat Normalize(const Quat& q)
{
	const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	if (length < 1e-12f)
	{
		return {};
	}
	const float s = 1.0f / length;
	return {q.x * s, q.y * s, q.z * s, q.w * s};
}

Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

Vec3 Rotate(const Vec3& v, const Quat& q)
{
	const Vec3 u{q.x, q.y, q.z};
	const Vec3 t = Cross(u, v) * 2.0f;
	return v + t * q.w + Cross(u, t);
}

Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

Quat Slerp(const Quat& a, const Quat& b, float t)
{
	float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	const float sign = dot < 0.0f ? -1.0f : 1.0f;
	dot *= sign;
	float wa = 1.0f - t;
	float wb = t;
	if (dot < 0.9995f)
	{
		const float angle = std::acos(dot);
		const float inv = 1.0f / std::sin(angle);
		wa = std::sin((1.0f - t) * angle) * inv;
		wb = std::sin(t * angle) * inv;
	}
	wb *= sign;
	return Normalize(
	    Quat{a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}

Quat FromAxisAngle(const Vec3& axis, float radians)
{
	const Vec3 n = Normalize(axis);
	const float s = std::sin(radians * 0.5f);
	return {n.x * s, n.y * s, n.z * s, std::cos(radians * 0.5f)};
}

Mat4 ComposeTransform(const Vec3& translation, const Quat& rotation, const Vec3& scale)
{
	const Vec3 x = Rotate({1, 0, 0}, rotation) * scale.x;
	const Vec3 y = Rotate({0, 1, 0}, rotation) * scale.y;
	const Vec3 z = Rotate({0, 0, 1}, rotation) * scale.z;
	Mat4 out;
	out.m = {{{x.x, x.y, x.z, 0},
	          {y.x, y.y, y.z, 0},
	          {z.x, z.y, z.z, 0},
	          {translation.x, translation.y, translation.z, 1}}};
	return out;
}

Transform Decompose(const Mat4& m)
{
	Vec3 x{m.m[0][0], m.m[0][1], m.m[0][2]};
	const Vec3 y{m.m[1][0], m.m[1][1], m.m[1][2]};
	const Vec3 z{m.m[2][0], m.m[2][1], m.m[2][2]};
	Transform out;
	out.translation = {m.m[3][0], m.m[3][1], m.m[3][2]};
	out.scale = {Length(x), Length(y), Length(z)};
	if (Dot(Cross(x, y), z) < 0.0f)
	{
		out.scale.x = -out.scale.x;
		x = x * -1.0f;
	}
	const Vec3 a = Normalize(x, {1, 0, 0});
	const Vec3 b = Normalize(y, {0, 1, 0});
	const Vec3 c = Normalize(z, {0, 0, 1});
	const float trace = a.x + b.y + c.z;
	Quat q;
	if (trace > 0.0f)
	{
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		q = {(b.z - c.y) / s, (c.x - a.z) / s, (a.y - b.x) / s, s / 4.0f};
	}
	else if (a.x > b.y && a.x > c.z)
	{
		const float s = std::sqrt(1.0f + a.x - b.y - c.z) * 2.0f;
		q = {s / 4.0f, (a.y + b.x) / s, (c.x + a.z) / s, (b.z - c.y) / s};
	}
	else if (b.y > c.z)
	{
		const float s = std::sqrt(1.0f + b.y - a.x - c.z) * 2.0f;
		q = {(a.y + b.x) / s, s / 4.0f, (b.z + c.y) / s, (c.x - a.z) / s};
	}
	else
	{
		const float s = std::sqrt(1.0f + c.z - a.x - b.y) * 2.0f;
		q = {(c.x + a.z) / s, (b.z + c.y) / s, s / 4.0f, (a.y - b.x) / s};
	}
	out.rotation = Normalize(q);
	return out;
}

Vec3 ToEulerXyz(const Quat& q)
{
	// 真上や真下を向くと桁落ちしやすいので、double で計算する。
	const double n = std::sqrt(double{q.x} * q.x + double{q.y} * q.y + double{q.z} * q.z +
	                           double{q.w} * q.w);
	if (n <= 0.0)
	{
		return {};
	}
	const double x = q.x / n;
	const double y = q.y / n;
	const double z = q.z / n;
	const double w = q.w / n;
	const double m00 = 1.0 - 2.0 * (y * y + z * z);
	const double m01 = 2.0 * (x * y + z * w);
	const double m02 = 2.0 * (x * z - y * w);
	const double cos_y = std::hypot(m00, m01);
	const auto angle = [](double a, double b) { return static_cast<float>(std::atan2(a, b)); };
	constexpr double kPole = 1e-6;
	if (cos_y < kPole)
	{
		const double m10 = 2.0 * (x * y - z * w);
		const double m11 = 1.0 - 2.0 * (x * x + z * z);
		return {0.0f, angle(-m02, cos_y), angle(-m10, m11)};
	}
	const double m12 = 2.0 * (y * z + x * w);
	const double m22 = 1.0 - 2.0 * (x * x + y * y);
	return {angle(m12, m22), angle(-m02, cos_y), angle(m01, m00)};
}

Vec3 EulerDegrees(const Quat& q)
{
	const Vec3 radians = ToEulerXyz(q);
	const auto degrees = [](float value)
	{
		constexpr float kRound = 1000.0f;
		// 足している 0 は、-0 を 0 にするため。
		return std::round(value * 180.0f / std::numbers::pi_v<float> * kRound) / kRound + 0.0f;
	};
	return {degrees(radians.x), degrees(radians.y), degrees(radians.z)};
}

Quat FromEulerDegrees(const Vec3& degrees)
{
	constexpr float kRadians = std::numbers::pi_v<float> / 180.0f;
	return FromAxisAngle({0, 0, 1}, degrees.z * kRadians) *
	       FromAxisAngle({0, 1, 0}, degrees.y * kRadians) *
	       FromAxisAngle({1, 0, 0}, degrees.x * kRadians);
}

Vec3 NearestEulerDegrees(const Vec3& degrees, const Vec3& reference)
{
	// value に 360 の倍数を足して、target にいちばん近くする。
	const auto wrap = [](float value, float target)
	{ return value + 360.0f * std::round((target - value) / 360.0f); };
	const auto closest = [&](const Vec3& v) -> Vec3
	{ return {wrap(v.x, reference.x), wrap(v.y, reference.y), wrap(v.z, reference.z)}; };
	const Vec3 first = closest(degrees);
	const Vec3 second = closest({degrees.x + 180.0f, 180.0f - degrees.y, degrees.z + 180.0f});
	const Vec3 a = first - reference;
	const Vec3 b = second - reference;
	return Dot(b, b) < Dot(a, a) ? second : first;
}

}  // namespace dxe
