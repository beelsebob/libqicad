// Common vocabulary types shared by every KiCad file format handled by
// kicad_rw: errors, validation modes, read/write options and small value
// types that appear in more than one document.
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

#include <nlohmann/json.hpp>

namespace kicad {

    /// JSON value type used for preserved (unknown or uninterpreted) data.
    using Json = nlohmann::json;

    /// JSON whose objects keep their member order, for the few documents in which
    /// this library keeps that order.
    using OrderedJson = nlohmann::ordered_json;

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
    };

    /// Stable, human-readable name of an error code (e.g. "TypeMismatch").
    [[nodiscard]] std::string_view to_string(ErrorCode code) noexcept;

    /// An error: what kind of problem occurred and a detailed description.
    struct Error {
        ErrorCode code{};
        std::string message;

        friend bool operator==(const Error&, const Error&) = default;
    };

    /// Result of a fallible operation.
    template <class T>
    using Result = std::expected<T, Error>;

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

    struct ReadOptions {
        Validation validation = Validation::Strict;
        /// Schematics only: the name of the project that contains the schematic.
        /// Instance data converted from legacy root stores is filed under this
        /// project name (empty when there is no project context).
        std::string project_name{};
        /// Custom design rules only: the text variables of the board and project,
        /// including the resolver's built-in names (PROJECTNAME, CURRENT_DATE,
        /// VCSHASH, VARIANTNAME, ...) the caller wants available.  When given,
        /// every `${NAME}` on every line (except the `${Class:name}` selector) is
        /// replaced once, case-sensitively, before the file is parsed, as KiCad
        /// does; an unresolved one is an error unless it is on a comment line.
        /// When absent, a rule that uses a text variable is kept as written and
        /// not validated.
        std::optional<std::map<std::string, std::string>> text_variables{};
    };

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
        bool allow_version_downgrade = false;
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
        bool omit_git_settings = false;
        /// Database libraries (.kicad_dbl) only: omit `source.password`, which is
        /// sensitive, even when the descriptor holds one.
        bool omit_database_password = false;
        /// Footprint-library files (.kicad_mod) only: also write the members that
        /// describe a footprint placed on a board or a particular copy of it
        /// (placement transform, `placed`, schematic path and sheet data, net,
        /// pin-function and pin-type assignments, UUIDs not referenced by a group,
        /// and a `library:` prefix on its name).  By default they are omitted, as
        /// in KiCad's standard library serialization.
        bool keep_board_instance_data = false;
    };

    /// A successfully read document together with the diagnostics collected in
    /// lenient mode (always empty in strict mode).
    template <class T>
    struct ReadResult {
        T value;
        std::vector<Error> diagnostics;
    };

    using StringList = std::vector<std::string>;
    using StringMap = std::map<std::string, std::string>;

    /// A JSON scalar whose exact kind (boolean, integer or real) is preserved.
    using Scalar = std::variant<bool, std::int64_t, double>;

    /// Whether `id` is a canonical UUID: 36 characters, lower-case hexadecimal
    /// digits in 8-4-4-4-12 groups separated by hyphens.
    [[nodiscard]] bool is_canonical_uuid(std::string_view id) noexcept;

    /// A UUID as a file spells it.  The text is opaque: readers keep a
    /// non-canonical spelling unless a format requires a canonical one, and ids
    /// are compared byte for byte, so a writer that requires one refuses the id
    /// rather than re-spelling it.
    class Uuid {
    public:
        Uuid() = default;

        explicit Uuid(std::string text) noexcept : text_(std::move(text)) {}

        /// The text exactly as read or given.
        [[nodiscard]] const std::string& str() const noexcept { return text_; }

        [[nodiscard]] bool empty() const noexcept { return text_.empty(); }

        /// Whether the text is canonical (is_canonical_uuid).
        [[nodiscard]] bool is_canonical() const noexcept { return is_canonical_uuid(text_); }

        friend bool operator==(const Uuid&, const Uuid&) = default;
        friend auto operator<=>(const Uuid&, const Uuid&) = default;

    private:
        std::string text_;
    };

    using UuidList = std::vector<Uuid>;

    /// A new random (version 4) UUID in canonical 8-4-4-4-12 form.
    [[nodiscard]] Uuid new_uuid();

    /// Rule severity used by ERC and DRC configuration.
    enum class Severity {
        Ignore,   ///< "ignore"
        Warning,  ///< "warning"
        Error,    ///< "error"
    };

    [[nodiscard]] std::string_view to_string(Severity severity) noexcept;

    /// The `meta` object present at the root of a document and in versioned
    /// setting groups.
    struct Meta {
        std::optional<std::int64_t> version;
        /// Non-semantic; only meaningful in a document root.
        std::optional<std::string> filename;
        Json extra = Json::object();

        friend bool operator==(const Meta&, const Meta&) = default;
    };

    /// Current schema versions written by this library.
    namespace versions {
        inline constexpr std::int64_t project = 4;
        inline constexpr std::int64_t local_state = 7;
        inline constexpr std::int64_t net_settings = 5;
        inline constexpr std::int64_t design_settings = 3;
        inline constexpr std::int64_t erc = 1;
        inline constexpr std::int64_t tuning_profiles = 2;
        inline constexpr std::int64_t component_class_settings = 0;
    }  // namespace versions

}  // namespace kicad

template <>
struct std::hash<kicad::Uuid> {
    std::size_t operator()(const kicad::Uuid& id) const noexcept { return std::hash<std::string>{}(id.str()); }
};
