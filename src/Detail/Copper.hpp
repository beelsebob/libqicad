/// @file
/// Copper geometry shared between the board's copper shapes and its zone
/// fills.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail {

    /// `shape` moved by `matrix`, circular arcs kept circular where the
    /// matrix keeps circles round.
    [[nodiscard]] geo::BRep2d placedShape(geo::BRep2d shape, const Matrix3x3d& matrix);

    /// The union of `parts`.
    [[nodiscard]] geo::BRep2d joinedShapes(std::vector<geo::BRep2d> parts);

    /// Whether copper's dashed strokes are the same under both.
    [[nodiscard]] bool sameDashRatios(const std::optional<board::Setup>& a, const std::optional<board::Setup>& b);

    /// The board's copper layers, in stack order.
    [[nodiscard]] std::vector<std::string> copperStack(const Board& board);

    /// Where `item`, a top-level item of `board` or a copy of one, is among its items; none if
    /// it is not there.
    [[nodiscard]] std::optional<std::size_t> positionOf(const Board& board, const board::Item& item);

    /// The frame `footprint` places its children in on the board.
    [[nodiscard]] Matrix3x3d footprintFrame(const board::FootprintInstanceItem& footprint);

    /// A zone's outline in its own frame: the union of its `polygon`s, each
    /// closed.
    [[nodiscard]] geo::BRep2d zoneOutline(const board::ZoneItem& zone);

    /// How close points of board copper must be to count as the same when shapes are joined:
    /// half a nanometre, half the file's grid.  Nothing finer than that can lie between places
    /// the file gives, so copper drawn against copper within it merges.  A gap of a nanometre is
    /// kept, as KiCad keeps it: one zone's fill lying along another's edge a nanometre outside
    /// it leaves a notch between them, and KiCad reports the point of copper beside it as a
    /// sliver.  A tolerance in proportion to the board's size, about a fifth of a nanometre
    /// for one 200 mm across, keeps finer gaps than KiCad does, and five nanometres, as this
    /// was, joins those it keeps.  (Our own choice; the format documents none.)
    inline constexpr double fillTolerance = 5e-7;

    /// One of a zone's stored `filled_polygon`s as copper, in the zone's frame, as its copper
    /// on its layer is drawn: each loop closed, and the bridges a file joins holes in by, and
    /// other jogs, taken out.
    [[nodiscard]] geo::BRep2d filledPart(const board::FilledPolygon& polygon);

    /// The holes drilled through `item` on the copper layer `layer` of the
    /// copper layers `stack`, as Board::holeShape() finds them, one for each
    /// part: the item's own (no child), or a footprint child's.
    [[nodiscard]] std::vector<std::pair<std::optional<std::size_t>, geo::BRep2d>> drilledHoles(const board::Item& item, const std::string& layer,
                                                                                             const std::vector<std::string>& stack);

    /// How wide and high the drill of `pad`, a child of `footprint`, is, in the pad's
    /// own axes, scaled as Board::holeShape() scales it.
    [[nodiscard]] Vector2d drillSize(const board::PadItem& pad, const board::FootprintInstanceItem& footprint);

    /// What `footprint`'s scale makes of a round drill, as Board::holeShape() scales one.
    [[nodiscard]] double drillScale(const board::FootprintInstanceItem& footprint);

    /// How `via` is protected on a board of format `version` with `setup`: by its own
    /// settings, else the board's, else not at all.  Before
    /// board::versions::viaProtectionDefaults only tenting is inherited.
    [[nodiscard]] board::ResolvedViaProtection viaProtection(const board::ViaItem& via, const std::optional<board::Setup>& setup, std::int64_t version);

    /// Whether a layer of a stackup is copper or a dielectric, which make up the board's
    /// thickness, rather than mask, paste or silkscreen.
    [[nodiscard]] bool stackupBody(const board::StackupLayer& layer);

    /// The thickness of a layer of a stackup, sections and all, if it gives it.
    [[nodiscard]] std::optional<double> stackupThickness(const board::StackupLayer& layer);

    /// The board's stored stackup, or with none stored its default: every foil 0.035 mm and
    /// each mask layer it enables 0.01 mm, the rest of its thickness (1.6 mm if it gives
    /// none) shared equally among the dielectrics, which from the front are core, prepreg,
    /// and so on, and the mask layers outside them all.
    [[nodiscard]] board::Stackup effectiveStackup(const Board& board, const std::vector<std::string>& stack);

    /// How far each copper layer of `stack` lies from each face of the board, by position
    /// in the stack, by the effective stackup: nothing at that face's own foil; from there,
    /// all of that foil, every dielectric on the way, and half of each inner foil passed or
    /// reached; and to the other face's, all of that too, so to its far side.  Empty if a
    /// stored stackup leaves out a thickness.
    struct LayerDepths {
        std::vector<double> fromFront;
        std::vector<double> fromBack;

        friend bool operator==(const LayerDepths&, const LayerDepths&) = default;
    };

    /// How deep each copper layer of `stack` is in `board`.
    [[nodiscard]] LayerDepths layerDepths(const Board& board, const std::vector<std::string>& stack);

    /// What a backdrill, tertiary drill or post-machining opens a hole up to.
    struct HoleOpenings {
        /// By position in the stack: the widest there, 0 for none.  Empty if nothing does.
        std::vector<double> onLayer;
        /// The widest any makes, on a copper layer or not.
        double largest = 0.0;
        /// Post-machining with no stackup to say how far in it reaches, so applied only
        /// to the layer at its own face.
        bool needsStackup = false;
    };

    /// The openings of `via`.  Post-machining reaches the layers nearer its face than its
    /// depth, as `depths` says, a countersink's angle narrowing it on the way and giving
    /// its depth if none is stated.
    [[nodiscard]] HoleOpenings holeOpenings(const board::ViaItem& via, const std::vector<std::string>& stack, const LayerDepths& depths);
    /// The openings of `pad`, scaled with `footprint` as a round drill is.
    [[nodiscard]] HoleOpenings holeOpenings(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const std::vector<std::string>& stack,
                                            const LayerDepths& depths);

    /// `hole`, with an opening of `diameter` on its centre.
    [[nodiscard]] geo::BRep2d openedHole(const geo::BRep2d& hole, double diameter);

    /// A hole through an item on a layer, as it is there.
    struct EffectiveHole {
        std::optional<std::size_t> child;
        geo::BRep2d shape;
        /// Whether something opens it up there beyond its primary drill.
        bool opened = false;
    };

    /// The holes through `item` on the copper layer `layer`, as drilledHoles() finds them,
    /// each opened up to what is there.
    [[nodiscard]] std::vector<EffectiveHole> effectiveHoles(const board::Item& item, const std::string& layer, const std::vector<std::string>& stack, const LayerDepths& depths);

    /// The rectangles round the symbol and the visible text of the barcode
    /// `item` (or the footprint child `child` of it) on `layer`, in board
    /// coordinates, turned with it: none when it is no barcode on that
    /// layer.
    [[nodiscard]] Result<std::vector<geo::BRep2d>> barcodeHulls(const Board& board, const board::Item& item, std::optional<std::size_t> child,
                                                                const std::string& layer, const Environment& environment);

    /// Where `graphic` is stored to be, in the frame of what holds it: the centre of an arc,
    /// circle or ellipse, and the start of anything else.
    [[nodiscard]] Point2d graphicPosition(const board::ShapeItem& graphic);

    /// `graphic`'s centre line or outline, before any stroke, in the frame of what holds it:
    /// a rectangle's from its stored start, a circle's from its end, a polygon's with its
    /// closing edge.
    [[nodiscard]] geo::BRep2d graphicPath(const board::ShapeItem& graphic);

    /// `graphic`'s connectivity anchors on the board, `holder` the frame of what holds it, in the
    /// specification's order.  Filled solid, its centre (a polygon's or rectangle's, the middle
    /// of its box); else a circle's points above, right of, below and left of its centre along
    /// the board's axes, an ellipse's major extremes then its minor ones, an arc's start, end
    /// and middle, a polygon's vertices and a rectangle's corners from its stored start.  A line
    /// or curve has its ends either way.
    [[nodiscard]] std::vector<Point2d> graphicAnchors(const board::ShapeItem& graphic, const Matrix3x3d& holder);

    /// The centre of each of `pad`'s declared lands, in `footprint`'s frame on the board: one for
    /// each copper layer of `stack` it lists, its padstack record's offset taken in, whether or
    /// not the land is taken off or a drill covers it.  Not deduplicated.
    [[nodiscard]] std::vector<Point2d> padLandCentres(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const std::vector<std::string>& stack);

    /// Whether `graphic` is an area to copper keeping clear of it, and not just its boundary
    /// or curve: a rectangle or polygon filled solid, or a circle or ellipse filled solid or
    /// hatched.
    [[nodiscard]] bool solidObstacle(const board::ShapeItem& graphic);

    /// One Edge.Cuts shape of a board: its edges in board coordinates (see
    /// graphicEdges()), its stroke width, and whether solidObstacle() says it is an area.
    struct EdgeCut {
        geo::BRep2d edges;
        double width = 0.0;
        bool filled = false;
        /// The shape: a top-level item, or a child of the footprint there.
        std::size_t item = 0;
        std::optional<std::size_t> child;
    };

    /// The board's own and its footprints' Edge.Cuts shapes.
    [[nodiscard]] std::vector<EdgeCut> edgeCuts(const Board& board);

    /// One thing wrong with a board's outline.
    struct OutlineFault {
        /// The Edge.Cuts shapes at fault, by position among those given to
        /// boardOutline(): one, the two that meet or that a run ends at, or for a board
        /// with no usable shapes, none.
        std::vector<std::size_t> cuts;
        /// Where: the two loose ends of a run that does not close, or else the place
        /// shapes meet, the least by x and then y.
        std::vector<Point2d> points;
        /// Where its marker is: for two shapes, the middle of where their boxes overlap if
        /// that has any width and height, and else midway between their nearest points.  For
        /// one shape, the least of `points`.  For no shape, nothing: see OutlineFault::cuts.
        Point2d marker;
        drc::OutlineCondition condition = drc::OutlineCondition::Open;
        /// For a run that does not close, the shapes at its two loose ends, start then end, one
        /// shape twice where it is at both, as the specification's diagnostic names them.
        std::vector<std::size_t> ends{};
        /// What the region leaves out for it: the run, the loop, or the two loops.
        geo::BRep2d path{};
    };

    /// How far apart the ends of a board outline's shapes may be and be joined.
    inline constexpr double outlineJoinGap = 0.01;
    /// How far apart the ends of a courtyard's shapes may be and be joined.
    inline constexpr double courtyardJoinGap = 0.02;

    /// A board's outline.
    struct BoardOutline {
        /// The region its closed loops with nothing wrong enclose, whatever is wrong with the
        /// rest: see boardRegion().  It is all of the outline only if there are no faults.
        geo::BRep2d region;
        std::vector<OutlineFault> faults;
    };

    /// The outline that the shapes `cuts`, as edgeCuts() gives them, make, ends within
    /// `joinGap` joined.  A fault for
    /// each run of edges that does not close, each loop that crosses itself or encloses
    /// no area, and each two loops that cross or are the same loop, and one if there is
    /// nothing to make an outline of.  Loops that only touch are no fault.  Where more than
    /// two ends meet, the loops are found whatever order `cuts` is in: of several ways round
    /// the one enclosing most, what is left of the others being runs that do not close.
    [[nodiscard]] BoardOutline boardOutline(const std::vector<EdgeCut>& cuts, double joinGap = outlineJoinGap);

    /// The first valid outline of `footprint`'s courtyard on `layer`, as a keepout takes it, in
    /// board coordinates: the first closed loop its graphics there make, joined as an outline's
    /// are, that encloses one region.  Empty if there is none.  With several, first by the
    /// earliest graphic in each, as KiCad's own order among them cannot be told from a file.
    [[nodiscard]] geo::BRep2d footprintCourtyard(const board::FootprintInstanceItem& footprint, const std::string& layer);

    /// The region `footprint`'s courtyard on `layer` encloses, in board coordinates: all the
    /// closed loops of its graphics there with nothing wrong, joined and nested as an outline's
    /// are (BoardOutline::region), holes and all.  Empty if there are none.
    [[nodiscard]] geo::BRep2d courtyardRegion(const board::FootprintInstanceItem& footprint, const std::string& layer);

    /// `footprint`'s graphics on the courtyard layer `layer`, as boardOutline() takes an
    /// outline's: their centre lines or outlines, whatever their stroke or fill, each naming
    /// the footprint as the top-level item `item` and itself as its child.
    [[nodiscard]] std::vector<EdgeCut> courtyardCuts(const board::FootprintInstanceItem& footprint, std::size_t item, const std::string& layer);

    /// The region the board's outline encloses, in board coordinates: its
    /// Edge.Cuts shapes (see edgeCuts()), closed shapes as they are and the
    /// rest joined end to end into loops where their ends meet within 0.01
    /// mm, by even-odd nesting (a loop inside another cuts it out, a loop
    /// inside that adds back).  Runs that do not close, loops crossing
    /// themselves and loops crossing each other are left out, so it is empty
    /// only when nothing else is there.
    [[nodiscard]] geo::BRep2d boardRegion(const Board& board);

    /// boardRegion() if nothing is wrong with the outline, and else empty: what zone
    /// fills are clipped to, as the specification has a fill not clipped at all, rather
    /// than to the loops that do close, when any contour is at fault.
    [[nodiscard]] geo::BRep2d clippingRegion(const Board& board);

}  // namespace qicad::detail
