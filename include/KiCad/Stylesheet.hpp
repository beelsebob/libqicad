// The drawings a document's format does not store but its items are drawn
// with, such as a no-connect flag's cross, and the styles boards and
// schematics are drawn in: a board's layers, a schematic's kinds of item, and
// the things a drawing shows beyond the items, such as the background, the
// grid and DRC markers.
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "KiCad/Board/ShapeItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Vector.hpp"
#include "KiCad/Schematic/ShapeItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"
#include "KiCad/Worksheet.hpp"

namespace kicad {

    /// How to draw one kind of thing.
    struct ItemStyle {
        /// Following the library's Color4f convention: red, green and blue
        /// from 0 to 255 and alpha from 0 to 1.
        Color4f color;
        /// In millimetres: an outline's stroke, or a text's strokes.
        double strokeWidth = 0.0;
        board::FillType fill = board::FillType::None;

        friend bool operator==(const ItemStyle&, const ItemStyle&) = default;
    };

    /// A board layer, by its ID, its canonical name, or else its display
    /// name in the board drawn (unless that is some layer's canonical name).
    using LayerSpecifier = std::variant<std::size_t, std::string>;

    /// Layers drawn together as one group.
    struct LayerStyle {
        /// Drawn in reverse, the last first, so the first is on top.
        std::vector<LayerSpecifier> layers;
        /// The index in `layers` of the group's primary layer, which
        /// annotates the group's drawing (its page's title, say) and does not
        /// change the order.
        std::size_t primaryLayer = 0;

        friend bool operator==(const LayerStyle&, const LayerStyle&) = default;
    };

    /// What to draw of a board, and how.
    struct DrawingSettings {
        /// Refill zones before drawing them, rather than drawing their fills
        /// as the file stores them.
        bool refillZones = false;
        /// The layer groups to draw, in order.
        std::vector<LayerStyle> layers;
        /// From board coordinates (millimetres) to drawing coordinates.
        geo::Matrix3x3d transform = geo::Matrix3x3d::identity();
        /// The name of the board variant to draw, or none for the board as it
        /// is without one.
        std::optional<std::string> variant;
        /// Clip silkscreen away where the solder mask is open.
        bool trimSilkscreenToSolderMask = false;
        /// Draw copper on a net in the net's colour from the environment's
        /// project: its own in `net_colors`, else its net class's
        /// `pcb_color`; a fully transparent colour counts as none.
        bool netColours = false;
        /// Draw each page on the board's paper (its `paper`, A4 landscape
        /// without one) at full size, board millimetres (after `transform`)
        /// as the paper's from its top-left corner, with the worksheet
        /// around it, rather than fitting the board to an A4 page without one.
        bool worksheet = false;

        friend bool operator==(const DrawingSettings&, const DrawingSettings&) = default;
    };

    /// The styles a board is drawn in, and the prototypes of what a board's
    /// format leaves to the program drawing it.
    struct BoardStyles {
        /// The marker over a footprint that is not to be placed (DNP), drawn
        /// in the `dnp` style, in units of the footprint's bounding box: the
        /// box's centre at the origin, and its width and height each spanning
        /// -0.5 to 0.5.  By default a cross corner to corner.
        std::vector<geo::BRep2d> dnpMarker;

        /// Each layer's style, by the layer's canonical name (`F.Cu`,
        /// `Edge.Cuts`, ...) or its display name in the board drawn
        /// (`F.Silkscreen`, say), which wins when both are given.  A
        /// display name that is also some layer's canonical name stands
        /// only for that layer.  An item's own stroke and fill, where the file
        /// gives them, win over its layer's.  By default every layer a board
        /// may have, unfilled with no stroke width.
        std::map<std::string, ItemStyle> layers;
        /// The style of a layer missing from `layers`.
        ItemStyle otherLayer;
        /// Styles that replace the front and back silkscreen layers' (`F.SilkS`
        /// and `B.SilkS`) for a footprint's reference designator and its value
        /// drawn there.  None by default: the layer's style applies.
        std::optional<ItemStyle> frontSilkscreenReference;
        std::optional<ItemStyle> backSilkscreenReference;
        std::optional<ItemStyle> frontSilkscreenValue;
        std::optional<ItemStyle> backSilkscreenValue;

        /// The styles of the things a drawing of a board shows beyond its
        /// items.  By default the background, the board area (inside
        /// Edge.Cuts), courtyard overlaps, the locked-item box, holes and vias
        /// are solid; DRC markers (by severity, and those of excluded
        /// violations), the worksheet's lines, the page border and the grid
        /// are outlines; pad names and track net names are stroked text; the DNP
        /// marker is a stroke.
        ItemStyle background;
        ItemStyle boardArea;
        ItemStyle courtyardOverlap;
        ItemStyle drcError;
        ItemStyle drcWarning;
        ItemStyle drcExclusion;
        ItemStyle worksheetLines;
        ItemStyle pageBorder;
        ItemStyle grid;
        ItemStyle gridAxes;
        ItemStyle lockedShadow;
        ItemStyle nonPlatedHole;
        ItemStyle via;
        ItemStyle padName;
        ItemStyle trackNetName;
        ItemStyle viaNetName;
        ItemStyle dnp;

        /// What to draw, and how.  By default nothing refilled, trimmed,
        /// transformed or coloured by net, no variant, and no layer groups.
        DrawingSettings drawing;

        /// `layers[layer]`, or `otherLayer` when it has none.
        const ItemStyle& layerStyle(const std::string& layer) const;

        friend bool operator==(const BoardStyles&, const BoardStyles&) = default;
    };

    /// What to draw of a schematic, and how.
    struct SchematicDrawingSettings {
        /// Draw the colours schematic items carry themselves (a stroke's,
        /// fill's, text's or junction's); otherwise every item is drawn in its
        /// kind's style.
        bool itemColours = true;
        /// The face text that names none of its own (or an empty one) is set
        /// in, looked for as Font::measureText() looks for a face; the
        /// library's default font when empty, or when no face of this name
        /// is found.  By default Lucida Grande, our choice.
        std::string font = "Lucida Grande";
        /// From schematic coordinates (millimetres) to drawing coordinates.
        geo::Matrix3x3d transform = geo::Matrix3x3d::identity();
        /// The name of the variant to draw, or none for the schematic as it
        /// is without one.
        std::optional<std::string> variant;
        /// Draw the worksheet on each page: the project's schematic drawing
        /// sheet (none for `empty.kicad_wks`), else the stylesheet's.
        bool worksheet = true;
        /// Draw hop-over bridges where wires and buses cross, sized by the
        /// project's `drawing.hop_over_size_choice` (none without a project
        /// or with choice 0).  On by default, as KiCad's interactive plotting
        /// does; a plot job's `show_hop_over` would turn it off.
        bool hopOvers = true;

        friend bool operator==(const SchematicDrawingSettings&, const SchematicDrawingSettings&) = default;
    };

    /// The styles a schematic (and a library symbol) is drawn in, by kind of
    /// item, and the prototypes of what a schematic's format leaves to the
    /// program drawing it.
    ///
    /// A style's `strokeWidth` is the width of the kind's strokes where the
    /// item gives none (or 0), and of text's strokes; its `fill` is unused,
    /// since a schematic item says itself whether it is filled.  Where an
    /// item stores a colour of its own (and `drawing.itemColours` is on) that
    /// colour wins; see colour().
    struct SchematicStyles {
        /// A no-connect flag, in millimetres about the flag's position before
        /// it is turned by the flag's angle, drawn in the `noConnect` style.
        /// By default a cross 1.2 mm across.
        std::vector<schematic::ShapeItem> noConnect;
        /// A sheet pin's shape by its LabelShape, in units of the pin's text
        /// height, in the frame of the pin text's placement: the pin's
        /// position at the origin and x along the text's angle.  By default
        /// each shape spans x from 0 to 1 and y from -0.5 to 0.5: an arrow
        /// pointing toward the origin for input, away from it for output, a
        /// point at each end for bidirectional and tri-state, and a square for
        /// passive.
        std::map<schematic::LabelShape, std::vector<schematic::ShapeItem>> sheetPins;

        // The page.
        ItemStyle background;
        ItemStyle worksheetLines;
        ItemStyle pageBorder;
        ItemStyle grid;

        // Connections.
        ItemStyle wire;
        ItemStyle bus;
        ItemStyle busEntry;
        ItemStyle junction;
        /// A junction touching a bus (the fallback when its net class gives no colour).
        ItemStyle busJunction;
        ItemStyle noConnectFlag;

        // Text and labels.
        ItemStyle text;
        ItemStyle localLabel;
        ItemStyle globalLabel;
        ItemStyle hierarchicalLabel;
        ItemStyle directiveLabel;

        // Symbols.
        ItemStyle bodyOutline;
        /// The fill of a symbol's shapes filled with the `background` type.
        ItemStyle bodyFill;
        ItemStyle pin;
        ItemStyle pinName;
        ItemStyle pinNumber;
        ItemStyle reference;
        ItemStyle value;
        /// A symbol's other fields.
        ItemStyle field;
        /// Hidden fields and pins, when they are drawn at all.
        ItemStyle hiddenItem;

        // Sheets.
        ItemStyle sheetBorder;
        /// A sheet's fill where the sheet gives no colour of its own.
        ItemStyle sheetFill;
        ItemStyle sheetName;
        ItemStyle sheetFileName;
        /// A sheet's other fields.
        ItemStyle sheetField;
        ItemStyle sheetPin;

        // Everything else.
        /// Graphic lines, shapes and text boxes outside symbols.
        ItemStyle notes;
        ItemStyle ruleArea;
        /// The marker over a symbol that is not to be placed (DNP).
        ItemStyle dnp;
        ItemStyle ercError;
        ItemStyle ercWarning;
        ItemStyle ercExclusion;

        /// What to draw, and how.  By default items' own colours, no
        /// transform and no variant.
        SchematicDrawingSettings drawing;

        /// The colour to draw an item of `kind` in: `own`, the colour the item
        /// stores, if it has one, it is not all zeros (red, green, blue and
        /// alpha 0, which the format means as unspecified) and
        /// `drawing.itemColours` is on; otherwise `kind`'s.  (A wire's or
        /// bus's net class comes between the two; that is the caller's to
        /// resolve, once connectivity has found the net class.)
        [[nodiscard]] Color4f colour(const std::optional<Color4f>& own, const ItemStyle& kind) const;

        friend bool operator==(const SchematicStyles&, const SchematicStyles&) = default;
    };

    /// Prototype graphics for items whose shape the file leaves to the
    /// program drawing it, and the styles to draw boards and schematics in.
    /// Each prototype is drawn in the item's own frame, as the item's member
    /// docs describe, and then placed with the item.
    ///
    /// The defaults are this library's own choice (the file formats do not
    /// describe these drawings or a palette): light colours on a dark
    /// background for boards, and dark ink on pale paper for schematics.
    /// Replace them to match another program.
    struct Stylesheet {
        /// The worksheet drawn around a document that names none of its own,
        /// in its document's `worksheetLines` style.  By default the format's
        /// built-in standard worksheet: a framed border with a coordinate band
        /// and the standard title block.
        worksheet::Content worksheet;

        BoardStyles pcb;
        SchematicStyles schematic;

        /// The defaults described above.
        Stylesheet();

        // --- reading and writing ---------------------------------------------------
        //
        // A stylesheet file is JSON written for people to edit (this
        // library's own format; KiCad has none).  It holds only what differs
        // from the defaults: reading starts from Stylesheet() and applies each
        // member given, so an empty object `{}` is the default stylesheet.
        // Comments (`//` and `/* */`) are allowed.  A member the format does
        // not know (a misspelling, say) or a value of the wrong kind fails
        // strict reading and is skipped with a diagnostic by lenient reading.
        // Writing produces the members that differ from the defaults, in the
        // order below.  Lengths are millimetres.
        //
        //   {
        //     "version": 2,
        //     "worksheet": { "file": "frame.kicad_wks" },
        //     "pcb": {
        //       "layers": { "F.Cu": "#e6463c", "F.Mask": { "color": "rgba(170, 60, 170, 0.4)" }, "User.9": null },
        //       "other_layer": "#a0a0a0",
        //       "styles": { "background": "#14161c", "drc_error": { "stroke_width": 0.3 }, ... },
        //       "silkscreen": { "front_reference": "#ffff00", "back_value": null },
        //       "drawing": {
        //         "refill_zones": true,
        //         "layer_groups": [ { "layers": ["F.Cu", "F.Mask", 31], "primary": "F.Cu" } ],
        //         "transform": [[1, 0, 0], [0, 1, 0], [0, 0, 1]],
        //         "variant": "Lite",
        //         "trim_silkscreen_to_solder_mask": true,
        //         "net_colours": true,
        //         "worksheet": true
        //       },
        //       "prototypes": { "dnp_marker": [ { "paths": [[[-0.5, -0.5], [0.5, 0.5]]] } ] }
        //     },
        //     "schematic": {
        //       "styles": { "background": "#ffffff", "wire": { "color": "#008000", "stroke_width": 0.2 }, ... },
        //       "drawing": { "item_colours": false, "transform": [...], "variant": "Lite", "hop_overs": false, "worksheet": false },
        //       "prototypes": {
        //         "no_connect": [ { "paths": [[[-0.6, -0.6], [0.6, 0.6]]], "stroke_width": 0.15 } ],
        //         "sheet_pins": { "input": [ ... ], ... }
        //       }
        //     }
        //   }
        //
        //  * `version`: the format's version, 2; any other is refused.
        //    (Version 1 kept the board's members at the top level.)
        //  * A colour is `"#RRGGBB"`, `"#RRGGBBAA"` or `"rgba(R, G, B, A)"`
        //    (`"rgb(R, G, B)"`), red, green and blue 0 to 255 and A 0 to 1.
        //  * A style is a colour, which changes only the colour, or an object
        //    of any of `color`, `stroke_width` and, for a board's styles only,
        //    `fill` (`"solid"`, `"none"`, `"hatch"`, `"reverse_hatch"` or
        //    `"cross_hatch"`), which change only those.  Either applies on top
        //    of the style it replaces: the default's, or for a silkscreen
        //    override the silkscreen layer's.
        //  * `worksheet`: `{"file": PATH}`, a `.kicad_wks` file (relative to
        //    the stylesheet's directory when read from a file, else to the
        //    working directory), or `{"kicad_wks": TEXT}`, the worksheet
        //    itself; writing gives the latter.
        //  * `pcb.layers`: styles by canonical (or display) layer name; null
        //    removes a layer's, so it is drawn in `other_layer`.
        //  * `pcb.styles`: `background`, `board_area`, `courtyard_overlap`,
        //    `drc_error`, `drc_warning`, `drc_exclusion`, `worksheet_lines`,
        //    `page_border`, `grid`, `grid_axes`, `locked_shadow`,
        //    `non_plated_hole`, `via`, `pad_name`, `track_net_name`,
        //    `via_net_name` and `dnp`.
        //  * `pcb.silkscreen`: `front_reference`, `back_reference`,
        //    `front_value` and `back_value`; null for none.
        //  * `pcb.drawing`, `schematic.drawing`: the drawing settings, each
        //    member on its own.  A layer is a canonical name, display name or
        //    layer ID; `primary` is one of the group's `layers` as written
        //    there (the first by default).  `transform` is three rows of three
        //    numbers.  `variant` null is none.
        //  * `schematic.styles`: `background`, `worksheet_lines`,
        //    `page_border`, `grid`, `wire`, `bus`, `bus_entry`, `junction`,
        //    `bus_junction`, `no_connect`, `text`, `local_label`, `global_label`,
        //    `hierarchical_label`, `directive_label`, `body_outline`,
        //    `body_fill`, `pin`, `pin_name`, `pin_number`, `reference`,
        //    `value`, `field`, `hidden_item`, `sheet_border`, `sheet_fill`,
        //    `sheet_name`, `sheet_file_name`, `sheet_field`, `sheet_pin`,
        //    `notes`, `rule_area`, `dnp`, `erc_error`, `erc_warning` and
        //    `erc_exclusion`.
        //  * `prototypes`: each replaces the whole prototype.  A shape is an
        //    object of `paths` and, for `no_connect` and `sheet_pins`,
        //    `stroke_width` and `fill` (`"none"`, `"outline"`,
        //    `"background"`, `"color"`, `"hatch"`, `"reverse_hatch"` or
        //    `"cross_hatch"`).  A path is a list beginning with a point
        //    `[x, y]`, then each a point (a line to it) or
        //    `{"arc": [[mid x, mid y], [end x, end y]]}` (an arc through the
        //    first point to the second); a path ending where it began is
        //    closed.  `sheet_pins` is keyed by `input`, `output`,
        //    `bidirectional`, `tri_state`, `passive`, `dot`, `round`,
        //    `diamond` and `rectangle`, null removing a shape's.  Writing
        //    refuses a prototype with any other kind of shape or edge.

        [[nodiscard]] static Result<Stylesheet> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Stylesheet>> parse(std::string_view text, const ReadOptions& options);
        [[nodiscard]] static Result<Stylesheet> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Stylesheet>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The file's text; only `options.indent` applies.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;
        /// Write serialize() atomically to `path`.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        friend bool operator==(const Stylesheet&, const Stylesheet&) = default;
    };

}  // namespace kicad
