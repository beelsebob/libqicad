// Data model of the KiCad worksheet (drawing sheet) file (`*.kicad_wks`): the
// page border, title-block graphics, text and logos drawn around schematics
// and boards.  It does not define the paper size: the consuming document
// supplies it, and the title-block values its text refers to.
//
// Conventions:
//  * Distances, coordinates, text sizes, margins and widths are millimetres;
//    angles are degrees.  X increases to the right and Y downward.
//  * Items keep their drawing order.  An unknown root child (read leniently)
//    is kept verbatim among the items; an unknown member of a typed item or
//    of the setup is kept in its `extra`.  Kept material is written back
//    as it is by lenient writing and refused by strict writing.
//  * Comments in the source text are not worksheet data: they are dropped
//    when reading and never written.
//  * A member given more than once is compatibility input: the last value
//    wins (font and justification records, and setup records anywhere in the
//    root, are applied in order on top of each other).
//  * Legacy input (the `page_layout` root, read as version 0, and the
//    `drawing_sheet` root) is converted: text older than
//    worksheet::versions::first_versioned has its paired-tilde overbars and percent
//    substitutions converted, and hexadecimal `pngdata` bitmaps are decoded.
//    Writing always produces the current `kicad_wks` form.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/unrecognized.hpp"
#include "kicad/worksheet/coordinate.hpp"
#include "kicad/worksheet/item.hpp"
#include "kicad/worksheet/item_base.hpp"
#include "kicad/worksheet/setup.hpp"
#include "kicad/worksheet/shapes.hpp"
#include "kicad/worksheet/text.hpp"
#include "kicad/worksheet/versions.hpp"

namespace kicad {

    /// A whole `.kicad_wks` document.
    class Worksheet {
    public:
        /// An empty worksheet with the default setup.
        Worksheet() = default;

        /// The root it was read from (always written as `kicad_wks`).
        [[nodiscard]] worksheet::Root root() const noexcept { return root_; }

        [[nodiscard]] worksheet::Root& root() noexcept { return root_; }

        void set_root(worksheet::Root value) noexcept { root_ = value; }

        /// The declared version (0 for `page_layout`); always written as
        /// worksheet::versions::current.
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        /// The producer recorded in the file read.  A writer must identify
        /// itself, so "kicad_rw" and this library's version are always written.
        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return generator_; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return generator_; }

        void set_generator(std::optional<std::string> value) { generator_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator_version() const noexcept { return generator_version_; }

        [[nodiscard]] std::optional<std::string>& generator_version() noexcept { return generator_version_; }

        void set_generator_version(std::optional<std::string> value) { generator_version_ = std::move(value); }

        [[nodiscard]] const worksheet::Setup& setup() const noexcept { return setup_; }

        [[nodiscard]] worksheet::Setup& setup() noexcept { return setup_; }

        void set_setup(worksheet::Setup value) { setup_ = std::move(value); }

        [[nodiscard]] const std::vector<worksheet::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<worksheet::Item>& items() noexcept { return items_; }

        void set_items(std::vector<worksheet::Item> value) { items_ = std::move(value); }

        friend bool operator==(const Worksheet&, const Worksheet&) = default;

    private:
        explicit Worksheet(detail::Blank) {}

        worksheet::Root root_ = worksheet::Root::KicadWks;
        std::int64_t version_ = worksheet::versions::current;
        std::optional<std::string> generator_;
        std::optional<std::string> generator_version_;
        worksheet::Setup setup_;
        std::vector<worksheet::Item> items_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
