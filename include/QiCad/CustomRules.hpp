/// @file
/// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
///
/// The file has no root list: a `(version N)` list is followed by zero or
/// more `(rule NAME CLAUSE ...)` lists.  The conventions of Board.hpp apply:
///  * Rules, their constraints, layer selectors and severities are typed.
///    Condition and assertion expressions, and constraint value expressions,
///    are kept as text: they are validated while reading but not evaluated
///    (see customRules::analyzeValue() for value expressions).
///  * KiCad expands project text variables before it parses the file.  Given
///    ReadOptions::textVariables, the reader does the same; otherwise a rule
///    that uses one is kept as written, unvalidated (customRules::UnexpandedRule).
///  * Comments before the `(version ...)` list and after the last rule are the
///    file's leading and trailing comments (customRules::Content); `items`
///    keeps the rules and the comments between them in document order.  Other
///    typed objects keep comments (and, when read leniently, clauses that
///    could not be interpreted) in `extra`, written after the typed members.
///  * Deprecated spellings (`mechanical_clearance`, `mechanical_hole_clearance`,
///    `hole`) are read as their current constraint types; the current
///    spellings are always written.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/CustomRules/Expressions.hpp"
#include "QiCad/CustomRules/Item.hpp"
#include "QiCad/CustomRules/Versions.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    namespace customRules {

        /// The content of a CustomRules: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The declared version (retained; always written as customRules::versions::current).
            std::int64_t version = customRules::versions::current;
            std::vector<customRules::Item> items;  ///< The rules and what stands between them, in file order.
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace customRules

    class Board;

    /// A whole `.kicad_dru` document.  Rules apply in item order: a later
    /// matching rule replaces the values supplied by an earlier one.
    class CustomRules : public Document<CustomRules, customRules::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit CustomRules(customRules::Content content) : Document(std::move(content)) {}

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
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// See customRules::Content::items.
        [[nodiscard]] const std::vector<customRules::Item>& items() const noexcept { return content().items; }

        /// The typed rules, in order.
        [[nodiscard]] std::vector<const customRules::RuleItem*> rules() const;

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&customRules::Content::items); }

        /// The index in `items` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&customRules::Content::items, id); }

        /// The element of `items` with this identifier, or nullptr.
        [[nodiscard]] const customRules::Item* find(ItemId id) const { return findIn(&customRules::Content::items, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&customRules::Content::leadingComments); }

        /// The index in `leadingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&customRules::Content::leadingComments, id); }

        /// The element of `leadingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&customRules::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&customRules::Content::trailingComments); }

        /// The index in `trailingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&customRules::Content::trailingComments, id); }

        /// The element of `trailingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&customRules::Content::trailingComments, id); }

        /// @name Reading and writing
        ///
        /// Any declared version is read, and every clause is validated against the
        /// vocabulary of customRules::versions::current.  Writing always declares that version;
        /// a document read from a newer version is refused unless options allow the
        /// downgrade.  In lenient mode an unknown top-level form, and a rule whose
        /// name, condition, layer or severity is invalid, are kept verbatim as items;
        /// an invalid or unknown clause inside an otherwise valid rule is kept in the
        /// rule's `extra`.  Kept material makes strict writing fail.  A rule that uses
        /// project text variables is kept unvalidated (customRules::UnexpandedRule) unless
        /// ReadOptions::textVariables expands them; error locations then refer to the
        /// expanded text.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<CustomRules> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<CustomRules>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_dru".
        [[nodiscard]] static Result<CustomRules> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<CustomRules>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_dru".  An existing
        /// file declaring a newer version is not overwritten unless options allow
        /// the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for these rules.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        /// The same check with `board` as the design the rules belong to: an
        /// area selector call is matched against the board's zones and rule
        /// areas, its own and its footprints'.  A call that can match none of
        /// them is false in both releases.  One whose receiver is established
        /// as non-zone keeps its result when everything it can match is a rule
        /// area of the board's own, or of a footprint turned by a whole number
        /// of right angles; a copper zone, or a footprint's rule area whose
        /// outline the conversion rounds, is reported.  A standalone check
        /// leaves those calls conditional on the board.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release, const Board& board) const;

        friend bool operator==(const CustomRules&, const CustomRules&) = default;
        /// @}
    };

    /// Changes a CustomRules within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<CustomRules> : public detail::MutableBase<CustomRules> {
    public:
        using MutableBase::MutableBase;

        /// Set customRules::Content::version.
        void setVersion(std::int64_t value) { set(&customRules::Content::version, std::move(value)); }

        /// Replace all of `items`; every element gets a new identifier.
        void setItems(std::vector<customRules::Item> value) { set(&customRules::Content::items, std::move(value)); }

        /// Replace all of `leadingComments`; every element gets a new identifier.
        void setLeadingComments(std::vector<Comment> value) { set(&customRules::Content::leadingComments, std::move(value)); }

        /// Replace all of `trailingComments`; every element gets a new identifier.
        void setTrailingComments(std::vector<Comment> value) { set(&customRules::Content::trailingComments, std::move(value)); }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(customRules::Item value) { return add(&customRules::Content::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, customRules::Item value) {
            return insert(&customRules::Content::items, index, std::move(value));
        }

        /// Remove the element of `items` with this identifier.
        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&customRules::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, customRules::Item value) { return replace(&customRules::Content::items, id, std::move(value)); }

        /// Append to `leadingComments`, returning the new element's identifier.
        ItemId addLeadingComment(Comment value) { return add(&customRules::Content::leadingComments, std::move(value)); }

        /// Insert into `leadingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLeadingComment(std::size_t index, Comment value) {
            return insert(&customRules::Content::leadingComments, index, std::move(value));
        }

        /// Remove the element of `leadingComments` with this identifier.
        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&customRules::Content::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) {
            return replace(&customRules::Content::leadingComments, id, std::move(value));
        }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&customRules::Content::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&customRules::Content::trailingComments, index, std::move(value));
        }

        /// Remove the element of `trailingComments` with this identifier.
        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&customRules::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&customRules::Content::trailingComments, id, std::move(value));
        }
    };

    /// A shared CustomRules.
    using CustomRulesPtr = std::shared_ptr<CustomRules>;

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of customRules::valueDiagnostics() and customRules::ExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnoseCustomRules(const CustomRules& rules);

}  // namespace qicad
