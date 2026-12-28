/// @file
/// Internal: the core of design rule checking, which a request and the DesignRules
/// job share, and what its families of checks share.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/BoardText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Board/ZoneFills.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Nets.hpp"

namespace qicad {

    class Project;

    namespace detail {

        class DrcScope;
        struct DrcState;

        /// What a report was made from, for Board::isCurrent().
        struct DrcJob {
            std::uint64_t revision = 0;
            /// The fills it measured.  Copies share each zone's fill, so this holds
            /// only a map of them.
            board::ZoneFills fills;
        };

        /// What checking a board reads, all of it safe to read from other threads.
        struct DrcInputs {
            /// A job's copy of the board.
            const Board& board;
            /// Showing text as stored, with no board.
            const Environment& environment;
            const drc::RuleSet& rules;
            const ClearanceResolver& clearances;
            const ShownText& shown;
            const board::SpatialIndex& index;
            const board::ZoneFills& fills;
            drc::MeasuredFills measured = drc::MeasuredFills::Latest;
            /// Null for no way to stop; set once the result is no longer wanted.
            const std::atomic<bool>* stop = nullptr;
            /// Null for no one to tell.
            const drc::ProgressCallback* progress = nullptr;
            /// What stands from the last check, whose outcomes are taken over; null to check everything.
            const DrcScope* scope = nullptr;
            /// Where to keep what is found for the next check to build on; null not to.
            DrcState* keeping = nullptr;
        };

        /// The checks of `inputs.rules` applied to `inputs.board`; on being told to
        /// stop, an error, which is of no interest.
        [[nodiscard]] Result<drc::Report> checkBoard(const DrcInputs& inputs);

        /// The limits `project` gives, its absence giving none.
        [[nodiscard]] drc::Fallbacks fallbacksOf(const Project* project);

        /// A net's name with `{slash}` and the like as the characters they stand for.
        [[nodiscard]] std::string netNameDecoded(std::string_view name);

        /// A pad's principal layer, which no file stores: the first of all its layers, wildcards those
        /// of the board they match, by KiCad's canonical numeric layer IDs, which interleave copper and
        /// technical layers; a name with none after all that have one.  None for a pad on no layer.
        [[nodiscard]] std::optional<std::string> principalLayer(const board::PadItem& pad, const Board& board);

        /// The reference of the footprint that is `board`'s item `item`, as stored; "?" without one.
        [[nodiscard]] std::string footprintReference(const Board& board, std::size_t item);

        /// Whether `layer` is a non-copper layer that is part of the made board, as a
        /// physical clearance is held on: silkscreen, mask, paste or adhesive.
        [[nodiscard]] inline bool physicalLayer(std::string_view layer) noexcept {
            return layer.ends_with(".SilkS") || layer.ends_with(".Mask") || layer.ends_with(".Paste") || layer.ends_with(".Adhes");
        }

        /// Whether `zone` is a rule area rather than copper.
        [[nodiscard]] inline bool ruleArea(const board::ZoneItem& zone) {
            return zone.keepout.has_value() || (zone.placement && zone.placement->enabled);
        }

        /// The frame a zone's outline and fill are placed on the board by.
        [[nodiscard]] Matrix3x3d zoneFrame(const Board& board, const board::ItemReference& reference, const board::ZoneItem& zone);

        /// Whether a UUID's text stands for no item.
        [[nodiscard]] inline bool nilUuid(std::string_view text) noexcept {
            return text.empty() || text == "00000000-0000-0000-0000-000000000000";
        }

        /// What a footprint's pads say it is.
        enum class ImpliedType : char {
            None,
            Surface,
            Through,
        };

        /// Through-hole if any of `footprint`'s pads is plated through-hole, else surface-mount if any
        /// is a surface pad on copper, else nothing.  Connector pads, holes with no plating and pads
        /// made for something special (fiducials, heatsinks, castellated and mechanical pads) say nothing.
        [[nodiscard]] ImpliedType impliedTypeOf(const board::FootprintContent& footprint);

        /// The pad numbers of each of `footprint`'s net-tie groups.
        [[nodiscard]] std::vector<std::vector<std::string>> netTieGroups(const board::FootprintInstanceItem& footprint);

        /// A net's effective class: every class its assignments and patterns give it, as one.
        struct EffectiveNetClass {
            /// Its classes' names in priority order, joined with commas: one class's own name, or
            /// `Default` for a net no class is given to.
            std::string name;
            /// Its classes in priority order, `Default` last where it fills in a required setting
            /// none of the others has.
            std::vector<std::string> classes;
            /// The classes the net belongs to: `classes` without a `Default` that is
            /// there only to fill in a setting.
            std::vector<std::string> members;
            /// Each setting from the first of `classes` that has it; named `name`.
            project::NetClass settings;
            /// Which of `classes` each setting came from, by its key in the project file
            /// (`clearance`).
            std::map<std::string, std::string, std::less<>> from;
        };

        /// `net`'s effective class under `settings`, as the specification composes one, the
        /// classes in `assigned` (a schematic's own `Netclass` assignments) taking part beside
        /// the project's assignments and patterns.  *Net chains' classes do not take part.
        [[nodiscard]] EffectiveNetClass effectiveNetClass(const project::NetSettings& settings, const NetName& net,
                                                          const std::vector<std::string>& assigned = {});

        /// What a net's name says of a differential pair, as the specification recognises one: past
        /// any digits and underscores it ends with, a `+` or `P` makes it the positive net of the pair
        /// whose other net's name has `-` or `N` there instead, the rest the same, and the other way
        /// round.  It is a pair only if the board has both.
        struct PairName {
            std::string base;  ///< What comes before that character.
            bool positive = false;
            std::string partner;  ///< The other net's name.
        };

        /// None for a name that has none of those characters there, or nothing before it.
        [[nodiscard]] std::optional<PairName> pairName(std::string_view net);

        /// A `net_chain` of the board's `net_chains`, which this library keeps as it read it.
        struct NetChain {
            std::string name;
            /// Its member nets' names, in order.
            std::vector<std::string> members;
            /// The UUIDs of its terminal pads, none, one or two.
            std::vector<std::string> terminals;
        };

        /// The board's net chains, in order.  A member given by a legacy net code, which the board no
        /// longer numbers, is left out, and `warnings`, if given, says so.
        [[nodiscard]] std::vector<NetChain> netChainsOf(const Board& board, std::vector<Error>* warnings = nullptr);

        /// @name What the families of checks share
        /// @{

        /// A nanometre, the board's grid, in millimetres.
        inline constexpr double nanometre = 1e-6;
        /// Boundaries this close meet: rounding alone keeps them apart.
        inline constexpr double meeting = 1e-7;
        /// What arithmetic alone makes of the difference between lengths on the board's grid,
        /// which is no tolerance: far less than any distance between places on it.
        inline constexpr double arithmeticNoise = 1e-10;
        /// Copper sharing less area than this has none to show, in square millimetres:
        /// rounding along a shared edge leaves less, a micrometre of overlap along
        /// ten more.
        inline constexpr double leastOverlap = 1e-8;
        /// How many edges make a shape worth keeping a Measure of.
        inline constexpr std::size_t manyEdges = 32;

        /// `value`, in millimetres, as whole nanometres.
        [[nodiscard]] inline std::int64_t onGrid(double value) {
            return static_cast<std::int64_t>(std::llround(value / nanometre));
        }

        /// A length as the board holds one: a whole number of nanometres.
        [[nodiscard]] inline double quantized(double value) {
            return static_cast<double>(onGrid(value)) * nanometre;
        }

        /// How far apart two ordered boxes are, along the axis they are furthest
        /// apart on; less than zero if they overlap on both.
        [[nodiscard]] inline double gapBetween(const geo::Box2d& a, const geo::Box2d& b) {
            return std::max({a.start.x() - b.end.x(), b.start.x() - a.end.x(), a.start.y() - b.end.y(), b.start.y() - a.end.y()});
        }

        /// How an item takes part in comparing copper.
        enum class CopperKind {
            None,
            Track,
            /// A via or pad.
            Land,
            /// A copper shape or barcode.
            Graphic,
            /// Text, a text box, a dimension or a table: compared with fills alone.
            Text,
            Zone,
        };

        [[nodiscard]] CopperKind copperKind(const Board& board, const board::ItemReference& reference);

        /// Whether `glyph`, a glyph of an outline face as a resolved shape, has a stroke narrower
        /// than `minimum`, as `line_width` tests one.  Thinned on every side by half of it, with
        /// square corners, it has other than as many outer loops and holes as before, or, thickened
        /// again as far, its area is more than a tenth more or less than before.
        [[nodiscard]] bool glyphTooThin(const geo::BRep2d& glyph, double minimum);

        /// The text of the item at `reference` of `shown`, the top-level item as it is drawn;
        /// null if it holds none: a text, a text box, a field, a table's cell or a dimension's.
        [[nodiscard]] const qicad::Text* textOf(const board::Item& shown, const board::ItemReference& reference);

        /// The one layer the item at `reference` of `board` is placed on, if it has one.
        [[nodiscard]] std::optional<std::string> soleLayerOf(const Board& board, const board::ItemReference& reference);

        /// The UUID of an item, empty if it has none.
        [[nodiscard]] Uuid uuidOf(const Board& board, const board::ItemReference& reference);

        /// The table at `reference`, or holding the cell there; null if there is none.
        [[nodiscard]] const board::TableItem* tableAt(const Board& board, const board::ItemReference& reference);

        /// The net of an item that can have one, by name; empty if it has none.
        [[nodiscard]] std::string netOf(const Board& board, const board::ItemReference& reference);

        /// A zone with a fill on a layer, where that fill is: not always within
        /// its outline, where the spatial index has it, if it has since been edited.
        struct FilledZone {
            board::ItemReference reference;
            std::string net;
            geo::Box2d box;
        };

        [[nodiscard]] std::vector<FilledZone> filledZonesOn(const DrcInputs& inputs, const std::string& layer);

        /// Whether one of a zone's stored polygons is on `layer`.
        [[nodiscard]] bool fillOnLayer(const board::FilledPolygon& fill, const board::ZoneItem& zone, const std::string& layer);

        /// An item's copper on the layer being checked.
        struct LayerItem {
            CopperKind kind = CopperKind::None;
            geo::BRep2d shape;
            geo::Box2d box;
            std::size_t edges = 0;
            /// Of `shape`, for one of many edges, and the box of each of its loops.
            std::optional<geo::BRep2d::Measure> measure;
            std::vector<geo::Box2d> loopBoxes;

            LayerItem() = default;
            // A copy's `measure` is of its own `shape`, not of the original's.
            // Visual C++'s std::vector copies the maps of these in its elements
            // as it grows, since its std::map may throw when moved.
            LayerItem(const LayerItem& other)
                : kind(other.kind), shape(other.shape), box(other.box), edges(other.edges), measure(other.measure), loopBoxes(other.loopBoxes) {
                measureOwnShape();
            }
            LayerItem(LayerItem&& other) noexcept
                : kind(other.kind),
                  shape(std::move(other.shape)),
                  box(other.box),
                  edges(other.edges),
                  measure(std::move(other.measure)),
                  loopBoxes(std::move(other.loopBoxes)) {
                measureOwnShape();
            }
            LayerItem& operator=(LayerItem other) noexcept {
                kind = other.kind;
                shape = std::move(other.shape);
                box = other.box;
                edges = other.edges;
                measure = std::move(other.measure);
                loopBoxes = std::move(other.loopBoxes);
                measureOwnShape();
                return *this;
            }
            ~LayerItem() = default;

        private:
            void measureOwnShape() noexcept {
                if (measure) {
                    measure->setShape(shape);
                }
            }
        };

        /// By item.  A map, since `measure` points into its element.
        using LayerCopper = std::map<board::ItemReference, LayerItem>;

        /// What is on `layer`, copper or not, of the top-level items at `items`, by part.
        [[nodiscard]] LayerCopper copperOn(const DrcInputs& inputs, const std::string& layer, const std::vector<std::size_t>& items, std::vector<Error>& warnings);

        /// The bodies of the tables on `layer`, which physical checks and the board's edge take
        /// apart, where copperOn() has each whole.  A table's own, under its reference, is the
        /// whole of its outer rectangle and its border and separators' strokes; and each cell's,
        /// under the cell's reference, is the text in it.
        [[nodiscard]] LayerCopper tableBodiesOn(const DrcInputs& inputs, const std::string& layer, std::vector<Error>& warnings);

        /// A nearest point on each of two items, in the order of their marker.
        struct Nearest {
            Point2d first;
            Point2d second;
            double distance = 0.0;
        };

        /// The nearest points of the boundaries of `first` and `second`, if they
        /// come within `within`.
        [[nodiscard]] std::optional<Nearest> nearestBetween(const LayerItem& first, const LayerItem& second, double within);

        /// Whether `first` and `second` are in contact: their boundaries meeting, or
        /// a loop of one inside the other.  Boundaries that do not meet share area only
        /// in that second way: the boundary of what they share would otherwise have to
        /// be made of something.
        [[nodiscard]] bool inContact(const LayerItem& first, const LayerItem& second, const std::optional<Nearest>& nearest);

        /// `item`'s shape as far as anything within `box` can tell: without the loops
        /// that do not reach the box, as they wind round nothing in it.  So what a
        /// large fill shares with something small does not take all the fill's holes.
        [[nodiscard]] geo::BRep2d shapeWithin(const LayerItem& item, const geo::Box2d& box);

        /// The area `first` and `second` share, if they share any to speak of.
        [[nodiscard]] std::optional<geo::BRep2d> sharedArea(const LayerItem& first, const LayerItem& second);

        /// The area `first` and `second` share, if they share more than a boundary: in contact,
        /// and sharing area to speak of.
        [[nodiscard]] std::optional<geo::BRep2d> overlapOf(const LayerItem& first, const LayerItem& second);

        /// Whether `first` and `second` touch or overlap, which is how copper of one net connects:
        /// meeting at an edge or a point is enough.
        [[nodiscard]] bool touching(const LayerItem& first, const LayerItem& second);

        /// Whether a land has a hole: a loop turning against the whole.
        [[nodiscard]] bool hasHole(const geo::BRep2d& land);

        /// The outer loops of a land, those turning as the whole does: the land whole across its
        /// hole, as what connects takes it.
        [[nodiscard]] geo::BRep2d solidLand(const geo::BRep2d& land);

        /// How close two shapes come.
        struct Separation {
            double distance = 0.0;
            /// The nearest point on each; in contact, the one point of the marker for both.
            Point2d first;
            Point2d second;
            bool contact = false;
            /// What they share, in contact, if they share any to speak of.
            std::optional<geo::BRep2d> overlap;
        };

        /// How close `first` and `second` come, in contact or within `within`: where
        /// they touch or overlap as copper's are placed (see Board.hpp).
        [[nodiscard]] std::optional<Separation> separationOf(const LayerItem& first, const LayerItem& second, double within);

        /// A bound on what is measured, and what set it.
        struct Requirement {
            double value = 0.0;
            drc::RequirementSource source;
            std::optional<customRules::Severity> severity{};
        };

        /// `bound` as a requirement of a report.
        [[nodiscard]] inline Requirement requirementOf(const board::RuleBound& bound) {
            return {bound.value, {drc::RequirementSource::Kind::Rule, bound.rule}, bound.severity};
        }

        /// What set a clearance, as a report says it.
        [[nodiscard]] drc::RequirementSource sourceOf(const board::Clearance& clearance);

        /// Records on `violation`, a sizing check's of an item on `net` whose bound the board's
        /// setup set, the implicit net-class rule selected for it: named for the class that
        /// supplied `setting` (`via_diameter`), where one did.  An item with no net selects none,
        /// and a custom rule, where one is selected, is what set the bound.
        void selectNetClassRule(const DrcInputs& inputs, drc::Violation& violation, const std::string& net, std::string_view setting);

        /// A shape as measuring takes it: holes have few edges, so never a Measure.
        [[nodiscard]] LayerItem holeItem(geo::BRep2d shape);

        /// Where the item at `reference` is stored to be, on the board.
        [[nodiscard]] Point2d positionOn(const Board& board, const board::ItemReference& reference);

        /// What a via or plated through-hole pad at `reference` is on `layer` with no land
        /// there: its drill, as taking off a land does not take away what is measured there.
        [[nodiscard]] std::optional<LayerItem> drillOn(const DrcInputs& inputs, const std::vector<std::string>& stack, const board::ItemReference& reference, const std::string& layer);

        /// The part of `reference` at `point` on `layer`: of a zone's fill, which of its
        /// `filled_polygon`s holds it, or else is nearest.
        [[nodiscard]] drc::ItemPart partAt(const DrcInputs& inputs, const std::string& layer, const board::ItemReference& reference, const Point2d& point);

        /// Whether `land` covers or touches `point`.
        [[nodiscard]] bool landHolds(const LayerItem& land, const Point2d& point);

        /// Whether `fixture` is a footprint's graphic, and `other` a fill.
        [[nodiscard]] bool graphicAgainstFill(const LayerCopper& copper, const board::ItemReference& fixture, const board::ItemReference& other);

        /// The lands within which `other`'s copper may reach `fixture`, an item of a
        /// footprint, by the specification's two exceptions:
        ///  * A net tie: `fixture` a pad of a group or a copper shape of its footprint,
        ///    and `other` a track, routed arc or via on a net of a pad of that group,
        ///    within the land of a pad of the group on that net.  Entering the other
        ///    tied pad is not exempt, and nor is any other copper.
        ///  * A footprint's graphic against a fill: within the land of a pad of the
        ///    footprint on the fill's net, or of a pad tied to one.
        /// Anywhere else, nothing allows it.
        [[nodiscard]] std::vector<const LayerItem*> landsAllowing(const DrcInputs& inputs, const LayerCopper& copper, const board::ItemReference& fixture,
                                                                  const board::ItemReference& other);

        /// An item of a violation, and where on it.
        struct Participant {
            board::ItemReference reference;
            Uuid uuid;
            Point2d point;
            drc::ItemPart part{};
        };

        /// A marker of `check` at `point`: no layer, as these persist none, and the first
        /// four of `items`, in the order given, those with UUIDs.
        [[nodiscard]] drc::Marker markerOf(drc::Check check, const Point2d& point, std::span<const Uuid> items);

        /// A violation between two items, its marker's point `point`, on `layer` if on one.
        [[nodiscard]] drc::Violation pairViolation(const Board& board, drc::Check check, Severity severity, const Participant& first, const Participant& second,
                                                   const Point2d& point, const std::optional<std::string>& layer);

        /// A violation of one item, its marker's point the item's.
        [[nodiscard]] drc::Violation itemViolation(const Board& board, drc::Check check, Severity severity, const Participant& item);

        /// How a violation is reported.
        struct Reporting {
            Severity severity = Severity::Error;
            /// A rule's severity excludes it, whatever the project lists.
            bool excluded = false;
        };

        /// How a violation of `check` decided by a rule with severity `rule` is reported:
        /// a rule's severity decides for it, and else the check's.
        [[nodiscard]] Reporting reportingOf(const DrcInputs& inputs, drc::Check check, const std::optional<customRules::Severity>& rule);

        /// Marks `violation` as excluded where it is, and adds it to `found`.
        void finish(const DrcInputs& inputs, drc::Violation violation, bool excluded, std::vector<drc::Violation>& found);

        /// *Joins those of `found`, what was found comparing copper on `layer`, that are clearances
        /// along runs of track short of contact, one for each continuous stretch along which a run
        /// is too close to the same thing at the same requirement (drc::ClearanceStretches),
        /// leaving the rest as they are.  `copper` holds every item of those found.
        void joinClearanceStretches(const DrcInputs& inputs, const std::string& layer, const LayerCopper& copper, std::vector<drc::Violation>& found);

        /// *Takes out of a finished report what other findings in it already say: a hole
        /// clearance between two items a clearance or short is between, and of two holes each
        /// measured against the other's copper on one layer, the one with more clearance.  Done
        /// once every check is done, reading only what they found.
        void withoutRepeats(drc::Report& report);

        [[nodiscard]] bool stopped(const DrcInputs& inputs);
        [[nodiscard]] Error stoppedError();

        /// Told how many more things have been checked.
        using Advanced = std::function<void(std::size_t)>;

        /// Calls `visit` with each of `count` positions and where to add what it finds,
        /// shared among the threads a batch at a time, then adds it to `report`; false
        /// on being told to stop.
        [[nodiscard]] bool inBatches(const DrcInputs& inputs, drc::Report& report, std::size_t count,
                                     const std::function<void(std::size_t, std::vector<drc::Violation>&)>& visit, const Advanced& advanced);
        /// @}

        /// @name Openings in the solder mask, which the mask's and the silkscreen's checks share
        /// @{

        /// The mask's default expansion: the board's `pad_to_mask_clearance`, else 0.  A legacy project's
        /// `rules.solder_mask_clearance` is migrated into it on import, and is no fallback here.
        [[nodiscard]] double boardMaskMargin(const Board& board);

        /// Whether the top-level `item`, or one of its footprint's children, shows its copper through `mask`.
        [[nodiscard]] bool holdsExposing(const board::Item& item, const std::string& mask);

        /// The mask layer the track, routed arc or graphic `item`, or the child `child` of the footprint
        /// `item`, names besides its outer copper, which its copper shows through; none for anything else.
        [[nodiscard]] std::optional<std::string> exposedMaskOf(const board::Item& item, const std::optional<std::size_t>& child);
        /// That of the item at `reference`.
        [[nodiscard]] std::optional<std::string> exposedMaskOf(const Board& board, const board::ItemReference& reference);

        /// What the mask opens beyond the copper of the item at `reference`, on `mask`.  For a pad with a
        /// copper layer, or outer copper naming the mask, a `solder_mask_expansion` rule selected, its
        /// `opt` or else 0; else the item's own `solder_mask_margin`, for a pad else its footprint's, else
        /// boardMaskMargin().  For a pad on technical layers alone, 0, as it is the mask shape it stores.
        /// For a via, boardMaskMargin().
        [[nodiscard]] double maskMargin(const DrcInputs& inputs, const board::ItemReference& reference, const std::string& mask);
        /// The same of the top-level `item`, or its child `reference.child`, under `rules` (null for none),
        /// which know it as `reference`.
        [[nodiscard]] double maskMargin(const Board& board, const ClearanceResolver* rules, const board::Item& item, const board::ItemReference& reference,
                                        const std::string& mask);

        /// The opening `via` makes in the mask over the outer copper layer `copper`: none if it is tented
        /// there or does not reach it, else its land there grown by boardMaskMargin().
        [[nodiscard]] std::optional<geo::BRep2d> viaOpening(const Board& board, const board::ViaItem& via, const std::string& copper);

        /// The most any opening can reach beyond its copper, and at least 0.
        [[nodiscard]] double widestMaskMargin(const DrcInputs& inputs);

        /// Whether the item at `reference`, which the spatial index has on a mask layer, opens it: a
        /// pad, a graphic or text-like item.  A zone's opening is its stored fill, which the index
        /// does not place, so filledZonesOn() finds those; and outer copper naming the mask is in the
        /// index on its copper layer alone, so exposedMaskOf() finds that.
        [[nodiscard]] bool opensMask(const Board& board, const board::ItemReference& reference);

        /// The openings vias make in the mask of a side, `copper` its outer copper layer, as viaOpening()
        /// makes each.  None if `copper` is not in `stack`.
        [[nodiscard]] LayerCopper viaOpenings(const DrcInputs& inputs, const std::vector<std::string>& stack, const std::string& copper);

        /// The openings in `mask` of the top-level `items`: pads' lands there grown by maskMargin(),
        /// graphics, text and zones' stored fills as they are drawn there, and the copper on `copper`, the
        /// side's outer copper layer (empty for none), of tracks, routed arcs and graphics naming the mask,
        /// grown by maskMargin().
        [[nodiscard]] LayerCopper maskOpenings(const DrcInputs& inputs, const std::string& mask, const std::string& copper, const std::vector<std::size_t>& items,
                                               std::vector<Error>& warnings);

        /// How many footprints checkPadConstruction() has to look at.
        [[nodiscard]] std::size_t padConstructionWork(const DrcInputs& inputs);

        /// Checks how the board's pads are made, `padstack_invalid` and `padstack`, those
        /// `inputs.rules` lists; false on being told to stop.
        [[nodiscard]] bool checkPadConstruction(const DrcInputs& inputs, const std::vector<std::string>& stack, drc::Report& report, const Advanced& advanced);

        /// The checks of a board's drilled holes: see "checking design rules" in Board.hpp.
        class HoleChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            HoleChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~HoleChecks();

            /// How many comparisons and items are to be checked.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Compares the holes through `layer` with `copper`, which holds the copper of
            /// those items there; false on being told to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Compares the holes with what is on other layers and with each other, and
            /// checks what needs no other copper; false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of a board's edge: see "checking design rules" in Board.hpp.
        class EdgeChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            EdgeChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~EdgeChecks();

            /// How many items and holes are to be checked.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Compares the copper on `layer`, which `copper` holds of those items, with the
            /// board's edge; false on being told to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Compares the holes with the board's edge, and checks what needs no copper;
            /// false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// `copper_sliver`: see "checking design rules" in Board.hpp.
        class SliverChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            SliverChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~SliverChecks();

            /// How many layers are to be scanned.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack: all of it, or none where the layer is not to be scanned again.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Takes what checkRest() needs of the copper on `layer`, which `copper` holds.
            void collectOn(std::size_t layer, const LayerCopper& copper) const;

            /// Scans the copper collected, its layers side by side, for slivers; false on being
            /// told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// `physical_clearance`: see "checking design rules" in Board.hpp.
        class PhysicalChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to compare, if `inputs.rules` lists the check and a rule
            /// asks for it, on the copper layers `stack`.  Both must outlive this.
            PhysicalChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~PhysicalChecks();

            /// How many pairs are to be compared.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Compares what `copper` holds of those items on `layer`; false on being told
            /// to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Compares what is on the layers that are not copper; false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of one item at a time: see "checking design rules" in Board.hpp.
        class ItemChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            ItemChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~ItemChecks();

            /// How many items and comparisons are to be checked.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Looks at what `copper` holds of those items on `layer`: what a via connects to,
            /// what is in a keepout, and how pads connect to fills; false on being told to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Checks what needs no copper, and reports what the layers found of vias; false
            /// on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of how the board's copper connects: see "checking design rules" in
        /// Board.hpp.
        class ConnectivityChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            ConnectivityChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~ConnectivityChecks();

            /// How many comparisons, track ends, parts of fills, thermal reliefs and nets are
            /// to be checked.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position
            /// in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Whether there is anything to look at on `layer`, which there can be with no
            /// item's copper needed: the parts of fills come from the fills themselves.
            [[nodiscard]] bool worksOn(std::size_t layer) const;

            /// Looks at what `copper` holds of those items on `layer`: what connects to what,
            /// which track ends meet nothing, which parts of fills reach nothing of their net,
            /// and how many spokes thermal reliefs have; false on being told to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Reports what the layers found of track ends, and the items of each net left
            /// apart from the rest of it; false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of footprints' courtyards: see "checking design rules" in Board.hpp.
        /// They need no copper, so do all they do in checkRest().
        class CourtyardChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to do for those of the checks `inputs.rules` lists, on
            /// the copper layers `stack`.  Both must outlive this.
            CourtyardChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~CourtyardChecks();

            /// How many footprints, pairs of courtyards and holes in courtyards are to be
            /// checked.
            [[nodiscard]] std::size_t total() const noexcept;

            /// Checks the courtyards; false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of the silkscreen: see "checking design rules" in Board.hpp.  They
        /// need no copper, so do all they do in checkRest().
        class SilkscreenChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to compare for those of the checks `inputs.rules` lists,
            /// on the copper layers `stack`.  Both must outlive this.
            SilkscreenChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~SilkscreenChecks();

            /// How many pairs and items are to be compared.
            [[nodiscard]] std::size_t total() const noexcept;

            /// Compares the silkscreen with itself, the mask's openings and the board's edge;
            /// false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of the solder mask, `solder_mask_bridge`: see
        /// "checking design rules" in Board.hpp.  They draw what they need themselves, so do all they
        /// do in checkRest().
        class MaskChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Finds what there is to compare, if `inputs.rules` lists the check, on the copper layers
            /// `stack`.  Both must outlive this.
            MaskChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~MaskChecks();

            /// How many openings and pairs of them are to be looked at.
            [[nodiscard]] std::size_t total() const noexcept;

            /// Finds what each opening exposes, which openings meet and which come too close; false on
            /// being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of how long nets' routes are, how many vias they have, and how differential
        /// pairs keep together: see "checking design rules" in Board.hpp.
        class LengthChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// Why `check` cannot be run from a board's files, if it is one of the checks of routes
            /// that need what no file holds: tuning profiles' geometry and creepage.
            [[nodiscard]] static std::optional<drc::Unavailability> unavailability(drc::Check check) noexcept;

            /// Finds the routes the rules select, and where differential pairs could run together, for
            /// those of the checks `inputs.rules` lists, on the copper layers `stack`.  Both must
            /// outlive this.
            LengthChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~LengthChecks();

            /// How many lands holding part of a track or a via, stretches of pairs, routes, chains and
            /// pairs are to be looked at.
            [[nodiscard]] std::size_t total() const noexcept;

            /// The top-level items whose copper compareOn() needs on `layer`, a position in the stack.
            [[nodiscard]] std::vector<std::size_t> itemsOn(std::size_t layer) const;

            /// Finds how much of each track on `layer` lies in the lands of pads and vias, which pads
            /// there hold a via, and which stretches of pairs there have other copper between them,
            /// from `copper`, which holds those items' copper there; false on being told to stop.
            [[nodiscard]] bool compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const;

            /// Measures each route, chain and pair, finds where chains run off their return paths,
            /// and which net classes name tuning profiles the project has not got; false on being
            /// told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };

        /// The checks of footprints, text and layers that look at one item at a time and need no
        /// geometry: see "checking design rules" in Board.hpp.  They do all they do in checkRest().
        class StandaloneChecks {
        public:
            /// Whether `check` is one of these.
            [[nodiscard]] static bool covers(drc::Check check) noexcept;

            /// For those of the checks `inputs.rules` lists, on the copper layers `stack`.  Both
            /// must outlive this.
            StandaloneChecks(const DrcInputs& inputs, const std::vector<std::string>& stack);
            ~StandaloneChecks();

            /// How many top-level items are to be looked at.
            [[nodiscard]] std::size_t total() const noexcept;

            /// Looks at each item; false on being told to stop.
            [[nodiscard]] bool checkRest(drc::Report& report, const Advanced& advanced) const;

        private:
            struct Data;
            std::unique_ptr<Data> _data;
        };
        /// @}

    }  // namespace detail

}  // namespace qicad
