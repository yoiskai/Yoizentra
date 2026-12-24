#pragma once
#include <functional>
#include <string>
#include <string_view>

#include "core/json.h"
#include "core/paths.h"

namespace ly::roblox {

fs::path takeout_path();
fs::path takeout_img_dir();

Json count_takeout(const std::function<std::string(std::string_view)>& table);

Json read_takeout(const fs::path& file, std::string& err);

void dress_takeout(Json& year);

Json year_from_scan(const Json& res);

}
