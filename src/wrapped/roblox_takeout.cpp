#include "wrapped/roblox_takeout.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

#include "core/app_info.h"
#include "core/text.h"
#include "core/timeutil.h"
#include "core/zip.h"
#include "net/http.h"
#include "wrapped/util.h"

namespace ly::roblox {

namespace {

constexpr size_t MAX_TABLE = size_t{1} << 28;
constexpr double DAY = 86400;

class Table {
public:
    explicit Table(const std::string& text) {
        std::string_view s = text;
        if (s.substr(0, 3) == "\xEF\xBB\xBF") s.remove_prefix(3);
        std::vector<std::string> row;
        std::string cell;
        bool quoted = false, any = false;
        auto end_cell = [&] {
            row.push_back(std::move(cell));
            cell.clear();
        };
        auto end_row = [&] {
            if (!any) return;
            any = false;
            end_cell();
            if (cols_.empty()) {
                for (size_t i = 0; i < row.size(); ++i) cols_[lower(trim(row[i]))] = i;
            } else rows_.push_back(std::move(row));
            row.clear();
        };
        for (size_t i = 0; i < s.size(); ++i) {
            char c = s[i];
            if (quoted) {
                if (c != '"') cell += c;
                else if (i + 1 < s.size() && s[i + 1] == '"') cell += s[++i];
                else quoted = false;
            } else if (c == '\n') end_row();
            else if (c != '\r') {
                any = true;
                if (c == '"') quoted = true;
                else if (c == ',') end_cell();
                else cell += c;
            }
        }
        end_row();
    }
    size_t size() const { return rows_.size(); }
    const std::string& get(size_t row, const char* col) const {
        static const std::string none;
        auto it = cols_.find(col);
        return it == cols_.end() || it->second >= rows_[row].size() ? none : rows_[row][it->second];
    }
    double num(size_t row, const char* col) const { return std::atof(get(row, col).c_str()); }

private:
    std::map<std::string, size_t> cols_;
    std::vector<std::vector<std::string>> rows_;
};

double when(const std::string& s) {
    int y = 0, m = 0, d = 0, h = 0, mi = 0, sec = 0;
    if (std::sscanf(s.c_str(), "%d-%d-%d%*1[ T]%d:%d:%d", &y, &m, &d, &h, &mi, &sec) < 3) return 0;
    if (y < 2004 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    return static_cast<double>(days_from_civil(y, static_cast<unsigned>(m), static_cast<unsigned>(d))) * DAY + h * 3600 + mi * 60 + sec;
}

int64_t day_no(double ts) {
    std::tm t = local_tm(ts);
    return days_from_civil(t.tm_year + 1900, static_cast<unsigned>(t.tm_mon + 1), static_cast<unsigned>(t.tm_mday));
}
int month_no(double ts) {
    std::tm t = local_tm(ts);
    return (t.tm_year + 1900) * 12 + t.tm_mon;
}

int64_t id_of(const std::string& s) {
    if (s.empty() || s.find_first_of("eE") != std::string::npos) return 0;
    return std::strtoll(s.c_str(), nullptr, 10);
}

std::string kind_of(const std::string& product, const std::string& high) {
    if (high == "Avatar Item") return "Avatar";
    if (product == "Game Pass") return "Game passes";
    if (product == "Private Server Product") return "Private servers";
    if (high == "Game Item") return "Inside games";
    return "Fees and the rest";
}

std::string wear_of(const std::string& type) {
    if (type.empty()) return "Bundles";
    if (type == "Emote Animation") return "Emotes";
    if (contains(type, "Accessory")) return replace_all(type, "Accessory", "accessories");
    return type == "Pants" || type == "Gear" ? type : type + "s";
}

std::string device_of(const std::string& s) {
    const std::string t = lower(s);
    if (t.empty() || t == "overall" || t == "unknown") return "";
    if (contains(t, "studio")) return "Roblox Studio";
    if (t.rfind("android", 0) == 0) return contains(t, "tablet") ? "Android tablet" : contains(t, "phone") ? "Android phone" : "Android";
    if (contains(t, "universal app")) return "Windows app";
    return u8_head(s, 28);
}

Json pair_of(const std::string& a, Json b) {
    Json p = Json::array();
    p.push_back(a);
    p.push_back(std::move(b));
    return p;
}

Json month_list(const std::map<int, int64_t>& by_month, int last) {
    Json out = Json::array();
    for (int m = last - 11; m <= last; ++m) {
        char k[24];
        std::snprintf(k, sizeof k, "%04d-%02d", m / 12, m % 12 + 1);
        auto it = by_month.find(m);
        out.push_back(pair_of(k, it == by_month.end() ? int64_t{0} : it->second));
    }
    return out;
}

using Sums = std::pair<int64_t, int64_t>;

template <class K>
std::vector<std::pair<K, Sums>> biggest(const std::map<K, Sums>& m) {
    std::vector<std::pair<K, Sums>> v(m.begin(), m.end());
    std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second.first > b.second.first; });
    return v;
}

}

fs::path takeout_path() { return data_dir() / "roblox_year.json"; }
fs::path takeout_img_dir() { return data_dir() / "roblox_year_img"; }

Json count_takeout(const std::function<std::string(std::string_view)>& table) {
    const Table buys(table("virtual-economy-transactions")), logins(table("login-history")), me(table("-user.csv")),
        names(table("previous-display-names")), handles(table("previous-usernames")), earned(table("user-robux-earnings")),
        paid(table("billing-history")), rules(table("moderation-history")), seen(table("device-history")), payouts(table("user-group-payouts"));

    struct Buy {
        double ts;
        int64_t price;
        size_t row;
    };
    std::vector<Buy> all;
    double until = 0;
    for (size_t i = 0; i < buys.size(); ++i) {
        if (lower(buys.get(i, "purchase_status")) != "success") continue;
        double ts = when(buys.get(i, "payment_created_utc"));
        if (ts <= 0) ts = when(buys.get(i, "sale_created_utc"));
        if (ts <= 0) continue;
        all.push_back({ts, static_cast<int64_t>(buys.num(i, "total_price")), i});
        until = std::max(until, ts);
    }
    for (size_t i = 0; i < logins.size(); ++i) until = std::max(until, when(logins.get(i, "created_utc")));
    if (until <= 0) return Json();
    const int64_t last = day_no(until), first = last - 364;
    auto in_year = [&](double ts) { return ts > 0 && day_no(ts) >= first && day_no(ts) <= last; };

    Json o = Json::object();
    o["v"] = 1;
    o["from"] = "file";
    o["until"] = until;
    o["since"] = static_cast<double>(first) * DAY + 43200;
    o["days"] = 365;
    Json user = Json::object();
    if (me.size()) {
        user["id"] = id_of(me.get(0, "user_id"));
        user["name"] = me.get(0, "user_name");
        user["display"] = trim(me.get(0, "display_name")).empty() ? me.get(0, "user_name") : me.get(0, "display_name");
        user["created"] = when(me.get(0, "created_utc"));
    }
    o["user"] = user;

    int64_t spent = 0, count = 0, free = 0, all_spent = 0, servers = 0;
    std::map<std::string, Sums> kinds;
    std::map<int64_t, Sums> games, days;
    std::map<int, int64_t> months;
    std::vector<Buy> year;
    std::map<std::string, Sums> wear, again;
    int64_t wear_n = 0, uploads = 0;
    const Buy* oldest = nullptr;
    for (auto& b : all) {
        if (b.price > 0) {
            all_spent += b.price;
            if (!oldest || b.ts < oldest->ts) oldest = &b;
        }
        if (!in_year(b.ts)) continue;
        const std::string &product = buys.get(b.row, "product_type"), &high = buys.get(b.row, "product_type_high_level");
        if (product == "Private Server Product") ++servers;
        if (high == "Avatar Item") {
            ++wear[wear_of(buys.get(b.row, "asset_type"))].first;
            ++wear_n;
        }
        if (b.price <= 0) {
            free += high == "Avatar Item";
            continue;
        }
        year.push_back(b);
        spent += b.price;
        ++count;
        auto add = [&](Sums& p) {
            p.first += b.price;
            ++p.second;
        };
        add(kinds[kind_of(product, high)]);
        const std::string item = collapse_ws(buys.get(b.row, "item_name"));
        uploads += item.rfind("Upload Fee", 0) == 0;
        if (high == "Game Item" && product != "Private Server Product" && !item.empty()) {
            Sums& p = again[item + "\n" + buys.get(b.row, "product_universe_id")];
            ++p.first;
            p.second += b.price;
        }
        add(days[day_no(b.ts)]);
        months[month_no(b.ts)] += b.price;
        if (int64_t g = id_of(buys.get(b.row, "product_universe_id")); g > 0) add(games[g]);
    }
    o["spent"] = spent;
    o["count"] = count;
    o["free"] = free;
    o["servers"] = servers;
    o["all_spent"] = all_spent;
    o["game_count"] = static_cast<int64_t>(games.size());
    Json kj = Json::array();
    for (auto& [k, v] : biggest(kinds)) kj.push_back(pair_of(k, v.first));
    o["kinds"] = kj;
    Json wj = Json::array();
    for (auto& [k, v] : biggest(wear))
        if (wj.size() < 6) wj.push_back(pair_of(k, v.first));
    o["wear"] = wj;
    o["wear_n"] = wear_n;
    o["uploads"] = uploads;
    if (!again.empty()) {
        auto top = biggest(again)[0];
        Json a = Json::object();
        a["name"] = u8_head(top.first.substr(0, top.first.find('\n')), 80);
        a["count"] = top.second.first;
        a["robux"] = top.second.second;
        o["again"] = a;
    }
    if (oldest) {
        const std::string name = collapse_ws(buys.get(oldest->row, "item_name"));
        Json a = Json::object();
        a["name"] = u8_head(name, 80);
        a["price"] = oldest->price;
        a["when"] = oldest->ts;
        if (!name.empty()) o["first_buy"] = a;
    }

    std::stable_sort(year.begin(), year.end(), [](const Buy& a, const Buy& b) { return a.price > b.price; });
    Json items = Json::array();
    for (size_t i = 0; i < year.size() && i < 5; ++i) {
        const size_t row = year[i].row;
        Json it = Json::object();
        const std::string name = collapse_ws(buys.get(row, "item_name")), product = buys.get(row, "product_type");
        it["name"] = name.empty() ? product : u8_head(name, 80);
        it["price"] = year[i].price;
        it["when"] = year[i].ts;
        const bool bundle = product == "Bundle Product", pass = product == "Game Pass";
        it["pic"] = bundle ? "bundle" : pass ? "pass" : buys.get(row, "asset_id").empty() ? "" : "asset";
        it["id"] = id_of(buys.get(row, bundle || pass ? "product_target_id" : "asset_id"));
        items.push_back(it);
    }
    o["items"] = items;

    Json gj = Json::array();
    for (auto& [id, v] : biggest(games)) {
        if (gj.size() >= 5) break;
        Json g = Json::object();
        g["id"] = id;
        g["name"] = "";
        g["robux"] = v.first;
        gj.push_back(g);
    }
    o["games"] = gj;
    o["months"] = month_list(months, month_no(until));
    if (!days.empty()) {
        auto best = biggest(days)[0];
        Json d = Json::object();
        d["day"] = utc_time_str("%Y-%m-%d", static_cast<double>(best.first) * DAY + 43200);
        d["robux"] = best.second.first;
        d["count"] = best.second.second;
        o["big_day"] = d;
    }
    int64_t got = 0, sales = 0, groups = 0;
    for (size_t i = 0; i < earned.size(); ++i) {
        double ts = when(earned.get(i, "date"));
        if (!in_year(ts > 0 ? ts + 43200 : 0)) continue;
        got += static_cast<int64_t>(earned.num(i, "overall_earnings"));
        sales += static_cast<int64_t>(earned.num(i, "seller_earnings"));
        groups += static_cast<int64_t>(earned.num(i, "group_payout_earnings"));
    }
    Json ej = Json::object();
    ej["total"] = got;
    ej["sales"] = sales;
    ej["groups"] = groups;
    std::map<std::string, Sums> from;
    for (size_t i = 0; i < payouts.size(); ++i)
        if (std::string g = collapse_ws(payouts.get(i, "group_name")); !g.empty() && lower(payouts.get(i, "currency")) == "robux" && in_year(when(payouts.get(i, "created_utc"))))
            from[g].first += static_cast<int64_t>(payouts.num(i, "amount"));
    if (!from.empty()) ej["group"] = u8_head(biggest(from)[0].first, 60);
    o["earned"] = ej;

    std::vector<int64_t> hours(24);
    std::set<int64_t> login_days;
    std::vector<int64_t> per_day(365);
    int64_t login_n = 0;
    for (size_t i = 0; i < logins.size(); ++i) {
        double ts = when(logins.get(i, "created_utc"));
        if (!in_year(ts)) continue;
        ++login_n;
        ++hours[static_cast<size_t>(local_tm(ts).tm_hour)];
        login_days.insert(day_no(ts));
        ++per_day[static_cast<size_t>(day_no(ts) - first)];
    }
    Json hj = Json::array();
    for (auto h : hours) hj.push_back(h);
    o["hours"] = hj;
    o["logins"] = login_n;
    o["login_days"] = static_cast<int64_t>(login_days.size());
    std::string cal;
    int64_t run = 0, streak = 0, most = 0;
    for (auto n : per_day) {
        cal += static_cast<char>('0' + std::min<int64_t>(9, n));
        run = n ? run + 1 : 0;
        streak = std::max(streak, run);
        most = std::max(most, n);
    }
    o["calendar"] = login_n ? cal : std::string();
    o["streak"] = streak;
    o["most_logins"] = most;

    std::map<std::string, std::pair<double, double>> devs;
    for (size_t i = 0; i < seen.size(); ++i) {
        const std::string n = device_of(trim(seen.get(i, "platform_type")));
        const double a = when(seen.get(i, "first_observed")), b = when(seen.get(i, "last_observed"));
        if (n.empty() || a <= 0 || b <= 0) continue;
        auto [it, fresh] = devs.try_emplace(n, a, b);
        if (!fresh) it->second = {std::min(it->second.first, a), std::max(it->second.second, b)};
    }
    std::vector<std::pair<std::string, double>> dv;
    for (auto& [n, p] : devs)
        if (p.second >= static_cast<double>(first) * DAY) dv.emplace_back(n, p.first);
    std::stable_sort(dv.begin(), dv.end(), [](auto& a, auto& b) { return a.second < b.second; });
    Json dj = Json::array();
    for (auto& [n, ts] : dv) dj.push_back(pair_of(n, ts));
    o["devices"] = dj;

    std::vector<std::pair<double, std::string>> dn;
    for (size_t i = 0; i < names.size(); ++i)
        if (std::string s = trim(names.get(i, "display_name")); !s.empty()) dn.emplace_back(when(names.get(i, "first_used_utc")), s);
    std::stable_sort(dn.begin(), dn.end(), [](auto& a, auto& b) { return a.first > b.first; });
    int64_t changed = 0, handles_n = 0;
    std::vector<std::string> wall, recent;
    if (me.size() && !trim(me.get(0, "display_name")).empty()) recent.push_back(u8_head(trim(me.get(0, "display_name")), 24));
    for (auto& [ts, s] : dn) {
        changed += in_year(ts);
        std::string head = u8_head(s, 24);
        if (wall.size() < 100 && std::find(wall.begin(), wall.end(), head) == wall.end() && (recent.empty() || head != recent[0])) wall.push_back(head);
        if (recent.size() < 6 && std::find(recent.begin(), recent.end(), head) == recent.end()) recent.push_back(head);
    }
    std::vector<std::pair<double, std::string>> hn;
    for (size_t i = 0; i < handles.size(); ++i) {
        const double ts = when(handles.get(i, "change_date"));
        handles_n += in_year(ts);
        if (std::string s = trim(handles.get(i, "name")); !s.empty()) hn.emplace_back(ts, u8_head(s, 24));
    }
    std::stable_sort(hn.begin(), hn.end(), [](auto& a, auto& b) { return a.first > b.first; });
    Json nj = Json::object(), nl = Json::array(), nw = Json::array(), nh = Json::array();
    for (auto& s : wall) nw.push_back(s);
    for (auto& [ts, s] : hn) nh.push_back(s);
    nj["wall"] = nw;
    nj["past"] = nh;
    for (auto& s : recent) nl.push_back(s);
    nj["year"] = changed;
    nj["all"] = static_cast<int64_t>(dn.size());
    nj["handles"] = handles_n;
    nj["list"] = nl;
    o["names"] = nj;

    std::map<std::string, double> money, money_all;
    int64_t pays = 0;
    for (size_t i = 0; i < paid.size(); ++i) {
        if (lower(paid.get(i, "status")) != "succeeded" || paid.num(i, "amount") <= 0) continue;
        money_all[u8_head(paid.get(i, "currency_code"), 4)] += paid.num(i, "amount");
        if (!in_year(when(paid.get(i, "timestamp_utc")))) continue;
        money[u8_head(paid.get(i, "currency_code"), 4)] += paid.num(i, "amount");
        ++pays;
    }
    Json mj = Json::array(), ma = Json::array();
    for (auto& [cur, sum] : money_all) ma.push_back(pair_of(cur, sum));
    o["money_all"] = ma;
    for (auto& [cur, sum] : money) mj.push_back(pair_of(cur, sum));
    o["money"] = mj;
    o["pays"] = pays;
    int64_t warns = 0, bans = 0, game_bans = 0, all_warns = 0, all_bans = 0;
    double longest = 0;
    std::vector<std::string> out_of;
    for (size_t i = 0; i < rules.size(); ++i) {
        if (!rules.get(i, "invalidated_utc").empty()) continue;
        const std::string t = lower(rules.get(i, "type"));
        const bool warn = t == "warn", in_game = t == "experience ban", ban = !in_game && contains(t, "ban");
        all_warns += warn;
        all_bans += ban;
        if (!in_year(when(rules.get(i, "created_utc")))) continue;
        warns += warn;
        bans += ban;
        game_bans += in_game;
        if (const double a = when(rules.get(i, "start_utc")), b = when(rules.get(i, "end_utc")); ban && a > 0 && b > a) longest = std::max(longest, b - a);
        std::string g = u8_head(collapse_ws(rules.get(i, "universe_name")), 60);
        if (in_game && !g.empty() && std::find(out_of.begin(), out_of.end(), g) == out_of.end()) out_of.push_back(g);
    }
    Json oj = Json::array();
    for (auto& g : out_of) oj.push_back(g);
    o["game_bans"] = game_bans;
    o["banned_from"] = oj;
    o["ban_days"] = longest / DAY;
    o["all_warns"] = all_warns;
    o["all_bans"] = all_bans;
    o["warns"] = warns;
    o["bans"] = bans;

    Json st = Json::object();
    auto year_of = [](double ts) { return local_tm(ts).tm_year + 1900; };
    auto year_list = [](const std::map<int, Sums>& m) {
        Json out = Json::array();
        for (auto it = m.rbegin(); it != m.rend(); ++it) {
            Json x = pair_of(std::to_string(it->first), it->second.first);
            x.push_back(it->second.second);
            out.push_back(x);
        }
        return out;
    };
    auto sums_list = [](const std::map<std::string, Sums>& m) {
        Json out = Json::array();
        for (auto& [k, v] : biggest(m)) {
            Json x = pair_of(k, v.first);
            x.push_back(v.second);
            out.push_back(x);
        }
        return out;
    };
    {
        std::map<int, Sums> by_year, got_year;
        std::map<std::string, Sums> sorts, groups_all;
        std::map<int64_t, Sums> places;
        int64_t n = 0, free_n = 0, got_all = 0;
        std::stable_sort(all.begin(), all.end(), [](const Buy& a, const Buy& b) { return a.ts > b.ts; });
        Json list = Json::array();
        for (auto& b : all) {
            const std::string &product = buys.get(b.row, "product_type"), kind = kind_of(product, buys.get(b.row, "product_type_high_level"));
            std::string name = u8_head(collapse_ws(buys.get(b.row, "item_name")), 80);
            const int64_t g = id_of(buys.get(b.row, "product_universe_id"));
            if (b.price > 0) {
                ++n;
                for (Sums* p : {&by_year[year_of(b.ts)], &sorts[kind]}) p->first += b.price, ++p->second;
                if (g > 0) places[g].first += b.price, ++places[g].second;
            } else ++free_n;
            if (list.size() >= 5000) continue;
            Json x = Json::array();
            x.push_back(b.ts);
            x.push_back(b.price);
            x.push_back(name.empty() ? product : name);
            x.push_back(kind);
            x.push_back(g);
            list.push_back(x);
        }
        st["buys"] = list;
        st["buys_n"] = n;
        st["free_n"] = free_n;
        st["spent_years"] = year_list(by_year);
        st["kinds"] = sums_list(sorts);
        st["games_n"] = static_cast<int64_t>(places.size());
        Json pl = Json::array();
        for (auto& [id, v] : biggest(places)) {
            if (pl.size() >= 200) break;
            Json g = Json::object();
            g["id"] = id;
            g["name"] = "";
            g["robux"] = v.first;
            g["count"] = v.second;
            pl.push_back(g);
        }
        st["games"] = pl;
        for (size_t i = 0; i < earned.size(); ++i) {
            const double ts = when(earned.get(i, "date"));
            const int64_t v = static_cast<int64_t>(earned.num(i, "overall_earnings"));
            if (ts <= 0 || v <= 0) continue;
            got_all += v;
            got_year[year_of(ts + 43200)].first += v;
        }
        st["earned_all"] = got_all;
        st["earned_years"] = year_list(got_year);
        for (size_t i = 0; i < payouts.size(); ++i)
            if (std::string g = collapse_ws(payouts.get(i, "group_name")); !g.empty() && lower(payouts.get(i, "currency")) == "robux") {
                Sums& p = groups_all[u8_head(g, 60)];
                p.first += static_cast<int64_t>(payouts.num(i, "amount"));
                ++p.second;
            }
        st["groups"] = sums_list(groups_all);
    }
    {
        std::vector<std::pair<double, size_t>> order;
        for (size_t i = 0; i < paid.size(); ++i)
            if (lower(paid.get(i, "status")) == "succeeded" && paid.num(i, "amount") > 0) order.emplace_back(when(paid.get(i, "timestamp_utc")), i);
        std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
        Json list = Json::array();
        for (auto& [ts, i] : order) {
            Json x = Json::array();
            x.push_back(ts);
            x.push_back(paid.num(i, "amount"));
            x.push_back(u8_head(paid.get(i, "currency_code"), 4));
            x.push_back(u8_head(collapse_ws(paid.get(i, "product_name")), 60));
            list.push_back(x);
        }
        st["pays"] = list;
    }
    Json sn = Json::array(), sh = Json::array();
    for (auto& [ts, s] : dn) sn.push_back(pair_of(u8_head(s, 40), ts));
    for (auto& [ts, s] : hn) sh.push_back(pair_of(s, ts));
    st["names"] = sn;
    st["handles"] = sh;
    {
        std::vector<std::pair<double, size_t>> order;
        int64_t gone = 0;
        for (size_t i = 0; i < rules.size(); ++i) {
            if (rules.get(i, "invalidated_utc").empty()) order.emplace_back(when(rules.get(i, "created_utc")), i);
            else ++gone;
        }
        std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
        Json list = Json::array();
        for (auto& [ts, i] : order) {
            const std::string t = lower(rules.get(i, "type"));
            Json x = Json::object();
            x["kind"] = t == "warn" ? "warn" : t == "experience ban" ? "game" : contains(t, "ban") ? "ban" : "other";
            x["when"] = ts;
            x["start"] = when(rules.get(i, "start_utc"));
            x["end"] = when(rules.get(i, "end_utc"));
            x["game"] = u8_head(collapse_ws(rules.get(i, "universe_name")), 80);
            x["note"] = u8_head(collapse_ws(rules.get(i, "note")), 400);
            list.push_back(x);
        }
        st["rules"] = list;
        st["rules_void"] = gone;
    }
    int64_t logins_all = 0;
    double login_first = 0;
    for (size_t i = 0; i < logins.size(); ++i)
        if (const double ts = when(logins.get(i, "created_utc")); ts > 0) {
            ++logins_all;
            login_first = login_first > 0 ? std::min(login_first, ts) : ts;
        }
    st["logins_all"] = logins_all;
    st["login_first"] = login_first;
    std::vector<std::pair<std::string, std::pair<double, double>>> dl(devs.begin(), devs.end());
    std::stable_sort(dl.begin(), dl.end(), [](auto& a, auto& b) { return a.second.second > b.second.second; });
    Json ds = Json::array();
    for (auto& [n, p] : dl) {
        Json x = pair_of(n, p.first);
        x.push_back(p.second);
        ds.push_back(x);
    }
    st["devices"] = ds;
    o["stats"] = st;
    return count || login_n ? o : Json();
}

Json read_takeout(const fs::path& file, std::string& err) {
    std::string data;
    if (!read_file(file, data)) {
        err = "Couldn't open the file.";
        return Json();
    }
    if (data.rfind("PK", 0) != 0) {
        err = "Pick the .zip Roblox gave you, just as it is. There's no need to unpack it.";
        return Json();
    }
    const char* broken = "This .zip is damaged or not finished downloading. Download it from Roblox again.";
    std::vector<ZipEntry> files;
    if (!zip_list(data, files)) {
        err = broken;
        return Json();
    }
    bool damaged = false;
    Json o = count_takeout([&](std::string_view want) {
        std::string text;
        for (auto& f : files) {
            const std::string name = lower(f.name);
            if (!contains(name, want) || name.size() < 4 || name.compare(name.size() - 4, 4, ".csv") != 0) continue;
            if (f.size > MAX_TABLE || !zip_read(data, f, text)) {
                damaged = true;
                text.clear();
            }
            break;
        }
        return text;
    });
    if (o.is_null()) err = damaged ? broken : "This isn't Roblox's data file, or it's empty.";
    return o;
}

void dress_takeout(Json& o) {
    if (std::getenv("YOIZENTRA_OFFLINE") && !std::getenv("YOIZENTRA_RBW_NET")) return;
    const net::Headers head = {{"User-Agent", BROWSER_UA}};
    auto ask = [&](const std::string& url) {
        try {
            auto r = net::get(url, head, 10000);
            if (r.ok()) return r.json();
        } catch (const std::exception& e) {
            log_line(std::string("roblox: wrapped: ") + e.what());
        }
        return Json();
    };
    std::error_code ec;
    fs::create_directories(takeout_img_dir(), ec);
    Json imgs = Json::object();
    auto fetch = [&](const Json& found, const std::function<std::string(int64_t)>& key) {
        for (auto& d : found["data"].arr()) {
            const std::string url = d["imageUrl"].str(), k = key(d["targetId"].as_int());
            if (k.empty() || d["state"].str() != "Completed" || url.rfind("https://", 0) != 0) continue;
            try {
                auto r = net::get(url, head, 10000);
                const std::string name = replace_all(k, ":", "_") + ".png";
                if (r.ok() && !r.body.empty() && write_file(takeout_img_dir() / widen(name), r.body)) imgs[k] = "roblox_year_img/" + name;
            } catch (const std::exception&) {
            }
        }
    };
    const std::string T = "https://thumbnails.roblox.com/v1/", tail = "&format=Png&isCircular=false";
    if (int64_t id = o["user"]["id"].as_int(); id > 0) {
        const std::string u = std::to_string(id);
        fetch(ask(T + "users/avatar-headshot?size=150x150" + tail + "&userIds=" + u), [](int64_t) { return std::string("head"); });
        fetch(ask(T + "users/avatar?size=420x420" + tail + "&userIds=" + u), [](int64_t) { return std::string("body"); });
    }
    std::string ids;
    for (auto& g : o["games"].arr()) ids += (ids.empty() ? "" : ",") + std::to_string(g["id"].as_int());
    if (!ids.empty()) {
        const Json found = ask("https://games.roblox.com/v1/games?universeIds=" + ids);
        for (auto& f : found["data"].arr())
            for (auto& g : o["games"].arr())
                if (g["id"].as_int() == f["id"].as_int()) g["name"] = u8_head(collapse_ws(f["name"].str()), 80);
        fetch(ask(T + "games/icons?size=150x150&returnPolicy=PlaceHolder" + tail + "&universeIds=" + ids),
              [](int64_t id) { return "g:" + std::to_string(id); });
    }
    auto& all = o["stats"]["games"].arr();
    for (size_t at = 0; at < all.size(); at += 50) {
        std::string some;
        for (size_t i = at; i < std::min(all.size(), at + 50); ++i) some += (some.empty() ? "" : ",") + std::to_string(all[i]["id"].as_int());
        const Json found = ask("https://games.roblox.com/v1/games?universeIds=" + some);
        for (auto& f : found["data"].arr())
            for (size_t i = at; i < std::min(all.size(), at + 50); ++i)
                if (all[i]["id"].as_int() == f["id"].as_int()) all[i]["name"] = u8_head(collapse_ws(f["name"].str()), 80);
    }
    std::string more;
    for (size_t i = 0; i < all.size() && i < 30; ++i)
        if (const std::string id = std::to_string(all[i]["id"].as_int()); imgs["g:" + id].str().empty()) more += (more.empty() ? "" : ",") + id;
    if (!more.empty())
        fetch(ask(T + "games/icons?size=150x150&returnPolicy=PlaceHolder" + tail + "&universeIds=" + more), [](int64_t id) { return "g:" + std::to_string(id); });
    const std::pair<const char*, std::string> sorts[] = {{"asset", T + "assets?size=150x150" + tail + "&assetIds="},
                                                         {"bundle", T + "bundles/thumbnails?size=150x150" + tail + "&bundleIds="},
                                                         {"pass", T + "game-passes?size=150x150" + tail + "&gamePassIds="}};
    for (auto& [sort, url] : sorts) {
        std::string list;
        std::map<int64_t, std::string> slot;
        const auto& items = o["items"].arr();
        for (size_t i = 0; i < items.size(); ++i) {
            const int64_t id = items[i]["id"].as_int();
            if (items[i]["pic"].str() != sort || id <= 0 || slot.count(id)) continue;
            slot[id] = "i:" + std::to_string(i);
            list += (list.empty() ? "" : ",") + std::to_string(id);
        }
        if (!list.empty()) fetch(ask(url + list), [&](int64_t id) { return slot.count(id) ? slot[id] : std::string(); });
    }
    o["imgs"] = imgs;
}

Json year_from_scan(const Json& r) {
    const Json &sp = r["robux"], &b = r["badges"];
    if (!r["user"].is_object()) return Json();
    Json o = Json::object();
    const double until = r["when"].as_num();
    const int64_t days = r["days"].as_int();
    o["v"] = 1;
    o["from"] = "scan";
    o["until"] = until;
    o["since"] = r["since"].as_num();
    o["days"] = days;
    Json user = Json::object();
    for (const char* k : {"id", "name", "display", "created"}) user[k] = r["user"][k];
    o["user"] = user;
    o["spent"] = sp["spent"].as_int();
    o["free"] = sp["free"].as_int();
    o["count"] = std::max<int64_t>(0, sp["count"].as_int() - sp["free"].as_int());

    std::map<std::string, Sums> kinds;
    for (auto& t : sp["by_type"].arr()) {
        const std::string k = t[size_t(0)].str();
        const int64_t v = static_cast<int64_t>(t[size_t(1)].as_num());
        if (v <= 0) continue;
        kinds[k == "GamePass" ? "Game passes" : k == "DeveloperProduct" ? "Inside games" : contains(k, "Server") ? "Private servers"
              : k == "Asset" || k == "Bundle" ? "Avatar" : "Fees and the rest"].first += v;
    }
    Json kj = Json::array();
    for (auto& [k, v] : biggest(kinds)) kj.push_back(pair_of(k, v.first));
    o["kinds"] = kj;

    Json items = Json::array(), imgs = Json::object();
    for (auto& x : sp["items"].arr()) {
        if (items.size() >= 5 || x["price"].as_int() <= 0) break;
        Json it = Json::object();
        for (const char* k : {"name", "price", "when"}) it[k] = x[k];
        items.push_back(it);
    }
    o["items"] = items;
    auto picture = [&](const std::string& from, const std::string& to) {
        if (std::string f = r["imgs"][from].str(); !f.empty()) imgs[to] = "roblox_img/" + f;
    };
    picture("u:" + std::to_string(r["user"]["id"].as_int()), "head");
    picture("body", "body");
    Json gj = Json::array();
    for (auto& x : sp["by_game"].arr()) {
        if (gj.size() >= 5 || x[size_t(1)].as_num() <= 0) break;
        Json g = Json::object();
        g["name"] = x[size_t(0)].str();
        g["robux"] = static_cast<int64_t>(x[size_t(1)].as_num());
        g["id"] = 0;
        for (auto& y : b["games"].arr())
            if (y["name"].str() == g["name"].str()) {
                const std::string k = "g:" + std::to_string(y["id"].as_int());
                g["id"] = y["id"].as_int();
                picture(k, k);
            }
        gj.push_back(g);
    }
    o["games"] = gj;

    if (days == 0 || days >= 365) {
        std::map<int, int64_t> months;
        for (auto& x : sp["months"].arr()) {
            int y = 0, m = 0;
            if (std::sscanf(x[size_t(0)].str().c_str(), "%d-%d", &y, &m) == 2) months[y * 12 + m - 1] += static_cast<int64_t>(x[size_t(1)].as_num());
        }
        o["months"] = month_list(months, month_no(until));
    }
    Json badges = Json::object();
    badges["count"] = b["count"].as_int();
    badges["games"] = b["game_count"].as_int();
    badges["streak"] = b["streak"].as_int();
    if (!b["rarest"].empty()) {
        badges["rare"] = b["rarest"][size_t(0)]["name"].str();
        badges["rate"] = b["rarest"][size_t(0)]["rate"].as_num();
    }
    if (!b["games"].empty()) badges["top"] = b["games"][size_t(0)]["name"].str();
    o["badges"] = badges;
    Json nj = Json::object(), nh = Json::array();
    const auto& past = r["past_names"].arr();
    for (size_t i = past.size(); i-- > 0;)
        if (!trim(past[i].str()).empty()) nh.push_back(u8_head(trim(past[i].str()), 24));
    nj["past"] = nh;
    o["names"] = nj;
    o["friends"] = r["counts"]["friends"].as_int();
    o["imgs"] = imgs;
    return o;
}

}
