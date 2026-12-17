# modifyItems: design

`qicad modifyItems PREDICATE TRANSFORM FILE...` replaces `modifySymbols` and
`modifyFootprints`.  It walks every top-level item of each schematic (with the
`--recursive` / `--whole-project` scopes `modifySymbols` had, its
`--project` renamed so boards keep `--project FILE`) or board, not just
the symbols or footprints, and the expression language gains `@type`.

Everything below marked **(added)** was not in the request; it was proposed and
approved (2026-12-15), as were the answers marked **(decided)**.  Two requested
attributes are left out because the items do not store them: a schematic
TextBox's `@cornerRadius` and a schematic Image's `@transformOffsetX/Y`.

## The language

* `@type` (text, read-only) is the name of the item's `ItemType`
  alternative, as the enums spell it: `'SymbolInstance'`, `'Wire'`,
  `'Graphic'`, ..., `'FootprintInstance'`, `'Segment'`, `'Via'`, ...
* `@NAME` is parsed against the union of every type's attributes, so a
  misspelt attribute still fails at parse time.  An attribute with one name
  has one type everywhere (checked by a test over the tables).
* An item whose type lacks an attribute reads it as `null` (as optional
  attributes already do).  **(decided)** A predicate that cannot be worked out on
  such an item (`@length > 10` on a junction) makes the item not match,
  rather than failing the run.  A transform that sets an attribute the item's
  type lacks fails, naming the item, so `@type == ...` must guard it.
* `$(FIELD)` reads '' on items without fields; `FIELD = ...` on an item
  without fields fails.  Items with fields: placed symbols, sheets **(added)**
  and labels **(added)** in a schematic; footprints on a board.
* Shapes inside a type (Graphic's arc/circle/rectangle/line/bezier/...): an
  attribute that shape lacks reads null and cannot be set, as above.

### Geometry conventions (added)

`@startX/@startY/@endX/@endY/@centreX/@centreY/@width/@height` are the item's
own points where it has them (a line's ends, a rectangle's corners, an arc's
ends and centre), else its axis-aligned bounding box.  Setting them:

* `@centreX/@centreY`, and `@start*` on items without points of their own
  (groups, tables, images), move the whole item.
* `@start*`/`@end*` on items with points move that point alone.
* On graphics (and rule areas), every listed attribute is worked out from the
  shape and settable (asked for 2026-12-15): `@width/@height` read the page
  box's size (never negative); set, the box's least corner stays and the
  shape stretches along that axis (a line's, rectangle's, curve's or
  polygon's points; a circle's radius becomes half, so both sizes change; an
  unturned ellipse's radius on that axis).  A line or rectangle flat on the
  axis has its end moved from its start.  An arc, ellipse arc or turned
  ellipse refuses, as it would stop being one (`@radius` sizes an arc).
* Text boxes keep their start and move their end; tables, images (use
  `@scale`) and groups have read-only sizes.
* `@length` is settable on lines, wires and tracks (keeping the start and the
  direction), on arcs (the sweep, keeping start, centre and way round) and on
  curves (scaled evenly about the start); read-only on track arcs.
* `@angle` on arcs keeps the start and centre and moves the end.

Enumerations are read and written as camelCase words of the enum
(`@lineStyle == 'dashDot'`, `@fillStyle == 'reverseHatch'`); colours as
`'#RRGGBBAA'`, or null for "default".

## Schematic

As requested, with these changes:

| Type | Changes to the request |
|---|---|
| SymbolInstance | as today |
| Wire | **(added)** `@bus` (true or false, read-only): a schematic bus is a `Wire` with `bus` set. |
| Graphic | as requested |
| Junction, NoConnect | as requested |
| BusEntry | as requested |
| Text | **(added)** `@positionX/@positionY/@orientation`, `@kind` (`text`, `label`, `globalLabel`, `hierarchicalLabel`, `directiveLabel`, read-only), `@labelShape` for global/hierarchical/directive labels, `@net`/`@netClass` for labels. `@fontSize` reads the height and sets height and width. `@autoThickness` true means no stored thickness. |
| TextBox | as requested, plus `@orientation` **(added)** |
| Table, Image, RuleArea, Group | as requested |
| BusAlias | **(decided)** `BusAliasItem` is only `(bus_alias "NAME" (members ...))`, with no geometry: buses are covered by `Wire` (`@bus`), and BusAlias has `@name` (text) and `@members` (array of text). |
| Sheet | **(added)** fields (`Sheetname`, `Sheetfile`, ...), the box attributes, `@lineWidth/@lineStyle/@lineColor/@fillColor`, and the four flags `@excludeFromSimulation/@excludeFromBoM/@excludeFromBoard/@doNotPopulate`. |
| NetChain | **(added)** `@name`, `@netClass` (nullable), `@color`. |
| Comment, Unrecognized | only `@type`; never changed. |

## Board (proposed equivalents)

Every board item that has them: `@uuid` (read-only), `@locked`, `@layer`.

| Type | Attributes |
|---|---|
| FootprintInstance | as `modifyFootprints` today |
| Graphic | as schematic Graphic, without colours; `@fillStyle` the board fill types; plus `@layer`, `@net`, `@netClass` |
| Text | as schematic Text (no colour, no hyperlink), plus `@layer`, `@mirrored`, `@knockout` |
| TextBox | as schematic TextBox (no colours), plus `@layer`, `@border`, `@knockout` |
| Table, DrillChart | as schematic Table (no colours), plus `@layer` |
| Image | as schematic Image, plus `@layer` |
| Dimension | `@dimensionType` (read-only), `@layer`, start/end, `@length` (measured, read-only), `@height`, `@lineWidth`, `@prefix`, `@suffix`, `@precision`, `@overrideValue` (nullable) |
| Target | `@positionX/@positionY`, `@shape` (`plus`/`x`), `@size`, `@lineWidth`, `@layer` |
| Generated | `@generatorType` (read-only), `@name`, `@layer`, box attributes (moving the members) |
| Segment | `@net`, `@netClass`, `@layer`, start/end, `@length`, `@lineWidth` (track width) |
| TrackArc | as Segment, plus `@centreX/@centreY/@radius/@angle` |
| Via | `@net`, `@netClass`, `@positionX/@positionY`, `@diameter`, `@drill`, `@viaType` (`through`/`blind`/`buried`/`micro`), `@startLayer`, `@endLayer`, `@free` |
| Zone | `@net`, `@netClass`, `@name`, `@layers` (array), `@priority`, `@clearance`, `@minThickness`, `@padConnection`, `@thermalGap`, `@thermalBridgeWidth`, `@keepout` (read-only), box attributes (moving it) |
| Group | `@name`, box attributes (moving the members) |
| ReferencePoint | `@positionX/@positionY`, `@size` |
| Barcode | `@text`, `@barcodeType`, `@positionX/@positionY/@orientation`, `@width/@height`, `@layer`, `@knockout` |
| Constraint | `@constraintType` (read-only), `@value`, `@driving` |
| Grid | `@gridKind` (read-only), `@positionX/@positionY`, `@spacingX/@spacingY`, `@angle`, `@priority` |
| DrillMap | `@positionX/@positionY`, `@size`, `@layer` |
| Comment, Unrecognized | only `@type` |

## Fields as items

**(decided 2026-12-17)** The fields of placed footprints, symbols, labels and
sheets, and footprints' other text, are items of their own, after their
owner, so that they can be shown, hidden and moved: `@type` is
`FootprintField`, `FootprintText`, `SymbolField`, `LabelField` or
`SheetField`.  They have no fields; the object attribute `@owner` gives their
owner, whose fields and attributes are read after a `.`:

    @type == 'FootprintField' && @name == 'Value' && (@owner.$(Reference) ~~ 'R.*' || @owner.$(Reference) ~~ 'C.*')
    [@hidden = true]

`@owner` is not a value of its own (it cannot be compared or set); the
language reads `@OBJECT.$(FIELD)`, `@OBJECT.$$(FIELD)` and
`@OBJECT.@ATTRIBUTE`.  It is not `@footprint`, which a placed footprint
already has (its library ID).  A predicate of `true` now reaches fields too.

| Type | Attributes |
| --- | --- |
| FootprintField | `@name` and `@text` (read-only), `@uuid`, `@locked`, `@hidden`, `@layer`, `@positionX/@positionY/@orientation` (footprint frame), text attributes, `@mirrored`, `@knockout`, `@keepUpright` |
| FootprintText | as FootprintField, without `@name`; `@text` settable |
| SymbolField, LabelField, SheetField | `@name` and `@text` (read-only), `@hidden`, `@showName`, `@positionX/@positionY/@orientation` (sheet), text attributes, `@color` |

## Library API

**(decided)** `Schematic::modifyItems()` and `Board::modifyItems()` replace
`modifySymbols()` and `modifyFootprints()`; `assignFootprints` moves onto
`modifyItems` with `@type == 'SymbolInstance' && ...`.  The per-type
languages stay internal; one `ItemChange` report entry (item type, UUID,
reference or name, attribute, before, after) replaces `FieldChange` and
`FootprintChange`.
