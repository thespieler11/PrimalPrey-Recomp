#pragma once

#include "core/catalog.hpp"
#include "ui/career_flow.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace pp::ui {

// Validates store item asset references (ssmSource / ssmName from Projectiles.sss /
// Equip.sss) against a loaded Dino.cat Catalog. Strictly read-only: never opens
// any asset file path on disk.

namespace detail::store_assets {

inline bool isSpaceAscii(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

inline std::string_view trimAscii(std::string_view raw) noexcept {
    while (!raw.empty() && isSpaceAscii(static_cast<unsigned char>(raw.front()))) {
        raw.remove_prefix(1);
    }
    while (!raw.empty() && isSpaceAscii(static_cast<unsigned char>(raw.back()))) {
        raw.remove_suffix(1);
    }
    return raw;
}

inline std::string normalizeAssetKey(std::string_view raw) {
    raw = trimAscii(raw);
    // Strip optional "ssm:" prefix if present.
    if (raw.size() >= 4) {
        const std::string_view pfx = raw.substr(0, 4);
        if ((pfx[0] == 's' || pfx[0] == 'S') &&
            (pfx[1] == 's' || pfx[1] == 'S') &&
            (pfx[2] == 'm' || pfx[2] == 'M') &&
            pfx[3] == ':') {
            raw.remove_prefix(4);
            raw = trimAscii(raw);
        }
    }
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == '\\') {
            out.push_back('/');
        } else if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

inline std::string basenameLower(std::string_view normalized) {
    const std::size_t slash = normalized.find_last_of('/');
    if (slash == std::string_view::npos) {
        return std::string(normalized);
    }
    return std::string(normalized.substr(slash + 1));
}

inline std::unordered_set<std::string> buildCatalogStringIndex(const Catalog& dinoCatalog) {
    std::unordered_set<std::string> index;
    for (const auto& [id, rec] : dinoCatalog.records) {
        (void)id;
        for (const auto& s : rec.strings) {
            const std::string norm = normalizeAssetKey(s);
            if (norm.empty()) continue;
            index.insert(norm);
            const std::string base = basenameLower(norm);
            if (!base.empty() && base != norm) {
                index.insert(base);
            }
        }
    }
    return index;
}

inline bool matchesIndex(const std::unordered_set<std::string>& index, std::string_view value) {
    const std::string norm = normalizeAssetKey(value);
    if (norm.empty()) return false;
    if (index.count(norm) > 0) return true;
    const std::string base = basenameLower(norm);
    return !base.empty() && index.count(base) > 0;
}

} // namespace detail::store_assets

struct StoreAssetCheck {
    StoreItem::Kind kind = StoreItem::Kind::Weapon;
    std::string itemId;
    std::string ssmSource;
    std::string ssmName;
    bool hasReference = false;
    bool sourceFound = false;
    bool nameFound = false;

    bool ok() const noexcept {
        if (!hasReference) return true;
        const bool srcOk = detail::store_assets::normalizeAssetKey(ssmSource).empty() || sourceFound;
        const bool nameOk = detail::store_assets::normalizeAssetKey(ssmName).empty() || nameFound;
        return srcOk && nameOk;
    }
};

struct StoreAssetReport {
    std::vector<StoreAssetCheck> checks;
    std::size_t catalogRecordCount = 0;
    std::size_t referencedItems = 0;
    std::size_t matchedSourceCount = 0;
    std::size_t matchedNameCount = 0;

    std::size_t missingCount() const noexcept {
        std::size_t missing = 0;
        for (const auto& c : checks) {
            if (!c.ok()) ++missing;
        }
        return missing;
    }

    std::size_t okCount() const noexcept {
        return checks.size() - missingCount();
    }

    std::string summaryLine() const {
        const std::size_t missing = missingCount();
        std::string line = "Store assets: " + std::to_string(okCount()) + "/" +
                           std::to_string(checks.size()) + " OK";
        if (missing > 0) {
            line += " (" + std::to_string(missing) + " missing)";
        }
        return line;
    }

    const StoreAssetCheck* find(std::string_view itemId) const noexcept {
        const std::string_view trimmed = detail::store_assets::trimAscii(itemId);
        if (trimmed.empty()) return nullptr;
        for (const auto& c : checks) {
            if (::pp::detail::hunt::iequalsAscii(detail::store_assets::trimAscii(c.itemId), trimmed)) {
                return &c;
            }
        }
        return nullptr;
    }
};

inline StoreAssetCheck validateStoreItemAssets(const StoreItem& item,
                                               const std::unordered_set<std::string>& index) {
    StoreAssetCheck check;
    check.kind = item.kind;
    check.itemId = item.id;
    check.ssmSource = item.ssmSource;
    check.ssmName = item.ssmName;
    check.hasReference = !detail::store_assets::normalizeAssetKey(item.ssmSource).empty() ||
                         !detail::store_assets::normalizeAssetKey(item.ssmName).empty();
    check.sourceFound = detail::store_assets::matchesIndex(index, item.ssmSource);
    check.nameFound = detail::store_assets::matchesIndex(index, item.ssmName);
    return check;
}

inline StoreAssetReport validateStoreAssets(const CareerCatalog& catalog,
                                            const Catalog& dinoCatalog) {
    StoreAssetReport report;
    report.catalogRecordCount = dinoCatalog.records.size();
    const auto index = detail::store_assets::buildCatalogStringIndex(dinoCatalog);

    auto append = [&](const StoreItem& item) {
        StoreAssetCheck c = validateStoreItemAssets(item, index);
        if (c.hasReference) ++report.referencedItems;
        if (c.sourceFound) ++report.matchedSourceCount;
        if (c.nameFound) ++report.matchedNameCount;
        report.checks.push_back(std::move(c));
    };

    for (const auto& w : catalog.weapons) {
        append(w);
    }
    for (const auto& e : catalog.equipment) {
        append(e);
    }
    return report;
}

} // namespace pp::ui
