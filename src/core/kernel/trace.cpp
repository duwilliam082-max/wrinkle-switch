// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/kernel/trace.hpp"

#include <cstdio>
#include <format>

namespace wrinkle {

namespace {

/// 单一事实来源：格式版本头由 trace.hpp 导出，保存端与加载端共用（P2-13）。
void write_trace_header(std::FILE* file) noexcept {
    std::fwrite(kTraceFormatHeader.data(), 1, kTraceFormatHeader.size(), file);
    std::fputc('\n', file);
}

}  // namespace

// 用 std::format 拼接：字段变宽时字符串自动扩容，绝不会像固定缓冲 vsnprintf 那样静默截断。
std::string trace_line(const TraceEvent& e) noexcept {
    switch (e.kind) {
        case TraceEventKind::Svc:
            return std::format(
                "S {} {} svc=0x{:04X} x0=0x{:X} x1=0x{:X} x2=0x{:X} x3=0x{:X}",
                e.tick, e.thread, e.svc, e.x[0], e.x[1], e.x[2], e.x[3]);
        case TraceEventKind::Ipc:
            return std::format(
                "I {} {} cmd=0x{:X} in=0x{:X},0x{:X},0x{:X},0x{:X} "
                "out=0x{:X},0x{:X},0x{:X},0x{:X} res=0x{:X}",
                e.tick, e.thread, e.cmd, e.in_args[0], e.in_args[1], e.in_args[2],
                e.in_args[3], e.out_args[0], e.out_args[1], e.out_args[2],
                e.out_args[3], e.result);
        case TraceEventKind::Switch:
            return std::format("W {} {}->{}", e.tick, e.from, e.to);
        case TraceEventKind::Thread:
            return std::format("T {} {} st={}", e.tick, e.thread, e.state);
        case TraceEventKind::Gpu:
            return std::format("G seq={} sub={} m=0x{:03X} v=0x{:08X}", e.gpu_seq,
                               e.gpu_subchannel, e.gpu_method, e.gpu_argument);
        case TraceEventKind::Frame:
            return std::format("F seq={} frame={} hash=0x{:016X}", e.gpu_seq, e.frame_id,
                               e.frame_hash);
        case TraceEventKind::Process:
            return std::format("P {} proc={} st={}", e.tick, e.thread, e.state);
    }
    return std::string{};
}

Result<std::vector<std::string>> load_trace_lines(const char* path) noexcept {
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return std::unexpected(make_error(StatusCode::NotFound, "trace: cannot open for read"));
    }
    std::vector<std::string> lines;
    std::string line;
    bool header_seen = false;
    // P2-13：一次切换、不做双格式。格式头不匹配/缺失一律明确报错，
    // 杜绝旧归档被静默当作新格式逐行比对而错位。
    const auto consume = [&](std::string& text) noexcept -> bool {
        if (!text.empty() && text.back() == '\r') {
            text.pop_back();  // 兼容 \r\n
        }
        if (!text.empty() && text.front() == '#') {
            if (text.starts_with("# wrinkle-trace") &&
                std::string_view(text) != kTraceFormatHeader) {
                return false;
            }
            if (text.starts_with("# wrinkle-trace")) {
                header_seen = true;
            }
            text.clear();
            return true;
        }
        if (!text.empty()) {
            lines.push_back(std::move(text));
        }
        text.clear();
        return true;
    };
    int ch;
    // 逐字符读取：行长任意（std::string 自动扩容），不会被定长缓冲静默拆分。
    while ((ch = std::fgetc(file)) != EOF) {
        if (ch == '\n') {
            if (!consume(line)) {
                std::fclose(file);
                return std::unexpected(make_error(
                    StatusCode::InvalidArgument, "trace: unsupported format version"));
            }
            continue;
        }
        line.push_back(static_cast<char>(ch));
    }
    // 处理末行（文件未以换行结尾的情形）
    if (!consume(line)) {
        std::fclose(file);
        return std::unexpected(make_error(
            StatusCode::InvalidArgument, "trace: unsupported format version"));
    }
    std::fclose(file);
    if (!header_seen) {
        return std::unexpected(make_error(
            StatusCode::InvalidArgument, "trace: missing format header"));
    }
    return lines;
}

Status save_trace_lines(const char* path, const std::vector<std::string>& lines) noexcept {
    std::FILE* file = std::fopen(path, "w");
    if (file == nullptr) {
        return std::unexpected(make_error(StatusCode::NotFound, "trace: cannot open for write"));
    }
    write_trace_header(file);
    for (const std::string& line : lines) {
        std::fputs(line.c_str(), file);
        std::fputc('\n', file);
    }
    std::fclose(file);
    return {};
}

Status TraceStore::emit(const TraceEvent& event) noexcept {
    lines_.push_back(trace_line(event));
    return {};
}

TraceRecorder::TraceRecorder(const char* path) noexcept {
    file_ = std::fopen(path, "w");
    if (file_ != nullptr) {
        write_trace_header(file_);
    }
}

TraceRecorder::~TraceRecorder() {
    if (file_ != nullptr) {
        std::fclose(file_);
    }
}

Status TraceRecorder::emit(const TraceEvent& event) noexcept {
    if (file_ == nullptr) {
        return std::unexpected(make_error(StatusCode::Internal, "trace: recorder not open"));
    }
    std::fputs(trace_line(event).c_str(), file_);
    std::fputc('\n', file_);
    return {};
}

TraceVerifier::TraceVerifier(std::vector<std::string> expected) noexcept
    : expected_(std::move(expected)) {}

Status TraceVerifier::emit(const TraceEvent& event) noexcept {
    const std::string line = trace_line(event);
    ++checked_;
    if (idx_ >= expected_.size() || expected_[idx_] != line) {
        matched_ = false;
        return std::unexpected(make_error(StatusCode::Internal, "trace: replay mismatch"));
    }
    ++idx_;
    return {};
}

TraceDiff diff_traces(const std::vector<std::string>& a,
                      const std::vector<std::string>& b) noexcept {
    TraceDiff diff{};
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) {
            diff.identical = false;
            diff.first_divergence = i;
            diff.left = a[i];
            diff.right = b[i];
            return diff;
        }
    }
    if (a.size() != b.size()) {
        diff.identical = false;
        diff.first_divergence = n;
        diff.left = n < a.size() ? a[n] : std::string{};
        diff.right = n < b.size() ? b[n] : std::string{};
    }
    return diff;
}

}  // namespace wrinkle
