#include "app/planet.h"

#include <windows.h>
#include <ppl.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "app/app.h"

namespace ly::app {

namespace {
constexpr float PI = 3.14159265f, RAD = PI / 180;

struct V3 {
    float x, y, z;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 norm(V3 a) { return a * (1 / std::sqrt(std::max(1e-12f, dot(a, a)))); }
float step(float a, float b, float x) {
    x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

float hash(int x, int y, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xffffff) / 16777215.0f;
}
float noise3(V3 p) {
    float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    int i = static_cast<int>(fx), j = static_cast<int>(fy), k = static_cast<int>(fz);
    float u = p.x - fx, v = p.y - fy, w = p.z - fz;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    w = w * w * (3 - 2 * w);
    auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
    return mix(mix(mix(hash(i, j, k), hash(i + 1, j, k), u), mix(hash(i, j + 1, k), hash(i + 1, j + 1, k), u), v),
               mix(mix(hash(i, j, k + 1), hash(i + 1, j, k + 1), u), mix(hash(i, j + 1, k + 1), hash(i + 1, j + 1, k + 1), u), v), w);
}
float fbm(V3 p, int oct) {
    float s = 0, a = 0.5f, t = 0;
    for (int i = 0; i < oct; ++i) {
        s += a * noise3(p);
        t += a;
        a *= 0.52f;
        p = V3{p.x * 2.03f + 11.3f, p.y * 2.03f + 4.7f, p.z * 2.03f + 7.9f};
    }
    return s / t;
}

V3 cube_dir(int f, float u, float v) {
    switch (f) {
    case 0: return norm({1, v, u});
    case 1: return norm({-1, v, u});
    case 2: return norm({u, 1, v});
    case 3: return norm({u, -1, v});
    case 4: return norm({u, v, 1});
    default: return norm({u, v, -1});
    }
}
}

std::shared_ptr<Planet> Planet::make(App& a) {
    static std::weak_ptr<Planet> kept;
    if (auto p = kept.lock()) return p;
    auto p = std::make_shared<Planet>();
    kept = p;
    a.bg([p] { p->build(); });
    return p;
}

void Planet::build() {
    for (auto& f : face_) f.resize(static_cast<size_t>(S * S));
    std::array<std::vector<float>, 6> height;
    for (auto& h : height) h.resize(static_cast<size_t>(S * S));
    auto at = [](int i) { return (static_cast<float>(i) + 0.5f) / S * 2 - 1; };
    auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };

    concurrency::parallel_for(0, 6 * S, [&](int row) {
        int f = row / S, y = row % S;
        for (int x = 0; x < S; ++x) {
            V3 p = cube_dir(f, at(x), at(y));
            float wa = fbm(p * 7, 5) - 0.5f, wb = fbm(p * 7 + V3{31, 5, 17}, 5) - 0.5f;
            float lat = std::asin(std::clamp(p.y, -1.0f, 1.0f)) / RAD, lon = std::atan2(p.x, p.z) / RAD;
            float la = lat + wa * 11, lo = lon + wb * 11 / std::max(0.35f, std::cos(lat * RAD));
            lo = lo > 180 ? lo - 360 : lo < -180 ? lo + 360 : lo;
            float rough = fbm(p * 13, 5), fine = fbm(p * 46 + V3{3, 8, 1}, 3), ridge = 1 - std::fabs(fbm(p * 9 + V3{9, 2, 4}, 5) * 2 - 1);
            bool south = lat < -68 + wa * 16, land = south || earth_land(lo, la);
            bool ice = south || lat > 78 + wa * 26 || (land && lat > 60 && lon > -60 && lon < -18);
            float dry = step(38, 26, std::fabs(lat - 1)) * step(9, 17, std::fabs(lat)) * step(0.40f, 0.60f, fbm(p * 2.2f + V3{5, 1, 2}, 3) + (lon > -18 && lon < 62 && lat > 8 ? 0.3f : 0.0f));
            float shade = land ? 0.17f + 0.20f * rough + 0.10f * fine + 0.30f * dry : 0.030f + 0.022f * rough;
            if (ice) shade = 0.72f + 0.22f * fine;
            float live = step(0.50f, 0.68f, fbm(p * 8 + V3{2, 7, 5}, 4)) * step(62, 48, lat) * step(-42, -30, lat) * (1 - 0.8f * dry) * (lat > 18 ? 1.0f : 0.55f);
            if (lon > -12 && lon < 40 && lat > 40 && lat < 58) live = std::max(live, 0.55f + 0.45f * step(0.4f, 0.6f, fine));
            float grain = hash(x + f * 1000, y, 77), city = land && !ice ? live * (grain > 0.90f ? 0.5f + 5 * (grain - 0.90f) : 0.05f * fine) : 0;
            V3 q{p.x * 2.1f, p.y * 3.4f, p.z * 2.1f};
            V3 bend{fbm(q * 1.6f + V3{4, 4, 4}, 4), fbm(q * 1.6f + V3{9, 1, 6}, 4), fbm(q * 1.6f + V3{2, 8, 3}, 4)};
            float cl = fbm(q * 1.5f + bend * 3.1f, 6), belt = 0.05f * std::cos(lat * RAD * 6);
            float cloud = step(0.50f, 0.76f, cl + belt) * (0.55f + 0.75f * fbm(p * 34 + bend * 4, 3));
            auto& t = face_[f][static_cast<size_t>(y * S + x)];
            t = {byte(shade), byte(city), byte(land || ice ? 0.0f : 1.0f), byte(cloud), 0, 0, 0, 0};
            height[static_cast<size_t>(f)][static_cast<size_t>(y * S + x)] = (land ? 0.25f + 0.9f * ridge * ridge * rough + 0.22f * fine : 0.0f) + 0.85f * cloud;
        }
    });
    concurrency::parallel_for(0, 6 * S, [&](int row) {
        int f = row / S, y = row % S;
        auto& h = height[static_cast<size_t>(f)];
        auto H = [&](int x, int yy) { return h[static_cast<size_t>(std::clamp(yy, 0, S - 1) * S + std::clamp(x, 0, S - 1))]; };
        for (int x = 0; x < S; ++x) {
            V3 p = cube_dir(f, at(x), at(y)), tu = norm(cube_dir(f, at(x + 1), at(y)) - p), tv = norm(cube_dir(f, at(x), at(y + 1)) - p);
            V3 g = tu * (H(x - 1, y) - H(x + 1, y)) + tv * (H(x, y - 1) - H(x, y + 1));
            auto& t = face_[f][static_cast<size_t>(y * S + x)];
            auto sb = [](float v) { return static_cast<int8_t>(std::clamp(v * 190, -127.0f, 127.0f)); };
            t.dx = sb(g.x);
            t.dy = sb(g.y);
            t.dz = sb(g.z);
        }
    });
    ready_ = true;
}

gfx::Image::Ptr Planet::shot(gfx::RectF r, int w, int h, float radius, const Look& k) const {
    if (!ready_ || w < 1 || h < 1 || radius < 1) return nullptr;
    std::vector<uint32_t> px(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    const float sl = std::sin(k.lat * RAD), cl = std::cos(k.lat * RAD), so = std::sin(k.lon * RAD), co = std::cos(k.lon * RAD);
    auto turn = [&](V3 n) {
        float y = cl * n.y + sl * n.z, q = -sl * n.y + cl * n.z;
        return V3{n.x * co + q * so, y, -n.x * so + q * co};
    };
    const V3 sun{std::cos(k.sun * RAD) * std::cos(k.front * RAD), std::sin(k.sun * RAD) * std::cos(k.front * RAD), std::sin(k.front * RAD)};
    const V3 osun = turn(sun), half = turn(norm(sun + V3{0, 0, 1.02f}));
    static const std::array<uint8_t, 1025> gamma = [] {
        std::array<uint8_t, 1025> g{};
        for (size_t i = 0; i < g.size(); ++i) g[i] = static_cast<uint8_t>(std::pow(static_cast<float>(i) / 1024, 1 / 2.0f) * 255 + 0.5f);
        return g;
    }();

    struct Mix {
        float shade, city, sea, cloud, dx, dy, dz;
    };
    auto look_up = [&](V3 p) {
        float ax = std::fabs(p.x), ay = std::fabs(p.y), az = std::fabs(p.z), u, v;
        int f;
        if (ax >= ay && ax >= az) f = p.x > 0 ? 0 : 1, u = p.z / ax, v = p.y / ax;
        else if (ay >= az) f = p.y > 0 ? 2 : 3, u = p.x / ay, v = p.z / ay;
        else f = p.z > 0 ? 4 : 5, u = p.x / az, v = p.y / az;
        float fx = std::clamp((u + 1) * 0.5f * S - 0.5f, 0.0f, S - 1.001f), fy = std::clamp((v + 1) * 0.5f * S - 0.5f, 0.0f, S - 1.001f);
        int x = static_cast<int>(fx), y = static_cast<int>(fy);
        fx -= static_cast<float>(x);
        fy -= static_cast<float>(y);
        const Texel* t = &face_[f][static_cast<size_t>(y * S + x)];
        const float a = (1 - fx) * (1 - fy), b = fx * (1 - fy), c = (1 - fx) * fy, d = fx * fy;
        const Texel &p0 = t[0], &p1 = t[1], &p2 = t[S], &p3 = t[S + 1];
        auto m = [&](auto Texel::*q) { return a * static_cast<float>(p0.*q) + b * static_cast<float>(p1.*q) + c * static_cast<float>(p2.*q) + d * static_cast<float>(p3.*q); };
        return Mix{m(&Texel::shade) / 255, m(&Texel::city) / 255, m(&Texel::sea) / 255, m(&Texel::cloud) / 255, m(&Texel::dx) / 127, m(&Texel::dy) / 127, m(&Texel::dz) / 127};
    };

    const float sx = r.w / static_cast<float>(w), sy = r.h / static_cast<float>(h), soft = sx / radius;
    concurrency::parallel_for(0, h, [&](int j) {
        uint32_t* out = &px[static_cast<size_t>(j) * static_cast<size_t>(w)];
        const float ny = -(r.y + (static_cast<float>(j) + 0.5f) * sy) / radius;
        for (int i = 0; i < w; ++i) {
            const float nx = (r.x + (static_cast<float>(i) + 0.5f) * sx) / radius, d2 = nx * nx + ny * ny;
            if (d2 > REACH * REACH) continue;
            const float d = std::sqrt(d2);
            float v = 0, a = 0;
            if (d < 1 + soft) {
                const float z = std::sqrt(std::max(0.0f, 1 - d2));
                const V3 p = turn({nx, ny, z});
                const Mix t = look_up(p);
                const float flat = dot(p, osun), lean = flat + (t.dx * osun.x + t.dy * osun.y + t.dz * osun.z) * 0.75f;
                const float day = step(-0.06f, 0.30f, flat), lit = std::max(0.0f, lean) * day;
                float g = t.shade * lit * 1.25f;
                const float s = std::max(0.0f, dot(p, half));
                float spec = s * s;
                spec *= spec;
                spec *= spec;
                spec *= spec;
                g += t.sea * (0.10f * spec + 0.40f * spec * spec * spec) * day;
                g += (0.86f * lit + 0.05f * day - g) * std::min(1.0f, t.cloud);
                g += t.city * (1 - step(-0.16f, 0.06f, flat)) * (1 - 0.75f * std::min(1.0f, t.cloud)) * 0.95f;
                const float rim = (1 - z) * (1 - z) * (1 - z);
                g += rim * 0.50f * step(-0.25f, 0.5f, flat);
                a = std::clamp((1 - d) / soft + 0.5f, 0.0f, 1.0f);
                v = g * k.light;
                v = gamma[static_cast<size_t>(std::clamp(v, 0.0f, 1.0f) * 1024)] / 255.0f * a;
            }
            if (d > 1 - soft) {
                const float e = std::max(0.0f, d - 1), side = step(-0.30f, 0.65f, (nx * sun.x + ny * sun.y) / d), out_glow = side * k.light * (0.62f * std::exp(-e * 60) + 0.22f * std::exp(-e * 17)) * step(REACH, 1.06f, d) * (1 - a);
                v += out_glow;
                a += out_glow;
            }
            const uint32_t c = static_cast<uint32_t>(std::min(1.0f, v) * 255 + 0.5f), al = std::max(c, static_cast<uint32_t>(std::min(1.0f, a) * 255 + 0.5f));
            out[i] = al << 24 | c << 16 | c << 8 | c;
        }
    });
    return gfx::Image::from_pixels(w, h, std::move(px));
}

}
