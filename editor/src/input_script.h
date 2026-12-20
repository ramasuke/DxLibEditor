#pragma once

#include <filesystem>
#include <functional>
#include <vector>

#include "dxe/result.h"

namespace dxe
{

class App;

// 開発用。マウスとキーの操作を書いたファイルを、ウィンドウを出さずに動かす。
//
// 1 行に 1 つ。座標は画面の左上から。# から後ろは読まない。
//   move X Y / click X Y [ボタン] / drag X Y X Y [ボタン] / wheel 量
//   down [ボタン] / up [ボタン]      ボタンは 0:左 1:右 2:中
//   key Ctrl+Shift+D / hold Shift / release Shift / type 文字
//   wait フレーム数 / shot 画像.png / save モデル.dxe
class InputScript
{
public:
	// 相対パスは、スクリプトのある所から。
	static Result<InputScript> Load(const std::filesystem::path& path);
	// 終わりまで動かす。
	Result<void> Run(App& app) const;

private:
	// 1 フレームにすること。before は描く前、after は描いたあと。
	struct Step
	{
		std::function<void()> before;
		std::function<Result<void>(App&)> after;
	};
	std::vector<Step> steps_;
};

}  // namespace dxe
