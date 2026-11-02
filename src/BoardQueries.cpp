// Finding items on a board.
#include <algorithm>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "Detail/Colours.hpp"
#include "Detail/DesignRules.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/PadItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Nets.hpp"
#include "KiCad/PositionedItem.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Project/NetSettings.hpp"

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
            return kicad::visit(
                [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (HasNet<T>) {
                        return value.net && matches(value.net->name);
                    } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        return std::ranges::any_of(value.footprint.items, [&](const board::FootprintItem& child) {
                            return kicad::visit(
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
            return kicad::visit(
                [](const auto& value) -> const std::optional<Uuid>* {
                    if constexpr (std::derived_from<std::decay_t<decltype(value)>, PositionedItem>) {
                        return &value.uuid();
                    } else if constexpr (HasUuid<std::decay_t<decltype(value)>>) {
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

        /// The names of the copper layers, in stack order.
        std::vector<std::string> copperLayers(const std::vector<board::LayerDefinition>& layers) {
            std::vector<std::string> out;
            for (const auto& layer : layers) {
                if (layer.name.ends_with(".Cu")) {
                    out.push_back(layer.name);
                }
            }
            return out;
        }

        /// Whether the item has a pad or via on the copper layer `name`.
        bool padOnCopperLayer(const board::Item& item, const std::string& name, const std::vector<std::string>& copper) {
            const auto position = [&](const std::string& layer) {
                return std::ranges::find(copper, layer) - copper.begin();
            };
            return kicad::visit(
                [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, board::ViaItem>) {
                        if (!value.layers) {
                            return true;
                        }
                        auto start = position(value.layers->start), end = position(value.layers->end);
                        const auto at = position(name);
                        if (start == std::ssize(copper) || end == std::ssize(copper)) {
                            return false;
                        }
                        if (start > end) {
                            std::swap(start, end);
                        }
                        return start <= at && at <= end;
                    } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        const bool outer = !copper.empty() && (name == copper.front() || name == copper.back());
                        return std::ranges::any_of(value.footprint.items, [&](const board::FootprintItem& child) {
                            const auto* pad = kicad::getIf<board::PadItem>(&child);
                            return pad && pad->type != board::PadType::NonPlatedThroughHole && std::ranges::any_of(pad->layers, [&](const std::string& layer) {
                                       return layer == name || layer == "*.Cu" || (outer && layer == "F&B.Cu");
                                   });
                        });
                    } else {
                        return false;
                    }
                },
                item);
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
                kicad::visit(
                    [&](const auto& value) {
                        note(value);
                        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                            for (const auto& child : value.footprint.items) {
                                kicad::visit(note, child);
                            }
                        }
                    },
                    item);
            }
            return nets;
        });
    }

    Board::QueryIterator Board::items(const NetName& net) const {
        return items(std::span(&net, 1));
    }

    Board::QueryIterator Board::items(std::span<const NetName> nets) const {
        auto names = std::make_shared<std::set<std::string>>();
        for (const auto& net : nets) {
            names->insert(net.name);
        }
        return itemsIf(std::function([names](const board::Item& item) { return onNet(item, [&](const std::string& name) { return names->contains(name); }); }));
    }

    Board::QueryIterator Board::items(const NetClass& netClass, const Project& project) const {
        return items(std::span(&netClass, 1), project);
    }

    Board::QueryIterator Board::items(std::span<const NetClass> netClasses, const Project& project) const {
        auto classes = std::make_shared<std::set<std::string>>();
        for (const auto& netClass : netClasses) {
            classes->insert(netClass.name);
        }
        const project::NetSettings* settings = project.netSettings() ? &*project.netSettings() : nullptr;
        return itemsIf(std::function([classes, settings](const board::Item& item) {
            return onNet(item, [&](const std::string& name) { return inNetClass(name, *classes, settings); });
        }));
    }

    namespace detail {

        NetClass netClassOf(const project::NetSettings& settings, const NetName& net) {
            if (auto found = settings.netclassAssignments.find(net.name); found != settings.netclassAssignments.end() && !found->second.empty()) {
                return {found->second.front()};
            }
            for (const auto& entry : settings.netclassPatterns) {
                if (std::regex_match(net.name, entry.pattern)) {
                    return {entry.netclass};
                }
            }
            return {"Default"};
        }

    }  // namespace detail

    NetClass Project::netclass(const NetName& net) const {
        return netSettings() ? detail::netClassOf(*netSettings(), net) : NetClass{"Default"};
    }

    std::optional<Color4f> Project::netColour(const NetName& net) const {
        if (const auto& settings = netSettings()) {
            if (const auto found = settings->netColors.find(net.name); found != settings->netColors.end() && found->second[3] > 0.0f) {
                return found->second;
            }
        }
        const std::string className = netclass(net).name;
        for (const auto& netClass : netClasses()) {
            if (netClass.name == className && netClass.pcbColor) {
                return detail::parseColour(*netClass.pcbColor);
            }
        }
        return std::nullopt;
    }

    std::vector<NetName> Board::nets(const NetClass& netClass, const Project& project) const {
        const std::set<std::string> classes = {netClass.name};
        const project::NetSettings* settings = project.netSettings() ? &*project.netSettings() : nullptr;
        std::vector<NetName> out;
        for (const auto& net : nets()) {
            if (inNetClass(net.name, classes, settings)) {
                out.push_back(net);
            }
        }
        return out;
    }

    Board::QueryIterator Board::items(std::span<const ItemId> ids) const {
        auto wanted = std::make_shared<std::set<ItemId>>(ids.begin(), ids.end());
        return itemsIf(std::function([this, wanted](const board::Item& item) {
            const auto index = static_cast<std::size_t>(&item - items().data());
            return wanted->contains(itemIds()[index]);
        }));
    }

    Board::QueryIterator Board::items(std::span<const Uuid> uuids) const {
        auto wanted = std::make_shared<std::set<Uuid>>(uuids.begin(), uuids.end());
        return itemsIf(std::function([wanted](const board::Item& item) {
            const auto* uuid = uuidOf(item);
            return uuid && *uuid && wanted->contains(**uuid);
        }));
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

    std::size_t Board::copperLayerCount() const {
        return std::size_t(std::ranges::count_if(layers(), [](const auto& layer) { return layer.name.ends_with(".Cu"); }));
    }

    bool Board::hasPadOnLayer(const board::Item& item, std::uint16_t layerIndex) const {
        return hasPadOnLayers(item, {layerIndex}).at(layerIndex);
    }

    std::unordered_map<std::uint16_t, bool> Board::hasPadOnLayers(const board::Item& item, const std::vector<std::uint16_t>& layerIndices) const {
        const auto copper = copperLayers(layers());
        std::unordered_map<std::uint16_t, bool> out;
        for (const auto index : layerIndices) {
            const auto layer = std::ranges::find(layers(), std::int64_t(index), &board::LayerDefinition::id);
            out[index] = layer != layers().end() && layer->name.ends_with(".Cu") && padOnCopperLayer(item, layer->name, copper);
        }
        return out;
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
