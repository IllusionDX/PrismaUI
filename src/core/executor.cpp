#include "prismaui/core/executor.h"

#include <algorithm>
#include "prismaui/ui/app.h"

namespace prismaui {

// ---- AsyncWindowContext ----

bool AsyncWindowContext::update(std::function<void(Window&)> fn) const {
    if (!fn) return false;
    auto box = liveness_.lock();
    if (!box) return false;

    std::lock_guard<std::mutex> lock(box->mtx);
    if (!box->window) return false;

    std::weak_ptr<detail::WindowLiveness> weak_box = box;
    box->window->post_to_ui([weak_box = std::move(weak_box), fn = std::move(fn)]() mutable {
        auto live = weak_box.lock();
        if (!live) return;
        Window* target = nullptr;
        {
            std::lock_guard<std::mutex> guard(live->mtx);
            target = live->window;
        }
        if (target) {
            fn(*target);
        }
    });
    return true;
}

// ---- ForegroundExecutor ----

Task<void> ForegroundExecutor::spawn_after(uint32_t delay_ms, std::function<void(Window&)> fn) const {
    auto state = std::make_shared<detail::TaskState<void>>();
    if (!fn) {
        state->cancel.cancel();
        return Task<void>(std::move(state));
    }

    auto timer_id_box = std::make_shared<std::atomic<TimerId>>(0);
    auto weak_liveness = liveness_;

    state->cancel.on_cancel([weak_liveness, timer_id_box]() {
        const TimerId tid = timer_id_box->load(std::memory_order_acquire);
        if (tid == 0) return;
        AsyncWindowContext(weak_liveness).update([tid](Window& w) {
            w.cancel_timer(tid);
        });
    });

    const bool posted = context().update([delay_ms, state, fn = std::move(fn), timer_id_box](Window& win) mutable {
        if (state->cancel.is_cancelled()) {
            state->notify_cancelled();
            return;
        }
        TimerId tid = win.set_timeout(delay_ms, [state, fn = std::move(fn)](Window& w) {
            if (state->cancel.is_cancelled()) {
                state->notify_cancelled();
                return;
            }
            fn(w);
            state->complete();
        });
        timer_id_box->store(tid, std::memory_order_release);
        if (state->cancel.is_cancelled() && tid != 0) {
            win.cancel_timer(tid);
        }
    });
    if (!posted) {
        state->cancel.cancel();
        state->notify_cancelled();
    }
    return Task<void>(std::move(state));
}

// ---- BackgroundExecutor ----

BackgroundExecutor::BackgroundExecutor(size_t worker_count) {
    if (worker_count > 0) {
        target_workers_ = worker_count;
    } else {
        const unsigned hw = std::thread::hardware_concurrency();
        target_workers_ = (hw > 2u) ? static_cast<size_t>(hw - 1u) : 2u;
    }
}

BackgroundExecutor::~BackgroundExecutor() {
    shutdown();
}

void BackgroundExecutor::ensure_started_locked() {
    if (started_ || stopping_) return;
    started_ = true;
    workers_.reserve(target_workers_);
    for (size_t i = 0; i < target_workers_; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

void BackgroundExecutor::enqueue_immediate(TaskPriority priority, std::function<void()> work) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stopping_) return;
        ensure_started_locked();
        ready_queue_.push(QueuedItem{priority, next_seq_++, std::move(work)});
    }
    cv_.notify_one();
}

void BackgroundExecutor::enqueue_delayed(std::chrono::steady_clock::time_point run_at,
                                         TaskPriority priority, std::function<void()> work) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stopping_) return;
        ensure_started_locked();
        timed_queue_.push(TimedItem{run_at, priority, next_seq_++, std::move(work)});
    }
    cv_.notify_all();
}

size_t BackgroundExecutor::active_worker_count() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return workers_.size();
}

size_t BackgroundExecutor::pending_count() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return ready_queue_.size() + timed_queue_.size();
}

void BackgroundExecutor::shutdown() {
    std::vector<std::thread> to_join;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stopping_) return;
        stopping_ = true;
        while (!ready_queue_.empty()) ready_queue_.pop();
        while (!timed_queue_.empty()) timed_queue_.pop();
        to_join.swap(workers_);
    }
    cv_.notify_all();
    for (auto& t : to_join) {
        if (t.joinable()) t.join();
    }
}

void BackgroundExecutor::worker_loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mtx_);
            for (;;) {
                const auto now = std::chrono::steady_clock::now();
                while (!timed_queue_.empty() && timed_queue_.top().run_at <= now) {
                    TimedItem due = std::move(const_cast<TimedItem&>(timed_queue_.top()));
                    timed_queue_.pop();
                    ready_queue_.push(QueuedItem{due.priority, due.seq, std::move(due.work)});
                }

                if (stopping_) return;

                if (!ready_queue_.empty()) {
                    job = std::move(const_cast<QueuedItem&>(ready_queue_.top()).work);
                    ready_queue_.pop();
                    break;
                }

                if (!timed_queue_.empty()) {
                    const auto next_due = timed_queue_.top().run_at;
                    cv_.wait_until(lock, next_due);
                } else {
                    cv_.wait(lock);
                }
            }
        }
        if (job) {
            job();
        }
    }
}

// ---- DedicatedExecutor ----

DedicatedExecutor::~DedicatedExecutor() {
    shutdown();
}

void DedicatedExecutor::ensure_started_locked() {
    if (started_ || stopping_) return;
    started_ = true;
    worker_ = std::thread([this]() { worker_loop(); });
}

void DedicatedExecutor::enqueue(std::function<void()> work) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stopping_) return;
        ensure_started_locked();
        queue_.push_back(std::move(work));
    }
    cv_.notify_one();
}

size_t DedicatedExecutor::pending_count() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return queue_.size();
}

void DedicatedExecutor::shutdown() {
    std::thread to_join;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stopping_) return;
        stopping_ = true;
        queue_.clear();
        to_join = std::move(worker_);
    }
    cv_.notify_all();
    if (to_join.joinable()) {
        to_join.join();
    }
}

void DedicatedExecutor::worker_loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mtx_);
            cv_.wait(lock, [&]() { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            job = std::move(queue_.front());
            queue_.pop_front();
        }
        if (job) {
            job();
        }
    }
}

} // namespace prismaui
