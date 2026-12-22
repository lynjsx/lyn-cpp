#pragma once
#include <lyn/lyn.hpp>

#include <optional>
#include <string>
#include <vector>

struct Tea {
    std::string sku, name;
    int64_t     price = 0;  // in cents
    std::string about;
};
LYN_JSON(Tea, sku, name, price, about);

namespace catalog {
std::optional<Tea> find(const std::string& sku);
std::vector<Tea>   list(const std::string& sort, const std::string& search);
}
