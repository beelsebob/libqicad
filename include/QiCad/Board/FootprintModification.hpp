// Choosing placed footprints by their fields and attributes, and changing
// those, or replacing the footprints from their libraries: the language of
// placed footprints (footprintLanguage()), of the expression language of
// QiCad/Modification.hpp, which Board::modifyFootprints() takes, as a
// predicate and in a transform, what it reads (FootprintUse), and the text
// forms `qicad modifyFootprints` reads.  The conventions of Board.hpp apply.
//
// A field's value is the text of the footprint's first property of that
// name, with its text variables expanded as the footprint shows them (in its
// scope on the board, Environment::shownText()); a field the footprint does
// not have reads as the empty string.  `$$(...)` and the literal comparisons
// read the text as stored.  Design variants' values are neither read nor
// changed.
//
// The language of placed footprints gives the attributes footprintAttribute()
// lists, and functions of the footprint's pads:
//
//  * `padNumbers` takes nothing, and gives the pads' numbers, each once, in
//    the order of the pads, those with none left out.
//  * `connectedNets` takes nothing, and gives the names of the nets the pads
//    are on, each once, in the order of the pads, those on none left out.
//  * `padNet`, `pinFunction` and `pinType` take a pad number, and give the
//    net, schematic pin function and electrical type of the first pad of
//    that number, '' for none.  `netClass` takes a pad number, and gives the
//    name of the net class of its pad's net, as the project's net settings
//    find it (Project::netclass()).  Each fails for a number no pad has, and
//    `netClass` with no project (FootprintUse::project).
//
// Every expression is evaluated against the footprint as it was, before
// anything is set; a transform's statements do as follows.
//
// `FIELD = VALUE` sets the field to the value, text or a number (written as
// `string` writes it), adding the field when the footprint has none by that
// name: hidden, at the footprint's origin, unrotated, on the Fab layer of its
// side, in 1 mm text 0.15 mm thick, after the others (our convention, which
// `docs/Footprint File Format.md` allows).
//
// `FIELD = null` removes the field (every property of that name).  The
// built-in `Datasheet` and `Description` are emptied instead, as a reader
// would supply them; `Reference` and `Value` may not be set to null.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"

namespace qicad {

    struct Environment;
    class Project;

}  // namespace qicad

namespace qicad::board {

    struct FootprintInstanceItem;

    /// The language of placed footprints: the attributes footprintAttribute()
    /// lists, the pad functions, `Reference` and `Value` required, and
    /// `@footprint`, `@library` and `@name` set one at a time, as each
    /// replaces the footprint.
    [[nodiscard]] const modification::Language& footprintLanguage();

    // --- what is read ----------------------------------------------------------------

    /// A placed footprint: what predicates and expressions read.
    struct FootprintUse : modification::Subject {
        FootprintUse() = default;

        explicit FootprintUse(const FootprintInstanceItem& footprint, const Environment* environment = nullptr, const Project* project = nullptr)
            : footprint(&footprint), environment(environment), project(project) {}

        const FootprintInstanceItem* footprint = nullptr;
        /// What expands its fields' text variables (Environment::shownText()):
        /// one in the footprint's scope on its board, as
        /// Board::modifyFootprints() makes.  Null for none, when values read
        /// as stored.
        const Environment* environment = nullptr;
        /// The project whose net settings `netClass` reads; null for none,
        /// when `netClass` fails.
        const Project* project = nullptr;

        /// The value of field `name`, as stored when `literal`, else expanded;
        /// empty when the footprint has no such field.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute` (see footprintAttribute()).
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;
    };

    // --- using them ------------------------------------------------------------------

    /// Attribute `attribute` (named without its `@`) of a placed footprint:
    /// its type, whether it can be set, whether to null, and whether it reads
    /// as null; none for an attribute that does not exist.
    ///
    /// The attributes of a placed footprint, which `@NAME` reads and
    /// `@NAME = VALUE` sets (our own names, of the members
    /// `docs/Footprint File Format.md` describes):
    ///
    ///  * `@footprint` (text), the library ID the footprint is of,
    ///    `LIBRARY:NAME`; `@library` and `@name` (text), its two parts.
    ///    Setting any replaces the footprint from its library, even with the
    ///    library ID it has (so `@footprint = @footprint` updates it from
    ///    there): see Board::modifyFootprints().  At most one may be set.
    ///  * `@layer` (text), its side, `F.Cu` or `B.Cu`.  Setting the other
    ///    flips it to that side, about its origin, as Mutable<Board>::
    ///    flipItems() does across the vertical line through it.
    ///  * `@positionX` and `@positionY` (numbers, millimetres, y down), where
    ///    its origin is; `@orientation` (a number, degrees), its rotation,
    ///    anticlockwise as the board is seen from the front, on either side;
    ///    `@scaleX` and `@scaleY` (numbers, not 0), its scale.  Its children
    ///    move with it.
    ///  * `@locked` and `@placed` (true or false): locked, and placed by
    ///    automatic placement.
    ///  * `@smd`, `@throughHole`, `@boardOnly`, `@excludeFromPositionFiles`,
    ///    `@excludeFromBoM`, `@excludeFromSimulation`, `@doNotPopulate`,
    ///    `@allowMissingCourtyard` and `@allowSolderMaskBridges` (true or
    ///    false), its `attr` flags, each set alone: a footprint may be both
    ///    `@smd` and `@throughHole`, and setting one does not clear the other.
    ///  * `@description` and `@keywords` (text), its library description and
    ///    keywords (`descr` and `tags`, not the `Description` field); '' when
    ///    it has none, and set to null to have none.
    ///  * `@height` (a number, millimetres), and the overrides `@clearance`,
    ///    `@solderMaskMargin`, `@solderPasteMargin` (millimetres) and
    ///    `@solderPasteMarginRatio` (a ratio, -0.1 for -10%): null when it has
    ///    none, as an unset override inherits, and set to null to have none.
    ///    0 is an override of its own.
    ///  * `@zoneConnection` (text), its zones' connection override: `none`,
    ///    `thermal`, `solid` or `throughHoleThermal` (thermal reliefs on
    ///    through-hole pads alone, solid on the rest); null when it has none,
    ///    as it inherits, and set to null to have none.
    ///  * `@componentClasses` (an array of text), its component classes as
    ///    stored, not those the project's rules add.  Set, they are stored
    ///    sorted, each once.
    ///  * `@models` (an array of text), its 3D models' paths, in order.  Set,
    ///    each model keeps its other members, models past the end of the array
    ///    are removed, and paths past the end of its models are added as
    ///    models of their own.  A `kicad-embed://NAME` path must name a file
    ///    the footprint or board embeds.
    ///  * `@uuid`, `@path`, `@sheetName` and `@sheetFile` (text), its UUID and
    ///    its link to its schematic symbol, '' for none; they cannot be set.
    [[nodiscard]] std::optional<modification::Attribute> footprintAttribute(std::string_view attribute);

    /// The value of `expression` on `use`, as modification::evaluate() gives
    /// it in the language of placed footprints.
    [[nodiscard]] Result<modification::Value> evaluate(const modification::Expression& expression, const FootprintUse& use);

    /// Whether `use` passes `predicate`, as modification::matches() finds.
    [[nodiscard]] Result<bool> matches(const modification::Predicate& predicate, const FootprintUse& use);

    /// The fields and attributes `transform` sets on `use`, as
    /// modification::assignments() gives them.
    [[nodiscard]] Result<modification::Assignments> assignments(const modification::Transform& transform, const FootprintUse& use);

    /// Reads a predicate's text form, as modification::parsePredicate() does.
    [[nodiscard]] Result<modification::Predicate> parseFootprintPredicate(std::string_view text);

    /// Reads a transform's text form, as modification::parseTransform() does.
    [[nodiscard]] Result<modification::Transform> parseFootprintTransform(std::string_view text);

    // --- across a board --------------------------------------------------------------

    /// A field or attribute that Board::modifyFootprints() changed.
    struct FootprintChange {
        /// The footprint's UUID, if it has one, and its reference before the
        /// change.
        std::optional<Uuid> uuid;
        std::string reference;
        /// A field's name, or an attribute's with its `@` (`@footprint`).
        std::string field;
        /// As text (true or false as `true` or `false`, numbers as `string`
        /// writes them, arrays as written); none for a field the footprint
        /// had not, or has no more, and for null.
        std::optional<std::string> before;
        std::optional<std::string> after;

        friend bool operator==(const FootprintChange&, const FootprintChange&) = default;
    };

    /// What Board::modifyFootprints() did.
    struct FootprintModificationReport {
        /// How many placed footprints passed the predicate.
        std::size_t matched = 0;
        /// How many of those changed.
        std::size_t changed = 0;
        /// Each field and attribute changed: footprint by footprint, in board
        /// order; each footprint's attributes in the order
        /// footprintAttribute() lists them, then its fields in its order
        /// (those removed, then those added, after).
        std::vector<FootprintChange> changes;
        /// Such as pads with nets a replacement has no counterpart for, design
        /// rule exclusions naming children a replacement does not keep, and
        /// references made the same as another footprint's.
        std::vector<Error> warnings;
    };

}  // namespace qicad::board
