#pragma once

#include <optional>
#include <string>
#include <utility>

namespace dxe
{

struct Error
{
	std::string message;
};

// 値か、失敗した理由 (UTF-8 の文) のどちらかを持つ。
template <class T>
class [[nodiscard]] Result
{
public:
	Result(T value) : value_(std::move(value)) {}
	Result(Error error) : error_(std::move(error)) {}

	explicit operator bool() const { return value_.has_value(); }
	T& operator*() { return *value_; }
	const T& operator*() const { return *value_; }
	T* operator->() { return &*value_; }
	const T* operator->() const { return &*value_; }
	const std::string& error() const { return error_.message; }

private:
	std::optional<T> value_;
	Error error_;
};

template <>
class [[nodiscard]] Result<void>
{
public:
	Result() = default;
	Result(Error error) : error_(std::move(error)) {}

	explicit operator bool() const { return !error_.has_value(); }
	std::string error() const { return error_ ? error_->message : std::string(); }

private:
	std::optional<Error> error_;
};

}  // namespace dxe
