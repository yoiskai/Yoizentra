#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

#include "app/app.h"
#include "app/intro_sound.h"
#include "core/paths.h"
#include "core/timeutil.h"

namespace ly::app::song {

constexpr double FADE_S = 4.5;

inline int& turn() {
    static int n = 0;
    return n;
}

inline float check_volume() {
    const char* e = std::getenv("YOIZENTRA_SOUND_CHECK");
    return e && *e == 'f' ? 0.004f : 0.0f;
}

inline void fade_step(App* a, std::shared_ptr<IntroSound> s, float from, double p, double last, int mine) {
    a->after(20, [a, s, from, p, last, mine] {
        double t = mono(), q = p + (t - last) / (turn() == mine ? FADE_S : 0.5);
        if (q >= 1 || s->done()) {
            s->volume(0);
            if (std::getenv("YOIZENTRA_SOUND_CHECK")) log_line("wrapped song faded out");
            return;
        }
        s->volume(from * static_cast<float>(std::pow(1 - q, 2.2)));
        fade_step(a, s, from, q, t, mine);
    });
}

inline void fade_out(App* a, std::shared_ptr<IntroSound> s, float from) {
    if (s && from > 0.001f) {
        if (std::getenv("YOIZENTRA_SOUND_CHECK")) log_line("wrapped song fades");
        fade_step(a, std::move(s), from, 0, mono(), turn());
    }
}

inline float glide(float now, float to, double dt) {
    float k = static_cast<float>(1 - std::exp(-dt * 5));
    now += (to - now) * k;
    return std::fabs(now - to) < 0.004f ? to : now;
}

}
