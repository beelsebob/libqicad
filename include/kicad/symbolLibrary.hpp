// Data model of the KiCad symbol library file (`*.kicad_sym`).
//
// A library holds symbol definitions: the same `kicad::Symbol` a
// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
// conventions of schematic.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.
//
// Libraries are always written in the current format (symbolLibrary::versions::current)
// and older files are converted while they are read.  Content the current
// format cannot represent faithfully (a legacy arc without a consistent
// circle) is recorded in `SymbolLibrary::upgradeBlockers`, making
// writing fail with ErrorCode::ConversionRefused.
//
// Names are local: a qualified `Lib:Part` is read as `Part`.  Derived symbols
// keep their `extends` relationship: inherited bodies, pins and fields are
// never copied into them, and only their canonical members (`extends`,
// fields, footprint associations, pin maps and embedded resources) are
// typed; anything else in them is kept verbatim in `items`.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/symbol.hpp"
#include "kicad/symbolLibrary/entry.hpp"
#include "kicad/symbolLibrary/legacy.hpp"
#include "kicad/symbolLibrary/versions.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    class SymbolLibraryDirectory;

    /// The stroke width of a library-symbol shape that has no `stroke` (6 mil,
    /// with type `default`), in a library or a schematic's cache: supplied when
    /// such a shape is read, and written when a typed shape has none.
    inline constexpr double defaultShapeStrokeWidth = 0.1524;

    /// Whether `name` is a canonical standalone-library symbol name: nonempty,
    /// without `<`, `>`, `"`, `\`, `:`, tab, CR or LF.
    [[nodiscard]] bool isCanonicalSymbolName(std::string_view name) noexcept;

    /// A `.kicad_sym` document.
    class SymbolLibrary {
    public:
        /// A new, empty library at the current format version.
        SymbolLibrary();

        /// The format version the library was read from (informational:
        /// writing always declares symbolLibrary::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// Written as `kicad_rw` (with this library's version) when unset.
        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<std::string> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generatorVersion() const noexcept { return _generatorVersion; }

        [[nodiscard]] std::optional<std::string>& generatorVersion() noexcept { return _generatorVersion; }

        void setGeneratorVersion(std::optional<std::string> value) { _generatorVersion = std::move(value); }

        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        [[nodiscard]] const std::vector<symbolLibrary::Entry>& symbols() const noexcept { return _symbols; }

        [[nodiscard]] std::vector<symbolLibrary::Entry>& symbols() noexcept { return _symbols; }

        void setSymbols(std::vector<symbolLibrary::Entry> value) { _symbols = std::move(value); }

        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the library cannot be written; an application that has
        /// resolved them itself may clear the list.
        [[nodiscard]] const std::vector<Error>& upgradeBlockers() const noexcept { return _upgradeBlockers; }

        [[nodiscard]] std::vector<Error>& upgradeBlockers() noexcept { return _upgradeBlockers; }

        void setUpgradeBlockers(std::vector<Error> value) { _upgradeBlockers = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return _trailingComments; }

        [[nodiscard]] std::vector<Comment>& trailingComments() noexcept { return _trailingComments; }

        void setTrailingComments(std::vector<Comment> value) { _trailingComments = std::move(value); }

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const Symbol* find(std::string_view name) const;
        [[nodiscard]] Symbol* find(std::string_view name);

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const symbolLibrary::Legacy& _legacy() const noexcept { return _legacyFields; }

        [[nodiscard]] symbolLibrary::Legacy& _legacy() noexcept { return _legacyFields; }

        // --- reading and writing --------------------------------------------------
        //
        // Versions up to symbolLibrary::versions::current are read, older ones converted where
        // the specification defines a conversion (conversions it requires but does
        // not define are recorded in SymbolLibrary::upgradeBlockers, which make
        // writing fail).  A newer version fails strictly and is read with a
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

        /// A member's document as SymbolLibraryDirectory::write writes it.  As
        /// SymbolLibrary::serialize, except that a derived symbol's parent need not
        /// be in the member: check the whole library with
        /// SymbolLibraryDirectory::validate.
        [[nodiscard]] Result<std::string> serializeAsMember(const WriteOptions& options = {}) const;

        /// A packed library split into members, one per symbol, named with
        /// symbolLibraryMemberFileName.  Comments and kept material between
        /// symbols go with the symbol that follows them (after the last symbol, with
        /// that one), comments outside the root with the first and last members, and
        /// the version and upgrade blockers with every member.  Refused, with
        /// ErrorCode::DuplicateEntry, when two symbols map to the same file name,
        /// and with ErrorCode::ConversionRefused when the library holds kept
        /// material but no symbol to store it with.
        [[nodiscard]] Result<SymbolLibraryDirectory> unpack() const;

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;

    private:
        explicit SymbolLibrary(detail::Blank) {}

        std::int64_t _version = symbolLibrary::versions::current;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        std::vector<symbolLibrary::Entry> _symbols;
        std::vector<Error> _upgradeBlockers;
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;

        symbolLibrary::Legacy _legacyFields;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
