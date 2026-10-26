// Design-block metadata (`NAME.json`).  The conventions of design_block.hpp
// apply.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    /// One entry of the metadata `fields` mapping.
    struct DesignBlockField {
        std::string name;
        std::string value;

        friend bool operator==(const DesignBlockField&, const DesignBlockField&) = default;
    };

    /// The contents of `NAME.json`.  A missing file reads as the defaults: empty
    /// description, keywords and fields.
    struct DesignBlockMetadata {
        /// Shown in the design-block chooser.
        std::string description;
        /// Search keywords.
        std::string keywords;
        /// The `fields` mapping, in file order (which is meaningful, and kept).
        /// Names are unique.  These are chooser and placement metadata, not
        /// schematic symbol fields or board properties.
        std::vector<DesignBlockField> fields;
        /// Members this library does not interpret, kept in file order and written
        /// back after the known members.  Lenient reading also keeps a wrongly
        /// typed known member here, verbatim; it is written in place of the typed
        /// member while that is still at its default, and strict writing refuses
        /// it, until the typed member is set or the kept one is erased.
        OrderedJson extra = OrderedJson::object();

        /// The value of the field named exactly `name`, or nullptr.
        [[nodiscard]] const std::string* field(std::string_view name) const;

        friend bool operator==(const DesignBlockMetadata&, const DesignBlockMetadata&) = default;
    };

}  // namespace kicad
