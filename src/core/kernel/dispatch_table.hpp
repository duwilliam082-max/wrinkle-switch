// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 通用分发表：SVC 号→处理器 与 服务 id→处理器 共用同一套零 if-else 机制。
// 新增一项只需 add() 一行；查找未命中返回 NotImplemented，由调用方决定如何失败。
#pragma once

#include <functional>
#include <utility>
#include <vector>

#include "core/interface/result.hpp"

namespace wrinkle {

template <typename Key, typename Handler>
class DispatchTable {
public:
    void add(Key key, Handler handler) noexcept { entries_.push_back({key, handler}); }

    template <typename... Args>
    [[nodiscard]] Status dispatch(Key key, Args&&... args) const noexcept {
        for (const auto& entry : entries_) {
            if (entry.key == key) {
                return entry.handler(std::forward<Args>(args)...);
            }
        }
        return std::unexpected(make_error(StatusCode::NotImplemented, "dispatch: unhandled key"));
    }

    [[nodiscard]] bool contains(Key key) const noexcept {
        for (const auto& entry : entries_) {
            if (entry.key == key) {
                return true;
            }
        }
        return false;
    }

private:
    struct Entry {
        Key key;
        Handler handler;
    };
    std::vector<Entry> entries_;
};

}  // namespace wrinkle
