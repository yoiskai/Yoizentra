#include "app/app.h"
#include "core/app_info.h"

namespace ly::app {

namespace {

struct Release {
    const char* version;
    std::vector<const char*> notes;
};

const std::vector<Release>& releases() {
    static const std::vector<Release> v = {
        {"6.7.1",
         {"Your sign-ins are now locked to your Windows account on the disk, so a copied file is useless to anyone else",
          "Updates are signed: the app only installs a new version that really comes from the developer",
          "Feedback goes through Yoizentra's own server, and sign-in cookies never follow a link to another website",
          "Facebook is experimental and hidden for now. You can show it in General: Menu",
          "Settings can't get damaged anymore when the PC turns off while they're being saved",
          "Unused code is gone"}},
        {"6.7",
         {"Yoizentra now counts how many people have it open. Your copy sends a random ID that's new on every start, nothing about you",
          "You can turn that off in General: Count me as active"}},
        {"6.6",
         {"Delete messages: pick what the chat list shows: friends, groups, old chats you wrote in, or old chats where only they wrote",
          "All your chats are in the list now, not just the first 60. You see 10 at a time and scroll for the rest",
          "How many messages are yours and how many are theirs is remembered, so the numbers are there right away. What's new is counted in the background",
          "Old chats you loaded once stay in the list"}},
        {"6.5",
         {"New things now show you what they do: a short look the first time you open them. You can turn these off in General",
          "Delete messages: Load all chats also finds chats with people who aren't your friends anymore, closed chats and chats where only they wrote",
          "Every chat shows how many messages are yours and how many are theirs, and opens in Discord with one click, closed ones too",
          "Search the chat list by name, @username or ID",
          "Discord Wrapped can count old chats too, with people you unfriended. Turn on Old chats too before the scan",
          "Once you're signed in, the token and cookie fields are gone from the scan pages",
          "Fixed: after signing in again, \"Discord rejected the token\" stayed on screen until the app was restarted"}},
        {"6.4",
         {"Discord Wrapped is new from start to finish: the camera flies around a black and white planet and locks on to your year, one thing after another",
          "The slides flow into each other, and one line runs through all of them",
          "The picture you can save at the end has a new look too",
          "Roblox Wrapped is a story now too: your own avatar jumps from stage to stage, and your numbers are built out of bricks. It ends with a picture to save",
          "It works from the sign-in scan, or from the data file Roblox gives you. The page shows how to get it, and what you can delete from it first",
          "Signing in to Roblox, how far back to look and the scan are all on the Wrapped page now",
          "Roblox has new pages with everything written out: Robux, Names and Bans. They show every purchase, every name you had and every ban, with dates",
          "Roblox is back in the menu. New things have a small \"new\" next to them until you open them",
          "All Wrapped stories fill the whole window"}},
        {"6.3",
         {"TikTok Wrapped: your TikTok year as a story drawn with 2600 dots. You swipe through it like a feed, and the last slide can be saved as a picture",
          "It's made from the data file you can ask TikTok for. The new Wrapped page shows how to get it",
          "The file is read on your PC and never sent anywhere",
          "The update screen is easier to read"}},
        {"6.2",
         {"Discord Wrapped: the story has the look of the intro, with the city behind it",
          "Discord Wrapped: how long you've been friends is next to each name in Your DMs. The Profiles page is gone",
          "Free games: claiming on Epic is more reliable. It waits for the checkout, gets past the age question and tries again by itself",
          "TikTok: clear the list of downloads and of saved stories. The files stay on your PC",
          "No more little arrows in buttons and hints",
          "This changelog"}},
        {"6.1",
         {"Saving photos from Messenger is much more reliable: it waits for older messages, doesn't skip photos that look alike and tries again when something fails",
          "Encrypted chats: photos are saved as the original, not the small preview",
          "Photos from the chat's own Media list are saved too",
          "Check all: goes through a whole chat again and saves anything missing",
          "Delete photos right from the Facebook gallery (they go to the Recycle Bin)"}},
        {"6.0",
         {"Send photos from the Facebook gallery to a Discord channel with a webhook",
          "Smoother animations, also while you move the mouse",
          "Clearer messages when Discord doesn't accept your login"}},
        {"5.5", {"Yoizentra asks you to update when there's a new version"}},
        {"5.4", {"Clearer notes on what to expect with Spotify Free and Premium"}},
        {"5.3", {"A new name, and a new intro that flies through Warsaw"}},
    };
    return v;
}

constexpr size_t FIRST = 2;

}

void App::fill_changelog(Box* box, bool all) {
    box->clear();
    const auto& v = releases();
    for (size_t i = 0; i < v.size() && (all || i < FIRST); ++i) {
        if (i) box->add<Separator>()->margin = Pad(0, 16, 0, 16);
        Box* head = ui::row(box, 8);
        label(head, v[i].version, F().bodyb);
        if (std::string(v[i].version) == APP_VERSION) label(head, "This version", F().small, Ink(&Theme::faint));
        for (auto* n : v[i].notes) {
            Box* r = ui::row(box, 10);
            r->cross = Align::Start;
            r->margin.t = 6;
            label(r, "\xE2\x80\xA2", F().body, Ink(&Theme::faint));
            label(r, n, F().body, Ink(&Theme::muted), true)->flex = 1;
        }
    }
    if (v.size() > FIRST) {
        auto* b = box->add<Button>(all ? "Show less" : "Show older versions",
                                   [this, box, all] { post([this, box, all] { fill_changelog(box, !all); }); }, Button::Ghost, nullptr, 30);
        b->align = Align::Start;
        b->margin.t = 14;
    }
    bump_layout_gen();
    relayout();
}

}
