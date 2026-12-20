#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace dxe
{

// 文字列はどこでも UTF-8 で持ち、Windows や DX ライブラリに渡すときだけ直す。
std::wstring Utf8ToWide(std::string_view text);
std::string WideToUtf8(std::wstring_view text);

std::filesystem::path Utf8ToPath(std::string_view text);
std::string PathToUtf8(const std::filesystem::path& path);

// 英字だけを小文字にする。
std::string ToLowerAscii(std::string_view text);

}  // namespace dxe
