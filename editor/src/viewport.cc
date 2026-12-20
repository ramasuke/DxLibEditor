#include "viewport.h"

#include <d3d11.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "DxLib.h"
#include "imgui_layer.h"

namespace dxe
{

namespace
{

constexpr float kFov = 45.0f * std::numbers::pi_v<float> / 180.0f;

VECTOR ToDx(const Vec3& v) { return {v.x, v.y, v.z}; }

float Longest(const Bounds& bounds)
{
	const Vec3 size = bounds.size();
	return std::max({size.x, size.y, size.z, 1e-3f});
}

void DrawGrid(const Bounds& bounds)
{
	// モデルの大きさに合わせて、1・10・100… のきりのよい間隔にする。
	const float step = std::pow(10.0f, std::floor(std::log10(Longest(bounds))));
	const int count = 20;
	const float half = step * count;
	const unsigned int thin = GetColor(58, 59, 63);
	const unsigned int thick = GetColor(86, 87, 93);
	for (int i = -count; i <= count; ++i)
	{
		if (i == 0)
		{
			continue;
		}
		const unsigned int color = i % 10 == 0 ? thick : thin;
		const float p = step * static_cast<float>(i);
		DrawLine3D(VGet(p, 0, -half), VGet(p, 0, half), color);
		DrawLine3D(VGet(-half, 0, p), VGet(half, 0, p), color);
	}
	DrawLine3D(VGet(-half, 0, 0), VGet(half, 0, 0), GetColor(190, 70, 70));
	DrawLine3D(VGet(0, 0, -half), VGet(0, 0, half), GetColor(70, 110, 200));
}

// 身長 160 の人がすっぽり入る箱。大きさの目安にする。
void DrawHumanBox(const Bounds& bounds)
{
	const float x = bounds.max.x + 40.0f;
	const VECTOR low = VGet(x, 0, -15);
	const VECTOR high = VGet(x + 45, 160, 15);
	const unsigned int color = GetColor(120, 200, 140);
	const float xs[2] = {low.x, high.x};
	const float ys[2] = {low.y, high.y};
	const float zs[2] = {low.z, high.z};
	for (int a = 0; a < 2; ++a)
	{
		for (int b = 0; b < 2; ++b)
		{
			DrawLine3D(VGet(xs[0], ys[a], zs[b]), VGet(xs[1], ys[a], zs[b]), color);
			DrawLine3D(VGet(xs[a], ys[0], zs[b]), VGet(xs[a], ys[1], zs[b]), color);
			DrawLine3D(VGet(xs[a], ys[b], zs[0]), VGet(xs[a], ys[b], zs[1]), color);
		}
	}
}

// hidden_node に付いているメッシュだけを隠す。
void ShowMeshes(int model, int hidden_node)
{
	for (int i = 0; i < MV1GetMeshNum(model); ++i)
	{
		MV1SetMeshVisible(model, i, TRUE);
	}
	for (int i = 0; hidden_node != kNone && i < MV1GetFrameMeshNum(model, hidden_node); ++i)
	{
		MV1SetMeshVisible(model, MV1GetFrameMesh(model, hidden_node, i), FALSE);
	}
}

void DrawSkeleton(int model, bool draw_all, int selected, float size)
{
	const unsigned int color = GetColor(120, 190, 255);
	const unsigned int highlight = GetColor(255, 170, 60);
	const int count = MV1GetFrameNum(model);
	for (int i = 0; i < count; ++i)
	{
		const VECTOR position = MV1GetFramePosition(model, i);
		const int parent = MV1GetFrameParent(model, i);
		if (parent >= 0 && (draw_all || parent == selected))
		{
			DrawLine3D(MV1GetFramePosition(model, parent), position,
			           parent == selected ? highlight : color);
		}
	}
	if (selected != kNone && selected < count)
	{
		const VECTOR p = MV1GetFramePosition(model, selected);
		DrawSphere3D(p, size * 0.008f, 8, highlight, highlight, TRUE);
		// 骨の向き。X が赤、Y が緑、Z が青。
		const MATRIX m = MV1GetFrameLocalWorldMatrix(model, selected);
		const unsigned int axes[3] = {GetColor(230, 80, 80), GetColor(110, 210, 90),
		                              GetColor(90, 130, 240)};
		for (int i = 0; i < 3; ++i)
		{
			const VECTOR axis = VNorm(VGet(m.m[i][0], m.m[i][1], m.m[i][2]));
			DrawLine3D(p, VAdd(p, VScale(axis, size * 0.06f)), axes[i]);
		}
	}
}

}  // namespace

Vec3 OrbitCamera::position() const
{
	const Vec3 back{std::sin(yaw) * std::cos(pitch), std::sin(pitch),
	                -std::cos(yaw) * std::cos(pitch)};
	return target + back * distance;
}

Projection OrbitCamera::MakeProjection(float width, float height) const
{
	return Projection(position(), target, kFov, width, height, orthographic);
}

void OrbitCamera::Rotate(float dx, float dy)
{
	constexpr float kSpeed = 0.008f;
	constexpr float kLimit = std::numbers::pi_v<float> / 2.0f - 0.01f;
	yaw -= dx * kSpeed;
	pitch = std::clamp(pitch + dy * kSpeed, -kLimit, kLimit);
}

void OrbitCamera::Pan(float dx, float dy, float view_height)
{
	const Vec3 forward = Normalize(target - position());
	const Vec3 right = Normalize(Cross({0, 1, 0}, forward));
	const Vec3 up = Cross(forward, right);
	const float scale = 2.0f * distance * std::tan(kFov / 2.0f) / std::max(view_height, 1.0f);
	target = target + right * (-dx * scale) + up * (dy * scale);
}

void OrbitCamera::Zoom(float steps)
{
	distance = std::clamp(distance * std::pow(0.87f, steps), 1e-3f, 1e7f);
}

void OrbitCamera::Frame(const Bounds& bounds)
{
	target = bounds.center();
	distance = std::max(Length(bounds.size()) / 2.0f / std::tan(kFov / 2.0f) * 1.15f, 1e-2f);
}

Viewport::~Viewport() { Release(); }

void Viewport::Release()
{
	if (view_ != nullptr)
	{
		view_->Release();
		view_ = nullptr;
	}
	for (int* screen : {&multisampled_, &resolved_})
	{
		if (*screen >= 0)
		{
			DxLib::DeleteGraph(*screen);
			*screen = -1;
		}
	}
}

void Viewport::Resize(int width, int height)
{
	Release();
	width_ = width;
	height_ = height;
	DxLib::SetCreateDrawValidGraphMultiSample(4, 0);
	multisampled_ = DxLib::MakeScreen(width, height, FALSE);
	DxLib::SetCreateDrawValidGraphMultiSample(0, 0);
	resolved_ = DxLib::MakeScreen(width, height, FALSE);
	if (resolved_ >= 0)
	{
		view_ = CreateView(resolved_);
	}
}

ID3D11ShaderResourceView* Viewport::Draw(int width, int height, const Scene& scene)
{
	if (width != width_ || height != height_ || view_ == nullptr)
	{
		Resize(width, height);
	}
	const int screen = multisampled_ >= 0 ? multisampled_ : resolved_;
	if (view_ == nullptr || SetDrawScreen(screen) < 0)
	{
		return nullptr;
	}
	SetBackgroundColor(38, 39, 42);
	ClearDrawScreen();

	const Settings& settings = *scene.settings;
	const Vec3 eye = camera_.position();
	const float size = Longest(scene.bounds);
	if (camera_.orthographic)
	{
		SetupCamera_Ortho(2.0f * camera_.distance * std::tan(kFov / 2.0f));
	}
	else
	{
		SetupCamera_Perspective(kFov);
	}
	SetCameraNearFar(std::max(camera_.distance * 0.01f, 1e-3f),
	                 camera_.distance * 10.0f + size * 60.0f);
	SetCameraPositionAndTargetAndUpVec(ToDx(eye), ToDx(camera_.target), VGet(0, 1, 0));
	// 下の斜めの向きは、DX ライブラリの初期のライトと同じ。
	const VECTOR light = settings.light_from_camera ? VNorm(VSub(ToDx(camera_.target), ToDx(eye)))
	                                                : VGet(0.577f, -0.577f, 0.577f);
	ChangeLightTypeDir(light);

	SetUseZBuffer3D(TRUE);
	SetWriteZBuffer3D(TRUE);
	if (settings.show_grid)
	{
		DrawGrid(scene.bounds);
	}
	if (settings.show_human_scale)
	{
		DrawHumanBox(scene.bounds);
	}
	if (scene.model >= 0 && scene.show_model)
	{
		ShowMeshes(scene.model, scene.hidden_node);
		MV1SetWireFrameDrawFlag(scene.model, settings.show_wireframe);
		MV1DrawModel(scene.model);
	}
	if (scene.draw_more)
	{
		scene.draw_more();
	}
	if (scene.model >= 0 && scene.show_model)
	{
		SetUseZBuffer3D(FALSE);
		DrawSkeleton(scene.model, settings.show_skeleton, scene.selected_node, size);
	}
	SetUseZBuffer3D(FALSE);
	SetWriteZBuffer3D(FALSE);

	if (screen != resolved_)
	{
		SetDrawScreen(resolved_);
		SetDrawBlendMode(DX_BLENDMODE_NOBLEND, 0);
		DrawGraph(0, 0, multisampled_, FALSE);
	}
	RenderVertex();
	SetBackgroundColor(0, 0, 0);
	SetDrawScreen(DX_SCREEN_BACK);
	return view_;
}

}  // namespace dxe
