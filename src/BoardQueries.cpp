// Finding items on a board.
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "Detail/Colours.hpp"
#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/NetSettings.hpp"

namespace qicad {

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
            return qicad::visit(
                [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (HasNet<T>) {
                        return value.net && matches(value.net->name);
                    } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        return std::ranges::any_of(value.footprint.items, [&](const board::FootprintItem& child) {
                            return qicad::visit(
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
            return qicad::visit(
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

        /// Whether one of the classes the net belongs to under the project's net settings
        /// (Project::netClasses()) is among `classes`.
        bool inNetClass(const std::string& net, const std::set<std::string>& classes, const project::NetSettings* settings) {
            if (!settings) {
                return classes.contains("Default");
            }
            return std::ranges::any_of(detail::effectiveNetClass(*settings, NetName{net}).members, [&](const std::string& name) { return classes.contains(name); });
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
            return qicad::visit(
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
                            const auto* pad = qicad::getIf<board::PadItem>(&child);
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
                qicad::visit(
                    [&](const auto& value) {
                        note(value);
                        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                            for (const auto& child : value.footprint.items) {
                                qicad::visit(note, child);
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

        namespace {

            /// A class's priority: its own, -1 for one with none, and for one named but not
            /// configured one less than the greatest, which a `Default` made afresh has.
            std::int64_t priorityOf(const project::NetSettings& settings, const std::string& name) {
                const auto found = std::ranges::find(settings.classes, name, &project::NetClass::name);
                if (found != settings.classes.end()) {
                    return found->priority.value_or(-1);
                }
                constexpr std::int64_t greatest = std::numeric_limits<std::int32_t>::max();
                return name == "Default" ? greatest : greatest - 1;
            }

            /// A setting of a class, its key in the project file, and whether a class's
            /// composite must have it, taking it from `Default` if none of its classes does.
            template <class T>
            struct Setting {
                std::string_view key;
                std::optional<T> project::NetClass::* member;
                bool required;
            };

        }  // namespace

        EffectiveNetClass effectiveNetClass(const project::NetSettings& settings, const NetName& net, const std::vector<std::string>& assigned) {
            // Every class its assignments and its patterns name, once each.
            std::vector<std::string> named;
            const auto add = [&](const std::string& name) {
                if (std::ranges::find(named, name) == named.end()) {
                    named.push_back(name);
                }
            };
            if (const auto found = settings.netclassAssignments.find(net.name); found != settings.netclassAssignments.end()) {
                for (const auto& name : found->second) {
                    add(name);
                }
            }
            for (const auto& entry : settings.netclassPatterns) {
                if (std::regex_match(net.name, entry.pattern)) {
                    add(entry.netclass);
                }
            }
            for (const auto& name : assigned) {
                add(name);
            }
            if (named.empty()) {
                named.push_back("Default");
            }
            std::ranges::sort(named, {}, [&](const std::string& name) { return std::pair{priorityOf(settings, name), name}; });

            EffectiveNetClass out;
            out.classes = named;
            out.members = named;
            const auto classOf = [&](const std::string& name) -> const project::NetClass* {
                const auto found = std::ranges::find(settings.classes, name, &project::NetClass::name);
                return found == settings.classes.end() ? nullptr : &*found;
            };
            const project::NetClass* fallback = std::ranges::find(named, "Default") == named.end() ? classOf("Default") : nullptr;
            bool filled = false;
            const auto resolve = [&](const auto& setting) {
                for (const std::string& name : named) {
                    if (const project::NetClass* netClass = classOf(name); netClass && netClass->*setting.member) {
                        out.settings.*setting.member = netClass->*setting.member;
                        out.from.emplace(setting.key, name);
                        return;
                    }
                }
                if (setting.required && fallback && fallback->*setting.member) {
                    out.settings.*setting.member = fallback->*setting.member;
                    out.from.emplace(setting.key, "Default");
                    filled = true;
                }
            };
            using Length = Setting<double>;
            for (const Length& setting : {Length{"clearance", &project::NetClass::clearance, true}, Length{"track_width", &project::NetClass::trackWidth, true},
                                          Length{"via_diameter", &project::NetClass::viaDiameter, true}, Length{"via_drill", &project::NetClass::viaDrill, true},
                                          Length{"microvia_diameter", &project::NetClass::microviaDiameter, true},
                                          Length{"microvia_drill", &project::NetClass::microviaDrill, true},
                                          Length{"diff_pair_width", &project::NetClass::differentialPairWidth, true},
                                          Length{"diff_pair_gap", &project::NetClass::differentialPairGap, true},
                                          Length{"diff_pair_via_gap", &project::NetClass::differentialPairViaGap, true},
                                          Length{"wire_width", &project::NetClass::wireWidth, true}, Length{"bus_width", &project::NetClass::busWidth, true}}) {
                resolve(setting);
            }
            resolve(Setting<std::string>{"tuning_profile", &project::NetClass::tuningProfile, true});
            resolve(Setting<std::int64_t>{"line_style", &project::NetClass::lineStyle, false});
            if (filled) {
                out.classes.push_back("Default");
            }
            // Colours come only from its classes, `Default` among them only where it is one.
            const auto colour = [&](const Setting<std::string>& setting) {
                for (const std::string& name : out.classes) {
                    if (const project::NetClass* netClass = classOf(name); netClass && netClass->*setting.member) {
                        out.settings.*setting.member = netClass->*setting.member;
                        out.from.emplace(setting.key, name);
                        return;
                    }
                }
            };
            colour({"pcb_color", &project::NetClass::pcbColor, false});
            colour({"schematic_color", &project::NetClass::schematicColor, false});
            for (const std::string& name : out.classes) {
                out.name += (out.name.empty() ? "" : ",") + name;
            }
            out.settings.name = out.name;
            return out;
        }

    }  // namespace detail

    std::vector<NetClass> Project::netClasses(const NetName& net) const {
        if (!netSettings()) {
            return {NetClass{"Default"}};
        }
        std::vector<NetClass> out;
        for (std::string& name : detail::effectiveNetClass(*netSettings(), net).members) {
            out.push_back(NetClass{std::move(name)});
        }
        return out;
    }

    NetClass Project::primaryNetClass(const NetName& net) const {
        return netClasses(net).front();
    }

    EffectiveNetClass Project::effectiveNetClass(const NetName& net) const {
        EffectiveNetClass out;
        if (!netSettings()) {
            out.classes = {NetClass{"Default"}};
            out.name = "Default";
            out.settings.name = "Default";
            return out;
        }
        detail::EffectiveNetClass effective = detail::effectiveNetClass(*netSettings(), net);
        for (std::string& name : effective.members) {
            out.classes.push_back(NetClass{std::move(name)});
        }
        out.name = std::move(effective.name);
        out.settings = std::move(effective.settings);
        for (auto& [key, name] : effective.from) {
            out.from.emplace(key, NetClass{std::move(name)});
        }
        return out;
    }

    std::string Project::effectiveNetClassName(const NetName& net) const {
        return netSettings() ? detail::effectiveNetClass(*netSettings(), net).name : std::string{"Default"};
    }

    std::optional<Color4f> Project::netColour(const NetName& net) const {
        if (const auto& settings = netSettings()) {
            if (const auto found = settings->netColors.find(net.name); found != settings->netColors.end() && found->second[3] > 0.0f) {
                return found->second;
            }
        }
        // Else the first of its classes to have a colour.
        if (const auto& settings = netSettings()) {
            if (const auto colour = detail::effectiveNetClass(*settings, net).settings.pcbColor) {
                return detail::parseColour(*colour);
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

}  // namespace qicad
