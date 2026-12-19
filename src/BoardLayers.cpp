/// @file
/// The board's layer table: looking layers up, and what they hold.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Layers.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Layers.hpp"

namespace qicad {

    namespace {

        using board::KnownLayerContent;
        using board::LayerDefinition;

        /// The number of the user layer `name` (`User.3` is 3), if it is one.
        std::optional<std::uint32_t> userLayerNumber(std::string_view name) {
            constexpr std::string_view prefix = "User.";
            if (!name.starts_with(prefix)) {
                return std::nullopt;
            }
            std::uint32_t number = 0;
            const auto [end, error] = std::from_chars(name.data() + prefix.size(), name.data() + name.size(), number);
            return error == std::errc{} && end == name.data() + name.size() ? std::optional(number) : std::nullopt;
        }

        /// What places `layer` in display order.  Layers that compare equal stay in table order.
        std::tuple<KnownLayerContent, int, std::uint32_t> displayRank(const LayerDefinition& layer) {
            const KnownLayerContent content = layer.content().layerContent;
            if (content == KnownLayerContent::Copper || content == KnownLayerContent::Other) {
                return {content, 0, 0};
            }
            if (const auto number = userLayerNumber(layer.name)) {
                return {content, 1, *number};
            }
            // The front before the back, and Eco1.User before Eco2.User.
            return {content, layer.name.starts_with("B.") || layer.name == "Eco2.User" ? 1 : 0, 0};
        }

    }  // namespace

    board::LayerContent board::layerContent(std::string_view canonicalName) {
        // Whatever ends in `.Cu` is copper, as everywhere in the library.
        if (canonicalName.ends_with(".Cu")) {
            return {KnownLayerContent::Copper, {}};
        }
        static constexpr std::array<std::pair<std::string_view, KnownLayerContent>, 6> sided{{{".Adhes", KnownLayerContent::Adhesive},
                                                                                             {".Paste", KnownLayerContent::SolderPaste},
                                                                                             {".SilkS", KnownLayerContent::SilkScreen},
                                                                                             {".Mask", KnownLayerContent::SolderMask},
                                                                                             {".CrtYd", KnownLayerContent::Courtyards},
                                                                                             {".Fab", KnownLayerContent::FabricationNotes}}};
        if (canonicalName.starts_with("F.") || canonicalName.starts_with("B.")) {
            for (const auto& [ending, content] : sided) {
                if (canonicalName.substr(1) == ending) {
                    return {content, {}};
                }
            }
        }
        static constexpr std::array<std::pair<std::string_view, KnownLayerContent>, 6> single{{{"Dwgs.User", KnownLayerContent::UserDrawings},
                                                                                              {"Cmts.User", KnownLayerContent::UserComments},
                                                                                              {"Eco1.User", KnownLayerContent::UserCustom},
                                                                                              {"Eco2.User", KnownLayerContent::UserCustom},
                                                                                              {"Edge.Cuts", KnownLayerContent::EdgeCuts},
                                                                                              {"Margin", KnownLayerContent::Margin}}};
        for (const auto& [name, content] : single) {
            if (canonicalName == name) {
                return {content, {}};
            }
        }
        if (userLayerNumber(canonicalName)) {
            return {KnownLayerContent::UserCustom, {}};
        }
        return {KnownLayerContent::Other, std::string(canonicalName)};
    }

    Result<board::LayerDefinition> Board::layer(const std::string& name) const {
        for (const auto& def : layers()) {
            if (def.name == name) {
                return def;
            }
        }
        return std::unexpected(Error{ErrorCode::InvalidArgument, "no layer named \"" + name + "\""});
    }

    std::vector<LayerDefinition> Board::layers(const StringList& names) const {
        std::vector<LayerDefinition> out;
        std::ranges::copy_if(layers(), std::back_inserter(out), [&](const LayerDefinition& layer) { return detail::takesLayer(names, layer.name); });
        std::ranges::stable_partition(out, [](const LayerDefinition& layer) { return layer.content() == KnownLayerContent::Copper; });
        return out;
    }

    std::optional<LayerDefinition> Board::findLayer(std::string_view name) const {
        if (name.empty()) {
            return std::nullopt;
        }
        // Canonical names first, so that a display name never hides one.
        const auto& all = layers();
        auto found = std::ranges::find(all, name, &LayerDefinition::name);
        if (found == all.end()) {
            found = std::ranges::find_if(all, [&](const LayerDefinition& layer) { return layer.displayName && *layer.displayName == name; });
        }
        return found != all.end() ? std::optional(*found) : std::nullopt;
    }

    std::vector<LayerDefinition> Board::copperLayers() const {
        return layers({"*.Cu"});
    }

    std::vector<LayerDefinition> Board::layersInDisplayOrder() const {
        std::vector<LayerDefinition> out = layers();
        std::ranges::stable_sort(out, {}, displayRank);
        return out;
    }

}  // namespace qicad
