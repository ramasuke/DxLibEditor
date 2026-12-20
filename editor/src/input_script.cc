#include "input_script.h"

#include <format>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "DxLib.h"
#include "app.h"
#include "dxe/text.h"
#include "imgui.h"

namespace dxe
{

namespace
{

// 配置が決まるまで、何もせずに描く回数。
constexpr int kWarmUpFrames = 4;
constexpr int kDragSteps = 6;

std::optional<ImGuiKey> FindKey(std::string_view name)
{
	constexpr std::pair<std::string_view, ImGuiKey> kMods[] = {
	    {"Ctrl", ImGuiMod_Ctrl}, {"Shift", ImGuiMod_Shift}, {"Alt", ImGuiMod_Alt}};
	for (const auto& [mod, key] : kMods)
	{
		if (mod == name)
		{
			return key;
		}
	}
	for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
	{
		if (name == ImGui::GetKeyName(static_cast<ImGuiKey>(key)))
		{
			return static_cast<ImGuiKey>(key);
		}
	}
	return std::nullopt;
}

Result<void> SaveScreen(const std::filesystem::path& path)
{
	int width = 0;
	int height = 0;
	GetWindowSize(&width, &height);
	if (SaveDrawScreenToPNG(0, 0, width, height, path.c_str()) != 0)
	{
		return Error("画面を保存できません: " + PathToUtf8(path));
	}
	return {};
}

}  // namespace

Result<InputScript> InputScript::Load(const std::filesystem::path& path)
{
	std::ifstream file(path);
	if (!file)
	{
		return Error("スクリプトを開けません: " + PathToUtf8(path));
	}
	InputScript script;
	const auto add = [&script](std::function<void()> before)
	{ script.steps_.push_back({std::move(before), {}}); };
	const auto move = [&add](float x, float y)
	{ add([x, y] { ImGui::GetIO().AddMousePosEvent(x, y); }); };
	const auto button = [&add](int index, bool down)
	{ add([index, down] { ImGui::GetIO().AddMouseButtonEvent(index, down); }); };

	std::string line;
	for (int number = 1; std::getline(file, line); ++number)
	{
		std::istringstream in(line.substr(0, line.find('#')));
		std::string command;
		if (!(in >> command))
		{
			continue;
		}
		const auto fail = [&](const char* reason)
		{ return Error(std::format("{} 行目: {}", number, reason)); };
		float x = 0;
		float y = 0;
		int index = 0;
		std::string word;
		if (command == "move" || command == "click" || command == "drag")
		{
			if (!(in >> x >> y))
			{
				return fail("座標がありません");
			}
			move(x, y);
			float to_x = x;
			float to_y = y;
			if (command == "drag" && !(in >> to_x >> to_y))
			{
				return fail("動かす先がありません");
			}
			if (command == "move")
			{
				continue;
			}
			in >> index;
			button(index, true);
			for (int i = 1; command == "drag" && i <= kDragSteps; ++i)
			{
				const float t = static_cast<float>(i) / kDragSteps;
				move(x + (to_x - x) * t, y + (to_y - y) * t);
			}
			button(index, false);
		}
		else if (command == "down" || command == "up")
		{
			in >> index;
			button(index, command == "down");
		}
		else if (command == "wheel")
		{
			in >> y;
			add([y] { ImGui::GetIO().AddMouseWheelEvent(0.0f, y); });
		}
		else if (command == "key" || command == "hold" || command == "release")
		{
			in >> word;
			std::vector<ImGuiKey> keys;
			std::istringstream names(word);
			for (std::string name; std::getline(names, name, '+');)
			{
				const auto key = FindKey(name);
				if (!key)
				{
					return fail("知らないキーです");
				}
				keys.push_back(*key);
			}
			const auto press = [&add, keys](bool down)
			{
				add(
				    [keys, down]
				    {
					    for (const ImGuiKey key : keys)
					    {
						    ImGui::GetIO().AddKeyEvent(key, down);
					    }
				    });
			};
			if (command != "release")
			{
				press(true);
			}
			if (command != "hold")
			{
				press(false);
			}
		}
		else if (command == "type")
		{
			in >> word;
			add([word] { ImGui::GetIO().AddInputCharactersUTF8(word.c_str()); });
		}
		else if (command == "wait")
		{
			in >> index;
			script.steps_.resize(script.steps_.size() + static_cast<std::size_t>(index));
		}
		else if (command == "shot" || command == "save")
		{
			in >> word;
			const std::filesystem::path target = path.parent_path() / Utf8ToPath(word);
			const bool shot = command == "shot";
			// 直前の操作の結果が写るように、1 回描いてから。
			script.steps_.push_back({});
			script.steps_.push_back({{},
			                         [target, shot](App& app) -> Result<void>
			                         {
				                         if (shot)
				                         {
					                         return SaveScreen(target);
				                         }
				                         return app.SaveProject(target);
			                         }});
		}
		else if (command == "motion")
		{
			// ファイルを選ぶ窓は動かせないので、選んだあとから始める。
			in >> word;
			const std::filesystem::path source = path.parent_path() / Utf8ToPath(word);
			script.steps_.push_back({{},
			                         [source](App& app) -> Result<void>
			                         {
				                         app.ImportMotionFrom(source);
				                         return {};
			                         }});
		}
		else
		{
			return fail("知らない命令です");
		}
	}
	return script;
}

Result<void> InputScript::Run(App& app) const
{
	for (int i = 0; i < kWarmUpFrames && ProcessMessage() == 0; ++i)
	{
		app.Update();
		ScreenFlip();
	}
	for (const Step& step : steps_)
	{
		if (ProcessMessage() != 0)
		{
			break;
		}
		if (step.before)
		{
			step.before();
		}
		app.Update();
		if (step.after)
		{
			const auto result = step.after(app);
			if (!result)
			{
				return result;
			}
		}
		ScreenFlip();
	}
	return {};
}

}  // namespace dxe
