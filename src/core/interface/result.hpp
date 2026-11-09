// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 冷路径错误传播设施。热路径（每 load/store、每 dispatch）禁止使用异常与本设施。
#pragma once

#include <cstdint>
#include <expected>
#include <string_view>

#include "core/interface/types.hpp"

namespace wrinkle {

enum class StatusCode : u32 {
    Ok = 0,
    InvalidArgument,
    OutOfRange,
    NotFound,
    UnmappedAddress,
    PermissionDenied,
    Unsupported,
    NotImplemented,
    Timeout,
    Internal,
    OutOfResources,
};

struct Error {
    StatusCode code{StatusCode::Internal};
    std::string_view message{};

    [[nodiscard]] constexpr bool operator==(const Error& other) const noexcept {
        return code == other.code;
    }
};

template <typename T>
using Result = std::expected<T, Error>;

/// 无返回值的操作统一使用 Status
using Status = std::expected<void, Error>;

[[nodiscard]] constexpr Error make_error(StatusCode code, std::string_view message) noexcept {
    return Error{code, message};
}

[[nodiscard]] constexpr Status ok() noexcept { return {}; }

}  // namespace wrinkle
