/// @file
/// Design-block metadata (`NAME.json`).  The conventions of DesignBlock.hpp
/// apply.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::designBlock {

    /// One entry of the metadata `fields` mapping.
    struct Field {
        std::string name;   ///< The field's name.
        std::string value;  ///< The field's value.

        friend bool operator==(const Field&, const Field&) = default;
    };

    /// The contents of `NAME.json`.  A missing file reads as the defaults: empty
    /// description, keywords and fields.
    struct Metadata {
        /// Shown in the design-block chooser.
        std::string description;
        /// Search keywords.
        std::string keywords;
        /// The `fields` mapping, in file order (which is meaningful, and kept).
        /// Names are unique.  These are chooser and placement metadata, not
        /// schematic symbol fields or board properties.
        std::vector<Field> fields;
        /// Members this library does not interpret, kept in file order and written
        /// back after the known members.  Lenient reading also keeps a wrongly
        /// typed known member here, verbatim; it is written in place of the typed
        /// member while that is still at its default, and strict writing refuses
        /// it, until the typed member is set or the kept one is erased.
        OrderedJson extra = OrderedJson::object();

        /// The value of the field named exactly `name`, or nullptr.
        [[nodiscard]] const std::string* field(std::string_view name) const;

        /// @name Reading and writing
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<Metadata> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Metadata>> parse(std::string_view text, const ReadOptions& options);
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this metadata.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Metadata&, const Metadata&) = default;
        /// @}
    };

}  // namespace qicad::designBlock
