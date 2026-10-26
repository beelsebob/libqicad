// Worksheet setup: defaults and page margins.  The conventions of worksheet.hpp
// apply.
#pragma once

#include <cstdint>

#include "kicad/drawing.hpp"
#include "kicad/worksheet/coordinate.hpp"

namespace kicad {

    /// `(setup ...)`: defaults and page margins.  Members missing from a file
    /// take these defaults; all seven are always written, in one setup record.
    struct WorksheetSetup {
        Size text_size{1.5, 1.5};      ///< `(textsize WIDTH HEIGHT)`
        double line_width = 0.0;       ///< `(linewidth W)`: lines and rectangles
        double text_line_width = 0.0;  ///< `(textlinewidth W)`: text strokes
        double left_margin = 10.0;
        double right_margin = 10.0;
        double top_margin = 10.0;
        double bottom_margin = 10.0;
        Extra extra;

        friend bool operator==(const WorksheetSetup&, const WorksheetSetup&) = default;
    };

    /// Where a coordinate lies on a page of the given physical size, for the
    /// repeated copy `copy` (0 is the stored position): copy i is first moved by
    /// i times (increment_x, increment_y), then resolved against the usable
    /// rectangle the setup margins leave.
    [[nodiscard]] Point resolve_worksheet_coordinate(const WorksheetCoordinate& coordinate, const WorksheetSetup& setup, const Size& page,
                                                     std::int64_t copy = 0, double increment_x = 0.0, double increment_y = 0.0);

}  // namespace kicad
