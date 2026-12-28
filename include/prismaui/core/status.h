#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace prismaui {

// Recoverable error codes returned by fallible engine/platform operations.
// PrismaUI never throws C++ exceptions and never installs global crash handlers.
enum class StatusCode : uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    PlatformError = 2,
    GraphicsError = 3,
    DeviceLost = 4,
    FontError = 5,
    NotSupported = 6,
    Cancelled = 7
};

struct Status {
    StatusCode code = StatusCode::Ok;
    std::string message;

    bool ok() const noexcept { return code == StatusCode::Ok; }
    explicit operator bool() const noexcept { return ok(); }

    static Status Ok() { return Status{StatusCode::Ok, {}}; }
    static Status error(StatusCode c, std::string msg = {}) {
        return Status{c, std::move(msg)};
    }
    static Status cancelled(std::string msg = "Operation cancelled") {
        return Status{StatusCode::Cancelled, std::move(msg)};
    }
};

// Exception-free value-or-error carrier returned by fallible engine operations and `FallibleTask<T>`.
template <typename T>
class StatusOr {
public:
    StatusOr(const T& val) : status_(Status::Ok()), value_(val) {}
    StatusOr(T&& val) noexcept(std::is_nothrow_move_constructible_v<T>)
        : status_(Status::Ok()), value_(std::move(val)) {}
    StatusOr(Status err)
        : status_(err.ok() ? Status::error(StatusCode::InvalidArgument, "StatusOr requires non-Ok error status")
                           : std::move(err)) {}

    bool ok() const noexcept { return status_.ok() && value_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }

    const Status& status() const noexcept { return status_; }

    T& value() & { return *value_; }
    const T& value() const& { return *value_; }
    T&& value() && { return std::move(*value_); }

    template <typename U>
    T value_or(U&& fallback) const& {
        return ok() ? *value_ : static_cast<T>(std::forward<U>(fallback));
    }

    template <typename U>
    T value_or(U&& fallback) && {
        return ok() ? std::move(*value_) : static_cast<T>(std::forward<U>(fallback));
    }

private:
    Status status_{Status::error(StatusCode::InvalidArgument, "Uninitialized StatusOr")};
    std::optional<T> value_{};
};

template <>
class StatusOr<void> {
public:
    StatusOr() : status_(Status::Ok()) {}
    StatusOr(Status st) : status_(std::move(st)) {}

    bool ok() const noexcept { return status_.ok(); }
    explicit operator bool() const noexcept { return ok(); }
    const Status& status() const noexcept { return status_; }

private:
    Status status_{Status::Ok()};
};

enum class LogLevel : uint8_t {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3
};

// Per-instance logging callback (zero global state / safe across multiple embedded instances).
using LogCallback = std::function<void(LogLevel level, std::string_view message)>;

} // namespace prismaui
