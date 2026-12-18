// The board layer table.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace qicad::board {

    enum class LayerType {
        Signal,
        Power,
        Mixed,
        Jumper,
        Auxiliary,
        Front,
        Back,
        User
    };

    /// What a layer holds, in the order Board::layersInDisplayOrder() lists them.
    enum class KnownLayerContent {
        Copper,
        Adhesive,
        SolderPaste,
        SilkScreen,
        SolderMask,
        UserDrawings,
        UserComments,
        UserCustom,  ///< `Eco1.User`, `Eco2.User` and `User.1` on: whatever the user puts there.
        EdgeCuts,
        Margin,
        Courtyards,
        FabricationNotes,
        Other  ///< A layer this library does not know.
    };

    /// What a layer holds, whichever side it is on: F.Mask and B.Mask hold the
    /// same.
    struct LayerContent {
        KnownLayerContent layerContent = KnownLayerContent::Other;
        std::string otherLayerName = {};  ///< The layer's canonical name when Other, else empty.

        friend bool operator==(const LayerContent&, const LayerContent&) = default;
        friend bool operator==(const LayerContent& a, KnownLayerContent b) { return a.layerContent == b; }
    };

    /// What the layer with this canonical name holds.  Not for wildcards or
    /// display names.
    [[nodiscard]] LayerContent layerContent(std::string_view canonicalName);

    /// `(ID NAME TYPE [hide | DISPLAY-NAME])`
    struct LayerDefinition {
        std::int64_t id = 0;
        std::string name;  ///< Canonical name: the stable identity.
        LayerType type = LayerType::Signal;
        bool hidden = false;
        std::optional<std::string> displayName;

        /// The display name, or else (without one, or with an empty one) the
        /// canonical name.
        [[nodiscard]] const std::string& shownName() const noexcept { return displayName && !displayName->empty() ? *displayName : name; }

        /// What the layer holds, by its canonical name: its display name and
        /// `type` have no say.
        [[nodiscard]] LayerContent content() const { return layerContent(name); }

        friend bool operator==(const LayerDefinition&, const LayerDefinition&) = default;
    };

}  // namespace qicad::board
