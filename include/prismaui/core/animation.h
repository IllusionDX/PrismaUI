#pragma once

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "prismaui/core/types.h"

namespace prismaui {

/// Framerate-independent exponential damping: converges smoothly at 60Hz, 144Hz, or 240Hz.
/// Sets `still_active = true` while not yet settled within `epsilon`.
inline float exp_damp(float current, float target, float speed, float dt,
                      bool& still_active, float epsilon = 0.002f) {
    float diff = target - current;
    if (std::abs(diff) <= epsilon) {
        return target;
    }
    still_active = true;
    float factor = 1.0f - std::exp(-std::max(0.0f, speed) * std::clamp(dt, 0.0f, 0.1f));
    float next = current + diff * factor;
    if (std::abs(target - next) <= epsilon) {
        return target;
    }
    return next;
}

inline Color exp_damp_color(Color cur, Color target, float speed, float dt,
                            bool& still_active, float epsilon = 0.002f) {
    Color out{};
    out.r = exp_damp(cur.r, target.r, speed, dt, still_active, epsilon);
    out.g = exp_damp(cur.g, target.g, speed, dt, still_active, epsilon);
    out.b = exp_damp(cur.b, target.b, speed, dt, still_active, epsilon);
    out.a = exp_damp(cur.a, target.a, speed, dt, still_active, epsilon);
    return out;
}

/// Per-surface (zero-singleton, VST3-safe) transition state store.
/// Tracks animated values by stable element ID and reports whether the render loop
/// can sleep at 0% CPU/GPU once all transitions have converged.
class TransitionStore {
public:
    void begin_frame() {
        active_this_frame_ = false;
        ++frame_generation_;
    }

    Color damp_color(uint64_t key, Color target, float speed, float dt) {
        auto it = colors_.find(key);
        if (it == colors_.end()) {
            colors_.emplace(key, ColorEntry{target, frame_generation_});
            return target;
        }
        it->second.last_seen = frame_generation_;
        bool active = false;
        it->second.value = exp_damp_color(it->second.value, target, speed, dt, active);
        if (active) active_this_frame_ = true;
        return it->second.value;
    }

    float damp_float(uint64_t key, float target, float speed, float dt) {
        auto it = floats_.find(key);
        if (it == floats_.end()) {
            floats_.emplace(key, FloatEntry{target, frame_generation_});
            return target;
        }
        it->second.last_seen = frame_generation_;
        bool active = false;
        it->second.value = exp_damp(it->second.value, target, speed, dt, active);
        if (active) active_this_frame_ = true;
        return it->second.value;
    }

    void end_frame() {
        // Evict stale entries not touched for > 2 frames
        for (auto it = colors_.begin(); it != colors_.end();) {
            if (frame_generation_ - it->second.last_seen > 2) it = colors_.erase(it);
            else ++it;
        }
        for (auto it = floats_.begin(); it != floats_.end();) {
            if (frame_generation_ - it->second.last_seen > 2) it = floats_.erase(it);
            else ++it;
        }
    }

    bool has_active_animations() const { return active_this_frame_; }

private:
    struct ColorEntry { Color value{}; uint64_t last_seen = 0; };
    struct FloatEntry { float value = 0.0f; uint64_t last_seen = 0; };

    std::unordered_map<uint64_t, ColorEntry> colors_;
    std::unordered_map<uint64_t, FloatEntry> floats_;
    uint64_t frame_generation_ = 0;
    bool active_this_frame_ = false;
};

} // namespace prismaui
