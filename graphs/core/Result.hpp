#pragma once

#include <expected>

static_assert(__cpp_lib_expected >= 202202L);

enum class ErrorCode {
    InvalidArgument,
    OutOfRange,
    NotFound,
    Empty,
    InvalidTopology,
    InvalidState,
    Overflow,
    Allocation,
    Io
};
struct Error {
    ErrorCode code;
    const char* message;
};

template <class T> using Result = std::expected<T, Error>;
using Status = Result<void>;

[[nodiscard]] inline auto Fail(ErrorCode code, const char* message) {
    return std::unexpected(Error{code, message});
}
