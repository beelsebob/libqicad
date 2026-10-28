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
            { item.net } -> std::convertible_to<const std::optional<board::NetReference>&>;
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

        /// Whether the net is in one of the named classes under the project's net settings.
        bool inNetClass(const std::string& net, const std::set<std::string>& classes, const project::NetSettings* settings) {
            bool hasClass = false;
            if (settings) {
                if (auto found = settings->netclassAssignments.find(net); found != settings->netclassAssignments.end()) {
                    for (const auto& name : found->second) {
                        hasClass = true;
                        if (classes.contains(name)) {
                            return true;
                        }
                    }
                }
                for (const auto& entry : settings->netclassPatterns) {
                    if (std::regex_match(net, entry.pattern)) {
                        hasClass = true;
                        if (classes.contains(entry.netclass)) {
                            return true;
                        }
                    }
                }
            }
            return !hasClass && classes.contains("Default");
        }

    }  // namespace

    std::vector<board::Item> Board::items(const board::NetReference& net) const { return items(std::span(&net, 1)); }

    std::vector<board::Item> Board::items(std::span<const board::NetReference> nets) const {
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

    std::vector<board::Item> Board::items(const board::NetClassReference& netClass, const Project& project) const {
        return items(std::span(&netClass, 1), project);
    }

    std::vector<board::Item> Board::items(std::span<const board::NetClassReference> netClasses, const Project& project) const {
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

    board::NetClassReference Project::netclass(const board::NetReference& net) const {
        if (const auto& settings = netSettings()) {
            if (auto found = settings->netclassAssignments.find(net.name); found != settings->netclassAssignments.end() && !found->second.empty()) {
                return {found->second.front()};
            }
            for (const auto& entry : settings->netclassPatterns) {
                if (std::regex_match(net.name, entry.pattern)) {
                    return {entry.netclass};
                }
            }
        }
        return {"Default"};
    }

    std::vector<board::NetReference> Board::nets(const board::NetClassReference& netClass, const Project& project) const {
        const std::set<std::string> classes = {netClass.name};
        const project::NetSettings* settings = project.netSettings() ? &*project.netSettings() : nullptr;
        std::vector<board::NetReference> out;
        for (const auto& net : nets()) {
            if (net.code != 0 && inNetClass(net.name, classes, settings)) {
                out.push_back({net.name});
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

    Result<board::LayerDefinition> Board::layer(const std::string& name) const {
        for (const auto& def : layers()) {
            if (def.name == name) {
                return def;
            }
        }
        return std::unexpected(Error{ErrorCode::InvalidArgument, "no layer named \"" + name + "\""});
    }

}  // namespace kicad
