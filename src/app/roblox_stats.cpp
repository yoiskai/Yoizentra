#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "app/roblox_ui.h"
#include "app/wrapped_parts.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "wrapped/util.h"

namespace ly::app {

using wrapped::fmt_num;

namespace {

const char* I_ROBUX = "\xEE\xA3\x87";
const char* I_CAL = "\xEE\x9E\x87";
const char* I_CART = "\xEE\x9E\xBF";
const char* I_GAME = "\xEE\x9F\xBC";
const char* I_NAME = "\xEE\xA3\xAC";
const char* I_PEN = "\xEE\x9C\x8F";
const char* I_CLOCK = "\xEE\xA0\xA3";
const char* I_WARN = "\xEE\x9E\xBA";
const char* I_BAN = "\xEE\x9C\xAE";
const char* I_IN = "\xEE\x9D\xBB";

const Color GREY = Color::hex("#8a8d94"), RB = Color::hex("#ef4444"), GOLD = Color::hex("#f59e0b"), GREEN = Color::hex("#22c55e");

bool kind_is(const char* a, const char* b) { return std::string_view(a) == b; }
std::string rbx(int64_t v) { return "R$ " + fmt_num(v); }
std::string day(double ts) { return ts > 0 ? wrapped::fmt_date(ts) : std::string("?"); }
std::string count_of(int64_t n, const char* one, const char* more) { return fmt_num(n) + " " + (n == 1 ? one : more); }

std::string how_long(double sec) {
    const double d = sec / 86400;
    if (d < 1.0 / 24) return count_of(std::max<int64_t>(1, std::llround(sec / 60)), "minute", "minutes");
    if (d < 0.96) return count_of(std::max<int64_t>(1, std::llround(sec / 3600)), "hour", "hours");
    if (d < 61) return count_of(std::llround(d), "day", "days");
    if (d < 365) return count_of(std::llround(d / 30.44), "month", "months");
    return wrapped::fmt_f(d / 365.25, 1) + " years";
}

}

void RobloxUi::entry(Box* card, bool sep, const std::string& title, const std::string& sub, const std::string& value, bool strong, gfx::Image::Ptr img) {
    if (sep) card->add<Separator>()->margin = Pad(0, 9, 0, 9);
    Box* r = ui::row(card, 12);
    r->cross = Align::Center;
    if (img)
        r->add<Painter>(32, 32, [img](Canvas& c, RectF rr) { c.image(*img, rr, 1.0f, 6); });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, title, F().bodyb, Ink(&Theme::text), true);
    if (!sub.empty()) app.label(t, sub, F().small, Ink(&Theme::muted), true)->margin.t = 2;
    if (!value.empty()) app.label(r, value, F().bodyb, strong ? Ink(&Theme::text) : Ink(&Theme::muted));
}

void RobloxUi::bar_line(Box* card, bool sep, const std::string& title, const std::string& sub, const std::string& value, double part, Color color, gfx::Image::Ptr img) {
    Box* r = ui::row(card, 12);
    r->cross = Align::Center;
    if (sep) r->margin.t = 14;
    if (img)
        r->add<Painter>(36, 36, [img](Canvas& c, RectF rr) { c.image(*img, rr, 1.0f, 8); });
    Box* mid = col(r);
    mid->flex = 1;
    Box* top = ui::row(mid, 8);
    app.label(top, title, F().bodyb);
    app.label(top, sub, F().small, Ink(&Theme::muted))->flex = 1;
    app.label(top, value, F().bodyb);
    bar_widget(mid, {{static_cast<float>(std::clamp(part, 0.0, 1.0)), color}})->margin.t = 6;
}

const Json* RobloxUi::stats() const { return file_year_ && (*file_year_)["stats"].is_object() ? &(*file_year_)["stats"] : nullptr; }

gfx::Image::Ptr RobloxUi::file_pic(const std::string& key) {
    if (!file_year_) return nullptr;
    const std::string f = (*file_year_)["imgs"][key].str();
    if (f.empty()) return nullptr;
    auto it = pics_.find("file:" + f);
    if (it != pics_.end()) return it->second;
    const int px = std::max(8, static_cast<int>(36 * app.scale() + 0.5f));
    auto im = gfx::Image::load_file((data_dir() / widen(f)).wstring());
    auto sq = im ? im->square() : nullptr;
    return pics_["file:" + f] = sq ? sq->resized(px, px) : nullptr;
}

void RobloxUi::need_file(Box* box, const std::string& title, const std::string& text) {
    Card* c = box->add<Card>(22);
    c->margin.t = 14;
    Box* r = ui::row(c, 16);
    r->cross = Align::Center;
    r->add<Painter>(52, 52, [](Canvas& cv, RectF rr) {
        cv.fill_rrect(rr, 14, T().card2);
        paint_mark(cv, rr.inset(14), T().text);
    });
    Box* t = col(r);
    t->flex = 1;
    app.label(t, title, F().h2);
    app.label(t, text, F().small, Ink(&Theme::muted), true)->margin.t = 2;
    r->add<Button>("Go to Wrapped", [this] { app.post([this] { app.show_page("rb_wrapped"); }); }, Button::Primary, nullptr, 38);
}

void RobloxUi::fill_robux(Box* box) {
    const Json* sp = stats();
    if (!sp) {
        if (!scan_year_) return need_file(box, "Nothing here yet", "Scan your account, or drop in Roblox's data file. Both are on the Wrapped page. The file has every purchase since you joined.");
        const Json& w = *scan_year_;
        app.wr->tiles(box, {{rbx(w["spent"].as_int()), "spent in the scanned time", I_ROBUX, GOLD},
                            {fmt_num(w["count"].as_int()), "purchases", I_CART, GOLD},
                            {fmt_num(w["free"].as_int()), "free things", I_CART, GOLD}}, 3);
        const double all = std::max(1.0, w["spent"].as_num());
        if (!w["kinds"].empty()) {
            app.section(box, "What it went on");
            Card* c = box->add<Card>();
            for (size_t i = 0; i < w["kinds"].size(); ++i) {
                const Json& k = w["kinds"][i];
                bar_line(c, i > 0, k[size_t(0)].str(), "", rbx(k[size_t(1)].as_int()), k[size_t(1)].as_num() / all, GOLD);
            }
        }
        need_file(box, "There's more in Roblox's file", "Every purchase since you joined, all your games, what you earned and what you paid in real money. How to get it is on the Wrapped page.");
        return;
    }
    const Json &s = *sp, &w = *file_year_;
    const int64_t spent = w["all_spent"].as_int(), n = s["buys_n"].as_int();
    app.wr->tiles(box, {
        {rbx(spent), "spent since you joined", I_ROBUX, GOLD},
        {rbx(w["spent"].as_int()), "spent in the last year", I_CAL, GOLD},
        {fmt_num(n), "purchases in total", I_CART, GOLD},
        {rbx(n ? spent / n : 0), "for one purchase, on average", I_CART, GOLD},
        {rbx(s["earned_all"].as_int()), "earned since you joined", I_ROBUX, GREEN},
        {rbx(w["earned"]["total"].as_int()), "earned in the last year", I_CAL, GREEN},
        {fmt_num(s["games_n"].as_int()), "games you spent something in", I_GAME, GOLD},
        {fmt_num(s["free_n"].as_int()), "things you got for free", I_CART, GOLD},
    });

    auto years = [&](const char* key, const char* title, Color color, bool times) {
        const Json& y = s[key];
        if (y.empty()) return;
        app.section(box, title);
        Card* c = box->add<Card>();
        double top = 1;
        for (auto& x : y.arr()) top = std::max(top, x[size_t(1)].as_num());
        for (size_t i = 0; i < y.size(); ++i)
            bar_line(c, i > 0, y[i][size_t(0)].str(), times ? count_of(y[i][size_t(2)].as_int(), "purchase", "purchases") : "", rbx(y[i][size_t(1)].as_int()), y[i][size_t(1)].as_num() / top, color);
    };
    years("spent_years", "Spent, year by year", GOLD, true);

    if (w["months"].size() == 12 && w["spent"].as_int() > 0) {
        app.section(box, "The last 12 months");
        std::vector<double> v;
        std::vector<std::string> l;
        for (auto& m : w["months"].arr()) v.push_back(m[size_t(1)].as_num()), l.push_back(wrapped::month_abbr(m[size_t(0)].str()));
        app.wr->chart(box->add<Card>(), v, l, 1, 150);
    }

    if (const Json& k = s["kinds"]; !k.empty()) {
        app.section(box, "What it went on");
        Card* c = box->add<Card>();
        for (size_t i = 0; i < k.size(); ++i)
            bar_line(c, i > 0, k[i][size_t(0)].str(), count_of(k[i][size_t(2)].as_int(), "purchase", "purchases"), rbx(k[i][size_t(1)].as_int()),
                     k[i][size_t(1)].as_num() / std::max<double>(1, static_cast<double>(spent)), GOLD);
    }

    std::map<int64_t, std::string> game;
    if (const Json& g = s["games"]; !g.empty()) {
        for (auto& x : g.arr()) game[x["id"].as_int()] = x["name"].str();
        app.section(box, "Games that got the most");
        Card* c = box->add<Card>();
        const double top = std::max(1.0, g[size_t(0)]["robux"].as_num());
        for (size_t i = 0; i < g.size() && i < (games_all_ ? 60u : 10u); ++i) {
            const Json& x = g[i];
            bar_line(c, i > 0, x["name"].str().empty() ? "A hidden game" : x["name"].str(), count_of(x["count"].as_int(), "purchase", "purchases"), rbx(x["robux"].as_int()),
                     x["robux"].as_num() / top, GOLD, file_pic("g:" + std::to_string(x["id"].as_int())));
        }
        if (g.size() > 10)
            c->add<Button>(games_all_ ? "Show less" : "Show more", [this] {
                app.post([this] {
                    games_all_ = !games_all_;
                    render("rb_robux");
                });
            }, Button::Secondary, nullptr, 32)->margin.t = 16;
    }

    years("earned_years", "Earned, year by year", GREEN, false);
    if (const Json& g = s["groups"]; !g.empty()) {
        app.section(box, "Groups that paid you");
        Card* c = box->add<Card>();
        for (size_t i = 0; i < g.size(); ++i) entry(c, i > 0, g[i][size_t(0)].str(), count_of(g[i][size_t(2)].as_int(), "payout", "payouts"), rbx(g[i][size_t(1)].as_int()), true);
    }

    if (const Json& p = s["pays"]; !p.empty()) {
        app.section(box, "Real money");
        Card* c = box->add<Card>();
        if (!money_open_) {
            Box* r = ui::row(c, 12);
            r->cross = Align::Center;
            app.label(r, "What you paid in real money, with dates. It's covered in case someone is looking.", F().body, Ink(&Theme::muted), true)->flex = 1;
            r->add<Button>("Show", [this] {
                app.post([this] {
                    money_open_ = true;
                    render("rb_robux");
                });
            }, Button::Secondary, nullptr, 34);
        } else {
            for (auto& m : w["money_all"].arr()) entry(c, &m != &w["money_all"].arr().front(), "In total", "", wrapped::fmt_f(m[size_t(1)].as_num(), 2) + " " + m[size_t(0)].str(), true);
            for (auto& x : p.arr()) entry(c, true, x[size_t(3)].str().empty() ? "Payment" : x[size_t(3)].str(), day(x[size_t(0)].as_num()), wrapped::fmt_f(x[size_t(1)].as_num(), 2) + " " + x[size_t(2)].str());
        }
    }

    if (const Json& b = s["buys"]; !b.empty()) {
        app.section(box, "Every purchase");
        Card* c = box->add<Card>();
        const size_t show = std::min(b.size(), buys_shown_);
        for (size_t i = 0; i < show; ++i) {
            const Json& x = b[i];
            std::string sub = day(x[size_t(0)].as_num()) + "  \xC2\xB7  " + x[size_t(3)].str();
            if (auto it = game.find(x[size_t(4)].as_int()); it != game.end() && !it->second.empty()) sub += "  \xC2\xB7  " + it->second;
            entry(c, i > 0, x[size_t(2)].str(), sub, x[size_t(1)].as_int() > 0 ? rbx(x[size_t(1)].as_int()) : "free", x[size_t(1)].as_int() > 0);
        }
        if (show < b.size()) {
            auto* more = c->add<Button>("Show 50 more of " + fmt_num(static_cast<int64_t>(b.size() - show)), [this] {
                app.post([this] {
                    buys_shown_ += 50;
                    render("rb_robux");
                });
            }, Button::Secondary, nullptr, 32);
            more->margin.t = 16;
        }
    }
}

void RobloxUi::fill_names(Box* box) {
    const Json* sp = stats();
    if (!sp) {
        const Json none, &past = scan_year_ ? (*scan_year_)["names"]["past"] : none;
        if (!past.empty()) {
            app.section(box, "Old usernames");
            Card* c = box->add<Card>();
            for (size_t i = 0; i < past.size(); ++i) entry(c, i > 0, "@" + past[i].str(), "", "");
        }
        return need_file(box, past.empty() ? "Nothing here yet" : "Display names are only in Roblox's file",
                         "With Roblox's data file you get every display name and username you ever had, from when to when. How to get it is on the Wrapped page.");
    }
    const Json &s = *sp, &w = *file_year_;
    const double until = w["until"].as_num(), joined = w["user"]["created"].as_num();
    const std::string display = w["user"]["display"].str(), me = w["user"]["name"].str();

    struct Span {
        std::string name;
        double from = 0, to = 0;
    };
    std::vector<Span> names;
    const Json& d = s["names"];
    for (size_t i = 0; i < d.size(); ++i) names.push_back({d[i][size_t(0)].str(), d[i][size_t(1)].as_num(), i ? d[i - 1][size_t(1)].as_num() : 0});
    std::set<std::string> different;
    std::map<std::string, double> total;
    for (auto& x : names) {
        different.insert(x.name);
        if (x.from > 0) total[x.name] += std::max(0.0, (x.to > 0 ? x.to : until) - x.from);
    }
    std::pair<std::string, double> longest;
    for (auto& [k, v] : total)
        if (v > longest.second) longest = {k, v};

    std::vector<Span> handles;
    const Json& h = s["handles"];
    for (size_t i = 0; i < h.size(); ++i) handles.push_back({h[i][size_t(0)].str(), i + 1 < h.size() ? h[i + 1][size_t(1)].as_num() : joined, h[i][size_t(1)].as_num()});
    if (!me.empty()) handles.insert(handles.begin(), {me, h.empty() ? joined : h[size_t(0)][size_t(1)].as_num(), 0});

    app.wr->tiles(box, {
        {fmt_num(static_cast<int64_t>(names.size())), "display names in total", I_NAME, RB},
        {fmt_num(w["names"]["year"].as_int()), "of them in the last year", I_CAL, RB},
        {fmt_num(static_cast<int64_t>(different.size())), "different ones", I_PEN, RB},
        {names.size() > 1 && names.back().from > 0 ? how_long((until - names.back().from) / static_cast<double>(names.size())) : std::string("-"), "with one name, on average", I_CLOCK, RB},
        {fmt_num(static_cast<int64_t>(handles.size())), "usernames in total", I_NAME, RB},
        {fmt_num(w["names"]["handles"].as_int()), "username changes in the last year", I_CAL, RB},
        {longest.first.empty() ? std::string("-") : longest.first, longest.first.empty() ? std::string("longest name") : "your longest, " + how_long(longest.second), I_CLOCK, RB},
    });

    auto list = [&](const std::vector<Span>& v, size_t show, const char* at, Card* c) {
        for (size_t i = 0; i < v.size() && i < show; ++i) {
            const Span& x = v[i];
            const bool now = x.to <= 0;
            entry(c, i > 0, at + x.name, now ? "since " + day(x.from) : day(x.from) + " to " + day(x.to), now ? "now" : x.from > 0 ? how_long(x.to - x.from) : "", now);
        }
    };
    app.section(box, "Usernames");
    list(handles, 1000, "@", box->add<Card>());
    if (!names.empty()) {
        app.section(box, "Display names");
        Card* c = box->add<Card>();
        if (!display.empty() && names.front().name != display) {
            entry(c, false, display, "", "now", true);
            c->add<Separator>()->margin = Pad(0, 9, 0, 9);
            names.front().to = until;
        }
        const size_t show = names_all_ ? names.size() : 20;
        list(names, show, "", c);
        if (names.size() > 20)
            c->add<Button>(names_all_ ? "Show less" : "Show all " + fmt_num(static_cast<int64_t>(names.size())), [this] {
                app.post([this] {
                    names_all_ = !names_all_;
                    render("rb_names");
                });
            }, Button::Secondary, nullptr, 32)->margin.t = 16;
    }
}

void RobloxUi::fill_bans(Box* box) {
    const Json* sp = stats();
    if (!sp) return need_file(box, "Only in Roblox's file", "Every ban and warning: what for, where, and for how long. Roblox only tells in its data file. How to get it is on the Wrapped page.");
    const Json& rules = (*sp)["rules"];
    if (rules.empty()) return need_file(box, "Nothing on you", "There are no bans or warnings in your file. Or you took moderation-history out of it, then it can't show here.");

    struct Kind {
        const char* key;
        const char* title;
        const char* one;
        int64_t n = 0, year = 0;
        double sum = 0, longest = 0;
    } kinds[] = {{"ban", "Bans", "Ban"}, {"game", "Banned from a game", ""}, {"warn", "Warnings", "Warning"}, {"other", "Notices", "Notice"}};
    const double since = (*file_year_)["since"].as_num() - 43200;
    for (auto& r : rules.arr())
        for (auto& k : kinds)
            if (r["kind"].str() == k.key) {
                const double len = r["end"].as_num() > r["start"].as_num() && r["start"].as_num() > 0 ? r["end"].as_num() - r["start"].as_num() : 0;
                ++k.n;
                k.year += r["when"].as_num() >= since;
                k.sum += len;
                k.longest = std::max(k.longest, len);
            }
    std::vector<std::tuple<std::string, std::string, const char*, Color>> t = {
        {fmt_num(kinds[0].n), "bans in total", I_BAN, RB},
        {fmt_num(kinds[1].n), "bans from single games", I_GAME, RB},
        {fmt_num(kinds[2].n), "warnings in total", I_WARN, GOLD},
        {fmt_num(kinds[0].year + kinds[1].year + kinds[2].year), "of all that in the last year", I_CAL, GREY},
    };
    if (kinds[0].sum > 0) {
        t.emplace_back(how_long(kinds[0].sum), "banned, all added up", I_CLOCK, RB);
        t.emplace_back(how_long(kinds[0].longest), "the longest ban", I_CLOCK, RB);
    }
    app.wr->tiles(box, t);
    for (auto& k : kinds) {
        if (!k.n) continue;
        app.section(box, k.title);
        Card* c = box->add<Card>();
        bool first = true;
        for (size_t i = 0; i < rules.size(); ++i) {
            const Json& r = rules[i];
            if (r["kind"].str() != k.key) continue;
            int64_t same = 1;
            if (kind_is(k.key, "warn") || kind_is(k.key, "other"))
                while (i + 1 < rules.size() && rules[i + 1]["kind"].str() == k.key && rules[i + 1]["note"].str() == r["note"].str() && rules[i + 1]["game"].str() == r["game"].str() &&
                       day(rules[i + 1]["when"].as_num()) == day(r["when"].as_num()))
                    ++same, ++i;
            const std::string game = r["game"].str(), note = r["note"].str(), kind = k.key;
            const double a = r["start"].as_num(), b = r["end"].as_num();
            std::string sub = a > 0 && b > a ? day(a) + " to " + day(b) : day(r["when"].as_num());
            if (!game.empty() && kind != "game") sub += "  \xC2\xB7  " + game;
            if (!note.empty()) sub += "\n" + note;
            entry(c, !first, kind == "game" ? (game.empty() ? std::string("A game") : game) : std::string(k.one), sub,
                  a > 0 && b > a ? how_long(b - a) : kind == "ban" || kind == "game" ? std::string("no end date") : same > 1 ? fmt_num(same) + " times" : std::string(), true);
            first = false;
        }
    }
    if (int64_t v = (*sp)["rules_void"].as_int(); v > 0)
        app.label(box, count_of(v, "more entry isn't", "more entries aren't") + " here, because Roblox marked them as no longer valid.", F().small, Ink(&Theme::faint), true)->margin.t = 12;
}

void RobloxUi::fill_sign_ins(Box* box) {
    const Json* sp = stats();
    if (!sp) return;
    const Json &s = *sp, &w = *file_year_;
    if (!res_) {
        const double made = w["user"]["created"].as_num();
        std::vector<std::tuple<const char*, Color, std::string>> who;
        if (!w["user"]["name"].str().empty())
            who.emplace_back(I_NAME, RB, w["user"]["display"].str() + ", @" + w["user"]["name"].str() + (made > 0 ? ". Joined " + day(made) + ", " + how_long(w["until"].as_num() - made) + " ago." : "."));
        if (!who.empty()) {
            app.section(box, "You");
            app.wr->lines(box->add<Card>(), who);
        }
    }
    if (s["logins_all"].as_int() > 0) {
        app.section(box, "Sign-ins");
        app.wr->tiles(box, {{fmt_num(s["logins_all"].as_int()), "sign-ins since " + day(s["login_first"].as_num()), I_IN, RB},
                            {fmt_num(w["login_days"].as_int()), "days in the last year", I_CAL, RB},
                            {count_of(w["streak"].as_int(), "day", "days"), "in a row at best", I_CLOCK, RB}}, 3);
        Card* c = box->add<Card>();
        c->margin.t = 14;
        app.label(c, "By the hour, in the last year", F().bodyb);
        std::vector<double> v;
        std::vector<std::string> l;
        for (size_t i = 0; i < w["hours"].size(); ++i) v.push_back(w["hours"][i].as_num()), l.push_back(std::to_string(i));
        app.wr->chart(c, v, l, 3, 130);
    }
    if (const Json& d = s["devices"]; !d.empty()) {
        app.section(box, "Devices and apps");
        Card* c = box->add<Card>();
        for (size_t i = 0; i < d.size(); ++i) entry(c, i > 0, d[i][size_t(0)].str(), "first " + day(d[i][size_t(1)].as_num()), "last " + day(d[i][size_t(2)].as_num()));
    }
}

}
