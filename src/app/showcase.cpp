#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "app/app.h"
#include "core/format.h"
#include "core/timeutil.h"

namespace ly::app {

namespace {

constexpr double LOOP = 5.6;

double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
double seg(double t, double a, double b) { return clamp01((t - a) / (b - a)); }
float eo(double x) {
    x = clamp01(x);
    return static_cast<float>(1 - (1 - x) * (1 - x) * (1 - x));
}
float eio(double x) {
    x = clamp01(x);
    return static_cast<float>(x < 0.5 ? 4 * x * x * x : 1 - std::pow(-2 * x + 2, 3) / 2);
}
Color ink(float a) { return T().text.with_alpha(a); }

struct Scene {
    const char* key;
    const char* eyebrow;
    const char* title;
    const char* body;
    const char* accent;
};

const Scene SCENES[] = {
    {"roblox", "NEW IN ROBLOX", "Roblox Wrapped",
     "Your year on Roblox as a story. Sign in and scan, or drop in the data file Roblox gives you for the whole story.",
     "#e5484d"},
    {"robux", "NEW IN ROBLOX", "Robux",
     "What you spent and earned, year by year and game by game. Real money stays covered until you click Show.",
     "#22c55e"},
    {"names", "NEW IN ROBLOX", "Names", "Every display name and username you had, and from when to when.", "#a78bfa"},
    {"bans", "NEW IN ROBLOX", "Bans",
     "Bans and warnings with the date, the game, the reason and how long they lasted. Comes from Roblox's data file.",
     "#f59e0b"},
    {"wrapped", "NEW LOOK", "Discord Wrapped",
     "Your year on Discord, told around a black and white planet that locks on to one thing after another.", "#e5e7eb"},
    {"delete", "NEW HERE", "Load all chats",
     "Choose chat now also finds chats with people who aren't your friends anymore, shows who wrote how much, and "
     "opens any chat in Discord.",
     "#ef4444"},
    {"oldchats", "NEW HERE", "Old chats too",
     "Turn it on and the scan also counts chats with people you unfriended and chats you closed. It takes a minute or "
     "two longer.",
     "#a855f7"},
};

const Scene* scene_by(const std::string& k) {
    for (auto& s : SCENES)
        if (k == s.key) return &s;
    return nullptr;
}

void pointer(Canvas& c, float x, float y, float a) {
    if (a <= 0.01f) return;
    const char* d = "M0 0 L0 15 L4 11.5 L6.8 17.5 L9.3 16.4 L6.6 10.6 L11.5 10.6 Z";
    c.fill_svg(d, 12, 18, {x, y, 12, 18}, Color{0, 0, 0, 0.5f * a});
    c.stroke_svg(d, 12, 18, {x, y, 12, 18}, ink(0.95f * a), 1.2f);
}
void ripple(Canvas& c, float x, float y, double p) {
    if (p <= 0 || p >= 1) return;
    c.stroke_ellipse(x, y, 6 + 18 * eo(p), 6 + 18 * eo(p), ink(0.5f * (1 - static_cast<float>(p))), 1.5f);
}

class Showcase : public Widget {
public:
    Showcase(App& a, const Scene& s, double hold) : app_(a), s_(s), hold_(hold) {
        acc_ = Color::hex(s.accent);
        ok_ = add<Button>("Got it", [this] { app_.post([this] { close(); }); }, Button::Primary, nullptr, 36, 110);
        off_ = add<Button>("Don't show these", [this] {
            app_.post([this] {
                app_.v_whats_new.set(false);
                app_.toast("Turn them back on in Settings, General.", glyph::INFO, 5000);
                close();
            });
        }, Button::Ghost, nullptr, 36);
        close_ = add<IconButton>(glyph::CLOSE, [this] { app_.post([this] { close(); }); }, Button::Ghost, 30);
    }
    ~Showcase() override { app_.cancel(timer_); }

    void start() {
        t0_ = mono();
        frame();
    }

    bool wants_mouse() const override { return true; }
    bool focusable() const override { return true; }
    bool on_key(unsigned vk, bool, bool) override {
        if (vk == VK_ESCAPE || vk == VK_RETURN) app_.post([this] { close(); });
        return true;
    }
    void on_up(const MouseEv& e, bool inside) override {
        if (inside && !card_.contains(e.x, e.y)) app_.post([this] { close(); });
    }

    void layout(RectF r) override {
        rect = r;
        float w = std::min(540.0f, r.w - 32), h = std::min(450.0f, r.h - 24);
        card_ = {std::round(r.cx() - w / 2), std::round(r.cy() - h / 2), w, h};
        float by = card_.b() - 22 - 36;
        SizeF os = ok_->measure(200), fs = off_->measure(260);
        ok_->layout({card_.r() - 22 - os.w, by, os.w, 36});
        off_->layout({card_.x + 14, by, fs.w, 36});
        close_->layout({card_.r() - 12 - 30, card_.y + 12, 30, 30});
    }

    void paint(Canvas& c) override {
        double now = mono() - t0_;
        float in = closing_ ? 1 - eo((mono() - closed_at_) / 0.22) : eo(now / 0.32);
        Color dim = T().bg;
        dim.a = 0.7f * in;
        c.fill_rect(rect, dim);
        c.push_layer(rect, 0, in);
        c.rt()->SetTransform(D2D1::Matrix3x2F::Translation(0, 12 * (1 - in)));
        c.blob(card_.cx(), card_.b() - 10, card_.w * 0.55f, Color{0, 0, 0, 0.35f});
        c.fill_rrect(card_, 18, T().card);
        c.stroke_rrect(card_.inset(0.5f, 0.5f, 0.5f, 0.5f), 18, T().line, 1);

        RectF art{card_.x + 22, card_.y + 22, card_.w - 44, std::min(226.0f, card_.h * 0.5f)};
        c.fill_rrect(art, 14, T().card2);
        c.push_layer(art, 14, 1);
        c.blob(art.cx(), art.cy(), art.w * 0.42f, acc_.with_alpha(0.06f));
        double t = hold_ >= 0 ? hold_ : std::fmod(now, LOOP);
        float fade = hold_ >= 0 ? 1 : std::min(eo(t / 0.3), 1 - eo(seg(t, LOOP - 0.35, LOOP)));
        c.push_layer(art, 14, fade);
        scene(c, art, t);
        c.pop_layer();
        c.pop_layer();

        float ty = art.b() + 18;
        RectF pill{card_.x + 26, ty, 38, 18};
        c.fill_rrect(pill, 9, acc_.with_alpha(0.16f));
        c.text("NEW", F().tiny, pill, acc_, HAlign::Center, VAlign::Middle);
        c.text(s_.eyebrow, F().tiny, {pill.r() + 8, ty, card_.w - 120, 18}, ink(0.45f), HAlign::Left, VAlign::Middle);
        c.text(s_.title, F().h2, {card_.x + 26, ty + 24, card_.w - 52, 34}, T().text, HAlign::Left, VAlign::Middle);
        c.text(s_.body, F().body, {card_.x + 26, ty + 62, card_.w - 52, 64}, T().muted, HAlign::Left, VAlign::Top, true);
        paint_kids(c);
        c.rt()->SetTransform(D2D1::Matrix3x2F::Identity());
        c.pop_layer();
    }

private:
    App& app_;
    const Scene& s_;
    Color acc_;
    Button *ok_ = nullptr, *off_ = nullptr;
    IconButton* close_ = nullptr;
    RectF card_;
    double t0_ = 0, hold_ = -1, closed_at_ = 0;
    bool closing_ = false;
    UINT_PTR timer_ = 0;

    void frame() {
        timer_ = app_.after(16, [this] {
            timer_ = 0;
            if (closing_ && mono() - closed_at_ > 0.24) {
                App* a = &app_;
                a->after(1, [a] { a->remove_cover(); });
                return;
            }
            if (IsWindowVisible(app_.hwnd()) && !IsIconic(app_.hwnd())) invalidate();
            frame();
        });
    }

    void close() {
        if (closing_) return;
        closing_ = true;
        closed_at_ = mono();
    }

    void scene(Canvas& c, RectF r, double t) {
        std::string k = s_.key;
        if (k == "roblox") roblox(c, r, t);
        else if (k == "robux") robux(c, r, t);
        else if (k == "names") names(c, r, t);
        else if (k == "bans") bans(c, r, t);
        else if (k == "wrapped") planet(c, r, t);
        else if (k == "delete") chats(c, r, t);
        else old_chats(c, r, t);
    }

    void roblox(Canvas& c, RectF r, double t) {
        static const int hs[] = {2, 4, 3, 6, 5};
        const float bw = 30, bh = 15, gap = 3, step = 46;
        float x0 = r.cx() - step * 2 - bw / 2, base = r.b() - 30;
        c.line(r.x + 30, base + 2, r.r() - 30, base + 2, ink(0.12f), 1);
        float tops[5];
        for (int i = 0; i < 5; ++i) {
            float x = x0 + i * step;
            tops[i] = base;
            for (int j = 0; j < hs[i]; ++j) {
                double at = 0.15 + i * 0.28 + j * 0.07;
                float p = eo(seg(t, at, at + 0.35));
                if (p <= 0) break;
                float y = base - (j + 1) * (bh + gap) + gap;
                float drop = 50 * (1 - p);
                Color col = acc_.with_alpha(0.35f + 0.65f * (j + 1) / hs[i]);
                RectF b{x, y - drop, bw, bh};
                c.fill_rrect(b, 3, col.with_alpha(col.a * p));
                c.fill_rrect({b.x + 5, b.y - 3, 7, 3}, 1, col.with_alpha(col.a * p * 0.8f));
                c.fill_rrect({b.x + 18, b.y - 3, 7, 3}, 1, col.with_alpha(col.a * p * 0.8f));
                if (p >= 1) tops[i] = y - 3;
            }
        }
        double ft = t - 2.0;
        if (ft > 0) {
            double pos = std::min(4.0, ft / 0.55);
            int i = static_cast<int>(pos);
            double f = pos - i;
            int j = std::min(4, i + 1);
            float xa = x0 + i * step + bw / 2, xb = x0 + j * step + bw / 2;
            float x = xa + (xb - xa) * static_cast<float>(f);
            float y = tops[i] + (tops[j] - tops[i]) * static_cast<float>(f) - 34 * std::sin(static_cast<float>(f) * 3.14159f);
            float a = eo(ft / 0.3);
            c.fill_rrect({x - 6, y - 30, 12, 12}, 2, ink(0.95f * a));
            c.fill_rrect({x - 7, y - 17, 14, 11}, 2, acc_.with_alpha(a));
            c.fill_rrect({x - 7, y - 6, 6, 6}, 1, ink(0.55f * a));
            c.fill_rrect({x + 1, y - 6, 6, 6}, 1, ink(0.55f * a));
        }
        c.text("2026", with_size(F().h1, 22), {r.x + 22, r.y + 16, 120, 30}, ink(0.85f * eo(seg(t, 0.1, 0.6))));
        c.text("YOUR YEAR, BRICK BY BRICK", F().tiny, {r.x + 22, r.y + 46, 260, 16}, ink(0.4f * eo(seg(t, 0.3, 0.8))));
    }

    void robux(Canvas& c, RectF r, double t) {
        static const float v[] = {0.28f, 0.5f, 0.74f, 1.0f};
        static const char* yr[] = {"2023", "2024", "2025", "2026"};
        float bw = 46, step = 66, x0 = r.r() - 30 - step * 3 - bw, base = r.b() - 34, hmax = r.h - 80;
        for (int i = 0; i < 4; ++i) {
            float p = eio(seg(t, 0.3 + i * 0.22, 1.2 + i * 0.22));
            float h = std::max(4.0f, hmax * v[i] * p);
            float x = x0 + i * step;
            c.fill_rrect({x, base - h, bw, h}, 6, acc_.with_alpha(i == 3 ? 0.95f : 0.35f + 0.15f * i));
            c.text(yr[i], F().tiny, {x - 10, base + 8, bw + 20, 14}, ink(0.45f), HAlign::Center);
        }
        double n = 12480 * eo(seg(t, 0.3, 2.4));
        c.text(commas(static_cast<int64_t>(n)), with_size(F().h1, 30), {r.x + 24, r.y + 24, 220, 40}, T().text);
        c.text("Robux spent", F().small, {r.x + 26, r.y + 66, 200, 18}, ink(0.5f));
        float open = eo(seg(t, 3.2, 3.6)) * (1 - eo(seg(t, 4.6, 5.0)));
        RectF m{r.x + 26, r.y + 100, 150, 26};
        c.fill_rrect(m, 8, ink(0.06f));
        if (open < 0.5f) {
            for (int i = 0; i < 6; ++i) c.fill_rrect({m.x + 12 + i * 20, m.y + 10, 14, 6}, 3, ink(0.18f * (1 - open * 2)));
        } else {
            c.text("about 31 a month", F().small, m.inset(10, 0, 0, 0), ink(0.8f * (open * 2 - 1)), HAlign::Left,
                   VAlign::Middle);
        }
        pointer(c, m.r() - 18, m.cy() - 2 + 30 * (1 - eo(seg(t, 2.6, 3.1))), eo(seg(t, 2.6, 2.9)) * (1 - eo(seg(t, 4.8, 5.1))));
        ripple(c, m.r() - 18, m.cy(), seg(t, 3.15, 3.7));
    }

    void names(Canvas& c, RectF r, double t) {
        static const char* nm[] = {"builder_2019", "xX_sunset_Xx", "notabot", "moon.lua", "player"};
        static const char* yr[] = {"2019", "2021", "2022", "2024", "now"};
        float lx = r.x + 74, y0 = r.y + 26, step = 36;
        float line_p = eo(seg(t, 0.1, 2.2));
        c.line(lx, y0 + 8, lx, y0 + 8 + (step * 4) * line_p, ink(0.15f), 2);
        for (int i = 0; i < 5; ++i) {
            double at = 0.2 + i * 0.4;
            float p = eo(seg(t, at, at + 0.45));
            if (p <= 0) continue;
            float y = y0 + i * step;
            bool last = i == 4;
            c.fill_ellipse(lx, y + 9, last ? 6.0f : 4.5f, last ? 6.0f : 4.5f, last ? acc_ : ink(0.35f * p));
            c.text(yr[i], F().tiny, {r.x + 14, y + 1, 48, 16}, last ? acc_.with_alpha(p) : ink(0.4f * p), HAlign::Right,
                   VAlign::Middle);
            float dx = 30 * (1 - p);
            RectF pill{lx + 18 + dx, y - 2, 30 + 9.0f * static_cast<float>(std::string(nm[i]).size()), 22};
            c.fill_rrect(pill, 11, last ? acc_.with_alpha(0.18f * p) : ink(0.06f * p));
            if (last) c.stroke_rrect(pill, 11, acc_.with_alpha(0.7f * p), 1);
            c.text(nm[i], F().small, pill.inset(12, 0, 0, 0), ink((last ? 0.95f : 0.6f) * p), HAlign::Left, VAlign::Middle);
        }
        float cp = eo(seg(t, 2.5, 3.0));
        c.text("5 names", with_size(F().h1, 24), {r.r() - 170, r.y + 30, 150, 34}, ink(0.9f * cp), HAlign::Right);
        c.text("from when to when", F().small, {r.r() - 190, r.y + 66, 170, 18}, ink(0.45f * cp), HAlign::Right);
    }

    void bans(Canvas& c, RectF r, double t) {
        struct Row {
            const char* what;
            const char* when;
            float len;
            bool ban;
        };
        static const Row rows[] = {{"Banned", "3 days", 1.0f, true},
                                   {"Warning", "same day", 0.12f, false},
                                   {"Banned in a game", "1 day", 0.34f, true},
                                   {"Warning", "same day", 0.12f, false}};
        float y = r.y + 22, h = 40;
        for (int i = 0; i < 4; ++i) {
            double at = 0.2 + i * 0.35;
            float p = eo(seg(t, at, at + 0.4));
            if (p <= 0) continue;
            RectF row{r.x + 22 + 24 * (1 - p), y + i * (h + 6), r.w - 44, h};
            c.fill_rrect(row, 10, ink(0.04f * p));
            Color dot = rows[i].ban ? acc_ : ink(0.4f);
            c.fill_ellipse(row.x + 20, row.cy(), 5, 5, dot.with_alpha(dot.a * p));
            c.text(rows[i].what, F().bodyb, {row.x + 36, row.y, 170, h}, ink(0.9f * p), HAlign::Left, VAlign::Middle);
            RectF track{row.x + 210, row.cy() - 3, row.w - 300, 6};
            c.fill_rrect(track, 3, ink(0.07f * p));
            float fill = eio(seg(t, at + 0.35, at + 1.1));
            c.fill_rrect({track.x, track.y, std::max(6.0f, track.w * rows[i].len * fill), 6}, 3,
                         dot.with_alpha(dot.a * p * 0.85f));
            c.text(rows[i].when, F().small, {row.r() - 84, row.y, 72, h}, ink(0.5f * p), HAlign::Right, VAlign::Middle);
        }
    }

    void planet(Canvas& c, RectF r, double t) {
        float cx = r.cx(), cy = r.cy() + 4, R = std::min(r.h * 0.4f, 92.0f);
        float rot = static_cast<float>(t) * 0.45f;
        c.stroke_ellipse(cx, cy, R, R, ink(0.18f), 1);
        for (int la = -75; la <= 75; la += 15) {
            float lat = la * 3.14159f / 180;
            for (int lo = 0; lo < 360; lo += 10) {
                float lon = lo * 3.14159f / 180 + rot;
                float x = std::cos(lat) * std::sin(lon), z = std::cos(lat) * std::cos(lon), y = std::sin(lat);
                if (z < 0) continue;
                float land = std::sin(lo * 0.05f + la * 0.09f) + std::cos(lo * 0.11f - la * 0.07f);
                float a = (land > 0.6f ? 0.75f : 0.22f) * (0.35f + 0.65f * z);
                c.fill_ellipse(cx + x * R, cy - y * R, 1.4f, 1.4f, ink(a));
            }
        }
        float tlat = 0.42f, tlon = 0.2f + rot - 0.45f * 2.2f;
        float tx = cx + std::cos(tlat) * std::sin(tlon) * R, ty = cy - std::sin(tlat) * R;
        float p = eio(seg(t, 0.6, 2.2));
        float rx = r.x + 40 + (tx - r.x - 40) * p, ry = r.y + 34 + (ty - r.y - 34) * p;
        float sz = 46 - 26 * p;
        bool locked = t > 2.2;
        Color rc = locked ? acc_ : ink(0.7f);
        float k = 7;
        for (int sx : {-1, 1})
            for (int sy : {-1, 1}) {
                float x = rx + sx * sz / 2, y = ry + sy * sz / 2;
                c.line(x, y, x - sx * k, y, rc, 1.6f);
                c.line(x, y, x, y - sy * k, rc, 1.6f);
            }
        if (locked) {
            float q = eo(seg(t, 2.2, 2.6));
            c.fill_ellipse(rx, ry, 3, 3, rc);
            c.stroke_ellipse(rx, ry, 10 + 14 * q, 10 + 14 * q, rc.with_alpha(0.5f * (1 - q)), 1);
            float lx = r.x + 22, ly = r.b() - 46;
            c.line(rx - sz / 2 - 4, ry + sz / 2 + 4, lx + 150, ly + 6, ink(0.25f * q), 1);
            c.text("LOCKED ON", F().tiny, {lx, ly, 200, 14}, ink(0.85f * q));
            c.text("top friend  \xC2\xB7  2,914 messages", F().tiny, {lx, ly + 16, 260, 14}, ink(0.5f * q));
        } else {
            c.text("SEARCHING\xE2\x80\xA6", F().tiny, {r.x + 22, r.b() - 30, 160, 14}, ink(0.5f));
        }
    }

    void chats(Canvas& c, RectF r, double t) {
        struct Row {
            const char* name;
            int mine, theirs;
            bool old;
        };
        static const Row rows[] = {{"Alex", 1204, 980, false}, {"Weekend squad", 342, 1877, false}, {"Sam", 88, 121, true},
                                   {"jules", 530, 612, true}};
        RectF btn{r.r() - 150, r.y + 16, 128, 28};
        float bp = eo(seg(t, 0.4, 0.8));
        bool pressed = t > 1.25 && t < 1.45;
        c.fill_rrect(btn, 8, ink((pressed ? 0.16f : 0.08f) * bp));
        c.text("Load all chats", F().small, btn, ink(0.85f * bp), HAlign::Center, VAlign::Middle);
        float sweep = static_cast<float>(seg(t, 1.4, 2.2));
        if (t > 1.35 && t < 2.3) {
            c.text(t < 2.2 ? "Looking for old chats\xE2\x80\xA6" : "", F().tiny, {r.x + 22, r.y + 22, 220, 16}, ink(0.5f));
            c.fill_rrect({r.x + 22, r.y + 40, (r.w - 190) * sweep, 2}, 1, acc_.with_alpha(0.8f));
        }
        float y0 = r.y + 56, h = 38;
        for (int i = 0; i < 4; ++i) {
            double at = rows[i].old ? 1.9 + (i - 2) * 0.25 : 0.1 + i * 0.2;
            float p = eo(seg(t, at, at + 0.4));
            if (p <= 0) continue;
            float y = y0 + i * (h + 2);
            bool hot = i == 2 && t > 4.0;
            RectF row{r.x + 18 + 20 * (1 - p), y, r.w - 36, h};
            if (hot) c.fill_rrect(row, 8, acc_.with_alpha(0.12f));
            c.fill_ellipse(row.x + 18, row.cy(), 11, 11, ink(0.14f * p));
            c.text(std::string(1, rows[i].name[0]), F().tiny, {row.x + 7, row.y, 22, h}, ink(0.8f * p), HAlign::Center,
                   VAlign::Middle);
            c.text(rows[i].name, F().bodyb, {row.x + 38, row.y + 2, 150, 18}, ink(0.9f * p));
            float cp = eo(seg(t, 2.5 + i * 0.12, 3.4 + i * 0.12));
            std::string counts = cp <= 0 ? "Counting messages\xE2\x80\xA6"
                                         : "You " + commas(static_cast<int64_t>(rows[i].mine * cp)) + "  \xC2\xB7  them " +
                                               commas(static_cast<int64_t>(rows[i].theirs * cp));
            c.text(counts, F().tiny, {row.x + 38, row.y + 20, 220, 14}, ink(0.45f * p));
            if (rows[i].old) {
                RectF tag{row.x + 200, row.y + 4, 34, 16};
                c.fill_rrect(tag, 8, acc_.with_alpha(0.16f * p));
                c.text("old", F().tiny, tag, acc_.with_alpha(p), HAlign::Center, VAlign::Middle);
            }
            c.text("Open in Discord", F().tiny, {row.r() - 110, row.y, 100, h}, ink((hot ? 0.95f : 0.4f) * p), HAlign::Right,
                   VAlign::Middle);
        }
        float pa = eo(seg(t, 0.6, 0.9)) * (1 - eo(seg(t, 4.9, 5.2)));
        float bx = btn.cx() + 10, by = btn.cy() + 2;
        float ox = r.r() - 50, oy = y0 + 2 * (h + 2) + h / 2 + 2;
        float m = eio(seg(t, 3.4, 3.95));
        float px = bx + (ox - bx) * m, py = by + (oy - by) * m + 30 * (1 - eo(seg(t, 0.6, 1.2)));
        pointer(c, px, py, pa);
        ripple(c, bx, by, seg(t, 1.25, 1.8));
        ripple(c, ox, oy, seg(t, 4.0, 4.55));
    }

    void old_chats(Canvas& c, RectF r, double t) {
        float cx = r.cx() + 40, cy = r.cy() + 18;
        float on = eio(seg(t, 0.8, 1.1));
        RectF sw{cx - 26, cy - 14, 52, 28};
        c.fill_rrect(sw, 14, on > 0.5f ? acc_.with_alpha(0.9f) : ink(0.12f));
        float kx = sw.x + 14 + 24 * on;
        c.fill_ellipse(kx, sw.cy(), 10, 10, on > 0.5f ? Color{1, 1, 1, 1} : ink(0.6f));
        pointer(c, kx + 4, sw.cy() + 4 + 30 * (1 - eo(seg(t, 0.2, 0.7))), eo(seg(t, 0.2, 0.5)) * (1 - eo(seg(t, 1.4, 1.8))));
        ripple(c, kx, sw.cy(), seg(t, 0.78, 1.3));
        static const char* who[] = {"A", "M", "K", "J", "S", "T", "E", "O"};
        for (int i = 0; i < 8; ++i) {
            double at = 1.3 + i * 0.16;
            float p = eo(seg(t, at, at + 0.5));
            if (p <= 0) continue;
            float ang = -1.4f + i * 0.78f;
            float rad = (78 + (i % 2) * 18) * (0.4f + 0.6f * p);
            float x = cx + std::cos(ang) * rad * 1.6f, y = cy + std::sin(ang) * rad * 0.6f;
            float s = 14 * p;
            c.fill_ellipse(x, y, s, s, (i % 3 == 0 ? acc_ : ink(1)).with_alpha((i % 3 == 0 ? 0.3f : 0.1f) * p));
            c.text(who[i], F().tiny, {x - 10, y - 8, 20, 16}, ink(0.75f * p), HAlign::Center, VAlign::Middle);
            c.line(cx + (x - cx) * 0.3f, cy + (y - cy) * 0.3f, cx + (x - cx) * 0.78f, cy + (y - cy) * 0.78f,
                   ink(0.06f * p), 1);
        }
        float cp = eo(seg(t, 2.8, 3.3));
        c.text("+8 chats", with_size(F().h1, 20), {r.x + 22, r.y + 18, 160, 28}, ink(0.9f * cp));
        c.text("people you unfriended, chats you closed", F().tiny, {r.x + 22, r.y + 48, 300, 14}, ink(0.45f * cp));
    }
};

}

std::string App::showcase_for(const std::string& key) const {
    if (key == "cat:roblox" || key == "rb_wrapped") return "roblox";
    if (key == "rb_robux") return "robux";
    if (key == "rb_names") return "names";
    if (key == "rb_bans") return "bans";
    if (key == "cat:wrapped" || key == "wr_overview") return "wrapped";
    if (key == "wr_delete") return "delete";
    if (key == "wr_scan" || key == "wr_start") return "oldchats";
    return "";
}

void App::show_showcase(const std::string& scene, double hold) {
    const Scene* s = scene_by(scene);
    if (!s || has_cover()) return;
    auto w = std::make_unique<Showcase>(*this, *s, hold);
    Showcase* raw = w.get();
    set_cover(std::move(w));
    raw->start();
    raw->focus();
}

}
