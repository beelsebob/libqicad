/// @file
/// What Schematic::annotate() and Schematic::clearAnnotation() take and return.
/// The conventions of Schematic.hpp apply.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"

namespace qicad::schematic {

    /// The placed symbols annotating or clearing looks at.  A symbol counts
    /// once for each use of its sheet, each with its own reference.
    struct AnnotationScope {
        /// Which symbols are looked at.
        enum class Extent {
            /// Every sheet of the project, below all its top-level sheets.
            Schematic,
            /// The sheet at `sheetPath`.
            Sheet,
            /// The items `selected` on the sheet at `sheetPath`.
            Selection,
        };

        Extent extent = Extent::Schematic;  ///< Which symbols are looked at.
        /// For Sheet and Selection: the sheet's instance path
        /// (SchematicSheet::path), or its path as people read it
        /// (ReferenceChange::sheetName) if only one sheet has that.
        std::string sheetPath;
        /// For Sheet, whether its descendants are looked at too; for
        /// Selection, the sheets its selected sheet symbols place, and theirs.
        bool recursive = true;
        /// For Selection, the UUIDs of the selected items: placed symbols (a
        /// symbol whose Reference field is selected counts as selected),
        /// groups, whose symbols count, and those of groups in them, though
        /// not their sheets, and sheet symbols.  Others select nothing.
        UuidList selected;

        friend bool operator==(const AnnotationScope&, const AnnotationScope&) = default;
    };

    /// The order the symbols of one prefix on one sheet are numbered in.
    enum class AnnotationOrder {
        ByX,  ///< Left to right, then top to bottom.
        ByY,  ///< Top to bottom, then left to right.
    };

    /// Where the search for a free number starts.
    enum class AnnotationNumbering {
        FirstFree,       ///< After AnnotationOptions::firstFreeAfter.
        SheetTimes100,   ///< After the sheet's number times 100.
        SheetTimes1000,  ///< After the sheet's number times 1000.
    };

    /// How Schematic::annotate() numbers symbols.  What is left unset is as the
    /// project's `schematic` settings have it, else the format's default.
    struct AnnotationOptions {
        AnnotationScope scope;  ///< The symbols to annotate.
        /// Number again the symbols in scope that already have a number, rather
        /// than keep theirs.
        bool reset = false;
        /// With `reset`, pack the units of multi-unit symbols afresh, rather
        /// than try to keep together those that shared a reference.
        bool regroupUnits = false;
        /// `annotation.sort_order`, by default ByX.
        std::optional<AnnotationOrder> order;
        /// `annotation.method`, by default FirstFree.
        std::optional<AnnotationNumbering> numbering;
        /// `annotate_start_num`, by default 0: FirstFree starts one after it,
        /// even if it is negative.
        std::optional<std::int64_t> firstFreeAfter;
        /// `reuse_designators`, by default true.  When false, a number in the
        /// project's `used_designators` that no symbol has now is not given.
        std::optional<bool> reuseReferences;

        friend bool operator==(const AnnotationOptions&, const AnnotationOptions&) = default;
    };

    /// The reference of one use of a placed symbol, changed.
    struct ReferenceChange {
        /// The sheet it is on: its instance path, and its path as people read
        /// it: `/`, then each sheet's name followed by `/`, starting with that
        /// of the top-level sheet if the project has several (the stem of its
        /// file's name if it has none).
        std::string sheetPath;
        std::string sheetName;  ///< The sheet's path as people read it.
        /// Its index in that sheet's document's `items`, and its UUID.
        std::size_t item = 0;
        Uuid uuid;         ///< The symbol's UUID.
        Point2d position;  ///< Where the symbol is.
        /// Its unit, and the suffix that names it in displayed references
        /// (`B`), empty for a symbol of a single unit.
        std::int64_t unit = 1;
        std::string unitSuffix;  ///< The suffix that names the unit in displayed references; empty for a symbol of one unit.
        /// The base references (`U?`, `U4`), without the suffix.
        std::string before;
        std::string after;  ///< The base reference after the change, without the suffix.
        /// They as the schematic shows them, with the unit: `U4B`, or on a sheet whose
        /// reference suffix is `_A`, `U4B_A`.
        std::string shownBefore;
        std::string shownAfter;  ///< The reference shown after the change, with the unit.

        friend bool operator==(const ReferenceChange&, const ReferenceChange&) = default;
    };

    /// What Schematic::annotate() or Schematic::clearAnnotation() did.
    struct AnnotationReport {
        /// Every reference changed, in page order and then document order.
        std::vector<ReferenceChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        /// What `used_designators` in the project's `schematic` settings should
        /// now be; none when it need not change.
        std::optional<std::string> usedDesignators;
        /// What the annotation check that follows annotating found in scope:
        /// `unannotated`, `extra_units`, `duplicate_reference` and
        /// `unit_value_mismatch` violations at their default severities, with no
        /// markers.  Always empty after clearing.
        std::vector<erc::Violation> problems;
        /// Such as duplicate UUIDs replaced, or a net chain whose end cannot be
        /// told.
        std::vector<Error> warnings;
        /// The path of each sheet looked at as people read it, by its instance
        /// path.
        StringMap sheetNames;
    };

}  // namespace qicad::schematic
