#include "dxe/text.h"

#include <windows.h>

namespace dxe
{

std::wstring Utf8ToWide(std::string_view text)
{
	if (text.empty())
	{
		return {};
	}
	const int size = static_cast<int>(text.size());
	std::wstring out(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()));
	return out;
}

std::string WideToUtf8(std::wstring_view text)
{
	if (text.empty())
	{
		return {};
	}
	const int size = static_cast<int>(text.size());
	std::string out(
	    WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()),
	                    nullptr, nullptr);
	return out;
}

std::filesystem::path Utf8ToPath(std::string_view text)
{
	return std::filesystem::path(Utf8ToWide(text));
}

std::string PathToUtf8(const std::filesystem::path& path) { return WideToUtf8(path.native()); }

std::string ToLowerAscii(std::string_view text)
{
	std::string out(text);
	for (char& c : out)
	{
		if (c >= 'A' && c <= 'Z')
		{
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return out;
}

}  // namespace dxe
