#pragma once
#include <set>
#include <string>

#include "core/json.h"

namespace ly::wrapped {

Json hide_servers(const Json& raw, const std::set<std::string>& hidden);
Json wrapped_view(const Json& raw, const std::set<std::string>& hidden, const Json& vlog);

}
