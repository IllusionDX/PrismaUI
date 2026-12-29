#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace prismaui {

/// Fast per-frame bump allocator so layout nodes, element trees, and transient UI data
/// incur zero heap allocations during steady-state frames.
/// Tracks non-trivially-destructible objects in an intrusive LIFO list and runs their
/// destructors deterministically on `reset()` and `~FrameArena()`.
class FrameArena {
public:
    explicit FrameArena(size_t initial_block_bytes = 64 * 1024)
        : block_size_(initial_block_bytes < 256 ? 256 : initial_block_bytes) {}

    ~FrameArena() { reset(); }

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    FrameArena(FrameArena&& other) noexcept
        : block_size_(other.block_size_)
        , current_block_(other.current_block_)
        , dtor_tail_(other.dtor_tail_)
        , active_destructors_(other.active_destructors_)
        , blocks_(std::move(other.blocks_)) {
        other.current_block_ = 0;
        other.dtor_tail_ = nullptr;
        other.active_destructors_ = 0;
    }

    FrameArena& operator=(FrameArena&& other) noexcept {
        if (this != &other) {
            reset();
            block_size_ = other.block_size_;
            current_block_ = other.current_block_;
            dtor_tail_ = other.dtor_tail_;
            active_destructors_ = other.active_destructors_;
            blocks_ = std::move(other.blocks_);
            other.current_block_ = 0;
            other.dtor_tail_ = nullptr;
            other.active_destructors_ = 0;
        }
        return *this;
    }

    void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) {
        if (bytes == 0) bytes = 1;
        if (alignment == 0) alignment = alignof(std::max_align_t);
        if (current_block_ >= blocks_.size()) {
            add_block(bytes + alignment);
        }
        for (;;) {
            Block& b = blocks_[current_block_];
            uintptr_t base = reinterpret_cast<uintptr_t>(b.data.get());
            uintptr_t cur = base + b.used;
            uintptr_t aligned = (cur + alignment - 1) & ~(alignment - 1);
            size_t next_used = static_cast<size_t>(aligned - base) + bytes;
            if (next_used <= b.capacity) {
                b.used = next_used;
                return reinterpret_cast<void*>(aligned);
            }
            ++current_block_;
            if (current_block_ >= blocks_.size()) {
                add_block(bytes + alignment);
            }
        }
    }

    /// Constructs `T` inside the arena and registers its destructor if `!std::is_trivially_destructible_v<T>`.
    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        T* obj = ::new (mem) T(std::forward<Args>(args)...);
        if constexpr (!std::is_trivially_destructible_v<T>) {
            void* node_mem = allocate(sizeof(DestructorNode), alignof(DestructorNode));
            auto* node = ::new (node_mem) DestructorNode{
                [](void* p) { static_cast<T*>(p)->~T(); },
                obj,
                dtor_tail_
            };
            dtor_tail_ = node;
            ++active_destructors_;
        }
        return obj;
    }

    /// Constructs `T` inside the arena WITHOUT registering in `dtor_tail_` (used by RAII smart pointers
    /// like `ElementPtr` whose custom deleter invokes `~T()` directly on scope exit).
    template <typename T, typename... Args>
    T* create_untracked(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        return ::new (mem) T(std::forward<Args>(args)...);
    }

    /// Runs registered non-trivial destructors in reverse construction order (LIFO) and rewinds blocks.
    void reset() noexcept {
        DestructorNode* cur = dtor_tail_;
        dtor_tail_ = nullptr;
        active_destructors_ = 0;
        while (cur) {
            DestructorNode* prev = cur->prev;
            cur->destroy(cur->obj);
            cur = prev;
        }
        for (auto& b : blocks_) b.used = 0;
        current_block_ = 0;
    }

    size_t bytes_used() const noexcept {
        size_t total = 0;
        for (size_t i = 0; i < blocks_.size(); ++i) {
            total += blocks_[i].used;
        }
        return total;
    }

    size_t capacity_bytes() const noexcept {
        size_t total = 0;
        for (const auto& b : blocks_) total += b.capacity;
        return total;
    }

    size_t block_count() const noexcept { return blocks_.size(); }
    size_t pending_destructor_count() const noexcept { return active_destructors_; }

private:
    struct DestructorNode {
        void (*destroy)(void*);
        void* obj;
        DestructorNode* prev;
    };

    struct Block {
        std::unique_ptr<uint8_t[]> data;
        size_t capacity = 0;
        size_t used = 0;
    };

    void add_block(size_t min_bytes) {
        size_t cap = block_size_;
        while (cap < min_bytes) cap *= 2;
        blocks_.push_back({std::make_unique<uint8_t[]>(cap), cap, 0});
    }

    size_t block_size_;
    size_t current_block_ = 0;
    DestructorNode* dtor_tail_ = nullptr;
    size_t active_destructors_ = 0;
    std::vector<Block> blocks_;
};

/// STL-compatible C++17 bump allocator backed by a `FrameArena`.
template <typename T>
class ArenaAllocator {
public:
    using value_type = T;

    explicit ArenaAllocator(FrameArena& arena) noexcept : arena_(&arena) {}

    template <typename U>
    ArenaAllocator(const ArenaAllocator<U>& other) noexcept : arena_(other.arena()) {}

    T* allocate(std::size_t n) {
        return static_cast<T*>(arena_->allocate(n * sizeof(T), alignof(T)));
    }

    void deallocate(T*, std::size_t) noexcept {
        // Memory is reclaimed in bulk when FrameArena::reset() runs at end of frame.
    }

    FrameArena* arena() const noexcept { return arena_; }

    template <typename U>
    bool operator==(const ArenaAllocator<U>& o) const noexcept { return arena_ == o.arena(); }
    template <typename U>
    bool operator!=(const ArenaAllocator<U>& o) const noexcept { return arena_ != o.arena(); }

private:
    FrameArena* arena_;
};

} // namespace prismaui
