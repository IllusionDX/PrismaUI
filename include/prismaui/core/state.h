#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"

namespace pui {

class Window;

/// Explicit, collision-free focus token owned per window/surface (zero globals).
struct FocusHandle {
    uint64_t id = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const FocusHandle& o) const noexcept { return id == o.id; }
    constexpr bool operator!=(const FocusHandle& o) const noexcept { return id != o.id; }

    bool is_focused(const Window& window) const;
    void focus(Window& window) const;
};

/// Per-surface retained component state table (`window.use_state<T>(id, initial)`).
/// Sweeps unmounted ephemeral state slots automatically via frame-generation garbage collection.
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
    struct Slot {
        std::type_index type{typeid(void)};
        std::shared_ptr<void> ptr;
        uint64_t last_seen_gen = 0;
        bool persisted = false;
    };

    uint64_t generation_ = 1;
    uint64_t grace_frames_ = 0;
    std::unordered_map<uint64_t, Slot> slots_;
};

/// Typed handle to a reactive model/state entity stored in a per-surface `EntityStore`.
template <typename T>
struct Entity {
    uint64_t id = 0;
    uint32_t generation = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const Entity& o) const noexcept { return id == o.id && generation == o.generation; }
    constexpr bool operator!=(const Entity& o) const noexcept { return !(*this == o); }
};

using SubscriptionId = uint64_t;

/// Per-surface reactive entity container with typed observers (zero singletons, VST3-safe).
class EntityStore {
public:
    EntityStore() = default;
    ~EntityStore() = default;

    EntityStore(const EntityStore&) = delete;
    EntityStore& operator=(const EntityStore&) = delete;

    template <typename T, typename... Args>
    Entity<T> create(Args&&... args) {
        using StoredT = std::decay_t<T>;
        const uint64_t id = next_id_++;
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
        return static_cast<const StoredT*>(it->second.ptr.get());
    }

    template <typename T>
    T* try_get_mut(Entity<T> handle) {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end()) return nullptr;
        if (it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT))) {
            return nullptr;
        }
        return static_cast<StoredT*>(it->second.ptr.get());
    }

    template <typename T, typename MutFn>
    bool update(Entity<T> handle, Window& window, MutFn&& fn) {
        T* ptr = try_get_mut(handle);
        if (!ptr) return false;
        fn(*ptr);
        notify(handle, window);
        return true;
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
        std::shared_ptr<void> pin = it->second.ptr;
        auto observers_copy = it->second.observers;
        for (const auto& obs : observers_copy) {
            if (obs.cb) obs.cb(pin.get(), window);
        }
        return true;
    }

    template <typename T>
    SubscriptionId observe(Entity<T> handle, std::function<void(const T&, Window&)> callback) {
        using StoredT = std::decay_t<T>;
        auto it = records_.find(handle.id);
        if (it == records_.end() ||
            it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredT)) ||
            !callback) {
            return 0;
        }
        SubscriptionId sub_id = next_sub_id_++;
        it->second.observers.push_back(Observer{
            sub_id,
            [cb = std::move(callback)](const void* raw, Window& win) {
                cb(*static_cast<const StoredT*>(raw), win);
            }
        });
        sub_to_entity_[sub_id] = handle.id;
        return sub_id;
    }

    bool unobserve(SubscriptionId sub_id) {
        auto map_it = sub_to_entity_.find(sub_id);
        if (map_it == sub_to_entity_.end()) return false;
        uint64_t ent_id = map_it->second;
        sub_to_entity_.erase(map_it);
        auto rec_it = records_.find(ent_id);
        if (rec_it == records_.end()) return false;
        auto& vec = rec_it->second.observers;
        for (auto it = vec.begin(); it != vec.end(); ++it) {
            if (it->id == sub_id) {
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
            sub_to_entity_.erase(obs.id);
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
    struct Observer {
        SubscriptionId id = 0;
        std::function<void(const void*, Window&)> cb;
    };

    struct Record {
        std::type_index type{typeid(void)};
        uint32_t generation = 1;
        std::shared_ptr<void> ptr;
        std::vector<Observer> observers;
    };

    uint64_t next_id_ = 1;
    SubscriptionId next_sub_id_ = 1;
    std::unordered_map<uint64_t, Record> records_;
    std::unordered_map<SubscriptionId, uint64_t> sub_to_entity_;
};

} // namespace pui
