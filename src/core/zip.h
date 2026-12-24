#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ly {

struct ZipEntry {
    std::string name;
    size_t size = 0;
    bool readable = false;
    size_t packed = 0, head = 0;
    int method = 0;
};

bool zip_list(std::string_view zip, std::vector<ZipEntry>& out);
bool zip_read(std::string_view zip, const ZipEntry& e, std::string& out);

}
