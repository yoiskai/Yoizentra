#pragma once
#include <algorithm>
#include <cmath>

namespace ly::app::beat {

constexpr double BEAT = 60000.0 / 130, EIGHTH = BEAT / 2, STEP = BEAT / 4, BAR = BEAT * 4;

constexpr double bar_ms(int bar) { return BEAT + (bar + 9) * BAR; }

inline const char* hits(int bar) {
    static const char* LOOP[4] = {"k.......c.....c.", "..k.k...c.......", "k.....k.c.k...c.", "....k...c......."};
    static const char* OPEN[4] = {"k...............", "....k...........", "k.....k.........", "....k..........."};
    static const char* NONE = "................";
    if (bar >= -8 && bar < -1) return OPEN[(bar + 8) % 4];
    if (bar >= 0 && bar < 16) return LOOP[bar % 4];
    if (bar >= 20 && bar < 34) return LOOP[(bar - 20) % 4];
    if (bar == 34 || bar == 39) return OPEN[0];
    if (bar == 46) return "........c.......";
    if (bar >= 47 && bar < 67) return LOOP[(bar - 47) % 4];
    return NONE;
}

inline double drop(int bar) { return bar == 0 || bar == 20 || bar == 47 ? 1.0 : bar == 39 ? 0.6 : 0.0; }

struct Pulse {
    float kick = 0, clap = 0, drop = 0;
};

inline Pulse pulse(double ms) {
    ms -= 8;
    Pulse p;
    int at = static_cast<int>(std::floor((ms - bar_ms(-9)) / STEP));
    for (int s = std::max(0, at - 24); s <= at; ++s) {
        int bar = s / 16 - 9, step = s % 16;
        double age = ms - (bar_ms(-9) + s * STEP);
        char h = hits(bar)[step];
        if (h == 'k') p.kick = std::max(p.kick, static_cast<float>((bar < 0 ? 0.6 : 1.0) * std::exp(-age / 150)));
        if (h == 'c') p.clap = std::max(p.clap, static_cast<float>(std::exp(-age / 120)));
        if (step == 0 && drop(bar) > 0) p.drop = std::max(p.drop, static_cast<float>(drop(bar) * std::exp(-age / 480)));
    }
    return p;
}

inline double next_cut(double after_ms) {
    static const int BARS[] = {-8, -4, 0, 4, 8, 12, 16, 20, 24, 28, 32, 35, 39, 43};
    for (int b : BARS)
        if (bar_ms(b) > after_ms) return bar_ms(b);
    int b = 47;
    while (bar_ms(b) <= after_ms) b += 4;
    return bar_ms(b);
}

}
