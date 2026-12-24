#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "app/intro_sound.h"
#include "app/roblox_ui.h"
#include "app/wrapped_beat.h"
#include "app/wrapped_song.h"
#include "core/sync.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "wrapped/util.h"

namespace ly::app {

using wrapped::fmt_f;
using wrapped::fmt_num;

namespace {

const Color INK = Color::hex("#15161a"), SNOW = Color::hex("#ffffff"), RED = Color::hex("#ef3e42"), SKY = Color::hex("#3f9df0"), GREEN_ = Color::hex("#12a35f"),
            CREAM = Color::hex("#f3eee4"), PURPLE = Color::hex("#6b46e5"), ORANGE = Color::hex("#f5842b"), NIGHT = Color::hex("#141a3d"), PINK = Color::hex("#ee5a8d"),
            YELLOW = Color::hex("#ffc531"), TEAL = Color::hex("#0f9aa8"), COAL = Color::hex("#1a1b20");

constexpr float LOUD = 0.75f, CS = 0.8660254f, SN = 0.5f;
constexpr double FALL = 260;

float ease_out(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return static_cast<float>(1 - std::pow(1 - t, 3));
}
float ease_io(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return static_cast<float>(x < 0.5 ? 4 * x * x * x : 1 - std::pow(-2 * x + 2, 3) / 2);
}
float ease_back(double t) {
    t = std::clamp(t, 0.0, 1.0) - 1;
    return static_cast<float>(1 + 2.7 * t * t * t + 1.7 * t * t);
}
float noise(int a, int b) {
    uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
Color shade(Color c, float k) { return {c.r * k, c.g * k, c.b * k, c.a}; }

gfx::Font face_font(float px, int weight) {
    gfx::Font f;
    f.size = px;
    f.weight = weight;
    if (weight >= 800) {
        f.family = L"Arial";
        f.weight = 900;
    }
    return f;
}

std::string two(int v) { return (v < 10 ? "0" : "") + std::to_string(v); }
const char* many(int64_t n, const char* one, const char* more) { return n == 1 ? one : more; }

std::string month_name(const std::string& ym) {
    static const char* mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    int y = 0, m = 0;
    return std::sscanf(ym.c_str(), "%d-%d", &y, &m) == 2 && m >= 1 && m <= 12 ? mon[m - 1] : ym;
}
std::string day_text(const std::string& s) {
    int y, m, d;
    return parse_ymd(s, y, m, d) ? std::to_string(d) + " " + month_name(s.substr(0, 7)) : s;
}

const char* const* glyph_of(char c) {
    static const char* const G[10][7] = {{" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}, {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "},
                                         {" ### ", "#   #", "    #", "  ## ", " #   ", "#    ", "#####"}, {" ### ", "#   #", "    #", "  ## ", "    #", "#   #", " ### "},
                                         {"#   #", "#   #", "#   #", "#####", "    #", "    #", "    #"}, {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "},
                                         {" ### ", "#    ", "#    ", "#### ", "#   #", "#   #", " ### "}, {"#####", "    #", "    #", "   # ", "   # ", "  #  ", "  #  "},
                                         {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}, {" ### ", "#   #", "#   #", " ####", "    #", "    #", " ### "}};
    static const char* const COMMA[7] = {"  ", "  ", "  ", "  ", "  ", " #", "# "};
    return c >= '0' && c <= '9' ? G[c - '0'] : COMMA;
}

}

class RobloxStory : public Widget {
public:
    RobloxStory(App& a, std::shared_ptr<const Json> data, bool demo = false) : app_(a), data_(std::move(data)), d_(*data_), demo_(demo) {
        me_ = picture("body");
        if (me_) find_feet();
        if (demo) make_demo();
        else make_slides();
    }
    ~RobloxStory() override {
        *alive_ = false;
        app_.cancel(timer_);
    }

    void start() {
        int i = 0;
        if (const char* e = std::getenv("YOIZENTRA_RBW"); e && *e != 'p') {
            i = std::clamp(std::atoi(e), 0, last_slide());
            auto_ = false;
        }
        last_ = mono();
        set_clock(0);
        load_song();
        go(i, 0);
        frame();
    }

    void demo_frame(Canvas& c) {
        if (i_ < 0 || mono() - last_ > 1) {
            set_clock(beat::bar_ms(0));
            old_ = Scene();
            gone_.clear();
            go(anim().enabled ? 0 : 3, 0);
        }
        last_ = mono();
        beat_ = anim().enabled ? beat::pulse(beat::bar_ms(0) + std::fmod(song_ms() - beat::bar_ms(0), 16 * beat::BAR)) : beat::Pulse{};
        if (anim().enabled && song_ms() >= end_ - 2 * beat::BEAT) go((i_ + 1) % static_cast<int>(slides_.size()), 1, end_);
        paint(c);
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
        if (resized && i_ >= 0) {
            old_ = Scene();
            build();
        }
    }
    bool wants_mouse() const override { return true; }
    bool focusable() const override { return true; }
    void on_focus(bool) override {}
    Cursor cursor() const override { return hot_ >= 0 ? Cursor::Hand : Cursor::Arrow; }
    void on_move(const MouseEv& e) override {
        mx_ = (e.x - rect.x) / std::max(1.0f, rect.w) - 0.5f;
        my_ = (e.y - rect.y) / std::max(1.0f, rect.h) - 0.5f;
        hot_ = button_at(e.x - rect.x, e.y - rect.y);
    }
    void on_leave() override {
        hot_ = -1;
        mx_ = my_ = 0;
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
        if (std::fabs(wheel_) >= 100 && mono() - t0_ > 0.6) {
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
        if (i_ < 0) return c.fill_rect(rect, SKY);
        ++drawn_;
        c.push_clip(rect);
        const double el = since(), t = anim().enabled ? el - land_ : 99;
        const bool moving = t < 0 && !old_.empty();
        const float e = moving ? ease_io(el / land_) : 1;
        const Color bg = moving ? mix(old_.bg, now_.bg, e) : now_.bg;
        ink_ = moving ? mix(old_.ink, now_.ink, e) : now_.ink;
        c.fill_rect(rect, bg);
        const float vx = W_ * 1.1f * static_cast<float>(dir_), vy = -W_ * 1.1f * SN / CS * static_cast<float>(dir_), ox = rect.x - mx_ * 16, oy = rect.y - my_ * 10;
        far_bricks(c, bg, (travel_ + (moving ? e * static_cast<float>(dir_) : 0)), el);
        if (moving) draw(c, old_, ox - vx * e, oy - vy * e, 99, el, false);
        else if (!old_.empty()) old_ = Scene();
        draw(c, now_, ox + vx * (1 - e), oy + vy * (1 - e), t, -1, !moving);
        if (moving) hops(c, ox - vx * e, oy - vy * e, vx, vy, el);

        if (float p = static_cast<float>(el / 0.2); !gone_.empty()) {
            if (p < 1 && anim().enabled) {
                c.push_layer(rect, 0, 1 - p);
                for (auto& it : gone_) it.draw(c, rect.x - 40 * p * p * static_cast<float>(dir_), rect.y, 9);
                c.pop_layer();
            } else gone_.clear();
        }
        for (auto& it : items_) {
            double w = anim().enabled ? el - starts(it.delay) : 9;
            if (w >= 0) it.draw(c, rect.x, rect.y, w);
        }
        if (!demo_) chrome(c, el);
        c.pop_clip();
    }

private:
    using Draw = std::function<void(Canvas&, RectF)>;
    struct Box {
        float x = 0, y = 0, z = 0, w = 1, d = 1, h = 1;
        Color c;
        double at = -1e9;
        bool grow = false;
        float hop = 0;
        int layer = 1;
        Draw face, roof;
        bool lid = false;
    };
    struct Scene {
        std::vector<Box> b;
        float ox = 0, oy = 0, u = 20;
        float ax = 0, ay = 0, az = 0, size = 4;
        std::function<float(double)> ride;
        bool avatar = true;
        Color bg = SKY, ink = SNOW, ground = SNOW;
        bool empty() const { return b.empty(); }
    };
    struct Item {
        int delay;
        std::function<void(Canvas&, float, float, double)> draw;
    };
    struct Btn {
        RectF r;
        std::function<void()> fn;
    };

    App& app_;
    std::shared_ptr<const Json> data_;
    const Json& d_;
    const bool demo_;
    gfx::Image::Ptr me_;
    float foot_x_ = 0.5f, foot_y_ = 1, tall_ = 1;
    std::vector<std::function<void()>> slides_;
    Scene now_, old_, card_;
    std::vector<Item> items_, gone_;
    std::vector<Btn> buttons_;
    Color ink_ = SNOW;
    int i_ = -1, hot_ = -1, dir_ = 1;
    double t0_ = 0, last_ = 0, wheel_at_ = 0;
    float wheel_ = 0, mx_ = 0, my_ = 0, travel_ = 0;
    float W_ = 1000, H_ = 700, k_ = 1, tx_ = 70, tw_ = 360, ty_ = 90;
    UINT_PTR timer_ = 0;
    bool closing_ = false, open_ = false;
    double open_at_ = 0, seen_ = 0;

    double clock_ = 0, clock_at_ = 0;
    bool playing_ = false, stopped_ = false, auto_ = true;
    int off_ = 0;
    mutable int drawn_ = 0;
    beat::Pulse beat_;
    float loud_ = 0;
    double land_ = 0, end_ = 0, auto_at_ = 0, worst_ = 0, slow_ = 0;
    std::shared_ptr<IntroSound> song_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    double starts(int delay) const { return land_ + std::round(delay / beat::EIGHTH) * beat::EIGHTH / 1000; }
    bool runs() const { return auto_ && anim().enabled && i_ < last_slide(); }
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
        if (playing_) {
            double err = song_->position_ms() - song_ms();
            if (song_->done() || (std::fabs(err) > 250 && ++off_ > 60)) playing_ = false;
            else if (std::fabs(err) <= 250) {
                off_ = 0;
                worst_ = std::max(worst_, std::fabs(err));
                set_clock(song_ms() + err * 0.04);
            }
        }
        beat_ = anim().enabled ? beat::pulse(song_ms()) : beat::Pulse{};
    }

    int64_t num(const char* key) const { return d_[key].as_int(); }
    double since() const { return mono() - t0_; }
    int last_slide() const { return static_cast<int>(slides_.size()) - 1; }
    int button_at(float x, float y) const {
        for (size_t b = 0; b < buttons_.size(); ++b)
            if (buttons_[b].r.contains(x, y)) return static_cast<int>(b);
        return -1;
    }
    void step(int dir) {
        int to = i_ + dir;
        if (to < 0 || to > last_slide()) return;
        if (dir > 0 && mono() - auto_at_ < 0.6) return;
        if (!std::getenv("YOIZENTRA_RBW")) auto_ = dir > 0;
        go(to, dir);
    }

    void go(int i, int dir, double cut = 0) {
        if (dir && anim().enabled) {
            old_ = std::move(now_);
            gone_ = std::move(items_);
            travel_ += static_cast<float>(dir_) * (i_ >= 0 && t0_ > 0 ? 1.0f : 0.0f);
        }
        i_ = i;
        if (dir) dir_ = dir;
        open_ = false;
        t0_ = mono();
        land_ = end_ = 0;
        if (anim().enabled) {
            double at = song_ms(), hit = cut > 0 ? cut : at < beat::bar_ms(-8) - 900 ? beat::bar_ms(-8) : std::ceil((at + 480) / beat::BEAT) * beat::BEAT;
            land_ = (hit - at) / 1000;
            end_ = demo_ ? hit + 2 * beat::BAR : beat::next_cut(hit + 2 * beat::BAR - 1);
            if (std::getenv("YOIZENTRA_SOUND_CHECK"))
                log_line("roblox wrapped slide " + std::to_string(i) + ": lands at " + fmt_f(hit, 0) + " ms, beat " + fmt_f(hit / beat::BEAT, 3) + ", clock off by " +
                         fmt_f(worst_, 1) + " ms at most, " + fmt_f(drawn_ / std::max(0.1, mono() - seen_), 0) + " fps, slowest frame " + fmt_f(slow_ * 1000, 0) + " ms");
            drawn_ = 0;
            slow_ = 0;
            seen_ = mono();
        }
        build();
    }

    void build() {
        items_.clear();
        buttons_.clear();
        now_ = Scene();
        hot_ = -1;
        W_ = std::max(300.0f, rect.w);
        H_ = std::max(300.0f, rect.h);
        k_ = demo_ ? 1.05f : std::clamp(std::min(W_ / 1000, H_ / 700), 0.75f, 1.8f);
        tx_ = W_ * 0.065f;
        ty_ = H_ * 0.13f;
        tw_ = std::clamp(W_ * 0.37f, 280.0f, 660.0f);
        slides_[static_cast<size_t>(i_)]();
        arrange(now_);
        if (demo_) return;
        if (has_song()) buttons_.push_back({{W_ - 86, 12, 40, 40}, [this] { toggle_sound(); }});
        buttons_.push_back({{W_ - 46, 12, 40, 40}, [this] { close(); }});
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
            double dt = std::min(0.05, now - last_);
            slow_ = std::max(slow_, now - last_);
            last_ = now;
            if (stopped_) {
                stopped_ = false;
                clock_at_ = mono();
                if (playing_) song_->pause(false);
            }
            if (playing_ && loud_ != volume()) song_->volume(loud_ = song::glide(loud_, volume(), dt));
            follow_song();
            if (runs() && song_ms() >= end_ - 2 * beat::BEAT) {
                auto_at_ = mono();
                go(i_ + 1, 1, end_);
            }
            invalidate();
            frame(anim().enabled ? 15 : 60);
        });
    }

    static D2D1_POINT_2F at(const Scene& s, float x, float y, float z) { return {s.ox + (x - y) * CS * s.u, s.oy + ((x + y) * SN - z) * s.u}; }
    static float depth(const Box& b) { return b.x + b.w / 2 + b.y + b.d / 2; }

    static void arrange(Scene& s) {
        std::stable_sort(s.b.begin(), s.b.end(), [](const Box& a, const Box& b) {
            if (a.layer != b.layer) return a.layer < b.layer;
            float p = depth(a), q = depth(b);
            return std::fabs(p - q) > 0.001f ? p < q : a.z < b.z;
        });
    }

    static void fit(Scene& s, RectF r, float most = 60) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        s.ox = s.oy = 0;
        s.u = 1;
        auto see = [&](float x, float y, float z) {
            auto p = at(s, x, y, z);
            x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        };
        for (auto& b : s.b) {
            see(b.x, b.y + b.d, b.z);
            see(b.x + b.w, b.y, b.z);
            see(b.x, b.y, b.z + b.h);
            see(b.x + b.w, b.y + b.d, b.z);
        }
        if (s.avatar) see(s.ax, s.ay, (s.ride ? s.ride(1e9) : s.az) + s.size);
        s.u = std::min({r.w / std::max(1.0f, x1 - x0), r.h / std::max(1.0f, y1 - y0), most});
        s.ox = r.cx() - (x0 + x1) / 2 * s.u;
        s.oy = r.cy() - (y0 + y1) / 2 * s.u;
    }

    static void side(Canvas& c, const D2D1_MATRIX_3X2_F& was, D2D1_POINT_2F p, D2D1_POINT_2F a, D2D1_POINT_2F b, float n, float m, Color col, const Draw& art, float alpha) {
        c.rt()->SetTransform(D2D1::Matrix3x2F(a.x / 100, a.y / 100, b.x / 100, b.y / 100, p.x, p.y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
        c.fill_rect({-0.8f, -0.8f, n * 100 + 1.6f, m * 100 + 1.6f}, col.with_alpha(alpha));
        if (art && alpha > 0.5f) art(c, {0, 0, n * 100, m * 100});
    }

    static void brick(Canvas& c, const Scene& s, const Box& b, float ox, float oy, float dz, float h, float alpha, float contrast = 1) {
        D2D1_MATRIX_3X2_F was;
        c.rt()->GetTransform(&was);
        const float u = s.u, z = b.z + dz;
        auto p = [&](float x, float y, float zz) {
            auto q = at(s, x, y, zz);
            return D2D1_POINT_2F{q.x + ox, q.y + oy};
        };
        const D2D1_POINT_2F X{CS * u, SN * u}, up{CS * u, -SN * u}, down{0, u};
        if (h > 0.01f) {
            side(c, was, p(b.x, b.y + b.d, z + h), X, down, b.w, h, shade(b.c, 1 - 0.30f * contrast), nullptr, alpha);
            side(c, was, p(b.x + b.w, b.y + b.d, z + h), up, down, b.d, h, shade(b.c, 1 - 0.12f * contrast), b.face, alpha);
        }
        side(c, was, p(b.x, b.y + b.d, z + h), up, X, b.d, b.w, mix(b.c, SNOW, 0.22 * contrast), b.roof, alpha);
        c.rt()->SetTransform(was);
    }

    void draw(Canvas& c, const Scene& s, float ox, float oy, double t, double out, bool avatar) const {
        const float key = s.ax + s.ay;
        bool shown = !(avatar && s.avatar);
        const double ms = t * 1000;
        for (size_t i = 0; i < s.b.size(); ++i) {
            const Box& b = s.b[i];
            if (!shown && b.layer > 0 && depth(b) > key + 0.01f && b.z + b.h > s.az + 0.05f) {
                stand(c, s, ox, oy, ms);
                shown = true;
            }
            const float luck = noise(static_cast<int>(i), 1);
            float dz = 0, h = b.h, alpha = 1;
            double el = ms - b.at;
            if (b.grow) {
                h *= ease_back(el / 320);
                if (el <= 0) continue;
            } else if (el < 0) {
                double p = (el + FALL) / FALL;
                if (p <= 0) continue;
                dz = 9 * static_cast<float>(1 - p * p);
                alpha = std::min(1.0f, static_cast<float>(p) * 3);
            } else if (el < 500) dz = 0.30f * static_cast<float>(std::exp(-el / 100) * std::fabs(std::sin(el / 60)));
            if (b.hop > 0 && el > 0 && out < 0) {
                float wave = std::max(0.0f, std::sin(depth(b) * 0.5f + static_cast<float>(mono()) * 9));
                dz += b.hop * (beat_.kick * (0.22f + 0.22f * luck) + beat_.drop * 1.3f * wave);
            }
            if (b.lid && open_) {
                float q = static_cast<float>(mono() - open_at_);
                dz += 14 * q;
                alpha *= std::clamp(1.4f - 2 * q, 0.0f, 1.0f);
            }
            if (out >= 0) {
                float q = static_cast<float>(out) - 0.12f - 0.40f * luck;
                if (q > 0) {
                    dz -= 60 * q * q;
                    alpha = std::clamp(1 - q / 0.5f, 0.0f, 1.0f);
                }
            }
            if (alpha > 0.01f) brick(c, s, b, ox, oy, dz, h, alpha);
        }
        if (!shown) stand(c, s, ox, oy, ms);
    }

    gfx::Image::Ptr picture(const std::string& key) const {
        std::string f = d_["imgs"][key].str();
        return f.empty() ? nullptr : gfx::Image::load_file((data_dir() / widen(f)).wstring());
    }
    void find_feet() {
        const auto& px = me_->pixels();
        const int w = me_->w(), h = me_->h();
        int x0 = w, x1 = 0, y0 = h, y1 = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if ((px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] >> 24) > 100) {
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                }
        if (x1 <= x0 || y1 <= y0) return me_.reset();
        foot_x_ = static_cast<float>(x0 + x1) / 2 / static_cast<float>(w);
        foot_y_ = static_cast<float>(y1) / static_cast<float>(h) - 0.03f;
        tall_ = static_cast<float>(y1 - y0) / static_cast<float>(h);
    }
    void figure(Canvas& c, float x, float y, float u, float size, float squash, float shadow = 1) const {
        if (shadow > 0) c.fill_ellipse(x, y, u * size * 0.25f, u * size * 0.12f, Color{0, 0, 0, 0.22f * shadow});
        const float sx = 1 + 0.16f * squash, sy = 1 - 0.16f * squash;
        if (me_) {
            const float ih = size * u / tall_, iw = ih * static_cast<float>(me_->w()) / static_cast<float>(me_->h());
            c.image(*me_, {x - iw * foot_x_ * sx, y - ih * foot_y_ * sy, iw * sx, ih * sy});
            return;
        }
        Scene s;
        s.u = u * size / 5.2f;
        s.ox = x;
        s.oy = y;
        auto put = [&](float bx, float by, float z, float w, float d, float h, Color col, Draw face = nullptr) {
            Box b;
            b.x = bx, b.y = by, b.z = z * sy, b.w = w, b.d = d, b.h = h * sy, b.c = col, b.face = std::move(face);
            brick(c, s, b, 0, 0, 0, b.h, 1);
        };
        const Color skin = Color::hex("#ffd9a8"), shirt = RED, jeans = Color::hex("#2c3150");
        put(-0.5f, -2, 1.9f, 1, 0.95f, 2, skin);
        put(-0.5f, -1, 0, 1, 0.95f, 1.9f, jeans);
        put(-0.5f, 0.05f, 0, 1, 0.95f, 1.9f, jeans);
        put(-0.5f, -1, 1.9f, 1, 2, 2, shirt);
        put(-0.5f, 1, 1.9f, 1, 0.95f, 2, skin);
        put(-0.6f, -0.6f, 3.95f, 1.2f, 1.2f, 1.2f, skin, [](Canvas& cv, RectF r) {
            cv.fill_rect({r.w * 0.26f, r.h * 0.34f, 13, 20}, INK);
            cv.fill_rect({r.w * 0.64f, r.h * 0.34f, 13, 20}, INK);
            cv.fill_rect({r.w * 0.32f, r.h * 0.74f, r.w * 0.38f, 8}, INK);
            cv.fill_rect({r.w * 0.26f, r.h * 0.66f, 8, 11}, INK);
            cv.fill_rect({r.w * 0.69f, r.h * 0.66f, 8, 11}, INK);
        });
    }
    void stand(Canvas& c, const Scene& s, float ox, float oy, double ms) const {
        auto p = at(s, s.ax, s.ay, s.ride ? s.ride(ms) : s.az);
        float jump = 0, squash = 0;
        if (ms < 0) jump = static_cast<float>(std::min(1.0, -ms / 620) * std::min(1.0, -ms / 620)) * H_ * 1.2f;
        else if (anim().enabled) squash = static_cast<float>(std::exp(-ms / 110)) + 0.45f * beat_.kick;
        figure(c, p.x + ox, p.y + oy - jump, s.u, s.size, std::min(1.0f, squash), ms < 0 ? std::max(0.0f, 1 + static_cast<float>(ms) / 500) : 1);
    }
    void hops(Canvas& c, float ox, float oy, float vx, float vy, double el) const {
        const int n = std::clamp(static_cast<int>(std::lround(land_ * 1000 / beat::EIGHTH)), 1, 4);
        if (!old_.avatar || !now_.avatar) return;
        const auto a = at(old_, old_.ax, old_.ay, old_.ride ? old_.ride(1e9) : old_.az), b = at(now_, now_.ax, now_.ay, now_.ride ? now_.ride(-1) : now_.az);
        const double ph = std::clamp(el / land_, 0.0, 0.9999) * n;
        const int k = static_cast<int>(ph);
        const float f = static_cast<float>(ph - k);
        auto spot = [&](float s) { return D2D1_POINT_2F{a.x + (b.x + vx - a.x) * s + ox, a.y + (b.y + vy - a.y) * s + oy}; };
        auto size = [&](float s) { return old_.u * old_.size * (1 - s) + now_.u * now_.size * s; };
        for (int j = n - 1; j >= 1; --j) {
            const float s = static_cast<float>(j) / static_cast<float>(n), late = static_cast<float>(ph) - static_cast<float>(j) - 0.35f;
            auto p = spot(s);
            Scene st;
            st.u = size(s) / 4;
            st.ox = p.x;
            st.oy = p.y;
            Box stone;
            stone.x = stone.y = -1.2f;
            stone.w = stone.d = 2.4f;
            stone.h = 0.9f;
            stone.z = -0.9f;
            stone.c = mix(old_.ground, now_.ground, s);
            float rise = std::min(0.0f, static_cast<float>(ph) - static_cast<float>(j) + 1.6f) * 4, sink = late > 0 ? -22 * late * late : 0;
            brick(c, st, stone, 0, 0, rise + sink, stone.h, std::clamp(1 - late, 0.0f, 1.0f));
        }
        const float s = (static_cast<float>(k) + f) / static_cast<float>(n);
        auto p = spot(s);
        float h = size(s);
        figure(c, p.x, p.y - 4 * f * (1 - f) * h * 0.55f, h / 4, 4, 0.8f * std::max(0.0f, 1 - f * 5) - 0.5f * 4 * f * (1 - f), 0);
    }

    void far_bricks(Canvas& c, Color bg, float travel, double) const {
        const Color col = mix(bg, ink_, 0.07);
        for (int i = 0; i < 16; ++i) {
            float deep = 0.25f + 0.5f * noise(i, 2), tm = anim().enabled ? static_cast<float>(mono()) * 0.012f : 0;
            float fx = noise(i, 3) - travel * 0.5f * deep, fy = noise(i, 4) + travel * 0.28f * deep - tm * deep;
            fx -= std::floor(fx);
            fy -= std::floor(fy);
            Scene s;
            s.u = (14 + 34 * deep) * k_;
            s.ox = rect.x + (fx * 1.2f - 0.1f) * W_ - mx_ * 24 * deep;
            s.oy = rect.y + (fy * 1.3f - 0.1f) * H_;
            Box b;
            b.c = col;
            b.h = 0.6f + noise(i, 5);
            brick(c, s, b, 0, 0, 0.5f * beat_.kick * deep, b.h, 1, 0.35f);
        }
    }

    void chrome(Canvas& c, double el) const {
        const int n = static_cast<int>(slides_.size()), hot = static_cast<int>(buttons_.size());
        const float s = 9, gap = 5, w = static_cast<float>(n) * (s + gap) - gap, x = rect.cx() - w / 2, y = rect.b() - 26;
        for (int j = 0; j < n; ++j) c.fill_rect({x + static_cast<float>(j) * (s + gap), y - (j == i_ ? 3 * beat_.kick : 0), s, s}, ink_.with_alpha(j < i_ ? 0.75f : 0.22f));
        float part = 1;
        if (runs()) {
            double left = end_ - 2 * beat::BEAT - song_ms();
            part = static_cast<float>(std::clamp(el * 1000 / std::max(1.0, left + el * 1000), 0.0, 1.0));
        }
        c.fill_rect({x + static_cast<float>(i_) * (s + gap), y - 3 * beat_.kick, s * part, s}, ink_);
        c.text("Stage " + std::to_string(i_ + 1) + " of " + std::to_string(n), face_font(13, 600), {rect.x + 24, rect.y + 20, 200, 24}, ink_.with_alpha(0.75f), HAlign::Left, VAlign::Middle);
        if (has_song())
            c.text(app_.v_wr_snd.get() ? glyph::SOUND : glyph::SOUND_OFF, F().icon, {rect.r() - 86, rect.y + 12, 40, 40}, ink_.with_alpha(hot_ >= 0 && hot_ == hot - 2 ? 1.0f : 0.75f),
                   HAlign::Center, VAlign::Middle);
        c.text(glyph::CLOSE, F().icon, {rect.r() - 46, rect.y + 12, 40, 40}, ink_.with_alpha(hot_ == hot - 1 ? 1.0f : 0.75f), HAlign::Center, VAlign::Middle);
        if (i_ == 0) c.text("Click for the next stage", face_font(13, 600), {rect.r() - 264, rect.b() - 34, 240, 24}, ink_.with_alpha(0.6f * ease_out((el - 4) / 0.6)), HAlign::Right, VAlign::Middle);
    }

    void plate(const std::string& txt, float px, int delay, Color back = SNOW, Color front = INK) {
        px *= k_;
        const float pad = px * 0.42f;
        auto tl = std::make_shared<gfx::TextLayout>();
        auto set = [&] { tl->set(txt, face_font(px, 900), tw_ - 2 * pad, true, HAlign::Left, false); };
        auto widest = [&] {
            float w = 0;
            for (auto& s : split_ws(txt)) w = std::max(w, gfx::measure(s, face_font(px, 900)).w);
            return w;
        };
        set();
        for (int i = 0; i < 24 && px > 15 * k_ && (tl->size().h > px * 3.2f || widest() > tw_ - 2 * pad); ++i) px *= 0.93f, set();
        if (tl->size().h > px * 4.6f) tl->set(txt, face_font(px, 900), tw_ - 2 * pad, false, HAlign::Left, true);
        const float w = std::min(tw_, tl->size().w + 2 * pad), h = tl->size().h + pad * 0.7f, x = tx_, y = ty_, deep = std::max(4.0f, px * 0.14f);
        items_.push_back({delay, [=, this](Canvas& c, float ox, float oy, double t) {
                              const float z = ease_back(t / 0.26), a = std::min(1.0f, static_cast<float>(t / 0.08));
                              D2D1_MATRIX_3X2_F was;
                              c.rt()->GetTransform(&was);
                              c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(0.5f + 0.5f * z, z, {ox + x, oy + y + h / 2}) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
                              const float lift = deep * 0.5f * beat_.clap;
                              c.fill_rect({ox + x + deep, oy + y + deep, w, h}, shade(back, 0.62f).with_alpha(a));
                              c.fill_rect({ox + x - lift, oy + y - lift, w, h}, back.with_alpha(a));
                              c.layout(*tl, ox + x + pad - lift, oy + y + pad * 0.35f - lift, front.with_alpha(a));
                              c.rt()->SetTransform(was);
                          }});
        ty_ += h + deep + 12 * k_;
    }

    void line(const std::string& txt, float px, int delay, int weight = 600, float alpha = 0.95f) {
        auto tl = std::make_shared<gfx::TextLayout>();
        tl->set(txt, face_font(px * k_, weight), tw_, true, HAlign::Left, false);
        const float x = tx_, y = ty_;
        items_.push_back({delay, [=, this](Canvas& c, float ox, float oy, double t) {
                              const float p = ease_out(t / 0.3);
                              c.layout(*tl, ox + x - 22 * (1 - p), oy + y, ink_.with_alpha(alpha * p));
                          }});
        ty_ += tl->size().h + 10 * k_;
    }
    void space(float h) { ty_ += h * k_; }

    void row(const std::string& name, const std::string& value, Color col, int delay, gfx::Image::Ptr pic = nullptr) {
        const float px = 15.5f * k_, s = pic ? 30 * k_ : 15 * k_, h = pic ? 40 * k_ : 31 * k_, x = tx_, y = ty_, w = tw_, vw = gfx::measure(value, face_font(px, 700)).w;
        items_.push_back({delay, [=, this](Canvas& c, float ox, float oy, double t) {
                              const float p = ease_out(t / 0.25), gx = ox + x - 22 * (1 - p), gy = oy + y;
                              if (pic) c.image(*pic, {gx, gy + (h - s) / 2, s, s}, p);
                              else c.fill_rect({gx, gy + (h - s) / 2, s, s}, col.with_alpha(p));
                              c.text(name, face_font(px, 600), {gx + s + 11 * k_, gy, w - s - vw - 24 * k_, h}, ink_.with_alpha(p), HAlign::Left, VAlign::Middle, false, true);
                              c.text(value, face_font(px, 700), {gx + w - vw - 2, gy, vw + 4, h}, ink_.with_alpha(p), HAlign::Right, VAlign::Middle);
                          }});
        ty_ += h;
    }

    void button(float x, float y, const std::string& label, bool main, std::function<void()> fn, std::function<bool()> shown = nullptr) {
        gfx::Font f = face_font(15 * k_, 700);
        const float w = gfx::measure(label, f).w + 40 * k_, h = 42 * k_;
        RectF r{x, y, w, h};
        const int id = static_cast<int>(buttons_.size());
        buttons_.push_back({r, std::move(fn)});
        items_.push_back({0, [=, this](Canvas& c, float ox, float oy, double t) {
                              if (shown && !shown()) return;
                              const float p = ease_out(t / 0.3), push = hot_ == id ? 2.0f : 0.0f;
                              const Color back = main ? SNOW : mix(now_.bg, ink_, 0.16);
                              c.fill_rect(r.moved(ox + 5, oy + 5), shade(back, 0.62f).with_alpha(p));
                              c.fill_rect(r.moved(ox + push, oy + push), back.with_alpha(p));
                              c.text(label, f, r.moved(ox + push, oy + push), (main ? INK : ink_).with_alpha(p), HAlign::Center, VAlign::Middle);
                          }});
    }

    void look(Color bg, Color ground, Color ink = SNOW) {
        now_.bg = bg;
        now_.ground = ground;
        now_.ink = ink;
    }
    Box& add(float x, float y, float z, float w, float d, float h, Color c, double at_ms = -1e9) {
        Box b;
        b.x = x, b.y = y, b.z = z, b.w = w, b.d = d, b.h = h, b.c = c, b.at = at_ms;
        now_.b.push_back(std::move(b));
        return now_.b.back();
    }
    void island(float x, float y, float w, float d) {
        add(x, y, -0.9f, w, d, 0.9f, now_.ground).layer = -1;
        Box& low = add(x + w * 0.12f, y + d * 0.12f, -2.3f, w * 0.76f, d * 0.76f, 1.4f, shade(mix(now_.ground, now_.bg, 0.35), 0.8f));
        low.layer = -2;
    }
    void avatar_at(float x, float y, float size = 4.4f) {
        now_.ax = x;
        now_.ay = y;
        now_.size = size;
    }
    void floor_text(float x, float y, float w, float d, const std::string& s, Color col, double at_ms, float px = 90) {
        Box& b = add(x, y, 0, w, d, 0.04f, mix(now_.ground, SNOW, 0.0), at_ms);
        b.layer = 0;
        b.roof = [s, col, px](Canvas& c, RectF r) { c.text(s, face_font(px, 900), r, col, HAlign::Center, VAlign::Middle); };
    }
    float number(const std::string& s, float x, float y, Color col, double ms) {
        float len = 0;
        for (char ch : s) len += static_cast<float>(std::string_view(glyph_of(ch)[0]).size()) + 1;
        --len;
        float at_y = y + len / 2 - 1;
        int k = 0;
        for (char ch : s) {
            auto g = glyph_of(ch);
            const int cols = static_cast<int>(std::string_view(g[0]).size());
            for (int r = 0; r < 7; ++r)
                for (int q = 0; q < cols; ++q)
                    if (g[r][q] == '#')
                        add(x, at_y - static_cast<float>(q), static_cast<float>(6 - r), 0.55f, 1, 1, col, ms + k * beat::EIGHTH + (6 - r) * 22 + 30 * noise(k * 7 + r, q)).hop = 1;
            at_y -= static_cast<float>(cols) + 1;
            ++k;
        }
        return len;
    }
    RectF right_side() const {
        float x = tx_ + tw_ + W_ * 0.03f;
        return {x, H_ * 0.10f, W_ * 0.96f - x, H_ * 0.80f};
    }

    std::string span_text() const { return num("days") <= 0 ? std::string("since you joined") : num("days") >= 365 ? std::string("in the last year") : "in " + fmt_num(num("days")) + " days"; }
    static std::string robux(int64_t v) { return fmt_num(v) + " Robux"; }
    std::string game_name(const Json& g) const { return g["name"].str().empty() ? std::string("A hidden game") : g["name"].str(); }

    void make_slides() {
        auto on = [this](void (RobloxStory::*fn)()) { slides_.push_back([this, fn] { (this->*fn)(); }); };
        on(&RobloxStory::s_spawn);
        if (num("spent") > 0) on(&RobloxStory::s_spent);
        if (d_["kinds"].size() >= 2) on(&RobloxStory::s_kinds);
        if (!d_["items"].empty()) on(&RobloxStory::s_biggest);
        if (num("wear_n") >= 5 && d_["wear"].size() >= 2) on(&RobloxStory::s_wear);
        if (!d_["games"].empty()) on(&RobloxStory::s_games);
        if (d_["again"]["count"].as_int() >= 3) on(&RobloxStory::s_again);
        if (num("servers") >= 5) on(&RobloxStory::s_servers);
        if (d_["months"].size() == 12 && num("spent") > 0) on(&RobloxStory::s_months);
        if (num("logins") >= 10) on(&RobloxStory::s_hours);
        if (num("logins") >= 10 && d_["calendar"].str().size() == 365) on(&RobloxStory::s_calendar);
        if (d_["devices"].size() >= 2) on(&RobloxStory::s_devices);
        if (d_["badges"]["count"].as_int() > 0) on(&RobloxStory::s_badges);
        if (d_["names"]["year"].as_int() >= 2) on(&RobloxStory::s_names);
        if (d_["names"]["wall"].size() >= 8) on(&RobloxStory::s_wall);
        if (!d_["names"]["past"].empty()) on(&RobloxStory::s_handles);
        if (d_["earned"]["total"].as_int() > 0) on(&RobloxStory::s_earned);
        if (d_["user"]["created"].as_num() > 0) on(&RobloxStory::s_years);
        if (num("warns") + num("bans") + num("game_bans") > 0) on(&RobloxStory::s_rules);
        if (!d_["money"].empty()) on(&RobloxStory::s_private);
        on(&RobloxStory::s_card);
    }

    void make_demo() {
        for (auto fn : {&RobloxStory::s_spawn, &RobloxStory::s_spent, &RobloxStory::s_kinds, &RobloxStory::s_games, &RobloxStory::s_months, &RobloxStory::s_years})
            slides_.push_back([this, fn] { (this->*fn)(); });
    }

    void tree(float x, float y, Color leaf, double ms) {
        add(x + 0.5f, y + 0.5f, 0, 1, 1, 2, Color::hex("#8a5a35"), ms);
        add(x - 0.25f, y - 0.25f, 2, 2.5f, 2.5f, 1.5f, leaf, ms + beat::EIGHTH).hop = 0.6f;
        add(x + 0.25f, y + 0.25f, 3.5f, 1.5f, 1.5f, 1.2f, leaf, ms + 2 * beat::EIGHTH).hop = 0.8f;
    }

    void s_spawn() {
        look(SKY, Color::hex("#7ed35c"));
        const double T = beat::EIGHTH;
        for (int i = 0; i < 6; ++i)
            for (int j = 0; j < 6; ++j) {
                double ms = -T * 6 + (i + j) * T / 2;
                add(static_cast<float>(i) * 2 - 6, static_cast<float>(j) * 2 - 6, -0.9f, 2, 2, 0.9f, shade(now_.ground, (i + j) % 2 ? 0.95f : 1.0f), ms).layer = 0;
                if (i > 0 && j > 0 && i < 5 && j < 5) add(static_cast<float>(i) * 2 - 6, static_cast<float>(j) * 2 - 6, -2.4f, 2, 2, 1.5f, Color::hex("#9a6a43"), ms - T / 2).layer = -1;
            }
        Box& pad = add(-1, -1, 0, 4, 4, 0.35f, RED, -T);
        pad.layer = 0;
        pad.roof = [](Canvas& c, RectF r) {
            c.fill_rect(r.inset(50), SNOW);
            c.fill_rect(r.inset(110), RED);
        };
        tree(-5, 2, Color::hex("#2fa84f"), T);
        tree(2.2f, -5.4f, Color::hex("#3fbf60"), 2 * T);
        add(-5, -4.5f, 0, 0.6f, 0.6f, 2, INK, 3 * T);
        add(-5, 0.4f, 0, 0.6f, 0.6f, 2, INK, 3 * T);
        Box& sign = add(-5.1f, -5.2f, 2, 0.8f, 7, 2.6f, SNOW, 4 * T);
        std::string year = local_time_str("%Y", d_["until"].as_num());
        sign.face = [year](Canvas& c, RectF r) { c.text(year, face_font(190, 900), r, RED, HAlign::Center, VAlign::Middle); };
        sign.hop = 0.5f;
        avatar_at(1, 1, 4.6f);
        now_.az = 0.35f;
        line("Welcome back,", 22, 0);
        std::string who = d_["user"]["display"].str().empty() ? d_["user"]["name"].str() : d_["user"]["display"].str();
        plate(who.empty() ? "player" : who, 46, 230);
        space(6);
        line("Here's your year on Roblox, one stage at a time.", 19, 920);
        line(num("days") <= 0 ? "Everything up to " + local_time_str("%d %b %Y", d_["until"].as_num())
                              : local_time_str("%d %b %Y", d_["since"].as_num()) + " to " + local_time_str("%d %b %Y", d_["until"].as_num()),
             14, 1380, 400, 0.85f);
        fit(now_, right_side());
    }

    void big_number(int64_t v, Color col) {
        std::string s = fmt_num(v);
        float len = number(s, 0, 0, col, 0);
        island(-2.5f, -len / 2 - 2, 6, len + 8.5f);
        avatar_at(0.5f, len / 2 + 3.6f, 5.4f);
        fit(now_, {W_ * 0.10f, H_ * 0.12f, W_ * 0.84f, H_ * 0.78f}, 34 * k_);
    }

    void s_spent() {
        look(GREEN_, Color::hex("#0c8a4f"));
        line("You spent", 24, 0);
        ty_ += 2;
        plate("Robux", 44, 920);
        int64_t n = std::max<int64_t>(1, num("count"));
        line("In " + fmt_num(n) + many(n, " purchase ", " purchases ") + span_text() + ".", 18, 1380);
        if (n > 1) line("That's about " + fmt_num(num("spent") / n) + " each time.", 18, 1840);
        if (num("all_spent") > num("spent")) line(robux(num("all_spent")) + " since you joined.", 15, 2300, 400, 0.9f);
        big_number(num("spent"), SNOW);
    }

    void s_kinds() {
        look(CREAM, Color::hex("#ddd3c0"), INK);
        const Json& k = d_["kinds"];
        static const Color COLS[] = {RED, SKY, YELLOW, GREEN_, PURPLE};
        const double top = std::max(1.0, k[size_t(0)][1].as_num()), all = std::max(1.0, static_cast<double>(num("spent")));
        const int n = static_cast<int>(std::min<size_t>(5, k.size()));
        line("Most of it went on", 22, 0);
        static const std::pair<const char*, const char*> SAY[] = {{"Avatar", "your avatar"}, {"Game passes", "game passes"}, {"Inside games", "stuff in games"}, {"Private servers", "private servers"}, {"Fees and the rest", "fees and the rest"}};
        std::string best = k[size_t(0)][0].str();
        for (auto& [a, b] : SAY)
            if (best == a) best = b;
        plate(best, 40, 230);
        space(8);
        const float len = static_cast<float>(n) * 3.4f;
        for (int i = 0; i < n; ++i) {
            const double v = k[static_cast<size_t>(i)][1].as_num();
            Box& b = add(-1.2f, len / 2 - static_cast<float>(i + 1) * 3.4f + 0.5f, 0, 2.4f, 2.4f, std::max(0.25f, static_cast<float>(11 * v / top)), COLS[i], i * 2 * beat::EIGHTH);
            b.grow = true;
            b.hop = 0.8f;
            double pc = v / all * 100;
            row(k[static_cast<size_t>(i)][0].str(), pc < 1 ? "under 1%" : fmt_f(pc, 0) + "%", COLS[i], static_cast<int>(i * 2 * beat::EIGHTH));
        }
        island(-2.6f, -len / 2 - 1, 5.2f, len + 6);
        avatar_at(0, len / 2 + 2.6f, 4.4f);
        fit(now_, right_side());
    }

    void s_biggest() {
        look(RED, Color::hex("#c4272c"));
        const Json& it = d_["items"][size_t(0)];
        auto pic = picture("i:0");
        line("Your biggest purchase", 22, 0);
        plate(it["name"].str().empty() ? "Something nice" : it["name"].str(), 38, 230);
        line(robux(it["price"].as_int()), 25, 920, 700);
        line("on " + day_text(local_time_str("%Y-%m-%d", it["when"].as_num())), 16, 920);
        if (d_["items"].size() > 1) {
            space(14);
            for (size_t i = 1; i < d_["items"].size() && i < 4; ++i)
                row(d_["items"][i]["name"].str(), fmt_num(d_["items"][i]["price"].as_int()), SNOW, 1380 + static_cast<int>(i) * 230, picture("i:" + std::to_string(i)));
        }
        add(-3, -3, 0, 6, 6, 0.8f, SNOW, 0);
        add(-2.4f, -2.4f, 0.8f, 4.8f, 4.8f, 0.7f, YELLOW, beat::EIGHTH);
        Box& show = add(-0.6f, -3, 1.5f, 1.2f, 6, 6, SNOW, 2 * beat::EIGHTH);
        show.hop = 1.2f;
        show.face = [pic](Canvas& c, RectF r) {
            if (pic) c.image(*pic, r.inset(30));
            else c.text("?", face_font(380, 900), r, RED, HAlign::Center, VAlign::Middle);
        };
        for (int i = 0; i < 26; ++i) {
            float a = noise(i, 6) * 6.283f, r = 4 + 2.6f * noise(i, 7), s = 0.35f + 0.4f * noise(i, 8);
            static const Color CC[] = {SNOW, YELLOW, SKY, INK};
            add(std::cos(a) * r, std::sin(a) * r, 0, s, s, s, CC[i % 4], 3 * beat::EIGHTH + i * 40).hop = 1.5f;
        }
        island(-7, -7, 14, 14);
        avatar_at(1.2f, 5.4f, 4.6f);
        fit(now_, right_side());
    }

    void s_games() {
        look(PURPLE, Color::hex("#5433c4"));
        const Json& g = d_["games"];
        const int n = static_cast<int>(std::min<size_t>(5, g.size()));
        line("Your Robux liked it best in", 21, 0);
        plate(game_name(g[size_t(0)]), 36, 230);
        line(robux(g[size_t(0)]["robux"].as_int()), 23, 920, 700);
        space(8);
        static const Color COLS[] = {RED, SKY, YELLOW, GREEN_, PINK};
        const float s = 3.2f, len = s * static_cast<float>(n), rise = 1.7f;
        const double T = beat::EIGHTH;
        for (int i = n - 1; i >= 0; --i) {
            const Json& x = g[static_cast<size_t>(i)];
            auto pic = picture("g:" + std::to_string(x["id"].as_int()));
            const int place = n - 1 - i;
            Box& b = add(-s / 2, len / 2 - static_cast<float>(place + 1) * s, 0, s, s - 0.06f, 3.2f + rise * static_cast<float>(place), COLS[i], place * T);
            b.grow = true;
            b.face = [pic, i](Canvas& c, RectF r) {
                RectF q{r.w * 0.12f, r.w * 0.12f, r.w * 0.76f, r.w * 0.76f};
                if (pic) c.image(*pic, q);
                else c.text(std::to_string(i + 1), face_font(170, 900), q, SNOW, HAlign::Center, VAlign::Middle);
            };
        }
        for (int i = 1; i < n; ++i) {
            const Json& x = g[static_cast<size_t>(i)];
            row(game_name(x), fmt_num(x["robux"].as_int()), COLS[i], 1150 + i * 230, picture("g:" + std::to_string(x["id"].as_int())));
        }
        if (num("game_count") > n) {
            space(8);
            line("You spent something in " + fmt_num(num("game_count")) + " different games.", 15, 2530, 400, 0.9f);
        }
        island(-3, -len / 2 - 1.5f, 8, len + 3);
        const float high = 3.2f + rise * static_cast<float>(n - 1);
        now_.ride = [=](double ms) { return high * std::max(0.0f, ease_back((ms - (n - 1) * T) / 320) * (ms > (n - 1) * T ? 1.0f : 0.0f)); };
        avatar_at(0, -len / 2 + s / 2, 4.2f);
        now_.az = high;
        fit(now_, right_side());
    }

    void s_servers() {
        look(TEAL, Color::hex("#8ed67a"));
        const int64_t v = num("servers");
        const int houses = static_cast<int>(std::min<int64_t>(v, 144)), cols = std::max(3, static_cast<int>(std::ceil(std::sqrt(houses))));
        line("You like it private", 22, 0);
        plate(fmt_num(v) + " private servers", 38, 230);
        line("That's how many times you got one, renewals included.", 17, 920);
        line(houses == v ? "Every house is one of them." : "Every house is about " + fmt_f(static_cast<double>(v) / houses, 1) + " of them.", 15, 1380, 400, 0.9f);
        if (num("free") > 0 && num("wear_n") < 5) line("You also picked up " + fmt_num(num("free")) + many(num("free"), " free thing", " free things") + " for your avatar.", 15, 1840, 400, 0.9f);
        const float g = 1.9f, half = g * static_cast<float>(cols) / 2;
        static const Color ROOF[] = {RED, RED, ORANGE, SKY};
        for (int i = 0; i < houses; ++i) {
            const float x = static_cast<float>(i / cols) * g - half + 0.3f, y = static_cast<float>(i % cols) * g - half + 0.3f, h = 0.8f + 0.5f * noise(i, 9);
            const double ms = (i / cols + i % cols) * beat::STEP;
            Box& b = add(x, y, 0, 1.2f, 1.2f, h, SNOW, ms);
            b.hop = 0.5f;
            b.face = [](Canvas& c, RectF r) { c.fill_rect({44, r.h - 52, 32, 52}, Color::hex("#5b4636")); };
            Box& roof = add(x - 0.1f, y - 0.1f, h, 1.4f, 1.4f, 0.4f, ROOF[static_cast<int>(noise(i, 10) * 3.99f)], ms + beat::STEP);
            roof.hop = 0.5f;
        }
        island(-half - 0.8f, -half - 0.8f, 2 * half + 5, 2 * half + 1.6f);
        avatar_at(half + 2.2f, 0, 4.4f);
        fit(now_, right_side());
    }

    void s_months() {
        look(ORANGE, Color::hex("#d96a14"));
        const Json& m = d_["months"];
        size_t best = 0;
        for (size_t i = 1; i < 12; ++i)
            if (m[i][1].as_num() > m[best][1].as_num()) best = i;
        const double top = std::max(1.0, m[best][1].as_num());
        line("Your wallet won't forget", 22, 0);
        plate(month_name(m[best][0].str()), 46, 230);
        line(robux(m[best][1].as_int()) + " in one month", 22, 920, 700);
        if (d_["big_day"].is_object()) {
            space(6);
            const Json& b = d_["big_day"];
            line("The biggest day was " + day_text(b["day"].str()) + ": " + robux(b["robux"].as_int()) + ".", 16, 1380);
        }
        const float g = 2.1f, len = 12 * g;
        for (int i = 0; i < 12; ++i) {
            const float y = len / 2 - static_cast<float>(i + 1) * g;
            Box& b = add(-0.8f, y + 0.2f, 0, 1.7f, 1.7f, std::max(0.12f, static_cast<float>(12 * m[static_cast<size_t>(i)][1].as_num() / top)), static_cast<size_t>(i) == best ? RED : SNOW, i * beat::STEP * 1.0);
            b.grow = true;
            b.hop = 0.8f;
            floor_text(1.2f, y, 1.5f, g, wrapped::month_abbr(m[static_cast<size_t>(i)][0].str()), SNOW, i * beat::STEP, 78);
        }
        island(-2, -len / 2 - 1, 5.6f, len + 6);
        avatar_at(0.3f, len / 2 + 2.6f, 4.6f);
        fit(now_, right_side());
    }

    void s_hours() {
        look(NIGHT, Color::hex("#2a3270"));
        const Json& h = d_["hours"];
        size_t best = 0;
        for (size_t i = 1; i < 24; ++i)
            if (h[i].as_num() > h[best].as_num()) best = i;
        const double top = std::max(1.0, h[best].as_num());
        const int64_t days = num("login_days");
        line("You signed in on", 22, 0);
        plate(fmt_num(days) + many(days, " day", " days"), 46, 230);
        line(days >= 360 ? "Out of 365. Roblox missed you on the others." : "Out of 365.", 18, 920);
        space(6);
        line("Most often around " + two(static_cast<int>(best)) + ":00.", 18, 1380);
        line("The clock shows when: midnight at the top, every block is an hour.", 14, 1840, 400, 0.8f);
        const float R = 7.2f;
        for (int i = 0; i < 24; ++i) {
            const float a = static_cast<float>(i) / 24 * 6.2831853f, up = std::cos(a), right = std::sin(a);
            const float x = (right - up) * R * 0.7071f, y = (-right - up) * R * 0.7071f;
            const bool dark = i < 6 || i >= 22;
            Box& b = add(x - 0.75f, y - 0.75f, 0, 1.5f, 1.5f, std::max(0.12f, static_cast<float>(8 * h[static_cast<size_t>(i)].as_num() / top)),
                         static_cast<size_t>(i) == best ? RED : dark ? Color::hex("#8f9be8") : YELLOW, i * beat::STEP);
            b.grow = true;
            b.hop = 0.8f;
            if (i % 6 == 0) floor_text(x * 1.27f - 1.1f, y * 1.27f - 1.1f, 2.2f, 2.2f, two(i), SNOW, 0, 120);
        }
        island(-R - 3, -R - 3, 2 * R + 6, 2 * R + 6);
        avatar_at(0, 0, 4.6f);
        fit(now_, right_side());
    }

    void s_badges() {
        look(Color::hex("#1f6feb"), Color::hex("#1756bd"));
        const Json& b = d_["badges"];
        const int64_t n = b["count"].as_int(), games = b["games"].as_int();
        line("You collected", 22, 0);
        plate(fmt_num(n) + many(n, " badge", " badges"), 44, 230);
        line("In " + fmt_num(games) + many(games, " game", " games") + (b["streak"].as_int() > 2 ? ", on " + fmt_num(b["streak"].as_int()) + " days in a row at best." : "."), 18, 920);
        if (!b["top"].str().empty()) line("Most of them in " + b["top"].str() + ".", 16, 1380);
        if (!b["rare"].str().empty()) line("The rarest: " + b["rare"].str() + ". Only " + fmt_f(b["rate"].as_num(), b["rate"].as_num() < 1 ? 2 : 0) + "% have it.", 16, 1840);
        const int coins = static_cast<int>(std::min<int64_t>(n, 90));
        for (int i = 0; i < coins; ++i) {
            const int pile = i % 9, k = i / 9;
            Box& c = add(static_cast<float>(pile / 3) * 3 - 4.2f, static_cast<float>(pile % 3) * 3 - 4.2f, static_cast<float>(k) * 0.7f, 2.2f, 2.2f, 0.6f, k % 2 ? ORANGE : YELLOW, i * beat::STEP / 2);
            c.hop = 0.6f + 0.1f * static_cast<float>(k);
            c.roof = [](Canvas& cv, RectF r) { cv.fill_rect(r.inset(60), SNOW.with_alpha(0.8f)); };
        }
        island(-5.4f, -5.4f, 14, 10.8f);
        avatar_at(6.2f, 0, 4.6f);
        fit(now_, right_side());
    }

    void s_names() {
        look(PINK, Color::hex("#d13c70"));
        const Json& nm = d_["names"];
        const int64_t n = nm["year"].as_int();
        line("You couldn't decide, so you used", 21, 0);
        plate(fmt_num(n) + " display names", 40, 230);
        line("All of them in the last year." + (nm["all"].as_int() > n ? " It's " + fmt_num(nm["all"].as_int()) + " since the beginning." : std::string()), 18, 920);
        if (int64_t h = nm["handles"].as_int(); h > 0 && nm["past"].empty()) line("And you changed your username " + (h == 1 ? std::string("once") : fmt_num(h) + " times") + ".", 18, 1380);
        const int k = static_cast<int>(nm["list"].size());
        static const Color COLS[] = {SNOW, YELLOW, SKY, SNOW, GREEN_, ORANGE};
        for (int i = 0; i < k; ++i) {
            const std::string s = nm["list"][static_cast<size_t>(k - 1 - i)].str();
            const float off = (noise(i, 12) - 0.5f) * 1.4f;
            const Color col = COLS[i % 6];
            Box& b = add(-1, -5 + off, static_cast<float>(i) * 1.75f, 2, 10, 1.7f, col, i * 2 * beat::EIGHTH);
            b.hop = 0.25f * static_cast<float>(i + 1);
            b.layer = 1 + i;
            const bool light = i % 3 != 2 && i % 6 != 4;
            b.face = [s, light](Canvas& c, RectF r) {
                float px = std::min(112.0f, 112 * (r.w - 70) / std::max(1.0f, gfx::measure(s, face_font(112, 900)).w));
                c.text(s, face_font(std::max(40.0f, px), 900), r.inset(24, 0, 24, 0), light ? INK : SNOW, HAlign::Center, VAlign::Middle, false, true);
            };
        }
        island(-3, -7, 6.4f, 18);
        avatar_at(0.2f, 8.4f, 4.6f);
        fit(now_, right_side());
    }

    void s_earned() {
        look(YELLOW, Color::hex("#e8a50e"), INK);
        const Json& e = d_["earned"];
        line("But you also earned", 24, 0);
        plate("Robux", 44, 920, INK, SNOW);
        const int64_t g = e["groups"].as_int(), s = e["sales"].as_int(), all = e["total"].as_int();
        if (g > 0) line(fmt_num(g) + " from groups" + (e["group"].str().empty() ? std::string() : ", most of it from " + e["group"].str()), 18, 1380);
        if (s > 0) line(fmt_num(s) + " from things you sold" + (num("uploads") > 1 ? ", and you uploaded " + fmt_num(num("uploads")) + " new ones" : std::string()), 18, 1610);
        if (num("spent") > 0) line(all >= num("spent") ? "More than you spent. Nice." : "That covers " + fmt_f(std::max(1.0, 100.0 * static_cast<double>(all) / static_cast<double>(num("spent"))), 0) + "% of what you spent.", 16, 2070);
        big_number(all, SNOW);
    }

    void s_years() {
        look(Color::hex("#58b9ff"), Color::hex("#eef6ff"), INK);
        const double from = d_["user"]["created"].as_num(), until = d_["until"].as_num(), y = (until - from) / (365.25 * 86400);
        const int first = local_tm(from).tm_year + 1900, n = std::clamp(local_tm(until).tm_year + 1900 - first + 1, 1, 24);
        line("You've been around for", 22, 0);
        plate(y < 1 ? fmt_num(static_cast<int64_t>((until - from) / 86400)) + " days" : fmt_f(y, 1) + " years", 46, 230);
        line("Your account is from " + day_text(local_time_str("%Y-%m-%d", from)) + " " + std::to_string(first) + ".", 18, 920);
        if (const Json& f = d_["first_buy"]; f.is_object())
            line("The first thing you paid for was " + f["name"].str() + ", for " + robux(f["price"].as_int()) + " in " + local_time_str("%Y", f["when"].as_num()) + ".", 16, 1380);
        line("Every floor is a year.", 15, 1840, 400, 0.85f);
        const float h = 1.35f;
        const double T = n > 12 ? beat::STEP : beat::EIGHTH;
        for (int i = 0; i < n; ++i) {
            const std::string label = std::to_string(first + i);
            const bool last = i == n - 1;
            Box& b = add(-2.3f, -2.3f, static_cast<float>(i) * h, 4.6f, 4.6f, h, last ? RED : i % 2 ? Color::hex("#cfe0f2") : SNOW, i * T);
            b.grow = true;
            b.face = [label, last](Canvas& c, RectF r) { c.text(label, face_font(96, 900), r, last ? SNOW : INK, HAlign::Center, VAlign::Middle); };
        }
        now_.ride = [=](double ms) {
            float z = 0;
            for (int i = 0; i < n; ++i)
                if (ms > i * T) z += h * ease_back((ms - i * T) / 320);
            return z;
        };
        now_.az = static_cast<float>(n) * h;
        island(-5, -5, 10, 10);
        avatar_at(0, 0, 4);
        fit(now_, right_side());
    }

    void s_wear() {
        look(Color::hex("#2e7fe0"), Color::hex("#2467bd"));
        const Json& w = d_["wear"];
        static const Color COLS[] = {SNOW, RED, YELLOW, PINK, GREEN_, ORANGE};
        const int n = static_cast<int>(std::min<size_t>(6, w.size()));
        line("Your wardrobe grew by", 22, 0);
        plate(fmt_num(num("wear_n")) + " things", 42, 230);
        space(8);
        const int64_t top = std::max<int64_t>(1, w[size_t(0)][1].as_int()), each = (top + 21) / 22;
        const float g = 3, len = static_cast<float>(n) * g;
        for (int i = 0; i < n; ++i) {
            const int64_t v = w[static_cast<size_t>(i)][1].as_int();
            const int tall = static_cast<int>((v + each - 1) / each);
            for (int j = 0; j < tall; ++j) {
                const float off = 0.18f * (noise(i * 40 + j, 15) - 0.5f);
                add(-1.1f, len / 2 - static_cast<float>(i + 1) * g + 0.4f + off, static_cast<float>(j) * 0.5f, 2.2f, 2.2f, 0.46f, j % 2 ? shade(COLS[i], 0.86f) : COLS[i],
                    i * beat::EIGHTH + j * 40).hop = 0.035f * static_cast<float>(j + 1);
                now_.b.back().layer = 1 + (n - i) * 100 + j;
            }
            row(w[static_cast<size_t>(i)][0].str(), fmt_num(v), COLS[i], 690 + i * 230);
        }
        space(6);
        if (num("free") > 0) line(fmt_num(num("free")) + " of them cost nothing.", 15, 2300, 400, 0.9f);
        island(-2.6f, -len / 2 - 1, 5.2f, len + 6);
        avatar_at(0, len / 2 + 2.6f, 4.4f);
        fit(now_, right_side());
    }

    void s_again() {
        look(YELLOW, Color::hex("#e8a50e"), INK);
        const Json& a = d_["again"];
        const int64_t n = a["count"].as_int();
        line("You just couldn't stop buying", 21, 0);
        plate(a["name"].str(), 36, 230, INK, SNOW);
        line(fmt_num(n) + " times, for " + robux(a["robux"].as_int()) + ".", 20, 920, 700);
        const int show = static_cast<int>(std::min<int64_t>(n, 48)), high = show > 20 ? 6 : 4, cols = (show + high - 1) / high;
        const float s = 2.4f, len = s * static_cast<float>(cols);
        static const Color COLS[] = {RED, SNOW, SKY, PURPLE};
        for (int i = 0; i < show; ++i) {
            const int col = i / high, k = i % high;
            Box& b = add(-1.1f, len / 2 - static_cast<float>(col + 1) * s + 0.1f, static_cast<float>(k) * 2.2f, 2.2f, 2.2f, 2.15f, COLS[(col + k) % 4], i * beat::STEP);
            b.hop = 0.3f * static_cast<float>(k + 1);
            const bool light = (col + k) % 4 == 1;
            b.face = [i, light](Canvas& c, RectF r) { c.text(std::to_string(i + 1), face_font(i < 9 ? 130.0f : 108.0f, 900), r, light ? INK : SNOW, HAlign::Center, VAlign::Middle); };
        }
        island(-2.6f, -len / 2 - 1.4f, 5.2f, len + 6.4f);
        avatar_at(0, len / 2 + 2.6f, 4.4f);
        fit(now_, right_side());
    }

    void s_calendar() {
        look(Color::hex("#157a56"), Color::hex("#0f5d41"));
        const std::string cal = d_["calendar"].str();
        const int64_t streak = num("streak");
        line("Your longest streak", 22, 0);
        plate(fmt_num(streak) + many(streak, " day", " days") + " in a row", 40, 230);
        line("Roblox saw you every single one of them.", 18, 920);
        line("Every brick is a day of the year. The gold ones are the streak, the flat dark ones are the days without you.", 15, 1380, 400, 0.85f);
        size_t from = 0, run = 0;
        for (size_t i = 0; i < cal.size(); ++i) {
            run = cal[i] > '0' ? run + 1 : 0;
            if (static_cast<int64_t>(run) == streak) {
                from = i + 1 - run;
                break;
            }
        }
        const float len = 27;
        for (int i = 0; i < 365; ++i) {
            const bool v = cal[static_cast<size_t>(i)] > '0', gold = static_cast<size_t>(i) >= from && i < static_cast<int>(from) + static_cast<int>(streak);
            const int week = i / 7, strip = week / 27;
            Box& b = add(static_cast<float>(i % 7 + strip * 9) - 8, len / 2 - static_cast<float>(week % 27 + 1), 0, 0.86f, 0.86f, gold ? 1.6f : v ? 0.7f : 0.1f,
                         gold ? YELLOW : v ? SNOW : Color::hex("#0a4530"), week * 46 + i % 7 * 20);
            b.grow = true;
            b.hop = v ? 0.9f : 0.0f;
        }
        island(-9, -len / 2 - 1, 18, len + 7);
        avatar_at(0, len / 2 + 3, 6);
        fit(now_, right_side());
    }

    void s_devices() {
        look(Color::hex("#5b6b86"), Color::hex("#46536a"));
        const Json& d = d_["devices"];
        const int n = static_cast<int>(std::min<size_t>(6, d.size()));
        static const Color COLS[] = {SKY, RED, YELLOW, GREEN_, PINK, ORANGE};
        line("You opened Roblox on", 22, 0);
        plate(fmt_num(static_cast<int64_t>(d.size())) + " devices and apps", 36, 230);
        space(8);
        float len = 0;
        std::vector<float> wide;
        for (int i = 0; i < n; ++i) {
            const std::string t = lower(d[static_cast<size_t>(i)][0].str());
            wide.push_back(contains(t, "phone") ? 1.7f : contains(t, "tablet") || contains(t, "ipad") || t == "android" ? 2.8f : 4.4f);
            len += wide.back() + 1;
        }
        float at_y = len / 2;
        for (int i = 0; i < n; ++i) {
            const float w = wide[static_cast<size_t>(i)], h = w < 2 ? 3.1f : w < 3 ? 3.5f : 2.8f;
            const bool desk = w > 4;
            const double ms = i * 2 * beat::EIGHTH;
            at_y -= w + 1;
            if (desk) {
                add(-0.9f, at_y + w / 2 - 0.3f, 0, 1.8f, 1.6f, 0.2f, INK, ms).layer = 0;
                add(-0.25f, at_y + w / 2 + 0.2f, 0.2f, 0.4f, 0.6f, 0.9f, INK, ms).layer = 0;
            }
            Box& b = add(-0.2f, at_y + 0.5f, desk ? 1.1f : 0.0f, 0.45f, w, h, INK, ms + beat::STEP);
            b.hop = 1;
            b.face = [col = COLS[i], desk](Canvas& c, RectF r) {
                c.fill_rect(desk ? r.inset(18) : r.inset(14, 34, 14, 34), col);
                const float s = std::min(r.w, r.h) * 0.2f;
                for (int q = 0; q < 10; ++q) {
                    const float f = static_cast<float>(q) / 10;
                    c.fill_rect({r.cx() - s * 0.7f + f * s * 1.6f, r.cy() - s * (1 - f), s * 0.17f, 2 * s * (1 - f)}, SNOW);
                }
            };
            row(d[static_cast<size_t>(i)][0].str(), "since " + local_time_str("%Y", d[static_cast<size_t>(i)][1].as_num()), COLS[i], 690 + i * 230);
        }
        island(-2.2f, -len / 2 - 0.8f, 5, len + 6);
        avatar_at(0.2f, len / 2 + 2.8f, 4.4f);
        fit(now_, right_side());
    }

    void s_wall() {
        look(Color::hex("#7a3df0"), Color::hex("#6230c4"));
        const Json& w = d_["names"]["wall"];
        const int all = static_cast<int>(w.size()), show = std::min(all, 20), rows = (show + 1) / 2;
        line("The wall of", 22, 0);
        plate("names you left behind", 36, 230);
        line("Display names you used to go by, the newest at the top.", 17, 920);
        if (all > show) line(all >= 100 ? "There are many more." : "And " + fmt_num(all - show) + " more.", 17, 1380);
        std::vector<std::string> names;
        for (int i = 0; i < show; ++i) names.push_back(w[static_cast<size_t>(i)].str());
        const float len = 14;
        static const Color COLS[] = {SNOW, YELLOW, PINK, SKY};
        for (int r = 0; r < rows; ++r) {
            const int top = (rows - 1 - r) * 2;
            Box& b = add(-0.6f, -len / 2, static_cast<float>(r) * 1.15f, 1.2f, len, 1.12f, r % 2 ? Color::hex("#2c1466") : Color::hex("#331978"), r * beat::EIGHTH);
            b.hop = 0.1f * static_cast<float>(r + 1);
            b.face = [names, top, show](Canvas& c, RectF rr) {
                for (int i = top; i < top + 2 && i < show; ++i) {
                    const std::string& s = names[static_cast<size_t>(i)];
                    const float half = rr.w / 2, px = std::clamp(74 * (half - 60) / std::max(1.0f, gfx::measure(s, face_font(74, 900)).w), 36.0f, 74.0f);
                    c.text(s, face_font(px, 900), {half * static_cast<float>(i - top) + 30, 0, half - 50, rr.h}, COLS[(i + i / 2) % 4], HAlign::Left, VAlign::Middle, false, true);
                }
            };
        }
        add(-0.8f, -len / 2 - 0.2f, static_cast<float>(rows) * 1.15f, 1.6f, len + 0.4f, 0.4f, YELLOW, rows * beat::EIGHTH).hop = 0.1f * static_cast<float>(rows + 1);
        island(-2.4f, -len / 2 - 1, 6.4f, len + 7);
        avatar_at(0.6f, len / 2 + 3.2f, 4);
        fit(now_, right_side());
    }

    void s_handles() {
        look(Color::hex("#12706a"), Color::hex("#0d5a55"));
        const Json& past = d_["names"]["past"];
        const int64_t n = static_cast<int64_t>(past.size()), now = d_["names"]["handles"].as_int();
        const std::string me = d_["user"]["name"].str();
        line("Your username has changed", 22, 0);
        plate(n == 1 ? "once" : fmt_num(n) + " times", 44, 230);
        if (now > 0) line(now == n ? "All of it in the last year." : fmt_num(now) + " of those in the last year.", 18, 920);
        std::vector<std::string> names;
        for (size_t i = 0; i < past.size() && names.size() < 6; ++i)
            if (std::string s = past[i].str(); s != me && std::find(names.begin(), names.end(), s) == names.end()) names.insert(names.begin(), s);
        if (!me.empty()) {
            if (!names.empty()) line("It was @" + names.back() + " before it became @" + me + ".", 18, 1380);
            names.push_back(me);
        }
        const int k = static_cast<int>(names.size());
        static const Color COLS[] = {SKY, YELLOW, PINK, SNOW, ORANGE, GREEN_};
        const float len = 11;
        for (int i = 0; i < k; ++i) {
            const bool last = i == k - 1, light = !last && (i % 6 == 1 || i % 6 == 3);
            Box& b = add(static_cast<float>(k - 1 - i) * 1.5f, -len / 2, 0, 1.45f, len, 1.9f * static_cast<float>(i + 1), last ? RED : COLS[i % 6], i * 2 * beat::EIGHTH);
            b.grow = true;
            b.hop = 0.2f;
            b.face = [s = "@" + names[static_cast<size_t>(i)], light](Canvas& c, RectF r) {
                const float px = std::clamp(112 * (r.w - 80) / std::max(1.0f, gfx::measure(s, face_font(112, 900)).w), 40.0f, 112.0f);
                c.text(s, face_font(px, 900), {r.x + 30, r.y, r.w - 60, 185}, light ? INK : SNOW, HAlign::Center, VAlign::Middle, false, true);
            };
        }
        const float deep = static_cast<float>(k) * 1.5f;
        island(-1, -len / 2 - 1, deep + 2, len + 6);
        avatar_at(deep - 1.5f, len / 2 + 2.6f, 4.4f);
        fit(now_, right_side());
    }

    void s_rules() {
        look(Color::hex("#8d2230"), Color::hex("#6e1824"));
        const int64_t w = num("warns"), b = num("bans"), g = num("game_bans");
        const bool jail = b + g > 0;
        line("You weren't always an angel", 22, 0);
        plate(b > 0 ? "Banned " + (b == 1 ? std::string("once") : fmt_num(b) + " times") : g > 0 ? "Thrown out" : fmt_num(w) + many(w, " warning", " warnings"), 42, 230);
        if (b > 0 && d_["ban_days"].as_num() >= 0.5) {
            const int64_t days = std::max<int64_t>(1, std::llround(d_["ban_days"].as_num()));
            line("The longest one took " + fmt_num(days) + many(days, " day.", " days."), 18, 920);
        }
        space(4);
        if (w > 0 && jail) row("Warnings", fmt_num(w), YELLOW, 1150);
        if (g > 0) row("Banned from a game", g == 1 ? "once" : fmt_num(g) + " times", SNOW, 1380);
        if (const Json& from = d_["banned_from"]; !from.empty()) {
            std::string s;
            for (size_t i = 0; i < from.size() && i < 3; ++i) s += (i ? ", " : "") + from[i].str();
            space(6);
            line("Shown the door by: " + s + (from.size() > 3 ? " and more" : "") + ".", 16, 1610);
        }
        if (const int64_t aw = num("all_warns"), ab = num("all_bans"); aw + ab > w + b) {
            space(4);
            line("Since you joined: " + fmt_num(aw) + many(aw, " warning", " warnings") + " and " + fmt_num(ab) + many(ab, " ban.", " bans."), 15, 2070, 400, 0.9f);
        }
        if (jail) {
            const Color iron = Color::hex("#c9ced8");
            const float R = 3, high = 6.2f;
            for (int i = 0; i <= 3; ++i) {
                const float q = -R + static_cast<float>(i) * (2 * R / 3);
                for (float e : {-R, R}) {
                    add(e - 0.14f, q - 0.14f, 0, 0.28f, 0.28f, high, iron, i * beat::STEP).grow = true;
                    if (i > 0 && i < 3) add(q - 0.14f, e - 0.14f, 0, 0.28f, 0.28f, high, iron, i * beat::STEP).grow = true;
                }
            }
            for (float e : {-R, R}) {
                add(e - 0.25f, -R - 0.25f, high, 0.5f, 2 * R + 0.5f, 0.5f, shade(iron, 0.8f), 3 * beat::EIGHTH).layer = e > 0 ? 2 : 1;
                add(-R - 0.25f, e - 0.25f, high, 2 * R + 0.5f, 0.5f, 0.5f, shade(iron, 0.8f), 3 * beat::EIGHTH).layer = e > 0 ? 2 : 1;
            }
        }
        const int signs = static_cast<int>(std::min<int64_t>(w, 24));
        for (int i = 0; i < signs; ++i) {
            const float along = -5.4f + static_cast<float>(i / 2 % 6) * 2, off = -6 + static_cast<float>(i / 12) * 1.7f;
            Box& s = add(i % 2 ? along + 1.4f : off, i % 2 ? off : along + 1.4f, 0, 1.2f, 1.2f, 1.5f, YELLOW, 4 * beat::EIGHTH + i * beat::STEP);
            s.hop = 1;
            s.face = [](Canvas& c, RectF r) { c.text("!", face_font(120, 900), r, INK, HAlign::Center, VAlign::Middle); };
        }
        island(-7, -7, 14, 14);
        avatar_at(0.7f, -0.7f, 5);
        fit(now_, right_side());
    }

    void s_private() {
        look(COAL, Color::hex("#33353d"));
        line("This one is just for you", 22, 0);
        plate("Anyone watching?", 36, 230);
        space(4);
        const float y = ty_;
        struct Row {
            std::string a, b;
        };
        std::vector<Row> rows;
        for (auto& m : d_["money"].arr()) rows.push_back({"Real money, this year", fmt_f(m[1].as_num(), 2) + " " + m[size_t(0)].str()});
        if (num("pays") > 0) rows.push_back({"Payments", fmt_num(num("pays"))});
        for (auto& m : d_["money_all"].arr()) rows.push_back({"Since you joined", fmt_f(m[1].as_num(), 2) + " " + m[size_t(0)].str()});
        for (size_t i = 0; i < rows.size(); ++i) {
            const float ry = y + static_cast<float>(i) * 38 * k_;
            items_.push_back({460, [=, this, r = rows[i]](Canvas& c, float ox, float oy, double t) {
                                  if (!open_) return;
                                  const float p = ease_out((anim().enabled ? std::min(t, mono() - open_at_ - 0.1 * static_cast<double>(i)) : 9.0) / 0.3);
                                  c.text(r.a, face_font(17 * k_, 600), {ox + tx_, oy + ry, tw_, 34 * k_}, ink_.with_alpha(0.8f * p), HAlign::Left, VAlign::Middle);
                                  c.text(r.b, face_font(21 * k_, 700), {ox + tx_, oy + ry, tw_, 34 * k_}, ink_.with_alpha(p), HAlign::Right, VAlign::Middle);
                              }});
        }
        items_.push_back({690, [=, this](Canvas& c, float ox, float oy, double t) {
                              c.text(open_ ? "This never goes on the picture at the end." : "What you paid in real money. It stays shut until you open it.", face_font(15 * k_, 400),
                                     {ox + tx_, oy + y + (open_ ? static_cast<float>(rows.size()) * 38 + 8 : 62) * k_, tw_, 60 * k_}, ink_.with_alpha(0.75f * ease_out(t / 0.3)), HAlign::Left, VAlign::Top, true);
                          }});
        button(tx_, y, "Open the box", true, [this] {
            if (open_) return step(1);
            open_ = true;
            open_at_ = mono();
            auto_ = false;
            invalidate();
        }, [this] { return !open_; });
        auto mark = [](Canvas& c, RectF r) {
            c.fill_rect(r.inset(40), shade(YELLOW, 0.9f));
            c.text("?", face_font(330, 900), r, INK, HAlign::Center, VAlign::Middle);
        };
        for (int i = 0; i < 30; ++i) add(-2 + 3.5f * noise(i, 21), -2 + 3.5f * noise(i, 22), 4.2f + 0.3f * noise(i, 23), 0.55f, 0.55f, 0.35f, i % 3 ? YELLOW : SNOW, 1).hop = 2.5f;
        Box& body = add(-2.6f, -2.6f, 0, 5.2f, 5.2f, 4.2f, YELLOW, 0);
        body.face = mark;
        body.layer = 1;
        Box& lid = add(-2.8f, -2.8f, 4.2f, 5.6f, 5.6f, 1, ORANGE, beat::EIGHTH);
        lid.lid = true;
        lid.layer = 2;
        for (auto& b : now_.b)
            if (b.w == 0.55f) b.layer = 1, b.x += 0.01f, b.z += 0.0f;
        island(-4.4f, -4.6f, 9, 13.4f);
        avatar_at(0.4f, 6, 4.4f);
        fit(now_, right_side());
    }

    static constexpr float CARD = 540;

    void s_card() {
        look(SKY, Color::hex("#7ed35c"));
        Scene stage = std::move(now_);
        now_ = Scene();
        look(SKY, Color::hex("#7ed35c"));
        add(-2, -2, 0, 4, 4, 0.35f, RED).layer = 0;
        tree(-4.6f, -1.2f, Color::hex("#2fa84f"), -1e9);
        island(-5, -4.6f, 9.4f, 9.2f);
        avatar_at(0.4f, 0.4f, 6.4f);
        now_.az = 0.35f;
        fit(now_, {CARD - 246, 30, 232, 256});
        arrange(now_);
        card_ = std::move(now_);
        now_ = std::move(stage);

        const float s = std::min(H_ * 0.76f, W_ * 0.52f), x = W_ * 0.065f, y = (H_ - s) / 2 + 6;
        items_.push_back({0, [=, this](Canvas& c, float ox, float oy, double t) {
                              const float p = ease_back(t / 0.35), k = s / CARD * (0.8f + 0.2f * p);
                              D2D1_MATRIX_3X2_F was;
                              c.rt()->GetTransform(&was);
                              c.fill_rect({ox + x + 9, oy + y + 9, s * (0.8f + 0.2f * p), s * (0.8f + 0.2f * p)}, shade(SKY, 0.6f));
                              c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(ox + x, oy + y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
                              card(c);
                              c.rt()->SetTransform(was);
                          }});
        tx_ = x + s + W_ * 0.05f;
        tw_ = W_ * 0.95f - tx_;
        ty_ = H_ * 0.14f;
        plate("You made it!", 34, 230);
        line("All " + std::to_string(slides_.size()) + " stages done. Save the picture and show it around.", 16, 690);
        space(10);
        button(tx_, ty_, "Save image", true, [this] { save_image(); });
        button(tx_, ty_ + 58 * k_, "Watch again", false, [this] {
            auto_ = true;
            go(0, -1);
        });
        const float top = ty_ + 120 * k_;
        add(-1.5f, 1.6f, 0, 3, 3, 1.6f, SNOW, -1);
        Box& one = add(-1.5f, -1.5f, 0, 3, 3, 2.6f, RED, -1);
        one.face = [](Canvas& c, RectF r) { c.text("1", face_font(200, 900), r, SNOW, HAlign::Center, VAlign::Middle); };
        add(-1.5f, -4.6f, 0, 3, 3, 1, SNOW, -1);
        for (int i = 0; i < 22; ++i) {
            static const Color CC[] = {SNOW, YELLOW, RED, PINK};
            add(2 + 1.6f * noise(i, 30), -5 + 10 * noise(i, 31), 0, 0.4f, 0.4f, 0.3f, CC[i % 4], i * beat::STEP).hop = 2;
        }
        island(-3, -6, 7, 12);
        avatar_at(0, 0, 4.4f);
        now_.az = 2.6f;
        fit(now_, {tx_, top, tw_, H_ * 0.93f - top});
    }

    void card(Canvas& c) const {
        const float L = 30, R = CARD - 30;
        auto text = [&](const std::string& s, float px, int weight, float x, float y, float w, float h, Color col) {
            c.text(s, face_font(px, weight), {x, y, w, h}, col, HAlign::Left, VAlign::Middle, false, true);
        };
        c.push_clip({0, 0, CARD, CARD});
        c.fill_rect({0, 0, CARD, CARD}, Color::hex("#2f87d6"));
        draw_still(c, card_);
        const std::string who = d_["user"]["display"].str().empty() ? d_["user"]["name"].str() : d_["user"]["display"].str();
        text("Roblox Wrapped " + local_time_str("%Y", d_["until"].as_num()), 13, 600, L, 26, 260, 20, SNOW.with_alpha(0.85f));
        auto sign = [&](const std::string& s, float px, float y, Color back, Color front) {
            const float room = 262;
            float w = gfx::measure(s, face_font(px, 900)).w;
            if (w > room - 24) px = std::max(15.0f, px * (room - 24) / w), w = std::min(room - 24, gfx::measure(s, face_font(px, 900)).w);
            const float h = px * 1.5f;
            c.fill_rect({L + 5, y + 5, w + 24, h}, shade(back, 0.62f));
            c.fill_rect({L, y, w + 24, h}, back);
            text(s, px, 900, L + 12, y, w + 4, h, front);
            return y + h;
        };
        float y = sign(who, 34, 56, SNOW, INK) + 30;
        text("Robux spent", 13, 600, L, y, 200, 18, SNOW.with_alpha(0.85f));
        sign(fmt_num(num("spent")), 54, y + 22, RED, SNOW);

        std::vector<std::pair<std::string, std::string>> rows;
        auto put = [&](const char* k, const std::string& v) {
            if (!v.empty() && rows.size() < 6) rows.emplace_back(k, v);
        };
        if (!d_["games"].empty()) put("Top game", game_name(d_["games"][size_t(0)]));
        if (!d_["items"].empty()) put("Biggest purchase", d_["items"][size_t(0)]["name"].str());
        if (num("logins") >= 10) put("Days signed in", fmt_num(num("login_days")) + " of 365");
        if (d_["badges"]["count"].as_int() > 0) put("Badges", fmt_num(d_["badges"]["count"].as_int()));
        if (d_["earned"]["total"].as_int() > 0) put("Robux earned", fmt_num(d_["earned"]["total"].as_int()));
        if (num("count") > 0) put("Purchases", fmt_num(num("count")));
        if (double from = d_["user"]["created"].as_num(); from > 0) put("On Roblox", fmt_f((d_["until"].as_num() - from) / (365.25 * 86400), 1) + " years");
        const float top = 306, cw = (R - L - 12) / 2, ch = 58;
        for (size_t i = 0; i < rows.size(); ++i) {
            const float x = L + static_cast<float>(i % 2) * (cw + 12), yy = top + static_cast<float>(i / 2) * (ch + 9);
            c.fill_rect({x, yy, cw, ch}, SNOW);
            c.fill_rect({x, yy, 5, ch}, RED);
            text(rows[i].first, 11.5f, 600, x + 17, yy + 7, cw - 26, 16, INK.with_alpha(0.6f));
            text(rows[i].second, 18, 700, x + 17, yy + 24, cw - 26, 26, INK);
        }
        text("Yoizentra", 11, 600, L, CARD - 27, 200, 16, SNOW.with_alpha(0.7f));
        c.pop_clip();
    }
    void draw_still(Canvas& c, const Scene& s) const {
        for (auto& b : s.b) brick(c, s, b, 0, 0, 0, b.h, 1);
        auto p = at(s, s.ax, s.ay, s.az);
        figure(c, p.x, p.y, s.u, s.size, 0);
    }

    void save_image() {
        auto img = gfx::render_offscreen(1080, 1080, 2, [this](Canvas& c) { card(c); });
        if (const wchar_t* dev = _wgetenv(L"YOIZENTRA_RBW_CARD"); dev && img) {
            img->save_png(dev);
            return;
        }
        if (!img) return app_.toast("Couldn't make the picture.", glyph::WARN);
        wchar_t file[MAX_PATH] = L"Roblox Wrapped.png";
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
        app_.toast(ok ? "Saved your Roblox Wrapped." : "Couldn't save the picture.", ok ? glyph::CHECK : glyph::WARN);
    }

public:
    void dev_open() {
        open_ = true;
        open_at_ = mono();
    }
    void dev_card() {
        go(last_slide(), 0);
        save_image();
    }
};

void RobloxUi::play(std::shared_ptr<const Json> year) {
    if (!year || app.has_cover()) return;
    auto s = std::make_unique<RobloxStory>(app, std::move(year));
    auto* raw = s.get();
    app.set_cover(std::move(s), true);
    app.paint_now();
    raw->start();
    raw->focus();
    if (std::getenv("YOIZENTRA_RBW_OPEN")) raw->dev_open();
    if (_wgetenv(L"YOIZENTRA_RBW_CARD")) raw->dev_card();
}

namespace {

Json made_up() {
    Json j;
    Json::try_parse(R"({"from":"file","days":365,"spent":12450,"all_spent":12450,"count":83,"game_count":5,
        "user":{"name":"player","display":"player"},
        "kinds":[["Avatar",6200],["Game passes",3900],["Inside games",2350]],
        "games":[{"id":1,"name":"Tower climb","robux":2400},{"id":2,"name":"Pizza shop","robux":1650},{"id":3,"name":"Race day","robux":1200},{"id":4,"name":"Pet island","robux":800}]})", j);
    const double now = unix_now();
    j["until"] = now;
    j["since"] = now - 364 * 86400.0;
    j["user"]["created"] = now - 6.4 * 365.25 * 86400;
    static const int SPENT[] = {400, 900, 650, 1300, 800, 300, 2900, 1700, 500, 1100, 700, 1200};
    Json months = Json::array();
    const std::tm t = local_tm(now);
    for (int i = 0; i < 12; ++i) {
        const int m = (t.tm_year + 1900) * 12 + t.tm_mon - 11 + i;
        char k[24];
        std::snprintf(k, sizeof k, "%04d-%02d", m / 12, m % 12 + 1);
        Json p = Json::array();
        p.push_back(k);
        p.push_back(SPENT[i]);
        months.push_back(p);
    }
    j["months"] = months;
    return j;
}

}

void RobloxUi::add_preview(Box* b) {
    constexpr float W = 1000, H = 520;
    if (!preview_) preview_ = std::make_shared<RobloxStory>(app, std::make_shared<const Json>(made_up()), true);
    auto story = std::static_pointer_cast<RobloxStory>(preview_);
    auto here = std::make_shared<Painter*>(nullptr);
    auto* p = b->add<Painter>(-1, 340, [this, story, waits = std::make_shared<bool>(false), here = std::weak_ptr(here), keep = here](Canvas& c, RectF r) {
        D2D1_MATRIX_3X2_F was;
        const float k = std::max(r.w / W, r.h / H);
        c.push_layer(r, 14);
        c.rt()->GetTransform(&was);
        c.rt()->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(r.x, r.y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
        story->layout({0, 0, r.w / k, r.h / k});
        story->demo_frame(c);
        c.rt()->SetTransform(was);
        const std::string note = "Preview, with made-up numbers";
        const float w = gfx::measure(note, F().small).w + 20;
        c.fill_rrect({r.r() - w - 12, r.b() - 34, w, 22}, 6, Color{0, 0, 0, 0.45f});
        c.text(note, F().small, {r.r() - w - 12, r.b() - 34, w, 22}, SNOW, HAlign::Center, VAlign::Middle);
        c.pop_layer();
        if (*waits || !anim().enabled) return;
        *waits = true;
        app.after(28, [here, waits] {
            *waits = false;
            if (auto at = here.lock(); at && *at) (*at)->invalidate();
        });
    });
    *here = p;
    p->align = Align::Fill;
    p->margin.b = 12;
}

}
