// Pins of library symbols.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::schematic {

    enum class PinElectricalType {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        Unspecified,
        PowerIn,
        PowerOut,
        OpenCollector,
        OpenEmitter,
        Free,
        NoConnect,
    };

    enum class PinGraphicStyle {
        Line,
        Inverted,
        Clock,
        InvertedClock,
        InputLow,
        ClockLow,
        OutputLow,
        EdgeClockHigh,
        NonLogic,
    };

    /// `(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)`
    struct PinAlternate {
        std::string name;
        PinElectricalType type = PinElectricalType::Passive;
        PinGraphicStyle style = PinGraphicStyle::Line;

        friend bool operator==(const PinAlternate&, const PinAlternate&) = default;
    };

    /// `(name STRING [(effects ...)])` / `(number STRING [(effects ...)])`.
    /// `text` holds the string and its effects (see qicad::Text); its placement
    /// is unused, the pin placing it.
    struct PinText {
        qicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        Extra extra;

        friend bool operator==(const PinText&, const PinText&) = default;
    };

    /// `(pin ELECTRICAL-TYPE GRAPHICAL-STYLE ...)` in a library body.  The
    /// angle must be cardinal when written.  Library pins have no UUID.
    struct LibraryPin {
        PinElectricalType type = PinElectricalType::Passive;
        PinGraphicStyle style = PinGraphicStyle::Line;
        std::optional<geo::RigidTransform> at;
        std::optional<double> length;
        std::optional<PinText> name;
        std::optional<PinText> number;
        /// How the file it was read from spells `number`, when that is otherwise: a
        /// stacked pin's from before its escapes is respelled to stand for the same
        /// pins.  KiCad 11 reads the file's spelling as a new one, so the symbol
        /// checker looks at this; it is not written, and means nothing once `number`
        /// is changed.
        std::optional<std::string> originalNumber;
        std::optional<bool> hide;
        std::vector<PinAlternate> alternates;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const LibraryPin&, const LibraryPin&) = default;
    };

}  // namespace qicad::schematic
