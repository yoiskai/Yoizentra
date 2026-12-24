#include "tiktok/takeout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include "core/text.h"
#include "core/timeutil.h"
#include "core/zip.h"

namespace ly::tiktok {

namespace {

constexpr size_t MAX_JSON = size_t{1} << 30;
constexpr double DAY = 86400;
constexpr double SESSION_GAP = 10 * 60;
constexpr double LONGEST = 3 * 60;
constexpr double UNKNOWN = 15;

const Json* find_list(const Json& j, std::string_view key, const std::vector<std::string>& under, const std::string& parent = "",
                      int depth = 0) {
    if (!j.is_object() || depth > 5) return nullptr;
    bool ok = under.empty();
    for (auto& u : under) ok = ok || contains(parent, u);
    if (ok)
        if (const Json* v = j.find(key); v && (v->is_array() || v->is_object())) return v;
    for (auto& [k, v] : j.items())
        if (const Json* f = find_list(v, key, under, lower(k), depth + 1)) return f;
    return nullptr;
}

const Json::Array& rows(const Json& raw, std::string_view key, const std::vector<std::string>& under = {}) {
    static const Json::Array none;
    const Json* v = find_list(raw, key, under);
    return v && v->is_array() ? v->arr() : none;
}

std::string field(const Json& row, const char* name) {
    if (!row.is_object()) return "";
    if (const Json* v = row.find(name)) return v->str();
    if (const Json* v = row.find(lower(name))) return v->str();
    return "";
}

double when(const std::string& s) {
    int y, m, d, h, mi, sec;
    if (std::sscanf(s.c_str(), "%d-%d-%d%*1[ T]%d:%d:%d", &y, &m, &d, &h, &mi, &sec) != 6) return 0;
    if (y < 2014 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    return static_cast<double>(days_from_civil(y, static_cast<unsigned>(m), static_cast<unsigned>(d))) * DAY + h * 3600 + mi * 60 + sec;
}

int64_t day_no(const std::tm& t) { return days_from_civil(t.tm_year + 1900, static_cast<unsigned>(t.tm_mon + 1), static_cast<unsigned>(t.tm_mday)); }

std::string ymd(int64_t day) { return utc_time_str("%Y-%m-%d", static_cast<double>(day) * DAY + 43200); }

}

fs::path takeout_path() { return data_dir() / "tiktok_wrapped.json"; }

bool unzip_json(std::string_view zip, std::string& json, std::string& err) {
    err = "This .zip is damaged or not finished downloading. Download it from TikTok again.";
    std::vector<ZipEntry> files;
    if (!zip_list(zip, files)) return false;
    bool txt = false;
    const ZipEntry* best = nullptr;
    for (auto& f : files) {
        std::string name = lower(f.name);
        auto ends = [&](std::string_view x) { return name.size() >= x.size() && name.compare(name.size() - x.size(), x.size(), x) == 0; };
        if (ends(".txt")) txt = true;
        if (ends(".json") && f.size && (!best || f.size > best->size)) best = &f;
    }
    if (!best) {
        err = txt ? "This is the TXT version. Ask TikTok for your data again and pick JSON as the file format."
                  : "There's no TikTok data in this .zip.";
        return false;
    }
    if (!best->readable || best->size > MAX_JSON) {
        err = "This .zip can't be read here. Unpack it and pick the .json file inside.";
        return false;
    }
    if (!zip_read(zip, *best, json)) return false;
    err.clear();
    return true;
}

Json count_takeout(const Json& raw) {
    struct Seen {
        double ts;
        const Json* row;
    };
    std::vector<Seen> seen;
    for (auto& r : rows(raw, "VideoList", {"watch", "browsing"}))
        if (double t = when(field(r, "Date")); t > 0) seen.push_back({t, &r});
    if (seen.empty()) return Json();
    std::stable_sort(seen.begin(), seen.end(), [](const Seen& a, const Seen& b) { return a.ts < b.ts; });

    const double until = seen.back().ts;
    const int64_t last = day_no(local_tm(until));
    const int64_t earliest = last - 364;
    auto too_old = [&](double ts) { return ts < until - 367 * DAY || day_no(local_tm(ts)) < earliest; };
    size_t cut = 0;
    while (cut < seen.size() && too_old(seen[cut].ts)) ++cut;
    seen.erase(seen.begin(), seen.begin() + static_cast<ptrdiff_t>(cut));
    const double since = seen.front().ts;
    const int64_t first = day_no(local_tm(since));

    std::vector<int64_t> hours(24), week(7), daily(static_cast<size_t>(last - first + 1));
    std::unordered_map<std::string, int64_t> links;
    double secs = 0;
    int64_t skips = 0, night = 0, sittings = 0;
    struct Sitting {
        double start = 0, secs = 0;
        int64_t n = 0;
    } cur, longest;
    std::string again;
    int64_t again_n = 0;
    for (size_t i = 0; i < seen.size(); ++i) {
        std::tm t = local_tm(seen[i].ts);
        ++hours[static_cast<size_t>(t.tm_hour)];
        ++week[static_cast<size_t>((t.tm_wday + 6) % 7)];
        ++daily[static_cast<size_t>(std::clamp<int64_t>(day_no(t) - first, 0, last - first))];
        if (t.tm_hour < 5) ++night;
        if (std::string l = field(*seen[i].row, "Link"); !l.empty()) {
            int64_t k = ++links[l];
            if (k > again_n) {
                again_n = k;
                again = l;
            }
        }
        double gap = i + 1 < seen.size() ? seen[i + 1].ts - seen[i].ts : 1e9;
        double spent = gap <= LONGEST ? gap : UNKNOWN;
        if (gap <= 2) ++skips;
        secs += spent;
        if (!cur.n) cur.start = seen[i].ts;
        ++cur.n;
        cur.secs = seen[i].ts - cur.start + spent;
        if (gap > SESSION_GAP) {
            ++sittings;
            if (cur.secs > longest.secs) longest = cur;
            cur = {};
        }
    }
    int64_t active = 0, run = 0, streak = 0, top = 0;
    for (size_t i = 0; i < daily.size(); ++i) {
        run = daily[i] ? run + 1 : 0;
        active += daily[i] ? 1 : 0;
        streak = std::max(streak, run);
        if (daily[i] > daily[static_cast<size_t>(top)]) top = static_cast<int64_t>(i);
    }

    auto inside = [&](double ts) { return ts >= since - DAY && ts <= until + DAY; };
    auto count = [&](std::string_view key, const std::vector<std::string>& under = {}) {
        int64_t k = 0;
        for (auto& r : rows(raw, key, under))
            if (inside(when(field(r, "Date")))) ++k;
        return k;
    };
    auto list = [](const std::vector<int64_t>& v) {
        Json a = Json::array();
        for (auto x : v) a.push_back(x);
        return a;
    };

    Json o = Json::object();
    o["v"] = 1;
    o["made"] = unix_now();
    const Json* prof = find_list(raw, "ProfileMap", {});
    std::string me = prof ? (*prof)["userName"].str() : "";
    o["user"] = me;
    o["since"] = since;
    o["until"] = until;
    o["days"] = last - first + 1;
    o["total"] = static_cast<int64_t>(seen.size());
    o["secs"] = std::round(secs);
    o["skips"] = skips;
    o["night"] = night;
    o["hours"] = list(hours);
    o["week"] = list(week);
    o["from"] = ymd(first);
    o["daily"] = list(daily);
    o["busiest"] = ymd(first + top);
    o["busiest_n"] = daily[static_cast<size_t>(top)];
    o["active"] = active;
    o["streak"] = streak;
    o["sittings"] = sittings;
    Json s = Json::object();
    s["start"] = longest.start;
    s["secs"] = longest.secs;
    s["n"] = longest.n;
    o["longest"] = s;
    if (again_n >= 3) {
        Json a = Json::object();
        a["link"] = again;
        a["n"] = again_n;
        o["again"] = a;
    }
    o["likes"] = count("ItemFavoriteList");
    o["saved"] = count("FavoriteVideoList");
    o["comments"] = count("CommentsList");
    o["shares"] = count("ShareHistoryList");
    o["reposts"] = count("RepostList");

    std::map<std::string, int64_t> terms;
    int64_t searches = 0;
    for (auto& r : rows(raw, "SearchList")) {
        std::string t = lower(collapse_ws(trim(field(r, "SearchTerm"))));
        if (t.empty() || !inside(when(field(r, "Date")))) continue;
        ++searches;
        ++terms[t];
    }
    std::vector<std::pair<std::string, int64_t>> tv(terms.begin(), terms.end());
    std::stable_sort(tv.begin(), tv.end(), [](auto& a, auto& b) { return a.second > b.second; });
    o["searches"] = searches;
    Json ts = Json::array();
    for (size_t i = 0; i < tv.size() && i < 5; ++i) ts.push_back(Json::Array{Json(u8_head(tv[i].first, 60)), Json(tv[i].second)});
    o["terms"] = ts;

    struct Chat {
        std::string name;
        int64_t mine = 0, theirs = 0, videos = 0;
    };
    std::vector<Chat> chats;
    int64_t msgs = 0;
    if (const Json* h = find_list(raw, "ChatHistory", {}); h && h->is_object())
        for (auto& [key, v] : h->items()) {
            Chat c;
            c.name = key;
            if (const char* p = "Chat History with "; c.name.rfind(p, 0) == 0) c.name = c.name.substr(std::strlen(p));
            c.name = trim(c.name);
            while (!c.name.empty() && c.name.back() == ':') c.name.pop_back();
            for (auto& m : v.arr()) {
                if (!inside(when(field(m, "Date")))) continue;
                std::string from = field(m, "From"), text = field(m, "Content");
                ++(from == c.name || (!me.empty() && from != me) ? c.theirs : c.mine);
                if (contains(text, "tiktok.com/") || contains(text, "tiktokv.com/")) ++c.videos;
            }
            msgs += c.mine + c.theirs;
            if (c.mine + c.theirs && !c.name.empty()) chats.push_back(c);
        }
    std::stable_sort(chats.begin(), chats.end(), [](auto& a, auto& b) { return a.mine + a.theirs > b.mine + b.theirs; });
    o["msgs"] = msgs;
    Json pl = Json::array();
    for (size_t i = 0; i < chats.size() && i < 5; ++i) {
        Json p = Json::object();
        p["name"] = chats[i].name;
        p["mine"] = chats[i].mine;
        p["theirs"] = chats[i].theirs;
        p["videos"] = chats[i].videos;
        pl.push_back(p);
    }
    o["people"] = pl;
    return o;
}

Json read_takeout(const fs::path& file, std::string& err) {
    std::string data, text;
    if (!read_file(file, data)) {
        err = "Couldn't open the file.";
        return Json();
    }
    if (data.rfind("PK", 0) == 0) {
        if (!unzip_json(data, text, err)) return Json();
        data.clear();
        data.shrink_to_fit();
    } else text = std::move(data);
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);
    Json raw;
    if (!Json::try_parse(text, raw) || !raw.is_object()) {
        err = "This isn't TikTok's data file. Pick the .zip TikTok gave you, or the .json inside it.";
        return Json();
    }
    Json o = count_takeout(raw);
    if (o.is_null())
        err = "There's no watch history in this file. Ask TikTok for your data again with \"Your Activity\" ticked.";
    return o;
}

}
