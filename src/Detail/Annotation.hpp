/// @file
/// Parts of annotating a schematic shared with the electrical rule check, or
/// tested apart from it (see SchematicAnnotation.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/ElectricalRules.hpp"

namespace qicad::detail {

    /// The largest number a reference is read as ending in, or given: one of
    /// more digits is kept, but taken for no number.
    inline constexpr std::int64_t maximumReferenceNumber = 999'999'999'999'999'999;

    /// A base reference taken apart, `R12` as `R` and 12.
    struct ReferenceParts {
        /// The text before the trailing digits; without any, the whole text
        /// less one final `?`.
        std::string prefix;
        /// Whether it ends in a digit, and so needs no number.
        bool numbered = false;
        /// The value of the trailing digits; none when there are none, or they
        /// exceed maximumReferenceNumber.
        std::optional<std::int64_t> number;

        friend bool operator==(const ReferenceParts&, const ReferenceParts&) = default;
    };

    [[nodiscard]] ReferenceParts referenceParts(std::string_view reference);

    /// The project's history of references given, `schematic.used_designators`:
    /// comma-separated references and ranges (`C1-3,R2`), commas, hyphens and
    /// backslashes in prefixes escaped with a backslash.
    class DesignatorHistory {
    public:
        DesignatorHistory() = default;
        /// The history that `text` records, as a project's `used_designators` has it.
        explicit DesignatorHistory(std::string_view text);

        /// The last number of the range holding `number`, if any does.
        [[nodiscard]] std::optional<std::int64_t> rangeEnd(const std::string& prefix, std::int64_t number) const;

        /// Returns whether it was not there before.
        bool add(const std::string& prefix, std::int64_t number);

        /// By prefix in the order of their bytes, each one's numbers in order,
        /// two or more in a row as a range, and then the prefix alone if it is
        /// there so or with the number 0, which has no other form (and reads
        /// back as taking no number); then whatever could not be read, as it
        /// was.  Numbers with no prefix are texts of their own: each is written
        /// as it is, and only ranges read as such are ranges.
        [[nodiscard]] std::string str() const;

    private:
        /// Records the numbers from `first` to `last` as used with `prefix`.
        void add(const std::string& prefix, std::int64_t first, std::int64_t last);

        /// The last number of each range by its first; ranges neither overlap
        /// nor touch.  An entry without a number is its prefix `alone`, which
        /// takes no number.
        struct Numbers {
            bool alone = false;
            std::map<std::int64_t, std::int64_t> ranges;
        };

        std::map<std::string, Numbers> _prefixes;
        std::vector<std::string> _unread;
    };

    /// One use of a placed symbol, as the annotation check sees it.
    struct AnnotatedUse {
        std::string base;
        std::int64_t unit = 1;
        /// How many units its definition has; none without a definition.
        std::optional<std::int64_t> units;
        std::string value;
    };

    /// A problem with the use at index `first`, and for a pair at `second`.
    struct AnnotationFinding {
        erc::Check check{};
        std::size_t first = 0;
        std::optional<std::size_t> second;
    };

    /// The annotation check of `docs/Electrical Rule Checking.md`: with `uses`
    /// in order of reference and then value, the first unannotated or with a
    /// unit its definition does not have, then each next pair of one reference
    /// that cannot share it (duplicate_reference) or whose values differ
    /// (unit_value_mismatch).  Uses with no definition are only found
    /// unannotated, or to repeat a unit.
    [[nodiscard]] std::vector<AnnotationFinding> annotationFindings(const std::vector<AnnotatedUse>& uses);

}  // namespace qicad::detail
