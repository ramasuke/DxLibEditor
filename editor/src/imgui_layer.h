#pragma once

#include <filesystem>
#include <string>

#include "imgui.h"

struct ID3D11ShaderResourceView;

namespace dxe
{

// DX ライブラリのウィンドウと D3D11 デバイスの上で ImGui を動かす。
class ImGuiLayer
{
public:
	// DxLibRuntime を始めてから作る。settings_folder にパネルの並びを残す。
	explicit ImGuiLayer(const std::filesystem::path& settings_folder);
	~ImGuiLayer();
	ImGuiLayer(const ImGuiLayer&) = delete;
	ImGuiLayer& operator=(const ImGuiLayer&) = delete;

	// width と height は、画面のうち使う部分の大きさ。
	void BeginFrame(int width, int height);
	// 今の描画先 (裏の画面) に描く。
	void EndFrame();

	// DPI に合わせた倍率。
	float scale() const { return scale_; }
	void SetScale(float scale);

private:
	std::string ini_path_;
	float scale_ = 1.0f;
};

// DX ライブラリの画像や画面を ImGui で出すためのビュー。使い終わったら Release する。
ID3D11ShaderResourceView* CreateView(int graph_handle);
// ビューを、このフレームの描画が済んでから Release する。同じフレームの ImGui の描画で使った
// ビューをすぐに捨てると、GPU のドライバーの中で落ちる。
void ReleaseViewLater(ID3D11ShaderResourceView* view);

inline ImTextureID ToTextureId(ID3D11ShaderResourceView* view)
{
	return reinterpret_cast<ImTextureID>(view);
}

}  // namespace dxe
