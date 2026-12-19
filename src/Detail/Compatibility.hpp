/// @file
/// Internal: converting documents for older KiCad releases, and settings from
/// older schemas, as `docs/KiCad File-Format Conventions.md` describes.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/SExpression.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Json.hpp"

namespace qicad {
    class Board;
    class CustomRules;
}  // namespace qicad

namespace qicad::detail {

    /// Refuses into `out` the forms of `root`, encoded from a document declaring
    /// `source`, that were kept as they were read because this library does not
    /// know them: if `source` is newer than `target`, it cannot be known that the
    /// release reading `target` has them.
    void refuseKeptForms(const sexpr::List& root, std::int64_t source, std::int64_t target, Compatibility& out);

    /// Leaves out of `root` the forms refuseKeptForms() refuses, so that the
    /// release reading `target` is not given forms it may not parse.
    void leaveOutKeptForms(sexpr::List& root, std::int64_t source, std::int64_t target);

    /// `rules` without the rules KiCad `release` cannot load: those whose
    /// compatibility() is refused.  A rule it cannot compile can leave a board
    /// with none of the file's rules (conventions, "Custom rules in KiCad 10"),
    /// so a write for the release that the caller lets through whatever the
    /// findings loses those rules alone.
    CustomRules loadableRules(const CustomRules& rules, KiCadRelease release);

    /// Converts the settings of a project or local state in an older schema to the
    /// newest one, each versioned group from its own version.  Entries that are to
    /// be kept but could not be converted are reported in `kept`.  Fails if a
    /// version is missing or not one there is a conversion from, or if a setting
    /// has moved to another file.
    Result<void> upgradeProject(Json& document, std::vector<Error>& kept);
    Result<void> upgradeLocalState(Json& document);

    /// What KiCad 10 makes of the design-rule expression `expression` (a
    /// condition or an assertion), which messages call `place`.
    /// `zoneFreeReceiver` says the expression's dedicated consumer binds only
    /// non-zone items (conventions, "Receiver domains of the dedicated
    /// checks"), so an area test in it cannot receive a zone receiver.  `board`,
    /// when given, is the design the rules belong to: an area call's selector is
    /// matched against its zones and rule areas (conventions, "Custom rules in
    /// KiCad 10").
    void checkRuleExpression(std::string_view expression, const std::string& place, bool zoneFreeReceiver, const Board* board, Compatibility& out);

    /// Records one unverified entry per member path this library does not
    /// interpret: opaque retention preserves their encoding, but does not
    /// establish their effect in either release (conventions, "Settings conversion
    /// to KiCad 10").
    void recordUnknownMembers(const std::vector<std::string>& paths, Compatibility& out);

    /// Records that a kept record at `path` — a job or output this library
    /// could not make sense of, kept whole — is unverified: what the release
    /// makes of it is not established.  `kind` names the record ("job" or
    /// "output").
    void recordKeptRecord(const std::string& path, const char* kind, Compatibility& out);

    /// Converts a project or local state in the newest schema to `release`'s.
    void downgradeProject(Json& document, KiCadRelease release, Compatibility& out);
    void downgradeLocalState(Json& document, KiCadRelease release, Compatibility& out);

    /// The entry for a project or local state whose root schema version is
    /// missing or 0: KiCad 10 can open it, running no numbered migration, but
    /// whether every setting is applied is not established (conventions,
    /// "Project and local-state migration").  Checked against the model before
    /// a document is built, which would relabel a missing version; none when
    /// the version is a usable one.
    std::optional<Error> unverifiedRootVersion(const std::optional<Metadata>& metadata);

}  // namespace qicad::detail
