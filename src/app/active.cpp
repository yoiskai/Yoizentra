#include <algorithm>
#include <cstdlib>
#include <random>

#include "app/app.h"
#include "core/app_info.h"
#include "net/http.h"
#include "wrapped/util.h"

namespace ly::app {

std::string home_server() {
    const char* v = std::getenv("YOIZENTRA_ACTIVE_URL");
    return v && *v ? v : ACTIVE_URL;
}

namespace {

const std::string& session_id() {
    static const std::string id = [] {
        std::random_device rd;
        std::string s;
        for (int i = 0; i < 32; ++i) s += "0123456789abcdef"[rd() & 15];
        return s;
    }();
    return id;
}

}

void App::active_tick() {
    if (home_server().empty()) return;
    bool ping = v_active.get() && active_min_ % 5 == 0;
    ++active_min_;
    std::string key = cfg.str("active_key");
    if (active_busy_ || (!ping && key.empty())) return;
    active_busy_ = true;
    bg([this, ping, key] {
        int64_t n = -1;
        try {
            if (ping) net::send({"POST", home_server() + "/ping", {{"User-Agent", "Yoizentra"}, {"X-Id", session_id()}}, "", 10000});
        } catch (...) {
        }
        try {
            if (!key.empty()) {
                auto r = net::get(home_server() + "/count", {{"User-Agent", "Yoizentra"}, {"Authorization", "Bearer " + key}});
                if (r.ok()) n = r.json()["active"].as_int();
            }
        } catch (...) {
        }
        post([this, n] {
            active_busy_ = false;
            active_now_ = n;
            active_dot_->visible = active_lbl_->visible = n >= 0;
            if (n >= 0) active_lbl_->set_text(wrapped::fmt_num(n) + " active");
            relayout();
            if (page_ == "general") invalidate();
        });
    });
}

}
