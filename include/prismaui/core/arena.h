#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

namespace pui {

/// Fast per-frame bump allocator (Clay-style) so layout nodes and transient UI data
/// incur zero heap allocations during steady-state frames.
class FrameArena {
public:
    explicit FrameArena(size_t initial_block_bytes = 64 * 1024)
        : block_size_(initial_block_bytes) {}

    ~FrameArena() { reset(); }

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) {
        if (bytes == 0) bytes = 1;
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

    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        return ::new (mem) T(std::forward<Args>(args)...);
    }

    void reset() {
        for (auto& b : blocks_) b.used = 0;
        current_block_ = 0;
    }

    size_t bytes_used() const {
        size_t total = 0;
        for (size_t i = 0; i < blocks_.size(); ++i) {
            total += blocks_[i].used;
        }
        return total;
    }

private:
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
    std::vector<Block> blocks_;
};

} // namespace pui
