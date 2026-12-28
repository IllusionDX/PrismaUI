#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/state.h"
#include "prismaui/core/status.h"

namespace prismaui {

class Window;
class ForegroundExecutor;
class AsyncWindowContext;

// Thread-safe cooperative cancellation token shared between a `Task<T>` handle and its running work.
class CancelToken {
public:
    CancelToken() : state_(std::make_shared<State>()) {}

    bool is_cancelled() const noexcept {
        return state_ && state_->cancelled.load(std::memory_order_acquire);
    }

    void cancel() const {
        if (!state_) return;
        if (state_->cancelled.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        std::vector<std::function<void()>> cbs;
        {
            std::lock_guard<std::mutex> lock(state_->mtx);
            cbs.swap(state_->callbacks);
        }
        for (auto& cb : cbs) {
            if (cb) cb();
        }
    }

    // Registers a callback invoked immediately if already cancelled, or once when `cancel()` is called.
    void on_cancel(std::function<void()> cb) const {
        if (!state_ || !cb) return;
        bool invoke_now = false;
        {
            std::lock_guard<std::mutex> lock(state_->mtx);
            if (state_->cancelled.load(std::memory_order_acquire)) {
                invoke_now = true;
            } else {
                state_->callbacks.push_back(std::move(cb));
                return;
            }
        }
        if (invoke_now) cb();
    }

private:
    struct State {
        std::atomic<bool> cancelled{false};
        std::mutex mtx;
        std::vector<std::function<void()>> callbacks;
    };

    std::shared_ptr<State> state_;
};

enum class TaskPriority : uint8_t {
    Low = 0,
    Normal = 1,
    High = 2
};

namespace detail {

template <typename T>
struct TaskState {
    std::mutex mtx;
    std::condition_variable cv;
    bool ready = false;
    std::optional<T> value;
    CancelToken cancel;
    std::function<void(T&&)> continuation;

    void complete(T&& val) {
        std::function<void(T&&)> cont;
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (ready || cancel.is_cancelled()) return;
            ready = true;
            if (continuation) {
                cont = std::move(continuation);
            } else {
                value.emplace(std::move(val));
            }
        }
        cv.notify_all();
        if (cont) {
            cont(std::move(val));
        }
    }

    void notify_cancelled() {
        {
            std::lock_guard<std::mutex> lock(mtx);
            continuation = {};
        }
        cv.notify_all();
    }
};

template <>
struct TaskState<void> {
    std::mutex mtx;
    std::condition_variable cv;
    bool ready = false;
    CancelToken cancel;
    std::function<void()> continuation;

    void complete() {
        std::function<void()> cont;
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (ready || cancel.is_cancelled()) return;
            ready = true;
            cont = std::move(continuation);
        }
        cv.notify_all();
        if (cont) {
            cont();
        }
    }

    void notify_cancelled() {
        {
            std::lock_guard<std::mutex> lock(mtx);
            continuation = {};
        }
        cv.notify_all();
    }
};

// Shared liveness and thread-safe UI task mailbox owned via `std::shared_ptr` by `Window` and referenced
// weakly by `AsyncWindowContext` and `ForegroundExecutor`. Storing the pending UI task queue inside this
// heap-allocated mailbox ensures background threads never invoke virtual methods on a `Window*` while a
// derived `Window` subclass destructor is tearing down its members or vtable.
struct WindowLiveness {
    std::mutex mtx;
    Window* window = nullptr;
    std::function<void()> wake_fn;
    std::vector<std::function<void()>> pending_tasks;

    explicit WindowLiveness(Window* w) noexcept : window(w) {}

    void set_wake_callback(std::function<void()> fn) {
        std::lock_guard<std::mutex> lock(mtx);
        wake_fn = std::move(fn);
    }

    void invalidate() noexcept {
        std::vector<std::function<void()>> dropped_tasks;
        std::function<void()> dropped_wake;
        {
            std::lock_guard<std::mutex> lock(mtx);
            window = nullptr;
            dropped_wake = std::move(wake_fn);
            dropped_tasks.swap(pending_tasks);
        }
    }

    bool is_alive() {
        std::lock_guard<std::mutex> lock(mtx);
        return window != nullptr;
    }

    bool enqueue(std::function<void()> task) {
        if (!task) return false;
        std::lock_guard<std::mutex> lock(mtx);
        if (!window) return false;
        pending_tasks.push_back(std::move(task));
        if (wake_fn) wake_fn();
        return true;
    }

    size_t drain(std::vector<std::function<void()>>& out) {
        std::lock_guard<std::mutex> lock(mtx);
        if (!window || pending_tasks.empty()) return 0;
        out.swap(pending_tasks);
        return out.size();
    }
};

template <typename Fn>
auto invoke_with_optional_cancel(Fn& fn, const CancelToken& token) {
    if constexpr (std::is_invocable_v<Fn&, CancelToken>) {
        return fn(token);
    } else {
        return fn();
    }
}

template <typename Fn>
using BackgroundResultT = decltype(invoke_with_optional_cancel(std::declval<Fn&>(), std::declval<const CancelToken&>()));

} // namespace detail

// Copyable, thread-safe weak handle to a `Window` for marshaling results and entity mutations from
// background worker threads onto the UI thread without dangling pointers if the window closes.
class AsyncWindowContext {
public:
    AsyncWindowContext() = default;
    explicit AsyncWindowContext(std::weak_ptr<detail::WindowLiveness> liveness) noexcept
        : liveness_(std::move(liveness)) {}

    bool is_alive() const {
        auto box = liveness_.lock();
        return box && box->is_alive();
    }

    // Schedules `fn(Window&)` on the UI thread if the window is still open; returns false if closed.
    bool update(std::function<void(Window&)> fn) const;

    // Schedules a mutation on `weak` on the UI thread; safely no-ops if the window or entity is gone.
    template <typename T, typename MutFn>
    bool update_entity(WeakEntity<T> weak, MutFn&& fn) const;

    // Schedules a read callback on `weak` on the UI thread; safely no-ops if the window or entity is gone.
    template <typename T, typename ReadFn>
    bool read_entity(WeakEntity<T> weak, ReadFn&& fn) const;

    // Emits a strongly-typed event `E` from `weak` on the UI thread; safely no-ops if closed or expired.
    template <typename T, typename E>
    bool emit_event(WeakEntity<T> weak, E event) const;

private:
    std::weak_ptr<detail::WindowLiveness> liveness_;
};

// Move-only RAII handle to an asynchronous computation.
// Destroying an attached `Task<T>` cancels its `CancelToken` and suppresses queued UI continuations.
template <typename T>
class Task {
public:
    Task() = default;
    explicit Task(std::shared_ptr<detail::TaskState<T>> state) noexcept
        : state_(std::move(state)) {}

    ~Task() {
        if (!detached_ && state_) {
            state_->cancel.cancel();
            state_->notify_cancelled();
        }
    }

    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    Task(Task&& other) noexcept
        : state_(std::move(other.state_))
        , detached_(std::exchange(other.detached_, true)) {}

    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (!detached_ && state_) {
                state_->cancel.cancel();
                state_->notify_cancelled();
            }
            state_ = std::move(other.state_);
            detached_ = std::exchange(other.detached_, true);
        }
        return *this;
    }

    bool valid() const noexcept { return static_cast<bool>(state_); }
    explicit operator bool() const noexcept { return valid(); }

    bool is_cancelled() const noexcept { return !state_ || state_->cancel.is_cancelled(); }

    bool is_ready() const {
        if (!state_) return false;
        std::lock_guard<std::mutex> lock(state_->mtx);
        return state_->ready;
    }

    CancelToken cancel_token() const noexcept {
        return state_ ? state_->cancel : CancelToken{};
    }

    void cancel() {
        if (state_) {
            state_->cancel.cancel();
            state_->notify_cancelled();
            state_.reset();
        }
        detached_ = true;
    }

    // Releases RAII cancellation ownership so the task runs to completion even after this handle is dropped.
    void detach() noexcept {
        detached_ = true;
        state_.reset();
    }

    // Blocks until completion or cancellation; returns `std::nullopt` if cancelled or invalid.
    std::optional<T> wait() {
        if (!state_) return std::nullopt;
        std::unique_lock<std::mutex> lock(state_->mtx);
        state_->cv.wait(lock, [&]() {
            return state_->ready || state_->cancel.is_cancelled();
        });
        if (!state_->ready || state_->cancel.is_cancelled() || !state_->value.has_value()) {
            return std::nullopt;
        }
        return std::move(*state_->value);
    }

    std::optional<T> wait_for(std::chrono::milliseconds timeout) {
        if (!state_) return std::nullopt;
        std::unique_lock<std::mutex> lock(state_->mtx);
        if (!state_->cv.wait_for(lock, timeout, [&]() {
                return state_->ready || state_->cancel.is_cancelled();
            })) {
            return std::nullopt;
        }
        if (!state_->ready || state_->cancel.is_cancelled() || !state_->value.has_value()) {
            return std::nullopt;
        }
        return std::move(*state_->value);
    }

    // Chains a UI-thread continuation on `ctx`. Dropping the returned `Task<R>` cancels both
    // the continuation and the upstream background work automatically.
    template <typename Fn>
    auto then_on_window(AsyncWindowContext ctx, Fn&& fn) && {
        using FnDecay = std::decay_t<Fn>;
        using R = std::invoke_result_t<FnDecay&, T&&, Window&>;

        auto next_state = std::make_shared<detail::TaskState<R>>();
        auto prev_state = std::move(state_);
        detached_ = true;

        if (!prev_state) {
            next_state->cancel.cancel();
            return Task<R>(std::move(next_state));
        }

        // Propagate downstream cancellation back to upstream work.
        next_state->cancel.on_cancel([prev = prev_state]() {
            prev->cancel.cancel();
            prev->notify_cancelled();
        });

        auto schedule_cont = [ctx = std::move(ctx),
                              fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn)),
                              next_state](T&& val) mutable {
            if (next_state->cancel.is_cancelled()) return;
            auto val_box = std::make_shared<T>(std::move(val));
            const bool posted = ctx.update([fn_ptr, val_box, next_state](Window& w) {
                if (next_state->cancel.is_cancelled()) return;
                if constexpr (std::is_void_v<R>) {
                    (*fn_ptr)(std::move(*val_box), w);
                    next_state->complete();
                } else {
                    next_state->complete((*fn_ptr)(std::move(*val_box), w));
                }
            });
            if (!posted) {
                next_state->cancel.cancel();
                next_state->notify_cancelled();
            }
        };

        std::optional<T> immediate_val;
        {
            std::lock_guard<std::mutex> lock(prev_state->mtx);
            if (prev_state->cancel.is_cancelled()) {
                next_state->cancel.cancel();
                return Task<R>(std::move(next_state));
            }
            if (prev_state->ready && prev_state->value.has_value()) {
                immediate_val = std::move(prev_state->value);
                prev_state->value.reset();
            } else {
                prev_state->continuation = std::move(schedule_cont);
            }
        }
        if (immediate_val.has_value()) {
            schedule_cont(std::move(*immediate_val));
        }
        return Task<R>(std::move(next_state));
    }

private:
    std::shared_ptr<detail::TaskState<T>> state_;
    bool detached_ = false;
};

template <>
class Task<void> {
public:
    Task() = default;
    explicit Task(std::shared_ptr<detail::TaskState<void>> state) noexcept
        : state_(std::move(state)) {}

    ~Task() {
        if (!detached_ && state_) {
            state_->cancel.cancel();
            state_->notify_cancelled();
        }
    }

    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    Task(Task&& other) noexcept
        : state_(std::move(other.state_))
        , detached_(std::exchange(other.detached_, true)) {}

    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (!detached_ && state_) {
                state_->cancel.cancel();
                state_->notify_cancelled();
            }
            state_ = std::move(other.state_);
            detached_ = std::exchange(other.detached_, true);
        }
        return *this;
    }

    bool valid() const noexcept { return static_cast<bool>(state_); }
    explicit operator bool() const noexcept { return valid(); }

    bool is_cancelled() const noexcept { return !state_ || state_->cancel.is_cancelled(); }

    bool is_ready() const {
        if (!state_) return false;
        std::lock_guard<std::mutex> lock(state_->mtx);
        return state_->ready;
    }

    CancelToken cancel_token() const noexcept {
        return state_ ? state_->cancel : CancelToken{};
    }

    void cancel() {
        if (state_) {
            state_->cancel.cancel();
            state_->notify_cancelled();
            state_.reset();
        }
        detached_ = true;
    }

    void detach() noexcept {
        detached_ = true;
        state_.reset();
    }

    bool wait() {
        if (!state_) return false;
        std::unique_lock<std::mutex> lock(state_->mtx);
        state_->cv.wait(lock, [&]() {
            return state_->ready || state_->cancel.is_cancelled();
        });
        return state_->ready && !state_->cancel.is_cancelled();
    }

    bool wait_for(std::chrono::milliseconds timeout) {
        if (!state_) return false;
        std::unique_lock<std::mutex> lock(state_->mtx);
        if (!state_->cv.wait_for(lock, timeout, [&]() {
                return state_->ready || state_->cancel.is_cancelled();
            })) {
            return false;
        }
        return state_->ready && !state_->cancel.is_cancelled();
    }

    template <typename Fn>
    auto then_on_window(AsyncWindowContext ctx, Fn&& fn) && {
        using FnDecay = std::decay_t<Fn>;
        using R = std::invoke_result_t<FnDecay&, Window&>;

        auto next_state = std::make_shared<detail::TaskState<R>>();
        auto prev_state = std::move(state_);
        detached_ = true;

        if (!prev_state) {
            next_state->cancel.cancel();
            return Task<R>(std::move(next_state));
        }

        next_state->cancel.on_cancel([prev = prev_state]() {
            prev->cancel.cancel();
            prev->notify_cancelled();
        });

        auto schedule_cont = [ctx = std::move(ctx),
                              fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn)),
                              next_state]() mutable {
            if (next_state->cancel.is_cancelled()) return;
            const bool posted = ctx.update([fn_ptr, next_state](Window& w) {
                if (next_state->cancel.is_cancelled()) return;
                if constexpr (std::is_void_v<R>) {
                    (*fn_ptr)(w);
                    next_state->complete();
                } else {
                    next_state->complete((*fn_ptr)(w));
                }
            });
            if (!posted) {
                next_state->cancel.cancel();
                next_state->notify_cancelled();
            }
        };

        bool run_now = false;
        {
            std::lock_guard<std::mutex> lock(prev_state->mtx);
            if (prev_state->cancel.is_cancelled()) {
                next_state->cancel.cancel();
                return Task<R>(std::move(next_state));
            }
            if (prev_state->ready) {
                run_now = true;
            } else {
                prev_state->continuation = std::move(schedule_cont);
            }
        }
        if (run_now) {
            schedule_cont();
        }
        return Task<R>(std::move(next_state));
    }

private:
    std::shared_ptr<detail::TaskState<void>> state_;
    bool detached_ = false;
};

template <typename T>
using FallibleTask = Task<StatusOr<T>>;

// Per-instance priority-scheduled background thread pool (zero globals, lazy worker spawn).
class BackgroundExecutor {
public:
    explicit BackgroundExecutor(size_t worker_count = 0);
    ~BackgroundExecutor();

    BackgroundExecutor(const BackgroundExecutor&) = delete;
    BackgroundExecutor& operator=(const BackgroundExecutor&) = delete;

    template <typename Fn>
    auto spawn(Fn&& fn, TaskPriority priority = TaskPriority::Normal) {
        using FnDecay = std::decay_t<Fn>;
        using R = detail::BackgroundResultT<FnDecay>;

        auto state = std::make_shared<detail::TaskState<R>>();
        auto fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn));
        enqueue_immediate(priority, [state, fn_ptr]() {
            if (state->cancel.is_cancelled()) {
                state->notify_cancelled();
                return;
            }
            if constexpr (std::is_void_v<R>) {
                detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete();
            } else {
                R result = detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete(std::move(result));
            }
        });
        return Task<R>(std::move(state));
    }

    template <typename Fn>
    auto spawn_after(std::chrono::milliseconds delay, Fn&& fn, TaskPriority priority = TaskPriority::Normal) {
        using FnDecay = std::decay_t<Fn>;
        using R = detail::BackgroundResultT<FnDecay>;

        auto state = std::make_shared<detail::TaskState<R>>();
        auto fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn));
        const auto run_at = std::chrono::steady_clock::now() + delay;
        enqueue_delayed(run_at, priority, [state, fn_ptr]() {
            if (state->cancel.is_cancelled()) {
                state->notify_cancelled();
                return;
            }
            if constexpr (std::is_void_v<R>) {
                detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete();
            } else {
                R result = detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete(std::move(result));
            }
        });
        return Task<R>(std::move(state));
    }

    size_t target_worker_count() const noexcept { return target_workers_; }
    size_t active_worker_count() const;
    size_t pending_count() const;
    void shutdown();

private:
    struct QueuedItem {
        TaskPriority priority = TaskPriority::Normal;
        uint64_t seq = 0;
        std::function<void()> work;

        bool operator<(const QueuedItem& o) const noexcept {
            if (priority != o.priority) return static_cast<uint8_t>(priority) < static_cast<uint8_t>(o.priority);
            return seq > o.seq; // FIFO among equal priorities
        }
    };

    struct TimedItem {
        std::chrono::steady_clock::time_point run_at{};
        TaskPriority priority = TaskPriority::Normal;
        uint64_t seq = 0;
        std::function<void()> work;

        bool operator<(const TimedItem& o) const noexcept {
            if (run_at != o.run_at) return run_at > o.run_at; // Earliest deadline first
            return seq > o.seq;
        }
    };

    void ensure_started_locked();
    void enqueue_immediate(TaskPriority priority, std::function<void()> work);
    void enqueue_delayed(std::chrono::steady_clock::time_point run_at,
                         TaskPriority priority, std::function<void()> work);
    void worker_loop();

    size_t target_workers_ = 2;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stopping_ = false;
    bool started_ = false;
    uint64_t next_seq_ = 1;
    std::priority_queue<QueuedItem> ready_queue_;
    std::priority_queue<TimedItem> timed_queue_;
    std::vector<std::thread> workers_;
};

// Dedicated single-thread FIFO worker (ideal for serialized autosave, file I/O, or asset pipelines).
class DedicatedExecutor {
public:
    DedicatedExecutor() = default;
    ~DedicatedExecutor();

    DedicatedExecutor(const DedicatedExecutor&) = delete;
    DedicatedExecutor& operator=(const DedicatedExecutor&) = delete;

    template <typename Fn>
    auto spawn(Fn&& fn) {
        using FnDecay = std::decay_t<Fn>;
        using R = detail::BackgroundResultT<FnDecay>;

        auto state = std::make_shared<detail::TaskState<R>>();
        auto fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn));
        enqueue([state, fn_ptr]() {
            if (state->cancel.is_cancelled()) {
                state->notify_cancelled();
                return;
            }
            if constexpr (std::is_void_v<R>) {
                detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete();
            } else {
                R result = detail::invoke_with_optional_cancel(*fn_ptr, state->cancel);
                state->complete(std::move(result));
            }
        });
        return Task<R>(std::move(state));
    }

    size_t pending_count() const;
    void shutdown();

private:
    void ensure_started_locked();
    void enqueue(std::function<void()> work);
    void worker_loop();

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stopping_ = false;
    bool started_ = false;
    std::deque<std::function<void()>> queue_;
    std::thread worker_;
};

// UI-thread task scheduler bound weakly to a `Window` via `WindowLiveness`.
class ForegroundExecutor {
public:
    ForegroundExecutor() = default;
    explicit ForegroundExecutor(std::weak_ptr<detail::WindowLiveness> liveness) noexcept
        : liveness_(std::move(liveness)) {}

    AsyncWindowContext context() const noexcept { return AsyncWindowContext(liveness_); }

    template <typename Fn>
    auto spawn(Fn&& fn) const {
        using FnDecay = std::decay_t<Fn>;
        using R = std::conditional_t<
            std::is_invocable_v<FnDecay&, Window&, CancelToken>,
            std::invoke_result_t<FnDecay&, Window&, CancelToken>,
            std::conditional_t<
                std::is_invocable_v<FnDecay&, Window&>,
                std::invoke_result_t<FnDecay&, Window&>,
                std::invoke_result_t<FnDecay&>>>;

        auto state = std::make_shared<detail::TaskState<R>>();
        auto fn_ptr = std::make_shared<FnDecay>(std::forward<Fn>(fn));
        const bool posted = context().update([state, fn_ptr](Window& win) {
            if (state->cancel.is_cancelled()) {
                state->notify_cancelled();
                return;
            }
            if constexpr (std::is_void_v<R>) {
                if constexpr (std::is_invocable_v<FnDecay&, Window&, CancelToken>) {
                    (*fn_ptr)(win, state->cancel);
                } else if constexpr (std::is_invocable_v<FnDecay&, Window&>) {
                    (*fn_ptr)(win);
                } else {
                    (*fn_ptr)();
                }
                state->complete();
            } else {
                if constexpr (std::is_invocable_v<FnDecay&, Window&, CancelToken>) {
                    state->complete((*fn_ptr)(win, state->cancel));
                } else if constexpr (std::is_invocable_v<FnDecay&, Window&>) {
                    state->complete((*fn_ptr)(win));
                } else {
                    state->complete((*fn_ptr)());
                }
            }
        });
        if (!posted) {
            state->cancel.cancel();
            state->notify_cancelled();
        }
        return Task<R>(std::move(state));
    }

    // Schedules a UI-thread task via the event-loop timer (`set_timeout`) at 0% idle CPU.
    // Dropping the returned `Task<void>` automatically cancels the underlying timer.
    Task<void> spawn_after(uint32_t delay_ms, std::function<void(Window&)> fn) const;

private:
    std::weak_ptr<detail::WindowLiveness> liveness_;
};

} // namespace prismaui
