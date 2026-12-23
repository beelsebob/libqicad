/// @file
/// The board layer table.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace qicad::board {

    /// The type a layer is declared with.
    enum class LayerType {
        Signal,     ///< `signal`: copper for signals.
        Power,      ///< `power`: copper for power planes.
        Mixed,      ///< `mixed`: copper for both.
        Jumper,     ///< `jumper`: copper for jumpers.
        Auxiliary,  ///< `auxiliary`: no copper, and no side.
        Front,      ///< `front`: no copper, on the front.
        Back,       ///< `back`: no copper, on the back.
        User        ///< `user`: the user's own.
    };

    /// What a layer holds, in the order Board::layersInDisplayOrder() lists them.
    enum class KnownLayerContent {
        Copper,            ///< `F.Cu`, the inner copper layers and `B.Cu`.
        Adhesive,          ///< `F.Adhes` and `B.Adhes`.
        SolderPaste,       ///< `F.Paste` and `B.Paste`.
        SilkScreen,        ///< `F.SilkS` and `B.SilkS`.
        SolderMask,        ///< `F.Mask` and `B.Mask`.
        UserDrawings,      ///< `Dwgs.User`.
        UserComments,      ///< `Cmts.User`.
        UserCustom,        ///< `Eco1.User`, `Eco2.User` and `User.1` on: whatever the user puts there.
        EdgeCuts,          ///< `Edge.Cuts`: the board's outline.
        Margin,            ///< `Margin`.
        Courtyards,        ///< `F.CrtYd` and `B.CrtYd`.
        FabricationNotes,  ///< `F.Fab` and `B.Fab`.
        Other              ///< A layer this library does not know.
    };

    /// What a layer holds, whichever side it is on: F.Mask and B.Mask hold the
    /// same.
    struct LayerContent {
        KnownLayerContent layerContent = KnownLayerContent::Other;  ///< The kind of thing it holds.
        std::string otherLayerName = {};                            ///< The layer's canonical name when Other, else empty.

        friend bool operator==(const LayerContent&, const LayerContent&) = default;
        friend bool operator==(const LayerContent& a, KnownLayerContent b) { return a.layerContent == b; }
    };

    /// What the layer with this canonical name holds.  Not for wildcards or
    /// display names.
    [[nodiscard]] LayerContent layerContent(std::string_view canonicalName);

    /// `(ID NAME TYPE [hide | DISPLAY-NAME])`
    struct LayerDefinition {
        std::int64_t id = 0;                     ///< Its number in the file.
        std::string name;                        ///< Canonical name: the stable identity.
        LayerType type = LayerType::Signal;      ///< The type it is declared with.
        bool hidden = false;                     ///< Whether it is hidden.
        std::optional<std::string> displayName;  ///< The name the user gave it.

        /// The display name, or else (without one, or with an empty one) the
        /// canonical name.
        [[nodiscard]] const std::string& shownName() const noexcept { return displayName && !displayName->empty() ? *displayName : name; }

        /// What the layer holds, by its canonical name: its display name and
        /// `type` have no say.
        [[nodiscard]] LayerContent content() const { return layerContent(name); }

        friend bool operator==(const LayerDefinition&, const LayerDefinition&) = default;
    };

    /// The layers KiCad gives a board whose file has no `layers` record, as a
    /// new project's has not: two of copper, the technical ones, and `User.1`
    /// to `User.4`, in the order KiCad writes them.  Reading such a board
    /// leaves Board::layers() empty; Mutable<Board>::setLayers() can give it
    /// these.
    [[nodiscard]] std::vector<LayerDefinition> defaultLayers();

}  // namespace qicad::board
