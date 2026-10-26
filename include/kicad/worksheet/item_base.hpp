// The members shared by every worksheet item.  The conventions of worksheet.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "kicad/drawing.hpp"

namespace kicad::worksheet {

    /// `(option page1only|notonpage1)`.
    enum class Pages {
        FirstOnly,    ///< `page1only`
        AllButFirst,  ///< `notonpage1`
    };

    [[nodiscard]] std::string_view to_string(Pages pages) noexcept;

    /// The members shared by every item kind.
    struct ItemBase {
        /// `(name TEXT)`: editor-only object name.  Always written; empty is valid.
        std::string name;
        /// `(comment TEXT)`: editor-only annotation, never displayed.
        std::optional<std::string> comment;
        /// `(option ...)`: absent means every page.  When a file has several, the
        /// last one is kept.
        std::optional<Pages> pages;
        /// `(repeat COUNT)`: 1 through 100; absent means 1.  Lenient reading
        /// clamps a value outside that range; strict reading and writing refuse
        /// it.
        std::optional<std::int64_t> repeat;
        /// `(incrx DISTANCE)`, `(incry DISTANCE)`: the offset of each repeated
        /// copy from the one before; absent means 0.
        std::optional<double> increment_x;
        std::optional<double> increment_y;
        /// Members that could not be interpreted (lenient reading only).
        Extra extra;

        friend bool operator==(const ItemBase&, const ItemBase&) = default;
    };

}  // namespace kicad::worksheet
