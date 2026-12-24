#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>

#include "app/intro_sound.h"
#include "app/tiktok_ui.h"
#include "app/wrapped_beat.h"
#include "app/wrapped_song.h"
#include "core/format.h"
#include "core/sync.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "platform/win.h"
#include "wrapped/util.h"

namespace ly::app {

using wrapped::fmt_f;
using wrapped::fmt_hm;
using wrapped::fmt_num;

namespace {

const Color BLACK{0.027f, 0.027f, 0.035f, 1}, PANE{0.082f, 0.082f, 0.098f, 1}, WHITE{0.96f, 0.96f, 0.97f, 1},
    RED{0.996f, 0.173f, 0.333f, 1}, CYAN{0.145f, 0.957f, 0.933f, 1};
Color ink(float a) { return WHITE.with_alpha(std::clamp(a, 0.0f, 1.0f)); }

constexpr int DOTS = 2600;
constexpr float TAU = 6.2831853f;
constexpr float LOUD = 0.75f;
constexpr double PALACE_M = 237;
constexpr double SCREEN_M = 0.14;

double ease_out(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1 - std::pow(1 - t, 3);
}
double ease_io(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x < 0.5 ? 4 * x * x * x : 1 - std::pow(-2 * x + 2, 3) / 2;
}
float fract(double x) { return static_cast<float>(x - std::floor(x)); }
float noise(int a, int b) {
    uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

int argmax(const Json& a) {
    size_t best = 0;
    for (size_t i = 1; i < a.size(); ++i)
        if (a[i].as_num() > a[best].as_num()) best = i;
    return static_cast<int>(best);
}

std::string short_f(double v) {
    std::string s = fmt_f(v, v < 100 ? 1 : 0);
    return s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0 ? s.substr(0, s.size() - 2) : s;
}

std::string two(int v) { return (v < 10 ? "0" : "") + std::to_string(v); }

std::string day_text(const std::string& s) {
    static const char* mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    int y, m, d;
    return parse_ymd(s, y, m, d) ? std::to_string(d) + " " + mon[m - 1] : s;
}

std::string persona(int hour) {
    return hour < 5 || hour == 23 ? "Up way too late" : hour < 10 ? "Breakfast scroller" : hour < 15 ? "Lunch-break scroller" : hour < 19 ? "Afternoon scroller" : "Evening scroller";
}

const char* HOURGLASS = "M14 3 L86 3 L86 12 L54 50 L86 88 L86 97 L14 97 L14 88 L46 50 L14 12 Z";
const char* PALACE =
    "M49 0 L51 0 L52 38 L57 46 L57 60 L63 65 L63 138 L69 143 L69 165 L90 168 L90 200 L108 203 L108 237 L-8 237 L-8 203 L10 200 L10 168 "
    "L31 165 L31 143 L37 138 L37 65 L43 60 L43 46 L48 38 Z";
const char* HEART =
    "M12 21.35 L10.55 20.03 C5.4 15.36 2 12.28 2 8.5 C2 5.42 4.42 3 7.5 3 C9.24 3 10.91 3.81 12 5.09 C13.09 3.81 14.76 3 16.5 3 "
    "C19.58 3 22 5.42 22 8.5 C22 12.28 18.6 15.36 13.45 20.04 Z";
const char* PHONE = "M8 0 L30 0 L34 5 L56 5 L60 0 L82 0 C87 0 90 3 90 8 L90 152 C90 157 87 160 82 160 L8 160 C3 160 0 157 0 152 L0 8 C0 3 3 0 8 0 Z";
const char* BUBBLE = "M14 4 L86 4 C94 4 98 8 98 16 L98 58 C98 66 94 70 86 70 L46 70 L24 92 L24 70 L14 70 C6 70 2 66 2 58 L2 16 C2 8 6 4 14 4 Z";

}

class TikTokStory : public Widget {
public:
    TikTokStory(App& a, std::shared_ptr<const Json> data) : app_(a), data_(std::move(data)), d_(*data_) {
        std::mt19937 rnd(7);
        auto u = [&] { return std::uniform_real_distribution<float>(0, 1)(rnd); };
        dots_.resize(DOTS);
        order_.resize(DOTS);
        for (int i = 0; i < DOTS; ++i) {
            dots_[i].seed = u();
            dots_[i].k = 55 + 60 * u();
            order_[i] = i;
        }
        std::shuffle(order_.begin(), order_.end(), rnd);
        make_slides();
    }
    ~TikTokStory() override {
        *alive_ = false;
        app_.cancel(timer_);
    }

    void start() {
        int i = 0;
        if (const char* e = std::getenv("YOIZENTRA_TTW")) {
            i = std::clamp(std::atoi(e), 0, last_slide());
            auto_ = false;
        }
        for (auto& p : dots_) {
            float a = p.seed * TAU * 37, r = std::max(rect.w, rect.h) * (0.6f + fract(p.seed * 91));
            p.x = rect.w / 2 + std::cos(a) * r;
            p.y = rect.h / 2 + std::sin(a) * r;
        }
        last_ = mono();
        load_song();
        go(i, 0);
        frame();
    }

    void close() {
        if (closing_) return;
        closing_ = true;
        app_.cancel(timer_);
        song::fade_out(&app_, std::move(song_), playing_ ? loud_ : 0);
        App* a = &app_;
        a->after(1, [a] { a->remove_cover(); });
    }

    void layout(RectF r) override {
        bool resized = r.w != rect.w || r.h != rect.h;
        rect = r;
        if (resized && i_ >= 0) build();
    }
    bool wants_mouse() const override { return true; }
    bool focusable() const override { return true; }
    void on_focus(bool) override {}
    Cursor cursor() const override { return hot_ >= 0 ? Cursor::Hand : Cursor::Arrow; }
    void on_move(const MouseEv& e) override {
        float x = e.x - rect.x, y = e.y - rect.y;
        push_ = std::min(1.0f, push_ + std::hypot(x - mx_, y - my_) / 60);
        mx_ = x;
        my_ = y;
        hot_ = button_at(x, y);
    }
    void on_leave() override {
        hot_ = -1;
        push_ = 0;
    }
    void on_up(const MouseEv& e, bool inside) override {
        if (!inside || closing_) return;
        int b = button_at(e.x - rect.x, e.y - rect.y);
        if (b >= 0) {
            auto fn = buttons_[static_cast<size_t>(b)].fn;
            fn();
        } else step(1);
    }
    bool on_wheel(float delta, const MouseEv&) override {
        if (mono() - wheel_at_ > 0.35) wheel_ = 0;
        wheel_at_ = mono();
        wheel_ += delta;
        if (std::fabs(wheel_) >= 100 && mono() - t0_ > 0.45) {
            int dir = wheel_ < 0 ? 1 : -1;
            wheel_ = 0;
            step(dir);
        }
        return true;
    }
    bool on_key(unsigned vk, bool ctrl, bool) override {
        if (ctrl) return false;
        switch (vk) {
        case VK_DOWN:
        case VK_RIGHT:
        case VK_NEXT:
        case VK_SPACE:
        case VK_RETURN: step(1); return true;
        case VK_UP:
        case VK_LEFT:
        case VK_PRIOR: step(-1); return true;
        case 'M': toggle_sound(); return true;
        case VK_ESCAPE: close(); return true;
        }
        return false;
    }

    void paint(Canvas& c) override {
        c.push_clip(rect);
        c.fill_rect(rect, BLACK);
        if (i_ >= 0) {
            double el = since();
            glitch_ = anim().enabled ? glitch_at(on_beat_ ? el - land_ + 0.5 : el) : 0;
            draw_dots(c);
            if (!old_.empty()) {
                float p = static_cast<float>(el / 0.22);
                if (p < 1 && anim().enabled) {
                    c.push_layer(rect, 0, 1 - p);
                    for (auto& it : old_) it.draw(c, rect.x, rect.y - dir_ * 190 * p * p, 9);
                    c.pop_layer();
                } else old_.clear();
            }
            for (auto& it : items_) {
                double t = anim().enabled ? el - starts(it.delay) : 9;
                if (t < 0) continue;
                it.draw(c, rect.x, rect.y + (dir_ ? dir_ : 1) * 46 * static_cast<float>(1 - ease_out(t / 0.5)), t);
            }
            chrome(c, el);
        }
        c.pop_clip();
    }

private:
    struct Dot {
        float x = 0, y = 0, vx = 0, vy = 0, s = 2, a = 0, seed = 0, k = 80, wait = 0;
        int col = 0;
        int goal = 0;
    };
    struct Goal {
        float x = 0, y = 0, s = 2, a = 1;
        int col = 0;
        bool jump = false;
    };
    struct Item {
        int delay;
        std::function<void(Canvas&, float, float, double)> draw;
    };
    struct Btn {
        RectF r;
        std::function<void()> fn;
    };
    using Move = std::function<void(int, double, Goal&)>;

    App& app_;
    std::shared_ptr<const Json> data_;
    const Json& d_;
    std::vector<std::function<void()>> slides_;
    std::vector<Dot> dots_;
    std::vector<int> order_;
    std::vector<Goal> goals_;
    size_t shaped_ = 0;
    Move move_;
    std::vector<Item> items_, old_;
    std::vector<Btn> buttons_;
    int i_ = -1, hot_ = -1, dir_ = 0;
    double t0_ = 0, last_ = 0, wheel_at_ = 0;
    float wheel_ = 0, mx_ = -999, my_ = -999, push_ = 0, glitch_ = 0;
    float W_ = 1000, H_ = 700, k_ = 1;
    UINT_PTR timer_ = 0;
    bool closing_ = false;

    double clock_ = 0, clock_at_ = 0;
    bool playing_ = false, stopped_ = false;
    int off_ = 0;
    beat::Pulse beat_;
    bool on_beat_ = false, auto_ = true;
    int caption_end_ = 0;
    float loud_ = 0;
    double land_ = 0, end_ = 0, auto_at_ = 0, worst_ = 0;

    double starts(int delay) const {
        return on_beat_ ? land_ + std::round(delay / beat::EIGHTH) * beat::EIGHTH / 1000 : delay / 1000.0;
    }
    bool scrolls() const { return auto_ && on_beat_ && playing_ && app_.v_wr_snd.get() && i_ < last_slide(); }
    std::shared_ptr<IntroSound> song_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    double song_ms() const { return clock_ + (stopped_ ? 0 : (mono() - clock_at_) * 1000); }
    void set_clock(double ms) {
        clock_ = ms;
        clock_at_ = mono();
    }
    static bool has_song() { return FindResourceW(nullptr, L"WRAPPED_SOUND", MAKEINTRESOURCEW(10)  ) != nullptr; }
    float volume() const { return app_.v_wr_snd.get() && !std::getenv("YOIZENTRA_SOUND_CHECK") ? LOUD : song::check_volume(); }

    void load_song() {
        bool quiet = std::getenv("YOIZENTRA_NOACTIVATE") || std::getenv("YOIZENTRA_OFFLINE");
        if ((quiet && !std::getenv("YOIZENTRA_SOUND_CHECK")) || !has_song()) return;
        ++song::turn();
        song_ = IntroSound::open();
        if (!song_) return;
        set_clock(0);
        App* a = &app_;
        run_detached([this, a, s = song_, alive = alive_]() mutable {
            bool ok = s->read(L"WRAPPED_SOUND");
            a->post([this, ok, s = std::move(s), alive] {
                if (!*alive || closing_) return;
                if (!ok || !s->start(song_ms())) {
                    song_.reset();
                    return;
                }
                song_->volume(loud_ = volume());
                if (stopped_) song_->pause(true);
                playing_ = true;
            });
        });
    }

    void toggle_sound() {
        if (!has_song()) return;
        app_.v_wr_snd.set(!app_.v_wr_snd.get());
        invalidate();
    }

    void follow_song() {
        float before = beat_.drop;
        beat_ = {};
        if (!playing_) return;
        double err = song_->position_ms() - song_ms();
        if (song_->done() || (std::fabs(err) > 250 && ++off_ > 60)) {
            playing_ = false;
            return;
        }
        if (std::fabs(err) <= 250) {
            off_ = 0;
            worst_ = std::max(worst_, std::fabs(err));
            set_clock(song_ms() + err * 0.04);
        }
        if (!anim().enabled || !app_.v_wr_snd.get()) return;
        beat_ = beat::pulse(song_ms());
        if (beat_.drop > before + 0.3f)
            for (auto& p : dots_) {
                float dx = p.x - W_ / 2, dy = p.y - H_ / 2, r = std::max(30.0f, std::hypot(dx, dy)), v = (500 + 1100 * fract(p.seed * 29)) * beat_.drop;
                p.vx += dx / r * v;
                p.vy += dy / r * v;
            }
    }

    int64_t num(const char* key) const { return d_[key].as_int(); }
    double since() const { return mono() - t0_; }
    int last_slide() const { return static_cast<int>(slides_.size()) - 1; }
    std::string at_name() const { return d_["user"].str().empty() ? std::string() : "@" + d_["user"].str(); }

    int button_at(float x, float y) const {
        for (size_t b = 0; b < buttons_.size(); ++b)
            if (buttons_[b].r.contains(x, y)) return static_cast<int>(b);
        return -1;
    }

    void step(int dir) {
        int to = i_ + dir;
        if (to < 0 || to > last_slide()) return;
        if (dir > 0 && mono() - auto_at_ < 0.6) return;
        if (!std::getenv("YOIZENTRA_TTW")) auto_ = dir > 0;
        go(to, dir);
    }

    void go(int i, int dir, double cut = 0) {
        old_ = dir ? std::move(items_) : std::vector<Item>();
        i_ = i;
        dir_ = dir;
        t0_ = mono();
        on_beat_ = song_ && anim().enabled && app_.v_wr_snd.get();
        land_ = end_ = 0;
        if (on_beat_) {
            double at = song_ms();
            double hit = !playing_ ? std::max(beat::bar_ms(-8), at) : cut > 0 ? cut : std::ceil((at + 280) / beat::BEAT) * beat::BEAT;
            land_ = (hit - at) / 1000;
            end_ = beat::next_cut(hit + 2 * beat::BAR - 1);
            if (std::getenv("YOIZENTRA_SOUND_CHECK"))
                log_line("tiktok wrapped slide " + std::to_string(i) + ": words at " + fmt_f(hit, 0) + " ms, beat " + fmt_f(hit / beat::BEAT, 3) +
                         ", clock off by " + fmt_f(worst_, 1) + " ms at most");
        }
        for (auto& p : dots_) {
            p.wait = dir ? 0.06f + 0.30f * p.seed : 0.25f * p.seed;
            p.vy -= static_cast<float>(dir) * (900 + 1700 * fract(p.seed * 53));
            p.vx += 260 * (fract(p.seed * 17) - 0.5f) * static_cast<float>(std::abs(dir));
        }
        build();
    }

    void build() {
        items_.clear();
        buttons_.clear();
        goals_.clear();
        move_ = nullptr;
        caption_end_ = 0;
        hot_ = -1;
        W_ = std::max(300.0f, rect.w);
        H_ = std::max(300.0f, rect.h);
        k_ = std::clamp(std::min(W_ / 1000, H_ / 700), 0.7f, 1.7f);
        slides_[static_cast<size_t>(i_)]();
        if (goals_.size() > DOTS) goals_.resize(DOTS);
        shaped_ = goals_.size();
        for (int i = static_cast<int>(shaped_); i < DOTS; ++i)
            goals_.push_back({noise(i, 1) * W_, noise(i, 2) * H_, 1.2f + 1.3f * noise(i, 3), 0.10f + 0.22f * noise(i, 4), 0});
        for (int i = 0; i < DOTS; ++i) dots_[static_cast<size_t>(order_[static_cast<size_t>(i)])].goal = i;
        if (has_song()) buttons_.push_back({{W_ - 86, 16, 40, 40}, [this] { toggle_sound(); }});
        buttons_.push_back({{W_ - 46, 16, 40, 40}, [this] { close(); }});
        if (!anim().enabled)
            for (auto& p : dots_) {
                Goal g = goals_[static_cast<size_t>(p.goal)];
                if (move_ && p.goal < static_cast<int>(shaped_)) move_(p.goal, 3.0, g);
                p.x = g.x;
                p.y = g.y;
                p.s = g.s;
                p.a = g.a;
                p.col = g.col;
                p.vx = p.vy = 0;
            }
        invalidate();
    }

    void frame(int ms = 15) {
        timer_ = app_.after(ms, [this] {
            timer_ = 0;
            if (closing_) return;
            double now = mono();
            if (!IsWindowVisible(app_.hwnd()) || IsIconic(app_.hwnd())) {
                t0_ += now - last_;
                last_ = now;
                if (!stopped_) {
                    clock_ = song_ms();
                    stopped_ = true;
                    if (playing_) song_->pause(true);
                }
                frame(250);
                return;
            }
            float dt = static_cast<float>(std::min(0.05, now - last_));
            last_ = now;
            if (stopped_) {
                stopped_ = false;
                clock_at_ = mono();
                if (playing_) song_->pause(false);
            }
            if (playing_ && loud_ != volume()) song_->volume(loud_ = song::glide(loud_, volume(), dt));
            follow_song();
            if (scrolls() && song_ms() >= end_ - 2 * beat::BEAT) {
                auto_at_ = mono();
                go(i_ + 1, 1, end_);
            }
            if (anim().enabled) swarm(dt);
            invalidate();
            frame(anim().enabled ? 15 : 60);
        });
    }

    void swarm(float dt) {
        push_ *= std::exp(-dt * 2.2f);
        double t = since();
        const int steps = std::max(1, static_cast<int>(std::ceil(dt * 120)));
        const float h = dt / static_cast<float>(steps), reach = 95 * k_, soft = 1 - std::exp(-dt * 7);
        for (auto& p : dots_) {
            Goal g = goals_[static_cast<size_t>(p.goal)];
            if (p.goal >= static_cast<int>(shaped_)) {
                g.y = H_ * fract(g.y / H_ - t * (0.006 + 0.014 * p.seed));
                if (std::fabs(g.y - p.y) > H_ * 0.6f && p.wait <= 0 && t > 1.5) g.jump = true;
            } else if (move_) move_(p.goal, t, g);
            p.s += (g.s - p.s) * soft;
            p.a += (g.a - p.a) * soft;
            if (p.wait <= 0 || t > 0.2) p.col = g.col;
            if (g.jump) {
                p.x = g.x;
                p.y = g.y;
                p.a = g.a;
                p.vx = p.vy = 0;
                continue;
            }
            const float damp = 1.75f * std::sqrt(p.k);
            for (int s = 0; s < steps; ++s) {
                float ax = -2.2f * p.vx, ay = -2.2f * p.vy;
                if (p.wait > 0) p.wait -= h;
                else {
                    ax = p.k * (g.x - p.x) - damp * p.vx;
                    ay = p.k * (g.y - p.y) - damp * p.vy;
                }
                if (push_ > 0.02f) {
                    float dx = p.x - mx_, dy = p.y - my_, r = std::hypot(dx, dy);
                    if (r < reach && r > 0.1f) {
                        float f = 11000 * push_ * (1 - r / reach) / r;
                        ax += dx * f;
                        ay += dy * f;
                    }
                }
                p.vx += ax * h;
                p.vy += ay * h;
                p.x += p.vx * h;
                p.y += p.vy * h;
            }
        }
    }

    static float glitch_at(double t) {
        if (t > 0.5 && t < 0.72) return 0.8f;
        double c = std::fmod(t, 5.3);
        return t > 4 && c > 4.9 && c < 5.04 ? 1.0f : 0.0f;
    }
    float tear(float y) const {
        if (glitch_ <= 0) return 0;
        int f = static_cast<int>(mono() * 24), row = static_cast<int>(std::floor(y / 17));
        return noise(row, f) > 0.62f ? (noise(row, f + 99) - 0.5f) * 46 * glitch_ : 0;
    }

    void draw_dots(Canvas& c) const {
        auto put = [&](float x, float y, float s, Color col) { c.fill_rect({rect.x + x - s / 2, rect.y + y - s / 2, s, s}, col); };
        const float big = 1 + 0.34f * beat_.kick, split = 2.6f * beat_.kick + 1.6f * beat_.clap;
        for (float sg : {-1.0f, 1.0f})
            for (auto& p : dots_) {
                float tx = tear(p.y), gx = std::clamp(p.vx * 0.011f, -13.0f, 13.0f) + tx * 0.4f + split, gy = std::clamp(p.vy * 0.011f, -13.0f, 13.0f);
                if (std::fabs(gx) + std::fabs(gy) < 0.8f) continue;
                put(p.x + tx + sg * gx, p.y + sg * gy, p.s * big, (sg > 0 ? RED : CYAN).with_alpha(0.7f * p.a));
            }
        for (int col : {2, 1, 0})
            for (auto& p : dots_)
                if (p.col == col && p.a > 0.01f) put(p.x + tear(p.y), p.y, p.s * big, (col == 0 ? WHITE : col == 1 ? RED : CYAN).with_alpha(p.a));
    }

    void chrome(Canvas& c, double el) const {
        int n = static_cast<int>(slides_.size());
        float gap = 5, h = std::min(22.0f, (H_ * 0.5f) / n - gap), x = rect.r() - 24, y = rect.cy() - n * (h + gap) / 2;
        for (int j = 0; j < n; ++j)
            c.fill_rect({x - (j == i_ ? 2.0f : 0.0f), y + j * (h + gap), j == i_ ? 5.0f : 3.0f, h}, j == i_ && !scrolls() ? RED : ink(j < i_ ? 0.7f : 0.22f));
        if (scrolls()) {
            double left = end_ - 2 * beat::BEAT - song_ms(), all = left + el * 1000;
            c.fill_rect({x - 2, y + i_ * (h + gap), 5, h * static_cast<float>(std::clamp(el * 1000 / std::max(1.0, all), 0.0, 1.0))}, RED);
        }
        bool hot = hot_ == static_cast<int>(buttons_.size()) - 1;
        if (has_song())
            c.text(app_.v_wr_snd.get() ? glyph::SOUND : glyph::SOUND_OFF, F().icon, {rect.r() - 86, rect.y + 16, 40, 40},
                   hot_ >= 0 && hot_ == static_cast<int>(buttons_.size()) - 2 ? RED : ink(0.9f), HAlign::Center, VAlign::Middle);
        c.text(glyph::CLOSE, F().icon, {rect.r() - 46, rect.y + 16, 40, 40}, hot ? RED : ink(0.9f), HAlign::Center, VAlign::Middle);
        bool named = !at_name().empty();
        if (named) c.text(at_name(), F().bodyb, {rect.x + 26, rect.y + 18, 400, 24}, ink(0.85f), HAlign::Left, VAlign::Middle);
        c.text("TikTok Wrapped", F().small, {rect.x + 26, rect.y + (named ? 38.0f : 18.0f), 400, 20}, ink(0.5f), HAlign::Left, VAlign::Middle);
        if (i_ < n - 1) {
            float a = static_cast<float>(ease_out((el - 1.6) / 0.6));
            float hop = anim().enabled && i_ == 0 ? 5 * std::fabs(std::sin(static_cast<float>(el) * 2.6f)) : 0;
            c.text("Scroll for next", F().small, {rect.x, rect.b() - 34 - hop, rect.w, 20}, ink(0.5f * a), HAlign::Center, VAlign::Middle);
        }
    }

    static gfx::Font raw_font(float px, int weight) {
        gfx::Font f;
        f.size = px;
        f.weight = weight;
        if (weight >= 800) f.family = L"Segoe UI Black";
        return f;
    }
    gfx::Font font(float pt, int weight) const { return raw_font(std::max(8.5f, pt * k_) * 4 / 3, weight); }

    void say(float x, float y, const std::string& txt, float pt, int weight = 700, Color col = WHITE, char anchor = 'c', float width = 0, int delay = 0) {
        auto tl = std::make_shared<gfx::TextLayout>();
        bool cut = width > 0 && anchor != 'c';
        tl->set(txt, font(pt, weight), width > 0 ? width : gfx::kInf, width > 0 && !cut,
                anchor == 'c' ? HAlign::Center : anchor == 'e' ? HAlign::Right : HAlign::Left, cut);
        SizeF s = tl->size();
        float w = width > 0 ? width : s.w, bx = anchor == 'c' ? x - w / 2 : anchor == 'e' ? x - w : x, by = y - s.h / 2;
        bool big = pt >= 24;
        auto words = std::make_shared<std::vector<RectF>>(word_boxes(*tl, txt));
        size_t count = words->size();
        bool caption = weight < 800 && pt >= 14 && count >= 3;
        double pace = !big && !caption ? 0 : count > 4 ? beat::STEP / 1000 : beat::EIGHTH / 1000;
        if (caption) {
            delay = std::max(delay, caption_end_);
            caption_end_ = delay + static_cast<int>(static_cast<double>(count) * pace * 1000 + beat::EIGHTH);
        }
        if (!big && !caption) {
            items_.push_back({delay, [tl, bx, by, col](Canvas& c, float ox, float oy, double t) {
                                  c.layout(*tl, ox + bx, oy + by, col.with_alpha(col.a * static_cast<float>(ease_out(t / 0.45))));
                              }});
            return;
        }
        items_.push_back({delay, [this, tl, words, bx, by, col, big, caption, pace](Canvas& c, float ox, float oy, double t) {
                              for (size_t w = 0; w < words->size(); ++w) {
                                  double tw = t - static_cast<double>(w) * pace;
                                  if (tw < 0) break;
                                  float p = static_cast<float>(ease_out(tw / 0.2)), torn = big ? tear(by) * 0.5f : 0;
                                  RectF b = (*words)[w].moved(ox + bx + torn, oy + by - (w % 2 ? 3.0f : 4.0f) * (w % 2 ? beat_.clap : beat_.kick));
                                  float z = big ? 1 + 0.9f * (1 - p) : 0.6f + 0.4f * p + 0.16f * std::sin(3.14159f * std::min(1.0f, static_cast<float>(tw / 0.22)));
                                  D2D1_MATRIX_3X2_F old{};
                                  c.rt()->GetTransform(&old);
                                  c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(z, z, {b.cx(), b.cy()}) * old);
                                  bool said = caption && anim().enabled && tw < pace;
                                  if (said) c.fill_rect(b.inset(-5 * k_, -1, -5 * k_, -1), RED);
                                  float off = big ? 12 * (1 - p) + 5 * glitch_ + 4.5f * beat_.kick + 2 * beat_.clap : 0;
                                  RectF cut = b.inset(-3 - off, -8, -3 - off, -8);
                                  c.push_clip(cut);
                                  float x = b.x - (*words)[w].x, y = b.y - (*words)[w].y;
                                  if (off > 0.3f) {
                                      c.layout(*tl, x - off, y, CYAN.with_alpha(0.75f * p));
                                      c.layout(*tl, x + off, y, RED.with_alpha(0.75f * p));
                                  }
                                  c.layout(*tl, x, y, said ? WHITE : col.with_alpha(col.a * p));
                                  c.pop_clip();
                                  c.rt()->SetTransform(old);
                              }
                          }});
    }

    static std::vector<RectF> word_boxes(const gfx::TextLayout& tl, const std::string& txt) {
        std::vector<RectF> out;
        std::wstring w = widen(txt);
        for (size_t a = 0; a < w.size();) {
            while (a < w.size() && (w[a] == L' ' || w[a] == L'\n')) ++a;
            size_t b = a;
            while (b < w.size() && w[b] != L' ' && w[b] != L'\n') ++b;
            if (b > a) {
                DWRITE_HIT_TEST_METRICS m[8];
                UINT32 n = 0;
                if (tl.get() && SUCCEEDED(tl.get()->HitTestTextRange(static_cast<UINT32>(a), static_cast<UINT32>(b - a), 0, 0, m, 8, &n)))
                    for (UINT32 i = 0; i < n; ++i)
                        if (m[i].width > 0) out.push_back({m[i].left, m[i].top, m[i].width, m[i].height});
            }
            a = b;
        }
        return out;
    }

    void button(float x, float y, const std::string& label, bool main, std::function<void()> fn) {
        gfx::Font f = font(11.5f, 600);
        float w = gfx::measure(label, f).w + 40 * k_, h = 40 * k_;
        RectF r{x - w / 2, y - h / 2, w, h};
        int id = static_cast<int>(buttons_.size());
        buttons_.push_back({r, std::move(fn)});
        items_.push_back({500, [this, r, label, f, main, id](Canvas& c, float ox, float oy, double t) {
                              float p = static_cast<float>(ease_out(t / 0.4));
                              RectF q = r.moved(ox, oy);
                              bool hot = hot_ == id;
                              c.fill_rect(q, main ? RED.with_alpha((hot ? 0.8f : 1.0f) * p) : mix(PANE, WHITE, hot ? 0.16 : 0.06).with_alpha(p));
                              c.text(label, f, q, WHITE.with_alpha(p), HAlign::Center, VAlign::Middle);
                          }});
    }

    static std::vector<Goal> sample(float wf, float hf, int n, const std::function<void(Canvas&)>& paint) {
        std::vector<Goal> out;
        int w = static_cast<int>(wf), h = static_cast<int>(hf);
        if (w < 2 || h < 2 || n < 1) return out;
        auto img = gfx::render_offscreen(w, h, 1, [&](Canvas& c) {
            c.clear({0, 0, 0, 0});
            paint(c);
        });
        if (!img) return out;
        auto& px = img->pixels();
        size_t area = 0;
        for (auto v : px) area += (v >> 24) > 127;
        if (!area) return out;
        float st = std::max(1.6f, std::sqrt(static_cast<float>(area) / static_cast<float>(n)));
        for (int tries = 0; tries < 40; ++tries, st *= 1.012f) {
            out.clear();
            for (float y = st / 2; y < static_cast<float>(h); y += st)
                for (float x = st / 2; x < static_cast<float>(w); x += st)
                    if ((px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] >> 24) > 127) out.push_back({x, y, st * 0.74f, 1, 0});
            if (out.size() <= static_cast<size_t>(n)) break;
        }
        return out;
    }

    static std::vector<Goal> shape(const char* path, float vw, float vh, float cx, float cy, float size, int n) {
        float w = size * vw / vh, pad = size * 0.12f;
        auto g = sample(w + 2 * pad, size + 2 * pad, n, [&](Canvas& c) { c.fill_svg(path, vw, vh, {pad, pad, w, size}, WHITE); });
        for (auto& q : g) {
            q.x += cx - w / 2 - pad;
            q.y += cy - size / 2 - pad;
        }
        return g;
    }

    void add(const std::vector<Goal>& g, int col = 0) {
        for (auto q : g) {
            if (col) q.col = col;
            goals_.push_back(q);
        }
    }

    void dot_text(const std::string& s, float cx, float cy, float max_w, float max_h, int n) {
        gfx::Font f = raw_font(100, 900);
        f.size = std::min(100 * max_w / std::max(1.0f, gfx::measure(s, f).w), max_h / 1.33f);
        SizeF m = gfx::measure(s, f);
        auto g = sample(m.w + 8, m.h + 8, n, [&](Canvas& c) { c.text(s, f, {0, 0, m.w + 8, m.h + 8}, WHITE, HAlign::Center, VAlign::Middle); });
        for (auto& q : g) {
            q.x += cx - (m.w + 8) / 2;
            q.y += cy - (m.h + 8) / 2;
        }
        add(g);
    }

    int counted() const { return static_cast<int>(std::min<int64_t>(DOTS - 300, num("total"))); }
    std::string key_line() const {
        double per = static_cast<double>(num("total")) / std::max(1, counted());
        return per < 1.05 ? "Every dot is a video you watched" : "Every dot is about " + fmt_f(per, per < 10 ? 1 : 0) + " videos you watched";
    }

    void make_slides() {
        auto on = [this](void (TikTokStory::*fn)()) { slides_.push_back([this, fn] { (this->*fn)(); }); };
        on(&TikTokStory::s_intro);
        on(&TikTokStory::s_total);
        on(&TikTokStory::s_time);
        on(&TikTokStory::s_thumb);
        on(&TikTokStory::s_clock);
        if (d_["daily"].size() >= 14) on(&TikTokStory::s_year);
        if (d_["longest"]["n"].as_int() >= 10) on(&TikTokStory::s_longest);
        if (num("skips") > 0) on(&TikTokStory::s_skips);
        if (num("likes") + num("saved") + num("comments") + num("shares") > 0) on(&TikTokStory::s_likes);
        if (d_["again"].is_object()) on(&TikTokStory::s_again);
        if (!d_["terms"].empty()) on(&TikTokStory::s_search);
        if (!d_["people"].empty()) on(&TikTokStory::s_people);
        on(&TikTokStory::s_card);
    }

    void s_intro() {
        float size = H_ * 0.46f, cy = H_ * 0.37f, off = size * 0.035f;
        auto note = sample(size, size, 1500, [&](Canvas& c) { TikTokUi::paint_mark(c, {0, 0, size, size}, WHITE); });
        int i = 0;
        std::vector<Goal> back;
        for (auto& q : note) {
            q.x += W_ / 2 - size / 2;
            q.y += cy - size / 2;
            if (++i % 3 == 0) back.push_back({q.x - off, q.y - off, q.s, 1, 2});
            if (i % 3 == 1) back.push_back({q.x + off, q.y + off, q.s, 1, 1});
        }
        add(back);
        add(note);
        move_ = [this, cy](int, double t, Goal& g) {
            float s = 1 + 0.035f * std::pow(std::max(0.0f, std::sin(static_cast<float>(t) * 3.4f)), 6.0f);
            g.x = W_ / 2 + (g.x - W_ / 2) * s;
            g.y = cy + (g.y - cy) * s;
        };
        say(W_ / 2, H_ * 0.70f, "Your TikTok year, dot by dot.", 34, 800, WHITE, 'c', W_ * 0.9f, 500);
        say(W_ / 2, H_ * 0.79f, local_time_str("%d %b %Y", d_["since"].as_num()) + "  to  " + local_time_str("%d %b %Y", d_["until"].as_num()), 14, 400,
            ink(0.7f), 'c', 0, 750);
    }

    void s_total() {
        say(W_ / 2, H_ * 0.18f, "You watched", 22, 600, WHITE, 'c', 0, 250);
        dot_text(fmt_num(num("total")), W_ / 2, H_ * 0.42f, W_ * 0.82f, H_ * 0.40f, 2300);
        say(W_ / 2, H_ * 0.67f, "videos", 40, 800, WHITE, 'c', 0, 550);
        double per = static_cast<double>(num("total")) / static_cast<double>(std::max<int64_t>(1, num("days")));
        say(W_ / 2, H_ * 0.77f, "In " + fmt_num(num("days")) + " days. That's about " + fmt_f(per, 0) + " a day.", 15, 400, ink(0.75f), 'c', W_ * 0.8f, 800);
    }

    void s_time() {
        double hrs = d_["secs"].as_num() / 3600;
        float cx = W_ * 0.27f, cy = H_ * 0.47f, size = H_ * 0.56f;
        add(shape(HOURGLASS, 100, 100, cx, cy, size, 1900));
        int glass = static_cast<int>(goals_.size());
        for (int i = 0; i < 160; ++i) goals_.push_back({cx, cy, 3 * k_, 1, 1});
        move_ = [=](int i, double t, Goal& g) {
            double phase = std::fmod(t, 6.0);
            float run = static_cast<float>(std::min(1.0, phase / 4.9));
            if (i >= glass) {
                if (t < 0.9) return;
                float p = fract(t * 0.8 + noise(i, 5));
                g.x = cx + (noise(i, 6) - 0.5f) * size * (0.03f + 0.03f * p);
                g.y = cy + size * 0.42f * p * p;
                g.a = run >= 1 ? 0.0f : 1.0f;
                g.jump = true;
                return;
            }
            double turn = std::floor(t / 6) + ease_io((phase - 4.9) / 1.1);
            float a = static_cast<float>(turn * 3.14159265), dx = g.x - cx, dy = g.y - cy;
            g.x = cx + dx * std::cos(a) - dy * std::sin(a);
            g.y = cy + dx * std::sin(a) + dy * std::cos(a);
            float up = (cy - g.y) / size;
            bool sand = up > 0 ? up < 0.30f * std::sqrt(1 - run) : -up > 0.38f - 0.17f * run;
            if (std::fabs(dy) < size * 0.375f) g.a = sand ? 1.0f : 0.20f;
        };
        float x = W_ * 0.49f;
        say(x, H_ * 0.27f, "That took you about", 20, 600, WHITE, 'w', 0, 250);
        say(x, H_ * 0.41f, hrs >= 10 ? fmt_num(static_cast<int64_t>(hrs)) : short_f(hrs), 92, 800, WHITE, 'w', 0, 400);
        say(x, H_ * 0.54f, "hours", 36, 800, RED, 'w', 0, 550);
        std::string sub = hrs >= 48 ? short_f(hrs / 24) + " full days, day and night." : "All in " + fmt_num(num("sittings")) + " sittings.";
        say(x, H_ * 0.65f, sub, 17, 600, ink(0.9f), 'w', W_ * 0.44f, 750);
        say(x, H_ * 0.71f, "Worked out from the time between one video and the next.", 11, 400, ink(0.5f), 'w', W_ * 0.44f, 900);
    }

    void s_thumb() {
        double m = static_cast<double>(num("total")) * SCREEN_M, towers = m / PALACE_M;
        float cx = W_ * 0.74f, size = H_ * 0.74f, cy = H_ * 0.50f;
        add(shape(PALACE, 100, 237, cx, cy, size, 1500));
        int tower = static_cast<int>(goals_.size());
        for (int i = 0; i < 700; ++i) goals_.push_back({0, 0, 2.6f * k_, 0.9f, i % 2 ? 1 : 2});
        move_ = [this, tower, cx, size](int i, double t, Goal& g) {
            if (i < tower) return;
            float side = i % 2 == 0 ? -1.0f : 1.0f, w = size * 0.10f;
            float y = fract(noise(i, 7) - t * 0.10);
            g.x = cx + side * size * 0.36f - w / 2 + std::floor(noise(i, 8) * 6) / 5 * w;
            g.y = H_ * (0.08f + 0.84f * y);
            g.a = 0.9f * std::min(1.0f, 6 * std::min(y, 1 - y));
            g.jump = t > 1.5;
        };
        float x = W_ * 0.07f, w = W_ * 0.46f;
        say(x, H_ * 0.27f, "Your thumb scrolled", 20, 600, WHITE, 'w', w, 250);
        say(x, H_ * 0.40f, m >= 1000 ? short_f(m / 1000) + " km" : fmt_f(m, 0) + " m", 76, 800, WHITE, 'w', 0, 400);
        bool many = towers >= 1.95;
        say(x, H_ * 0.54f, many ? fmt_f(towers, 0) + " Palaces of Culture" : fmt_f(towers * 100, 0) + "% of the Palace of Culture", 24, 800, RED, 'w', W_ * 0.5f, 600);
        say(x, H_ * 0.605f, many ? "stacked on top of each other, spire and all." : "in Warsaw, spire and all.", 15, 400, ink(0.8f), 'w', w, 700);
        if (m > 8849 * 1.1) say(x, H_ * 0.67f, "That's Everest " + short_f(m / 8849) + " times.", 15, 400, ink(0.8f), 'w', w, 850);
        say(x, H_ * 0.73f, "One video is one screen: 14 cm of feed.", 11, 400, ink(0.5f), 'w', w, 950);
    }

    void s_clock() {
        const Json& hours = d_["hours"];
        int peak = argmax(hours), n = counted();
        double total = static_cast<double>(std::max<int64_t>(1, num("total"))), top = std::max(1.0, hours[static_cast<size_t>(peak)].as_num());
        float cx = W_ * 0.5f, cy = H_ * 0.40f, r0 = H_ * 0.09f, r1 = H_ * 0.295f;
        float gap = 9 * k_;
        const float arc = TAU / 24 * 0.82f;
        auto room = [&](float g) {
            int k = 0;
            for (float r = r0; r <= r1; r += g) k += std::max(1, static_cast<int>(r * arc / g));
            return k;
        };
        while (gap > 1.4f && room(gap) < top / total * n) gap *= 0.97f;
        for (int h = 0; h < 24; ++h) {
            int left = static_cast<int>(std::lround(hours[static_cast<size_t>(h)].as_num() / total * n));
            for (float r = r0; left > 0; r += gap) {
                int in_row = std::max(1, static_cast<int>(r * arc / gap)), put = std::min(in_row, left);
                for (int j = 0; j < put; ++j) {
                    float a = (static_cast<float>(h) + 0.5f) / 24 * TAU + ((static_cast<float>(j) + 0.5f) / put - 0.5f) * arc * put / in_row;
                    goals_.push_back({cx + std::sin(a) * r, cy - std::cos(a) * r, gap * 0.74f, 1, h == peak ? 1 : 0});
                }
                left -= put;
            }
        }
        float lr = r0 - 17 * k_;
        for (int h : {0, 6, 12, 18}) {
            float a = static_cast<float>(h) / 24 * TAU;
            say(cx + std::sin(a) * lr, cy - std::cos(a) * lr, two(h), 10, 600, ink(0.6f), 'c', 0, 500);
        }
        say(W_ / 2, H_ * 0.775f, persona(peak), 34, 800, WHITE, 'c', W_ * 0.9f, 450);
        std::string line = "Most of it between " + two(peak) + ":00 and " + two((peak + 1) % 24) + ":00";
        int64_t night = num("night");
        if (night * 20 >= num("total")) line += "  \xC2\xB7  " + fmt_num(night) + " videos between midnight and 5";
        say(W_ / 2, H_ * 0.85f, line, 15, 400, ink(0.8f), 'c', W_ * 0.9f, 650);
        say(W_ / 2, H_ * 0.895f, key_line(), 11, 400, ink(0.5f), 'c', 0, 850);
    }

    void s_year() {
        const Json& daily = d_["daily"];
        int y = 2026, mo = 1, dd = 1;
        parse_ymd(d_["from"].str(), y, mo, dd);
        int64_t from = days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(dd));
        int lead = static_cast<int>((from + 3) % 7);
        int days = static_cast<int>(daily.size()), cols = (days + lead + 6) / 7, top = argmax(daily), n = counted();
        int per_row = cols > 32 ? (cols + 1) / 2 : cols, bands = cols > 32 ? 2 : 1;
        float cell = std::min({W_ * 0.88f / per_row, H_ * 0.49f / (bands * 7 + (bands - 1) * 1.6f), 44 * k_});
        float x0 = W_ / 2 - cell * per_row / 2, y0 = H_ * 0.35f - cell * (bands * 7 + (bands - 1) * 1.6f) / 2;
        auto day_x = [=](int i) { return x0 + (i + lead) / 7 % per_row * cell + cell / 2; };
        auto band_y = [=](int i) { return y0 + (i + lead) / 7 / per_row * cell * 8.6f; };
        auto day_y = [=](int i) { return band_y(i) + (i + lead) % 7 * cell + cell / 2; };
        double total = static_cast<double>(std::max<int64_t>(1, num("total")));
        int most = std::max(1, static_cast<int>(std::ceil(daily[static_cast<size_t>(top)].as_num() / total * n)));
        float dot = std::clamp(cell * 0.80f / std::sqrt(static_cast<float>(most)), 1.5f, 5 * k_);
        double owed = 0;
        for (int i = 0; i < days; ++i) {
            float x = day_x(i), yy = day_y(i);
            owed += daily[static_cast<size_t>(i)].as_num() / total * n;
            int put = static_cast<int>(std::floor(owed + 1e-6));
            owed -= put;
            for (int j = 0; j < put; ++j) {
                float a = static_cast<float>(j) * 2.39996f, r = put == 1 ? 0 : std::sqrt((static_cast<float>(j) + 0.5f) / static_cast<float>(most)) * cell * 0.47f;
                goals_.push_back({x + std::cos(a) * r, yy + std::sin(a) * r, dot, 1, i == top ? 1 : 0});
            }
        }
        for (int i = 0; i < days && goals_.size() < DOTS; ++i)
            if (daily[static_cast<size_t>(i)].as_int() == 0) goals_.push_back({day_x(i), day_y(i), 1.3f, 0.28f, 0});
        static const char* MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        for (int i = 0; i < days; ++i) {
            int yy, mm, d2;
            if (!parse_ymd(utc_time_str("%Y-%m-%d", static_cast<double>(from + i) * 86400 + 43200), yy, mm, d2) || d2 != 1) continue;
            float x = day_x(i) - cell / 2;
            if (x < x0 + per_row * cell - 24) say(x, band_y(i) - 10 * k_, MON[mm - 1], 10, 600, ink(0.5f), 'w', 0, 450);
        }
        say(W_ / 2, H_ * 0.665f, day_text(d_["busiest"].str()) + " was a lot", 34, 800, WHITE, 'c', W_ * 0.9f, 450);
        say(W_ / 2, H_ * 0.745f, fmt_num(num("busiest_n")) + " videos in one day", 20, 600, RED, 'c', 0, 600);
        say(W_ / 2, H_ * 0.81f,
            "You were there on " + fmt_num(num("active")) + " of " + fmt_num(num("days")) + " days  \xC2\xB7  longest run: " + fmt_num(num("streak")) + " days in a row",
            14, 400, ink(0.8f), 'c', W_ * 0.9f, 750);
        say(W_ / 2, H_ * 0.865f, key_line(), 11, 400, ink(0.5f), 'c', 0, 900);
    }

    void s_longest() {
        const Json& s = d_["longest"];
        float cx = W_ * 0.5f, cy = H_ * 0.43f, R = std::min(W_, H_) * 0.43f;
        for (int i = 0; i < 2350; ++i) {
            float u = std::sqrt((static_cast<float>(i) + 0.5f) / 2350), r = R * (0.20f + 0.80f * u);
            float a = static_cast<float>(i % 4) * TAU / 4 + u * 5.2f + (noise(i, 9) - 0.5f) * 0.75f;
            goals_.push_back({a, r, (1.5f + 2.2f * noise(i, 10)) * k_, 0.35f + 0.65f * (1 - u), r < R * 0.31f ? 1 : noise(i, 11) < 0.12f ? 2 : 0});
        }
        move_ = [=](int, double t, Goal& g) {
            float a = g.x + static_cast<float>(t) * 0.42f, r = g.y * (1 + 0.04f * std::sin(static_cast<float>(t) * 1.3f));
            g.x = cx + std::cos(a) * r;
            g.y = cy + std::sin(a) * r * 0.62f;
        };
        double at = s["start"].as_num();
        say(cx, H_ * 0.12f, "Just one more.", 24, 800, WHITE, 'c', 0, 250);
        say(cx, H_ * 0.76f, fmt_hm(s["secs"].as_num()) + " without stopping", 38, 800, WHITE, 'c', W_ * 0.92f, 450);
        say(cx, H_ * 0.84f, fmt_num(s["n"].as_int()) + " videos in one go, from " + local_time_str("%H:%M", at) + " on " + day_text(local_time_str("%Y-%m-%d", at)), 16,
            400, ink(0.8f), 'c', W_ * 0.9f, 650);
    }

    void s_skips() {
        double share = static_cast<double>(num("skips")) / static_cast<double>(std::max<int64_t>(1, num("total")));
        float h = H_ * 0.66f, w = h * 9 / 16, cx = W_ * 0.27f, cy = H_ * 0.49f, top = cy - h / 2;
        auto g = sample(w, h, counted(), [&](Canvas& c) { c.fill_svg(PHONE, 90, 160, {0, 0, w, h}, WHITE); });
        std::vector<std::pair<float, size_t>> luck;
        for (size_t i = 0; i < g.size(); ++i) luck.emplace_back(noise(static_cast<int>(i), 13), i);
        std::sort(luck.begin(), luck.end());
        for (size_t i = 0; i < luck.size(); ++i) g[luck[i].second].col = static_cast<double>(i) < share * static_cast<double>(g.size()) ? 1 : 0;
        for (auto& q : g) {
            q.x += cx - w / 2;
            q.y += top;
            goals_.push_back(q);
        }
        move_ = [=](int i, double t, Goal& q) {
            if (q.col != 1 || t < 1.5) return;
            float p = fract((t - 1.5) * 0.30 + noise(i, 14));
            if (p > 0.72f) {
                float u = (p - 0.72f) / 0.28f;
                q.y -= u * u * (q.y - top + 120);
                q.a = 1 - u;
                q.jump = true;
            } else if (p < 0.10f) {
                q.a = p / 0.10f;
                q.jump = true;
            }
        };
        float x = W_ * 0.49f;
        say(x, H_ * 0.28f, "Nope. Next.", 22, 600, WHITE, 'w', 0, 250);
        say(x, H_ * 0.42f, fmt_num(num("skips")), 78, 800, RED, 'w', 0, 400);
        say(x, H_ * 0.555f, "videos got two seconds or less", 20, 800, WHITE, 'w', W_ * 0.46f, 600);
        say(x, H_ * 0.63f, "That's " + fmt_f(share * 100, share < 0.1 ? 1 : 0) + "% of everything that came up.", 16, 400, ink(0.8f), 'w', W_ * 0.44f, 750);
    }

    void s_likes() {
        float cx = W_ * 0.5f, cy = H_ * 0.33f;
        add(shape(HEART, 24, 24, cx, cy, H_ * 0.46f, 2000), 1);
        move_ = [=](int, double t, Goal& g) {
            double c = std::fmod(t, 1.25);
            float b = static_cast<float>(std::exp(-std::pow((c - 0.15) / 0.07, 2)) + 0.6 * std::exp(-std::pow((c - 0.40) / 0.08, 2))), s = 1 + 0.085f * b;
            g.x = cx + (g.x - cx) * s;
            g.y = cy + (g.y - cy) * s;
        };
        int64_t likes = num("likes");
        say(cx, H_ * 0.665f, likes ? fmt_num(likes) + (likes == 1 ? " like" : " likes") : "You kept your likes to yourself", 42, 800, WHITE, 'c', W_ * 0.9f, 400);
        if (likes) {
            double each = static_cast<double>(num("total")) / static_cast<double>(likes);
            say(cx, H_ * 0.745f, each < 1.5 ? "You're easy to please." : "One for every " + fmt_f(each, 0) + " videos.", 16, 400, ink(0.8f), 'c', W_ * 0.8f, 600);
        }
        std::vector<std::pair<const char*, int64_t>> rest;
        for (auto& [label, key] : std::vector<std::pair<const char*, const char*>>{{"saved", "saved"}, {"comments", "comments"}, {"shared", "shares"}, {"reposted", "reposts"}})
            if (num(key)) rest.emplace_back(label, num(key));
        float gap = W_ * 0.17f, x = cx - gap * (static_cast<float>(rest.size()) - 1) / 2;
        for (size_t i = 0; i < rest.size(); ++i) {
            int dl = 750 + 110 * static_cast<int>(i);
            say(x + static_cast<float>(i) * gap, H_ * 0.835f, fmt_num(rest[i].second), 23, 700, WHITE, 'c', 0, dl);
            say(x + static_cast<float>(i) * gap, H_ * 0.885f, rest[i].first, 12, 400, ink(0.6f), 'c', 0, dl);
        }
    }

    void s_again() {
        float cx = W_ * 0.5f, cy = H_ * 0.36f, R = std::min(W_ * 0.30f, H_ * 0.42f) * 1.25f;
        for (int i = 0; i < 2300; ++i) goals_.push_back({noise(i, 15), (noise(i, 16) + noise(i, 17) - 1) * R * 0.15f, (2 + 2 * noise(i, 18)) * k_, 1, 0});
        move_ = [=](int, double t, Goal& g) {
            float u = fract(g.x + t * 0.07), a = u * TAU, off = g.y, den = 1 + std::sin(a) * std::sin(a);
            g.col = u < 0.12f ? 1 : u > 0.5f && u < 0.62f ? 2 : 0;
            g.x = cx + R * std::cos(a) / den + off * std::cos(a);
            g.y = cy + R * std::sin(a) * std::cos(a) / den + off;
        };
        say(cx, H_ * 0.66f, "One video, " + fmt_num(d_["again"]["n"].as_int()) + " times", 38, 800, WHITE, 'c', W_ * 0.92f, 400);
        say(cx, H_ * 0.74f, "You kept coming back to it. Do you remember which one?", 16, 400, ink(0.8f), 'c', W_ * 0.85f, 600);
        std::string link = d_["again"]["link"].str();
        if (link.rfind("https://www.tiktokv.com/", 0) == 0 || link.rfind("https://www.tiktok.com/", 0) == 0)
            button(cx, H_ * 0.835f, "Show me", true, [link] { platform::open_url(widen(link)); });
    }

    void s_search() {
        float R = H_ * 0.19f, cx = W_ * 0.22f, cy = H_ * 0.43f, m = R * 1.45f;
        auto g = sample(R * 3.6f, R * 3.6f, 1900, [&](Canvas& c) {
            c.stroke_ellipse(m, m, R, R, WHITE, R * 0.30f);
            c.line(m + R * 0.80f, m + R * 0.80f, m + R * 1.75f, m + R * 1.75f, WHITE, R * 0.36f);
        });
        for (auto& q : g) {
            q.x += cx - m;
            q.y += cy - m;
        }
        add(g);
        move_ = [this](int, double t, Goal& q) {
            q.x += std::sin(static_cast<float>(t) * 1.1f) * 16 * k_;
            q.y += std::sin(static_cast<float>(t) * 2.2f) * 9 * k_;
        };
        float x = W_ * 0.47f;
        say(x, H_ * 0.20f, "You went looking for", 26, 800, WHITE, 'w', 0, 250);
        static const float PT[] = {36, 28, 23, 20, 18};
        float y = H_ * 0.335f;
        for (size_t i = 0; i < d_["terms"].size() && i < 5; ++i) {
            const Json& t = d_["terms"][i];
            int dl = 450 + 110 * static_cast<int>(i);
            say(x, y, t[0].str(), PT[i], 800, i ? ink(0.9f) : RED, 'w', W_ * 0.37f, dl);
            say(W_ * 0.93f, y, fmt_num(t[1].as_int()) + "\xC3\x97", 14, 600, ink(0.6f), 'e', 0, dl);
            y += (PT[i] * 1.15f + 24) * k_;
        }
        say(x, std::min(y + 12 * k_, H_ * 0.86f), fmt_num(num("searches")) + " searches altogether", 13, 400, ink(0.6f), 'w', 0, 1000);
    }

    void s_people() {
        const Json& top = d_["people"][0];
        double mine = top["mine"].as_num(), both = std::max(1.0, mine + top["theirs"].as_num());
        float cx = W_ * 0.26f, cy = H_ * 0.45f;
        add(shape(BUBBLE, 100, 96, cx, cy, H_ * 0.50f, 2100));
        std::vector<float> ys;
        for (auto& g : goals_) ys.push_back(g.y);
        std::sort(ys.begin(), ys.end(), std::greater<>());
        float line = ys.empty() ? 0 : ys[std::min(ys.size() - 1, static_cast<size_t>(static_cast<double>(ys.size()) * mine / both))];
        move_ = [line, this](int, double t, Goal& g) {
            g.col = g.y > line + std::sin(g.x * 0.035f / k_ + static_cast<float>(t) * 2.4f) * 5 * k_ ? 1 : 2;
        };
        say(cx - 9 * k_, H_ * 0.80f, "you " + fmt_num(static_cast<int64_t>(mine)), 14, 600, RED, 'e', 0, 700);
        say(cx + 9 * k_, H_ * 0.80f, "them " + fmt_num(top["theirs"].as_int()), 14, 600, CYAN, 'w', 0, 700);
        float x = W_ * 0.49f;
        say(x, H_ * 0.20f, "Most messages with", 20, 600, WHITE, 'w', 0, 250);
        say(x, H_ * 0.30f, top["name"].str(), 40, 800, WHITE, 'w', W_ * 0.45f, 400);
        std::string sub = fmt_num(static_cast<int64_t>(both)) + " messages";
        if (top["videos"].as_int()) sub += ", " + fmt_num(top["videos"].as_int()) + " of them TikToks";
        say(x, H_ * 0.385f, sub, 15, 400, ink(0.8f), 'w', W_ * 0.45f, 550);
        for (size_t i = 1; i < d_["people"].size(); ++i) {
            const Json& p = d_["people"][i];
            float y = H_ * (0.50f + 0.075f * (static_cast<float>(i) - 1));
            int dl = 650 + 110 * static_cast<int>(i);
            say(x, y, std::to_string(i + 1), 15, 700, ink(0.5f), 'w', 0, dl);
            say(x + 30 * k_, y, p["name"].str(), 18, 600, WHITE, 'w', W_ * 0.30f, dl);
            say(W_ * 0.93f, y, fmt_num(p["mine"].as_int() + p["theirs"].as_int()), 15, 600, ink(0.7f), 'e', 0, dl);
        }
    }

    static constexpr float CARD_W = 360, CARD_H = 640;

    void s_card() {
        float h = H_ * 0.82f, w = h * CARD_W / CARD_H, x = W_ * 0.5f - w * 0.95f, y = (H_ - h) / 2 + 14;
        for (int i = 0; i < 1500; ++i)
            goals_.push_back({static_cast<float>(i) / 1500, 5 + 22 * noise(i, 19) * noise(i, 20), (1.6f + 1.8f * noise(i, 21)) * k_, 0.95f, i % 3});
        move_ = [=](int, double t, Goal& g) {
            float out = g.y, W = w + 2 * out, H = h + 2 * out, p = fract(g.x + t * 0.035) * 2 * (W + H), gx, gy;
            if (p < W) gx = p, gy = 0;
            else if (p < W + H) gx = W, gy = p - W;
            else if (p < 2 * W + H) gx = W - (p - W - H), gy = H;
            else gx = 0, gy = H - (p - 2 * W - H);
            g.x = x - out + gx;
            g.y = y - out + gy;
        };
        items_.push_back({350, [this, x, y, w, h](Canvas& c, float ox, float oy, double t) {
                              D2D1_MATRIX_3X2_F was;
                              c.rt()->GetTransform(&was);
                              float k = h / CARD_H;
                              c.push_layer({ox + x, oy + y, w, h}, 0, static_cast<float>(ease_out(t / 0.5)));
                              c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(ox + x, oy + y) *
                                                   *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
                              card(c);
                              c.rt()->SetTransform(was);
                              c.pop_layer();
                          }});
        float side = W_ - x - w, bx = x + w + side * 0.48f;
        say(bx, H_ * 0.34f, "That was your year.", 30, 800, WHITE, 'c', side * 0.84f, 500);
        say(bx, H_ * 0.47f, "The picture is 1080 \xC3\x97 1920, made for TikTok and stories.", 13, 400, ink(0.7f), 'c', side * 0.72f, 650);
        button(bx, H_ * 0.58f, "Save image", true, [this] { save_image(); });
        button(bx, H_ * 0.58f + 54 * k_, "Watch again", false, [this] { go(0, -1); });
    }

    void card(Canvas& c) const {
        const float L = 28, R = CARD_W - 28;
        auto left = [&](const std::string& s, float px, int weight, float x, float y, float w, float h, Color col) {
            c.text(s, raw_font(px, weight), {x, y, w, h}, col, HAlign::Left, VAlign::Middle, false, true);
        };
        c.fill_rect({0, 0, CARD_W, CARD_H}, PANE);
        RectF m{L, 28, 34, 34};
        TikTokUi::paint_mark(c, m.moved(-1.6f, -1.6f), CYAN);
        TikTokUi::paint_mark(c, m.moved(1.6f, 1.6f), RED);
        TikTokUi::paint_mark(c, m, WHITE);
        left(at_name().empty() ? "My TikTok" : at_name(), 17, 700, L + 46, 25, R - L - 46, 22, WHITE);
        left("TikTok Wrapped " + local_time_str("%Y", d_["until"].as_num()), 12, 400, L + 46, 46, 260, 18, ink(0.6f));

        std::string total = fmt_num(num("total"));
        float px = std::min(84.0f, 84 * (R - L) / std::max(1.0f, gfx::measure(total, raw_font(84, 900)).w));
        c.text(total, raw_font(px, 900), {L - 3, 88, R - L + 60, 100}, WHITE, HAlign::Left, VAlign::Middle);
        left("videos watched", 17, 600, L, 182, 300, 24, RED);

        const Json& daily = d_["daily"];
        std::vector<double> weeks((daily.size() + 6) / 7);
        for (size_t i = 0; i < daily.size(); ++i) weeks[i / 7] += daily[i].as_num();
        double top = 1;
        for (double v : weeks) top = std::max(top, v);
        float bw = std::min(40.0f, (R - L) / static_cast<float>(std::max<size_t>(1, weeks.size()))), base = 290;
        for (size_t i = 0; i < weeks.size(); ++i) {
            float bh = std::max(2.0f, static_cast<float>(62 * weeks[i] / top));
            c.fill_rect({L + static_cast<float>(i) * bw, base - bh, std::max(1.0f, bw - 1.6f), bh}, weeks[i] == top ? RED : ink(0.75f));
        }
        left(local_time_str("%b %Y", d_["since"].as_num()), 10, 400, L, base + 5, 120, 14, ink(0.5f));
        c.text(local_time_str("%b %Y", d_["until"].as_num()), raw_font(10, 400), {R - 120, base + 5, 120, 14}, ink(0.5f), HAlign::Right, VAlign::Middle);

        double meters = static_cast<double>(num("total")) * SCREEN_M;
        const std::pair<const char*, std::string> rows[] = {{"Time", fmt_hm(d_["secs"].as_num())},
                                                            {"Scrolled", meters >= 1000 ? short_f(meters / 1000) + " km" : fmt_f(meters, 0) + " m"},
                                                            {"Longest sitting", fmt_hm(d_["longest"]["secs"].as_num())},
                                                            {"Days in a row", fmt_num(num("streak"))},
                                                            {"Peak hour", two(argmax(d_["hours"])) + ":00"},
                                                            {"Likes", fmt_num(num("likes"))}};
        for (int i = 0; i < 6; ++i) {
            float x = i % 2 ? CARD_W / 2 + 8 : L, y = 338 + static_cast<float>(i / 2) * 70;
            left(rows[i].first, 12, 400, x, y, 150, 16, ink(0.55f));
            left(rows[i].second, 23, 700, x, y + 17, CARD_W / 2 - 24, 32, WHITE);
        }
        c.fill_rect({L, 560, R - L, 1}, ink(0.14f));
        left(persona(argmax(d_["hours"])), 17, 800, L, 574, R - L, 24, CYAN);
        left("Yoizentra", 11, 400, L, 600, R - L, 16, ink(0.45f));
    }

    void save_image() {
        auto img = gfx::render_offscreen(1080, 1920, 3, [this](Canvas& c) { card(c); });
        if (const wchar_t* dev = _wgetenv(L"YOIZENTRA_TTW_CARD"); dev && img) {
            img->save_png(dev);
            return;
        }
        if (!img) return app_.toast("Couldn't make the picture.", glyph::WARN);
        wchar_t file[MAX_PATH] = L"TikTok Wrapped.png";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = app_.hwnd();
        ofn.lpstrFilter = L"PNG image\0*.png\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"png";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
        bool ok = img->save_png(file);
        app_.toast(ok ? "Saved your TikTok Wrapped." : "Couldn't save the picture.", ok ? glyph::CHECK : glyph::WARN);
    }
};

void TikTokUi::play_wrapped() {
    if (!wrap_ || app.has_cover()) return;
    auto s = std::make_unique<TikTokStory>(app, wrap_);
    auto* raw = s.get();
    app.set_cover(std::move(s), true);
    app.paint_now();
    raw->start();
    raw->focus();
}

}
