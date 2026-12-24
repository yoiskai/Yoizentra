#include "wrapped/chats.h"

#include <algorithm>
#include <map>

#include "core/paths.h"

namespace ly::wrapped {

namespace {
constexpr double COUNT_AGAIN = 7 * 86400.0;
fs::path chats_path() { return data_dir() / L"chats.json"; }
}

const char* ChatItem::cat() const {
    if (is_friend) return "friends";
    if (uid.empty()) return "groups";
    if (no_chat()) return "";
    int w = mine >= 0 ? (mine > 0 ? 1 : 0) : wrote;
    return w < 0 ? "" : w ? "old_mine" : "old_none";
}

std::string account_of(const std::string& token) {
    size_t dot = token.find('.');
    return dot == std::string::npos ? "" : token.substr(0, dot);
}

ChatList load_chats(const std::string& account) {
    ChatList l;
    l.account = account;
    std::string txt;
    Json j;
    if (account.empty() || !read_file(chats_path(), txt) || !Json::try_parse(txt, j) || !j.is_object() ||
        j["account"].str() != account)
        return l;
    l.all_done = j["all_done"].as_bool();
    for (auto& x : j["items"].arr()) {
        ChatItem it;
        it.id = x["id"].str();
        if (it.id.empty()) continue;
        it.name = x["name"].str();
        it.sub = x["sub"].str();
        it.uid = x["uid"].str();
        it.last = x["last"].str();
        it.mine = x["mine"].as_int(-1);
        it.theirs = x["theirs"].as_int(-1);
        it.at = x["at"].as_num();
        it.counted = x["counted"].as_bool() && it.mine >= 0;
        it.is_friend = x["friend"].as_bool();
        it.old = x["old"].as_bool();
        it.wrote = static_cast<int>(x["wrote"].as_int(-1));
        l.items.push_back(std::move(it));
    }
    return l;
}

void save_chats(const ChatList& l) {
    if (l.account.empty()) return;
    Json items = Json::array();
    for (auto& it : l.items) {
        Json x = Json::object();
        x["id"] = it.id;
        x["name"] = it.name;
        x["sub"] = it.sub;
        x["uid"] = it.uid;
        x["last"] = it.last;
        x["mine"] = it.mine;
        x["theirs"] = it.theirs;
        x["at"] = it.at;
        x["counted"] = it.counted;
        x["friend"] = it.is_friend;
        x["old"] = it.old;
        x["wrote"] = it.wrote;
        items.push_back(std::move(x));
    }
    Json j = Json::object();
    j["account"] = l.account;
    j["all_done"] = l.all_done;
    j["items"] = std::move(items);
    write_atomic(chats_path(), j.dump());
}

void forget_chats() {
    std::error_code ec;
    fs::remove(chats_path(), ec);
}

std::vector<ChatItem> merge_chats(const std::vector<ChatItem>& known, std::vector<ChatItem> list,
                                  const std::set<std::string>& friends, double now) {
    std::map<std::string, const ChatItem*> was;
    for (auto& k : known) was[k.id] = &k;
    std::set<std::string> ids, with_chat;
    for (auto& it : list) {
        ids.insert(it.id);
        if (!it.uid.empty() && !it.no_chat()) with_chat.insert(it.uid);
        auto w = was.find(it.id);
        if (w == was.end()) continue;
        const ChatItem& k = *w->second;
        it.mine = k.mine;
        it.theirs = k.theirs;
        it.at = k.at;
        it.wrote = k.wrote;
        it.counted = k.counted && k.last == it.last && now - k.at < COUNT_AGAIN;
    }
    for (auto& k : known) {
        if (ids.count(k.id) || k.no_chat() || (k.uid.empty() && !k.old)) continue;
        ChatItem it = k;
        if (!it.old) it.sub += OLD_CHAT_NOTE;
        it.old = true;
        it.is_friend = !it.uid.empty() && friends.count(it.uid) != 0;
        if (now - it.at >= COUNT_AGAIN) it.counted = false;
        if (!it.uid.empty()) with_chat.insert(it.uid);
        list.push_back(std::move(it));
    }
    list.erase(std::remove_if(list.begin(), list.end(), [&](const ChatItem& it) { return it.no_chat() && with_chat.count(it.uid); }),
               list.end());
    return list;
}

}
