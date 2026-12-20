#include "dxe/dxlib_runtime.h"

#include <algorithm>
#include <utility>

#include "DxLib.h"

namespace dxe
{

namespace
{

// 実行ファイルに入れるアイコンの番号。無ければ DX ライブラリのアイコンになる。
constexpr int kIconResourceId = 101;

void SetCommonOptions()
{
	DxLib::SetOutApplicationLogValidFlag(FALSE);
	DxLib::ChangeWindowMode(TRUE);
	DxLib::SetUseDirect3DVersion(DX_DIRECT3D_11);
	DxLib::SetAlwaysRunFlag(TRUE);
	// 同じ場所で 2 つ動かせるようにする。
	DxLib::SetDoubleStartValidFlag(TRUE);
}

}  // namespace

Result<DxLibRuntime> DxLibRuntime::StartHidden()
{
	SetCommonOptions();
	DxLib::SetWindowVisibleFlag(FALSE);
	// 描かなくても Direct3D は要る。DX ライブラリは、無いとモデルの機能を止める。
	DxLib::SetGraphMode(640, 480, 32);
	DxLib::SetWaitVSyncFlag(FALSE);
	if (DxLib::DxLib_Init() == -1)
	{
		return Error{"DX ライブラリを初期化できませんでした"};
	}
	return DxLibRuntime(true);
}

Result<DxLibRuntime> DxLibRuntime::StartWindow(const wchar_t* title,
                                               int width,
                                               int height,
                                               bool visible)
{
	SIZE screen{width, height};
	EnumDisplayMonitors(
	    nullptr, nullptr,
	    [](HMONITOR, HDC, LPRECT rect, LPARAM out) -> BOOL
	    {
		    SIZE& largest = *reinterpret_cast<SIZE*>(out);
		    largest.cx = std::max(largest.cx, rect->right - rect->left);
		    largest.cy = std::max(largest.cy, rect->bottom - rect->top);
		    return TRUE;
	    },
	    reinterpret_cast<LPARAM>(&screen));

	SetCommonOptions();
	DxLib::SetMainWindowText(title);
	DxLib::SetWindowIconID(kIconResourceId);
	DxLib::SetWindowVisibleFlag(visible);
	DxLib::SetGraphMode(screen.cx, screen.cy, 32);
	DxLib::SetWindowSizeChangeEnableFlag(TRUE, FALSE);
	DxLib::SetWindowSize(width, height);
	DxLib::SetWindowUserCloseEnableFlag(FALSE);
	DxLib::SetDragFileValidFlag(TRUE);
	DxLib::SetUseIMEFlag(TRUE);
	if (DxLib::DxLib_Init() == -1)
	{
		return Error{"DX ライブラリを初期化できませんでした"};
	}
	// Direct3D 11 が使えないと、DX ライブラリは Direct3D 9 に切り替えて続ける。
	// 画面は 11 で描くので始められない。
	if (DxLib::GetUseDirect3DVersion() != DX_DIRECT3D_11)
	{
		DxLib::DxLib_End();
		return Error{
		    "Direct3D 11 "
		    "を使えませんでした。グラフィックスのドライバーを確かめてください"};
	}
	// 大きさを変えられるようにしても、最大化のボタンは使えないままなので足す。
	const HWND window = DxLib::GetMainWindowHandle();
	SetWindowLongPtrW(window, GWL_STYLE, GetWindowLongPtrW(window, GWL_STYLE) | WS_MAXIMIZEBOX);
	DxLib::SetDrawScreen(DX_SCREEN_BACK);
	return DxLibRuntime(true);
}

DxLibRuntime::DxLibRuntime(DxLibRuntime&& other) noexcept
    : active_(std::exchange(other.active_, false))
{
}

DxLibRuntime& DxLibRuntime::operator=(DxLibRuntime&& other) noexcept
{
	std::swap(active_, other.active_);
	return *this;
}

DxLibRuntime::~DxLibRuntime()
{
	if (active_)
	{
		DxLib::DxLib_End();
	}
}

}  // namespace dxe
