/// @file
/// Choosing a schematic's items by their type, fields and attributes, and
/// changing those: the language of schematic items (itemLanguage()), of the
/// expression language of QiCad/Modification.hpp, which
/// Schematic::modifyItems() takes, as a predicate and in a transform, what it
/// reads (ItemUse, and SymbolUse for placed symbols), and the text forms
/// `qicad modifyItems` reads.  The conventions of Schematic.hpp apply.
///
/// Every item has `@type` (text, which cannot be set), the name of its
/// alternative of ItemType: `SymbolInstance`, `Wire`, `Graphic`, `Junction`,
/// `NoConnect`, `BusEntry`, `Text`, `TextBox`, `Table`, `Image`, `RuleArea`,
/// `Sheet`, `Group`, `BusAlias`, `NetChain`, `Comment` or `Unrecognized`; or for
/// a field, an item of its own (below), `SymbolField`, `LabelField` or
/// `SheetField`.  Each
/// type has attributes of its own (itemLanguage(ItemType)); an item reads one
/// its type lacks as null, a predicate that cannot be worked out on it for
/// that is false for it, and a transform cannot set it (see
/// modification::Subject::language()).  So `@length > 10` chooses the wires
/// and shapes longer than 10 mm, and passes over the rest.
///
/// Placed symbols have the fields and attributes of
/// Schematic/SymbolModification.hpp, and are read and changed as that says.
/// Labels and sheets have fields too, their properties, read and set as a
/// symbol's are: a new one hidden, at the item's position, unrotated, in the
/// default font (1.27 mm), after the others; and set to null, removed (but a
/// sheet's `Sheetname` and `Sheetfile`, which may not be).  Other items have
/// none: `$(FIELD)` reads the empty string, and `FIELD = VALUE` fails.
///
/// Each field of a placed symbol, a label or a sheet is also an item of its
/// own, after its owner, in its order, on each use of its sheet (FieldUse), so
/// that it can be shown, hidden and moved:
///
///     @type == 'SymbolField' && @name == 'Value' && @owner.$(Reference) ~~ 'R.*'
///     [@hidden = true]
///
/// It has no fields; `@owner` is its owner, whose fields and attributes are
/// read after a `.` (`@owner.$(Reference)`, `@owner.@positionX`; see
/// QiCad/Modification.hpp).  A field is shared by every use of its sheet:
/// what each use sets of it must agree.  It is changed in its owner as that
/// is changed, found by its name.
///
///
/// The attributes of each type (our own names; `docs/modify-items-design.md`
/// lists them).  Numbers are millimetres, y down, and degrees; colours are
/// `#RRGGBBAA` text, and null for the default; enumerations are words, as
/// below.
///
///  * Wire (wires and buses): `@bus` (true or false, which cannot be set);
///    `@net` and `@netClass` (text, which cannot be set: its net on the use,
///    and that net's class, as Schematic::connectivity() finds them; null on
///    none); `@startX`, `@startY`, `@endX` and `@endY`, its first and last
///    points; `@length`, along its points (set, on a wire of two points,
///    keeping its start and direction); `@lineWidth`, `@wireStyle` and
///    `@color`, its stroke.
///  * Graphic: `@shape` (`line`, a polyline of two points; `polyline`, `arc`,
///    `circle`, `rectangle`, `bezier`, `ellipse` or `ellipseArc`, which cannot
///    be set), and as its shape has them: `@startX`, `@startY`, `@endX` and
///    `@endY` (a line's, rectangle's, arc's or curve's own; setting an arc's
///    keeps its middle and other end); `@centreX` and `@centreY` (an arc's,
///    circle's or ellipse's centre, else its box's; set, the shape moves);
///    `@radius` (an arc's or circle's; set, it keeps its centre and angles);
///    `@width` and `@height` (its box's size on the page, never negative;
///    set, the box's least corner stays where it is and the shape stretches
///    along that axis from it: a line's, rectangle's, curve's or polyline's
///    points move; a circle's radius becomes half of it, so both change; an
///    unturned ellipse's radius on that axis does; a line or rectangle flat
///    on that axis has its end moved from its start; an arc, an ellipse arc
///    and a turned ellipse, which would no longer be one, cannot be);
///    `@cornerRadius` (a rectangle's, 0 for square corners); `@length` (a
///    line's, arc's or curve's; set, a line keeps its start and direction,
///    an arc its start, centre and way round, and a curve is scaled evenly
///    about its start);
///    `@angle` (an arc's sweep; set, it keeps its start and centre);
///    `@lineWidth`, `@lineStyle` and `@lineColor`; and `@fillStyle` (`none`,
///    `outline`, `background`, `color`, `hatch`, `reverseHatch` or
///    `crossHatch`) and `@fillColor` for rectangles and circles.
///  * Junction: `@diameter` (null for the default), `@positionX`,
///    `@positionY` and `@color`.  NoConnect: `@positionX` and `@positionY`.
///  * BusEntry: `@positionX` and `@positionY`; `@flipped` (true or false:
///    whether it slants the other way, its displacement's x and y of opposite
///    signs; set, its y turns about); `@lineWidth`, `@wireStyle` and
///    `@color`.
///  * Text (text and labels): `@kind` (`text`, `label`, `globalLabel`,
///    `hierarchicalLabel` or `directiveLabel`, which cannot be set);
///    `@positionX`, `@positionY` and `@orientation`; `@text`, `@fontFace`
///    (null for the default), `@fontSize` (its height; set, its height and
///    width), `@autoThickness`, `@thickness` (null when automatic; set to a
///    number, it is not), `@italic`, `@bold`, `@horizontalJustification`
///    (`left`, `center` or `right`), `@verticalJustification` (`top`,
///    `center` or `bottom`), `@color` and `@hyperlinkTarget` (null for none).
///    Labels have fields, and `@labelShape` for global, hierarchical and
///    directive labels (`input`, `output`, `bidirectional`, `triState`,
///    `passive`, `dot`, `round`, `diamond` or `rectangle`), and `@net` and
///    `@netClass` as a wire has them.
///  * TextBox: the text's, but `@kind` and labels'; the box's `@startX` to
///    `@height` (as a rectangle's, about its position and turned with it);
///    `@lineWidth`, `@lineStyle`, `@lineColor`, `@fillStyle` and `@fillColor`.
///  * Table: the box of its cells (set, `@startX`, `@startY`, `@centreX` and
///    `@centreY` move it; the others cannot be); its border's `@lineWidth`,
///    `@lineStyle` and `@lineColor`; its cells' `@fillStyle` and `@fillColor`
///    (null when they differ; set, every cell's); `@rowCount` and
///    `@columnCount`, which cannot be set.
///  * Image: its box, as a table's; `@scale` (set, it grows about its
///    centre).
///  * RuleArea: its boundary's, as a graphic's; `@excludeFromBoard`,
///    `@excludeFromSimulation`, `@excludeFromBoM` and `@doNotPopulate`.
///  * Sheet: its fields; its box, as a rectangle's; `@lineWidth`,
///    `@lineStyle`, `@lineColor` and `@fillColor`; and the four flags, as a
///    rule area's.
///  * Group: `@name`; the box around its members, as a table's (set, the
///    members move).
///  * BusAlias: `@name`, and `@members` (an array of text).
///  * NetChain: `@name`; `@netClass` (null for none) and `@color`.
///  * Comment and Unrecognized: `@type` alone.
///  * SymbolField, LabelField and SheetField: `@name` (text, which cannot be
///    set); `@text`, its value, its owner's field as stored on the use (a
///    symbol's reference is the use's), which cannot be set (set the
///    owner's field); `@hidden` (true or false: by its own `hide` or the one
///    in its effects, and always for a private field, which cannot be
///    shown; set, its own, the other cleared when shown); `@showName`;
///    `@positionX`, `@positionY` (on the sheet) and `@orientation`; and its
///    text's `@fontFace` to `@verticalJustification` and `@color`, as text
///    has them.
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"
#include "QiCad/Schematic/Item.hpp"

namespace qicad {

    struct Environment;
    class Schematic;

}  // namespace qicad

namespace qicad::schematic {

    struct Connectivity;

    /// The name `@type` gives items of `type`: `SymbolInstance`, `Wire`, ...
    [[nodiscard]] std::string_view itemTypeName(ItemType type);

    /// The language of every item of a schematic: those of every type
    /// (itemLanguage(ItemType)), merged (modification::merged()).
    [[nodiscard]] const modification::Language& itemLanguage();

    /// The language of items of `type`: `@type` and the attributes the top of
    /// this file lists, with the functions and fields of placed symbols for
    /// SymbolInstance (Schematic/SymbolModification.hpp).  For Text, that of
    /// labels, which have more than text has (textLanguage()).
    [[nodiscard]] const modification::Language& itemLanguage(ItemType type);

    /// The language of text that is not a label.
    [[nodiscard]] const modification::Language& textLanguage();

    /// @name What is read
    /// @{

    /// An item of a schematic, other than a placed symbol (which SymbolUse
    /// reads), on one use of its sheet: what predicates and expressions read.
    struct ItemUse : modification::Subject {
        ItemUse() = default;

        /// `theItem` as a subject, on the use of its sheet at `theSheetPath`.
        explicit ItemUse(const Item& theItem, std::size_t theIndex = 0, std::string theSheetPath = {}, const Environment* theEnvironment = nullptr)
            : item(&theItem), index(theIndex), sheetPath(std::move(theSheetPath)), environment(theEnvironment) {}

        const Item* item = nullptr;  ///< The item looked at.
        /// Its index among its document's items, by which the connectivity
        /// knows it.
        std::size_t index = 0;
        /// The use's instance path (SchematicSheet::path).
        std::string sheetPath;
        /// What expands its fields' text variables, and gives the fonts and
        /// images its boxes are measured with: one in its sheet's scope on
        /// the use, as Schematic::modifyItems() makes.  Null for none, when
        /// values read as stored and boxes are measured without.
        const Environment* environment = nullptr;
        /// The nets of the hierarchy the use is in, which `@net` and
        /// `@netClass` read.  Schematic::modifyItems() gives them when an
        /// expression reads those.  Null for none, when they read as null.
        const Connectivity* connectivity = nullptr;
        /// The document the item is in, whose items a group's members are
        /// found among.  Null for none, when a group has no box.
        const Schematic* document = nullptr;

        /// The value of field `name` (a label's or sheet's property), as
        /// stored when `literal`, else expanded; empty when it has none.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute`; null for one its type lacks.
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;

        /// The language of its type (itemLanguage(ItemType), or
        /// textLanguage() for text that is not a label).
        [[nodiscard]] const modification::Language* language() const override;
    };

    /// What `@type` calls a field of an item of `owner`'s type: `SymbolField`
    /// for a placed symbol's, `LabelField` for a label's, `SheetField` for a
    /// sheet's; none for another type's.
    [[nodiscard]] std::optional<std::string_view> fieldTypeName(ItemType owner);

    /// The language of fields of items of `owner`'s type (fieldTypeName()):
    /// `@type`, the attributes the top of this file lists, and the object
    /// `@owner`, in the owner's language.
    [[nodiscard]] const modification::Language& fieldLanguage(ItemType owner);

    /// A field of a placed symbol, a label or a sheet, an item of its own, on
    /// one use of its sheet: what predicates and expressions read.
    struct FieldUse : modification::Subject {
        FieldUse() = default;

        /// `theProperty` as a subject, a field of an item of type `theOwnerType`.
        FieldUse(const Property& theProperty, ItemType theOwnerType, const modification::Subject* theOwner = nullptr)
            : property(&theProperty), ownerType(theOwnerType), owner(theOwner) {}

        const Property* property = nullptr;             ///< The field looked at.
        ItemType ownerType = ItemType::SymbolInstance;  ///< The type of the item it is a field of.
        /// What `@owner` gives: a SymbolUse, or an ItemUse, of the owner on
        /// the use.  Null for none, when what is read of it is null, and
        /// `@text` the property's own.
        const modification::Subject* owner = nullptr;

        /// The empty string: it has no fields (its owner's are `@owner`'s).
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute`; null for one its type lacks.
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;

        /// `owner` for `@owner`.
        [[nodiscard]] const modification::Subject* object(std::string_view name) const override;

        /// fieldLanguage(ownerType).
        [[nodiscard]] const modification::Language* language() const override;
    };

    /// Reads a predicate's text form in the language of every schematic item,
    /// as modification::parsePredicate() does.
    [[nodiscard]] Result<modification::Predicate> parseItemPredicate(std::string_view text);

    /// Reads a transform's text form in the language of every schematic
    /// item, as modification::parseTransform() does.
    [[nodiscard]] Result<modification::Transform> parseItemTransform(std::string_view text);
    /// @}

    /// @name Across a project
    /// @{

    /// The items Schematic::modifyItems() looks at: those on the pages chosen,
    /// each on every use of its sheet among them.
    struct ItemScope {
        /// Which pages are looked at.
        enum class Extent {
            /// The documents of `files`, on every use of each.
            Files,
            /// Those, and the documents of the sheets below each use of them.
            Hierarchy,
            /// Every sheet of the project, below all its top-level sheets.
            Project,
        };

        Extent extent = Extent::Files;  ///< Which pages are looked at.
        /// For Files and Hierarchy: schematic files of the project, as read
        /// (SchematicSheet::filePath), or `Environment::schematicPath` for the
        /// schematic itself.  None for the schematic itself alone.
        std::vector<std::filesystem::path> files;

        friend bool operator==(const ItemScope&, const ItemScope&) = default;
    };

    /// A field or attribute that Schematic::modifyItems() changed.
    struct ItemChange {
        /// The file of the document holding the item; none for the schematic
        /// itself.
        std::optional<std::filesystem::path> file;
        /// The item's type, as `@type` names it.
        std::string type;
        /// The item's UUID, if it has one.
        std::optional<Uuid> uuid;
        /// The use it is told by: for a symbol's `Reference` and `@unit`, the
        /// use whose reference or unit changed; for anything else, shared by
        /// every use, the first (in page order) that passed the predicate.
        /// Its instance path, and its path as people read it.
        std::string sheetPath;
        std::string sheetName;  ///< The path, as people read it, of the use it is told by.
        /// What the item is called: a symbol's reference on the use before
        /// the change, a label's or text's text, a sheet's, group's, bus
        /// alias's or net chain's name; else empty.
        std::string name;
        /// A field's name, or an attribute's with its `@` (`@symbol`).
        std::string field;
        /// As text (true or false as `true` or `false`, numbers as `string`
        /// writes them, arrays as written); none for a field the item had
        /// not, or has no more, and for null.
        std::optional<std::string> before;
        std::optional<std::string> after;  ///< What it is after the change, as `before`.

        friend bool operator==(const ItemChange&, const ItemChange&) = default;
    };

    /// What Schematic::modifyItems() did.
    struct ItemModificationReport {
        /// How many items passed the predicate on some use in scope.
        std::size_t matched = 0;
        /// How many of those changed.
        std::size_t changed = 0;
        /// Each field and attribute changed: item by item, in the order of
        /// the first use each passed on (page order, then document order);
        /// a symbol's as Schematic::modifyItems() says, and another's
        /// attributes in the order its type lists them, then its fields in
        /// its order (those added after).  A group's members, moved with it,
        /// are not listed.
        std::vector<ItemChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        /// Such as oddities in the project's list of top-level sheets.
        std::vector<Error> warnings;
    };
    /// @}

}  // namespace qicad::schematic
