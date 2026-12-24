#include <algorithm>
#include <cstdlib>
#include <map>

#include <windows.h>
#include <shellapi.h>

#include "app/wrapped_parts.h"
#include "app/wrapped_ui.h"
#include "core/app_info.h"
#include "core/format.h"
#include "core/paths.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "discord/api.h"
#include "net/http.h"
#include "platform/win.h"
#include "wrapped/scan.h"
#include "wrapped/wiper.h"

namespace ly::app {

using namespace wrapped;

namespace {

constexpr size_t FEED_SHOWN = 5;
constexpr size_t FEED_MAX = FEED_SHOWN + 1;
constexpr float FEED_ROW = 40;
constexpr float PICK_ROW = 54;
constexpr size_t PICK_SHOWN = 10;
constexpr size_t HIST_SHOWN = 5;

Json search_req(const std::string& tok, const std::string& method, const std::string& path, const Json& body) {
    for (int tries = 0; tries < 20; ++tries) {
        net::Request rq;
        rq.method = method;
        rq.url = std::string(DISCORD_API) + path;
        rq.headers = {{"Authorization", clean_token(tok)}, {"User-Agent", BROWSER_UA}};
        rq.timeout_ms = 25000;
        if (!body.is_null()) {
            rq.headers.emplace_back("Content-Type", "application/json");
            rq.body = body.dump();
        }
        net::Response r;
        try {
            r = net::send(rq);
        } catch (const net::NetError&) {
            sleep_s(2);
            continue;
        }
        if (r.status == 401) throw AuthError();
        if (r.status == 429 || r.status == 202) {
            Json j;
            double w = 2;
            if (Json::try_parse(r.body, j) && j.is_object()) w = j["retry_after"].as_num(2.0);
            sleep_s(std::min(30.0, w + 0.4));
            continue;
        }
        if (r.status >= 400) return Json();
        sleep_s(0.45);
        Json out;
        if (!Json::try_parse(r.body, out)) return Json();
        return out;
    }
    return Json();
}

struct ChatRow {
    std::string id, name, sub, uid, last;
    bool ok = false;
    bool wrote = false;
};
ChatRow chat_row(const Json& c) {
    ChatRow it;
    const Json& rec = c["recipients"];
    it.id = id_of(c["id"]);
    int64_t t = c["type"].as_int(-1);
    if (t == 1) {
        if (rec.empty()) return it;
        it.uid = id_of(rec[size_t(0)]["id"]);
        it.name = user_label(rec[size_t(0)]);
        it.sub = "@" + rec[size_t(0)]["username"].str();
    } else if (t == 3) {
        std::vector<std::string> names;
        for (auto& u : rec.arr()) names.push_back(user_label(u));
        it.name = c["name"].str();
        if (it.name.empty()) it.name = names.empty() ? "Group" : join(names, ", ");
        it.sub = "Group  \xC2\xB7  " + std::to_string(rec.size() + 1) + " people";
    } else {
        return it;
    }
    it.last = id_of(c["last_message_id"]);
    double ts = snowflake_time(c["last_message_id"]);
    if (ts > 0) it.sub += "  \xC2\xB7  last message " + fmt_date(ts);
    it.ok = !it.id.empty();
    return it;
}

std::string count_text(int64_t mine, int64_t theirs, bool counted) {
    if (mine < 0) return counted ? "" : "Counting messages\xE2\x80\xA6";
    return "You " + commas(mine) + "  \xC2\xB7  them " + (theirs < 0 ? std::string("?") : commas(theirs));
}

std::string reopen_dm(const std::string& tok, const std::string& uid) {
    Json body = Json::object();
    body["recipient_id"] = uid;
    auto r = net::send_json("POST", std::string(DISCORD_API) + "/users/@me/channels", body,
                            {{"Authorization", clean_token(tok)}, {"User-Agent", BROWSER_UA}}, 10000);
    if (r.status == 401) throw AuthError();
    if (!r.ok()) return "";
    Json j;
    return Json::try_parse(r.body, j) ? id_of(j["id"]) : "";
}

void open_in_discord(const std::string& cid) {
    std::wstring app_url = widen("discord://-/channels/@me/" + cid);
    auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", app_url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (r <= 32) {
        std::wstring web = widen("https://discord.com/channels/@me/" + cid);
        ShellExecuteW(nullptr, L"open", web.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

std::string about(double secs) {
    if (secs < 60) return "under a minute";
    int64_t m = static_cast<int64_t>(secs / 60.0 + 0.5);
    if (m < 10) return "about " + std::to_string(m) + " min";
    if (m < 60) return "about " + std::to_string((m + 2) / 5 * 5) + " min";
    int64_t r = (m + 5) / 10 * 10;
    std::string o = "about " + std::to_string(r / 60) + " h";
    if (r % 60) o += " " + std::to_string(r % 60) + " min";
    return o;
}

std::string when(double ts) { return ts > 0 ? local_time_str("%d %b %Y, %H:%M", ts) : ""; }

std::string digits_of(const std::string& raw) {
    std::string id;
    for (char c : raw)
        if (c >= '0' && c <= '9') id += c;
        else if (c == '/') id.clear();
    return id;
}

fs::path export_dir() { return downloads_folder(L" Discord"); }

std::string file_safe(const std::string& s) {
    std::string o;
    for (char c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        bool bad = u < 32 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos;
        o += bad ? '_' : c;
    }
    o = trim(o);
    return o.empty() ? "chat" : u8_head(o, 60);
}

fs::path export_run(const Json& r) {
    std::string kind = r["kind"].str(), chat = r["chat"].str();
    std::string title = kind == "dm" ? "DMs with " + chat : chat;
    std::string only = wipe_what_label(r["what"].str());
    std::string t = "Deleted messages\r\n";
    t += title + "\r\n";
    t += "Chat ID: " + r["id"].str() + "\r\n";
    t += "When: " + when(r["at"].as_num()) + "\r\n";
    if (!only.empty()) t += "Only: " + only + "\r\n";
    t += "Deleted: " + commas(r["deleted"].as_int());
    if (r["failed"].as_int()) t += "  \xC2\xB7  kept: " + commas(r["failed"].as_int());
    if (r["secs"].as_num() >= 1) t += "  \xC2\xB7  took " + fmt_duration(r["secs"].as_num());
    std::string stt = r["status"].str();
    if (stt == "stopped") t += "  \xC2\xB7  stopped";
    else if (stt == "error") t += "  \xC2\xB7  didn't finish";
    t += "\r\n\r\n";
    for (auto& it : r["items"].arr()) {
        t += "[" + when(it["ts"].as_num()) + "]  " + it["t"].str();
        if (it.contains("err")) t += "   (kept: " + it["err"].str() + ")";
        t += "\r\n";
    }
    int64_t listed = static_cast<int64_t>(r["items"].size());
    int64_t all = r["deleted"].as_int() + r["failed"].as_int();
    if (all > listed) t += "\r\nand " + commas(all - listed) + " more (only the first " + commas(listed) + " are kept)\r\n";
    fs::path dir = export_dir();
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string day = local_time_str("%Y-%m-%d %H-%M", r["at"].as_num());
    fs::path f = dir / widen("Deleted " + file_safe(title) + " " + day + ".txt");
    std::string bytes = "\xEF\xBB\xBF" + t;
    return write_file(f, bytes) ? f : fs::path();
}

}

bool WrappedUi::wipe_running() const { return d->wipe && d->wipe->alive(); }

std::pair<std::string, std::string> WrappedUi::rpc_status() const {
    if (wipe_running()) {
        std::string what = wipe_what_label(app.v_dc_what.get());
        std::string head = what.empty() ? "Deleting messages" : "Deleting " + what;
        if (d->wipe_total > 0) return {head, commas(d->wipe_del) + " of " + commas(d->wipe_total) + " deleted"};
        return {head, d->wipe_del ? commas(d->wipe_del) + " deleted" : "Getting started"};
    }
    if (d->running()) return {"Making Discord Wrapped", d->ex_msgs ? commas(d->ex_msgs) + " messages read" : "Reading chats"};
    if (d->who_running()) return {"Looking someone up", "Reading their messages"};
    if (d->save_busy) return {"Saving a profile", "Avatar and banner"};
    return {};
}

void WrappedUi::page_delete(Box* p) {
    app.header(p, "wr_delete", "Delete messages", "Your own messages in one chat, removed one by one at a safe pace.");
    if (d->wipe_hist.is_null()) d->wipe_hist = load_wipe_history();
    pick_refresh();
    if (std::getenv("YOIZENTRA_WIPE_DEMO") && !wipe_running() && d->wipe_feed.empty()) {
        d->wipe_chat = "Alex";
        d->wipe_label = "Deleting\xE2\x80\xA6";
        d->wipe_live = true;
        d->wipe_demo = true;
        d->wipe_open.insert(0);
        d->wipe_del = 412;
        d->wipe_fail = 1;
        d->wipe_total = 1280;
        d->wipe_rate = 48;
        d->wipe_eta = 1080;
        const char* t[] = {"haha no way", "ok see you at 8", "[IMG_2041.png]", "who's on tonight?", "gg",
                           "i'll send it later", "lmaooo", "wait what"};
        double now = unix_now();
        if (std::string(std::getenv("YOIZENTRA_WIPE_DEMO")) == "pick") {
            d->pick_open = true;
            d->pick_items = {{"1", "Alex", "@alex  \xC2\xB7  last message 13 Dec 2026", "11"},
                             {"2", "Weekend squad", "Group  \xC2\xB7  5 people  \xC2\xB7  last message 10 Dec 2026", ""},
                             {"3", "Sam", "@sam_  \xC2\xB7  friend, chat closed", "33"}};
            app.v_dc_what.set("voice");
            for (int i = 0; i < 140; ++i) {
                Impl::PickItem it;
                it.id = std::to_string(100 + i);
                it.uid = i % 5 == 4 ? "" : std::to_string(1000 + i);
                it.name = (it.uid.empty() ? "Group " : "Person ") + std::to_string(i + 1);
                it.sub = it.uid.empty() ? "Group  \xC2\xB7  4 people" : "@person" + std::to_string(i + 1) + "  \xC2\xB7  last message 2 Mar 2024";
                it.is_friend = i % 5 == 0;
                it.counted = i % 7 != 6;
                if (it.counted) {
                    it.mine = i % 5 == 2 ? 0 : 12 * i + 1;
                    it.theirs = 9 * i + 3;
                }
                d->pick_items.push_back(it);
            }
            if (const char* cat = std::getenv("YOIZENTRA_WIPE_CAT")) app.v_dc_cat.set(cat);
        }
        for (int i = 0; i < 8; ++i) d->wipe_feed.push_back({t[i], now - 86400.0 * (30 + i * 3), i != 5, i == 5 ? "Cannot edit a message in an archived thread" : ""});
    }
    Card* q = p->add<Card>();
    app.eyebrow(q, "Which chat");
    Box* qr = ui::row(q, 10);
    qr->margin.t = 10;
    auto* fld = qr->add<Field>(&app.v_dc_del);
    fld->placeholder = "Chat ID or a friend's user ID";
    fld->flex = 1;
    fld->fixed_w = -1;
    fld->on_enter_key = [this] { wipe_click(); };
    qr->add<Button>("Choose chat", [this] { open_picker(); }, Button::Secondary, nullptr, 38);
    d->wipe_btn_box = ui::row(qr, 0);
    d->picked_lbl = app.label(q, "", F().small, Ink(&Theme::muted));
    d->picked_lbl->margin.t = 8;
    d->pick_box = col(q);
    d->pick_list_box = nullptr;
    d->pick_sv = nullptr;
    if (!d->pick_watch) {
        d->pick_watch = true;
        app.v_dc_pick.watch_forever([this] { fill_pick_list(); });
        app.v_dc_cat.watch_forever([this] { fill_pick_list(); });
        app.v_dc_del.watch_forever([this] { show_picked(); });
    }
    if (app.v_dc_what.get().empty()) app.v_dc_what.set("all");
    if (app.v_dc_cat.get().empty()) app.v_dc_cat.set("all");
    app.eyebrow(q, "What to delete")->margin.t = 16;
    Box* wr = ui::row(q, 0);
    wr->margin.t = 10;
    wr->add<Segmented>(&app.v_dc_what, std::vector<std::pair<std::string, std::string>>{
                                           {"all", "All"}, {"voice", "Voice messages"}, {"images", "Images"}, {"links", "Links"}});
    app.label(q, "Only your messages are deleted. A user ID means your DMs with them.", F().small,
              Ink(&Theme::faint), true)
        ->margin.t = 12;
    show_picked();
    fill_picker();
    d->wipe_box = col(p);
    d->wipe_hist_box = col(p);
    fill_wipe();
    fill_wipe_history();
}

void WrappedUi::wipe_button() {
    Box* b = d->wipe_btn_box;
    if (!b) return;
    b->clear();
    if (wipe_running())
        b->add<Button>("Stop", [this] { wipe_click(); }, Button::Secondary, nullptr, 38);
    else
        b->add<Button>(d->wipe_armed ? "Sure? Click again" : "Delete", [this] { wipe_click(); }, Button::Danger,
                       nullptr, 38);
    b->relayout();
}

void WrappedUi::wipe_click() {
    if (wipe_running()) {
        d->wipe->stop();
        d->wipe_label = "Stopping\xE2\x80\xA6";
        if (d->wipe_lbl) d->wipe_lbl->set_text(d->wipe_label);
        return;
    }
    std::string id = digits_of(app.v_dc_del.get());
    if (id.size() < 15 || id.size() > 21) {
        app.toast("That's not a Discord ID. It's a long number.", glyph::WARN);
        return;
    }
    std::string tok = token();
    if (tok.empty()) {
        app.toast("Log in with Discord first.", glyph::WARN);
        return;
    }
    if (!d->wipe_armed) {
        d->wipe_armed = true;
        wipe_button();
        int gen = ++d->wipe_arm_gen;
        app.after(4000, [this, gen] {
            if (gen != d->wipe_arm_gen || !d->wipe_armed) return;
            d->wipe_armed = false;
            wipe_button();
        });
        return;
    }
    d->wipe_armed = false;
    d->wipe_live = true;
    d->wipe_demo = false;
    d->wipe_chat.clear();
    d->wipe_err.clear();
    d->wipe_label = "Starting\xE2\x80\xA6";
    d->wipe_del = d->wipe_fail = 0;
    d->wipe_total = -1;
    d->wipe_eta = -1;
    d->wipe_rate = 0;
    d->wipe_feed.clear();
    App* a = &app;
    d->pick_open = false;
    fill_picker();
    d->wipe = std::make_shared<MessageWiper>(tok, id, app.v_dc_what.get(), [a, this](WipeMsg m) { a->post([this, m] { on_wipe_msg(m); }); });
    d->wipe->start();
    fill_wipe();
}

void WrappedUi::on_wipe_msg(const WipeMsg& m) {
    if (!m.chat.empty() && m.chat != d->wipe_chat) {
        d->wipe_chat = m.chat;
        if (d->wipe_title) d->wipe_title->set_text(m.chat);
    }
    d->wipe_del = m.deleted;
    d->wipe_fail = m.failed;
    d->wipe_total = m.total;
    d->wipe_eta = m.eta;
    d->wipe_rate = m.per_min;
    switch (m.kind) {
    case WipeMsg::Status: d->wipe_label = m.label; break;
    case WipeMsg::Deleted:
    case WipeMsg::Failed:
        {
            size_t before = d->wipe_feed.size();
            d->wipe_feed.push_front({m.text, m.ts, m.kind == WipeMsg::Deleted, m.error});
            while (d->wipe_feed.size() > FEED_MAX) d->wipe_feed.pop_back();
            if (before < FEED_SHOWN || !d->wipe_feed_cv) fill_wipe_feed();
            d->wipe_feed_off = -FEED_ROW;
            anim().run("wipe_feed", 320, [this](double t) {
                d->wipe_feed_off = -FEED_ROW * static_cast<float>(1.0 - t);
                if (d->wipe_feed_cv) d->wipe_feed_cv->invalidate();
            });
        }
        if (d->wipe_label.find("wait") != std::string::npos || d->wipe_label.find("Counting") == 0 ||
            d->wipe_label.find("Reading") == 0)
            d->wipe_label = "Deleting\xE2\x80\xA6";
        break;
    default: {
        bool stopped = m.kind == WipeMsg::Stopped;
        d->wipe_err = m.kind == WipeMsg::Error ? m.error : "";
        d->wipe_label = stopped ? "Stopped" : m.kind == WipeMsg::Error ? "Didn't finish" : "Done";
        if (m.run) {
            Json runs = Json::array();
            runs.push_back(*m.run);
            for (auto& r : d->wipe_hist.arr())
                if (runs.size() < 100) runs.push_back(r);
            d->wipe_hist = std::move(runs);
            save_wipe_history(d->wipe_hist);
            d->wipe_open.clear();
            std::string cid = (*m.run)["id"].str();
            for (auto& it : d->pick_items)
                if (it.id == cid || (!it.uid.empty() && it.uid == cid)) {
                    it.mine = it.mine >= 0 ? std::max<int64_t>(0, it.mine - m.deleted) : -1;
                    it.counted = false;
                }
            pick_save();
            app.after(5000, [this] { pick_count(); });
        }
        d->wipe.reset();
        if (m.kind == WipeMsg::Done)
            app.toast(m.deleted ? "Deleted " + commas(m.deleted) + (m.deleted == 1 ? " message." : " messages.")
                                : "Nothing of yours to delete there.",
                      glyph::CHECK);
        fill_wipe();
        fill_wipe_history();
        return;
    }
    }
    update_wipe();
}

std::string WrappedUi::wipe_stats(int which) const {
    switch (which) {
    case 0: return commas(d->wipe_del);
    case 1:
        return d->wipe_total < 0 ? "\xE2\x80\xA6"
                                 : commas(std::max<int64_t>(0, d->wipe_total - d->wipe_del - d->wipe_fail));
    case 2: return commas(d->wipe_fail);
    default:
        if (!wipe_running() && !d->wipe_demo) return d->wipe_rate > 0 ? commas_f(d->wipe_rate, 0) + " / min" : "\xE2\x80\x94";
        if (d->wipe_eta >= 0 && d->wipe_total > 0) return d->wipe_eta < 60 ? std::string("< 1 min") : "~" + about(d->wipe_eta).substr(6);
        return "\xE2\x80\xA6";
    }
}

void WrappedUi::update_wipe() {
    if (d->wipe_lbl) d->wipe_lbl->set_text(wipe_sub());
    for (int i = 0; i < 4; ++i)
        if (d->wipe_n[i]) d->wipe_n[i]->set_text(wipe_stats(i));
    if (d->wipe_bar) d->wipe_bar->invalidate();
}

void WrappedUi::fill_wipe() {
    wipe_button();
    Box* b = d->wipe_box;
    if (!b) return;
    b->clear();
    d->wipe_lbl = d->wipe_title = nullptr;
    d->wipe_bar = nullptr;
    d->wipe_feed_box = nullptr;
    for (auto& n : d->wipe_n) n = nullptr;
    if (!d->wipe_live) {
        app.relayout();
        return;
    }
    Card* c = b->add<Card>();
    c->margin.t = 14;
    Box* head = ui::row(c, 10);
    Box* ht = col(head);
    ht->flex = 1;
    d->wipe_title = app.label(ht, d->wipe_chat.empty() ? "Finding the chat\xE2\x80\xA6" : d->wipe_chat, F().h2);
    d->wipe_lbl = app.label(ht, wipe_sub(), F().small, Ink(&Theme::muted));
    d->wipe_lbl->margin.t = 2;
    if (!d->wipe_err.empty()) app.label(ht, d->wipe_err + ".", F().small, Ink(&Theme::muted), true)->margin.t = 4;
    d->wipe_bar = c->add<Painter>(-1, 6, [this](Canvas& cv, RectF r) {
        float f = 0;
        if (d->wipe_total > 0)
            f = std::clamp(static_cast<float>(d->wipe_del + d->wipe_fail) / static_cast<float>(d->wipe_total), 0.0f, 1.0f);
        else if (d->wipe_total == 0)
            f = 1;
        paint_bar(cv, r, {{f, T().accent}});
    });
    d->wipe_bar->align = Align::Fill;
    d->wipe_bar->margin.t = 14;

    static const char* names[4] = {"Deleted", "Left", "Couldn't delete", ""};
    Box* st = ui::row(c, 12);
    st->margin.t = 16;
    st->cross = Align::Fill;
    for (int i = 0; i < 4; ++i) {
        Card* t = st->add<Card>(14, &Theme::card2);
        t->flex = 1;
        std::string nm = names[i];
        if (i == 3) nm = wipe_running() || d->wipe_demo ? "Time left" : "Speed";
        app.label(t, nm, F().small, Ink(&Theme::muted));
        d->wipe_n[i] = app.label(t, wipe_stats(i), with_size(F().hero, 20.0f));
        d->wipe_n[i]->margin.t = 8;
    }
    if (wipe_running() || d->wipe_demo) {
        double rate = d->wipe_rate;
        auto* sp = app.label(c, rate > 0 ? "About " + commas_f(rate, 0) + " a minute. Slows down by itself when Discord asks."
                                         : "About one a second. Slows down by itself when Discord asks.",
                             F().small, Ink(&Theme::faint), true);
        sp->margin.t = 10;
    }
    app.eyebrow(c, wipe_running() || d->wipe_demo ? "Deleting now" : "Last deleted")->margin.t = 18;
    d->wipe_feed_box = col(c);
    d->wipe_feed_box->margin.t = 6;
    fill_wipe_feed();
    app.relayout();
}

std::string WrappedUi::wipe_sub() const {
    std::string s = d->wipe_label;
    if ((wipe_running() || d->wipe_demo) && d->wipe_total > 0) {
        int64_t left = std::max<int64_t>(0, d->wipe_total - d->wipe_del - d->wipe_fail);
        s += "  \xC2\xB7  " + commas(left) + " to go";
        if (d->wipe_eta >= 60) {
            int64_t pm = std::max<int64_t>(1, static_cast<int64_t>(d->wipe_eta * 0.2 / 60.0 + 0.5));
            s += ", " + about(d->wipe_eta) + " left (\xC2\xB1 " + std::to_string(pm) + " min)";
        } else if (d->wipe_eta >= 0) {
            s += ", under a minute left";
        }
    }
    return s;
}

void WrappedUi::fill_wipe_feed() {
    Box* f = d->wipe_feed_box;
    if (!f) return;
    f->clear();
    d->wipe_feed_cv = nullptr;
    if (d->wipe_feed.empty()) {
        app.label(f, wipe_running() ? "Nothing yet." : "Nothing was deleted.", F().small, Ink(&Theme::faint))
            ->margin.t = 6;
        app.relayout();
        return;
    }
    size_t rows = std::min(d->wipe_feed.size(), FEED_SHOWN);
    d->wipe_feed_cv = f->add<Painter>(-1, FEED_ROW * rows, [this](Canvas& c, RectF r) {
        c.push_clip(r);
        float off = d->wipe_feed_off;
        float slide = FEED_ROW > 0 ? -off / FEED_ROW : 0;
        size_t i = 0;
        for (auto& it : d->wipe_feed) {
            float y = r.y + off + FEED_ROW * static_cast<float>(i);
            if (y > r.y + r.h) break;
            float a = 1;
            if (i == 0) a = 1 - slide;
            if (y + FEED_ROW > r.y + r.h) a = std::max(0.0f, (r.y + r.h - y) / FEED_ROW) * 0.6f;
            RectF row{r.x, y, r.w, FEED_ROW};
            if (i) c.fill_rect({r.x, y, r.w, 1}, T().line.with_alpha(T().line.a * a));
            std::string right = it.ok ? when(it.ts) : "Kept: " + it.err;
            float rw = std::min(r.w * 0.45f, 210.0f);
            c.text(it.text, F().body, {row.x, row.y, row.w - rw - 12, row.h},
                   (it.ok ? T().text : T().muted).with_alpha(a), HAlign::Left, VAlign::Middle, false, true);
            c.text(right, F().small, {row.x + row.w - rw, row.y, rw, row.h}, T().faint.with_alpha(T().faint.a * a),
                   HAlign::Right, VAlign::Middle, false, true);
            ++i;
        }
        c.pop_clip();
    });
    d->wipe_feed_cv->align = Align::Fill;
    d->wipe_feed_cv->margin.t = 4;
    app.relayout();
}

void WrappedUi::fill_wipe_history() {
    Box* b = d->wipe_hist_box;
    if (!b) return;
    b->clear();
    const Json& runs = d->wipe_hist;
    if (runs.empty()) {
        app.relayout();
        return;
    }
    Box* hr = ui::row(b, 10);
    hr->margin.t = 22;
    auto* eb = app.eyebrow(hr, "History");
    eb->flex = 1;
    hr->add<Button>(d->wipe_clear_armed ? "Sure? Click again" : "Clear history", [this] {
        if (!d->wipe_clear_armed) {
            d->wipe_clear_armed = true;
            fill_wipe_history();
            app.after(4000, [this] {
                if (!d->wipe_clear_armed) return;
                d->wipe_clear_armed = false;
                fill_wipe_history();
            });
            return;
        }
        d->wipe_clear_armed = false;
        d->wipe_hist = Json::array();
        d->wipe_open.clear();
        save_wipe_history(d->wipe_hist);
        fill_wipe_history();
    }, Button::Ghost, nullptr, 30);
    Card* c = b->add<Card>();
    c->margin.t = 10;
    size_t n_runs = d->wipe_hist_all ? runs.size() : std::min(runs.size(), HIST_SHOWN);
    for (size_t i = 0; i < n_runs; ++i) {
        const Json& r = runs[i];
        if (i) c->add<Separator>()->margin = Pad(0, 12, 0, 12);
        Box* row = ui::row(c, 12);
        Box* mid = col(row);
        mid->flex = 1;
        std::string kind = r["kind"].str();
        std::string title = r["chat"].str();
        if (kind == "dm") title = "DMs with " + title;
        app.label(mid, title, F().bodyb);
        std::string only = wipe_what_label(r["what"].str());
        std::string sub = commas(r["deleted"].as_int()) + (only.empty() ? " deleted" : " " + only + " deleted");
        if (r["failed"].as_int()) sub += "  \xC2\xB7  " + commas(r["failed"].as_int()) + " kept";
        sub += "  \xC2\xB7  " + when(r["at"].as_num());
        if (r["secs"].as_num() >= 1) sub += "  \xC2\xB7  took " + fmt_duration(r["secs"].as_num());
        std::string stt = r["status"].str();
        if (stt == "stopped") sub += "  \xC2\xB7  stopped";
        else if (stt == "error") sub += "  \xC2\xB7  didn't finish";
        app.label(mid, sub, F().small, Ink(&Theme::muted), true)->margin.t = 2;
        bool open = d->wipe_open.count(i) != 0;
        const Json& items = r["items"];
        if (!items.empty())
            row->add<Button>(open ? "Hide" : "Show", [this, i] {
                if (!d->wipe_open.erase(i)) d->wipe_open.insert(i);
                fill_wipe_history();
            }, Button::Chip, nullptr, 30);
        row->add<Button>("Export as .txt", [this, i] {
            if (i >= d->wipe_hist.size()) return;
            fs::path f = export_run(d->wipe_hist[i]);
            if (f.empty()) {
                app.toast("Couldn't save the file.", glyph::WARN);
                return;
            }
            platform::open_file(f.wstring());
            app.toast("Saved to Downloads\\Yoizentra Discord.", glyph::CHECK);
        }, Button::Chip, nullptr, 30);
        row->add<Button>("Again", [this, id = r["id"].str(), what = r["what"].str()] {
            app.v_dc_del.set(id);
            app.v_dc_what.set(what.empty() ? "all" : what);
            app.toast("Click Delete to go through this chat again.", glyph::INFO);
        }, Button::Ghost, nullptr, 30);
        if (!open) continue;
        auto* sv = c->add<ScrollView>();
        sv->right_gap = 10;
        sv->margin = Pad(0, 10, 0, 0);
        sv->fixed_h = std::min<float>(5.0f, static_cast<float>(items.size())) * 26.0f;
        Box* list = sv->body;
        size_t shown = 0;
        for (auto& it : items.arr()) {
            if (shown >= 2000) break;
            Box* lr = ui::row(list, 10);
            lr->fixed_h = 26;
            ++shown;
            auto* t = app.label(lr, it["t"].str(), F().small,
                                it.contains("err") ? Ink(&Theme::faint) : Ink(&Theme::text));
            t->flex = 1;
            app.label(lr, when(it["ts"].as_num()), F().small, Ink(&Theme::faint));
        }
        if (items.size() > shown)
            app.label(c, "and " + commas(static_cast<int64_t>(items.size() - shown)) + " more", F().small,
                      Ink(&Theme::faint))
                ->margin.t = 6;
    }
    if (runs.size() > HIST_SHOWN) {
        auto* more = c->add<Button>(d->wipe_hist_all ? "Show less" : "Show all " + std::to_string(runs.size()), [this] {
            d->wipe_hist_all = !d->wipe_hist_all;
            fill_wipe_history();
        }, Button::Ghost, nullptr, 30);
        more->margin.t = 12;
    }
    app.relayout();
}

void WrappedUi::open_picker() {
    d->pick_open = !d->pick_open;
    if (d->pick_open) {
        if (token().empty()) {
            app.toast("Log in with Discord first.", glyph::WARN);
            d->pick_open = false;
            return;
        }
        pick_refresh();
    }
    fill_picker();
}

void WrappedUi::pick_sync() {
    std::string acct = account_of(token());
    if (acct == d->pick_acct) return;
    *d->pick_stop = true;
    d->pick_stop = std::make_shared<std::atomic<bool>>(false);
    ChatList l = load_chats(acct);
    d->pick_acct = acct;
    d->pick_items = std::move(l.items);
    d->pick_all_done = l.all_done;
    d->pick_friends.clear();
    for (auto& it : d->pick_items)
        if (it.is_friend) d->pick_friends.insert(it.uid);
    d->pick_fresh = d->pick_busy = d->pick_all_busy = d->pick_counting = false;
    d->pick_err.clear();
    fill_picker();
}

void WrappedUi::pick_save() {
    if (d->pick_acct.empty() || d->pick_acct != account_of(token())) return;
    save_chats({d->pick_acct, d->pick_all_done, d->pick_items});
}

void WrappedUi::pick_refresh() {
    pick_sync();
    if (!d->pick_fresh && !d->pick_busy && !d->pick_acct.empty() && !std::getenv("YOIZENTRA_OFFLINE")) {
        std::string tok = token();
        d->pick_busy = true;
        d->pick_err.clear();
        App* a = &app;
        app.bg([this, a, tok, stop = d->pick_stop] {
            auto items = std::make_shared<std::vector<Impl::PickItem>>();
            auto err = std::make_shared<std::string>();
            auto friends = std::make_shared<std::set<std::string>>();
            try {
                Json chans = discord_api(tok, "/users/@me/channels");
                std::vector<const Json*> list;
                for (auto& c : chans.arr()) {
                    int64_t t = c["type"].as_int(-1);
                    if (t == 1 || t == 3) list.push_back(&c);
                }
                auto last = [](const Json* c) {
                    std::string s = id_of((*c)["last_message_id"]);
                    return s.empty() ? 0ull : std::strtoull(s.c_str(), nullptr, 10);
                };
                std::stable_sort(list.begin(), list.end(), [&](const Json* x, const Json* y) { return last(x) > last(y); });
                std::set<std::string> have;
                for (auto* c : list) {
                    ChatRow row = chat_row(*c);
                    if (!row.ok) continue;
                    if (!row.uid.empty()) have.insert(row.uid);
                    Impl::PickItem it;
                    it.id = row.id;
                    it.name = row.name;
                    it.sub = row.sub;
                    it.uid = row.uid;
                    it.last = row.last;
                    items->push_back(std::move(it));
                }
                Json rels = discord_api(tok, "/users/@me/relationships");
                for (auto& r : rels.arr())
                    if (r["type"].as_int() == 1) friends->insert(id_of(r["user"]["id"]));
                for (auto& it : *items) it.is_friend = friends->count(it.uid) != 0;
                std::vector<Impl::PickItem> more;
                for (auto& r : rels.arr()) {
                    int64_t ty = r["type"].as_int();
                    const char* what = ty == 1 ? "friend, chat closed" : ty == 2 ? "blocked, chat closed"
                                     : ty == 3 ? "asked to be your friend" : ty == 4 ? "you asked to be friends" : nullptr;
                    if (!what) continue;
                    const Json& u = r["user"];
                    std::string uid = id_of(u["id"]);
                    if (uid.empty() || have.count(uid)) continue;
                    have.insert(uid);
                    Impl::PickItem it;
                    it.id = uid;
                    it.name = user_label(u);
                    it.sub = "@" + u["username"].str() + "  \xC2\xB7  " + what;
                    it.uid = uid;
                    it.is_friend = ty == 1;
                    more.push_back(std::move(it));
                }
                std::sort(more.begin(), more.end(), [](auto& x, auto& y) { return lower(x.name) < lower(y.name); });
                items->insert(items->end(), more.begin(), more.end());
            } catch (const AuthError&) {
                *err = "Discord didn't accept your sign-in. Log in again";
            } catch (const std::exception& e) {
                *err = e.what();
            }
            if (*stop) return;
            a->post([this, items, err, friends, stop] {
                if (*stop) return;
                bool shown = !d->pick_items.empty();
                d->pick_busy = false;
                if (err->empty()) {
                    d->pick_fresh = true;
                    d->pick_items = merge_chats(d->pick_items, std::move(*items), *friends, unix_now());
                    d->pick_friends = std::move(*friends);
                    pick_save();
                } else if (!shown) {
                    d->pick_err = *err;
                }
                if (shown) fill_pick_list();
                else fill_picker();
                if (err->empty()) pick_count();
            });
        });
    }
}

void WrappedUi::fill_picker() {
    Box* b = d->pick_box;
    if (!b) return;
    b->clear();
    d->pick_all_lbl = nullptr;
    if (d->pick_sv) d->pick_keep = d->pick_sv->offset();
    d->pick_list_box = nullptr;
    d->pick_sv = nullptr;
    d->pick_count_lbls.clear();
    if (!d->pick_open) {
        app.relayout();
        return;
    }
    Card* c = b->add<Card>(14, &Theme::card2);
    c->margin.t = 12;
    if (d->pick_busy && d->pick_items.empty()) {
        app.label(c, "Getting your chats\xE2\x80\xA6", F().small, Ink(&Theme::muted));
    } else if (!d->pick_err.empty()) {
        app.label(c, d->pick_err + ".", F().small, Ink(&Theme::muted), true);
    } else {
        Box* top = ui::row(c, 10);
        top->cross = Align::Center;
        top->margin.b = 10;
        auto olds = std::count_if(d->pick_items.begin(), d->pick_items.end(), [](auto& it) { return it.old; });
        std::string all_txt = d->pick_all_busy ? "Looking for old chats (" + std::to_string(d->pick_all_found) + " found)\xE2\x80\xA6"
                              : d->pick_all_done ? std::to_string(olds) + (olds == 1 ? " chat" : " chats") + " that Discord doesn't list anymore, they're in here too"
                                                 : "Old chats aren't all listed yet: people who aren't your friends anymore, closed chats, and chats where only they wrote.";
        d->pick_all_lbl = app.label(top, all_txt, F().small, Ink(&Theme::muted), true);
        d->pick_all_lbl->flex = 1;
        if (!d->pick_all_busy)
            top->add<Button>(d->pick_all_done ? "Look again" : "Load all chats", [this] { pick_load_all(); }, Button::Secondary, glyph::SEARCH, 32);
        auto* sf = c->add<Field>(&app.v_dc_pick);
        sf->placeholder = "Search by name, @username or ID (" + std::to_string(d->pick_items.size()) + " chats)";
        sf->icon = "\xEE\x9C\xA1";
        sf->fixed_w = -1;
        auto* cs = c->add<Segmented>(&app.v_dc_cat, std::vector<std::pair<std::string, std::string>>{
                                              {"all", "All"}, {"friends", "Friends"}, {"groups", "Groups"},
                                              {"old_mine", "Old, you wrote"}, {"old_none", "Old, only them"}});
        cs->align = Align::Start;
        cs->margin.t = 10;
        d->pick_list_box = col(c);
        fill_pick_list();
    }
    app.relayout();
}

void WrappedUi::fill_pick_list() {
    Box* b = d->pick_list_box;
    if (!b || !d->pick_open) return;
    std::string cat = app.v_dc_cat.get(), q = lower(trim(app.v_dc_pick.get()));
    std::string key = cat + "\n" + q;
    if (d->pick_sv) d->pick_keep = d->pick_sv->offset();
    if (key != d->pick_key) d->pick_keep = 0;
    d->pick_key = key;
    b->clear();
    d->pick_sv = nullptr;
    d->pick_count_lbls.clear();
    d->pick_filled = mono();
    bool old = cat.rfind("old_", 0) == 0;
    std::vector<const Impl::PickItem*> show;
    int waiting = 0;
    for (auto& it : d->pick_items) {
        if (!q.empty() && lower(it.name).find(q) == std::string::npos && lower(it.sub).find(q) == std::string::npos &&
            it.id.find(q) == std::string::npos && it.uid.find(q) == std::string::npos)
            continue;
        std::string ic = it.cat();
        if (cat == "all" || ic == cat) show.push_back(&it);
        else if (old && ic.empty() && !it.no_chat() && !it.counted) ++waiting;
    }
    std::string info = std::to_string(show.size()) + (show.size() == 1 ? " chat" : " chats");
    if (cat == "old_mine") info += " with people who aren't your friends, where you wrote something";
    if (cat == "old_none") info += " with people who aren't your friends, where only they wrote";
    if (waiting) info += "  \xC2\xB7  still checking " + std::to_string(waiting);
    if (old && !d->pick_all_done) info += d->pick_all_busy ? "  \xC2\xB7  still looking for more" : ". Load all chats finds more";
    app.label(b, info, F().small, Ink(&Theme::faint), true)->margin.t = 10;
    if (!show.empty()) {
        auto* sv = b->add<ScrollView>();
        sv->right_gap = 12;
        sv->margin = Pad(0, 6, 0, 0);
        sv->fixed_h = PICK_ROW * static_cast<float>(std::min(show.size(), PICK_SHOWN));
        sv->start_at(d->pick_keep);
        d->pick_sv = sv;
        for (size_t i = 0; i < show.size(); ++i) {
            const auto& it = *show[i];
            Box* cell = col(sv->body);
            cell->fixed_h = PICK_ROW;
            if (i) cell->add<Separator>();
            Box* r = ui::row(cell, 12);
            r->fixed_h = PICK_ROW - 1;
            user_pic(r, it.uid.empty() ? it.id : it.uid, 32, it.name);
            Box* mid = col(r);
            mid->flex = 1;
            app.label(mid, it.name, F().bodyb);
            app.label(mid, it.sub, F().small, Ink(&Theme::muted));
            if (!it.no_chat())
                d->pick_count_lbls[it.id] = app.label(r, count_text(it.mine, it.theirs, it.counted), F().small, Ink(&Theme::faint));
            r->add<Button>("Open in Discord", [this, id = it.id, uid = it.uid] { pick_open_chat(id, uid); }, Button::Ghost,
                           nullptr, 30);
            r->add<Button>("Choose", [this, id = it.id, name = it.name] {
                d->picked_id = id;
                d->picked_name = name;
                d->pick_open = false;
                app.v_dc_del.set(id);
                fill_picker();
            }, Button::Chip, nullptr, 30);
        }
    }
    app.relayout();
}

void WrappedUi::pick_open_chat(const std::string& id, const std::string& uid) {
    std::string tok = token();
    if (uid.empty() || tok.empty()) {
        open_in_discord(id);
        return;
    }
    App* a = &app;
    app.bg([this, a, tok, id, uid] {
        std::string cid, err;
        try {
            cid = reopen_dm(tok, uid);
        } catch (const AuthError&) {
            err = "Discord didn't accept your sign-in. Log in again.";
        } catch (const std::exception&) {
        }
        if (cid.empty() && err.empty() && id != uid) cid = id;
        a->post([this, cid, err, id] {
            if (!err.empty()) {
                app.toast(err, glyph::WARN, 5000);
                return;
            }
            if (cid.empty()) {
                app.toast("Discord wouldn't open that chat.", glyph::WARN, 5000);
                return;
            }
            for (auto& it : d->pick_items)
                if (it.id == id && it.id != cid) {
                    it.id = cid;
                    it.counted = false;
                    it.mine = it.theirs = -1;
                    it.sub += "  \xC2\xB7  opened again";
                }
            open_in_discord(cid);
            if (d->pick_open) fill_picker();
            pick_count();
        });
    });
}

void WrappedUi::pick_load_all() {
    std::string tok = token();
    if (d->pick_all_busy || tok.empty()) return;
    d->pick_all_busy = true;
    d->pick_all_found = 0;
    fill_picker();
    std::set<std::string> have;
    for (auto& it : d->pick_items) have.insert(it.id);
    App* a = &app;
    app.bg([this, a, tok, have, stop = d->pick_stop]() mutable {
        auto rows = std::make_shared<std::vector<ChatRow>>();
        auto err = std::make_shared<std::string>();
        try {
            std::string me = id_of(discord_api(tok, "/users/@me")["id"]);
            if (me.empty()) throw std::runtime_error("Discord didn't return your account");
            std::vector<Json> chans;
            std::set<std::string> wrote;
            for (bool mine_only : {true, false}) {
                size_t before = chans.size();
                auto more = search_private_chats(
                    me, std::strtoull(me.c_str(), nullptr, 10), have,
                    [&tok, &stop](const Json& body) {
                        if (*stop) throw std::runtime_error("stopped");
                        return search_req(tok, "POST", "/users/@me/messages/search/tabs", body);
                    },
                    [&tok](const std::string& cid) {
                        try {
                            return discord_api(tok, "/channels/" + cid);
                        } catch (const AuthError&) {
                            throw;
                        } catch (...) {
                            return Json();
                        }
                    },
                    [a, this, before, stop](int n) {
                        int all = static_cast<int>(before) + n;
                        if (*stop) return;
                        a->post([this, all, stop] {
                            if (*stop) return;
                            d->pick_all_found = all;
                            if (d->pick_all_lbl && d->pick_open)
                                d->pick_all_lbl->set_text("Looking for old chats (" + std::to_string(all) + " found)\xE2\x80\xA6");
                        });
                    },
                    mine_only);
                for (auto& c : more) {
                    if (mine_only) wrote.insert(id_of(c["id"]));
                    chans.push_back(std::move(c));
                }
            }
            std::stable_sort(chans.begin(), chans.end(), [](const Json& x, const Json& y) {
                return std::strtoull(id_of(x["last_message_id"]).c_str(), nullptr, 10) >
                       std::strtoull(id_of(y["last_message_id"]).c_str(), nullptr, 10);
            });
            for (auto& c : chans) {
                ChatRow row = chat_row(c);
                if (!row.ok) continue;
                row.sub += OLD_CHAT_NOTE;
                row.wrote = wrote.count(row.id) != 0;
                rows->push_back(std::move(row));
            }
        } catch (const AuthError&) {
            *err = "Discord didn't accept your sign-in. Log in again";
        } catch (const std::exception& e) {
            *err = e.what();
        }
        if (*stop) return;
        a->post([this, rows, err, stop] {
            if (*stop) return;
            d->pick_all_busy = false;
            if (err->empty()) d->pick_all_done = true;
            if (!err->empty()) app.toast("Couldn't load all chats: " + *err, glyph::WARN, 5000);
            std::vector<Impl::PickItem> add;
            for (auto& r : *rows) {
                auto& l = d->pick_items;
                l.erase(std::remove_if(l.begin(), l.end(), [&](const Impl::PickItem& it) { return !r.uid.empty() && it.id == r.uid; }), l.end());
                Impl::PickItem it;
                it.id = r.id;
                it.name = r.name;
                it.sub = r.sub;
                it.uid = r.uid;
                it.is_friend = d->pick_friends.count(r.uid) != 0;
                it.wrote = r.wrote ? 1 : 0;
                it.last = r.last;
                it.old = true;
                if (std::any_of(l.begin(), l.end(), [&](const Impl::PickItem& x) { return x.id == r.id; })) continue;
                add.push_back(std::move(it));
            }
            d->pick_all_found = static_cast<int>(add.size());
            d->pick_items.insert(d->pick_items.end(), add.begin(), add.end());
            pick_save();
            fill_picker();
            pick_count();
        });
    });
}

void WrappedUi::pick_count() {
    std::string tok = token();
    if (d->pick_counting || tok.empty() || d->pick_acct != account_of(tok) || std::getenv("YOIZENTRA_OFFLINE")) return;
    std::vector<std::string> ids;
    for (bool known : {false, true})
        for (auto& it : d->pick_items)
            if (!it.counted && !it.no_chat() && (it.mine >= 0) == known && ids.size() < 8) ids.push_back(it.id);
    if (ids.empty()) return;
    if (wipe_running() || d->running() || d->who_running()) {
        if (d->pick_wait) return;
        d->pick_wait = true;
        app.after(15000, [this] {
            d->pick_wait = false;
            pick_count();
        });
        return;
    }
    d->pick_counting = true;
    App* a = &app;
    app.bg([this, a, tok, ids, stop = d->pick_stop] {
        std::string me;
        try {
            me = id_of(discord_api(tok, "/users/@me")["id"]);
        } catch (...) {
        }
        bool ok = !me.empty();
        for (auto& id : ids) {
            if (*stop) return;
            if (!ok) break;
            int64_t all = -1, mine = -1;
            try {
                std::string q = "/channels/" + id + "/messages/search";
                all = search_req(tok, "GET", q, Json())["total_results"].as_int(-1);
                if (all == 0) mine = 0;
                else if (all > 0) mine = search_req(tok, "GET", q + "?author_id=" + me, Json())["total_results"].as_int(-1);
            } catch (const AuthError&) {
                ok = false;
                break;
            } catch (...) {
            }
            if (*stop) return;
            a->post([this, id, all, mine, stop] {
                if (*stop) return;
                bool moved = false;
                for (auto& it : d->pick_items)
                    if (it.id == id) {
                        std::string cat = it.cat();
                        it.counted = true;
                        if (mine >= 0) {
                            it.mine = mine;
                            it.theirs = std::max<int64_t>(0, all - mine);
                            it.at = unix_now();
                        }
                        moved = moved || cat != it.cat();
                        auto l = d->pick_count_lbls.find(id);
                        if (l != d->pick_count_lbls.end() && d->pick_open) l->second->set_text(count_text(it.mine, it.theirs, true));
                    }
                if (moved && app.v_dc_cat.get().rfind("old_", 0) == 0 && mono() - d->pick_filled > 4) fill_pick_list();
            });
        }
        a->post([this, ok, stop] {
            if (*stop) return;
            d->pick_counting = false;
            pick_save();
            if (!ok) {
                d->pick_fresh = false;
                return;
            }
            bool more = std::any_of(d->pick_items.begin(), d->pick_items.end(), [](auto& it) { return !it.counted && !it.no_chat(); });
            if (more) pick_count();
            else fill_pick_list();
        });
    });
}

void WrappedUi::show_picked() {
    if (!d->picked_lbl) return;
    bool same = !d->picked_id.empty() && digits_of(app.v_dc_del.get()) == d->picked_id;
    d->picked_lbl->set_text(same ? "Chosen: " + d->picked_name : "");
    d->picked_lbl->visible = same;
    app.relayout();
}

}
