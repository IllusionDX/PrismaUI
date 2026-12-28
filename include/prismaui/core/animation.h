#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "prismaui/core/types.h"

namespace prismaui {

// Framerate-independent exponential damping: converges smoothly at 60Hz, 144Hz, or 240Hz.
// Sets `still_active = true` while not yet settled within `epsilon`.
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

// Parametric 1D cubic Bezier timing curve `P0=(0,0), P1=(x1,y1), P2=(x2,y2), P3=(1,1)`.
// `x1` and `x2` are clamped to `[0, 1]` to keep `x(u)` monotonic, while `y1` and `y2` may exceed `[0, 1]`
// to express overshoot / anticipation curves.
struct CubicBezier {
    float x1 = 0.25f;
    float y1 = 0.10f;
    float x2 = 0.25f;
    float y2 = 1.00f;

    constexpr CubicBezier() noexcept = default;
    constexpr CubicBezier(float cx1, float cy1, float cx2, float cy2) noexcept
        : x1(cx1 < 0.0f ? 0.0f : (cx1 > 1.0f ? 1.0f : cx1))
        , y1(cy1)
        , x2(cx2 < 0.0f ? 0.0f : (cx2 > 1.0f ? 1.0f : cx2))
        , y2(cy2) {}

    static constexpr CubicBezier linear() noexcept      { return {0.0f, 0.0f, 1.0f, 1.0f}; }
    static constexpr CubicBezier ease() noexcept        { return {0.25f, 0.10f, 0.25f, 1.0f}; }
    static constexpr CubicBezier ease_in() noexcept     { return {0.42f, 0.0f, 1.0f, 1.0f}; }
    static constexpr CubicBezier ease_out() noexcept    { return {0.0f, 0.0f, 0.58f, 1.0f}; }
    static constexpr CubicBezier ease_in_out() noexcept { return {0.42f, 0.0f, 0.58f, 1.0f}; }
    static constexpr CubicBezier ease_out_back() noexcept { return {0.34f, 1.56f, 0.64f, 1.0f}; }

    constexpr bool operator==(const CubicBezier&) const noexcept = default;

    float sample(float t) const noexcept {
        if (t <= 0.0f) return 0.0f;
        if (t >= 1.0f) return 1.0f;
        if (x1 == y1 && x2 == y2) return t;
        const float u = solve_curve_u(t);
        return eval_y(u);
    }

    float sample_derivative(float t) const noexcept {
        const float tc = std::clamp(t, 0.0f, 1.0f);
        if (x1 == y1 && x2 == y2) return 1.0f;
        const float u = solve_curve_u(tc);
        const float dx = eval_dx(u);
        const float dy = eval_dy(u);
        if (std::fabs(dx) < 1e-6f) return 0.0f;
        return dy / dx;
    }

private:
    constexpr float eval_x(float u) const noexcept {
        const float ax = 3.0f * x1 - 3.0f * x2 + 1.0f;
        const float bx = 3.0f * x2 - 6.0f * x1;
        const float cx = 3.0f * x1;
        return ((ax * u + bx) * u + cx) * u;
    }

    constexpr float eval_y(float u) const noexcept {
        const float ay = 3.0f * y1 - 3.0f * y2 + 1.0f;
        const float by = 3.0f * y2 - 6.0f * y1;
        const float cy = 3.0f * y1;
        return ((ay * u + by) * u + cy) * u;
    }

    constexpr float eval_dx(float u) const noexcept {
        const float ax = 3.0f * x1 - 3.0f * x2 + 1.0f;
        const float bx = 3.0f * x2 - 6.0f * x1;
        const float cx = 3.0f * x1;
        return (3.0f * ax * u + 2.0f * bx) * u + cx;
    }

    constexpr float eval_dy(float u) const noexcept {
        const float ay = 3.0f * y1 - 3.0f * y2 + 1.0f;
        const float by = 3.0f * y2 - 6.0f * y1;
        const float cy = 3.0f * y1;
        return (3.0f * ay * u + 2.0f * by) * u + cy;
    }

    float solve_curve_u(float x) const noexcept {
        float u = x;
        for (int i = 0; i < 8; ++i) {
            const float err = eval_x(u) - x;
            if (std::fabs(err) < 1e-6f) return u;
            const float dx = eval_dx(u);
            if (std::fabs(dx) < 1e-6f) break;
            u = std::clamp(u - err / dx, 0.0f, 1.0f);
        }
        // Guaranteed-convergent bisection fallback when slope approaches zero near endpoints.
        float lo = 0.0f;
        float hi = 1.0f;
        u = std::clamp(u, lo, hi);
        for (int i = 0; i < 14; ++i) {
            const float val = eval_x(u);
            if (std::fabs(val - x) < 1e-6f) return u;
            if (x > val) lo = u;
            else hi = u;
            u = 0.5f * (lo + hi);
        }
        return u;
    }
};

enum class EasingKind : uint8_t {
    Linear = 0,
    Ease = 1,
    EaseIn = 2,
    EaseOut = 3,
    EaseInOut = 4,
    EaseInQuad = 5,
    EaseOutQuad = 6,
    EaseInOutQuad = 7,
    EaseOutCubic = 8,
    EaseInOutCubic = 9,
    EaseOutBack = 10,
    CustomBezier = 11
};

struct EasingCurve {
    EasingKind kind = EasingKind::EaseOut;
    CubicBezier bezier = CubicBezier::ease_out();

    constexpr EasingCurve() noexcept = default;
    constexpr explicit EasingCurve(EasingKind k) noexcept : kind(k) {}
    constexpr explicit EasingCurve(CubicBezier b) noexcept : kind(EasingKind::CustomBezier), bezier(b) {}

    static constexpr EasingCurve linear() noexcept         { return EasingCurve(EasingKind::Linear); }
    static constexpr EasingCurve ease() noexcept           { return EasingCurve(EasingKind::Ease); }
    static constexpr EasingCurve ease_in() noexcept        { return EasingCurve(EasingKind::EaseIn); }
    static constexpr EasingCurve ease_out() noexcept       { return EasingCurve(EasingKind::EaseOut); }
    static constexpr EasingCurve ease_in_out() noexcept    { return EasingCurve(EasingKind::EaseInOut); }
    static constexpr EasingCurve ease_out_cubic() noexcept { return EasingCurve(EasingKind::EaseOutCubic); }
    static constexpr EasingCurve ease_out_back() noexcept  { return EasingCurve(EasingKind::EaseOutBack); }
    static constexpr EasingCurve cubic_bezier(float x1, float y1, float x2, float y2) noexcept {
        return EasingCurve(CubicBezier(x1, y1, x2, y2));
    }

    constexpr bool operator==(const EasingCurve&) const noexcept = default;

    float evaluate(float t) const noexcept {
        if (t <= 0.0f) return 0.0f;
        if (t >= 1.0f) return 1.0f;
        switch (kind) {
            case EasingKind::Linear:
                return t;
            case EasingKind::Ease:
                return CubicBezier::ease().sample(t);
            case EasingKind::EaseIn:
                return CubicBezier::ease_in().sample(t);
            case EasingKind::EaseOut:
                return CubicBezier::ease_out().sample(t);
            case EasingKind::EaseInOut:
                return CubicBezier::ease_in_out().sample(t);
            case EasingKind::EaseInQuad:
                return t * t;
            case EasingKind::EaseOutQuad:
                return 1.0f - (1.0f - t) * (1.0f - t);
            case EasingKind::EaseInOutQuad:
                return (t < 0.5f) ? (2.0f * t * t) : (1.0f - 2.0f * (1.0f - t) * (1.0f - t));
            case EasingKind::EaseOutCubic: {
                const float inv = 1.0f - t;
                return 1.0f - inv * inv * inv;
            }
            case EasingKind::EaseInOutCubic: {
                if (t < 0.5f) return 4.0f * t * t * t;
                const float inv = -2.0f * t + 2.0f;
                return 1.0f - (inv * inv * inv) * 0.5f;
            }
            case EasingKind::EaseOutBack: {
                constexpr float c1 = 1.70158f;
                constexpr float c3 = c1 + 1.0f;
                const float tm1 = t - 1.0f;
                return 1.0f + c3 * tm1 * tm1 * tm1 + c1 * tm1 * tm1;
            }
            case EasingKind::CustomBezier:
                return bezier.sample(t);
        }
        return t;
    }
};

// Second-order damped harmonic oscillator parameters (`m * x'' + c * x' + k * (x - target) = 0`).
struct SpringConfig {
    float stiffness = 280.0f;
    float damping = 26.0f;
    float mass = 1.0f;
    float rest_displacement = 0.001f;
    float rest_velocity = 0.005f;

    static constexpr SpringConfig gentle() noexcept { return {120.0f, 16.0f, 1.0f, 0.001f, 0.005f}; }
    static constexpr SpringConfig snappy() noexcept { return {320.0f, 28.0f, 1.0f, 0.001f, 0.005f}; }
    static constexpr SpringConfig bouncy() noexcept { return {260.0f, 14.0f, 1.0f, 0.001f, 0.005f}; }
    static constexpr SpringConfig stiff() noexcept  { return {480.0f, 38.0f, 1.0f, 0.001f, 0.005f}; }

    static SpringConfig critically_damped(float angular_frequency, float mass_val = 1.0f) noexcept {
        const float m = std::max(1e-4f, mass_val);
        const float w0 = std::max(0.1f, angular_frequency);
        return {m * w0 * w0, 2.0f * m * w0, m, 0.001f, 0.005f};
    }

    float damping_ratio() const noexcept {
        const float m = std::max(1e-4f, mass);
        const float k = std::max(1e-4f, stiffness);
        const float c = std::max(0.0f, damping);
        return c / (2.0f * std::sqrt(k * m));
    }

    constexpr bool operator==(const SpringConfig&) const noexcept = default;
};

struct SpringState {
    float value = 0.0f;
    float velocity = 0.0f;
};

// Exact closed-form analytical step of a damped harmonic oscillator over `dt` seconds.
// Unconditionally stable for arbitrary `dt` across underdamped (`zeta < 1`), critically damped
// (`zeta == 1`), and overdamped (`zeta > 1`) regimes while preserving continuous velocity across
// mid-flight target changes.
inline float step_spring(SpringState& state, float target, const SpringConfig& cfg,
                         float dt, bool& still_active) noexcept {
    const double x0 = static_cast<double>(state.value) - static_cast<double>(target);
    const double v0 = static_cast<double>(state.velocity);
    const double rest_x = std::max(1e-7, static_cast<double>(cfg.rest_displacement));
    const double rest_v = std::max(1e-7, static_cast<double>(cfg.rest_velocity));

    if (std::fabs(x0) <= rest_x && std::fabs(v0) <= rest_v) {
        state.value = target;
        state.velocity = 0.0f;
        return target;
    }

    if (dt <= 0.0f) {
        still_active = true;
        return state.value;
    }

    const double h = std::min(static_cast<double>(dt), 1.0);
    const double m = std::max(1e-5, static_cast<double>(cfg.mass));
    const double k = std::max(1e-5, static_cast<double>(cfg.stiffness));
    const double c = std::max(0.0, static_cast<double>(cfg.damping));

    const double omega0 = std::sqrt(k / m);
    const double zeta = c / (2.0 * std::sqrt(k * m));

    double x1 = 0.0;
    double v1 = 0.0;

    if (zeta < 1.0 - 1e-5) {
        // Underdamped oscillator: oscillating exponential envelope.
        const double omega_d = omega0 * std::sqrt(1.0 - zeta * zeta);
        const double decay = std::exp(-zeta * omega0 * h);
        const double cos_d = std::cos(omega_d * h);
        const double sin_d = std::sin(omega_d * h);
        const double b = (v0 + zeta * omega0 * x0) / omega_d;
        x1 = decay * (x0 * cos_d + b * sin_d);
        v1 = decay * ((b * omega_d - zeta * omega0 * x0) * cos_d -
                      (x0 * omega_d + zeta * omega0 * b) * sin_d);
    } else if (zeta > 1.0 + 1e-5) {
        // Overdamped oscillator: two distinct real negative roots.
        const double root_term = omega0 * std::sqrt(zeta * zeta - 1.0);
        const double r1 = -zeta * omega0 + root_term;
        const double r2 = -zeta * omega0 - root_term;
        const double c2 = (v0 - r1 * x0) / (r2 - r1);
        const double c1 = x0 - c2;
        const double e1 = std::exp(r1 * h);
        const double e2 = std::exp(r2 * h);
        x1 = c1 * e1 + c2 * e2;
        v1 = c1 * r1 * e1 + c2 * r2 * e2;
    } else {
        // Critically damped oscillator (`zeta ~= 1`): fastest convergence without overshoot.
        const double decay = std::exp(-omega0 * h);
        const double b = v0 + omega0 * x0;
        x1 = decay * (x0 + b * h);
        v1 = decay * (v0 - b * omega0 * h);
    }

    if (std::fabs(x1) <= rest_x && std::fabs(v1) <= rest_v) {
        state.value = target;
        state.velocity = 0.0f;
        return target;
    }

    still_active = true;
    state.value = static_cast<float>(static_cast<double>(target) + x1);
    state.velocity = static_cast<float>(v1);
    return state.value;
}

// Per-surface (zero-singleton, multi-instance plugin safe) transition state store.
// Tracks damped, Bezier-tweened, and spring-animated values by stable element ID and reports whether
// the render loop can sleep at 0% CPU/GPU once all active animations have settled.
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

    float tween_float(uint64_t key, float target, float duration_sec,
                      EasingCurve curve, float dt, float epsilon = 1e-4f) {
        auto it = tweens_.find(key);
        if (it == tweens_.end()) {
            tweens_.emplace(key, TweenEntry{target, target, target, 1.0f, frame_generation_});
            return target;
        }
        auto& entry = it->second;
        entry.last_seen = frame_generation_;
        if (std::fabs(entry.target - target) > epsilon) {
            entry.start = entry.current;
            entry.target = target;
            entry.elapsed = 0.0f;
        }
        const float dur = std::max(0.0f, duration_sec);
        if (dur <= 1e-5f || std::fabs(entry.target - entry.start) <= epsilon) {
            entry.current = target;
            entry.elapsed = dur;
            return target;
        }
        if (entry.elapsed < dur) {
            entry.elapsed = std::min(dur, entry.elapsed + std::max(0.0f, dt));
            const float progress = entry.elapsed / dur;
            const float eased = curve.evaluate(progress);
            entry.current = entry.start + (entry.target - entry.start) * eased;
            if (entry.elapsed < dur) {
                active_this_frame_ = true;
            } else {
                entry.current = entry.target;
            }
        } else {
            entry.current = entry.target;
        }
        return entry.current;
    }

    Color tween_color(uint64_t key_base, Color target, float duration_sec,
                      EasingCurve curve, float dt) {
        Color out{};
        out.r = tween_float(key_base ^ 0x101ull, target.r, duration_sec, curve, dt);
        out.g = tween_float(key_base ^ 0x202ull, target.g, duration_sec, curve, dt);
        out.b = tween_float(key_base ^ 0x303ull, target.b, duration_sec, curve, dt);
        out.a = tween_float(key_base ^ 0x404ull, target.a, duration_sec, curve, dt);
        return out;
    }

    float spring_float(uint64_t key, float target, const SpringConfig& cfg, float dt) {
        auto it = springs_.find(key);
        if (it == springs_.end()) {
            springs_.emplace(key, SpringEntry{{target, 0.0f}, frame_generation_});
            return target;
        }
        it->second.last_seen = frame_generation_;
        bool active = false;
        const float val = step_spring(it->second.state, target, cfg, dt, active);
        if (active) active_this_frame_ = true;
        return val;
    }

    Vec2 spring_vec2(uint64_t key_base, Vec2 target, const SpringConfig& cfg, float dt) {
        return {
            spring_float(key_base ^ 0xA11ull, target.x, cfg, dt),
            spring_float(key_base ^ 0xB22ull, target.y, cfg, dt)
        };
    }

    Color spring_color(uint64_t key_base, Color target, const SpringConfig& cfg, float dt) {
        Color out{};
        out.r = std::clamp(spring_float(key_base ^ 0x501ull, target.r, cfg, dt), 0.0f, 1.0f);
        out.g = std::clamp(spring_float(key_base ^ 0x602ull, target.g, cfg, dt), 0.0f, 1.0f);
        out.b = std::clamp(spring_float(key_base ^ 0x703ull, target.b, cfg, dt), 0.0f, 1.0f);
        out.a = std::clamp(spring_float(key_base ^ 0x804ull, target.a, cfg, dt), 0.0f, 1.0f);
        return out;
    }

    float spring_velocity(uint64_t key) const noexcept {
        auto it = springs_.find(key);
        return (it != springs_.end()) ? it->second.state.velocity : 0.0f;
    }

    void end_frame() {
        auto evict_stale = [&](auto& map) {
            for (auto it = map.begin(); it != map.end();) {
                if (frame_generation_ - it->second.last_seen > 2) it = map.erase(it);
                else ++it;
            }
        };
        evict_stale(colors_);
        evict_stale(floats_);
        evict_stale(tweens_);
        evict_stale(springs_);
    }

    bool has_active_animations() const noexcept { return active_this_frame_; }

private:
    struct ColorEntry  { Color value{}; uint64_t last_seen = 0; };
    struct FloatEntry  { float value = 0.0f; uint64_t last_seen = 0; };
    struct TweenEntry  { float start = 0.0f; float current = 0.0f; float target = 0.0f; float elapsed = 0.0f; uint64_t last_seen = 0; };
    struct SpringEntry { SpringState state{}; uint64_t last_seen = 0; };

    std::unordered_map<uint64_t, ColorEntry> colors_;
    std::unordered_map<uint64_t, FloatEntry> floats_;
    std::unordered_map<uint64_t, TweenEntry> tweens_;
    std::unordered_map<uint64_t, SpringEntry> springs_;
    uint64_t frame_generation_ = 0;
    bool active_this_frame_ = false;
};

} // namespace prismaui
