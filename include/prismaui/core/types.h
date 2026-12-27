#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pui {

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

struct Edges {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    static constexpr Edges all(float v) { return {v, v, v, v}; }
    static constexpr Edges xy(float h, float v) { return {h, v, h, v}; }
    constexpr float horizontal() const { return left + right; }
    constexpr float vertical() const { return top + bottom; }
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

// Color helpers: rgb(0x1E1E1E), rgba(0x5B8DD6FF)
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
    // Simple non-constexpr fallback if needed; keep rgba/rgb primary in headers.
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

} // namespace pui
