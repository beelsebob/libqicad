/// @file
/// Common vocabulary types shared by every KiCad file format handled by
/// qicad: errors, validation modes, read/write options and small value
/// types that appear in more than one document.
#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace qicad {

    /// Identifies one element of one of a document's lists while the document
    /// is in memory.  It stays with the element through other changes, undo and
    /// redo, and copies of the document; it is not written, and a document read
    /// again numbers its elements afresh.  An element that is a qicad::Item also
    /// holds its identifier (Item::id).  Identifiers are unique within their
    /// list, and are given in order: a list's elements are numbered from 1 when
    /// it is first used, and each element added later takes the next number.
    struct ItemId {
        std::uint64_t value = 0;  ///< The number itself; 0 for none.

        friend auto operator<=>(const ItemId&, const ItemId&) = default;
    };

    /// A side of the board.
    enum class BoardSide {
        Front = 0,  ///< The front, or top.
        Back = 1,   ///< The back, or bottom.
    };

    /// JSON value type used for preserved (unknown or uninterpreted) data.
    using Json = nlohmann::json;  // defined by KiCad/Json.hpp

    /// JSON whose objects keep their member order, for the few documents in which
    /// this library keeps that order.
    using OrderedJson = nlohmann::ordered_json;

    namespace detail {
        /// Selects a document's private constructor that leaves every member at
        /// its declared default (the starting point for reading).
        struct Blank {
            explicit Blank() = default;
        };
        struct DocumentAccess;
    }  // namespace detail

    /// Category of a failure.  The accompanying Error::message carries the
    /// location (a JSON Pointer where applicable) and a human-readable detail.
    enum class ErrorCode {
        IoError,               ///< A file could not be opened, read, written or renamed.
        InvalidJson,           ///< The text is not syntactically valid JSON.
        InvalidSyntax,         ///< The text is not syntactically valid (S-expression documents).
        DuplicateKey,          ///< A JSON object contains the same member name more than once.
        TypeMismatch,          ///< A value does not have the JSON type the format requires.
        MissingRequiredField,  ///< A member the format requires is absent.
        OutOfRange,            ///< A number lies outside its permitted range, or is not finite.
        InvalidValue,          ///< A value has the right type but is not permitted (bad enum string, malformed UUID, ...).
        InvalidDimensions,     ///< An array does not have the required number of elements.
        DuplicateEntry,        ///< Two entries that must be unique share an identity.
        UnsupportedVersion,    ///< A schema version is newer than this library understands.
        ConversionRefused,     ///< Old-format data cannot be converted faithfully to the current format.
        InvalidEncoding,       ///< A string or member name is not valid UTF-8.
        InvalidFileName,       ///< A path does not carry the extension the file type requires.
        InvalidArgument,       ///< An option or argument passed to the library is not valid.
        FontNotFound,          ///< No font with the requested face name could be found.
        RenderingFailed,       ///< Text could not be laid out in a font (a missing glyph, an unreadable font, ...).
        DocumentChanged,       ///< A document changed while work derived from it was in progress, so the work was abandoned.
        NetworkError,          ///< A file could not be downloaded, or a repository cloned.
        InvalidArchive,        ///< An archive or compressed file could not be unpacked.
        NotALibrary,           ///< What was to be installed as a library holds none that can be read.
    };

    /// Stable, human-readable name of an error code (e.g. "TypeMismatch").
    [[nodiscard]] std::string_view to_string(ErrorCode code) noexcept;

    /// An error: what kind of problem occurred and a detailed description.
    struct Error {
        ErrorCode code{};     ///< What kind of problem it is.
        std::string message;  ///< What went wrong, for a person to read.

        friend bool operator==(const Error&, const Error&) = default;
    };

    /// Result of a fallible operation.  Every fallible function of this library
    /// returns one.  Of the documents' `parse` and `read` overloads, those
    /// without ReadOptions are strict; those with them also return the
    /// diagnostics collected in lenient mode (ReadResult).
    template <class T>
    using Result = std::expected<T, Error>;

    /// A release of KiCad whose formats, older than the newest this library
    /// writes, a document can be written in.
    enum class KiCadRelease {
        V10 = 10,  ///< KiCad 10.
    };

    /// How strictly a document is checked.
    enum class Validation {
        /// Any invalid value fails the whole operation with an Error.
        Strict,
        /// Invalid values are skipped and reported as diagnostics.  When reading,
        /// an invalid object member is moved verbatim into the enclosing object's
        /// `extra` so that it is preserved on write; an invalid array element or
        /// map entry is dropped.  Structural failures (unreadable file, malformed
        /// JSON, a root that is not an object) still fail.
        Lenient,
    };

    /// How a document is read.
    struct ReadOptions {
        Validation validation = Validation::Strict;  ///< How strictly it is checked.
        /// Schematics only: the name of the project that contains the schematic.
        /// Instance data converted from legacy root stores is filed under this
        /// project name (empty when there is no project context).
        std::string projectName{};
        /// Custom design rules only: the text variables of the board and project,
        /// including the resolver's built-in names (PROJECTNAME, CURRENT_DATE,
        /// VCSHASH, VARIANTNAME, ...) the caller wants available.  When given,
        /// every `${NAME}` on every line (except the `${Class:name}` selector) is
        /// replaced once, case-sensitively, before the file is parsed, as KiCad
        /// does; an unresolved one is an error unless it is on a comment line.
        /// When absent, a rule that uses a text variable is kept as written and
        /// not validated.
        std::optional<std::map<std::string, std::string>> textVariables{};
        /// Projects and local state only: convert settings in an older schema to the
        /// newest one, each versioned group of them from its own version, which
        /// is then the newest too.  Without it they are read as they are, and
        /// writing them leaves them so.  Reading fails if a version is missing or
        /// too old for the conversion to be documented, or if a setting has since
        /// moved to the board, which has to be given it first.  Design- and
        /// electrical-rule exclusions that are not understood are kept as they are,
        /// and reported in the diagnostics, strict or not.
        bool upgradeSettings = false;
    };

    /// How a document is written.
    struct WriteOptions {
        /// Strict: the serialized document is re-validated and any invalid value
        /// (including invalid values preserved in `extra`) fails the write.
        /// Lenient: only problems that make the output unrepresentable fail
        /// (non-finite numbers, invalid UTF-8, duplicate keys, bad options).
        Validation validation = Validation::Strict;
        /// The root schema version is always written as the current version.  If
        /// the in-memory document (or the file about to be overwritten) carries a
        /// newer version than this library supports, writing fails unless this
        /// flag explicitly permits the downgrade.  Every format applies the same
        /// rule to the existing file: only a version it declares readably is
        /// protected, so a file that cannot be read, or that declares no usable
        /// version, is replaced.
        bool allowVersionDowngrade = false;
        /// Write the newest formats this release of KiCad reads, instead of the
        /// newest of all (see formatVersions()), whatever is newer in the document
        /// or file being converted or, if the release has nothing for it, refused:
        /// the document's compatibility() says what and why.  This permits the
        /// older version, so needs no `allowVersionDowngrade`.  With
        /// Validation::Lenient, what is not known to be understood is written.
        /// Serializing does not enforce the findings: `refusal()` is the check
        /// to compose with it, and its `force` is the caller's decision to
        /// write whatever the findings are.  What the release cannot read (a
        /// form it has no place for, a design rule it cannot compile) is left
        /// out, so that it can open what is written; the rest is written as it
        /// is.
        std::optional<KiCadRelease> release{};
        /// Write the root schema version as this library's current version even
        /// when the document declares an older one, and a project's versioned
        /// setting groups theirs: an explicit format upgrade, for a document
        /// whose ordinary write would retain the older version (a project file
        /// and a local-state file; every other format's writer already declares
        /// the current version).  An upgrade never replaces a newer version:
        /// that is the downgrade allowVersionDowngrade permits.
        bool upgradeVersions = false;
        /// JSON indentation in spaces (0..16), or -1 for compact output.
        int indent = 2;
        /// Writing over an existing file is version-control friendly by default:
        /// the file keeps its layout (newline convention, indentation, final
        /// newline, comments, member and child order, the spelling of unchanged
        /// values), and only what changed is rewritten.  Set this for an explicit
        /// reformat: the canonical text (with `indent`) is written instead.  A
        /// new file, and every serialize_* result, is always canonical.
        bool normalize = false;
        /// Local-state (.kicad_prl) only: omit the `git` object, which may hold
        /// sensitive local configuration.
        bool omitGitSettings = false;
        /// Database libraries (.kicad_dbl) only: omit `source.password`, which is
        /// sensitive, even when the descriptor holds one.
        bool omitDatabasePassword = false;
        /// Footprint-library files (.kicad_mod) only: also write the members of a
        /// footprint that belong to a particular copy of it on a board (net,
        /// pin-function and pin-type assignments, UUIDs not referenced by a group,
        /// and a `library:` prefix on its name).  By default they are omitted, as
        /// in KiCad's standard library serialization.  The placement itself is
        /// not part of a footprint (see board::FootprintInstance).
        bool keepBoardInstanceData = false;
        /// Boards and footprints only: how far, in millimetres, a zone's
        /// cached fill may stray from its curves when written as the straight
        /// lines the file holds (see geo::BRep::flattened()).  Pass the
        /// project's `rules.max_error`; it is kept within that setting's
        /// accepted range of 0.001 to 1, and its default is the setting's.
        double maxError = 0.005;
    };

    /// A successfully read document together with the diagnostics collected in
    /// lenient mode (always empty in strict mode).
    template <class T>
    struct ReadResult {
        T value;                         ///< The document read.
        std::vector<Error> diagnostics;  ///< What was read past, or could not be done.
    };

    /// Any number of strings, in order.
    using StringList = std::vector<std::string>;
    /// Strings by name, in order of name.
    using StringMap = std::map<std::string, std::string>;

    /// Whether `id` is a canonical UUID: 36 characters, lower-case hexadecimal
    /// digits in 8-4-4-4-12 groups separated by hyphens.
    [[nodiscard]] bool isCanonicalUuid(std::string_view id) noexcept;

    /// A UUID as a file spells it.  The text is opaque: readers keep a
    /// non-canonical spelling unless a format requires a canonical one, and ids
    /// are compared byte for byte, so a writer that requires one refuses the id
    /// rather than re-spelling it.
    class Uuid {
    public:
        Uuid() = default;

        /// The UUID that `text` is, whatever it is.
        explicit Uuid(std::string text) noexcept : _text(std::move(text)) {}

        /// The text exactly as read or given.
        [[nodiscard]] const std::string& str() const noexcept { return _text; }

        /// Whether it is none: no text at all.
        [[nodiscard]] bool empty() const noexcept { return _text.empty(); }

        /// Whether the text is canonical (isCanonicalUuid).
        [[nodiscard]] bool isCanonical() const noexcept { return isCanonicalUuid(_text); }

        friend bool operator==(const Uuid&, const Uuid&) = default;
        friend auto operator<=>(const Uuid&, const Uuid&) = default;

    private:
        std::string _text;
    };

    /// Any number of UUIDs, in order.
    using UuidList = std::vector<Uuid>;

    /// A new random (version 4) UUID in canonical 8-4-4-4-12 form.
    [[nodiscard]] Uuid newUuid();

    /// The name-based (version 5, SHA-1) UUID of `name`, its bytes as they
    /// are, in the namespace `space`, in canonical form (RFC 9562).  None
    /// when `space` is not 32 hexadecimal digits, with or without hyphens.
    [[nodiscard]] std::optional<Uuid> nameBasedUuid(const Uuid& space, std::string_view name);

    /// Rule severity used by ERC and DRC configuration.
    enum class Severity {
        Ignore,   ///< "ignore"
        Warning,  ///< "warning"
        Error,    ///< "error"
    };

    /// The text given beside each severity above: `"error"` and so on.
    [[nodiscard]] std::string_view to_string(Severity severity) noexcept;

    /// The program that produced an S-expression document: `(generator NAME)`
    /// and, in formats that have it, `(generator_version VERSION)`.
    struct Generator {
        std::string name;                    ///< The program's name.
        std::optional<std::string> version;  ///< The program's version.

        /// This library, "qicad" with its version: what a new document names,
        /// and what a writer that must identify itself writes.
        static const Generator currentLibQiCad;

        friend bool operator==(const Generator&, const Generator&) = default;
    };

}  // namespace qicad

/// Hashes a UUID by its text.
template <>
struct std::hash<qicad::Uuid> {
    /// The hash of `id`'s text.
    std::size_t operator()(const qicad::Uuid& id) const noexcept { return std::hash<std::string>{}(id.str()); }
};
