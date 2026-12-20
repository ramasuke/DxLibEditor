#include "platform.h"

#include <ShObjIdl.h>
#include <ShlObj.h>
#include <Windows.h>
#include <wrl/client.h>

#include "DxLib.h"

namespace dxe
{

namespace
{

using Microsoft::WRL::ComPtr;

std::optional<std::filesystem::path> Ask(const CLSID& kind,
                                         FILEOPENDIALOGOPTIONS extra,
                                         const std::vector<FileFilter>& filters,
                                         const std::filesystem::path& directory,
                                         const std::wstring& name)
{
	ComPtr<IFileDialog> dialog;
	if (FAILED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
	{
		return std::nullopt;
	}
	FILEOPENDIALOGOPTIONS options = 0;
	dialog->GetOptions(&options);
	dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | extra);
	if (!filters.empty())
	{
		std::vector<COMDLG_FILTERSPEC> specs;
		for (const FileFilter& filter : filters)
		{
			specs.push_back({filter.name, filter.pattern});
		}
		dialog->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
	}
	ComPtr<IShellItem> folder;
	if (!directory.empty() &&
	    SUCCEEDED(SHCreateItemFromParsingName(directory.c_str(), nullptr, IID_PPV_ARGS(&folder))))
	{
		dialog->SetFolder(folder.Get());
	}
	if (!name.empty())
	{
		dialog->SetFileName(name.c_str());
		dialog->SetDefaultExtension(L"mv1");
	}
	ComPtr<IShellItem> result;
	PWSTR path = nullptr;
	if (FAILED(dialog->Show(DxLib::GetMainWindowHandle())) || FAILED(dialog->GetResult(&result)) ||
	    FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &path)))
	{
		return std::nullopt;
	}
	std::filesystem::path out = path;
	CoTaskMemFree(path);
	return out;
}

}  // namespace

std::optional<std::filesystem::path> AskOpenFile(const std::vector<FileFilter>& filters,
                                                 const std::filesystem::path& directory)
{
	return Ask(CLSID_FileOpenDialog, FOS_FILEMUSTEXIST, filters, directory, L"");
}

std::optional<std::filesystem::path> AskSaveFile(const std::vector<FileFilter>& filters,
                                                 const std::filesystem::path& initial)
{
	return Ask(CLSID_FileSaveDialog, FOS_OVERWRITEPROMPT, filters, initial.parent_path(),
	           initial.filename().wstring());
}

std::optional<std::filesystem::path> AskFolder(const std::filesystem::path& directory)
{
	return Ask(CLSID_FileOpenDialog, FOS_PICKFOLDERS, {}, directory, L"");
}

void ShowInExplorer(const std::filesystem::path& path)
{
	PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str());
	if (item != nullptr)
	{
		SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
		ILFree(item);
	}
}

std::filesystem::path SettingsFolder()
{
	PWSTR roaming = nullptr;
	std::filesystem::path folder;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)))
	{
		folder = std::filesystem::path(roaming) / L"DxLibEditor";
		std::error_code error;
		std::filesystem::create_directories(folder, error);
	}
	CoTaskMemFree(roaming);
	return folder;
}

}  // namespace dxe
