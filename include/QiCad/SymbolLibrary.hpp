// Data model of the KiCad symbol library file (`*.kicad_sym`).
//
// A library holds symbol definitions: the same `qicad::Symbol` a
// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
// conventions of Schematic.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.
//
// Libraries are always written in the current format (symbolLibrary::versions::current)
// and older files are converted while they are read.
//
// Names are local: a qualified `Lib:Part` is read as `Part`.  Derived symbols
// keep their `extends` relationship: inherited bodies, pins and fields are
// never copied into them, and only their canonical members (`extends`,
// fields, footprint associations, pin maps and embedded resources) are
// typed; anything else in them is kept verbatim in `items`.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary/Entry.hpp"
#include "QiCad/SymbolLibrary/Legacy.hpp"
#include "QiCad/SymbolLibrary/Versions.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    class SymbolLibraryDirectory;

    /// The stroke width of a library-symbol shape whose `stroke` has no
    /// `width` (6 mil), in a library or a schematic's cache, as library parity
    /// takes it.  A shape with no `stroke` at all has width 0 and type
    /// `default`: supplied when such a shape is read, and written when a
    /// typed shape has none.
    inline constexpr double defaultShapeStrokeWidth = 0.1524;

    /// Whether `name` is a canonical standalone-library symbol name: nonempty,
    /// without `<`, `>`, `"`, `\`, `:`, tab, CR or LF.
    [[nodiscard]] bool isCanonicalSymbolName(std::string_view name) noexcept;

    namespace symbolLibrary {

        /// The content of a SymbolLibrary: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The format version the library was read from (informational:
            /// writing always declares symbolLibrary::versions::current).
            std::int64_t version = symbolLibrary::versions::current;
            /// Written as Generator::currentLibQiCad when unset.
            std::optional<Generator> generator;
            /// Symbols in file order (a parent precedes every symbol extending it).
            /// Names must be unique.
            std::vector<symbolLibrary::Entry> symbols;
            /// Members kept only for older files: read and written back as the
            /// format requires, but not to be created by new code.  The leading
            /// underscore marks them as legacy.
            symbolLibrary::Legacy _legacy;
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace symbolLibrary

    /// A `.kicad_sym` document.
    class SymbolLibrary : public Document<SymbolLibrary, symbolLibrary::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit SymbolLibrary(symbolLibrary::Content content) : Document(std::move(content)) {}

        /// A new, empty library at the current format version.
        SymbolLibrary();

        /// Copying is explicit (`SymbolLibrary copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit SymbolLibrary(const SymbolLibrary&) = default;
        SymbolLibrary(SymbolLibrary&&) noexcept = default;
        SymbolLibrary& operator=(const SymbolLibrary&) = delete;
        SymbolLibrary& operator=(SymbolLibrary&&) noexcept = default;
        ~SymbolLibrary() = default;

        /// The format version the library was read from (informational:
        /// writing always declares symbolLibrary::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// Written as Generator::currentLibQiCad when unset.
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        [[nodiscard]] const std::vector<symbolLibrary::Entry>& symbols() const noexcept { return content().symbols; }

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const Symbol* find(std::string_view name) const;

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const symbolLibrary::Legacy& _legacy() const noexcept { return content()._legacy; }

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        /// The identifier of each element of `symbols`, by index.
        [[nodiscard]] const std::vector<ItemId>& symbolIds() const { return idsOf(&symbolLibrary::Content::symbols); }

        [[nodiscard]] std::optional<std::size_t> indexOfSymbol(ItemId id) const { return indexIn(&symbolLibrary::Content::symbols, id); }

        [[nodiscard]] const symbolLibrary::Entry* findSymbol(ItemId id) const { return findIn(&symbolLibrary::Content::symbols, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&symbolLibrary::Content::leadingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&symbolLibrary::Content::leadingComments, id); }

        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&symbolLibrary::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&symbolLibrary::Content::trailingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&symbolLibrary::Content::trailingComments, id); }

        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&symbolLibrary::Content::trailingComments, id); }

        // --- reading and writing --------------------------------------------------
        //
        // Versions up to symbolLibrary::versions::current are read and older ones
        // converted.  A newer version fails strictly and is read with a
        // diagnostic in lenient mode.  Writing always declares symbolLibrary::versions::current.

        [[nodiscard]] static Result<SymbolLibrary> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<SymbolLibrary>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_sym".
        [[nodiscard]] static Result<SymbolLibrary> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<SymbolLibrary>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_sym".  An existing
        /// file declaring a newer format version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this SymbolLibrary.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        /// A member's document as SymbolLibraryDirectory::write writes it.  As
        /// SymbolLibrary::serialize, except that a derived symbol's parent need not
        /// be in the member: check the whole library with
        /// SymbolLibraryDirectory::validate.
        [[nodiscard]] Result<std::string> serializeAsMember(const WriteOptions& options = {}) const;

        /// A packed library split into members, one per symbol, named with
        /// symbolLibraryMemberFileName.  Comments and kept material between
        /// symbols go with the symbol that follows them (after the last symbol, with
        /// that one), comments outside the root with the first and last members, and
        /// the version with every member.  Refused, with
        /// ErrorCode::DuplicateEntry, when two symbols map to the same file name,
        /// and with ErrorCode::ConversionRefused when the library holds kept
        /// material but no symbol to store it with.
        [[nodiscard]] Result<SymbolLibraryDirectory> unpack() const;

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;
    };

    /// Changes a SymbolLibrary within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<SymbolLibrary> : public detail::MutableBase<SymbolLibrary> {
    public:
        using MutableBase::MutableBase;

        void setVersion(std::int64_t value) { set(&symbolLibrary::Content::version, std::move(value)); }

        void setGenerator(std::optional<Generator> value) { set(&symbolLibrary::Content::generator, std::move(value)); }

        void setSymbols(std::vector<symbolLibrary::Entry> value) { set(&symbolLibrary::Content::symbols, std::move(value)); }

        void _setLegacy(symbolLibrary::Legacy value) { set(&symbolLibrary::Content::_legacy, std::move(value)); }

        void setLeadingComments(std::vector<Comment> value) { set(&symbolLibrary::Content::leadingComments, std::move(value)); }

        void setTrailingComments(std::vector<Comment> value) { set(&symbolLibrary::Content::trailingComments, std::move(value)); }

        /// Append to `symbols`, returning the new element's identifier.
        ItemId addSymbol(symbolLibrary::Entry value) { return add(&symbolLibrary::Content::symbols, std::move(value)); }

        /// Insert into `symbols` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertSymbol(std::size_t index, symbolLibrary::Entry value) {
            return insert(&symbolLibrary::Content::symbols, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeSymbol(ItemId id) { return remove(&symbolLibrary::Content::symbols, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceSymbol(ItemId id, symbolLibrary::Entry value) {
            return replace(&symbolLibrary::Content::symbols, id, std::move(value));
        }

        /// Append to `leadingComments`, returning the new element's identifier.
        ItemId addLeadingComment(Comment value) { return add(&symbolLibrary::Content::leadingComments, std::move(value)); }

        /// Insert into `leadingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLeadingComment(std::size_t index, Comment value) {
            return insert(&symbolLibrary::Content::leadingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&symbolLibrary::Content::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) {
            return replace(&symbolLibrary::Content::leadingComments, id, std::move(value));
        }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&symbolLibrary::Content::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&symbolLibrary::Content::trailingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&symbolLibrary::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&symbolLibrary::Content::trailingComments, id, std::move(value));
        }
    };

    using SymbolLibraryPtr = std::shared_ptr<SymbolLibrary>;

}  // namespace qicad
