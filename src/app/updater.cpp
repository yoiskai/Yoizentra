#include <windows.h>

#include <algorithm>
#include <sstream>

#include "app/app.h"
#include "core/app_info.h"
#include "core/paths.h"
#include "core/secret.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "net/http.h"
#include "platform/win.h"

namespace ly::app {

namespace {

std::vector<int> parts(std::string v) {
    std::vector<int> out;
    size_t i = 0;
    while (i < v.size() && !std::isdigit(static_cast<unsigned char>(v[i]))) ++i;
    while (i < v.size()) {
        int n = 0;
        bool any = false;
        while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
            n = n * 10 + (v[i++] - '0');
            any = true;
        }
        if (!any) break;
        out.push_back(n);
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    return out;
}

bool newer(const std::string& a, const std::string& b) {
    auto x = parts(a), y = parts(b);
    size_t n = std::max(x.size(), y.size());
    x.resize(n, 0);
    y.resize(n, 0);
    return x > y;
}

std::string clean_tag(const std::string& t) {
    size_t i = 0;
    while (i < t.size() && !std::isdigit(static_cast<unsigned char>(t[i]))) ++i;
    return t.substr(i);
}

std::string marked_version(const std::string& body) {
    static const std::string mark = "data-version=\"";
    size_t a = body.find(mark);
    if (a == std::string::npos) return {};
    a += mark.size();
    size_t b = body.find('"', a);
    return b == std::string::npos ? std::string() : clean_tag(body.substr(a, b - a));
}

int64_t earlier_downloads(const std::string& body) {
    static const std::string mark = "data-downloads=\"";
    size_t a = body.find(mark);
    return a == std::string::npos ? 0 : std::max<long long>(0, std::atoll(body.c_str() + a + mark.size()));
}

std::string signature(const std::string& body) {
    static const std::string mark = "data-sig=\"";
    size_t a = body.find(mark);
    if (a == std::string::npos) return {};
    a += mark.size();
    size_t b = body.find('"', a);
    return b == std::string::npos ? std::string() : body.substr(a, b - a);
}

struct Change {
    std::string section, area, text;
};

std::vector<Change> changes(const std::string& body) {
    std::vector<Change> out;
    std::istringstream in(body);
    std::string line, section;
    while (std::getline(in, line)) {
        line = trim(line);
        std::string plain;
        bool item = line.size() > 1 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ';
        bool head = !line.empty() && line[0] == '#';
        if (!item && !head) continue;
        for (char ch : line.substr(item ? 2 : line.find_first_not_of('#') == std::string::npos ? line.size() : line.find_first_not_of('#')))
            if (ch != '*' && ch != '`') plain += ch;
        plain = trim(plain);
        if (plain.empty()) continue;
        if (head) {
            section = lower(plain) == "what's new" ? std::string() : plain;
            continue;
        }
        Change c{section, "", plain};
        size_t k = plain.find(": ");
        if (k != std::string::npos && k > 0 && k <= 32) {
            c.area = plain.substr(0, k);
            c.text = trim(plain.substr(k + 2));
            if (!c.text.empty()) c.text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(c.text[0])));
        }
        out.push_back(c);
    }
    return out;
}

std::string my_version() {
    const char* v = std::getenv("YOIZENTRA_AS_VERSION");
    return v && *v ? v : APP_VERSION;
}

}

struct UpdateInfo {
    std::string version, title, body, url, sig;
    int64_t size = 0;
    int64_t downloads = -1;
};

class UpdateCover : public Widget {
public:
    UpdateCover(App& a, UpdateInfo info) : app_(a), info_(std::move(info)) {
        card_ = add<Card>(32);
        a.label(card_, "Yoizentra " + info_.version + " is here", with_size(F().h1, 24));
        a.label(card_, "You have " + my_version() + ". You need the new version to keep using the app.", F().body,
                Ink(&Theme::muted), true)->margin.t = 8;
        card_->add<Separator>()->margin = Pad(0, 22, 0, 20);

        news_ = card_->add<ScrollView>();
        news_->fixed_h = 0;
        news_->flex = 1;
        Box* log = news_->body;
        auto list = changes(info_.body);
        if (list.empty()) list.push_back({"", "", "Fixes and improvements."});
        const auto title = with_size(F().bodyb, 11.5f), text = with_size(F().body, 11);
        std::string section, area;
        bool first = true;
        for (auto& ch : list) {
            if (ch.section != section) {
                section = ch.section;
                area.clear();
                a.eyebrow(log, section)->margin = Pad(0, first ? 0 : 22, 0, first ? 0 : -8);
                if (first) log->add<Spacer>(0, 10);
                first = true;
            }
            bool same = !ch.area.empty() && ch.area == area;
            area = ch.area;
            float space = first ? 0.0f : same ? 6.0f : 18.0f;
            first = false;
            if (!ch.area.empty() && !same) {
                a.label(log, ch.area, title)->margin.t = space;
                space = 4;
            }
            a.label(log, ch.text, text, ch.area.empty() ? Ink(&Theme::text) : Ink(&Theme::muted), true)->margin.t = space;
        }

        card_->add<Separator>()->margin = Pad(0, 20, 0, 20);
        Box* foot = row(card_, 8);
        status_ = a.label(foot, idle_text(), F().body, Ink(&Theme::muted), true);
        status_->flex = 1;
        later_ = foot->add<Button>("Not now", [this] { app_.post([this] { close(); }); }, Button::Ghost, nullptr, 42);
        later_->visible = false;
        update_ = foot->add<Button>("Update now", [this] { app_.post([this] { start(); }); }, Button::Primary, nullptr, 42);
        if (info_.url.empty()) {
            update_->update_look(std::string("Open download page"));
        }
    }

    bool wants_mouse() const override { return true; }
    bool focusable() const override { return true; }
    bool on_key(unsigned vk, bool, bool) override {
        if (vk == VK_ESCAPE && later_->visible) app_.post([this] { close(); });
        if (vk == VK_RETURN && !busy_) app_.post([this] { start(); });
        return true;
    }

    ~UpdateCover() override { alive_ = false; }

    void layout(RectF r) override {
        rect = r;
        float w = std::min(600.0f, r.w - 40);
        float rest = card_->measure(w).h;
        float want = news_->body->measure(w - card_->pad.l - card_->pad.r - news_->right_gap).h;
        float h = rest + std::max(60.0f, std::min(std::ceil(want) + 1, r.h - 48 - rest));
        card_->layout({r.cx() - w / 2, r.cy() - h / 2, w, h});
    }

    void paint(Canvas& c) override {
        Color dim = T().bg;
        dim.a = 0.88f;
        c.fill_rect(rect, dim);
        paint_kids(c);
    }

private:
    App& app_;
    UpdateInfo info_;
    Card* card_ = nullptr;
    Label* status_ = nullptr;
    Button *update_ = nullptr, *later_ = nullptr;
    ScrollView* news_ = nullptr;
    bool busy_ = false;
    std::shared_ptr<bool> alive_flag_ = std::make_shared<bool>(true);
    bool& alive_ = *alive_flag_;

    std::string idle_text() const {
        if (info_.url.empty() || info_.size <= 0) return "Yoizentra restarts by itself.";
        char mb[32];
        std::snprintf(mb, sizeof mb, "%.1f MB", info_.size / 1048576.0);
        return std::string(mb) + ". Yoizentra restarts by itself.";
    }

    void close() {
        App* a = &app_;
        a->upd_later_ = true;
        a->after(1, [a] { a->remove_cover(); });
    }

    void say(const std::string& s) {
        status_->set_text(s);
        app_.relayout();
    }

    void start() {
        if (busy_) return;
        if (info_.url.empty()) {
            platform::open_url(widen("https://github.com/" + std::string(UPDATE_REPO) + "/releases/latest"));
            close();
            return;
        }
        busy_ = app_.upd_loading_ = true;
        update_->update_look(std::string("Downloading\xE2\x80\xA6"), std::nullopt, std::nullopt, false);
        later_->visible = false;
        say("Yoizentra restarts by itself when it's done.");
        App* a = &app_;
        std::string url = info_.url, version = info_.version, sig = info_.sig;
        int64_t size = info_.size;
        auto alive = alive_flag_;
        a->bg([a, url, version, sig, size, alive, this] {
            std::string err;
            fs::path next = exe_dir() / L"Yoizentra.new.exe";
            try {
                auto r = net::get(url, {{"User-Agent", "Yoizentra-updater"}, {"Accept", "application/octet-stream"}}, 120000);
                if (!r.ok()) throw std::runtime_error("The download failed (" + std::to_string(r.status) + ").");
                if (r.body.size() < 2 || r.body[0] != 'M' || r.body[1] != 'Z' ||
                    (size > 0 && static_cast<int64_t>(r.body.size()) != size))
                    throw std::runtime_error("The download came out broken. Try again.");
                if (!update_is_genuine(version, r.body, sig))
                    throw std::runtime_error("This update isn't signed by the developer, so it wasn't installed.");
                if (!write_file(next, r.body)) throw std::runtime_error("Couldn't save the new version next to Yoizentra.");
            } catch (const std::exception& e) {
                err = e.what();
            }
            a->post([a, err, next, alive, this] {
                a->upd_loading_ = false;
                if (!err.empty()) {
                    if (!*alive) return;
                    busy_ = false;
                    update_->update_look(std::string("Try again"), std::nullopt, std::nullopt, true);
                    later_->visible = true;
                    say(err);
                    return;
                }
                a->install_update(next);
            });
        });
    }
};

void App::check_update(bool manual) {
    if (!*UPDATE_REPO) {
        if (manual) toast("Updates aren't set up in this copy of Yoizentra.");
        return;
    }
    if (update_busy_) return;
    update_busy_ = true;
    if (manual) toast("Looking for updates\xE2\x80\xA6", glyph::INFO, 1500);
    bg([this, manual] {
        UpdateInfo u;
        std::string err;
        try {
            auto r = net::get("https://api.github.com/repos/" + std::string(UPDATE_REPO) + "/releases/latest",
                              {{"User-Agent", "Yoizentra-updater"}, {"Accept", "application/vnd.github+json"}});
            if (r.status == 404) throw std::runtime_error("No releases yet.");
            if (!r.ok()) throw std::runtime_error("GitHub answered " + std::to_string(r.status) + ".");
            Json j = r.json();
            u.title = j["name"].str();
            u.body = j["body"].str();
            u.version = marked_version(u.body);
            u.sig = signature(u.body);
            if (u.version.empty()) u.version = clean_tag(j["tag_name"].str());
            for (auto& as : j["assets"].arr()) {
                std::string n = lower(as["name"].str());
                if (n.size() > 4 && n.substr(n.size() - 4) == ".exe") {
                    u.url = as["browser_download_url"].str();
                    u.size = as["size"].as_int();
                    u.downloads = as["download_count"].as_int() + earlier_downloads(u.body);
                    break;
                }
            }
        } catch (const std::exception& e) {
            err = e.what();
        }
        log_line("update: latest=" + u.version + (err.empty() ? "" : " error=" + err));
        post([this, manual, u, err] {
            update_busy_ = false;
            if (u.downloads >= 0) {
                downloads_ = u.downloads;
                if (page_ == "general") invalidate();
            }
            if (!err.empty()) {
                if (manual) toast("Couldn't check for updates: " + err, glyph::WARN);
                return;
            }
            if (u.version.empty() || !newer(u.version, my_version())) {
                if (manual) toast(std::string("You're up to date (") + APP_VERSION + ").", glyph::CHECK);
                return;
            }
            if (upd_loading_) return;
            set_pending_update(std::make_shared<UpdateInfo>(u));
            show_update_prompt(!manual);
        });
    });
}

void App::set_pending_update(std::shared_ptr<UpdateInfo> u) {
    pending_upd_ = std::move(u);
    if (upd_btn_) {
        upd_btn_->visible = pending_upd_ != nullptr;
        if (pending_upd_) upd_btn_->update_look("Update to " + pending_upd_->version);
        relayout();
    }
}

void App::show_update_prompt(bool wait_for_cover) {
    if (!pending_upd_ || upd_loading_) return;
    upd_later_ = false;
    if ((!has_cover() || !wait_for_cover) && IsWindowVisible(hwnd_)) set_cover(std::make_unique<UpdateCover>(*this, *pending_upd_));
    watch_update();
}

void App::watch_update() {
    if (upd_watch_) return;
    upd_watch_ = true;
    after(1000, [this] {
        upd_watch_ = false;
        if (!pending_upd_ || upd_later_) return;
        if (!upd_loading_ && !has_cover() && IsWindowVisible(hwnd_)) set_cover(std::make_unique<UpdateCover>(*this, *pending_upd_));
        watch_update();
    });
}

void App::install_update(const std::filesystem::path& next) {
    fs::path me = exe_path();
    fs::path old = exe_dir() / L"Yoizentra.old.exe";
    std::error_code ec;
    fs::remove(old, ec);
    if (!MoveFileExW(me.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        toast("Couldn't replace Yoizentra.exe (is the folder read-only?).", glyph::WARN, 5000);
        upd_later_ = true;
        remove_cover();
        return;
    }
    if (!MoveFileExW(next.c_str(), me.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old.c_str(), me.c_str(), MOVEFILE_REPLACE_EXISTING);
        toast("Couldn't put the new version in place.", glyph::WARN, 5000);
        upd_later_ = true;
        remove_cover();
        return;
    }
    std::wstring cmd = L"\"" + me.wstring() + L"\" --updated";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(me.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, exe_dir().c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    quit();
}

void App::after_update_start(bool updated) {
    after(4000, [] {
        std::error_code ec;
        fs::remove(exe_dir() / L"Yoizentra.old.exe", ec);
        fs::remove(exe_dir() / L"Yoizentra.new.exe", ec);
    });
    if (updated) after(1500, [this] { toast(std::string("Updated to Yoizentra ") + APP_VERSION + ".", glyph::CHECK, 4500); });
    if (*UPDATE_REPO) after(updated ? 30000 : 2500, [this] { auto_check(); });
}

void App::update_demo() {
    UpdateInfo u;
    u.version = "9.9";
    u.size = 4983000;
    u.body = "Download `Yoizentra.exe` and open it.\n\n## What's new\n"
             "- TikTok Wrapped: your TikTok year as a story. You swipe through it like a feed\n"
             "- TikTok Wrapped: the new page shows how to get the file from TikTok\n"
             "- Free games: claiming on Epic is more reliable. It waits for the checkout and tries again by itself\n"
             "- A changelog at the bottom of Settings > General\n\nA note for the GitHub page.";
    if (std::string(std::getenv("YOIZENTRA_UPDATE_DEMO")) == "long")
        for (int i = 0; i < 12; ++i) u.body += "\n- Part " + std::to_string(i + 1) + ": something that works better than it did before";
    u.url = "https://example.invalid/Yoizentra.exe";
    set_pending_update(std::make_shared<UpdateInfo>(u));
    show_update_prompt(false);
}

void App::auto_check() {
    check_update(false);
    after(6 * 3600 * 1000, [this] { auto_check(); });
}

}
