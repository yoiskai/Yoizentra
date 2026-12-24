#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/json.h"

namespace ly::wrapped {

struct ChatItem {
    std::string id, name, sub, uid;
    std::string last;
    int64_t mine = -1, theirs = -1;
    double at = 0;
    bool counted = false;
    bool is_friend = false;
    bool old = false;
    int wrote = -1;

    bool no_chat() const { return !uid.empty() && id == uid; }
    const char* cat() const;
};

struct ChatList {
    std::string account;
    bool all_done = false;
    std::vector<ChatItem> items;
};

inline constexpr const char* OLD_CHAT_NOTE = "  \xC2\xB7  not in your chat list";

std::string account_of(const std::string& token);
ChatList load_chats(const std::string& account);
void save_chats(const ChatList& l);
void forget_chats();
std::vector<ChatItem> merge_chats(const std::vector<ChatItem>& known, std::vector<ChatItem> now_listed,
                                  const std::set<std::string>& friends, double now);

}
