#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace prismaui {

struct Modifiers {
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false; // Win key on Windows/Linux, Command key on macOS, Meta on Web
};

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
};

struct Size {
    float width = 0.0f;
    float height = 0.0f;

    constexpr bool operator==(Size o) const noexcept { return width == o.width && height == o.height; }
    constexpr bool operator!=(Size o) const noexcept { return !(*this == o); }
};

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    constexpr float left() const { return x; }
    constexpr float top() const { return y; }
    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    constexpr Vec2 origin() const { return {x, y}; }
    constexpr Size size() const { return {w, h}; }
    constexpr bool empty() const { return w <= 0.0f || h <= 0.0f; }

    constexpr bool contains(Vec2 p) const {
        return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h;
    }

    Rect intersect(Rect o) const {
        float nx0 = std::max(x, o.x);
        float ny0 = std::max(y, o.y);
        float nx1 = std::min(right(), o.right());
        float ny1 = std::min(bottom(), o.bottom());
        if (nx1 <= nx0 || ny1 <= ny0) return {};
        return {nx0, ny0, nx1 - nx0, ny1 - ny0};
    }
};

/// 2x3 affine 2D transform matrix:
///   x' = m00 * x + m01 * y + tx
///   y' = m10 * x + m11 * y + ty
struct Affine2D {
    float m00 = 1.0f;
    float m01 = 0.0f;
    float tx  = 0.0f;
    float m10 = 0.0f;
    float m11 = 1.0f;
    float ty  = 0.0f;

    static constexpr Affine2D identity() noexcept { return {}; }

    static constexpr Affine2D translation(float dx, float dy) noexcept {
        return {1.0f, 0.0f, dx, 0.0f, 1.0f, dy};
    }

    static constexpr Affine2D scale(float sx, float sy) noexcept {
        return {sx, 0.0f, 0.0f, 0.0f, sy, 0.0f};
    }

    static Affine2D rotation(float radians) noexcept {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return {c, -s, 0.0f, s, c, 0.0f};
    }

    static Affine2D rotation_around(float radians, Vec2 pivot) noexcept {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return {
            c, -s, pivot.x - c * pivot.x + s * pivot.y,
            s,  c, pivot.y - s * pivot.x - c * pivot.y
        };
    }

    constexpr Vec2 apply(Vec2 p) const noexcept {
        return {m00 * p.x + m01 * p.y + tx, m10 * p.x + m11 * p.y + ty};
    }

    /// Composes `this * child` (applies `child` first, then `this`).
    constexpr Affine2D then(const Affine2D& child) const noexcept {
        return {
            m00 * child.m00 + m01 * child.m10,
            m00 * child.m01 + m01 * child.m11,
            m00 * child.tx  + m01 * child.ty + tx,
            m10 * child.m00 + m11 * child.m10,
            m10 * child.m01 + m11 * child.m11,
            m10 * child.tx  + m11 * child.ty + ty
        };
    }

    constexpr Affine2D inverse() const noexcept {
        const float det = m00 * m11 - m01 * m10;
        if (det > -1e-8f && det < 1e-8f) return identity();
        const float inv_det = 1.0f / det;
        const float i00 =  m11 * inv_det;
        const float i01 = -m01 * inv_det;
        const float i10 = -m10 * inv_det;
        const float i11 =  m00 * inv_det;
        return {
            i00, i01, -(i00 * tx + i01 * ty),
            i10, i11, -(i10 * tx + i11 * ty)
        };
    }

    bool is_identity(float eps = 1e-4f) const noexcept {
        return std::fabs(m00 - 1.0f) <= eps && std::fabs(m01) <= eps && std::fabs(tx) <= eps &&
               std::fabs(m10) <= eps && std::fabs(m11 - 1.0f) <= eps && std::fabs(ty) <= eps;
    }

    bool is_axis_aligned() const noexcept {
        return std::fabs(m01) <= 1e-5f && std::fabs(m10) <= 1e-5f && m00 > 0.0f && m11 > 0.0f;
    }

    float uniform_scale() const noexcept {
        return std::sqrt(0.5f * (m00 * m00 + m01 * m01 + m10 * m10 + m11 * m11));
    }

    Rect apply_aabb(Rect r) const noexcept {
        if (r.empty()) return {};
        const Vec2 p0 = apply({r.x, r.y});
        const Vec2 p1 = apply({r.right(), r.y});
        const Vec2 p2 = apply({r.right(), r.bottom()});
        const Vec2 p3 = apply({r.x, r.bottom()});
        const float min_x = std::min({p0.x, p1.x, p2.x, p3.x});
        const float min_y = std::min({p0.y, p1.y, p2.y, p3.y});
        const float max_x = std::max({p0.x, p1.x, p2.x, p3.x});
        const float max_y = std::max({p0.y, p1.y, p2.y, p3.y});
        return {min_x, min_y, max_x - min_x, max_y - min_y};
    }
};

struct Edges {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    static constexpr Edges all(float v) { return {v, v, v, v}; }
    static constexpr Edges xy(float h, float v) { return {h, v, h, v}; }
    constexpr float horizontal() const { return left + right; }
    constexpr float vertical() const { return top + bottom; }
    constexpr bool any_positive() const { return left > 0.0f || top > 0.0f || right > 0.0f || bottom > 0.0f; }
    constexpr bool is_uniform() const {
        return left == top && top == right && right == bottom;
    }
};

struct Corners {
    float tl = 0.0f;
    float tr = 0.0f;
    float br = 0.0f;
    float bl = 0.0f;

    static constexpr Corners all(float r) { return {r, r, r, r}; }
};

struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;

    constexpr bool is_transparent() const { return a <= 0.0001f; }
    constexpr Color with_alpha(float alpha) const { return {r, g, b, alpha}; }
    constexpr Color mul_alpha(float scale) const { return {r, g, b, a * scale}; }

    uint32_t to_rgba8() const {
        auto u = [](float v) -> uint32_t {
            float c = std::clamp(v, 0.0f, 1.0f);
            return static_cast<uint32_t>(std::lround(c * 255.0f));
        };
        return u(r) | (u(g) << 8) | (u(b) << 16) | (u(a) << 24);
    }

    static constexpr Color transparent() { return {0, 0, 0, 0}; }
};

constexpr Color rgb(uint32_t hex) {
    return {
        static_cast<float>((hex >> 16) & 0xFF) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
        static_cast<float>(hex & 0xFF) / 255.0f,
        1.0f
    };
}

constexpr Color rgba(uint32_t hex) {
    return {
        static_cast<float>((hex >> 24) & 0xFF) / 255.0f,
        static_cast<float>((hex >> 16) & 0xFF) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
        static_cast<float>(hex & 0xFF) / 255.0f
    };
}

constexpr Color hsla(float h_deg, float s, float l, float a = 1.0f) {
    float c = (1.0f - (l * 2.0f - 1.0f < 0 ? -(l * 2.0f - 1.0f) : (l * 2.0f - 1.0f))) * s;
    float hp = h_deg / 60.0f;
    while (hp < 0.0f) hp += 6.0f;
    while (hp >= 6.0f) hp -= 6.0f;
    float mod2 = hp - 2.0f * static_cast<int>(hp * 0.5f);
    float x = c * (1.0f - (mod2 - 1.0f < 0 ? -(mod2 - 1.0f) : (mod2 - 1.0f)));
    float m = l - c * 0.5f;
    float r = 0, g = 0, b = 0;
    if (hp < 1)      { r = c; g = x; }
    else if (hp < 2) { r = x; g = c; }
    else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; }
    else if (hp < 5) { r = x; b = c; }
    else             { r = c; b = x; }
    return {r + m, g + m, b + m, a};
}

inline namespace literals {

constexpr float operator""_px(long double v) noexcept { return static_cast<float>(v); }
constexpr float operator""_px(unsigned long long v) noexcept { return static_cast<float>(v); }
constexpr Color operator""_rgb(unsigned long long hex) noexcept { return rgb(static_cast<uint32_t>(hex)); }
constexpr Color operator""_rgba(unsigned long long hex) noexcept { return rgba(static_cast<uint32_t>(hex)); }

} // namespace literals

} // namespace prismaui
