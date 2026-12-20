/// @file
/// Pins of library symbols.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::schematic {

    /// What a pin does, which electrical rule checking goes by.
    enum class PinElectricalType {
        Input,          ///< `input`.
        Output,         ///< `output`.
        Bidirectional,  ///< `bidirectional`.
        TriState,       ///< `tri_state`.
        Passive,        ///< `passive`.
        Unspecified,    ///< `unspecified`.
        PowerIn,        ///< `power_in`: takes power.
        PowerOut,       ///< `power_out`: gives power.
        OpenCollector,  ///< `open_collector`.
        OpenEmitter,    ///< `open_emitter`.
        Free,           ///< `free`: not connected within the part, and free to be used.
        NoConnect,      ///< `no_connect`: not to be connected.
    };

    /// The shape a pin is drawn with.
    enum class PinGraphicStyle {
        Line,           ///< `line`: a plain line.
        Inverted,       ///< `inverted`: with a bubble.
        Clock,          ///< `clock`: with a clock's wedge.
        InvertedClock,  ///< `inverted_clock`: with both.
        InputLow,       ///< `input_low`: an input that is active low.
        ClockLow,       ///< `clock_low`: a clock that is active low.
        OutputLow,      ///< `output_low`: an output that is active low.
        EdgeClockHigh,  ///< `edge_clock_high`: a clock that works on its falling edge.
        NonLogic,       ///< `non_logic`: with a cross.
    };

    /// What is drawn where a stacked pin's number goes.  It is only for a pin that
    /// stands for two contacts or more, and changes nothing but the drawing.
    enum class PinNumberDisplay {
        All,            ///< `all`: the number as it is spelled.
        First,          ///< `first`: the first contact's number alone.
        FirstAndIcon,   ///< `first_and_icon`: that number, and the icon of a stack.
        FirstAndCount,  ///< `first_and_count`: that number, and how many contacts there are.
        IconOnly,       ///< `icon_only`: the icon alone.
    };

    /// `(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)`
    struct PinAlternate {
        std::string name;                                     ///< The name the pin has when this is used.
        PinElectricalType type = PinElectricalType::Passive;  ///< What the pin does when this is used.
        PinGraphicStyle style = PinGraphicStyle::Line;        ///< How the pin is drawn when this is used.

        friend bool operator==(const PinAlternate&, const PinAlternate&) = default;
    };

    /// `(name STRING [(effects ...)])` / `(number STRING [(effects ...)])`.
    /// `text` holds the string and its effects (see qicad::Text); its placement
    /// is unused, the pin placing it.
    struct PinText {
        qicad::Text text;  ///< The text and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PinText&, const PinText&) = default;
    };

    /// `(pin ELECTRICAL-TYPE GRAPHICAL-STYLE ...)` in a library body.  The
    /// angle must be cardinal when written.  Library pins have no UUID.
    struct LibraryPin {
        PinElectricalType type = PinElectricalType::Passive;  ///< What it does.
        PinGraphicStyle style = PinGraphicStyle::Line;        ///< How it is drawn.
        std::optional<geo::RigidTransform> at;                ///< Where its connection point is, and the way it points.
        std::optional<double> length;                         ///< How long it is.
        std::optional<PinText> name;                          ///< Its name.
        std::optional<PinText> number;                        ///< Its number.
        /// How the file it was read from spells `number`, when that is otherwise: a
        /// stacked pin's from before its escapes is respelled to stand for the same
        /// pins.  KiCad 11 reads the file's spelling as a new one, so the symbol
        /// checker looks at this; it is not written, and means nothing once `number`
        /// is changed.
        std::optional<std::string> originalNumber;
        PinNumberDisplay numberDisplay = PinNumberDisplay::All;  ///< What is drawn for its number, if it is stacked.
        bool stackIconOnName = false;                            ///< Whether the icon of a stack is drawn beside its name, if it is stacked.
        std::optional<bool> hide;              ///< Whether it is hidden.
        std::vector<PinAlternate> alternates;  ///< The other functions it can be given.
        CustomProperties customProperties;     ///< Its `custom_property` records.
        Extra extra;                           ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const LibraryPin&, const LibraryPin&) = default;
    };

}  // namespace qicad::schematic
