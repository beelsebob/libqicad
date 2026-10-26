// Pins of library symbols.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/drawing.hpp"

namespace kicad::schematic {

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

    /// `(name STRING [(effects ...)])` / `(number STRING [(effects ...)])`
    struct PinText {
        std::string text;
        std::optional<Effects> effects;
        Extra extra;

        friend bool operator==(const PinText&, const PinText&) = default;
    };

    /// `(pin ELECTRICAL-TYPE GRAPHICAL-STYLE ...)` in a library body.  The
    /// angle must be cardinal when written.  Library pins have no UUID.
    struct LibPin {
        PinElectricalType type = PinElectricalType::Passive;
        PinGraphicStyle style = PinGraphicStyle::Line;
        std::optional<Placement> at;
        std::optional<double> length;
        std::optional<PinText> name;
        std::optional<PinText> number;
        std::optional<bool> hide;
        std::vector<PinAlternate> alternates;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const LibPin&, const LibPin&) = default;
    };

}  // namespace kicad::schematic
