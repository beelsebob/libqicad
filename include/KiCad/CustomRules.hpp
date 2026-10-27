// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
//
// The file has no root list: a `(version N)` list is followed by zero or
// more `(rule NAME CLAUSE ...)` lists.  The conventions of Board.hpp apply:
//  * Rules, their constraints, layer selectors and severities are typed.
//    Condition and assertion expressions, and constraint value expressions,
//    are kept as text: they are validated while reading but not evaluated
//    (see customRules::analyzeValue() for value expressions).
//  * KiCad expands project text variables before it parses the file.  Given
//    ReadOptions::textVariables, the reader does the same; otherwise a rule
//    that uses one is kept as written, unvalidated (customRules::UnexpandedRule).
//  * Comments before the `(version ...)` list and after the last rule are the
//    file's leading and trailing comments (KiCadFile); `CustomRules::items`
//    keeps the rules and the comments between them in document order.  Other
//    typed objects keep comments (and, when read leniently, clauses that
//    could not be interpreted) in `extra`, written after the typed members.
//  * Deprecated spellings (`mechanical_clearance`, `mechanical_hole_clearance`,
//    `hole`) are read as their current constraint types; the current
//    spellings are always written.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/CustomRules/Constraint.hpp"
#include "KiCad/CustomRules/Expressions.hpp"
#include "KiCad/CustomRules/Rule.hpp"
#include "KiCad/CustomRules/Versions.hpp"
#include "KiCad/KiCadFile.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    /// A whole `.kicad_dru` document.  Rules apply in item order: a later
    /// matching rule replaces the values supplied by an earlier one.
    class CustomRules : public KiCadFile {
    public:
        /// A document with no rules: `(version 2)`.
        CustomRules() = default;

        /// Copying is explicit (`CustomRules copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit CustomRules(const CustomRules&) = default;
        CustomRules(CustomRules&&) noexcept = default;
        CustomRules& operator=(const CustomRules&) = delete;
        CustomRules& operator=(CustomRules&&) noexcept = default;
        ~CustomRules() = default;

        /// The declared version (retained; always written as customRules::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        [[nodiscard]] const std::vector<customRules::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<customRules::Item>& items() noexcept { return _items; }

        void setItems(std::vector<customRules::Item> value) { _items = std::move(value); }

        /// The typed rules, in order.
        [[nodiscard]] std::vector<const customRules::Rule*> rules() const;

        // --- reading and writing --------------------------------------------------
        //
        // Any declared version is read, and every clause is validated against the
        // vocabulary of customRules::versions::current.  Writing always declares that version;
        // a document read from a newer version is refused unless options allow the
        // downgrade.  In lenient mode an unknown top-level form, and a rule whose
        // name, condition, layer or severity is invalid, are kept verbatim as items;
        // an invalid or unknown clause inside an otherwise valid rule is kept in the
        // rule's `extra`.  Kept material makes strict writing fail.  A rule that uses
        // project text variables is kept unvalidated (customRules::UnexpandedRule) unless
        // ReadOptions::textVariables expands them; error locations then refer to the
        // expanded text.

        [[nodiscard]] static Result<CustomRules> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<CustomRules>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_dru".
        [[nodiscard]] static Result<CustomRules> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<CustomRules>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_dru".  An existing
        /// file declaring a newer version is not overwritten unless options allow
        /// the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for these rules.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const CustomRules&, const CustomRules&) = default;

    private:
        explicit CustomRules(detail::Blank) {}

        std::int64_t _version = customRules::versions::current;
        std::vector<customRules::Item> _items;

        friend struct detail::DocumentAccess;
    };

    using CustomRulesPtr = std::shared_ptr<CustomRules>;

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of customRules::valueDiagnostics() and customRules::ExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnoseCustomRules(const CustomRules& rules);

}  // namespace kicad
