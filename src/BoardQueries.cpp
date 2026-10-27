// Finding items on a board.
#include <algorithm>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "KiCad/Board.hpp"
#include "KiCad/Project.hpp"

namespace kicad {

    namespace {

        template <class T>
        concept HasNet = requires(const T& item) {
            { item.net } -> std::convertible_to<const std::optional<NetName>&>;
        };

        template <class T>
        concept HasUuid = requires(const T& item) {
            { item.uuid } -> std::convertible_to<const std::optional<Uuid>&>;
        };

        /// Whether an item, or a footprint's pad or zone, is on one of the nets.
        template <class Pred>
        bool onNet(const board::Item& item, const Pred& matches) {
            return std::visit(
                [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (HasNet<T>) {
                        return value.net && matches(value.net->name);
                    } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        return std::ranges::any_of(value.footprint.items, [&](const board::FootprintItem& child) {
                            return std::visit(
                                [&](const auto& member) {
                                    if constexpr (HasNet<std::decay_t<decltype(member)>>) {
                                        return member.net && matches(member.net->name);
                                    } else {
                                        return false;
                                    }
                                },
                                child);
                        });
                    } else {
                        return false;
                    }
                },
                item);
        }

        const std::optional<Uuid>* uuidOf(const board::Item& item) {
            return std::visit(
                [](const auto& value) -> const std::optional<Uuid>* {
                    if constexpr (HasUuid<std::decay_t<decltype(value)>>) {
                        return &value.uuid;
                    } else {
                        return nullptr;
                    }
                },
                item);
        }

        bool wildcardMatch(std::string_view pattern, std::string_view text) {
            std::size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
            while (t < text.size()) {
                if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                    ++p;
                    ++t;
                } else if (p < pattern.size() && pattern[p] == '*') {
                    star = p++;
                    mark = t;
                } else if (star != std::string_view::npos) {
                    p = star + 1;
                    t = ++mark;
                } else {
                    return false;
                }
            }
            while (p < pattern.size() && pattern[p] == '*') {
                ++p;
            }
            return p == pattern.size();
        }

        bool patternMatch(const std::string& pattern, const std::string& net) {
            if (wildcardMatch(pattern, net)) {
                return true;
            }
            try {
                return std::regex_match(net, std::regex(pattern));
            } catch (const std::regex_error&) {
                return false;
            }
        }

        /// Whether the net is in one of the named classes under the project's net settings.
        bool inNetClass(const std::string& net, const std::set<std::string>& classes, const project::NetSettings* settings) {
            bool hasClass = false;
            if (settings) {
                if (settings->netclassAssignments) {
                    if (auto found = settings->netclassAssignments->find(net); found != settings->netclassAssignments->end()) {
                        for (const auto& name : found->second) {
                            hasClass = true;
                            if (classes.contains(name)) {
                                return true;
                            }
                        }
                    }
                }
                for (const auto& entry : settings->netclassPatterns) {
                    if (entry.pattern && entry.netclass && patternMatch(*entry.pattern, net)) {
                        hasClass = true;
                        if (classes.contains(*entry.netclass)) {
                            return true;
                        }
                    }
                }
            }
            return !hasClass && classes.contains("Default");
        }

    }  // namespace

    const std::vector<NetName>& Board::nets() const {
        return _nets.get(revision(), [this] {
            std::vector<NetName> nets;
            std::set<std::string> seen = {""};
            const auto note = [&](const auto& value) {
                if constexpr (HasNet<std::decay_t<decltype(value)>>) {
                    if (value.net && seen.insert(value.net->name).second) {
                        nets.push_back(*value.net);
                    }
                }
            };
            for (const auto& item : items()) {
                std::visit(
                    [&](const auto& value) {
                        note(value);
                        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                            for (const auto& child : value.footprint.items) {
                                std::visit(note, child);
                            }
                        }
                    },
                    item);
            }
            return nets;
        });
    }

    std::vector<board::Item> Board::items(const NetName& net) const { return items(std::span(&net, 1)); }

    std::vector<board::Item> Board::items(std::span<const NetName> nets) const {
        std::set<std::string> names;
        for (const auto& net : nets) {
            names.insert(net.name);
        }
        std::vector<board::Item> out;
        for (const auto& item : items()) {
            if (onNet(item, [&](const std::string& name) { return names.contains(name); })) {
                out.push_back(item);
            }
        }
        return out;
    }

    std::vector<board::Item> Board::items(const NetClass& netClass, const Project& project) const {
        return items(std::span(&netClass, 1), project);
    }

    std::vector<board::Item> Board::items(std::span<const NetClass> netClasses, const Project& project) const {
        std::set<std::string> classes;
        for (const auto& netClass : netClasses) {
            classes.insert(netClass.name);
        }
        const project::NetSettings* settings = project.netSettings() ? &*project.netSettings() : nullptr;
        std::vector<board::Item> out;
        for (const auto& item : items()) {
            if (onNet(item, [&](const std::string& name) { return inNetClass(name, classes, settings); })) {
                out.push_back(item);
            }
        }
        return out;
    }

    std::vector<board::Item> Board::items(std::span<const ItemId> ids) const {
        std::set<ItemId> wanted(ids.begin(), ids.end());
        const auto& all = itemIds();
        std::vector<board::Item> out;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (wanted.contains(all[i])) {
                out.push_back(items()[i]);
            }
        }
        return out;
    }

    std::vector<board::Item> Board::items(std::span<const Uuid> uuids) const {
        std::set<Uuid> wanted(uuids.begin(), uuids.end());
        std::vector<board::Item> out;
        for (const auto& item : items()) {
            if (const auto* uuid = uuidOf(item); uuid && *uuid && wanted.contains(**uuid)) {
                out.push_back(item);
            }
        }
        return out;
    }

    std::optional<board::Item> Board::item(const ItemId& id) const {
        if (const auto* found = find(id)) {
            return *found;
        }
        return std::nullopt;
    }

    std::optional<board::Item> Board::item(const Uuid& uuid) const {
        for (const auto& item : items()) {
            if (const auto* own = uuidOf(item); own && *own == uuid) {
                return item;
            }
        }
        return std::nullopt;
    }

}  // namespace kicad
