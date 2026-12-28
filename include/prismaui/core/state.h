#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <source_location>
#include <span>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

class Window;

// Computes a deterministic 64-bit FNV-1a identifier from a C++20 callsite and optional loop/key salt.
constexpr uint64_t source_location_id(const std::source_location& loc, uint64_t salt = 0) noexcept {
    uint64_t h = 14695981039346656037ull;
    const char* file = loc.file_name();
    if (file) {
        for (const char* p = file; *p != '\0'; ++p) {
            h ^= static_cast<uint64_t>(static_cast<unsigned char>(*p));
            h *= 1099511628211ull;
        }
    }
    auto mix_u64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xFFull;
            h *= 1099511628211ull;
        }
    };
    mix_u64(static_cast<uint64_t>(loc.line()));
    mix_u64(static_cast<uint64_t>(loc.column()));
    mix_u64(salt);
    return h == 0 ? 1ull : h;
}

// Explicit, collision-free focus token owned per window/surface (zero globals).
// `index > 0` orders sequential Tab navigation ascending before `index == 0` elements;
// `index < 0` keeps the element click/programmatically focusable while excluding it from Tab cycling.
struct FocusHandle {
    uint64_t id = 0;
    int32_t index = 0;
    bool stop = true;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const FocusHandle& o) const noexcept { return id == o.id; }
    constexpr bool operator!=(const FocusHandle& o) const noexcept { return id != o.id; }

    constexpr FocusHandle& tab_index(int32_t idx) & noexcept {
        index = idx;
        stop = (idx >= 0);
        return *this;
    }
    constexpr FocusHandle&& tab_index(int32_t idx) && noexcept {
        index = idx;
        stop = (idx >= 0);
        return std::move(*this);
    }

    constexpr FocusHandle& tab_stop(bool enabled) & noexcept {
        stop = enabled;
        return *this;
    }
    constexpr FocusHandle&& tab_stop(bool enabled) && noexcept {
        stop = enabled;
        return std::move(*this);
    }

    bool is_focused(const Window& window) const;
    void focus(Window& window) const;
};

// Per-surface retained component state table (`window.use_state<T>(id, initial)`).
// Sweeps unmounted ephemeral state slots automatically via frame-generation garbage collection.
class StateStore {
public:
    StateStore() = default;
    ~StateStore() = default;

    StateStore(const StateStore&) = delete;
    StateStore& operator=(const StateStore&) = delete;

    void begin_frame() noexcept {
        ++generation_;
    }

    void end_frame() {
        for (auto it = slots_.begin(); it != slots_.end();) {
            if (!it->second.persisted && (generation_ - it->second.last_seen_gen) > grace_frames_) {
                it = slots_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // Tracks state keys touched while rendering a retained view subtree so skipped clean frames
    // can mark those keys alive via `keep_alive()` instead of expiring during `end_frame()` GC.
    void push_touch_recorder(std::vector<uint64_t>* sink) {
        if (sink) {
            sink->clear();
            touch_recorders_.push_back(sink);
        }
    }

    void pop_touch_recorder(std::vector<uint64_t>* sink) {
        if (!touch_recorders_.empty() && touch_recorders_.back() == sink) {
            touch_recorders_.pop_back();
        }
    }

    void keep_alive(std::span<const uint64_t> ids) noexcept {
        for (uint64_t id : ids) {
            auto it = slots_.find(id);
            if (it != slots_.end()) {
                it->second.last_seen_gen = generation_;
            }
        }
    }

    void set_gc_grace_frames(uint64_t frames) noexcept { grace_frames_ = frames; }
    uint64_t gc_grace_frames() const noexcept { return grace_frames_; }
    uint64_t generation() const noexcept { return generation_; }
    size_t size() const noexcept { return slots_.size(); }

    void clear() { slots_.clear(); }

    bool remove(uint64_t id) {
        return slots_.erase(id) > 0;
    }

    template <typename T, typename InitFn>
    T& get_or_init_with(uint64_t id, InitFn&& init_fn, bool persisted = false) {
        using StoredT = std::decay_t<T>;
        record_touch(id);
        const std::type_index want_type(typeid(StoredT));
        auto it = slots_.find(id);
        if (it == slots_.end() || it->second.type != want_type || !it->second.ptr) {
            auto created = std::make_shared<StoredT>(std::forward<InitFn>(init_fn)());
            StoredT* raw = created.get();
            Slot slot{want_type, std::move(created), generation_, persisted};
            slots_[id] = std::move(slot);
            return *raw;
        }
        it->second.last_seen_gen = generation_;
        if (persisted) it->second.persisted = true;
        return *static_cast<StoredT*>(it->second.ptr.get());
    }

    template <typename T>
    T& get_or_init(uint64_t id, T initial_value = T{}, bool persisted = false) {
        using StoredT = std::decay_t<T>;
        record_touch(id);
        const std::type_index want_type(typeid(StoredT));
        auto it = slots_.find(id);
        if (it == slots_.end() || it->second.type != want_type || !it->second.ptr) {
            auto created = std::make_shared<StoredT>(std::move(initial_value));
            StoredT* raw = created.get();
            Slot slot{want_type, std::move(created), generation_, persisted};
            slots_[id] = std::move(slot);
            return *raw;
        }
        it->second.last_seen_gen = generation_;
        if (persisted) it->second.persisted = true;
        return *static_cast<StoredT*>(it->second.ptr.get());
    }

private:
    void record_touch(uint64_t id) {
        for (auto* sink : touch_recorders_) {
            if (sink) sink->push_back(id);
        }
    }

    struct Slot {
        std::type_index type{typeid(void)};
        std::shared_ptr<void> ptr;
        uint64_t last_seen_gen = 0;
        bool persisted = false;
    };

    uint64_t generation_ = 0;
    uint64_t grace_frames_ = 0;
    std::unordered_map<uint64_t, Slot> slots_;
    std::vector<std::vector<uint64_t>*> touch_recorders_;
};

// Generational typed handle to a reactive model entity stored inside a window's `EntityStore`.
template <typename T>
struct Entity {
    uint64_t id = 0;
    uint32_t generation = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const Entity& o) const noexcept { return id == o.id && generation == o.generation; }
    constexpr bool operator!=(const Entity& o) const noexcept { return !(*this == o); }
};

using SubscriptionId = uint64_t;

// Per-surface reactive entity container supporting `create`, `read`, `update`, `notify`, and `observe`.
class EntityStore {
public:
    EntityStore() = default;
    ~EntityStore() = default;

    EntityStore(const EntityStore&) = delete;
    EntityStore& operator=(const EntityStore&) = delete;

    template <typename T, typename... Args>
    Entity<T> create(Args&&... args) {
        using StoredT = std::decay_t<T>;
        const uint64_t id = next_entity_id_++;
        const uint32_t gen = 1;
        Record rec{
            std::type_index(typeid(StoredT)),
            gen,
            std::make_shared<StoredT>(std::forward<Args>(args)...),
            {}
        };
        records_.emplace(id, std::move(rec));
        return Entity<T>{id, gen};
    }

    template <typename T>
    const T* read(Entity<T> handle) const {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end()) return nullptr;
        if (it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT))) {
            return nullptr;
        }
        return static_cast<const StoredT*>(it->second.data.get());
    }

    template <typename T>
    T* get_mutable(Entity<T> handle) {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end()) return nullptr;
        if (it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT))) {
            return nullptr;
        }
        return static_cast<StoredT*>(it->second.data.get());
    }

    template <typename T, typename MutFn>
    bool update(Entity<T> handle, Window& window, MutFn&& fn) {
        T* ptr = get_mutable(handle);
        if (!ptr) return false;
        std::forward<MutFn>(fn)(*ptr);
        return notify(handle, window);
    }

    template <typename T>
    bool notify(Entity<T> handle, Window& window) {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end() ||
            it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT))) {
            return false;
        }
        std::shared_ptr<void> pin = it->second.data;
        auto observers_copy = it->second.observers;
        for (const auto& obs : observers_copy) {
            if (obs.fn) obs.fn(pin.get(), window);
        }
        return true;
    }

    template <typename T>
    SubscriptionId observe(Entity<T> handle, std::type_identity_t<std::function<void(const T&, Window&)>> callback) {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end() ||
            it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT)) ||
            !callback) {
            return 0;
        }
        const SubscriptionId sub_id = next_sub_id_++;
        ObserverEntry entry{};
        entry.sub_id = sub_id;
        entry.fn = [cb = std::move(callback)](const void* raw, Window& win) {
            cb(*static_cast<const StoredT*>(raw), win);
        };
        it->second.observers.push_back(std::move(entry));
        sub_to_entity_[sub_id] = handle.id;
        return sub_id;
    }

    bool unobserve(SubscriptionId sub_id) {
        auto map_it = sub_to_entity_.find(sub_id);
        if (map_it == sub_to_entity_.end()) return false;
        const uint64_t entity_id = map_it->second;
        sub_to_entity_.erase(map_it);
        auto rec_it = records_.find(entity_id);
        if (rec_it == records_.end()) return false;
        auto& vec = rec_it->second.observers;
        for (auto it = vec.begin(); it != vec.end(); ++it) {
            if (it->sub_id == sub_id) {
                vec.erase(it);
                return true;
            }
        }
        return false;
    }

    template <typename T>
    bool destroy(Entity<T> handle) {
        auto it = records_.find(handle.id);
        if (it == records_.end() || it->second.generation != handle.generation) return false;
        for (const auto& obs : it->second.observers) {
            sub_to_entity_.erase(obs.sub_id);
        }
        records_.erase(it);
        return true;
    }

    size_t size() const noexcept { return records_.size(); }
    void clear() {
        records_.clear();
        sub_to_entity_.clear();
    }

private:
    struct ObserverEntry {
        SubscriptionId sub_id = 0;
        std::function<void(const void*, Window&)> fn;
    };

    struct Record {
        std::type_index type{typeid(void)};
        uint32_t generation = 0;
        std::shared_ptr<void> data;
        std::vector<ObserverEntry> observers;
    };

    uint64_t next_entity_id_ = 1;
    SubscriptionId next_sub_id_ = 1;
    std::unordered_map<uint64_t, Record> records_;
    std::unordered_map<SubscriptionId, uint64_t> sub_to_entity_;
};

} // namespace prismaui
