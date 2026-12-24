#pragma once
#include <string>
#include <string_view>

#include "core/json.h"
#include "core/paths.h"

namespace ly::tiktok {

fs::path takeout_path();

bool unzip_json(std::string_view zip, std::string& json, std::string& err);

Json count_takeout(const Json& raw);

Json read_takeout(const fs::path& file, std::string& err);

}
