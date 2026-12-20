#include <Windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "DxLib.h"
#include "app.h"
#include "dxe/dxlib_runtime.h"
#include "dxe/text.h"
#include "input_script.h"
#include "platform.h"

namespace
{

constexpr int kWidth = 1600;
constexpr int kHeight = 900;

// DxLibEditor [--recipe <直しのファイル>] [--source-scale <倍率>] [モデル]
//
// --recipe は、モデルの隣ではなく、そのファイルを直しにする。--source-scale は、元のモデルの
// 単位を変える (どちらも Blender のアドオンが使う。Session::Open を参照)。
// 開発用: --screenshot <PNG> を付けると、ウィンドウを出さずに描いて、画面を保存して終わる。
// --script <ファイル> なら、書いてある操作をする (input_script.h)。
// --clip <番号>・--time <フレーム>・--material <番号>・--panel <名前> で、写すものを選ぶ。
struct Options
{
	std::filesystem::path model;
	std::filesystem::path recipe;
	float source_scale = 1.0f;
	std::filesystem::path screenshot;
	std::filesystem::path script;
	int clip = -1;
	float time = 0.0f;
	int material = 0;
	std::string panel;
	// 撮影用。0 から 3 なら、その編集モードに入る。
	int tool = -1;
	bool create = false;
};

Options ParseOptions()
{
	Options options;
	int count = 0;
	wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
	for (int i = 1; i < count; ++i)
	{
		const std::wstring arg = args[i];
		const std::wstring next = i + 1 < count ? args[i + 1] : L"";
		if (arg == L"--screenshot")
		{
			options.screenshot = std::filesystem::absolute(next);
		}
		else if (arg == L"--recipe")
		{
			options.recipe = std::filesystem::absolute(next);
		}
		else if (arg == L"--source-scale")
		{
			const float scale = static_cast<float>(_wtof(next.c_str()));
			options.source_scale = scale > 0.0f ? scale : 1.0f;
		}
		else if (arg == L"--script")
		{
			options.script = std::filesystem::absolute(next);
		}
		else if (arg == L"--clip")
		{
			options.clip = _wtoi(next.c_str());
		}
		else if (arg == L"--time")
		{
			options.time = static_cast<float>(_wtof(next.c_str()));
		}
		else if (arg == L"--material")
		{
			options.material = _wtoi(next.c_str());
		}
		else if (arg == L"--tool")
		{
			options.tool = _wtoi(next.c_str());
		}
		else if (arg == L"--new")
		{
			options.create = true;
			continue;
		}
		else if (arg == L"--panel")
		{
			options.panel = dxe::WideToUtf8(next);
		}
		else
		{
			options.model = arg;
			continue;
		}
		++i;
	}
	LocalFree(args);
	return options;
}

int RunHidden(Options options)
{
	// 配置が決まって、画像が出そろうまで何回か描く。
	constexpr int kFrames = 8;
	dxe::App app{{}};
	if (!options.model.empty())
	{
		app.Open(options.model, options.recipe, options.source_scale);
	}
	if (options.clip >= 0)
	{
		app.Play(options.clip, options.time, false);
	}
	if (options.create)
	{
		app.NewProject();
	}
	if (options.tool >= 0 && options.tool <= 3)
	{
		app.EditFirstMesh(static_cast<dxe::MeshTool>(options.tool));
	}
	app.SelectMaterial(options.material);
	if (!options.script.empty())
	{
		const auto script = dxe::InputScript::Load(options.script);
		const auto done = script ? script->Run(app) : dxe::Result<void>(dxe::Error(script.error()));
		if (!done)
		{
			OutputDebugStringW(dxe::Utf8ToWide(done.error() + "\n").c_str());
			std::ofstream(options.script.replace_extension(".log")) << done.error() << '\n';
		}
		return done ? 0 : 1;
	}
	for (int i = 0; i < kFrames && ProcessMessage() == 0; ++i)
	{
		app.Update();
		if (!options.panel.empty())
		{
			ImGui::SetWindowFocus(options.panel.c_str());
		}
		if (i + 1 < kFrames)
		{
			ScreenFlip();
		}
	}
	int width = 0;
	int height = 0;
	GetWindowSize(&width, &height);
	return SaveDrawScreenToPNG(0, 0, width, height, options.screenshot.c_str()) == 0 ? 0 : 1;
}

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)
{
	const Options options = ParseOptions();
	const bool visible = options.screenshot.empty() && options.script.empty();
	const auto runtime = dxe::DxLibRuntime::StartWindow(L"DxLibEditor", kWidth, kHeight, visible);
	if (!runtime)
	{
		if (visible)
		{
			MessageBoxW(nullptr, dxe::Utf8ToWide(runtime.error()).c_str(), L"DxLibEditor",
			            MB_ICONERROR);
		}
		return 1;
	}
	if (!visible)
	{
		return RunHidden(options);
	}
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		return 1;
	}
	dxe::App app(dxe::SettingsFolder());
	if (!options.model.empty())
	{
		app.Open(options.model, options.recipe, options.source_scale);
	}
	while (ProcessMessage() == 0 && app.Update())
	{
		ScreenFlip();
	}
	CoUninitialize();
	return 0;
}
