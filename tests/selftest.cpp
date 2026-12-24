#include <windows.h>

#include <cstdio>
#include <set>
#include <map>
#include <string>

#include "core/app_info.h"
#include "core/config.h"
#include "core/json.h"
#include "core/paths.h"
#include "core/secret.h"
#include "core/text.h"
#include "discord/api.h"
#include "discord/webhook.h"
#include "lyrics/lrc.h"
#include "lyrics/spotify_client.h"
#include "tiktok/takeout.h"
#include "wrapped/chats.h"
#include "wrapped/roblox_takeout.h"
#include "wrapped/view.h"

using namespace ly;

static int g_fail = 0, g_ok = 0;

static void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_ok;
    } else {
        ++g_fail;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

static Json opt_str(const std::optional<std::string>& s) { return s ? Json(*s) : Json(); }

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::string path = argc > 1 ? argv[1] : "tests/cases.json";
    std::string text;
    if (!read_file(widen(path), text)) {
        std::printf("can't read %s\n", path.c_str());
        return 2;
    }
    Json c = Json::parse(text);

    {
        Json j = Json::parse(R"({"a":1,"b":[true,null,2.5,"xé🎵"],"c":{"d":"e"}})");
        check(j["b"][3].as_str() == "x\xC3\xA9\xF0\x9F\x8E\xB5", "json unicode escapes");
        check(Json::parse(j.dump()) == j, "json round trip");
        check(Json::parse(j.dump(2)) == j, "json round trip (indent)");
        check(j.items()[0].first == "a" && j.items()[2].first == "c", "json key order");
    }

    {
        check(protect("").empty() && unprotect("plain") == "plain", "secret: empty and old values");
        std::string p = protect("abc.def");
        check(is_protected(p) && p.find("abc") == std::string::npos && unprotect(p) == "abc.def", "secret: there and back");
        check(unprotect("dpapi:AAAA").empty(), "secret: damaged");
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        fs::path home = fs::path(tmp) / (L"yoizentra_test_" + std::to_wstring(GetCurrentProcessId()));
        _wputenv_s(L"APPDATA", home.c_str());
        write_file(config_path(), R"({"discord_token":"tok-123","sp_dc":"sp-456","lines":3,"other":"kept"})");
        std::string file;
        Config a, b;
        a.load();
        check(read_file(config_path(), file) && file.find("tok-123") == std::string::npos && file.find("sp-456") == std::string::npos, "config: no sign-in in plain text");
        b.load();
        check(b.str("discord_token") == "tok-123" && b.str("sp_dc") == "sp-456" && b.integer("lines") == 3 && b.str("other") == "kept", "config: all there after a restart");
        log_line("went to https://a.b/c?token=xyz and back");
        check(read_file(log_path(), file) && file.find("xyz") == std::string::npos && file.find("https://a.b/c?... and back") != std::string::npos, "log: links without their secrets");
        std::error_code ec;
        fs::remove_all(home / APP_NAME, ec);
        fs::remove(home, ec);
        const char* sig = "VKVT8PYPy9opA7WEJdGKjgQ/CwnAG1i+IfBGL92ryYXfWLVf4dnBMFXvgodqUU+0CP4U/dTG2N3Xy8uj2+CaAw==";
        check(update_is_genuine("1.2.3", "hello", sig), "update: signed");
        check(!update_is_genuine("1.2.4", "hello", sig) && !update_is_genuine("1.2.3", "hellp", sig) && !update_is_genuine("1.2.3", "hello", ""), "update: another version, another file, no signature");
    }

    for (auto& k : c["clean"].arr()) {
        std::string got = clean_line(k[0].as_str(), k[1].as_bool(), k[2].as_bool());
        check(got == k[3].as_str(), "clean_line(" + k[0].as_str() + ", " + k[1].dump() + ", " + k[2].dump() +
                                        ") = [" + got + "] expected [" + k[3].as_str() + "]");
    }
    for (auto& k : c["norm"].arr()) {
        std::string got = norm(k[0].as_str());
        check(got == k[1].as_str(), "norm(" + k[0].as_str() + ") = [" + got + "] expected [" + k[1].as_str() + "]");
    }
    for (auto& k : c["first_artist"].arr()) {
        std::string got = first_artist(k[0].as_str());
        check(got == k[1].as_str(), "first_artist(" + k[0].as_str() + ") = [" + got + "]");
    }
    {
        Lines got = parse_lrc(c["lrc_text"].as_str());
        const auto& exp = c["lrc"].arr();
        bool same = got.size() == exp.size();
        for (size_t i = 0; same && i < got.size(); ++i)
            same = got[i].ms == exp[i][0].as_int() && got[i].text == exp[i][1].as_str();
        check(same, "parse_lrc (" + std::to_string(got.size()) + " lines, expected " + std::to_string(exp.size()) + ")");
    }
    {
        Lines lines;
        for (auto& l : c["lines"].arr()) lines.push_back({static_cast<int>(l[0].as_int()), l[1].as_str()});
        for (auto& k : c["compose"].arr()) {
            auto prep = prepare_lyrics(lines, k[0].as_bool(), false);
            auto r = compose(*prep, k[3].as_num(), static_cast<int>(k[2].as_int()), k[1].as_str());
            bool ok = opt_str(r.text) == k[4] && r.next == k[5].as_str();
            check(ok, "compose(" + k.dump() + ") got [" + opt_str(r.text).dump() + ", " + r.next + "]");
        }
    }
    for (auto& k : c["totp"].arr()) {
        std::string got = spotify_totp(k[0].as_str(), k[1].as_int());
        check(got == k[2].as_str(), "totp(" + k[1].dump() + ") = " + got + " expected " + k[2].as_str());
    }

    for (const char* raw : {"ab.cd-e_f.gh", " \"ab.cd-e_f.gh\" ", "authorization: ab.cd-e_f.gh", "Authorization\nab.cd-e_f.gh",
                            "\xE2\x80\x8B" "ab.cd-e_f.gh\xC2\xA0"})
        check(clean_token(raw) == "ab.cd-e_f.gh", std::string("clean_token(") + raw + ") = " + clean_token(raw));
    check(contains(refused_text("<html>blocked</html>"), "VPN"), "refused_text: firewall page");
    check(contains(refused_text(R"({"message":"You need to verify your account","code":40002})"), "verify"), "refused_text: verify");
    check(contains(refused_text(R"({"message":"Missing Access","code":50001})"), "Missing Access"), "refused_text: message");

    {
        const std::string tok(68, 'a'), want = "https://discord.com/api/webhooks/123456789012345678/" + tok + "?wait=true";
        check(webhook_url("https://discord.com/api/webhooks/123456789012345678/" + tok) == want, "webhook_url: plain");
        check(webhook_url(" \"https://canary.discord.com/api/v10/webhooks/123456789012345678/" + tok + "\" ") == want, "webhook_url: canary, quotes");
        check(webhook_url("https://discordapp.com/api/webhooks/123456789012345678/" + tok + "?thread_id=42") == want + "&thread_id=42", "webhook_url: thread");
        for (std::string bad : {std::string(), std::string("hello"), "https://discord.com.evil.com/api/webhooks/123456789012345678/" + tok,
                                "https://evil.com/api/webhooks/123456789012345678/" + tok, std::string("https://discord.com/api/webhooks/123456789012345678/")})
            check(webhook_url(bad).empty(), "webhook_url: refuses " + bad);
        check(hook_reply(200, "{}", 1.5).kind == HookReply::Sent && hook_reply(200, "{}", 1.5).wait == 1.5, "hook_reply: sent");
        auto w = hook_reply(429, R"({"retry_after":2.5})");
        check(w.kind == HookReply::Wait && w.wait == 2.5, "hook_reply: rate limit");
        check(hook_reply(413, "").kind == HookReply::Skip, "hook_reply: too big");
        check(hook_reply(404, "").kind == HookReply::Dead && hook_reply(502, "").kind == HookReply::Retry, "hook_reply: gone, trouble");
    }

    {
        Json raw = Json::parse(R"({"v":2,"total":9,"top_server":"A","servers":[
            {"id":"1","name":"A","count":5,"channels":[{"id":"11","count":5}]},
            {"id":"2","name":"B","count":4,"channels":[{"id":"21","count":3},{"id":"22","count":1}]}],
            "channels":[{"id":"11","gid":"1","count":5},{"id":"21","gid":"2","count":3},{"id":"22","gid":"2","count":1}]})");
        Json log = Json::parse(R"({"guilds":{"1":{"n":"A"},"2":{"n":"B"}},"chans":{"12":{"n":"x","g":"1"},"23":{"n":"y","g":"2"}},
            "days":{"2026-01-01":{"t":90,"g":{"1":50,"2":40},"c":{"12":50,"23":40},"w":{}}}})");
        Json v = wrapped::wrapped_view(raw, {"1", "21"}, log);
        check(v["servers"].size() == 1 && v["top_server"].str() == "B" && v["total"].as_int() == 9, "hidden server");
        check(v["servers"][size_t(0)]["channels"].size() == 1 && v["channels"].size() == 1 && v["channels"][size_t(0)]["id"].str() == "22",
              "hidden channel");
        check(v["voice"]["guilds"].size() == 1 && v["voice"]["chans"].size() == 1, "hidden voice");
    }

    {
        Json raw = Json::parse(R"({"Your Activity":{"Watch History":{"VideoList":[
              {"Date":"2026-06-10 12:00:40","Link":"b"},{"Date":"2026-06-10 12:00:00","Link":"a"},{"Date":"2026-06-10 12:00:01","Link":"a"},
              {"Date":"2026-06-10 15:00:00","Link":"a"},{"Date":"2026-06-11 12:00:00","Link":"c"},{"Date":"2024-01-01 12:00:00","Link":"old"},{"Date":"N/A"}]},
            "Searches":{"SearchList":[{"Date":"2026-06-10 12:00:00","SearchTerm":"Cats "},{"Date":"2026-06-10 12:00:00","SearchTerm":"cats"}]}},
            "Post":{"Posts":{"VideoList":[{"Date":"2026-06-10 12:00:00","Likes":"1"}]}},
            "Likes and Favorites":{"Like List":{"ItemFavoriteList":[{"date":"2026-06-10 12:00:00","link":"a"},{"date":"2023-06-10 12:00:00","link":"x"}]}},
            "Profile And Settings":{"Profile Info":{"ProfileMap":{"userName":"me"}}},
            "Direct Message":{"Direct Messages":{"ChatHistory":{"Chat History with ana:":[
              {"Date":"2026-06-10 12:00:00","From":"ana","Content":"hi"},{"Date":"2026-06-10 12:00:00","From":"me","Content":"https://www.tiktokv.com/share/video/1/"}]}}}})");
        Json w = tiktok::count_takeout(raw);
        check(w["total"].as_int() == 5 && w["days"].as_int() == 2 && w["streak"].as_int() == 2, "takeout: videos, days " + w.dump());
        check(w["secs"].as_num() == 1 + 39 + 3 * 15 && w["skips"].as_int() == 1 && w["sittings"].as_int() == 3, "takeout: time");
        check(w["longest"]["n"].as_int() == 3 && w["longest"]["secs"].as_num() == 55, "takeout: longest sitting");
        check(w["again"]["link"].str() == "a" && w["again"]["n"].as_int() == 3, "takeout: watched again");
        check(w["likes"].as_int() == 1 && w["user"].str() == "me" && w["terms"][0][1].as_int() == 2, "takeout: likes, searches");
        check(w["people"][0]["mine"].as_int() == 1 && w["people"][0]["theirs"].as_int() == 1 && w["people"][0]["videos"].as_int() == 1, "takeout: chats");
        check(!contains(w.dump(), "\"hi\""), "takeout: no message text is kept");
        check(tiktok::count_takeout(Json::parse(R"({"a":{"b":[1,null]}})")).is_null(), "takeout: something else");
        std::string out, err;
        check(!tiktok::unzip_json("PK nope", out, err) && !err.empty(), "unzip: broken");
    }
    {
        std::map<std::string, std::string> tables = {
            {"virtual-economy-transactions",
             "\xEF\xBB\xBF" "user_id,payment_created_utc,total_price,purchase_status,product_type,product_type_high_level,item_name,product_universe_id,asset_id,product_target_id\r\n"
             "1,2026-12-01 12:00:00,1000,Success,Bundle Product,Avatar Item,\"Big, \"\"red\"\" one\",,,201.0\r\n"
             "1,2026-12-01 13:00:00,300,Success,Game Pass,Game Item,VIP,4777817887.0,,55.0\r\n"
             "1,2026-12-02 13:00:00,200,Refunded,Game Pass,Game Item,Back,4777817887.0,,56.0\r\n"
             "1,2026-11-02 13:00:00,0,Success,User Product,Avatar Item,Free hat,,9.0,9.0\r\n"
             "1,2026-11-02 13:00:00,0,Success,Private Server Product,Game Item,,77.0,,77.0\r\n"
             "1,2023-11-02 13:00:00,50,Success,User Product,Avatar Item,Old,,8.0,8.0\n"},
            {"login-history", "user_id,created_utc\n1,2026-12-03 12:00:00\n1,2026-12-03 18:00:00\n1,2022-01-01 10:00:00\n"},
            {"-user.csv", "user_id,user_name,display_name,description,date_of_birth,created_utc,gender\n1,me,Me,\"two\nlines\",2001-02-03 00:00:00,2017-02-20 05:22:13,x\n"},
            {"previous-display-names", "user_id,display_name,first_used_utc\n1,A,2022-01-01 00:00:00\n1,B,2026-05-01 00:00:00\n"},
            {"billing-history", "user_id,timestamp_utc,status,currency_code,amount,email\n1,2026-05-01 10:00:00,Succeeded,PLN,20.5,secret@mail.test\n1,2026-05-02 10:00:00,Failed,PLN,9,x\n"},
            {"moderation-history", "user_id,created_utc,type,start_utc,end_utc,note,universe_name,invalidated_utc\n1,2026-05-01 10:00:00,Warn,,,Be nice,,\n1,2026-05-01 10:00:00,Ban,,,,,2026-05-02 10:00:00\n"
             "1,2026-06-01 10:00:00,Experience Ban,,,,Some game,\n1,2023-06-01 10:00:00,Ban,2023-06-01 10:00:00,2023-06-04 10:00:00,,,\n"},
            {"previous-usernames", "user_id,name,change_date\n1,older,2024-01-01 00:00:00\n1,newer,2026-04-01 00:00:00\n"},
            {"device-history", "user_id,platform_type,first_observed,last_observed\n1,Android: high-end phone,2022-01-01 00:00:00,2026-11-01 00:00:00\n"
             "1,Android: unknown phone,2021-01-01 00:00:00,2023-01-01 00:00:00\n1,PC,2017-01-01 00:00:00,2020-01-01 00:00:00\n1,Overall,2017-01-01 00:00:00,2026-12-01 00:00:00\n"}};
        std::set<std::string> asked;
        Json w = roblox::count_takeout([&](std::string_view t) {
            asked.insert(std::string(t));
            return tables[std::string(t)];
        });
        check(w["spent"].as_int() == 1300 && w["count"].as_int() == 2 && w["all_spent"].as_int() == 1350, "roblox file: Robux " + w.dump());
        check(w["free"].as_int() == 1 && w["servers"].as_int() == 1 && w["game_count"].as_int() == 1, "roblox file: free things, servers, games");
        check(w["items"][0]["name"].str() == "Big, \"red\" one" && w["items"][0]["id"].as_int() == 201 && w["games"][0]["id"].as_int() == 4777817887,
              "roblox file: items, games");
        check(w["months"].size() == 12 && w["months"][11][1].as_int() == 1300 && w["big_day"]["count"].as_int() == 2, "roblox file: months, biggest day");
        check(w["logins"].as_int() == 2 && w["login_days"].as_int() == 1 && w["user"]["name"].str() == "me" && w["names"]["year"].as_int() == 1,
              "roblox file: logins, names");
        check(w["money"][0][1].as_num() == 20.5 && w["pays"].as_int() == 1 && w["warns"].as_int() == 1 && w["bans"].as_int() == 0, "roblox file: money, warnings");
        check(w["game_bans"].as_int() == 1 && w["banned_from"][0].str() == "Some game" && w["all_bans"].as_int() == 1 && w["ban_days"].as_num() == 0, "roblox file: bans");
        check(w["names"]["past"].size() == 2 && w["names"]["past"][0].str() == "newer" && w["names"]["wall"].size() == 2, "roblox file: old names");
        check(w["devices"].size() == 1 && w["devices"][0][0].str() == "Android phone" && w["streak"].as_int() == 1 && w["calendar"].str().size() == 365 && w["calendar"].str().back() == '2',
              "roblox file: devices, calendar");
        check(w["wear_n"].as_int() == 2 && w["again"]["count"].as_int() == 1 && w["first_buy"]["name"].str() == "Old", "roblox file: clothes, first purchase");
        const Json& s = w["stats"];
        check(s["buys"].size() == 5 && s["buys_n"].as_int() == 3 && s["free_n"].as_int() == 2 && s["spent_years"].size() == 2 && s["spent_years"][0][0].str() == "2026", "roblox stats: purchases");
        check(s["names"].size() == 2 && s["names"][0][0].str() == "B" && s["handles"].size() == 2, "roblox stats: names");
        check(s["rules"].size() == 3 && s["rules_void"].as_int() == 1 && s["rules"][1]["kind"].str() == "warn" && s["rules"][1]["note"].str() == "Be nice", "roblox stats: bans");
        check(s["logins_all"].as_int() == 3 && s["devices"].size() == 2 && s["pays"].size() == 1, "roblox stats: sign-ins, devices, payments");
        check(!contains(w.dump(), "secret") && !contains(w.dump(), "2001") && !contains(w.dump(), "two"), "roblox file: nothing private is kept");
        for (const char* t : {"ip-addresses", "email", "phone", "government", "mac-address", "location", "age-verification"})
            for (auto& q : asked) check(!contains(q, t), std::string("roblox file: never opens ") + t);
        check(roblox::count_takeout([](std::string_view) { return std::string(); }).is_null(), "roblox file: something else");
    }
    {
        using wrapped::ChatItem;
        auto item = [](const char* id, const char* uid, const char* last, int64_t mine, double at) {
            ChatItem it;
            it.id = id;
            it.uid = uid;
            it.last = last;
            it.mine = mine;
            it.theirs = mine < 0 ? -1 : 5;
            it.at = at;
            it.counted = mine >= 0;
            return it;
        };
        double now = 10000000;
        std::vector<ChatItem> known = {item("1", "11", "100", 7, now - 60), item("2", "12", "100", 3, now - 60), item("3", "13", "100", 0, now - 60),
                                       item("4", "", "100", 2, now - 60), item("5", "15", "100", 4, now - 60), item("16", "16", "", -1, 0),
                                       item("6", "17", "100", 1, now - 30 * 86400.0)};
        std::vector<ChatItem> live = {item("1", "11", "100", -1, 0), item("2", "12", "200", -1, 0), item("6", "17", "100", -1, 0),
                                      item("9", "19", "50", -1, 0), item("15", "15", "", -1, 0)};
        auto m = wrapped::merge_chats(known, live, {"11", "15"}, now);
        std::map<std::string, ChatItem> by;
        for (auto& it : m) by[it.id] = it;
        check(m.size() == 6 && !by.count("4") && !by.count("16") && !by.count("15"), "chats: which stay in the list");
        check(by["1"].counted && by["1"].mine == 7 && by["1"].theirs == 5, "chats: nothing new, the numbers stay");
        check(!by["2"].counted && by["2"].mine == 3, "chats: new messages are counted again, the old number shows until then");
        check(!by["6"].counted && !by["9"].counted && by["9"].mine == -1, "chats: counted long ago or never");
        check(by["3"].old && by["3"].counted && std::string(by["3"].cat()) == "old_none", "chats: a closed one stays as an old one");
        check(by["5"].old && by["5"].is_friend && std::string(by["5"].cat()) == "friends", "chats: a friend's closed chat");
        check(std::string(by["2"].cat()) == "old_mine" && std::string(by["9"].cat()).empty(), "chats: categories");
        auto again = wrapped::merge_chats(m, live, {"11", "15"}, now);
        check(again.size() == 6, "chats: the same after another look");
        for (auto& it : again)
            if (it.id == "3") check(it.sub == by["3"].sub, "chats: the note is added once");
        check(wrapped::account_of("abc.def.ghi") == "abc" && wrapped::account_of("").empty(), "chats: account");
    }
    if (argc > 2) {
        std::string err;
        bool rbx = std::string(argv[2]).find("access-results") != std::string::npos;
        Json w = rbx ? roblox::read_takeout(widen(argv[2]), err) : tiktok::read_takeout(widen(argv[2]), err);
        std::printf("%s\n", w.is_null() ? err.c_str() : w.dump(1).c_str());
    }

    std::printf("%d passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
