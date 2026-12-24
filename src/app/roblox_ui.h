#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/paths.h"

namespace ly::roblox {
class RobloxScan;
}
namespace ly::wrapped {
struct ScanMsg;
}

namespace ly::app {

class RobloxUi {
public:
    explicit RobloxUi(App& app);
    void signed_in();
    std::pair<std::string, std::string> rpc_status() const;
    ~RobloxUi();

    static void paint_mark(Canvas& c, RectF r, Color col);

    std::vector<PageDef> page_list() const;
    std::vector<PageDef> menu_pages() const;
    void build_page(const std::string& key, Box* p);
    void on_show(const std::string& key);
    void on_theme();
    void start();
    void toggle();
    bool update_view(bool hidden);
    void shutdown();
    void import_file(const fs::path& file);

private:
    App& app;
    std::shared_ptr<roblox::RobloxScan> scan_;
    std::shared_ptr<const Json> res_;
    int64_t done_ = 0, total_ = 0;
    std::string label_, error_;
    std::set<std::string> dirty_;
    std::map<std::string, Box*> boxes_;
    std::map<std::string, gfx::Image::Ptr> pics_;
    Box* form_ = nullptr;
    bool card_in_ = false;
    Box* loader_ = nullptr;
    Label* load_lbl_ = nullptr;
    Painter* load_bar_ = nullptr;
    float load_frac_ = 0;
    std::string gate_mode_;

    bool running() const;
    void on_msg(const wrapped::ScanMsg& m);
    void refresh_all();
    void render(const std::string& key);
    void del();
    int days() const;
    gfx::Image::Ptr pic(const std::string& key, float px);
    Widget* game_pic(Widget* parent, int64_t id, float px, const std::string& name);

    void fill_overview(Box* box, const Json& r);
    bool money_open_ = false, games_all_ = false, names_all_ = false;
    size_t buys_shown_ = 30;
    const Json* stats() const;
    void fill_robux(Box* box);
    void fill_names(Box* box);
    void fill_bans(Box* box);
    void fill_sign_ins(Box* box);
    void need_file(Box* box, const std::string& title, const std::string& text);
    void entry(Box* card, bool sep, const std::string& title, const std::string& sub, const std::string& value, bool strong = false, gfx::Image::Ptr img = nullptr);
    void bar_line(Box* card, bool sep, const std::string& title, const std::string& sub, const std::string& value, double part, Color color, gfx::Image::Ptr img = nullptr);
    gfx::Image::Ptr file_pic(const std::string& key);
    void new_data();

    std::shared_ptr<const Json> file_year_, scan_year_;
    bool file_busy_ = false, guide_ = false, armed_ = false;
    std::string file_err_;
    fs::path file_left_;
    UINT_PTR armed_timer_ = 0;
    std::shared_ptr<Widget> preview_;
    void load_year();
    void scan_to_year();
    void choose_file();
    void forget_file();
    void play(std::shared_ptr<const Json> year);
    void render_wrapped();
    void fill_wrapped(Box* b);
    void add_preview(Box* b);
    void ready_card(Box* b, std::shared_ptr<const Json> year);
    void scan_card(Box* b);
    void warning(Box* b);
    void slim(Box* b);
    void drop(Box* b);
    void guide(Box* b);
};

}
