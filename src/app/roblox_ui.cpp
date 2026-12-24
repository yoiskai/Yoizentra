#include "app/roblox_ui.h"

#include <cmath>
#include <algorithm>

#include "app/wrapped_parts.h"
#include "core/format.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "wrapped/roblox_scan.h"
#include "wrapped/util.h"

namespace ly::app {

using wrapped::ScanMsg;

namespace {

const char* G(char32_t cp) {
    static std::map<char32_t, std::string> cache;
    auto& s = cache[cp];
    if (s.empty()) append_utf8(s, cp);
    return s.c_str();
}

const Color RED = Color::hex("#ef4444");
std::string n(int64_t v) { return wrapped::fmt_num(v); }
std::string rbx(int64_t v) { return "R$ " + wrapped::fmt_num(v); }
int64_t I(const Json& j) { return j.as_int(); }
double D(const Json& j) { return j.as_num(); }

const std::vector<PageDef>& rb_pages() {
    static const std::vector<PageDef> p = {{"rb_wrapped", G(0xE768), "Wrapped"}, {"rb_robux", G(0xE8C7), "Robux"}, {"rb_names", G(0xE8EC), "Names"}, {"rb_bans", G(0xE7BA), "Bans"},
                                           {"rb_overview", G(0xE77B), "Account"}};
    return p;
}

std::string years_of(double created, double now) {
    if (!(created > 0)) return "";
    double y = (now - created) / (365.25 * 86400);
    if (y < 1) return std::to_string(static_cast<int64_t>((now - created) / 86400)) + " days";
    return wrapped::fmt_f(y, 1) + " years";
}

}

void RobloxUi::paint_mark(Canvas& c, RectF r, Color col) {
    D2D1_MATRIX_3X2_F old;
    c.rt()->GetTransform(&old);
    c.rt()->SetTransform(D2D1::Matrix3x2F::Rotation(15.0f, D2D1::Point2F(r.cx(), r.cy())) * old);
    float s = r.w * 0.84f, h = s * 0.3f;
    float x = r.cx() - s / 2, y = r.cy() - s / 2, hx = r.cx() - h / 2, hy = r.cy() - h / 2;
    gfx::ComPtr<ID2D1PathGeometry> geo;
    gfx::ComPtr<ID2D1GeometrySink> sink;
    if (SUCCEEDED(gfx::d2d()->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
        sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
        auto square = [&](float x0, float y0, float sz) {
            sink->BeginFigure(D2D1::Point2F(x0, y0), D2D1_FIGURE_BEGIN_FILLED);
            D2D1_POINT_2F pts[] = {D2D1::Point2F(x0 + sz, y0), D2D1::Point2F(x0 + sz, y0 + sz), D2D1::Point2F(x0, y0 + sz)};
            sink->AddLines(pts, 3);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        };
        square(x, y, s);
        square(hx, hy, h);
        sink->Close();
        c.rt()->FillGeometry(geo.Get(), c.brush(col));
    }
    c.rt()->SetTransform(old);
}

RobloxUi::RobloxUi(App& a) : app(a) {
    Json r = roblox::load_result();
    if (!r.is_null()) res_ = std::make_shared<const Json>(std::move(r));
    for (auto& p : rb_pages()) dirty_.insert(p.key);
    load_year();
}

RobloxUi::~RobloxUi() = default;

bool RobloxUi::running() const { return scan_ && scan_->alive(); }

std::pair<std::string, std::string> RobloxUi::rpc_status() const {
    if (running()) return {"Making Roblox Wrapped", "Reading the account"};
    return {};
}

void RobloxUi::shutdown() {
    if (scan_) scan_->stop();
}

std::vector<PageDef> RobloxUi::menu_pages() const { return rb_pages(); }
std::vector<PageDef> RobloxUi::page_list() const {
    auto p = rb_pages();
    if (!(res_ && !trim(app.v_rb.get()).empty()) && !stats()) p.pop_back();
    return p;
}

int RobloxUi::days() const {
    try {
        return app.v_rb_days.get() == "all" ? 0 : std::stoi(app.v_rb_days.get());
    } catch (...) {
        return 365;
    }
}

void RobloxUi::toggle() {
    if (running()) {
        scan_->stop();
        label_ = "Stopping\xE2\x80\xA6";
        return;
    }
    std::string ck = trim(app.v_rb.get());
    if (ck.empty()) {
        app.toast("Log in with Roblox first.", glyph::WARN);
        if (app.category == "roblox") app.show_page("rb_wrapped");
        return;
    }
    error_.clear();
    done_ = 0;
    total_ = 1;
    label_ = "Connecting to Roblox\xE2\x80\xA6";
    App* a = &app;
    scan_ = std::make_shared<roblox::RobloxScan>(ck, days(), [a, this](ScanMsg m) { a->post([this, m] { on_msg(m); }); });
    scan_->start();
    app.schedule_tick(50);
}

void RobloxUi::on_msg(const ScanMsg& m) {
    switch (m.kind) {
    case ScanMsg::Progress:
        done_ = m.done;
        total_ = m.total;
        label_ = m.label;
        break;
    case ScanMsg::Done: {
        bool first = !res_;
        res_ = m.result;
        scan_to_year();
        pics_.clear();
        done_ = total_ = 0;
        label_.clear();
        app.last_page["roblox"] = "rb_wrapped";
        refresh_all();
        if (app.category == "roblox") {
            if (first) {
                app.rebuild_sidebar();
                app.page_.clear();
            }
            app.show_page("rb_wrapped", false);
        } else {
            app.toast("Your Roblox Wrapped is ready. Open the Roblox tab.", glyph::CHECK, 6000);
        }
        break;
    }
    case ScanMsg::Error:
        error_ = m.error;
        app.toast("Roblox scan failed: " + m.error, glyph::WARN, 6000);
        break;
    case ScanMsg::Stopped:
        done_ = total_ = 0;
        label_.clear();
        app.toast("Scan stopped.", glyph::INFO);
        break;
    }
}

void RobloxUi::del() {
    std::error_code ec;
    fs::remove(roblox::result_path(), ec);
    for (auto& f : fs::directory_iterator(roblox::img_dir(), ec))
        if (f.path().extension() == ".png") fs::remove(f.path(), ec);
    res_.reset();
    scan_year_.reset();
    dirty_.insert("rb_wrapped");
    pics_.clear();
    app.toast("Roblox results deleted from this PC.", glyph::CHECK);
    app.last_page["roblox"] = "rb_wrapped";
    if (app.category == "roblox") {
        app.rebuild_sidebar();
        app.page_.clear();
        app.show_page("rb_wrapped", false);
    }
}

bool RobloxUi::update_view(bool hidden) {
    bool run = running();
    if (hidden) return false;
    std::string key = std::string("rb") + (run ? "1" : "0") + (res_ ? "1" : "0");
    if (key != app.btn_key_) {
        app.btn_key_ = key;
        if (run) app.btn_->update_look("Stop scan", Button::Danger, "", true);
        else app.btn_->update_look(res_ ? "Scan again" : "Start scan", Button::Primary, "", true);
    }
    float frac = (run && total_) ? std::min(1.0f, static_cast<float>(done_) / total_) : 0.0f;
    std::string log;
    if (run) log = std::to_string(static_cast<int>(frac * 100)) + "%  \xC2\xB7  " + label_;
    else if (!error_.empty()) log = error_;
    else if (res_) log = "Last scan " + ago((*res_)["when"].as_num());
    else log = file_year_ ? "From Roblox's file" : "Not scanned yet";
    std::string status = run ? "running" : (!error_.empty() ? "error" : "idle");
    app.status_lbl_->set_text(run ? "Scanning\xE2\x80\xA6" : (status == "error" ? "Error" : "Ready"));
    app.log_lbl_->set_text(log);
    if (app.dot_status_ != status || run) {
        app.dot_status_ = status;
        app.dot_->invalidate();
    }
    if (form_ && loader_) {
        std::string mode = run ? "load" : "form";
        if (gate_mode_ != mode) {
            gate_mode_ = mode;
            form_->visible = !run;
            loader_->visible = run;
            app.relayout();
        }
        if (run) {
            load_lbl_->set_text(log);
            if (load_frac_ != frac) {
                load_frac_ = frac;
                load_bar_->invalidate();
            }
        }
    }
    return run && anim().enabled;
}

void RobloxUi::signed_in() {
    error_.clear();
    if (card_in_ == !trim(app.v_rb.get()).empty()) return;
    dirty_.insert("rb_wrapped");
    if (app.category == "roblox" && app.page() == "rb_wrapped" && !running()) render("rb_wrapped");
}

void RobloxUi::refresh_all() {
    for (auto& p : rb_pages()) dirty_.insert(p.key);
    if (app.category == "roblox" && dirty_.count(app.page())) render(app.page());
}

void RobloxUi::on_show(const std::string& key) {
    if (dirty_.count(key)) render(key);
}

void RobloxUi::on_theme() {
    for (auto& p : rb_pages()) dirty_.insert(p.key);
    if (app.shell_ && app.category == "roblox" && dirty_.count(app.page())) render(app.page());
}

void RobloxUi::build_page(const std::string& key, Box* p) {
    if (key == "rb_wrapped") app.header(p, key, "Wrapped", "Your year on Roblox as a story, built brick by brick.");
    else if (key == "rb_robux") app.header(p, key, "Robux", "What you spent and earned, all of it.");
    else if (key == "rb_names") app.header(p, key, "Names", "Every name you went by, from when to when.");
    else if (key == "rb_bans") app.header(p, key, "Bans", "Bans and warnings: what for, where, and for how long.");
    else app.header(p, key, "Account", "Your account, when you sign in and what you play on.");
    boxes_[key] = col(p);
    dirty_.insert(key);
    render(key);
}

void RobloxUi::render(const std::string& key) {
    auto it = boxes_.find(key);
    if (it == boxes_.end() || !app.built(key)) return;
    dirty_.erase(key);
    Box* box = it->second;
    box->clear();
    if (key == "rb_wrapped") {
        form_ = loader_ = nullptr;
        load_lbl_ = nullptr;
        load_bar_ = nullptr;
        gate_mode_.clear();
    }
    if (key == "rb_wrapped") fill_wrapped(box);
    else if (key == "rb_robux") fill_robux(box);
    else if (key == "rb_names") fill_names(box);
    else if (key == "rb_bans") fill_bans(box);
    else {
        if (res_ && !trim(app.v_rb.get()).empty()) fill_overview(box, *res_);
        fill_sign_ins(box);
    }
    bump_layout_gen();
    app.relayout();
}

gfx::Image::Ptr RobloxUi::pic(const std::string& key, float px_dip) {
    if (!res_) return nullptr;
    std::string f = (*res_)["imgs"][key].str();
    if (f.empty()) return nullptr;
    int px = std::max(8, static_cast<int>(px_dip * app.scale() + 0.5f));
    std::string k = f + "@" + std::to_string(px);
    auto it = pics_.find(k);
    if (it != pics_.end()) return it->second;
    gfx::Image::Ptr out;
    if (auto im = gfx::Image::load_file((roblox::img_dir() / widen(f)).wstring()))
        out = key == "body" ? im : (im->square() ? im->square()->resized(px, px) : nullptr);
    pics_[k] = out;
    return out;
}

Widget* RobloxUi::game_pic(Widget* parent, int64_t id, float px, const std::string& name) {
    return parent->add<Avatar>(px, pic("g:" + std::to_string(id), 96), name, std::to_string(id), 0.22f);
}

void RobloxUi::fill_overview(Box* box, const Json& r) {
    const Json& u = r["user"];
    const Json& b = r["badges"];
    const Json& sp = r["robux"];
    double now = D(r["when"]);
    std::string name = u["display"].str(), handle = "@" + u["name"].str();
    std::string since = "Joined " + wrapped::fmt_date(D(u["created"])) + "  \xC2\xB7  " + years_of(D(u["created"]), now) + " on Roblox";
    auto body = pic("body", 200), head = pic("u:" + std::to_string(I(u["id"])), 96);
    bool prem = u["premium"].truthy();
    box->add<Banner>(206, wrapped::STORY_THEMES[5], [=](Canvas& c, RectF rr) {
        float x = rr.x + 30;
        if (head) {
            c.image(*head, {x, rr.y + 30, 64, 64}, 1.0f, 32);
        } else {
            c.fill_rrect({x, rr.y + 30, 64, 64}, 18, T().card2);
            paint_mark(c, {x + 16, rr.y + 46, 32, 32}, T().text);
        }
        if (body) c.image(*body, {rr.r() - 200, rr.y, 190, 190});
        float tw = rr.w - 60 - (body ? 200 : 0);
        c.text(name, with_size(F().h1, 26), {x, rr.y + 104, tw, 36}, T().text,
               HAlign::Left, VAlign::Top, false, true);
        c.text(handle + (prem ? "  \xC2\xB7  Premium" : ""), F().bodyb, {x, rr.y + 146, tw, 22},
               T().muted, HAlign::Left, VAlign::Top, false, true);
        c.text(since, F().small, {x, rr.y + 170, tw, 20}, T().faint, HAlign::Left,
               VAlign::Top, false, true);
    });
    int days = static_cast<int>(I(r["days"]));
    std::string per = days <= 0 ? "all time" : days >= 365 ? "this year" : "in " + std::to_string(days) + " days";
    app.wr->tiles(box, {
        {rbx(I(sp["spent"])), "Robux spent " + per, G(0xE8C7), Color::hex("#f59e0b")},
        {n(I(b["game_count"])), "games you got badges in", G(0xE774), Color::hex("#22c55e")},
        {n(I(b["count"])), "badges earned", G(0xE734), Color::hex("#a855f7")},
        {n(I(b["active_days"])), "days you earned a badge", G(0xE787), Color::hex("#06b6d4")},
        {n(I(r["counts"]["friends"])), "friends", G(0xE716), Color::hex("#3b82f6")},
        {u["robux"].is_null() ? std::string("?") : rbx(I(u["robux"])), "Robux right now", G(0xE8C7), Color::hex("#eab308")},
        {rbx(I(r["limiteds"]["rap"])), "limiteds worth (RAP)", G(0xE7B8), Color::hex("#ec4899")},
        {n(static_cast<int64_t>(r["groups"].size())), "groups", G(0xE902), Color::hex("#64748b")},
    });

    const Json &games = b["games"], &items = sp["items"];
    if (!games.empty()) {
        app.section(box, "Top games");
        Card* c = box->add<Card>();
        int64_t top = std::max<int64_t>(1, I(games[size_t(0)]["badges"]));
        for (size_t i = 0; i < games.size() && i < 5; ++i) {
            const Json& g = games[i];
            int64_t id = I(g["id"]);
            std::string gname = g["name"].str();
            app.wr->rank_row(c, static_cast<int>(i + 1), gname, n(I(g["days"])) + " days", n(I(g["badges"])) + " badges",
                             {{static_cast<float>(D(g["badges"]) / top), VIVID[(i + 1) % VIVID.size()]}},
                             [this, id, gname](Widget* w) { return game_pic(w, id, 40, gname); }, i > 0);
        }
    }
    if (!items.empty() && I(items[size_t(0)]["price"]) > 0) {
        app.section(box, "Biggest purchases");
        Card* c = box->add<Card>();
        int64_t top = I(items[size_t(0)]["price"]);
        for (size_t i = 0; i < items.size() && i < 5 && I(items[i]["price"]) > 0; ++i)
            app.wr->rank_row(c, static_cast<int>(i + 1), items[i]["name"].str(), items[i]["game"].str(), rbx(I(items[i]["price"])),
                             {{static_cast<float>(D(items[i]["price"]) / top), Color::hex("#f59e0b")}}, nullptr, i > 0);
    }
    std::vector<std::tuple<const char*, Color, std::string>> rows;
    if (I(sp["sold"]) > 0) rows.emplace_back(G(0xE825), Color::hex("#22c55e"), "Your own things sold for " + rbx(I(sp["sold"])) + ".");
    if (!b["rarest"].empty()) {
        const Json& x = b["rarest"][size_t(0)];
        rows.emplace_back(G(0xE734), Color::hex("#a855f7"), "Rarest badge: " + x["name"].str() + ", " + wrapped::fmt_f(D(x["rate"]), 2) + "% have it.");
    }
    if (I(b["streak"]) > 1) rows.emplace_back(G(0xE945), Color::hex("#f97316"), "Badges " + n(I(b["streak"])) + " days in a row.");
    if (const Json& past = r["past_names"]; !past.empty()) {
        std::vector<std::string> ns;
        for (auto& x : past.arr()) ns.push_back(x.str());
        rows.emplace_back(G(0xE70F), Color::hex("#ec4899"), "Your old names: " + join(ns, ", ") + ".");
    }
    if (I(r["counts"]["requests"]) > 0)
        rows.emplace_back(G(0xE8FA), Color::hex("#3b82f6"), n(I(r["counts"]["requests"])) + " friend requests you haven't answered.");
    if (!rows.empty()) {
        app.section(box, "More");
        app.wr->lines(box->add<Card>(), rows);
    }
}

}
