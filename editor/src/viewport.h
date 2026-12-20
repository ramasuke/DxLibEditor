#pragma once

#include <functional>

#include "dxe/math.h"
#include "dxe/model_document.h"
#include "settings.h"
#include "view_math.h"

struct ID3D11ShaderResourceView;

namespace dxe
{

// モデルのまわりを回るカメラ。
struct OrbitCamera
{
	Vec3 target;
	float distance = 300.0f;
	// ラジアン。yaw が 0 のとき、モデルを正面 (-Z 側) から見る。
	float yaw = 0.5f;
	float pitch = 0.3f;
	// 遠くのものが小さくならない、平行投影。
	bool orthographic = false;

	Vec3 position() const;
	Projection MakeProjection(float width, float height) const;
	// 画面の上での動き (ピクセル) で回す・ずらす・近づく。
	void Rotate(float dx, float dy);
	void Pan(float dx, float dy, float view_height);
	void Zoom(float steps);
	void Frame(const Bounds& bounds);
};

// モデルを別の画面に描いて、ImGui に渡す。
class Viewport
{
public:
	Viewport() = default;
	~Viewport();
	Viewport(const Viewport&) = delete;
	Viewport& operator=(const Viewport&) = delete;

	struct Scene
	{
		// 無ければ -1。
		int model = -1;
		// モデルの大きさ。格子の間隔とカメラの見える範囲を決める。
		Bounds bounds;
		// 目立たせる骨。無ければ kNone。
		int selected_node = kNone;
		const Settings* settings = nullptr;
		// 描かないノード。形の編集で、代わりのメッシュを描いているもの。
		int hidden_node = kNone;
		bool show_model = true;
		// モデルのあとに描くもの。
		std::function<void()> draw_more;
	};

	// 描いた絵を返す。大きさが変わったら画面を作り直す。描けなければ null。
	ID3D11ShaderResourceView* Draw(int width, int height, const Scene& scene);

	OrbitCamera& camera() { return camera_; }
	const OrbitCamera& camera() const { return camera_; }

private:
	void Resize(int width, int height);
	void Release();

	OrbitCamera camera_;
	int width_ = 0;
	int height_ = 0;
	// 縁をなめらかに描く画面と、それを写す画面。
	int multisampled_ = -1;
	int resolved_ = -1;
	ID3D11ShaderResourceView* view_ = nullptr;
};

}  // namespace dxe
