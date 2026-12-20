/// @file
/// Choosing a board's items by their type, fields and attributes, and changing
/// those: the language of board items (itemLanguage()), of the expression
/// language of QiCad/Modification.hpp, which Board::modifyItems() takes, as a
/// predicate and in a transform, what it reads (ItemUse, and FootprintUse for
/// placed footprints), and the text forms `qicad modifyItems` reads.  The
/// conventions of Board.hpp apply.
///
/// Every item has `@type` (text, which cannot be set), the name of its
/// alternative of ItemType: `FootprintInstance`, `Graphic`, `Text`, `TextBox`,
/// `Table`, `Image`, `Dimension`, `Target`, `Generated`, `Segment`,
/// `TrackArc`, `Via`, `Zone`, `Group`, `ReferencePoint`, `Barcode`,
/// `Constraint`, `Grid`, `DrillChart`, `DrillMap`, `StackupTable`, `Comment` or
/// `Unrecognized`; or for a footprint's field or text, an item of its own
/// (below), `FootprintField` or `FootprintText`.  Each type has attributes of
/// its own (itemLanguage(ItemType)); an item reads one its type lacks as null,
/// a predicate that cannot be worked out on it for that is false for it, and
/// a transform cannot set it (see modification::Subject::language()).
///
/// Placed footprints have the fields and attributes of
/// Board/FootprintModification.hpp, and are read and changed as that says.
/// Other items have no fields: `$(FIELD)` reads the empty string, and
/// `FIELD = VALUE` fails.
///
/// Each drawn field of a placed footprint (not `ki_fp_filters`), and each of
/// its text items, is also an item of its own, after the footprint, in its
/// order (FootprintChildUse), so that it can be shown, hidden and moved:
///
///     @type == 'FootprintField' && @name == 'Value' && @owner.$(Reference) ~~ 'R.*'
///     [@hidden = true]
///
/// Legacy `reference` and `value` text are fields named `Reference` and
/// `Value`.  It has no fields; `@owner` is its footprint, whose fields and
/// attributes are read after a `.` (`@owner.$(Reference)`,
/// `@owner.@positionX`; see QiCad/Modification.hpp).  It is changed in its
/// footprint as that is changed: a field found by its name, text by its UUID
/// or else its place.
///
/// The attributes of each type (our own names; `docs/modify-items-design.md`
/// lists them).  Numbers are millimetres, y down, and degrees; enumerations are
/// words, as below.  Every item that has them has `@uuid` (text, '' for none,
/// which cannot be set) and `@locked` (true or false); and every item on one
/// layer `@layer` (text, the layer's name).
///
///  * Graphic: as a schematic graphic's (Schematic/ItemModification.hpp),
///    without colours: `@shape` (`line`, `rectangle`, `circle`, `arc`,
///    `polygon`, `bezier`, `ellipse` or `ellipseArc`), `@startX` to `@angle`,
///    `@lineWidth`, `@lineStyle`, and for rectangles, circles and polygons
///    `@fillStyle` (`solid`, `none`, `hatch`, `reverseHatch` or
///    `crossHatch`); and `@net` (text, null for none; set to null, none) and
///    `@netClass` (text, which cannot be set: the net's class in the
///    project's net settings, null with none or no project).
///  * Text: `@positionX`, `@positionY` and `@orientation`; `@text`,
///    `@fontFace`, `@fontSize`, `@autoThickness`, `@thickness`, `@italic`,
///    `@bold`, `@horizontalJustification` and `@verticalJustification`, as
///    schematic text has them; `@mirrored` and `@knockout` (true or false).
///  * TextBox: the text's, but its position; its box, `@startX` to `@height`
///    (set, a box with no corner points keeps its start, and one with them
///    cannot be resized); `@lineWidth`, `@lineStyle`, `@border` and
///    `@knockout`.
///  * Table, DrillChart and StackupTable: the box of their cells (set, `@startX`,
///    `@startY`, `@centreX` and `@centreY` move them; the others cannot be);
///    their border's `@lineWidth` and `@lineStyle`; `@rowCount` and
///    `@columnCount`, which cannot be set.
///  * Image: its box, as a table's; `@scale`; `@orientation`, in degrees, and
///    `@opacity`, from 0 to 1 (KiCad 11's).
///  * Dimension: `@dimensionType` (`aligned`, `orthogonal`, `leader`,
///    `center` or `radial`, which cannot be set); `@startX`, `@startY`,
///    `@endX` and `@endY`, its first two points; `@length`, between them
///    (which cannot be set); `@height` (null for none); `@lineWidth`;
///    `@prefix`, `@suffix` and `@overrideValue` (text, null for none) and
///    `@precision` (a whole number, null for the default).
///  * Target: `@positionX` and `@positionY`; `@shape` (`plus` or `x`);
///    `@size` and `@lineWidth` (null for the default).
///  * Generated: `@generatorType` (text, which cannot be set) and `@name`
///    (null for none); the box around its members, as a table's (set, the
///    members move).
///  * Segment: `@net` and `@netClass`, as a graphic's; `@startX`, `@startY`,
///    `@endX` and `@endY`; `@length` (set, keeping its start and direction);
///    `@lineWidth`, its width (null for the default).
///  * TrackArc: as a segment, and `@centreX`, `@centreY`, `@radius` and
///    `@angle` as a graphic arc's; its length cannot be set.
///  * Via: `@net` and `@netClass`; `@positionX` and `@positionY`;
///    `@diameter` and `@drill` (null for the default); `@viaType`
///    (`through`, `blind`, `buried` or `micro`); `@startLayer` and
///    `@endLayer` (null for those of a through via); `@free` (true or
///    false).
///  * Zone: `@net` and `@netClass`; `@name`; `@layers` (an array of text);
///    `@priority` (a whole number, null for none); `@clearance` and
///    `@minThickness` (null for none); `@padConnection` (`thermal`, `solid`,
///    `none` or `throughHoleThermal`); `@thermalGap` and
///    `@thermalBridgeWidth` (null for none); `@keepout` (true or false,
///    which cannot be set); the box of its outline (set, `@startX`,
///    `@startY`, `@centreX` and `@centreY` move it, its fill left to be
///    refilled; the others cannot be).
///  * Group: `@name`; the box around its members, as a generated item's.
///  * ReferencePoint: `@positionX`, `@positionY` and `@size` (null for the
///    default).
///  * Barcode: `@text` (null for none); `@barcodeType` (`code39`, `code128`,
///    `dataMatrix`, `qr` or `microQr`); `@positionX`, `@positionY` and
///    `@orientation`; `@width` and `@height`, its size; `@knockout`.
///  * Constraint: `@constraintType` (its type's name, in camelCase, which
///    cannot be set); `@value` (null for none); `@driving` (true or false).
///  * Grid: `@gridKind` (`cartesian` or `polar`, which cannot be set);
///    `@positionX`, `@positionY`; `@spacingX` and `@spacingY` (null for
///    none); `@angle`; `@priority` (null for none).
///  * DrillMap: `@positionX`, `@positionY` and `@size`.
///  * Comment and Unrecognized: `@type` alone.
///  * FootprintField and FootprintText: `@name` (a field's: text, which
///    cannot be set); `@text` (a field's, its value, which cannot be set:
///    set the footprint's field); `@uuid` and `@locked`; `@hidden` (true or
///    false); `@layer`; `@positionX`, `@positionY` and `@orientation`, in
///    the footprint's own frame, as stored; the text's `@fontFace` to
///    `@verticalJustification`, as schematic text has them; `@mirrored`,
///    `@knockout`; and `@keepUpright` (true or false, `(unlocked ...)`
///    reversed).
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"

namespace qicad {

    class Board;
    struct Environment;
    class Project;

}  // namespace qicad

namespace qicad::board {

    /// The name `@type` gives items of `type`: `FootprintInstance`,
    /// `Graphic`, ...
    [[nodiscard]] std::string_view itemTypeName(ItemType type);

    /// The language of every item of a board: those of every type
    /// (itemLanguage(ItemType)), merged (modification::merged()).
    [[nodiscard]] const modification::Language& itemLanguage();

    /// The language of items of `type`: `@type` and the attributes the top of
    /// this file lists, with the functions and fields of placed footprints
    /// for FootprintInstance (Board/FootprintModification.hpp).
    [[nodiscard]] const modification::Language& itemLanguage(ItemType type);

    /// @name What is read
    /// @{

    /// An item of a board other than a placed footprint (which FootprintUse
    /// reads): what predicates and expressions read.
    struct ItemUse : modification::Subject {
        ItemUse() = default;

        /// `theItem` as a subject, with what its attributes may be taken from; each may be null.
        explicit ItemUse(const Item& theItem, const Environment* theEnvironment = nullptr, const Project* theProject = nullptr)
            : item(&theItem), environment(theEnvironment), project(theProject) {}

        const Item* item = nullptr;  ///< The item looked at.
        /// What gives the fonts and images its boxes are measured with.  Null
        /// for none, when they are measured without.
        const Environment* environment = nullptr;
        /// The project whose net settings `@netClass` reads; null for none,
        /// when it reads as null.
        const Project* project = nullptr;
        /// The board the item is on, among whose items a group's members are
        /// found.  Null for none, when a group has no box.
        const Board* board = nullptr;

        /// The empty string: such items have no fields.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute`; null for one its type lacks.
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;

        /// The language of its type (itemLanguage(ItemType), narrowed to a
        /// graphic's shape).
        [[nodiscard]] const modification::Language* language() const override;
    };

    /// What `@type` calls `child`, a child of a placed footprint, when it is
    /// an item of its own: `FootprintField` for a drawn property, or text
    /// whose role is `reference` or `value`; `FootprintText` for other text.
    /// None for any other child.
    [[nodiscard]] std::optional<std::string_view> footprintChildTypeName(const FootprintItem& child);

    /// The text members of `child`, a footprint's field or text
    /// (footprintChildTypeName()).
    [[nodiscard]] const TextAttributes& attributesOfChild(const FootprintItem& child);

    /// The languages of a placed footprint's fields (`FootprintField`), and
    /// of its other text (`FootprintText`): `@type`, the attributes the top
    /// of this file lists, and the object `@owner`, the footprint.
    [[nodiscard]] const modification::Language& fieldLanguage();
    /// The attributes and functions an expression may use of a footprint's text.
    [[nodiscard]] const modification::Language& footprintTextLanguage();

    /// A field or text of a placed footprint, an item of its own
    /// (footprintChildTypeName()): what predicates and expressions read.
    struct FootprintChildUse : modification::Subject {
        FootprintChildUse() = default;

        /// The item `theChild` of `theFootprint` as a subject, with the subject and board it belongs to; each
        /// may be null.
        FootprintChildUse(const FootprintInstanceItem& theFootprint, std::size_t theChild, const modification::Subject* theOwner = nullptr,
                          const Board* theBoard = nullptr)
            : footprint(&theFootprint), child(theChild), owner(theOwner), board(theBoard) {}

        const FootprintInstanceItem* footprint = nullptr;  ///< The footprint holding it.
        /// Its index among the footprint's children.
        std::size_t child = 0;
        /// What `@owner` gives: a FootprintUse of the footprint, in its
        /// scope.  Null for none, when what is read of it is null.
        const modification::Subject* owner = nullptr;
        /// The board the footprint is on, whose layers `@layer` is one of.
        /// Null for none, when any name is taken.
        const Board* board = nullptr;

        /// The empty string: it has no fields (its footprint's are `@owner`'s).
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute`; null for one its type lacks.
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;

        /// `owner` for `@owner`.
        [[nodiscard]] const modification::Subject* object(std::string_view name) const override;

        /// fieldLanguage() or footprintTextLanguage().
        [[nodiscard]] const modification::Language* language() const override;

        /// The item looked at.
        [[nodiscard]] const FootprintItem& item() const;
    };

    /// Reads a predicate's text form in the language of every board item, as
    /// modification::parsePredicate() does.
    [[nodiscard]] Result<modification::Predicate> parseItemPredicate(std::string_view text);

    /// Reads a transform's text form in the language of every board item, as
    /// modification::parseTransform() does.
    [[nodiscard]] Result<modification::Transform> parseItemTransform(std::string_view text);
    /// @}

    /// @name Across a board
    /// @{

    /// A field or attribute that Board::modifyItems() changed.
    struct ItemChange {
        /// The item's type, as `@type` names it.
        std::string type;
        /// The item's UUID, if it has one.
        std::optional<Uuid> uuid;
        /// What the item is called: a footprint's reference before the
        /// change, a text's text, a zone's, group's or generated item's name,
        /// a track's or via's net; else empty.
        std::string name;
        /// A field's name, or an attribute's with its `@` (`@footprint`).
        std::string field;
        /// As text (true or false as `true` or `false`, numbers as `string`
        /// writes them, arrays as written); none for a field the item had
        /// not, or has no more, and for null.
        std::optional<std::string> before;
        std::optional<std::string> after;  ///< What it is after the change, as `before`.

        friend bool operator==(const ItemChange&, const ItemChange&) = default;
    };

    /// What Board::modifyItems() did.
    struct ItemModificationReport {
        /// How many items passed the predicate.
        std::size_t matched = 0;
        /// How many of those changed.
        std::size_t changed = 0;
        /// Each field and attribute changed: item by item, in board order;
        /// each item's attributes in the order its type lists them, then a
        /// footprint's fields in its order (those removed, then those added,
        /// after).  A group's members, moved with it, are not listed.
        std::vector<ItemChange> changes;
        /// Such as pads with nets a replacement has no counterpart for, design
        /// rule exclusions naming children a replacement does not keep, and
        /// references made the same as another footprint's.
        std::vector<Error> warnings;
    };
    /// @}

}  // namespace qicad::board
