#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>

#include "app/intro_sound.h"
#include "app/planet.h"
#include "app/wrapped_beat.h"
#include "app/wrapped_parts.h"
#include "app/wrapped_song.h"
#include "core/format.h"
#include "core/sync.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "discord/api.h"
#include "wrapped/textscan.h"

#pragma comment(lib, "comdlg32.lib")

namespace ly::app {

using namespace wrapped;

namespace {

constexpr double SHUT_MS = 2 * beat::BEAT;
constexpr double OPENING = beat::bar_ms(-8);
constexpr double READ_MS = 2 * beat::BAR;
constexpr float LOUD = 0.75f, PI = 3.14159265f;

double ease_out(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1 - std::pow(1 - t, 3);
}
double ease_io(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x < 0.5 ? 4 * x * x * x : 1 - std::pow(-2 * x + 2, 3) / 2;
}
float settle(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return static_cast<float>(t >= 1 ? 1 : 1 - std::pow(2, -10 * t) * (1 - t));
}
float fract(double x) { return static_cast<float>(x - std::floor(x)); }
float noise(int a, int b) {
    uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
std::string n(int64_t v) { return fmt_num(v); }
int64_t I(const Json& j) { return j.as_int(); }
double D(const Json& j) { return j.as_num(); }
int argmax(const Json& a, int count) {
    int best = 0;
    for (int i = 1; i < count; ++i)
        if (a[size_t(i)].as_num() > a[size_t(best)].as_num()) best = i;
    return best;
}
std::string two(int v) {
    char b[8];
    std::snprintf(b, sizeof b, "%02d", v);
    return b;
}

gfx::Font face_font(float px, int weight) {
    gfx::Font f;
    f.family = L"Bahnschrift";
    f.size = px;
    f.weight = weight;
    return f;
}

struct Pen {
    std::vector<D2D1_POINT_2F> p;
    void to(float x, float y) { p.push_back({x, y}); }
    void ease(float x, float y) {
        if (p.empty()) return to(x, y);
        auto a = p.back();
        for (int i = 1; i <= 10; ++i) {
            float q = static_cast<float>(i) / 10;
            to(a.x + (x - a.x) * q, a.y + (y - a.y) * q * q * (3 - 2 * q));
        }
    }
    void through(const std::vector<D2D1_POINT_2F>& v) {
        if (v.size() < 2) return;
        auto tilt = [&](size_t i) {
            if (i == 0 || i + 1 >= v.size()) return 0.0f;
            float a = (v[i].y - v[i - 1].y) / (v[i].x - v[i - 1].x), b = (v[i + 1].y - v[i].y) / (v[i + 1].x - v[i].x);
            return a * b <= 0 ? 0.0f : 2 * a * b / (a + b);
        };
        to(v[0].x, v[0].y);
        for (size_t i = 0; i + 1 < v.size(); ++i) {
            float h = v[i + 1].x - v[i].x, m0 = tilt(i) * h, m1 = tilt(i + 1) * h;
            for (int j = 1; j <= 10; ++j) {
                float q = static_cast<float>(j) / 10, q2 = q * q, q3 = q2 * q;
                to(v[i].x + h * q, (2 * q3 - 3 * q2 + 1) * v[i].y + (q3 - 2 * q2 + q) * m0 + (3 * q2 - 2 * q3) * v[i + 1].y + (q3 - q2) * m1);
            }
        }
    }
    void arc(float cx, float cy, float r, float a0, float a1) {
        int n = std::max(6, static_cast<int>(std::fabs(a1 - a0) * 14));
        for (int i = 0; i <= n; ++i) {
            float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(n);
            to(cx + std::cos(a) * r, cy + std::sin(a) * r);
        }
    }
    void loop(float cx, float cy, float r) { arc(cx, cy, r, PI / 2, PI / 2 - 2 * PI); }
    std::vector<D2D1_POINT_2F> even(size_t n) const {
        std::vector<D2D1_POINT_2F> o;
        if (p.empty()) return std::vector<D2D1_POINT_2F>(n);
        std::vector<float> l{0};
        for (size_t i = 1; i < p.size(); ++i) l.push_back(l.back() + std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y));
        size_t j = 1;
        for (size_t i = 0; i < n; ++i) {
            float at = l.back() * static_cast<float>(i) / static_cast<float>(n - 1);
            while (j + 1 < p.size() && l[j] < at) ++j;
            if (p.size() < 2) {
                o.push_back(p[0]);
                continue;
            }
            float d = l[j] - l[j - 1], q = d > 0.0001f ? std::clamp((at - l[j - 1]) / d, 0.0f, 1.0f) : 1.0f;
            o.push_back({p[j - 1].x + (p[j].x - p[j - 1].x) * q, p[j - 1].y + (p[j].y - p[j - 1].y) * q});
        }
        return o;
    }
};

}

class Story : public Widget {
public:
    Story(WrappedUi& wr, std::shared_ptr<const Json> data, std::function<void()> on_close)
        : wr_(wr), d_(std::move(data)), on_close_(std::move(on_close)) {
        make_slides();
    }
    ~Story() override {
        *alive_ = false;
        wr_.app.cancel(timer_);
    }

    void start() {
        last_ = mono();
        if (const char* e = std::getenv("YOIZENTRA_STORY"); e && *e >= '0' && *e <= '9') {
            hold_ = true;
            int i = std::max(0, std::min(std::atoi(e), static_cast<int>(slides_.size()) - 1));
            set_clock(i == 0 && anim().enabled ? 0 : beat::bar_ms(-8 + 4 * i));
            go(i);
        } else {
            load_song();
            set_clock(anim().enabled ? 0 : beat::bar_ms(-8));
            go(0);
        }
        frame();
    }

    void close() {
        if (closing_) return;
        closing_ = true;
        wr_.app.cancel(timer_);
        song::fade_out(&wr_.app, std::move(song_), playing_ ? loud_ : 0);
        auto fn = on_close_;
        App* a = &wr_.app;
        a->after(1, [a, fn] {
            a->remove_cover();
            if (fn) fn();
        });
    }

    void layout(RectF r) override {
        bool resized = r.w != rect.w || r.h != rect.h;
        rect = r;
        if (resized && i_ >= 0) go(i_, false);
    }
    bool wants_mouse() const override { return true; }
    bool focusable() const override { return true; }
    Cursor cursor() const override { return hot_ >= 0 ? Cursor::Hand : Cursor::Arrow; }
    void on_move(const MouseEv& e) override {
        mx_ = e.x - rect.x;
        my_ = e.y - rect.y;
        int h = button_at(mx_, my_);
        if (h != hot_) {
            hot_ = h;
            invalidate();
        }
    }
    void on_leave() override { hot_ = -1; }
    void on_up(const MouseEv& e, bool inside) override {
        if (!inside || closing_) return;
        float x = e.x - rect.x, y = e.y - rect.y;
        int b = button_at(x, y);
        if (b >= 0) {
            auto fn = buttons_[static_cast<size_t>(b)].fn;
            fn();
            return;
        }
        go(x > W_ * 0.3f ? i_ + 1 : i_ - 1);
    }
    bool on_key(unsigned vk, bool ctrl, bool) override {
        if (ctrl) return false;
        switch (vk) {
        case VK_RIGHT:
        case VK_SPACE:
        case VK_RETURN: go(i_ + 1); return true;
        case VK_LEFT: go(i_ - 1); return true;
        case 'M': toggle_sound(); return true;
        case VK_ESCAPE: close(); return true;
        }
        return false;
    }
    void on_focus(bool) override {}

    void paint(Canvas& c) override {
        if (i_ < 0) return;
        c.push_clip(rect);
        c.mono = true;
        D2D1_MATRIX_3X2_F base;
        c.rt()->GetTransform(&base);
        c.rt()->SetTransform(D2D1::Matrix3x2F::Translation(rect.x, rect.y) * base);
        const double at = now(), el = at - t0_;
        ++frames_;
        if (frames_ > 1) slow_ = std::max(slow_, at - drawn_);
        drawn_ = at;
        if (moving()) beat_ = beat::pulse(at);
        const double u = way(el);
        const Sight eye = sight(el, u);
        trace(el, u);
        c.fill_rect({0, 0, W_, H_}, paper(false, SEE));
        space(c, el);
        if (u >= 1) {
            old_ = Page{};
            world(c, page_, el - land_ + LEAD, 1, 0, 0, 1 + 0.010f * beat_.kick + 0.03f * beat_.drop, 0, 1);
        } else flight(c, el);
        draw_line(c, ink(false));
        const float s = cut(u);
        if (s > 0.985f && !page_.front.empty()) world(c, page_, el - land_ + LEAD, 1, 0, 0, 1, 0, 1, -1, -1, true);
        if (s < 0.015f && !old_.front.empty()) world(c, old_, old_el_ + el, 1, 0, 0, 1, 0, 1, -1, -1, true);
        draw_sight(c, eye, ink(false));
        if (moving() && i_ > 0 && el > land_ && el < land_ + 170) c.fill_rect({0, 0, W_, H_}, ink(false).with_alpha(0.22f * static_cast<float>(1 - (el - land_) / 170)));
        hud(c, el, at);
        c.rt()->SetTransform(base);
        c.mono = false;
        c.pop_clip();
    }

private:
    struct Item {
        int delay;
        std::function<void(Canvas&, double)> draw;
    };
    struct Btn {
        RectF r;
        std::function<void()> fn;
    };
    struct Aim {
        int at;
        float x, y, r;
    };
    struct Pose {
        int at;
        float x, y, r, lon, lat, sun, front, light;
    };
    using Shape = std::function<void(Pen&, double)>;
    struct Page {
        std::vector<Item> items;
        std::vector<Aim> aims;
        std::vector<Pose> poses;
        float floor = 0;
        std::vector<Item> front;
        Shape shape;
    };
    enum class Cam { Dive, Pull, Side, Down };
    struct Slide {
        std::function<void()> build;
        Cam cam;
    };
    struct Sight {
        float x, y, r, lock;
    };
    struct Body {
        gfx::Image::Ptr img;
        RectF r;
        float x = 0, y = 0, size = 1;
        double at = -1e9;
    };
    static constexpr size_t N = 720;
    static constexpr double HALF = 440;
    static constexpr double LEAD = 110;
    static constexpr float SEE = 0.86f;
    WrappedUi& wr_;
    std::shared_ptr<const Json> d_;
    std::function<void()> on_close_;
    std::vector<Slide> slides_;
    Page page_, old_;
    double old_el_ = 0;
    std::shared_ptr<Planet> planet_ = Planet::make(wr_.app);
    Body main_;
    double shown_at_ = -1;
    std::vector<D2D1_POINT_2F> pts_;
    Color tone_{1, 1, 1, 1};
    std::vector<Btn> buttons_;
    int i_ = -1, hot_ = -1;
    double clock_ = 0, clock_at_ = 0, last_ = 0;
    bool stopped_ = false;
    double t0_ = 0, land_ = 0, end_ = 0;
    beat::Pulse beat_;
    std::shared_ptr<IntroSound> song_;
    bool playing_ = false;
    float loud_ = 0;
    int off_ = 0;
    double worst_ = 0;
    int frames_ = 0;
    double seen_at_ = 0, drawn_ = 0, slow_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    float W_ = 1000, H_ = 700, k_ = 1, mx_ = 0, my_ = 0;
    UINT_PTR timer_ = 0;
    bool closing_ = false;
    bool hold_ = false;
    std::vector<const Json*> people_, servers_;
    std::map<std::string, gfx::Image::Ptr> grays_;

    const Json& d() const { return *d_; }
    const Json& fun() const { return d()["fun"]; }
    const Json& voice() const { return d()["voice"]; }
    static bool moving() { return anim().enabled; }
    double shut_ms() const { return moving() ? SHUT_MS : 0; }
    static Color ink(bool light) { return light ? Color{0.03f, 0.03f, 0.035f, 1} : Color{0.97f, 0.97f, 0.97f, 1}; }
    static Color paper(bool light, float a) { return light ? Color{0.95f, 0.95f, 0.95f, std::min(1.0f, a * 1.08f)} : Color{0.012f, 0.012f, 0.014f, a}; }
    Color tone(float a) const { return tone_.with_alpha(a); }

    using Pic = std::function<void(Canvas&, RectF)>;
    Pic gray(const std::string& key, const Pic& fn) {
        auto& p = grays_[key];
        if (!p) {
            const int size = 320;
            auto im = gfx::render_offscreen(size, size, 1, [&](Canvas& c) {
                c.clear({0, 0, 0, 0});
                fn(c, {0, 0, static_cast<float>(size), static_cast<float>(size)});
            });
            if (!im) return fn;
            auto px = im->pixels();
            for (auto& q : px) {
                uint32_t l = (((q >> 16) & 255) * 77 + ((q >> 8) & 255) * 150 + (q & 255) * 29) >> 8;
                q = (q & 0xff000000u) | l << 16 | l << 8 | l;
            }
            p = gfx::Image::from_pixels(size, size, std::move(px));
        }
        auto sizes = std::make_shared<std::map<int, gfx::Image::Ptr>>();
        return [p = p, sizes](Canvas& c, RectF r) {
            float dx = 96, dy = 96;
            c.rt()->GetDpi(&dx, &dy);
            int want = (static_cast<int>(r.w * dx / 96) / 24 + 1) * 24;
            if (want >= p->w()) {
                c.image(*p, r);
                return;
            }
            auto& q = (*sizes)[want];
            if (!q) q = p->resized(want, want);
            c.image(q ? *q : *p, r);
        };
    }
    Pic emoji_pic(const std::string& key) {
        auto img = wr_.emoji_img(key);
        return gray("e" + key, [=](Canvas& c, RectF r) { paint_emoji(c, r, key, img, {0.95f, 0.95f, 0.95f, 1}); });
    }
    Pic face(const Json& u, float rk = 0.06f) {
        std::string id = u["id"].str(), name = u["name"].str("?");
        auto img = wr_.user_img(id, u);
        return gray("u" + id + std::to_string(rk), [=](Canvas& c, RectF r) { paint_avatar(c, r, img, name, id, rk); });
    }
    std::function<void(Canvas&, RectF)> base_icon(const Json& g, float rk = 0.06f) {
        std::string id = g["id"].str(), name = g["name"].str("?");
        auto img = wr_.guild_img(id, g);
        return gray("g" + id + std::to_string(rk), [=](Canvas& c, RectF r) { paint_avatar(c, r, img, name, id, rk); });
    }

    std::string period() const {
        int64_t days = d()["days"].as_int(365);
        return days >= 365 ? "this past year" : "in the last " + std::to_string(days) + " days";
    }

    std::vector<std::pair<std::string, std::string>> duo_rows() const {
        const Json& p = *people_[0];
        std::vector<std::pair<std::string, std::string>> rows;
        if (I(p["streak"]) > 1) rows.emplace_back(std::to_string(I(p["streak"])), "days in a row, your longest streak");
        int64_t st = I(p["starts_me"]) + I(p["starts_them"]);
        if (st >= 3) {
            int64_t pc = I(p["starts_me"]) * 100 / st;
            rows.emplace_back(std::to_string(pc >= 50 ? pc : 100 - pc) + "%",
                              pc >= 50 ? "of your conversations were started by you" : "of your conversations were started by " + p["name"].str());
        }
        if (I(p["call_secs"])) rows.emplace_back(fmt_hm(D(p["call_secs"])), "on " + n(I(p["calls"])) + " calls together");
        if (p["reply_me"].is_number() && p["reply_them"].is_number())
            rows.emplace_back(fmt_gap(D(p["reply_me"])), "your typical reply. " + p["name"].str() + ": " + fmt_gap(D(p["reply_them"])));
        if (I(p["active_days"])) rows.emplace_back(std::to_string(I(p["active_days"])), "days you talked, out of " + std::to_string(d()["days"].as_int(365)));
        if (rows.size() > 4) rows.resize(4);
        return rows;
    }

    double now() const { return clock_ + (stopped_ ? 0 : (mono() - clock_at_) * 1000); }
    void set_clock(double ms) {
        clock_ = ms;
        clock_at_ = mono();
    }

    void load_song() {
        bool quiet = std::getenv("YOIZENTRA_NOACTIVATE") || std::getenv("YOIZENTRA_OFFLINE");
        bool check = std::getenv("YOIZENTRA_SOUND_CHECK") != nullptr;
        if (quiet && !check) return;
        if (!has_song()) return;
        ++song::turn();
        song_ = IntroSound::open();
        if (!song_) return;
        App* a = &wr_.app;
        run_detached([this, a, s = song_, alive = alive_]() mutable {
            bool ok = s->read(L"WRAPPED_SOUND");
            a->post([this, ok, s = std::move(s), alive] {
                if (!*alive || closing_) return;
                if (!ok || !s->start(now())) {
                    song_.reset();
                    return;
                }
                song_->volume(loud_ = volume());
                if (stopped_) song_->pause(true);
                playing_ = true;
            });
        });
    }

    float volume() const { return wr_.app.v_wr_snd.get() && !std::getenv("YOIZENTRA_SOUND_CHECK") ? LOUD : song::check_volume(); }
    static bool has_song() { return FindResourceW(nullptr, L"WRAPPED_SOUND", MAKEINTRESOURCEW(10)  ) != nullptr; }
    void toggle_sound() {
        if (!has_song()) return;
        wr_.app.v_wr_snd.set(!wr_.app.v_wr_snd.get());
        invalidate();
    }

    void follow_song() {
        if (!playing_) return;
        double p = song_->position_ms(), t = now();
        if (song_->done()) {
            playing_ = false;
            return;
        }
        double err = p - t;
        if (std::fabs(err) > 250) {
            if (++off_ > 60) playing_ = false;
            return;
        }
        off_ = 0;
        set_clock(t + err * 0.04);
        worst_ = std::max(worst_, std::fabs(err));
    }

    void frame(int ms = 15) {
        timer_ = wr_.app.after(ms, [this] {
            timer_ = 0;
            if (closing_) return;
            bool shown = IsWindowVisible(wr_.app.hwnd()) && !IsIconic(wr_.app.hwnd());
            double m = mono(), dt = std::min(0.1, m - last_);
            last_ = m;
            if (!shown) {
                if (!stopped_) {
                    clock_ = now();
                    stopped_ = true;
                    if (playing_) song_->pause(true);
                }
                frame(250);
                return;
            }
            if (stopped_) {
                stopped_ = false;
                clock_at_ = mono();
                if (playing_) song_->pause(false);
            }
            if (playing_ && loud_ != volume()) song_->volume(loud_ = song::glide(loud_, volume(), dt));
            follow_song();
            if (!hold_ && i_ >= 0 && i_ < static_cast<int>(slides_.size()) - 1 && now() >= end_ - shut_ms()) go(i_ + 1, true, true);
            invalidate();
            frame();
        });
    }

    int button_at(float x, float y) const {
        for (size_t b = 0; b < buttons_.size(); ++b)
            if (buttons_[b].r.contains(x, y)) return static_cast<int>(b);
        return -1;
    }

    void go(int i, bool restart = true, bool by_itself = false) {
        if (i >= static_cast<int>(slides_.size())) {
            close();
            return;
        }
        i = std::max(0, i);
        const bool first = i_ < 0;
        W_ = std::max(300.0f, rect.w);
        H_ = std::max(300.0f, rect.h);
        k_ = std::max(0.7f, std::min(1.8f, std::min(W_ / 1000.0f, H_ / 700.0f)));
        if (restart) {
            double at = now(), el = at - t0_;
            bool opening = first && i == 0 && moving();
            if (opening) {
                tone_ = ink(false);
                build_opening();
                old_ = std::move(page_);
                old_el_ = LEAD;
            } else if (!first) {
                old_ = std::move(page_);
                old_el_ = el - land_ + LEAD;
            }
            t0_ = at;
            if (first) land_ = opening ? OPENING - at : 0;
            else if (by_itself) land_ = std::max(0.0, end_ - at);
            else land_ = moving() ? std::ceil((at + 440) / beat::BEAT) * beat::BEAT - at : 0;
            end_ = beat::next_cut(at + land_ + READ_MS - 1);
            still_ = first && !opening;
            if (std::getenv("YOIZENTRA_SOUND_CHECK")) {
                char b[200];
                std::snprintf(b, sizeof b, "wrapped slide %d: lands at %.0f ms (beat %.3f), song %s, clock off by %.1f ms at most, %.0f fps, slowest frame %.0f ms", i, at + land_,
                              (at + land_) / beat::BEAT, playing_ ? "on" : "off", worst_, at > seen_at_ ? frames_ * 1000 / (at - seen_at_) : 0, slow_);
                log_line(b);
                worst_ = slow_ = 0;
                frames_ = 0;
                seen_at_ = at;
            }
        }
        i_ = i;
        page_ = Page{};
        tone_ = ink(false);
        buttons_.clear();
        hot_ = -1;
        try {
            slides_[static_cast<size_t>(i_)].build();
        } catch (...) {
            page_.items.clear();
            say(W_ / 2, H_ / 2, "Nothing here", 40, 600);
        }
        if (has_song()) buttons_.push_back({{W_ - 86, 12, 40, 40}, [this] { toggle_sound(); }});
        buttons_.push_back({{W_ - 46, 12, 40, 40}, [this] { close(); }});
        invalidate();
    }
    bool still_ = false;

    double way(double el) const {
        if (!moving() || still_) return 1;
        return std::clamp((el - land_) / (2 * HALF) + 0.5, 0.0, 1.0);
    }
    static float cut(double u) {
        return static_cast<float>(u < 0.5 ? 16 * std::pow(u, 5) : 1 - std::pow(-2 * u + 2, 5) / 2);
    }

    void world(Canvas& c, const Page& p, double t, float scale, float dx, float dy, float beat, float deg, float alpha, float fx = -1, float fy = -1, bool front = false) const {
        if (alpha <= 0.01f || scale <= 0.01f) return;
        if (fx < 0) {
            fx = W_ / 2;
            fy = H_ / 2;
        }
        D2D1_MATRIX_3X2_F old;
        c.rt()->GetTransform(&old);
        float z = scale * beat;
        c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(z, z, {fx, fy}) * D2D1::Matrix3x2F::Rotation(deg, {fx, fy}) * D2D1::Matrix3x2F::Translation(dx, dy) * old);
        if (alpha < 0.99f) c.push_layer({-W_ * 3, -H_ * 3, W_ * 7, H_ * 7}, 0, alpha);
        for (auto* list : {&p.items, &p.front}) {
            if (front && list == &p.items) continue;
            for (auto& it : *list) {
                double q = t - std::max(0.0, std::round(it.delay / beat::EIGHTH)) * beat::EIGHTH;
                if (!moving()) q = 60000;
                if (q >= 0) it.draw(c, q);
            }
        }
        if (alpha < 0.99f) c.pop_layer();
        c.rt()->SetTransform(old);
    }

    void flight(Canvas& c, double el) const {
        const Cam cam = slides_[static_cast<size_t>(i_)].cam;
        Aim f = old_.aims.empty() || old_.aims.back().r <= 0 ? Aim{0, W_ / 2, H_ / 2, 1} : old_.aims.back();
        float speed = std::fabs(cut(way(el)) - cut(way(el - 12)));
        const int n = speed > 0.06f ? 11 : speed > 0.012f ? 6 : 1;
        for (int j = n - 1; j >= 0; --j) {
            double e = el - j * 26.0 / n;
            float s = cut(way(e)), a = n > 6 ? 0.26f : n > 1 ? 0.42f : 1.0f, tilt = std::sin(s * PI);
            double t0 = old_el_ + el, t1 = el - land_ + LEAD;
            switch (cam) {
            case Cam::Side:
                if (s < 0.97f) world(c, old_, t0, 1 - 0.12f * tilt, -1.2f * W_ * s, 0, 1, 2.5f * tilt, a);
                if (s > 0.03f) world(c, page_, t1, 1 - 0.12f * tilt, 1.2f * W_ * (1 - s), 0, 1, 2.5f * tilt, a);
                break;
            case Cam::Down:
                if (s < 0.97f) world(c, old_, t0, 1 - 0.12f * tilt, 0, -1.2f * H_ * s, 1, -2 * tilt, a);
                if (s > 0.03f) world(c, page_, t1, 1 - 0.12f * tilt, 0, 1.2f * H_ * (1 - s), 1, -2 * tilt, a);
                break;
            case Cam::Dive:
                world(c, old_, t0, std::exp(2.7f * s), 0, 0, 1, 9 * s, a * std::clamp((0.62f - s) / 0.35f, 0.0f, 1.0f), f.x, f.y);
                world(c, page_, t1, std::exp(-2.0f * (1 - s)), 0, 0, 1, -9 * (1 - s), a * std::clamp((s - 0.38f) / 0.35f, 0.0f, 1.0f));
                break;
            case Cam::Pull:
                world(c, old_, t0, std::exp(-2.0f * s), 0, 0, 1, -9 * s, a * std::clamp((0.62f - s) / 0.35f, 0.0f, 1.0f), f.x, f.y);
                world(c, page_, t1, std::exp(2.2f * (1 - s)), 0, 0, 1, 9 * (1 - s), a * std::clamp((s - 0.38f) / 0.35f, 0.0f, 1.0f));
                break;
            }
        }
    }

    static Pose blend(const Pose& a, const Pose& b, float w) {
        auto m = [w](float x, float y) { return x + (y - x) * w; };
        float dl = std::fmod(b.lon - a.lon + 900, 360.0f) - 180;
        return {b.at, m(a.x, b.x), m(a.y, b.y), a.r * std::pow(b.r / a.r, w), a.lon + dl * w, m(a.lat, b.lat), m(a.sun, b.sun), m(a.front, b.front), m(a.light, b.light)};
    }
    Pose pose(const Page& p, double t) const {
        if (p.poses.empty()) return {0, W_ / 2, H_ * 1.6f, H_, 0, 10, 90, -40, 1};
        auto when = [](const Pose& a) { return std::round(a.at / beat::EIGHTH) * beat::EIGHTH + LEAD; };
        const double trip = 300;
        size_t j = 0;
        while (j + 1 < p.poses.size() && t >= when(p.poses[j + 1]) - trip * 0.5) ++j;
        Pose now = p.poses[j];
        if (j) now = blend(p.poses[j - 1], now, cut(std::clamp((t - when(now)) / trip + 0.5, 0.0, 1.0)));
        if (moving()) now.lon += static_cast<float>(t) * 0.0022f;
        return now;
    }
    Pose pose_now(double el) const {
        const double u = way(el);
        Pose b = pose(page_, moving() ? el - land_ + LEAD : 60000);
        if (u >= 1) return b;
        const float s = cut(u), hump = std::sin(s * PI);
        Pose p = blend(pose(old_, old_el_ + el), b, s);
        switch (slides_[static_cast<size_t>(i_)].cam) {
        case Cam::Dive: p.r *= std::exp(0.85f * hump); p.lon += 60 * hump; break;
        case Cam::Pull: p.r *= std::exp(-0.7f * hump); p.lon -= 60 * hump; break;
        case Cam::Side: p.x -= 0.35f * W_ * std::sin(2 * PI * s) * 0.5f; p.lon += 95 * hump; break;
        case Cam::Down: p.y -= 0.35f * H_ * std::sin(2 * PI * s) * 0.5f; p.lat += 24 * hump; break;
        }
        return p;
    }

    void render(Canvas& c, Body& b, const Pose& p, bool fresh) const {
        const double t = now();
        if (b.img && !fresh && std::fabs(t - b.at) < 27) return;
        const float reach = p.r * Planet::REACH, margin = 90;
        float x0 = std::max(-reach, -margin - p.x), x1 = std::min(reach, W_ + margin - p.x), y0 = std::max(-reach, -margin - p.y), y1 = std::min(reach, H_ + margin - p.y);
        b.at = t;
        b.x = p.x;
        b.y = p.y;
        b.size = p.r;
        b.img = nullptr;
        if (x1 <= x0 || y1 <= y0) return;
        float dx = 96, dy = 96;
        c.rt()->GetDpi(&dx, &dy);
        const float budget = fresh ? 230000.0f : 420000.0f;
        float z = std::min(dx / 96, std::sqrt(budget / ((x1 - x0) * (y1 - y0))));
        int w = std::max(1, static_cast<int>((x1 - x0) * z)), h = std::max(1, static_cast<int>((y1 - y0) * z));
        b.r = {x0, y0, x1 - x0, y1 - y0};
        b.img = planet_->shot(b.r, w, h, p.r, {p.lon, p.lat, p.sun, p.front, p.light});
    }
    static void paste(Canvas& c, const Body& b, float x, float y, float size, float alpha) {
        if (!b.img) return;
        float z = size / b.size;
        c.image(*b.img, {x + b.r.x * z, y + b.r.y * z, b.r.w * z, b.r.h * z}, alpha);
    }

    void space(Canvas& c, double el) {
        const double u = way(el);
        const Pose p = pose_now(el), q = pose_now(el - 16);
        const Cam cam = slides_[static_cast<size_t>(i_)].cam;
        const float v = u < 1 ? cut(u) - cut(way(el - 16)) : 0, far_x = u < 1 && cam == Cam::Side ? cut(u) : 0, far_y = u < 1 && cam == Cam::Down ? cut(u) : 0;
        const float zoom = u < 1 && cam == Cam::Dive ? 1 + 1.4f * cut(u) : u < 1 && cam == Cam::Pull ? 2.4f - 1.4f * cut(u) : 1;
        for (int i = 0; i < 170; ++i) {
            float depth = 0.25f + 0.75f * noise(i, 40), x = fract(noise(i, 41) - 0.8f * far_x * depth + 0.07 * i_) * W_, y = fract(noise(i, 42) - 0.8f * far_y * depth + 0.05 * i_) * H_;
            float rx = x - W_ / 2, ry = y - H_ / 2, z = 1 + (zoom - 1) * depth;
            z = z > 1.7f ? z - 0.7f : z;
            x = W_ / 2 + rx * z;
            y = H_ / 2 + ry * z;
            float a = (0.16f + 0.55f * noise(i, 43) * depth) * (0.8f + 0.2f * beat_.clap), size = (0.8f + 0.9f * noise(i, 44)) * k_;
            float sx = cam == Cam::Side ? -v * W_ * 1.3f * depth : cam == Cam::Down ? 0 : rx * v * 1.5f * depth, sy = cam == Cam::Down ? -v * H_ * 1.3f * depth : cam == Cam::Side ? 0 : ry * v * 1.5f * depth;
            if (cam == Cam::Pull) sx = -sx, sy = -sy;
            if (std::hypot(sx, sy) > 2) c.line(x, y, x + sx, y + sy, ink(false).with_alpha(std::min(0.8f, a * 1.3f)), size);
            else c.fill_rect({x - size / 2, y - size / 2, size, size}, ink(false).with_alpha(a));
        }
        if (!planet_->ready()) return;
        if (shown_at_ < 0) shown_at_ = now();
        const float in = moving() ? static_cast<float>(ease_out((now() - shown_at_) / 500)) : 1.0f;
        const float run = std::hypot(p.x - q.x, p.y - q.y) + std::fabs(p.r - q.r);
        render(c, main_, p, u < 1 || run > 0.5f);
        const float punch = 1 + 0.012f * beat_.kick + 0.04f * beat_.drop;
        if (run > 5) {
            for (int j = 4; j >= 1; --j) {
                Pose g = blend(p, q, static_cast<float>(j) * 0.35f);
                paste(c, main_, p.x + (q.x - p.x) * static_cast<float>(j) * 0.35f, p.y + (q.y - p.y) * static_cast<float>(j) * 0.35f, g.r * punch, 0.30f * in);
            }
            paste(c, main_, p.x, p.y, p.r * punch, 0.72f * in);
        } else paste(c, main_, p.x, p.y, p.r * punch, in);
        const float w = u < 1 ? cut(u) : 1;
        auto dark = [&](const Page& g, float a) {
            if (g.floor <= 0 || a <= 0.01f) return;
            const float h = std::min(90 * k_, (H_ - g.floor) * 0.6f);
            c.vgradient_rect({0, g.floor, W_, h}, paper(false, 0), paper(false, 0.72f * a));
            c.fill_rect({0, g.floor + h, W_, H_ - g.floor - h}, paper(false, 0.72f * a));
        };
        dark(old_, 1 - w);
        dark(page_, w);
    }
    void globe(float x, float y, float r, float lon, float lat, float sun, float front, int delay, float light = 1) {
        auto b = std::make_shared<Body>();
        put(delay, [=, this](Canvas& c, double t) {
            if (!planet_->ready()) return;
            render(c, *b, {0, x, y, r, lon + (moving() ? static_cast<float>(t) * 0.004f : 0), lat, sun, front, light}, false);
            float p = settle(t / 800);
            paste(c, *b, x, y, r * p * (1 + 0.012f * beat_.kick), std::min(1.0f, p * 1.5f));
        });
    }
    void fly(int at, float x, float y, float r, float lon, float lat, float sun, float front, float light = 1) { page_.poses.push_back({at, x, y, r, lon, lat, sun, front, light}); }
    void horizon(float top, float lon, float lat, float light = 1) {
        page_.floor = top + 14 * k_;
        float r = std::max(W_ * 0.80f, H_ * 1.05f);
        fly(0, W_ / 2, top + r * 1.12f, r * 1.12f, lon, lat, 96, -44, light);
    }
    static void orbit(Pen& p, float cx, float cy, float r, float rx, float ry, float deg) {
        const float ca = std::cos(deg * PI / 180), sa = std::sin(deg * PI / 180);
        auto at = [&](float a) { return D2D1_POINT_2F{cx + std::cos(a) * rx * ca - std::sin(a) * ry * sa, cy + std::cos(a) * rx * sa + std::sin(a) * ry * ca}; };
        float a0 = -PI / 2, a1 = 3 * PI / 2;
        while (a0 < 0 && std::hypot(at(a0).x - cx, at(a0).y - cy) < r) a0 += 0.01f;
        while (a1 > PI && std::hypot(at(a1).x - cx, at(a1).y - cy) < r) a1 -= 0.01f;
        for (int i = 0; i <= 200; ++i) {
            auto q = at(a1 + (a0 - a1) * static_cast<float>(i) / 200);
            p.to(q.x, q.y);
        }
    }

    void trace(double el, double u) {
        auto bend = [&](const Page& p, double t) {
            Pen pen;
            if (p.shape) p.shape(pen, moving() ? t : 60000);
            else pen.to(-20, H_ / 2), pen.to(W_ + 20, H_ / 2);
            return pen.even(N);
        };
        pts_ = bend(page_, el - land_ + LEAD);
        if (u >= 1) return;
        auto from = bend(old_, old_el_ + el);
        for (size_t i = 0; i < N; ++i) {
            float q = static_cast<float>(i) / (N - 1), w = static_cast<float>(ease_io(u * 1.4 - 0.4 * q)), b = std::sin(w * PI);
            pts_[i].x = from[i].x + (pts_[i].x - from[i].x) * w;
            pts_[i].y = from[i].y + (pts_[i].y - from[i].y) * w + b * 34 * k_ * std::sin(q * 9 + static_cast<float>(u) * 5);
        }
    }

    void draw_line(Canvas& c, Color col) const {
        if (pts_.size() < 2) return;
        static gfx::ComPtr<ID2D1StrokeStyle> round = [] {
            gfx::ComPtr<ID2D1StrokeStyle> s;
            gfx::d2d()->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &s);
            return s;
        }();
        auto stroke = [&](size_t a, size_t b, Color q, float w) {
            gfx::ComPtr<ID2D1PathGeometry> g;
            gfx::ComPtr<ID2D1GeometrySink> s;
            if (b <= a || FAILED(gfx::d2d()->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return;
            s->BeginFigure(pts_[a], D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddLines(pts_.data() + a + 1, static_cast<UINT32>(b - a));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
            s->Close();
            c.rt()->DrawGeometry(g.Get(), c.brush(q), w, round.Get());
        };
        stroke(0, N - 1, col, (2.6f + 0.9f * beat_.kick) * k_);
        if (!moving()) return;
        float p = fract(now() / (2 * beat::BEAT)) * 1.2f - 0.1f;
        for (int j = 0; j < 4; ++j) {
            float half = 0.034f - 0.008f * static_cast<float>(j);
            size_t a = static_cast<size_t>(std::clamp(p - half, 0.0f, 1.0f) * (N - 1)), b = static_cast<size_t>(std::clamp(p + half, 0.0f, 1.0f) * (N - 1));
            stroke(a, b, col, (3.4f + 1.1f * static_cast<float>(j)) * k_);
        }
    }

    static Sight follow(const std::vector<Aim>& aims, double t) {
        if (aims.empty()) return {0, 0, 0, 0};
        auto when = [](const Aim& a) { return std::round(a.at / beat::EIGHTH) * beat::EIGHTH + LEAD; };
        size_t j = 0;
        const double trip = 2 * beat::EIGHTH;
        while (j + 1 < aims.size() && t >= when(aims[j + 1]) - trip) ++j;
        const Aim& b = aims[j];
        float lock = static_cast<float>(std::exp(-std::max(0.0, t - when(b)) / 170));
        if (j == 0) return {b.x, b.y, b.r, lock};
        const Aim& a = aims[j - 1];
        float w = static_cast<float>(ease_io((t - when(b) + trip) / trip));
        if (w < 1) lock = 0;
        return {a.x + (b.x - a.x) * w, a.y + (b.y - a.y) * w, (a.r + (b.r - a.r) * w) * (1 + 0.35f * std::sin(w * PI)), lock};
    }
    Sight sight(double el, double u) const {
        Sight b = follow(page_.aims, moving() ? el - land_ + LEAD : 60000);
        if (u >= 1) return b;
        Sight a = follow(old_.aims, old_el_ + el);
        if (old_.aims.empty()) a = {W_ / 2, H_ / 2, 0, 0};
        if (page_.aims.empty()) b = {W_ / 2, H_ / 2, 0, 0};
        if (a.r <= 0) a.x = b.x, a.y = b.y;
        if (b.r <= 0) b.x = a.x, b.y = a.y;
        float w = static_cast<float>(ease_io(u));
        return {a.x + (b.x - a.x) * w, a.y + (b.y - a.y) * w, a.r + (b.r - a.r) * w, u > 0.9 ? b.lock : 0};
    }
    void draw_sight(Canvas& c, const Sight& s, Color col) const {
        if (s.r < 6) return;
        const float turn = moving() ? static_cast<float>(std::fmod(now() * 0.02, 360.0)) : 0, jump = s.lock * s.lock, r = s.r + 30 * k_ * jump;
        for (int i = 0; i < 4; ++i) c.arc(s.x, s.y, r, turn + static_cast<float>(i) * 90 + 12, 66 - 40 * s.lock, col.with_alpha(0.9f), 1.6f * k_);
        for (int i = 0; i < 4; ++i) {
            float a = static_cast<float>(i) * PI / 2, x = std::cos(a), y = std::sin(a), r0 = r + 5 * k_, r1 = r0 + (9 + 6 * beat_.kick) * k_;
            c.line(s.x + x * r0, s.y + y * r0, s.x + x * r1, s.y + y * r1, col, 1.6f * k_);
            c.line(s.x + x * (r1 + 8 * k_), s.y + y * (r1 + 8 * k_), s.x + x * 3000, s.y + y * 3000, col.with_alpha(0.10f + 0.35f * jump), 1);
        }
        const float b = r + 12 * k_ + 46 * k_ * jump, arm = std::min(16 * k_, b * 0.4f);
        for (int i = 0; i < 4; ++i) {
            float sx = i & 1 ? 1.0f : -1.0f, sy = i & 2 ? 1.0f : -1.0f, x = s.x + sx * b, y = s.y + sy * b;
            c.line(x, y, x - sx * arm, y, col, 2 * k_);
            c.line(x, y, x, y - sy * arm, col, 2 * k_);
        }
    }

    void hud(Canvas& c, double el, double at) {
        Color col = ink(false);
        float a = i_ == 0 && moving() && !still_ ? static_cast<float>(ease_out((el - land_) / 600)) : 1.0f, y = H_ - 26;
        if (a > 0) {
            int cnt = static_cast<int>(slides_.size());
            std::string nm = d()["user"]["name"].str();
            c.text(nm, face_font(13, 400), {24, y - 12, W_ * 0.4f, 24}, col.with_alpha(0.6f * a), HAlign::Left, VAlign::Middle, false, true);
            c.text(std::to_string(i_ + 1) + " / " + std::to_string(cnt), face_font(13, 400), {W_ - 124, y - 12, 100, 24}, col.with_alpha(0.6f * a), HAlign::Right, VAlign::Middle);
            double in = hold_ || end_ <= t0_ + land_ ? 1 : std::clamp((at - t0_ - land_) / (end_ - t0_ - land_), 0.0, 1.0);
            c.fill_rect({0, H_ - 2, W_ * static_cast<float>((i_ + in) / cnt), 2}, col.with_alpha(0.85f * a));
        }
        int last = static_cast<int>(buttons_.size()) - 1;
        if (has_song())
            c.text(wr_.app.v_wr_snd.get() ? glyph::SOUND : glyph::SOUND_OFF, F().icon, {W_ - 86, 12, 40, 40}, col.with_alpha(hot_ >= 0 && hot_ == last - 1 ? 1.0f : 0.6f), HAlign::Center, VAlign::Middle);
        c.text(glyph::CLOSE, F().icon, {W_ - 46, 12, 40, 40}, col.with_alpha(hot_ == last ? 1.0f : 0.6f), HAlign::Center, VAlign::Middle);
    }

    void put(int delay, std::function<void(Canvas&, double)> fn) { page_.items.push_back({delay, std::move(fn)}); }
    void aim(int at, float x, float y, float r) { page_.aims.push_back({at, x, y, r}); }

    float say(float x, float y, const std::string& txt, float px, int weight = 400, float alpha = 1, char anchor = 'c', int delay = 0, float room = 0, bool wrap = false) {
        px *= k_;
        if (room <= 0) room = W_ * 0.88f;
        float w = gfx::measure(txt, face_font(px, weight)).w;
        if (!wrap && w > room) {
            px *= std::max(0.74f, room / w * 0.99f);
            w = gfx::measure(txt, face_font(px, weight)).w;
        }
        bool cutoff = !wrap && w > room;
        auto tl = std::make_shared<gfx::TextLayout>();
        HAlign al = anchor == 'c' ? HAlign::Center : anchor == 'e' ? HAlign::Right : HAlign::Left;
        tl->set(txt, face_font(px, weight), wrap || cutoff ? room : gfx::kInf, wrap, al, cutoff);
        SizeF s = tl->size();
        float bw = wrap || cutoff ? room : s.w, bx = anchor == 'c' ? x - bw / 2 : anchor == 'e' ? x - bw : x, by = y - s.h / 2;
        Color col = tone(alpha);
        put(delay, [=](Canvas& c, double t) {
            float p = settle(t / 720);
            if (p >= 0.999f) {
                c.layout(*tl, bx, by, col);
                return;
            }
            c.push_clip({bx - 6, by, bw + 12, s.h});
            c.layout(*tl, bx, by + s.h * 1.05f * (1 - p), col);
            c.pop_clip();
        });
        return std::min(bw, s.w);
    }

    float roll(float x, float y, int64_t value, float px, int weight = 700, char anchor = 'c', int delay = 0, float room = 0) {
        px *= k_;
        if (room <= 0) room = W_ * 0.88f;
        std::string s = n(value);
        auto wide = [&](float q) {
            float w = 0;
            for (char ch : s) w += gfx::measure(std::string(1, ch), face_font(q, weight)).w;
            return w;
        };
        float w = wide(px);
        if (w > room) {
            px *= room / w;
            w = wide(px);
        }
        struct Wheel {
            float x, w;
            int digit;
            std::shared_ptr<gfx::TextLayout> own;
        };
        auto line = [&](const std::string& q) {
            auto tl = std::make_shared<gfx::TextLayout>();
            tl->set(q, face_font(px, weight), gfx::kInf, false, HAlign::Left, false);
            return tl;
        };
        std::vector<std::shared_ptr<gfx::TextLayout>> digits;
        for (char q = '0'; q <= '9'; ++q) digits.push_back(line(std::string(1, q)));
        std::vector<Wheel> wheels;
        float left = anchor == 'c' ? x - w / 2 : anchor == 'e' ? x - w : x, at = left;
        for (char ch : s) {
            std::string q(1, ch);
            float cw = gfx::measure(q, face_font(px, weight)).w;
            bool dig = ch >= '0' && ch <= '9';
            wheels.push_back({at, cw, dig ? ch - '0' : -1, dig ? nullptr : line(q)});
            at += cw;
        }
        float h = digits[0]->size().h, top = y - h / 2;
        Color col = tone(1);
        put(delay, [=](Canvas& c, double t) {
            bool done = t > 2200;
            if (!done) c.push_clip({left - 8, top + h * 0.06f, w + 16, h * 0.88f});
            for (size_t i = 0; i < wheels.size(); ++i) {
                auto& q = wheels[i];
                if (q.digit < 0) {
                    float p = settle((t - 200) / 700);
                    c.layout(*q.own, q.x, top + h * (1 - p), col);
                    continue;
                }
                float p = settle(t / (900 + 120.0 * static_cast<double>(i))), pos = static_cast<float>(q.digit) - (10 + static_cast<float>(q.digit)) * (1 - p);
                int a = static_cast<int>(std::floor(pos));
                float f = pos - static_cast<float>(a);
                for (int j = 0; j < 2; ++j) {
                    int v = a + j;
                    if (v < -9 || (j && f < 0.002f)) continue;
                    c.layout(*digits[static_cast<size_t>(((v % 10) + 10) % 10)], q.x, top + h * (static_cast<float>(j) - f), col);
                }
            }
            if (!done) c.pop_clip();
        });
        return w;
    }

    void pic(float x, float y, float size, Pic fn, int delay) {
        put(delay, [=](Canvas& c, double t) {
            float p = settle(t / 620), s = size * p;
            if (s < 2) return;
            RectF r{x - s / 2, y - s / 2, s, s};
            c.push_layer(r, s / 2, 1);
            fn(c, {x - size / 2, y - size / 2, size, size});
            c.pop_layer();
        });
    }
    void shape(Shape s) { page_.shape = std::move(s); }

    void make_slides() {
        for (auto& p : d()["people"].arr())
            if (I(p["mine"]) + I(p["theirs"])) people_.push_back(&p);
        for (auto& s : d()["servers"].arr())
            if (I(s["count"])) servers_.push_back(&s);
        auto on = [this](void (Story::*fn)(), Cam cam) { slides_.push_back({[this, fn] { (this->*fn)(); }, cam}); };
        on(&Story::s_intro, Cam::Dive);
        on(&Story::s_total, Cam::Dive);
        on(&Story::s_split, Cam::Side);
        if (!people_.empty()) {
            on(&Story::s_person, Cam::Dive);
            if (duo_rows().size() >= 2) on(&Story::s_duo, Cam::Side);
            if (people_.size() > 1) on(&Story::s_people, Cam::Down);
        }
        if (D(voice()["total"]) >= 600 && !voice()["with"].empty()) on(&Story::s_voice, Cam::Dive);
        if (!servers_.empty()) {
            on(&Story::s_server, Cam::Dive);
            if (servers_.size() > 1) on(&Story::s_servers, Cam::Down);
        }
        double hs = 0;
        for (auto& h : fun()["hours"].arr()) hs += h.as_num();
        if (hs > 0) on(&Story::s_clock, Cam::Side);
        if (fun()["busiest"].is_array()) on(&Story::s_busiest, Cam::Dive);
        if (!fun()["emoji"].empty()) on(&Story::s_emoji, Cam::Side);
        if (I(fun()["counts"]["laughs"])) on(&Story::s_laughs, Cam::Pull);
        if (!fun()["words"].empty()) on(&Story::s_words, Cam::Down);
        on(&Story::s_summary, Cam::Pull);
    }

    void build_opening() {
        page_ = Page{};
        const char* words[] = {"days", "of Discord", "in one line"};
        for (int j = 0; j < 3; ++j) {
            std::string s = j ? words[j] : std::to_string(d()["days"].as_int(365)) + " " + words[0];
            size_t from = page_.items.size();
            say(W_ / 2, H_ * 0.5f, s, 68, 700, 1, 'c', 0);
            auto in = page_.items[from].draw;
            float lift = 80 * k_;
            bool last = j == 2;
            page_.items[from] = {231 + j * 692, [=](Canvas& c, double t) {
                double out = last ? 0 : std::clamp((t - 540) / 150, 0.0, 1.0);
                if (out >= 1) return;
                if (out <= 0) return in(c, t);
                D2D1_MATRIX_3X2_F m;
                c.rt()->GetTransform(&m);
                c.rt()->SetTransform(D2D1::Matrix3x2F::Translation(0, -lift * static_cast<float>(out * out)) * m);
                c.push_layer({-2000, -2000, 9000, 9000}, 0, static_cast<float>(1 - out));
                in(c, t);
                c.pop_layer();
                c.rt()->SetTransform(m);
            }};
        }
        const float u = std::min(H_, W_ * 0.7f), cy = H_ * 0.5f;
        fly(0, W_ / 2, cy, u * 0.07f, -60, 5, 28, -52);
        fly(462, W_ / 2, cy, u * 0.13f, -30, 10, 28, -48);
        fly(923, W_ / 2, cy, u * 0.21f, -5, 18, 28, -44);
        fly(1385, W_ / 2, cy, u * 0.30f, 12, 26, 28, -40);
        fly(1846, W_ / 2, cy, u * 0.42f, 18, 36, 28, -36);
        aim(0, W_ / 2, cy, 40 * k_);
        aim(923, W_ / 2, cy, 90 * k_);
        aim(1846, W_ / 2, cy, u * 0.2f);
        shape([this](Pen& p, double t) {
            float y = H_ * 0.86f, grow = settle(t / 900), half = (W_ / 2 + 20) * grow, beat = static_cast<float>(std::exp(-std::fmod(std::max(0.0, t - LEAD), 2 * beat::BEAT) / 190.0)) * 92 * k_;
            p.to(W_ / 2 - half - 1, y);
            if (t > 300) {
                const float X[] = {-70, -44, -26, -8, 12, 30, 52, 76}, Y[] = {0, -0.18f, 0.1f, -1, 0.62f, -0.12f, 0.06f, 0};
                for (int i = 0; i < 8; ++i) p.to(W_ / 2 + X[i] * k_, y + Y[i] * beat);
            }
            p.to(W_ / 2 + half + 1, y);
        });
    }

    void s_intro() {
        const Json& q = d()["user"];
        const std::string nm = q["name"].str();
        const float u = std::min(H_, W_ * 0.7f), px = W_ * 0.77f, py = H_ * 0.5f, r = u * 0.33f, x = W_ * 0.07f, s = 64 * k_;
        fly(0, px, py, r, 12, 32, 148, 22);
        shape([=, this](Pen& p, double t) { orbit(p, px, py, r, r * (1.26f + 0.02f * beat_.kick), r * 0.36f * settle(t / 900), -18); });
        pic(x + s / 2, H_ * 0.30f, s, face(q, 0.5f), 231);
        say(x + s + 18 * k_, H_ * 0.30f, nm.empty() ? std::string("Your year") : nm, 28, 600, 1, 'w', 231, W_ * 0.28f);
        say(x, H_ * 0.45f, "Discord", 104, 700, 1, 'w', 0);
        say(x, H_ * 0.585f, "Wrapped", 104, 700, 1, 'w', 231);
        auto f = [](double ts) { return local_time_str("%d %b %Y", ts); };
        say(x, H_ * 0.71f, f(D(d()["since"])) + " to " + f(D(d()["when"])), 18, 400, 0.65f, 'w', 923);
        aim(0, px - r * 0.5f, py + r * 0.4f, 60 * k_);
        aim(923, px + r * 0.45f, py - r * 0.1f, 40 * k_);
        aim(1846, px + r * 0.06f, py - r * 0.34f, 24 * k_);
        aim(3692, px - r * 0.42f, py + r * 0.12f, 30 * k_);
        aim(5538, px + r * 0.06f, py - r * 0.34f, 18 * k_);
    }

    void s_total() {
        float cx = W_ / 2, cy = H_ * 0.335f;
        say(cx, H_ * 0.17f, "You sent", 26, 400, 0.75f, 'c', 0);
        float w = roll(cx, cy, I(d()["total"]), 176, 700, 'c', 0);
        (void)w;
        say(cx, H_ * 0.50f, "messages " + period(), 26, 400, 0.75f, 'c', 462);
        double per_day = D(d()["total"]) / std::max<int64_t>(1, d()["days"].as_int(365));
        int64_t avg = I(fun()["avg_len"]), pages = I(d()["total"]) * std::max<int64_t>(10, avg ? avg : 25) / 1800;
        say(cx, H_ * 0.90f, "About " + fmt_f(per_day, 0) + " a day, or " + n(pages) + " pages of text", 17, 400, 0.6f, 'c', 1385);
        const float top = H_ * 0.60f;
        horizon(top, 15, 2);
        shape([=, this](Pen& p, double) {
            const float r = std::max(W_ * 0.80f, H_ * 1.05f) * 1.12f, q = r + (16 + 5 * beat_.kick) * k_;
            for (int i = 0; i <= 90; ++i) {
                float x = -20 + (W_ + 40) * static_cast<float>(i) / 90, dx = x - W_ / 2;
                p.to(x, top + r - std::sqrt(std::max(0.0f, q * q - dx * dx)));
            }
        });
        if (moving())
            put(0, [=, this](Canvas& c, double t) {
                const float r = std::max(W_ * 0.80f, H_ * 1.05f) * 1.12f;
                int n = static_cast<int>(t / 58);
                for (int j = std::max(0, n - 26); j <= n; ++j) {
                    float p = static_cast<float>((t - j * 58.0) / 1400);
                    if (p <= 0 || p >= 1) continue;
                    float dx = (noise(j, 300) - 0.5f) * W_ * 1.05f, deep = 1 - 0.16f * noise(j, 301), y0 = top + r - std::sqrt(std::max(0.0f, r * r * deep * deep - dx * dx)), rise = H_ * 0.72f * p * p;
                    float a = dx / r, len = (14 + 90 * p) * k_, x = W_ / 2 + dx + rise * a, y = y0 - rise;
                    c.line(x, y, x - len * a, y + len, ink(false).with_alpha(0.55f * std::sin(PI * p)), 1.5f * k_);
                }
            });
        aim(231, cx, top, 0);
    }

    void s_split() {
        say(W_ / 2, H_ * 0.12f, "Where they went", 40, 600, 1, 'c', 0);
        const char* names[] = {"Servers", "DMs", "Group chats"};
        int64_t v[] = {I(d()["server_total"]), I(d()["dm_total"]), I(d()["group_total"])}, tot = std::max<int64_t>(1, I(d()["total"]));
        std::array<float, 3> r{}, x{W_ * 0.2f, W_ * 0.5f, W_ * 0.8f};
        float base = H_ * 0.72f;
        int best = 0;
        for (int j = 0; j < 3; ++j) {
            float share = static_cast<float>(v[j]) / static_cast<float>(tot);
            r[static_cast<size_t>(j)] = std::max(12 * k_, std::sqrt(share) * 182 * k_);
            if (v[j] > v[best]) best = j;
        }
        for (auto& q : r) q = std::min(q, W_ * 0.142f);
        shape([=, this](Pen& p, double t) {
            p.to(-20, base);
            for (size_t j = 0; j < 3; ++j) {
                float q = r[j] * (0.15f + 0.85f * settle((t - 231.0 * static_cast<double>(j)) / 900)) * (1 + 0.03f * beat_.kick);
                p.loop(x[j], base - q, q);
            }
            p.to(W_ + 20, base);
        });
        for (int j = 0; j < 3; ++j) {
            size_t q = static_cast<size_t>(j);
            int dl = 231 + j * 231;
            bool in = r[q] > 48 * k_;
            if (j != best) globe(x[q], base - r[q], std::max(4 * k_, r[q] - 12 * k_), j * 110.0f - 60, 12, 140, 14, dl, 0.6f);
            say(x[q], in ? base - r[q] : base - 2 * r[q] - 30 * k_, std::to_string(v[j] * 100 / tot) + "%", in ? std::min(64.0f, r[q] / k_ * 0.62f) : 28, 700, 1, 'c', dl + 231);
            say(x[q], base + 44 * k_, names[j], 24, 600, 1, 'c', dl, W_ * 0.27f);
            say(x[q], base + 74 * k_, n(v[j]), 18, 400, 0.6f, 'c', dl);
        }
        fly(0, x[static_cast<size_t>(best)], base - r[static_cast<size_t>(best)], r[static_cast<size_t>(best)] - 12 * k_, 20, 25, 140, 14, 0.6f);
        for (int j = 0; j < 3; ++j)
            if (j != best) aim(231 + j * 462, x[static_cast<size_t>(j)], base - r[static_cast<size_t>(j)], r[static_cast<size_t>(j)] + 14 * k_);
        aim(1846, x[static_cast<size_t>(best)], base - r[static_cast<size_t>(best)], r[static_cast<size_t>(best)] + 14 * k_);
    }

    void s_person() {
        const Json& p = *people_[0];
        int64_t mine = I(p["mine"]), theirs = I(p["theirs"]);
        float r = std::min(H_ * 0.19f, W_ * 0.14f), cx = W_ * 0.28f, cy = H_ * 0.46f, tx = W_ * 0.54f, room = W_ * 0.40f;
        shape([=, this](Pen& pen, double) {
            float q = r * (1 + 0.02f * beat_.kick);
            pen.to(-20, cy + q);
            pen.loop(cx, cy, q);
            pen.to(W_ + 20, cy + q);
        });
        pic(cx, cy, 2 * r - 24 * k_, face(p, 0.5f), 1385);
        const float u = std::min(H_, W_ * 0.7f);
        fly(0, cx, cy, u * 0.30f, -70, 10, 140, 25);
        fly(462, cx, cy, u * 0.46f, 60, 30, 140, 25);
        fly(923, cx, cy, u * 0.80f, 21, 46, 140, 30);
        fly(1385, cx, cy, u * 0.355f, 21, 40, 140, 18, 0.85f);
        aim(0, cx - 90 * k_, cy + 70 * k_, 34 * k_);
        aim(462, cx + 80 * k_, cy - 60 * k_, 46 * k_);
        aim(923, cx, cy, 30 * k_);
        aim(1385, cx, cy, r + 18 * k_);
        say(tx, H_ * 0.225f, "Your number one", 24, 400, 0.7f, 'w', 692);
        say(tx, H_ * 0.325f, p["name"].str(), 74, 700, 1, 'w', 923, room);
        roll(tx, H_ * 0.465f, mine + theirs, 52, 700, 'w', 1385, room);
        say(tx, H_ * 0.545f, "messages between you", 20, 400, 0.7f, 'w', 1385);
        std::string s = n(mine) + " from you, " + n(theirs) + " from them";
        say(tx, H_ * 0.775f, s, 19, 400, 0.7f, 'w', 1846, room);
        if (I(p["call_secs"])) say(tx, H_ * 0.82f, fmt_hm(D(p["call_secs"])) + " on calls", 19, 400, 0.7f, 'w', 2077, room);
    }

    void s_duo() {
        const Json& p = *people_[0];
        const float cx = W_ / 2, cy = H_ * 0.25f, r = 74 * k_, rx = 250 * k_, ry = 62 * k_, deg = -9;
        fly(0, cx, cy, r, 10, 20, 140, 22);
        shape([=](Pen& pen, double t) { orbit(pen, cx, cy, r, rx * settle(t / 900) + 1, ry * settle(t / 900) + 1, deg); });
        auto me = face(d()["user"], 0.5f), them = face(p, 0.5f);
        page_.front.push_back({231, [=, this](Canvas& c, double t) {
            const float ca = std::cos(deg * PI / 180), sa = std::sin(deg * PI / 180), in = settle(t / 800);
            for (int j = 0; j < 2; ++j) {
                float a = (moving() ? static_cast<float>(std::fmod(t * 0.00062, 2.0 * PI)) : 0.35f) + static_cast<float>(j) * PI + 0.35f, x0 = std::cos(a) * rx, y0 = std::sin(a) * ry;
                float x = cx + x0 * ca - y0 * sa, y = cy + x0 * sa + y0 * ca, near_by = 0.82f + 0.18f * std::sin(a), s = 88 * k_ * near_by * in;
                if (s < 3) continue;
                bool behind = std::sin(a) < 0;
                RectF q{x - s / 2, y - s / 2, s, s};
                float hide = behind ? std::clamp((std::hypot(x - cx, y - cy) - (r - s * 0.35f)) / (s * 0.5f), 0.0f, 1.0f) : 1.0f;
                if (hide <= 0.01f) continue;
                c.push_layer(q.inset(-3 * k_), s / 2 + 3 * k_, hide);
                c.fill_rect(q.inset(-4 * k_), ink(false));
                c.pop_layer();
                c.push_layer(q, s / 2, hide);
                (j ? them : me)(c, {x - 44 * k_, y - 44 * k_, 88 * k_, 88 * k_});
                c.pop_layer();
            }
        }});
        aim(0, cx, cy, 0);
        say(cx, H_ * 0.50f, "You and " + p["name"].str(), 46, 700, 1, 'c', 462);
        auto rows = duo_rows();
        float step = std::min(W_ * 0.23f, 270 * k_);
        for (size_t j = 0; j < rows.size(); ++j) {
            float x = cx + (static_cast<float>(j) - static_cast<float>(rows.size() - 1) / 2) * step;
            int dl = 923 + static_cast<int>(j) * 231;
            say(x, H_ * 0.665f, rows[j].first, 50, 700, 1, 'c', dl, step * 0.9f);
            say(x, H_ * 0.765f, rows[j].second, 16, 400, 0.65f, 'c', dl, step * 0.84f, true);
        }
    }

    void s_people() {
        size_t cnt = std::min<size_t>(5, people_.size());
        say(W_ * 0.07f, H_ * 0.12f, "Who you talked to most", 40, 600, 1, 'w', 0, W_ * 0.6f);
        float x0 = W_ * 0.07f, st = W_ * 0.86f / static_cast<float>(cnt), base = H_ * 0.87f, low = 86 * k_, high = H_ * 0.87f - H_ * 0.335f;
        double top = static_cast<double>(I((*people_[0])["mine"]) + I((*people_[0])["theirs"]));
        std::vector<float> hs;
        for (size_t j = cnt; j-- > 0;) {
            const Json& p = *people_[j];
            hs.push_back(low + (high - low) * static_cast<float>(std::sqrt(static_cast<double>(I(p["mine"]) + I(p["theirs"])) / std::max(1.0, top))));
        }
        shape([=, this](Pen& pen, double t) {
            pen.to(-20, base);
            pen.to(x0, base);
            for (size_t j = 0; j < hs.size(); ++j) {
                float h = hs[j] * settle((t - 231.0 * static_cast<double>(j)) / 800), x = x0 + static_cast<float>(j) * st;
                pen.to(x, base - h);
                pen.to(x + st, base - h);
            }
            pen.to(x0 + st * static_cast<float>(hs.size()), base);
            pen.to(W_ + 20, base);
        });
        {
            const float gx = x0 + (static_cast<float>(cnt) - 0.5f) * st, gy = base - hs.back() - 51 * k_;
            fly(0, gx, gy, 118 * k_, -20, 15, 150, 10, 0.8f);
        }
        for (size_t j = 0; j < cnt; ++j) {
            const Json& p = *people_[cnt - 1 - j];
            float x = x0 + (static_cast<float>(j) + 0.5f) * st, y = base - hs[j], s = (j + 1 == cnt ? 74 : 56) * k_;
            int dl = 231 + static_cast<int>(j) * 231;
            pic(x, y - s / 2 - 14 * k_, s, face(p, 0.5f), dl + 231);
            say(x, y + 28 * k_, p["name"].str(), 20, 600, 1, 'c', dl + 231, st * 0.86f);
            say(x, y + 55 * k_, n(I(p["mine"]) + I(p["theirs"])), 17, 400, 0.65f, 'c', dl + 231, st * 0.86f);
            aim(dl + 231, x, y - s / 2 - 14 * k_, s / 2 + 9 * k_);
        }
    }

    void s_voice() {
        const Json& v = voice();
        double hrs = D(v["total"]) / 3600;
        bool h = hrs >= 10;
        float cx = W_ / 2;
        say(cx, H_ * 0.13f, "You talked for", 26, 400, 0.75f, 'c', 0);
        roll(cx, H_ * 0.285f, static_cast<int64_t>(h ? hrs : D(v["total"]) / 60), 160, 700, 'c', 0);
        say(cx, H_ * 0.435f, h ? "hours on voice and calls" : "minutes on voice and calls", 26, 400, 0.75f, 'c', 462);
        shape([this](Pen& p, double t) {
            float y = H_ * 0.60f, g = settle(t / 900) * (0.35f + 0.75f * beat_.kick + 0.35f * beat_.clap), m = static_cast<float>(std::fmod(t, 600000.0)) * 0.004f;
            for (int i = 0; i <= 420; ++i) {
                float q = static_cast<float>(i) / 420, u = q * 2 - 1, env = std::exp(-u * u * 5);
                p.to(-20 + (W_ + 40) * q, y + 74 * k_ * env * g * std::sin(q * 96 + m) * (0.55f + 0.45f * std::sin(q * 23 - m * 1.4f)));
            }
        });
        horizon(H_ * 0.69f, 100, -4, 0.8f);
        size_t cnt = std::min<size_t>(3, v["with"].size());
        float st = W_ * 0.29f, s = 60 * k_, y = H_ * 0.82f;
        for (size_t j = 0; j < cnt; ++j) {
            const Json& p = v["with"][j];
            float x = cx + (static_cast<float>(j) - static_cast<float>(cnt - 1) / 2) * st - st * 0.40f + s / 2;
            int dl = 1385 + static_cast<int>(j) * 231;
            pic(x, y, s, face(p, 0.5f), dl);
            say(x + s / 2 + 32 * k_, y - 12 * k_, p["name"].str("?"), 20, 600, 1, 'w', dl, st * 0.88f - s - 32 * k_);
            say(x + s / 2 + 32 * k_, y + 14 * k_, fmt_hm(D(p["total"])), 17, 400, 0.65f, 'w', dl);
            if (j == 0) aim(1846, x, y, s / 2 + 9 * k_);
        }
        page_.aims.insert(page_.aims.begin(), Aim{0, cx, H_ * 0.60f, 0});
    }

    void s_server() {
        const Json& g = *servers_[0];
        float R = std::min(H_ * 0.27f, W_ * 0.20f), in = R * 0.47f, cx = W_ * 0.28f, cy = H_ * 0.46f, tx = W_ * 0.55f, room = W_ * 0.39f;
        shape([=, this](Pen& p, double t) {
            float turns = 3 * settle(t / 1500) + 1;
            p.to(-20, cy + R);
            const int m = 260;
            for (int i = 0; i <= m; ++i) {
                float q = static_cast<float>(i) / m, r = R + (in - R) * q + 3 * k_ * beat_.kick, a = PI / 2 - q * turns * 2 * PI;
                p.to(cx + std::cos(a) * r, cy + std::sin(a) * r);
            }
        });
        pic(cx, cy, 2 * in - 20 * k_, base_icon(g, 0.5f), 923);
        fly(0, cx, cy, R * 1.9f, -100, 30, 140, 24);
        fly(462, cx, cy, R * 1.35f, -40, 34, 140, 24);
        fly(923, cx, cy, R * 0.97f, 21, 36, 140, 22, 0.7f);
        aim(0, cx - 60 * k_, cy + 50 * k_, 30 * k_);
        aim(462, cx + 50 * k_, cy - 30 * k_, 60 * k_);
        aim(923, cx, cy, R + 16 * k_);
        say(tx, H_ * 0.235f, "Your home server", 24, 400, 0.7f, 'w', 231);
        say(tx, H_ * 0.34f, g["name"].str(), 74, 700, 1, 'w', 462, room);
        roll(tx, H_ * 0.485f, I(g["count"]), 52, 700, 'w', 923, room);
        say(tx, H_ * 0.565f, "messages, " + std::to_string(I(g["count"]) * 100 / std::max<int64_t>(1, I(d()["total"]))) + "% of all you sent", 20, 400, 0.7f, 'w', 923, room);
        const Json& ch = g["channels"].empty() && !d().contains("v") ? d()["channels"] : g["channels"];
        if (!ch.empty() && !ch[size_t(0)]["name"].str().empty()) {
            say(tx, H_ * 0.68f, "Mostly in #" + ch[size_t(0)]["name"].str(), 22, 600, 1, 'w', 1385, room);
            say(tx, H_ * 0.73f, n(I(ch[size_t(0)]["count"])) + " messages there", 18, 400, 0.65f, 'w', 1385, room);
        }
    }

    void s_servers() {
        size_t cnt = std::min<size_t>(5, servers_.size());
        say(W_ * 0.07f, H_ * 0.12f, "Where you hung out", 40, 600, 1, 'w', 0, W_ * 0.6f);
        float x0 = W_ * 0.34f, full = W_ * 0.50f, pitch = H_ * 0.122f, h = pitch * 0.40f, y0 = H_ * 0.27f, gap = (pitch - h) / 2;
        double top = static_cast<double>(std::max<int64_t>(1, I((*servers_[0])["count"])));
        std::vector<float> len;
        for (size_t j = 0; j < cnt; ++j) len.push_back(std::max(h, full * static_cast<float>(static_cast<double>(I((*servers_[j])["count"])) / top)));
        shape([=, this](Pen& p, double t) {
            p.to(-20, y0 - gap * 1.4f);
            p.arc(x0, y0 - gap * 0.7f, gap * 0.7f, -PI / 2, -3 * PI / 2);
            for (size_t j = 0; j < len.size(); ++j) {
                float y = y0 + static_cast<float>(j) * pitch, w = h / 2 + (len[j] - h / 2) * settle((t - 231.0 * static_cast<double>(j)) / 900);
                p.to(x0, y);
                p.arc(x0 + w - h / 2, y + h / 2, h / 2, -PI / 2, PI / 2);
                p.to(x0, y + h);
                if (j + 1 < len.size()) p.arc(x0, y + h + gap, gap, -PI / 2, -3 * PI / 2);
            }
            float y = y0 + static_cast<float>(len.size() - 1) * pitch + h;
            p.arc(x0, y + gap * 0.7f, gap * 0.7f, -PI / 2, -3 * PI / 2);
            p.to(W_ + 20, y + gap * 1.4f);
        });
        for (size_t j = 0; j < cnt; ++j) {
            const Json& g = *servers_[j];
            float y = y0 + static_cast<float>(j) * pitch + h / 2, s = h * 1.15f;
            int dl = 231 + static_cast<int>(j) * 231;
            pic(W_ * 0.07f + s / 2, y, s, base_icon(g, 0.5f), dl);
            say(W_ * 0.07f + s + 12 * k_, y, g["name"].str(), 20, 600, 1, 'w', dl, x0 - gap - W_ * 0.07f - s - 26 * k_);
            say(x0 + len[j] + 16 * k_, y, n(I(g["count"])), 22, j ? 400 : 700, j ? 0.7f : 1.0f, 'w', dl + 231, W_ - x0 - len[j] - 30 * k_);
        }
        fly(0, W_ * 0.93f, H_ * 1.02f, std::min(H_, W_ * 0.7f) * 0.42f, -90, 25, 128, 6, 0.85f);
        aim(0, W_ * 0.07f + h * 0.575f, y0 + h / 2, 0);
    }

    void s_clock() {
        const Json& hours = fun()["hours"];
        const Json& days = fun()["days"];
        int hr = argmax(hours, 24);
        std::string day = days.size() == 7 ? WEEKDAYS[argmax(days, 7)] : "";
        double top = 1;
        for (auto& h : hours.arr()) top = std::max(top, h.as_num());
        std::vector<float> v;
        for (size_t i = 0; i < 24; ++i) v.push_back(static_cast<float>(hours[i].as_num() / top));
        float x0 = W_ * 0.10f, st = W_ * 0.80f / 23, base = H_ * 0.82f, mh = H_ * 0.33f;
        say(W_ * 0.10f, H_ * 0.125f, "You're most active at", 26, 400, 0.75f, 'w', 0);
        say(W_ * 0.10f, H_ * 0.255f, two(hr) + ":00", 140, 700, 1, 'w', 0);
        if (!day.empty()) say(W_ * 0.10f, H_ * 0.385f, "and mostly on a " + day, 24, 400, 0.75f, 'w', 462);
        shape([=, this](Pen& p, double t) {
            float g = settle(t / 1300) * (1 + 0.04f * beat_.kick);
            p.to(-20, base);
            std::vector<D2D1_POINT_2F> q{{x0 - st, base}};
            for (int i = 0; i < 24; ++i) q.push_back({x0 + static_cast<float>(i) * st, base - mh * v[static_cast<size_t>(i)] * g});
            q.push_back({x0 + 24 * st, base});
            p.through(q);
            p.to(W_ + 20, base);
        });
        for (int i = 0; i < 24; i += 6) say(x0 + static_cast<float>(i) * st, base + 30 * k_, two(i) + ":00", 16, 400, 0.55f, 'c', 462 + i * 38);
        const float noon = std::cos((static_cast<float>(hr) - 12) / 12 * PI);
        fly(0, W_ * 0.79f, H_ * 0.245f, 108 * k_, 21, 25, 178, 80);
        fly(923, W_ * 0.79f, H_ * 0.245f, 108 * k_, 21, 25, hr < 12 ? 10.0f : 170.0f, 5 + 62 * noon);
        aim(0, x0, base - mh * v[0], 9 * k_);
        if (hr > 2) aim(692, x0 + static_cast<float>(hr / 2) * st, base - mh * v[static_cast<size_t>(hr / 2)], 11 * k_);
        aim(1385, x0 + static_cast<float>(hr) * st, base - mh * v[static_cast<size_t>(hr)], 16 * k_);
    }

    void s_busiest() {
        const Json& b = fun()["busiest"];
        std::string label = b[size_t(0)].str();
        int y, m, dd;
        if (parse_ymd(label, y, m, dd) && m >= 1 && m <= 12) {
            static const char* mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
            label = std::to_string(dd) + " " + mon[m - 1];
        }
        float cx = W_ / 2;
        say(cx, H_ * 0.13f, "Your biggest day", 26, 400, 0.75f, 'c', 0);
        say(cx, H_ * 0.255f, label, 124, 700, 1, 'c', 231);
        roll(cx, H_ * 0.405f, I(b[size_t(1)]), 58, 700, 'c', 923);
        say(cx, H_ * 0.475f, "messages in one day", 22, 400, 0.75f, 'c', 923);
        float base = H_ * 0.785f, tip = H_ * 0.565f;
        shape([=, this](Pen& p, double t) {
            float g = settle((t - 100) / 600) * (0.86f + 0.14f * beat_.kick);
            p.to(-20, base);
            for (int i = 1; i < 60; ++i) {
                float q = static_cast<float>(i) / 60, x = W_ * q;
                if (std::fabs(x - cx) < 34 * k_) {
                    if (i == 30) {
                        p.to(cx - 30 * k_, base);
                        p.to(cx - 12 * k_, base + 22 * k_ * g);
                        p.to(cx, base + (tip - base) * g);
                        p.to(cx + 13 * k_, base + 34 * k_ * g);
                        p.to(cx + 30 * k_, base);
                    }
                    continue;
                }
                p.to(x, base - 20 * k_ * noise(i, 77) * noise(i, 78) * settle(t / 700));
            }
            p.to(W_ + 20, base);
        });
        horizon(H_ * 0.80f, -70, 4);
        aim(0, cx, base, 22 * k_);
        aim(923, cx, tip, 16 * k_);
        int64_t streak = I(fun()["streak"][size_t(0)]);
        if (streak > 1) {
            say(cx, H_ * 0.90f, std::to_string(streak) + " days in a row without a break. Active on " + std::to_string(I(fun()["active_days"])) + " of " + std::to_string(d()["days"].as_int(365)) + " days.", 17, 400, 0.65f, 'c', 1846);
        }
    }

    void s_emoji() {
        const Json& em = fun()["emoji"];
        size_t cnt = std::min<size_t>(5, em.size());
        say(W_ / 2, H_ * 0.12f, "Your emoji", 40, 600, 1, 'c', 0);
        horizon(H_ * 0.685f, 160, 0, 0.8f);
        auto wave = [this](float x, double t) { return H_ * 0.61f + 30 * k_ * std::sin(x / W_ * 10 - static_cast<float>(std::fmod(t * 0.0019, 2.0 * PI))) + 7 * k_ * beat_.kick; };
        shape([=, this](Pen& p, double t) {
            for (int i = 0; i <= 160; ++i) {
                float x = -20 + (W_ + 40) * static_cast<float>(i) / 160;
                p.to(x, wave(x, t));
            }
        });
        const int order[] = {2, 1, 3, 0, 4};
        const float big[] = {156, 108, 92, 74, 66};
        for (size_t j = 0; j < cnt; ++j) {
            float slot = cnt == 5 ? static_cast<float>(order[j]) : j == 0 ? static_cast<float>(cnt / 2) : static_cast<float>(j <= cnt / 2 ? j - 1 : j);
            float x = W_ * (0.5f + (slot - static_cast<float>(cnt - 1) / 2) * 0.185f), s = big[j] * k_;
            int dl = 231 + static_cast<int>(cnt - 1 - j) * 231;
            auto fn = emoji_pic(em[j][size_t(0)].str());
            put(dl, [=](Canvas& c, double t) {
                float p = settle(t / 700), y = wave(x, t + dl) - s * 0.56f - (1 - p) * 260;
                float tilt = 11 * std::cos(x / W_ * 10 - static_cast<float>(std::fmod((t + dl) * 0.0019, 2.0 * PI)));
                D2D1_MATRIX_3X2_F m;
                c.rt()->GetTransform(&m);
                c.rt()->SetTransform(D2D1::Matrix3x2F::Rotation(tilt, {x, y}) * m);
                c.push_layer({x - s, y - s, 2 * s, 2 * s}, 0, std::min(1.0f, p * 1.5f));
                fn(c, {x - s / 2, y - s / 2, s, s});
                c.pop_layer();
                c.rt()->SetTransform(m);
            });
            say(x, H_ * 0.76f, n(I(em[j][size_t(1)])), j ? 24 : 40, j ? 400 : 700, j ? 0.7f : 1.0f, 'c', dl + 231);
        }
        say(W_ / 2, H_ * 0.82f, "times", 18, 400, 0.6f, 'c', 1385);
        aim(0, W_ / 2, H_ * 0.45f, 0);
    }

    void s_laughs() {
        int64_t cnt = I(fun()["counts"]["laughs"]);
        const float cx = W_ / 2, cy = H_ * 0.665f, r = std::min(H_, W_ * 0.7f) * 0.265f;
        say(cx, H_ * 0.075f, "You laughed in", 24, 400, 0.75f, 'c', 0);
        roll(cx, H_ * 0.19f, cnt, 124, 700, 'c', 0);
        double pc = static_cast<double>(cnt) * 100.0 / static_cast<double>(std::max<int64_t>(1, I(fun()["n"])));
        say(cx, H_ * 0.305f, "messages, " + fmt_pct0(pc) + "% of everything you wrote", 21, 400, 0.75f, 'c', 692);
        fly(0, cx, cy, r, -150, 0, 110, 40, 0.5f);
        shape([=, this](Pen& p, double t) {
            float half = r * (0.50f + 0.05f * beat_.kick), y = cy + r * 0.16f, deep = r * (0.40f + 0.12f * beat_.kick) * settle(t / 900);
            for (int i = 0; i <= 80; ++i) {
                float q = static_cast<float>(i) / 40 - 1;
                p.to(cx + half * q, y + deep * (1 - q * q));
            }
        });
        put(231, [=, this](Canvas& c, double t) {
            float in = settle(t / 500), h = r * 0.17f * in * (moving() && std::fmod(t, 4 * beat::BAR) > 4 * beat::BAR - 130 ? 0.12f : 1 + 0.12f * beat_.kick);
            for (float s : {-1.0f, 1.0f}) c.fill_ellipse(cx + s * r * 0.31f, cy - r * 0.20f, r * 0.075f, h, ink(false));
        });
        aim(0, cx, cy, 0);
    }

    void s_words() {
        const Json& words = fun()["words"];
        size_t cnt = std::min<size_t>(5, words.size());
        float cx = W_ / 2, cy = H_ * 0.385f;
        say(cx, H_ * 0.13f, "The word you kept saying", 26, 400, 0.75f, 'c', 0);
        float w = say(cx, cy, words[size_t(0)][size_t(0)].str(), 128, 700, 1, 'c', 231, W_ * 0.62f);
        shape([=, this](Pen& p, double t) {
            float rx = w / 2 + 62 * k_, ry = 96 * k_, done = settle((t - 100) / 1000), g = 1 + 0.025f * beat_.kick;
            p.to(-20, cy + ry + 14 * k_);
            for (int i = 0; i <= 160; ++i) {
                float q = static_cast<float>(i) / 160, a = PI / 2 - q * (0.4f + 1.75f * done) * 2 * PI, s = g * (1 + 0.085f * q - 0.04f);
                p.to(cx + std::cos(a) * rx * s + 10 * k_ * q, cy + std::sin(a) * ry * s);
            }
        });
        say(cx, H_ * 0.60f, n(I(words[size_t(0)][size_t(1)])) + " times", 24, 600, 1, 'c', 923);
        float st = W_ * 0.80f / static_cast<float>(std::max<size_t>(1, cnt - 1));
        for (size_t j = 1; j < cnt; ++j) {
            float x = cx + (static_cast<float>(j - 1) - static_cast<float>(cnt - 2) / 2) * st;
            int dl = 1154 + static_cast<int>(j) * 231;
            say(x, H_ * 0.745f, words[j][size_t(0)].str(), 38, 600, 1, 'c', dl, st * 0.88f);
            say(x, H_ * 0.81f, n(I(words[j][size_t(1)])) + " times", 17, 400, 0.6f, 'c', dl);
        }
        fly(0, cx, cy, std::min(H_, W_ * 0.7f) * 0.34f, 60, 20, 130, 4, 0.34f);
        aim(0, cx, cy, 0);
    }

    void s_summary() {
        float ch = std::min(H_ * 0.70f, W_ * 0.80f * 9 / 16), cw = ch * 16 / 9, x = (W_ - cw) / 2, y = H_ * 0.095f;
        auto card = paint_summary();
        shape([=, this](Pen& p, double) {
            float r = 16 * k_, g = 2 * k_ * beat_.kick, l = x - g, t = y - g, R = x + cw + g, b = y + ch + g;
            p.to(-20, b);
            p.to(R - r, b);
            p.arc(R - r, b - r, r, PI / 2, 0);
            p.arc(R - r, t + r, r, 0, -PI / 2);
            p.arc(l + r, t + r, r, -PI / 2, -PI);
            p.arc(l + r, b - r, r, -PI, -3 * PI / 2);
            p.to(W_ + 20, b);
        });
        float rad = 16 * k_;
        put(0, [=](Canvas& c, double) {
            c.push_layer({x, y, cw, ch}, rad, 1);
            card(c, x, y, cw);
            c.pop_layer();
        });
        fly(0, W_ / 2, y + ch * 0.5f, cw * 0.60f, 21, 40, 120, -30);
        aim(0, W_ / 2, H_ / 2, 0);
        float by = y + ch + 46 * k_, bh = 42 * k_;
        auto button = [&](float bx, float w, const std::string& label, bool main, std::function<void()> fn) {
            RectF r{bx, by - bh / 2, w, bh};
            int id = static_cast<int>(buttons_.size());
            buttons_.push_back({r, std::move(fn)});
            put(692, [=, this](Canvas& c, double t) {
                float p = settle(t / 600), dy = 22 * (1 - p);
                bool hot = hot_ == id;
                RectF q{r.x, r.y + dy, r.w, r.h};
                if (main) c.fill_rrect(q, r.h / 2, ink(false).with_alpha((hot ? 0.82f : 1.0f) * p));
                else {
                    c.fill_rrect(q, r.h / 2, paper(false, p));
                    c.stroke_rrect(q.inset(0.8f), r.h / 2, ink(false).with_alpha((hot ? 1.0f : 0.5f) * p), 1.6f);
                }
                c.text(label, face_font(17 * k_, 600), q, (main ? ink(true) : ink(false)).with_alpha(p), HAlign::Center, VAlign::Middle);
            });
        };
        float w1 = 150 * k_, w2 = 200 * k_, g = 12 * k_, left = W_ / 2 - (w1 + w2 + g) / 2;
        button(left, w1, "Save image", true, [this] { save_image(); });
        button(left + w1 + g, w2, "Explore your stats", false, [this] { close(); });
    }

    std::function<void(Canvas&, float, float, float)> paint_summary() {
        const Json& u = d()["user"];
        auto av = face(u, 0.5f);
        std::string name = u["name"].str().empty() ? std::string("You") : u["name"].str();
        std::string year = "Discord Wrapped " + std::to_string(local_tm(D(d()["when"])).tm_year + 1900);
        std::vector<std::string> tp, ts;
        for (size_t j = 0; j < people_.size() && j < 5; ++j) tp.push_back((*people_[j])["name"].str());
        for (size_t j = 0; j < servers_.size() && j < 5; ++j) ts.push_back((*servers_[j])["name"].str());
        double vt = D(voice()["total"]), hs = 0, top = 1;
        std::vector<float> v;
        for (auto& h : fun()["hours"].arr()) {
            hs += h.as_num();
            top = std::max(top, h.as_num());
        }
        if (hs > 0 && fun()["hours"].size() == 24)
            for (auto& h : fun()["hours"].arr()) v.push_back(static_cast<float>(h.as_num() / top));
        int hr = v.empty() ? 0 : argmax(fun()["hours"], 24);
        std::vector<std::pair<std::string, std::string>> stats = {{n(I(d()["total"])), "messages"}};
        if (vt >= 600) stats.emplace_back(fmt_hm(vt), "on voice");
        if (I(fun()["streak"][size_t(0)]) > 1) stats.emplace_back(std::to_string(I(fun()["streak"][size_t(0)])), "days in a row");
        if (I(fun()["counts"]["laughs"])) stats.emplace_back(n(I(fun()["counts"]["laughs"])), "laughs");
        if (stats.size() < 4) stats.emplace_back(std::to_string(servers_.size()), servers_.size() == 1 ? "server" : "servers");
        std::vector<Pic> ems;
        for (size_t j = 0; j < fun()["emoji"].size() && j < 3; ++j) ems.push_back(emoji_pic(fun()["emoji"][j][size_t(0)].str()));
        auto globe = planet_;
        auto shots = std::make_shared<std::map<int, gfx::Image::Ptr>>();
        return [=](Canvas& c, float x, float y, float w) {
            const float h = w * 9 / 16, k = w / 1000, pad = 44 * k;
            const Color on = ink(false);
            auto text = [&](const std::string& s, float px, int weight, float tx, float ty, float tw, float a, HAlign al = HAlign::Left) {
                float q = px * k, m = gfx::measure(s, face_font(q, weight)).w;
                if (m > tw) q *= std::max(0.6f, tw / m * 0.98f);
                c.text(s, face_font(q, weight), {tx, ty, tw, px * 1.4f * k}, on.with_alpha(a), al, VAlign::Middle, false, true);
            };
            c.push_clip({x, y, w, h});
            c.fill_rect({x, y, w, h}, {0.02f, 0.02f, 0.023f, 1});
            for (int i = 0; i < 90; ++i) c.fill_rect({x + w * noise(i, 60), y + h * noise(i, 61), 1.6f * k, 1.6f * k}, on.with_alpha(0.10f + 0.35f * noise(i, 62)));
            if (globe->ready()) {
                float dx = 96, dy = 96;
                c.rt()->GetDpi(&dx, &dy);
                const float R = 205 * k, g = R * Planet::REACH;
                int n = std::clamp(static_cast<int>(2 * g * dx / 96), 64, 1400);
                auto& img = (*shots)[n];
                if (!img) img = globe->shot({-g, -g, 2 * g, 2 * g}, n, n, R, {12, 30, 148, 8, 0.55f});
                if (img) c.image(*img, {x + 915 * k - g, y + 84 * k - g, 2 * g, 2 * g});
            }
            float s = 96 * k;
            av(c, {x + pad, y + 36 * k, s, s});
            c.stroke_ellipse(x + pad + s / 2, y + 36 * k + s / 2, s / 2 + 7 * k, s / 2 + 7 * k, on, 2.4f * k);
            text(name, 46, 700, x + pad + s + 26 * k, y + 38 * k, 520 * k, 1);
            text(year, 20, 400, x + pad + s + 26 * k, y + 98 * k, 520 * k, 0.65f);
            for (size_t j = 0; j < ems.size(); ++j) ems[j](c, {x + w - pad - (static_cast<float>(ems.size() - j)) * 62 * k + 10 * k, y + 58 * k, 52 * k, 52 * k});
            float col = (w - 2 * pad) / 4;
            for (size_t j = 0; j < stats.size() && j < 4; ++j) {
                text(stats[j].first, 46, 700, x + pad + static_cast<float>(j) * col, y + 164 * k, col - 16 * k, 1);
                text(stats[j].second, 18, 400, x + pad + static_cast<float>(j) * col, y + 222 * k, col - 16 * k, 0.65f);
            }
            Pen p;
            float base = y + 358 * k, st = w / 23;
            std::vector<D2D1_POINT_2F> day{{x - 10, base - (v.empty() ? 0 : v[0] * 62 * k)}};
            for (size_t i = 0; i < v.size(); ++i) day.push_back({x + static_cast<float>(i) * st, base - v[i] * 62 * k});
            day.push_back({x + w + 10, day.back().y});
            p.through(day);
            for (size_t i = 1; i < p.p.size(); ++i) c.line(p.p[i - 1].x, p.p[i - 1].y, p.p[i].x, p.p[i].y, on, 2.6f * k), c.fill_ellipse(p.p[i].x, p.p[i].y, 1.3f * k, 1.3f * k, on);
            if (!v.empty()) {
                float px = x + static_cast<float>(hr) * st, py = base - 62 * k;
                c.stroke_ellipse(px, py, 11 * k, 11 * k, on, 2 * k);
                text(two(hr) + ":00", 17, 600, std::clamp(px - 40 * k, x + 12 * k, x + w - 92 * k), py - 40 * k, 80 * k, 1, HAlign::Center);
            }
            for (int q = 0; q < 2; ++q) {
                auto& rows = q ? ts : tp;
                float lx = x + pad + (q ? (w - 2 * pad) / 2 + 10 * k : 0), tw = (w - 2 * pad) / 2 - 30 * k;
                if (rows.empty()) continue;
                text(q ? "Servers" : "People", 18, 400, lx, y + 376 * k, tw, 0.65f);
                text(rows[0], 30, 700, lx, y + 402 * k, tw, 1);
                for (size_t j = 1; j < rows.size(); ++j) {
                    float cx2 = lx + (j % 2 ? 0 : tw / 2), cy2 = y + (j <= 2 ? 452 : 486) * k;
                    c.text(rows[j], face_font(19 * k, 400), {cx2, cy2, tw / 2 - 14 * k, 28 * k}, on.with_alpha(0.85f), HAlign::Left, VAlign::Middle, false, true);
                }
            }
            text("Yoizentra", 15, 400, x + w - pad - 120 * k, y + h - 34 * k, 120 * k, 0.5f, HAlign::Right);
            c.pop_clip();
        };
    }

    void save_image() {
        auto card = paint_summary();
        auto img = gfx::render_offscreen(1920, 1080, 1, [&](Canvas& c) {
            c.mono = true;
            card(c, 0, 0, 1920);
        });
        if (!img) {
            wr_.app.toast("Couldn't capture the image.", glyph::WARN);
            return;
        }
        if (const wchar_t* dev = _wgetenv(L"YOIZENTRA_STORY_CARD")) {
            img->save_png(dev);
            return;
        }
        wchar_t file[MAX_PATH] = L"Discord Wrapped.png";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = wr_.app.hwnd();
        ofn.lpstrFilter = L"PNG image\0*.png\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"png";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
        if (img->save_png(file)) wr_.app.toast("Saved your Wrapped image.", glyph::CHECK);
        else wr_.app.toast("Couldn't save the image.", glyph::WARN);
    }
};

void WrappedUi::story() {
    d->story_pending = false;
    if (!d->wrapped || app.category != "wrapped") return;
    auto v = view();
    if (!v) return;
    auto s = std::make_unique<Story>(*this, v, [this] { story_closed(); });
    Story* raw = s.get();
    d->story = raw;
    app.set_cover(std::move(s), true, true);
    app.paint_now();
    raw->start();
    raw->focus();
}

void WrappedUi::story_closed() {
    d->story = nullptr;
    if (app.category == "wrapped" && d->wrapped) app.show_page("wr_overview");
}

}
