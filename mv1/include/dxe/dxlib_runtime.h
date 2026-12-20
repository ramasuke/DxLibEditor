#pragma once

#include "dxe/result.h"

namespace dxe
{

// DX ライブラリの初期化と後始末。プロセスに 1 つだけ作る。
class DxLibRuntime
{
public:
	// ウィンドウを出さずに始める (コマンドとテスト用)。
	static Result<DxLibRuntime> StartHidden();
	// width x height のウィンドウで始める。大きさは後から変えられる。
	// 裏の画面は一番大きいモニターに合わせて作り、左上から、ウィンドウの大きさの分だけを見せる。
	static Result<DxLibRuntime> StartWindow(const wchar_t* title,
	                                        int width,
	                                        int height,
	                                        bool visible);

	DxLibRuntime(DxLibRuntime&& other) noexcept;
	DxLibRuntime& operator=(DxLibRuntime&& other) noexcept;
	~DxLibRuntime();

private:
	explicit DxLibRuntime(bool active) : active_(active) {}

	bool active_ = false;
};

}  // namespace dxe
