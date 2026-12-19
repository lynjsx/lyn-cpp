#include "catalog.hpp"

#include <algorithm>

static const std::vector<Tea> CATALOG = {
    {"green-tea", "Green tea", 450, "Sencha from Shizuoka."},
    {"black-tea", "Black tea", 390, "Assam, strong and malty."},
    {"mug", "Mug", 1200, "Stoneware, 350 ml."},
    {"teapot", "Teapot", 3400, "Cast iron, 0.8 l."},
};

std::optional<Tea> catalog::find(const std::string& sku) {
    for (const Tea& tea : CATALOG)
        if (tea.sku == sku) return tea;
    return std::nullopt;
}

std::vector<Tea> catalog::list(const std::string& sort, const std::string& search) {
    const std::string wanted = lyn::lower(search);
    std::vector<Tea> found;
    std::copy_if(CATALOG.begin(), CATALOG.end(), std::back_inserter(found),
                 [&](const Tea& tea) { return lyn::lower(tea.name).find(wanted) != std::string::npos; });
    std::sort(found.begin(), found.end(), [&](const Tea& a, const Tea& b) { return sort == "price" ? a.price < b.price : a.name < b.name; });
    return found;
}
