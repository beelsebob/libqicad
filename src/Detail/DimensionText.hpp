/// @file
/// Internal: the measured value a dimension's text shows.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/DimensionItem.hpp"

namespace qicad::detail {

    /// A measured length, in millimetres, shown by `format`: rounded to a
    /// whole nanometre, in its units at its precision, with zeroes
    /// suppressed, its unit suffix, prefix and suffix, as the PCB format's
    /// embedded dimension text describes.  Automatic units are millimetres,
    /// and the decimal separator a full stop.
    [[nodiscard]] std::string dimensionValue(const board::DimensionFormat& format, double measured);

    /// Text's effective pen width, as the PCB format's embedded dimension
    /// text defines it: its thickness when more than a nanometre (which the
    /// model already holds as rendered, a bold stroke font's base width times
    /// 1.6), else an eighth of its width, or a fifth when bold, to the
    /// nanometre; at most a quarter of its smaller size.
    [[nodiscard]] double textPen(const qicad::Text& text);

    /// The text `dimension` draws, in its own coordinates and with its
    /// variables unexpanded: its value regenerated with prefix and suffix,
    /// and placed by its construction.  None for a centre mark, a dimension
    /// without text, or one with fewer than two points.
    [[nodiscard]] std::optional<board::TextItem> drawnDimensionText(const board::DimensionItem& dimension);

}  // namespace qicad::detail
