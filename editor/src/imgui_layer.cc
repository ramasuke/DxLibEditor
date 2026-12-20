#include "imgui_layer.h"

#include <d3d11.h>

#include <string>
#include <vector>

#include "DxLib.h"
#include "dxe/text.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND window,
                                                             UINT message,
                                                             WPARAM wparam,
                                                             LPARAM lparam);

namespace dxe
{

namespace
{

constexpr float kFontSize = 17.0f;

LRESULT CALLBACK HookWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	return ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam);
}

ID3D11Device* Device()
{
	return static_cast<ID3D11Device*>(const_cast<void*>(DxLib::GetUseDirect3D11Device()));
}

ID3D11DeviceContext* Context()
{
	return static_cast<ID3D11DeviceContext*>(
	    const_cast<void*>(DxLib::GetUseDirect3D11DeviceContext()));
}

void LoadFont()
{
	wchar_t windows[MAX_PATH] = {};
	GetWindowsDirectoryW(windows, MAX_PATH);
	const std::filesystem::path fonts = std::filesystem::path(windows) / L"Fonts";
	std::error_code error;
	// どれも Windows に入っている、日本語の読みやすいフォント。
	for (const wchar_t* name : {L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"})
	{
		if (std::filesystem::exists(fonts / name, error) &&
		    ImGui::GetIO().Fonts->AddFontFromFileTTF(PathToUtf8(fonts / name).c_str()) != nullptr)
		{
			return;
		}
	}
	ImGui::GetIO().Fonts->AddFontDefault();
}

ImVec4 Gray(float value, float alpha = 1.0f) { return {value, value, value * 1.06f, alpha}; }

void SetColors(ImGuiStyle& style)
{
	ImGui::StyleColorsDark(&style);
	const ImVec4 accent(0.93f, 0.47f, 0.20f, 1.0f);
	const auto tint = [&accent](float alpha)
	{ return ImVec4(accent.x, accent.y, accent.z, alpha); };
	ImVec4* colors = style.Colors;
	colors[ImGuiCol_Text] = Gray(0.90f);
	colors[ImGuiCol_TextDisabled] = Gray(0.55f);
	colors[ImGuiCol_WindowBg] = Gray(0.135f);
	colors[ImGuiCol_PopupBg] = Gray(0.115f);
	colors[ImGuiCol_Border] = Gray(0.23f);
	colors[ImGuiCol_FrameBg] = Gray(0.20f);
	colors[ImGuiCol_FrameBgHovered] = Gray(0.26f);
	colors[ImGuiCol_FrameBgActive] = Gray(0.30f);
	colors[ImGuiCol_TitleBg] = Gray(0.095f);
	colors[ImGuiCol_TitleBgActive] = Gray(0.095f);
	colors[ImGuiCol_MenuBarBg] = Gray(0.105f);
	colors[ImGuiCol_CheckMark] = accent;
	colors[ImGuiCol_CheckboxSelectedBg] = Gray(0.26f);
	colors[ImGuiCol_SliderGrab] = tint(0.85f);
	colors[ImGuiCol_SliderGrabActive] = accent;
	colors[ImGuiCol_Button] = Gray(0.25f);
	colors[ImGuiCol_ButtonHovered] = Gray(0.32f);
	colors[ImGuiCol_ButtonActive] = tint(0.70f);
	colors[ImGuiCol_Header] = tint(0.28f);
	colors[ImGuiCol_HeaderHovered] = tint(0.20f);
	colors[ImGuiCol_HeaderActive] = tint(0.40f);
	colors[ImGuiCol_Separator] = Gray(0.22f);
	colors[ImGuiCol_Tab] = Gray(0.115f);
	colors[ImGuiCol_TabHovered] = Gray(0.24f);
	colors[ImGuiCol_TabSelected] = Gray(0.20f);
	colors[ImGuiCol_TabSelectedOverline] = accent;
	colors[ImGuiCol_TabDimmed] = Gray(0.115f);
	colors[ImGuiCol_TabDimmedSelected] = Gray(0.17f);
	colors[ImGuiCol_TabDimmedSelectedOverline] = tint(0.0f);
	colors[ImGuiCol_DockingPreview] = tint(0.5f);
	colors[ImGuiCol_DockingEmptyBg] = Gray(0.08f);
	colors[ImGuiCol_PlotHistogram] = accent;
	colors[ImGuiCol_NavCursor] = tint(0.8f);
	colors[ImGuiCol_TextSelectedBg] = tint(0.4f);
}

std::vector<ID3D11ShaderResourceView*>& RetiredViews()
{
	static std::vector<ID3D11ShaderResourceView*> views;
	return views;
}

void ReleaseRetiredViews()
{
	for (ID3D11ShaderResourceView* view : RetiredViews())
	{
		view->Release();
	}
	RetiredViews().clear();
}

}  // namespace

ImGuiLayer::ImGuiLayer(const std::filesystem::path& settings_folder)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.ConfigWindowsMoveFromTitleBarOnly = true;
	if (settings_folder.empty())
	{
		io.IniFilename = nullptr;
	}
	else
	{
		ini_path_ = PathToUtf8(settings_folder / L"layout.ini");
		io.IniFilename = ini_path_.c_str();
	}
	LoadFont();
	const HWND window = DxLib::GetMainWindowHandle();
	ImGui_ImplWin32_Init(window);
	ImGui_ImplDX11_Init(Device(), Context());
	DxLib::SetHookWinProc(HookWindowProc);
	SetScale(ImGui_ImplWin32_GetDpiScaleForHwnd(window));
}

ImGuiLayer::~ImGuiLayer()
{
	ReleaseRetiredViews();
	DxLib::SetHookWinProc(nullptr);
	ImGui_ImplDX11_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
}

void ImGuiLayer::SetScale(float scale)
{
	scale_ = scale;
	ImGuiStyle style;
	SetColors(style);
	style.WindowPadding = {10, 10};
	style.FramePadding = {8, 5};
	style.ItemSpacing = {8, 7};
	style.ItemInnerSpacing = {6, 5};
	style.IndentSpacing = 16;
	style.ScrollbarSize = 13;
	style.WindowBorderSize = 1;
	style.WindowMenuButtonPosition = ImGuiDir_None;
	style.FrameRounding = 4;
	style.PopupRounding = 5;
	style.GrabRounding = 4;
	style.TabRounding = 4;
	style.ScrollbarRounding = 6;
	style.ScaleAllSizes(scale);
	style.FontSizeBase = kFontSize;
	style.FontScaleDpi = scale;
	ImGui::GetStyle() = style;
}

void ImGuiLayer::BeginFrame(int width, int height)
{
	ImGui_ImplDX11_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGui::GetIO().DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
	ImGui::NewFrame();
	// Tab はモードの出入りに使うので、入力欄を順に移る動きにはしない。
	ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
}

void ImGuiLayer::EndFrame()
{
	ImGui::PopItemFlag();
	ImGui::Render();
	// DX ライブラリがためている描画を先に済ませる。
	DxLib::RenderVertex();
	auto* view = static_cast<ID3D11RenderTargetView*>(
	    const_cast<void*>(DxLib::GetUseDirect3D11BackBufferRenderTargetView()));
	Context()->OMSetRenderTargets(1, &view, nullptr);
	ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
	DxLib::RefreshDxLibDirect3DSetting();
	ReleaseRetiredViews();
}

void ReleaseViewLater(ID3D11ShaderResourceView* view)
{
	if (view != nullptr)
	{
		RetiredViews().push_back(view);
	}
}

ID3D11ShaderResourceView* CreateView(int graph_handle)
{
	auto* texture = static_cast<ID3D11Texture2D*>(
	    const_cast<void*>(DxLib::GetGraphID3D11Texture2D(graph_handle)));
	ID3D11ShaderResourceView* view = nullptr;
	if (texture != nullptr)
	{
		Device()->CreateShaderResourceView(texture, nullptr, &view);
	}
	return view;
}

}  // namespace dxe
