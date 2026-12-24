#pragma once
#include <string>
#include <string_view>

namespace ly {

std::string protect(const std::string& plain);
std::string unprotect(const std::string& stored);
bool is_protected(std::string_view stored);

bool update_is_genuine(const std::string& version, std::string_view exe, const std::string& sig);

}
