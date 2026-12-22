/// @file
/// Data model of the KiCad symbol library file (`*.kicad_sym`).
///
/// A library holds symbol definitions: the same `qicad::Symbol` a
/// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
/// conventions of Schematic.hpp apply: forms with a specified layout are
/// typed, and everything else is kept in place as Unrecognized forms and
/// Comments, so a read/write cycle loses nothing.
///
/// Libraries are always written in the current format (symbolLibrary::versions::current)
/// and older files are converted while they are read.
///
/// Names are local: a qualified `Lib:Part` is read as `Part`.  Derived symbols
/// keep their `extends` relationship: inherited bodies, pins and fields are
/// never copied into them, and only their canonical members (`extends`,
/// fields, footprint associations, pin maps and embedded resources) are
/// typed; anything else in them is kept verbatim in `items`.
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
#include "QiCad/SymbolLibrary/Filter.hpp"
#include "QiCad/SymbolLibrary/Legacy.hpp"
#include "QiCad/SymbolLibrary/Versions.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    class LibraryManager;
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

        /// The index in `symbols` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfSymbol(ItemId id) const { return indexIn(&symbolLibrary::Content::symbols, id); }

        /// The element of `symbols` with this identifier, or nullptr.
        [[nodiscard]] const symbolLibrary::Entry* findSymbol(ItemId id) const { return findIn(&symbolLibrary::Content::symbols, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&symbolLibrary::Content::leadingComments); }

        /// The index in `leadingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&symbolLibrary::Content::leadingComments, id); }

        /// The element of `leadingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&symbolLibrary::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&symbolLibrary::Content::trailingComments); }

        /// The index in `trailingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&symbolLibrary::Content::trailingComments, id); }

        /// The element of `trailingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&symbolLibrary::Content::trailingComments, id); }

        /// @name Reading and writing
        ///
        /// Versions up to symbolLibrary::versions::current are read and older ones
        /// converted.  A newer version fails strictly and is read with a
        /// diagnostic in lenient mode.  Writing always declares symbolLibrary::versions::current.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<SymbolLibrary> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<SymbolLibrary>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_sym".
        [[nodiscard]] static Result<SymbolLibrary> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<SymbolLibrary>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The text write() writes.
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
        /// @}

        /// @name Filtering symbols
        ///
        /// Predicates are of symbolLibrary::filterLanguage(), the expression
        /// language of QiCad/Modification.hpp, as SymbolLibrary/Filter.hpp
        /// describes it.  Each fails as modification::compile() does for a
        /// predicate that is not one of that language, and with the symbol's
        /// `LIBRARY:NAME` and the reason when it cannot be worked out on a
        /// symbol, as modifyItems() fails on an item.
        /// @{

        /// The symbols of this library that pass `predicate`, in file order.
        /// `@library` reads `libraryName`, this library's name (which a
        /// document does not know).  A derived symbol whose parent is missing
        /// is read as it is stored.
        [[nodiscard]] Result<std::vector<const Symbol*>> filter(const modification::Predicate& predicate, std::string_view libraryName = {}) const;

        /// The symbols of every library a LibraryManager with the default search
        /// paths finds that pass `predicate`: as filterAll(predicate, LibraryManager()).
        [[nodiscard]] static Result<std::vector<symbolLibrary::FoundSymbol>> filterAll(const modification::Predicate& predicate);

        /// The symbols of every library `libraries` finds that pass
        /// `predicate`, in library order and then name order.  When the
        /// manager's LibraryManager::symbolIndexPath() holds an index of the
        /// same search paths and libraries, unchanged since it was written and
        /// not marked invalid since, the index is searched and no library
        /// read: the parts of the predicate that are simple comparisons (a
        /// field or attribute with a constant, `contains(@pinNames, ...)`,
        /// `pinName(...)`, and `&&`, `||` and `!` of those) as SQL, the rest by
        /// the predicate's own evaluation, called from the query, on what the
        /// index holds of each symbol.  Both give what reading the libraries
        /// would.  When it holds none that applies (none at all, one out of
        /// date, or one marked invalid), the index is generated there first,
        /// as generateSymbolIndex does, and then searched.  Only when the
        /// manager has no index path, or the index cannot be written, is every
        /// library read for this search alone.  Either way a library that
        /// cannot be read passes nothing.
        [[nodiscard]] static Result<std::vector<symbolLibrary::FoundSymbol>> filterAll(const modification::Predicate& predicate,
                                                                                       const LibraryManager& libraries);

        /// Where generateSymbolIndex() puts its index: `symbolIndex.sqlite` in
        /// the running application's own storage directory for the current user
        /// (LibraryManager::storageDirectory).  On macOS that is in the user's
        /// Application Support directory as the system names it, under the
        /// home directory HOME gives, which in a sandboxed application is its
        /// container's, so the sandbox lets it be written.  None when no such
        /// directory can be found.
        [[nodiscard]] static std::optional<std::filesystem::path> defaultSymbolIndexPath();

        /// Reads every library a LibraryManager with the default search paths
        /// finds and writes an index of their symbols to its
        /// LibraryManager::symbolIndexPath(): as generateSymbolIndex(LibraryManager()).
        [[nodiscard]] static Result<std::filesystem::path> generateSymbolIndex();

        /// Reads every library `libraries` finds, and their symbols, and writes
        /// an SQLite index of them, for filterAll, to the manager's
        /// LibraryManager::symbolIndexPath(), creating the directories it is in.
        /// The index records the search paths and each library's modification
        /// time and size, so that filterAll can tell when it no longer
        /// applies.  It replaces any index there atomically.  Returns where it
        /// was written.  Fails with ErrorCode::InvalidArgument when the manager
        /// has no index path, and ErrorCode::IoError when it cannot be written.
        [[nodiscard]] static Result<std::filesystem::path> generateSymbolIndex(const LibraryManager& libraries);
        /// @}
    };

    /// Changes a SymbolLibrary within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<SymbolLibrary> : public detail::MutableBase<SymbolLibrary> {
    public:
        using MutableBase::MutableBase;

        /// Set symbolLibrary::Content::version.
        void setVersion(std::int64_t value) { set(&symbolLibrary::Content::version, std::move(value)); }

        /// Set symbolLibrary::Content::generator.
        void setGenerator(std::optional<Generator> value) { set(&symbolLibrary::Content::generator, std::move(value)); }

        /// Replace all of `symbols`; every element gets a new identifier.
        void setSymbols(std::vector<symbolLibrary::Entry> value) { set(&symbolLibrary::Content::symbols, std::move(value)); }

        /// Replace the members kept from older files.
        void _setLegacy(symbolLibrary::Legacy value) { set(&symbolLibrary::Content::_legacy, std::move(value)); }

        /// Replace all of `leadingComments`; every element gets a new identifier.
        void setLeadingComments(std::vector<Comment> value) { set(&symbolLibrary::Content::leadingComments, std::move(value)); }

        /// Replace all of `trailingComments`; every element gets a new identifier.
        void setTrailingComments(std::vector<Comment> value) { set(&symbolLibrary::Content::trailingComments, std::move(value)); }

        /// Append to `symbols`, returning the new element's identifier.
        ItemId addSymbol(symbolLibrary::Entry value) { return add(&symbolLibrary::Content::symbols, std::move(value)); }

        /// Insert into `symbols` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertSymbol(std::size_t index, symbolLibrary::Entry value) {
            return insert(&symbolLibrary::Content::symbols, index, std::move(value));
        }

        /// Remove the element of `symbols` with this identifier.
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

        /// Remove the element of `leadingComments` with this identifier.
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

        /// Remove the element of `trailingComments` with this identifier.
        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&symbolLibrary::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&symbolLibrary::Content::trailingComments, id, std::move(value));
        }
    };

    /// A shared SymbolLibrary.
    using SymbolLibraryPtr = std::shared_ptr<SymbolLibrary>;

}  // namespace qicad
