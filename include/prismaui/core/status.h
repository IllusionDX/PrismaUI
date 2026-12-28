#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace prismaui {

/// Recoverable error codes returned by fallible engine/platform operations.
/// PrismaUI never throws C++ exceptions and never installs global crash handlers (VST3-safe).
enum class StatusCode : uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    PlatformError = 2,
    GraphicsError = 3,
    DeviceLost = 4,
    FontError = 5,
    NotSupported = 6
};

struct Status {
    StatusCode code = StatusCode::Ok;
    std::string message;

    bool ok() const { return code == StatusCode::Ok; }
    explicit operator bool() const { return ok(); }

    static Status Ok() { return Status{StatusCode::Ok, {}}; }
    static Status error(StatusCode c, std::string msg = {}) {
        return Status{c, std::move(msg)};
    }
};

enum class LogLevel : uint8_t {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3
};

/// Per-instance logging callback (zero global state / safe across multiple VST3 instances).
using LogCallback = std::function<void(LogLevel level, std::string_view message)>;

} // namespace prismaui
