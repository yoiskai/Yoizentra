#include <windows.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstdlib>

#include "app/roblox_ui.h"
#include "app/wrapped_parts.h"
#include "core/format.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "platform/win.h"
#include "wrapped/roblox_takeout.h"
#include "wrapped/util.h"

namespace ly::app {

namespace {

const wchar_t* PRIVACY_PAGE = L"https://www.roblox.com/my/account#!/privacy";
const wchar_t* HELP_PAGE = L"https://en.help.roblox.com/hc/en-us/articles/40630460625556-Right-to-Access-Reports";
const Color RB_RED = Color::hex("#ef4444"), PAPER = Color::hex("#ffffff");

constexpr float PIC_W = 190, PIC_H = 112;

void frame_of(Canvas& c, RectF r) {
    c.fill_rrect(r, 10, T().card2);
    c.stroke_rrect(r, 10, T().line, 1);
}
void words(Canvas& c, const std::string& s, RectF r, Color col, float pt = 8.5f, HAlign h = HAlign::Left, bool bold = false) {
    c.text(s, with_size(bold ? F().bodyb : F().small, pt), r, col, h, VAlign::Middle);
}
void push_button(Canvas& c, const std::string& s, RectF r) {
    c.fill_rrect(r, 5, T().text);
    words(c, s, r, T().bg, 8.5f, HAlign::Center, true);
}
void bar_of(Canvas& c, float x, float y, float w) { c.fill_rrect({x, y, w, 5}, 2, T().line); }

void pic_settings(Canvas& c, RectF r) {
    frame_of(c, r);
    words(c, "Settings", {r.x + 12, r.y + 8, 100, 18}, T().text, 9, HAlign::Left, true);
    const char* rows[] = {"Account info", "Security", "Privacy"};
    for (int i = 0; i < 3; ++i) {
        float y = r.y + 34 + static_cast<float>(i) * 22;
        if (i == 2) c.fill_rrect({r.x + 8, y - 2, r.w - 16, 21}, 5, T().line);
        words(c, rows[i], {r.x + 16, y, 120, 17}, i == 2 ? T().text : T().faint, 8.5f, HAlign::Left, i == 2);
    }
}
void pic_request(Canvas& c, RectF r) {
    frame_of(c, r);
    words(c, "Account data, deactivation", {r.x + 12, r.y + 9, r.w - 20, 15}, T().muted, 8);
    words(c, "Request Account Data", {r.x + 12, r.y + 32, r.w - 20, 17}, T().text, 8.5f, HAlign::Left, true);
    bar_of(c, r.x + 12, r.y + 55, 120);
    push_button(c, "Request", {r.x + 12, r.b() - 36, r.w - 24, 24});
}
void pic_mail(Canvas& c, RectF r) {
    frame_of(c, r);
    RobloxUi::paint_mark(c, {r.x + 14, r.y + 14, 20, 20}, T().text);
    words(c, "Roblox", {r.x + 42, r.y + 12, 90, 14}, T().text, 8.5f, HAlign::Left, true);
    words(c, "Your data is ready", {r.x + 42, r.y + 25, 130, 14}, T().muted, 8);
    bar_of(c, r.x + 14, r.y + 52, 150);
    bar_of(c, r.x + 14, r.y + 63, 96);
    words(c, "7 days left", {r.x + 12, r.b() - 28, r.w - 24, 16}, RB_RED, 8.5f, HAlign::Left, true);
}
void pic_drop(Canvas& c, RectF r) {
    frame_of(c, r);
    RectF f{r.cx() - 21, r.y + 16, 42, 50};
    c.fill_rrect(f, 5, T().text);
    for (int i = 0; i < 5; ++i) c.fill_rect({f.cx() - (i % 2 ? 0.0f : 4.0f), f.y + 4 + static_cast<float>(i) * 4, 4, 4}, T().bg);
    words(c, "ZIP", {f.x, f.y + 27, f.w, 18}, T().bg, 9, HAlign::Center, true);
    words(c, "access-results.zip", {r.x, r.b() - 34, r.w, 18}, T().muted, 8.5f, HAlign::Center);
}

}

void RobloxUi::load_year() {
    std::string text;
    Json j;
    if (read_file(roblox::takeout_path(), text) && Json::try_parse(text, j) && j["v"].as_int() == 1 && j["hours"].size() == 24)
        file_year_ = std::make_shared<const Json>(std::move(j));
    scan_to_year();
}

void RobloxUi::start() {
    if (std::getenv("YOIZENTRA_RBW_GUIDE")) {
        guide_ = true;
        render_wrapped();
    }
    if (const wchar_t* f = _wgetenv(L"YOIZENTRA_RBW_FILE")) app.after(900, [this, p = fs::path(f)] { import_file(p); });
    else if (std::getenv("YOIZENTRA_RBW")) app.after(900, [this] { play(file_year_ ? file_year_ : scan_year_); });
}

void RobloxUi::scan_to_year() {
    Json j = res_ ? roblox::year_from_scan(*res_) : Json();
    scan_year_ = j.is_null() ? nullptr : std::make_shared<const Json>(std::move(j));
}

void RobloxUi::import_file(const fs::path& file) {
    if (file_busy_) return;
    file_busy_ = true;
    file_err_.clear();
    render_wrapped();
    app.bg([this, file] {
        std::string err;
        Json j;
        try {
            j = roblox::read_takeout(file, err);
            if (!j.is_null()) {
                roblox::dress_takeout(j);
                if (!write_atomic(roblox::takeout_path(), j.dump())) log_line("roblox: couldn't save the wrapped");
            }
        } catch (const std::exception& e) {
            log_line(std::string("roblox: wrapped: ") + e.what());
            j = Json();
            err = "Couldn't read this file.";
        }
        auto got = j.is_null() ? nullptr : std::make_shared<const Json>(std::move(j));
        app.post([this, got, err, file] {
            file_busy_ = false;
            file_err_ = err;
            if (got) {
                file_year_ = got;
                file_left_ = file;
                guide_ = false;
                new_data();
            }
            render_wrapped();
            if (got && app.category == "roblox" && app.page() == "rb_wrapped") play(file_year_);
        });
    });
}

void RobloxUi::choose_file() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))) || !d) return;
    COMDLG_FILTERSPEC types[] = {{L"Roblox data (.zip)", L"*.zip"}};
    d->SetFileTypes(1, types);
    d->SetTitle(L"The file Roblox gave you");
    IShellItem* dir = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(downloads_folder(L"").parent_path().c_str(), nullptr, IID_PPV_ARGS(&dir)))) {
        d->SetDefaultFolder(dir);
        dir->Release();
    }
    if (SUCCEEDED(d->Show(app.hwnd()))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it)) && it) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                import_file(p);
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    d->Release();
}

void RobloxUi::new_data() {
    for (auto it = pics_.begin(); it != pics_.end();) it = it->first.rfind("file:", 0) == 0 ? pics_.erase(it) : std::next(it);
    money_open_ = games_all_ = names_all_ = false;
    buys_shown_ = 30;
    refresh_all();
    app.gate("roblox");
}

void RobloxUi::forget_file() {
    app.cancel(armed_timer_);
    if (!armed_) {
        armed_ = true;
        armed_timer_ = app.after(4000, [this] {
            armed_timer_ = 0;
            armed_ = false;
            render_wrapped();
        });
        render_wrapped();
        return;
    }
    armed_ = false;
    std::error_code ec;
    fs::remove(roblox::takeout_path(), ec);
    if (ec) return app.toast("Couldn't delete it.", glyph::WARN);
    for (auto& f : fs::directory_iterator(roblox::takeout_img_dir(), ec))
        if (f.path().extension() == ".png") fs::remove(f.path(), ec);
    file_year_.reset();
    new_data();
    render_wrapped();
    app.toast("Deleted. The file from Roblox is still where you saved it.", glyph::CHECK);
}

void RobloxUi::render_wrapped() {
    dirty_.insert("rb_wrapped");
    if (app.shell_ && app.page() == "rb_wrapped") render("rb_wrapped");
}

void RobloxUi::guide(Box* b) {
    auto step = [&](int n, const std::string& title, const std::string& text, void (*pic)(Canvas&, RectF)) {
        Card* c = b->add<Card>(16);
        c->margin.b = 8;
        Box* r = ui::row(c, 16);
        r->cross = Align::Center;
        r->add<Painter>(30, 30, [n](Canvas& cv, RectF rr) {
            cv.fill_rrect(rr, 15, T().text);
            cv.text(std::to_string(n), F().bodyb, rr, T().bg, HAlign::Center, VAlign::Middle);
        });
        Box* t = col(r);
        t->flex = 1;
        app.label(t, title, F().bodyb, Ink(&Theme::text), true);
        app.label(t, text, F().small, Ink(&Theme::muted), true)->margin.t = 4;
        r->add<Painter>(PIC_W, PIC_H, pic);
        return t;
    };
    Box* t = step(1, "Open your Roblox privacy settings", "It opens in your browser. Sign in there if Roblox asks. Your account needs a verified e-mail address.", pic_settings);
    Box* go = ui::row(t, 8);
    go->margin.t = 12;
    go->add<Button>("Open the page", [] { platform::open_url(PRIVACY_PAGE); }, Button::Primary, nullptr, 34);
    go->add<Button>("Roblox's own help", [] { platform::open_url(HELP_PAGE); }, Button::Ghost, nullptr, 34);
    step(2, "Press Request Account Data",
         "It's under \"Account data, deactivation & deletion\". Press Request there. Careful: deactivating and deleting the account are in the same place, leave those alone.",
         pic_request);
    step(3, "Wait for Roblox to write to you", "They put the file together, and may ask you to prove it's you. The download link works for 7 days after it's sent.", pic_mail);
    step(4, "Download it and drop it here", "Leave the .zip as it is, there's no need to unpack it. When your Wrapped is made, delete the file.", pic_drop);
}

void RobloxUi::scan_card(Box* b) {
    Card* c = b->add<Card>(22);
    c->margin.b = 8;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(52, 52, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 14, T().card2);
        paint_mark(cv, rr.inset(14), T().text);
    });
    Box* t = col(r);
    t->flex = 1;
    bool in = !trim(app.v_rb.get()).empty();
    card_in_ = in;
    app.label(t, scan_year_ ? "Scan again" : in ? "Scan your account" : "Sign in and scan", F().h2);
    app.label(t, std::string(in ? "You're signed in. " : "") + "The quick way: your purchases, badges and friends. It only reads, it never buys or changes anything. For a better Wrapped use the data file below.", F().small,
              Ink(&Theme::muted), true)->margin.t = 2;
    if (!in) r->add<Button>("Log in with Roblox", [this] { app.roblox_login(); }, file_year_ ? Button::Secondary : Button::Primary, "\xEE\xA3\x97", 38);

    Box* f = col(c);
    form_ = f;
    if (!in) {
        app.label(f, "Or paste your .ROBLOSECURITY cookie", F().small, Ink(&Theme::muted))->margin.t = 16;
        auto* fld = f->add<Field>(&app.v_rb, true);
        fld->fixed_w = -1;
        fld->margin.t = 6;
    }
    app.row(f, "How far back", "Counted back from today.",
            std::make_unique<Segmented>(&app.v_rb_days, std::vector<std::pair<std::string, std::string>>{
                                                             {"30", "30 days"}, {"90", "3 months"}, {"365", "1 year"}, {"all", "All time"}}));
    Box* go = ui::row(f, 8);
    go->margin.t = 16;
    go->add<Button>(scan_year_ ? "Scan again" : "Start scan", [this] { toggle(); }, scan_year_ || file_year_ ? Button::Secondary : Button::Primary, glyph::SEARCH, 38);
    if (scan_year_) go->add<Button>("Delete results", [this] { app.post([this] { del(); }); }, Button::Ghost, nullptr, 38);

    Box* l = col(c);
    l->visible = false;
    loader_ = l;
    load_lbl_ = app.label(l, "", F().small, Ink(&Theme::muted), true);
    load_lbl_->margin.t = 18;
    load_bar_ = l->add<Painter>(-1, 8, [this](Canvas& cv, RectF rr) { paint_bar(cv, rr, {{load_frac_, RB_RED}}); });
    load_bar_->align = Align::Fill;
    load_bar_->margin.t = 8;
    auto* stop = l->add<Button>("Cancel", [this] { toggle(); }, Button::Secondary, nullptr, 34);
    stop->align = Align::Start;
    stop->margin.t = 14;
}

void RobloxUi::warning(Box* b) {
    Card* c = b->add<Card>(18);
    c->margin.b = 8;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(44, 44, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 12, RB_RED);
        cv.text(glyph::WARN, gfx::Font{gfx::icon_family(), 18, 400}, rr, PAPER, HAlign::Center, VAlign::Middle);
    });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, "Never send this file to anyone", F().h2, Ink(RB_RED), true);
    app.label(t, "It can hold your IP addresses, phone number, e-mail, date of birth, payments and every sign-in. With that, someone can find you or try to take your account.",
              F().body, Ink(&Theme::text), true)->margin.t = 4;
    app.label(t, "Whoever asks you for it is up to no good: a friend, a \"Roblox admin\", or someone saying they're from Yoizentra. Nobody needs it.",
              F().small, Ink(&Theme::muted), true)->margin.t = 6;
}

void RobloxUi::slim(Box* b) {
    Card* c = b->add<Card>(18);
    c->margin.b = 8;
    app.label(c, "Worried? Take out what isn't needed", F().bodyb);
    app.label(c, "Before you drop it here, open the .zip in Windows, as if it was a folder, and delete everything except the files with these names. Yoizentra doesn't use the rest.",
              F().small, Ink(&Theme::muted), true)->margin.t = 2;
    const std::pair<const char*, const char*> keep[] = {{"virtual-economy-transactions", "what you bought"}, {"user", "your name, and since when you're there"}, {"login-history", "when you sign in"},
                                                        {"user-robux-earnings", "what you earned"}, {"previous-display-names", "your old names"}, {"previous-usernames", "your old names"},
                                                        {"billing-history", "what you paid in real money"}, {"moderation-history", "warnings and bans"}, {"device-history", "what you play on"}, {"user-group-payouts", "which group paid you"}};
    bool first = true;
    for (auto& [file, what] : keep) {
        Box* r = ui::row(c, 12);
        r->margin.t = first ? 12.0f : 5.0f;
        first = false;
        app.label(r, file, F().small)->flex = 1;
        app.label(r, what, F().small, Ink(&Theme::muted))->flex = 1;
    }
    app.label(c, "You can delete any of these too. What you take out simply isn't in the story.", F().small, Ink(&Theme::faint), true)->margin.t = 12;
}

void RobloxUi::drop(Box* b) {
    Card* c = b->add<Card>(22);
    c->margin.b = 8;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(44, 44, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 12, T().card2);
        cv.text("\xEE\xA2\x98", gfx::Font{gfx::icon_family(), 18, 400}, rr, T().text, HAlign::Center, VAlign::Middle);
    });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, file_busy_ ? "Counting your year\xE2\x80\xA6" : file_year_ ? "Got a newer file? Drop it here" : "Drop the file here", F().bodyb);
    app.label(t, "The .zip from Roblox, just as it is.", F().small, Ink(&Theme::muted), true)->margin.t = 2;
    if (!file_busy_)
        r->add<Button>("Choose file", [this] { app.post([this] { choose_file(); }); }, file_year_ ? Button::Secondary : Button::Primary, glyph::FOLDER, 36);
    if (!file_err_.empty()) app.label(c, file_err_, F().small, Ink(DANGER), true)->margin.t = 12;
    app.label(c, "It's read on this PC and never sent anywhere. The parts with your IP addresses, e-mail, phone and ID aren't even opened. For the pictures and names of games, Roblox is asked by their public numbers, and yours.",
              F().small, Ink(&Theme::faint), true)->margin.t = 12;
}

void RobloxUi::ready_card(Box* b, std::shared_ptr<const Json> year) {
    const Json& w = *year;
    const bool file = w["from"].str() == "file";
    Card* c = b->add<Card>(22);
    c->margin.b = 8;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(52, 52, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 14, Color::hex("#0e0f12"));
        paint_mark(cv, rr.inset(14), PAPER);
    });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, file ? "Your year, from Roblox's file" : "Your year, from the scan", F().h2);
    std::string when = w["days"].as_int() <= 0 ? "All time, up to " + local_time_str("%d %b %Y", w["until"].as_num())
                                               : local_time_str("%d %b %Y", w["since"].as_num()) + " to " + local_time_str("%d %b %Y", w["until"].as_num());
    std::string who = w["user"]["name"].str().empty() ? "" : "@" + w["user"]["name"].str() + "  \xC2\xB7  ";
    app.label(t, who + when, F().small, Ink(&Theme::muted))->margin.t = 2;
    r->add<Button>("Play", [this, year] { app.post([this, year] { play(year); }); }, Button::Primary, glyph::PLAY, 40);

    Box* s = ui::row(c, 12);
    s->margin.t = 20;
    s->cross = Align::Start;
    std::vector<std::pair<const char*, int64_t>> stats = {{"Robux spent", w["spent"].as_int()}, {"purchases", w["count"].as_int()}};
    if (file) {
        stats.emplace_back("days signed in", w["login_days"].as_int());
        stats.emplace_back("Robux earned", w["earned"]["total"].as_int());
    } else {
        stats.emplace_back("badges", w["badges"]["count"].as_int());
        stats.emplace_back("friends", w["friends"].as_int());
    }
    for (auto& [label, value] : stats) {
        Box* k = col(s);
        k->flex = 1;
        app.label(k, commas(value), F().h2);
        app.label(k, label, F().small, Ink(&Theme::muted));
    }
}

void RobloxUi::fill_wrapped(Box* b) {
    add_preview(b);
    if (file_year_) ready_card(b, file_year_);
    if (scan_year_) ready_card(b, scan_year_);

    if (file_year_ && !file_left_.empty()) {
        Card* c = b->add<Card>(18);
        c->margin.b = 8;
        Box* r = ui::row(c, 16);
        r->cross = Align::Center;
        Box* t = col(r);
        t->flex = 1;
        app.label(t, "You don't need the file any more", F().bodyb);
        app.label(t, "Your Wrapped is saved. " + narrow(file_left_.filename().wstring()) + " is full of private things, so better not to keep it.", F().small,
                  Ink(&Theme::muted), true)->margin.t = 2;
        r->add<Button>("Move to Recycle Bin", [this] {
            app.post([this] {
                bool ok = platform::to_recycle_bin(file_left_.wstring());
                app.toast(ok ? "Moved. Empty the Recycle Bin to get rid of it for good." : "Couldn't move it. Is it open somewhere?", ok ? glyph::CHECK : glyph::WARN, 5000);
                if (ok) file_left_.clear();
                render_wrapped();
            });
        }, Button::Secondary, nullptr, 34);
    }

    app.section(b, "From your account");
    scan_card(b);
    app.section(b, "From Roblox's data file");
    if (!file_year_) {
        Card* c = b->add<Card>(22);
        c->margin.b = 8;
        app.label(c, "Optional, but worth it", F().h2);
        app.label(c, "Roblox lets you download what it knows about you. It takes longer to get, but the story is better: it also has when you sign in, your old names, your bans, what you earned and where your Robux went. You don't have to sign in here for it. It always covers the last year.",
                  F().small, Ink(&Theme::muted), true)->margin.t = 2;
    }
    warning(b);
    slim(b);
    drop(b);
    Box* foot = ui::row(b, 8);
    foot->margin.t = 4;
    foot->margin.b = 12;
    foot->add<Button>(guide_ ? "Hide the guide" : "How to get the file", [this] {
        app.post([this] {
            guide_ = !guide_;
            render_wrapped();
        });
    }, Button::Secondary, nullptr, 34);
    if (file_year_)
        foot->add<Button>(armed_ ? "Press again to delete" : "Delete this Wrapped", [this] { app.post([this] { forget_file(); }); },
                          armed_ ? Button::Danger : Button::Ghost, nullptr, 34);
    if (guide_) guide(b);
}

}
