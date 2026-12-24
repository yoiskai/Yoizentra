#include <windows.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstdlib>

#include "app/tiktok_ui.h"
#include "core/format.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "platform/win.h"
#include "tiktok/takeout.h"
#include "wrapped/util.h"

namespace ly::app {

namespace {

const wchar_t* DATA_PAGE = L"https://www.tiktok.com/setting/download-your-data";
const Color TT_RED = Color::hex("#fe2c55");

constexpr float PIC_W = 190, PIC_H = 112;

void pic_frame(Canvas& c, RectF r) {
    c.fill_rrect(r, 10, T().card2);
    c.stroke_rrect(r, 10, T().line, 1);
}
void pic_text(Canvas& c, const std::string& s, RectF r, Color col, float pt = 8.5f, HAlign h = HAlign::Left, bool bold = false) {
    gfx::Font f = with_size(bold ? F().bodyb : F().small, pt);
    c.text(s, f, r, col, h, VAlign::Middle);
}
void pic_check(Canvas& c, float x, float y) {
    c.fill_rrect({x, y, 12, 12}, 3, TT_RED);
    c.text(glyph::CHECK, gfx::Font{gfx::icon_family(), 8, 400}, {x, y, 12, 12}, Color::hex("#ffffff"), HAlign::Center, VAlign::Middle);
}
void pic_button(Canvas& c, const std::string& s, RectF r) {
    c.fill_rrect(r, 5, TT_RED);
    pic_text(c, s, r, Color::hex("#ffffff"), 8.5f, HAlign::Center, true);
}
void pic_tabs(Canvas& c, RectF r, int on) {
    float w = (r.w - 24) / 2;
    const char* names[] = {"Request data", "Download data"};
    for (int i = 0; i < 2; ++i) {
        RectF t{r.x + 12 + static_cast<float>(i) * w, r.y + 10, w, 18};
        pic_text(c, names[i], t, i == on ? T().text : T().faint, 8.5f, HAlign::Center, i == on);
        c.fill_rect({t.x, t.b() + 3, w, i == on ? 2.0f : 1.0f}, i == on ? T().text : T().line);
    }
}

void pic_open(Canvas& c, RectF r) {
    pic_frame(c, r);
    c.fill_rrect({r.x + 12, r.y + 12, r.w - 24, 20}, 10, T().field);
    pic_text(c, "tiktok.com/setting", {r.x + 24, r.y + 12, r.w - 48, 20}, T().muted);
    TikTokUi::paint_mark(c, {r.x + 14, r.y + 50, 24, 24}, T().text);
    pic_text(c, "Download TikTok data", {r.x + 46, r.y + 44, r.w - 52, 18}, T().text, 8.5f, HAlign::Left, true);
    c.fill_rrect({r.x + 46, r.y + 68, 104, 5}, 2, T().line);
    c.fill_rrect({r.x + 46, r.y + 79, 74, 5}, 2, T().line);
}
void pic_pick(Canvas& c, RectF r) {
    pic_frame(c, r);
    for (int i = 0; i < 2; ++i) {
        float x = r.x + 14 + static_cast<float>(i) * 62, y = r.y + 18;
        c.stroke_ellipse(x + 6, y, 5.5f, 5.5f, i ? TT_RED : T().faint, 1.4f);
        if (i) c.fill_ellipse(x + 6, y, 3, 3, TT_RED);
        pic_text(c, i ? "JSON" : "TXT", {x + 17, y - 9, 44, 18}, i ? T().text : T().faint, 8.5f, HAlign::Left, i == 1);
    }
    c.fill_rect({r.x + 12, r.y + 33, r.w - 24, 1}, T().line);
    pic_text(c, "Select all", {r.x + 12, r.y + 38, r.w - 24, 16}, TT_RED, 8.5f, HAlign::Right, true);
    const char* rows[] = {"Your Activity", "Likes and Favorites", "Direct Messages"};
    for (int i = 0; i < 3; ++i) {
        float y = r.y + 56 + static_cast<float>(i) * 17;
        pic_text(c, rows[i], {r.x + 14, y - 2, 130, 16}, T().text, 8);
        pic_check(c, r.r() - 26, y);
    }
}
void pic_request(Canvas& c, RectF r) {
    pic_frame(c, r);
    pic_tabs(c, r, 0);
    pic_check(c, r.r() - 26, r.y + 45);
    c.fill_rrect({r.x + 14, r.y + 48, 90, 5}, 2, T().line);
    pic_button(c, "Request data", {r.x + 12, r.b() - 36, r.w - 24, 24});
}
void pic_download(Canvas& c, RectF r) {
    pic_frame(c, r);
    pic_tabs(c, r, 1);
    pic_text(c, "JSON file", {r.x + 14, r.y + 42, 90, 16}, T().text, 8.5f, HAlign::Left, true);
    pic_text(c, "Ready", {r.x + 12, r.y + 42, r.w - 24, 16}, GREEN, 8.5f, HAlign::Right);
    pic_button(c, "Download", {r.x + 12, r.b() - 36, r.w - 24, 24});
}

}

void TikTokUi::load_wrapped() {
    std::string text;
    Json j;
    if (read_file(tiktok::takeout_path(), text) && Json::try_parse(text, j) && j["total"].as_int() > 0 && j["hours"].size() == 24 &&
        !j["daily"].empty())
        wrap_ = std::make_shared<const Json>(std::move(j));
    if (const wchar_t* f = _wgetenv(L"YOIZENTRA_TTW_FILE")) app.after(900, [this, p = fs::path(f)] { import_wrapped(p); });
    else if (std::getenv("YOIZENTRA_TTW")) app.after(900, [this] { play_wrapped(); });
}

void TikTokUi::import_wrapped(const fs::path& file) {
    if (wrap_busy_) return;
    wrap_busy_ = true;
    wrap_err_.clear();
    refresh();
    app.bg([this, file] {
        std::string err;
        Json j;
        try {
            j = tiktok::read_takeout(file, err);
            if (!j.is_null() && !write_atomic(tiktok::takeout_path(), j.dump())) log_line("tiktok: couldn't save the wrapped");
        } catch (const std::exception& e) {
            log_line(std::string("tiktok: wrapped: ") + e.what());
            j = Json();
            err = "Couldn't read this file.";
        }
        auto got = j.is_null() ? nullptr : std::make_shared<const Json>(std::move(j));
        app.post([this, got, err] {
            wrap_busy_ = false;
            wrap_err_ = err;
            if (got) {
                wrap_ = got;
                wrap_guide_ = false;
            }
            refresh();
            if (got && app.category == "tiktok" && app.page() == "tt_wrapped") play_wrapped();
        });
    });
}

void TikTokUi::choose_takeout() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))) || !d) return;
    COMDLG_FILTERSPEC types[] = {{L"TikTok data (.zip, .json)", L"*.zip;*.json"}};
    d->SetFileTypes(1, types);
    d->SetTitle(L"The file TikTok gave you");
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
                import_wrapped(p);
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    d->Release();
}

void TikTokUi::forget_wrapped() {
    app.cancel(wrap_timer_);
    if (!wrap_armed_) {
        wrap_armed_ = true;
        wrap_timer_ = app.after(4000, [this] {
            wrap_timer_ = 0;
            wrap_armed_ = false;
            refresh();
        });
        refresh();
        return;
    }
    wrap_armed_ = false;
    std::error_code ec;
    fs::remove(tiktok::takeout_path(), ec);
    if (ec) return app.toast("Couldn't delete it.", glyph::WARN);
    wrap_.reset();
    refresh();
    app.toast("Deleted. Your TikTok file is still where you saved it.", glyph::CHECK);
}

void TikTokUi::wrapped_guide(Box* b) {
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
    Box* t = step(1, "Open TikTok's data page", "It opens in your browser. Sign in there if TikTok asks.", pic_open);
    auto* go = t->add<Button>("Open the page", [] { platform::open_url(DATA_PAGE); }, Button::Primary, nullptr, 34);
    go->align = Align::Start;
    go->margin.t = 12;
    step(2, "Choose JSON, then Select all",
         "The format has to be JSON, Yoizentra can't read the TXT one. With everything ticked you get every slide. \"Your Activity\" is the one it can't do without.",
         pic_pick);
    step(3, "Press Request data and wait", "TikTok puts the file together. That can take a few minutes or a few days, you can close the page meanwhile.", pic_request);
    step(4, "Download it", "Come back to the same page and open the Download data tab. The file is only there for a few days, so don't leave it too long.", pic_download);
}

void TikTokUi::wrapped_drop(Box* b, bool again) {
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
    app.label(t, wrap_busy_ ? "Counting your year\xE2\x80\xA6" : again ? "Got a newer file? Drop it here" : "Drop the file here", F().bodyb);
    app.label(t, "The .zip from TikTok, just as it is, or the .json inside it.", F().small, Ink(&Theme::muted), true)->margin.t = 2;
    if (!wrap_busy_)
        r->add<Button>("Choose file", [this] { app.post([this] { choose_takeout(); }); }, again ? Button::Secondary : Button::Primary, glyph::FOLDER, 36);
    if (!wrap_err_.empty()) app.label(c, wrap_err_, F().small, Ink(DANGER), true)->margin.t = 12;
    app.label(c, "It's read on this PC and never sent anywhere. Yoizentra keeps the counts, your top searches, the video you watched most often and the names of the people you write with most. Never what was said.",
              F().small, Ink(&Theme::faint), true)
        ->margin.t = 12;
}

void TikTokUi::fill_wrapped(Box* b) {
    if (!wrap_) {
        wrapped_guide(b);
        wrapped_drop(b, false);
        return;
    }
    const Json& w = *wrap_;
    Card* c = b->add<Card>(22);
    c->margin.b = 8;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(52, 52, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 14, Color::hex("#0b0b0e"));
        RectF m = rr.inset(13);
        paint_mark(cv, m.moved(-1.4f, -1.4f), Color::hex("#25f4ee"));
        paint_mark(cv, m.moved(1.4f, 1.4f), TT_RED);
        paint_mark(cv, m, Color::hex("#ffffff"));
    });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, "Your year is ready", F().h2);
    std::string who = w["user"].str().empty() ? "" : "@" + w["user"].str() + "  \xC2\xB7  ";
    app.label(t, who + local_time_str("%d %b %Y", w["since"].as_num()) + " to " + local_time_str("%d %b %Y", w["until"].as_num()), F().small, Ink(&Theme::muted))->margin.t = 2;
    r->add<Button>("Play", [this] { app.post([this] { play_wrapped(); }); }, Button::Primary, glyph::PLAY, 40);

    Box* s = ui::row(c, 12);
    s->margin.t = 20;
    s->cross = Align::Start;
    const std::pair<const char*, std::string> stats[] = {{"videos", commas(w["total"].as_int())},
                                                         {"watched", wrapped::fmt_hm(w["secs"].as_num())},
                                                         {"days in a row", commas(w["streak"].as_int())},
                                                         {"likes", commas(w["likes"].as_int())}};
    for (auto& [label, value] : stats) {
        Box* k = col(s);
        k->flex = 1;
        app.label(k, value, F().h2);
        app.label(k, label, F().small, Ink(&Theme::muted));
    }

    wrapped_drop(b, true);
    Box* foot = ui::row(b, 8);
    foot->margin.t = 4;
    foot->margin.b = 12;
    foot->add<Button>(wrap_guide_ ? "Hide the guide" : "How to get the file", [this] {
        app.post([this] {
            wrap_guide_ = !wrap_guide_;
            refresh();
        });
    }, Button::Secondary, nullptr, 32);
    foot->add<Button>(wrap_armed_ ? "Press again to delete" : "Delete my Wrapped", [this] { app.post([this] { forget_wrapped(); }); },
                      wrap_armed_ ? Button::Danger : Button::Ghost, nullptr, 32);
    if (wrap_guide_) wrapped_guide(b);
}

}
