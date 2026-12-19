/// @file
/// The electrical clearance between copper items of a board, under its
/// project's net classes and its custom design rules.
#pragma once

#include <compare>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"

namespace qicad {

    class Board;
    class CustomRules;
    struct ProjectContext;
    struct Environment;

    namespace detail {
        struct ClearanceData;
    }  // namespace detail

    namespace drc {
        struct Fallbacks;
    }  // namespace drc

    namespace board {

        /// An item of a board: a top-level item (an index into its `items`),
        /// or a child of a footprint there (an index into the footprint's
        /// `items`), or a cell of a table that is either (an index into its
        /// `cells`).
        struct ItemReference {
            std::size_t item = 0;               ///< The index of the top-level item.
            std::optional<std::size_t> child;   ///< The index of the footprint's child.
            std::optional<std::size_t> cell{};  ///< The index of the table's cell.

            friend bool operator==(const ItemReference&, const ItemReference&) = default;
            friend auto operator<=>(const ItemReference&, const ItemReference&) = default;
        };

        /// What a clearance was taken from.
        enum class ClearanceSource {
            Zone,       ///< A zone's `connect_pads` clearance, or the project's zone default.
            NetClass,   ///< The net class of one of the items.
            Pad,        ///< A pad's own clearance (on the layer, for a padstack).
            Footprint,  ///< The clearance of the footprint a pad is in.
            Rule,       ///< A custom rule's `clearance` constraint.
            Board,      ///< The project's board minimum clearance.
            NetTie,     ///< Two items of one net-tie footprint: the clearance is 0.
            None,       ///< Nothing set one: the clearance is 0.
        };

        /// A clearance, and where it came from.
        struct Clearance {
            double value = 0.0;                              ///< mm; a rule may make it negative.
            ClearanceSource source = ClearanceSource::None;  ///< What it was taken from.
            /// The rule's name, for ClearanceSource::Rule; for
            /// ClearanceSource::NetClass, the name of the net class whose clearance it is.
            std::string rule;
            /// The rule's `severity`, for ClearanceSource::Rule, if it gives one.
            std::optional<customRules::Severity> severity{};

            friend bool operator==(const Clearance&, const Clearance&) = default;
        };

        /// The clearance a zone keeps from one item on one of its layers.
        struct ZoneClearance {
            ItemReference item;   ///< The item it keeps clear of.
            std::string layer;    ///< The layer it does so on.
            Clearance clearance;  ///< How far.

            friend bool operator==(const ZoneClearance&, const ZoneClearance&) = default;
        };

        /// One bound the custom rules give a constraint.
        struct RuleBound {
            /// In the constraint's unit: millimetres, or a plain number for
            /// `hole_aspect_ratio`, `microvia_stack_depth`, `track_angle` and `via_count`.
            /// A length a rule gives as a time is not taken (see warnings()).
            double value = 0.0;
            std::string rule;                                 ///< The rule's name.
            std::optional<customRules::Severity> severity{};  ///< The rule's `severity`, if it gives one.

            friend bool operator==(const RuleBound&, const RuleBound&) = default;
        };

        /// The `min`, `opt` and `max` the custom rules give a constraint, each from the
        /// last matching rule giving it, as a later rule replaces only what it states.
        struct RuleBounds {
            std::optional<RuleBound> min;  ///< The least allowed, if a rule gives one.
            std::optional<RuleBound> opt;  ///< The value preferred, if a rule gives one.
            std::optional<RuleBound> max;  ///< The most allowed, if a rule gives one.

            /// Whether a rule was selected at all, which replaces what would otherwise
            /// apply whichever of them it states.
            [[nodiscard]] bool selected() const noexcept { return min || opt || max; }

            friend bool operator==(const RuleBounds&, const RuleBounds&) = default;
        };

        /// The one rule giving a constraint that selects an item, with all it gives: what the
        /// checks of routes group items by, as their "parent rule".
        struct SelectedRule {
            /// Its place among the rules applied, which tells apart two rules of one name.
            std::size_t index = 0;
            std::string rule;                                 ///< Its name.
            std::optional<customRules::Severity> severity{};  ///< Its `severity`, if it gives one.
            std::optional<double> min;                        ///< The least it allows, if it gives one.
            std::optional<double> opt;                        ///< The value it prefers, if it gives one.
            std::optional<double> max;                        ///< The most it allows, if it gives one.
            /// Whether its values are times, in picoseconds, rather than lengths in millimetres.
            bool time = false;
            /// `skew`'s `(within_diff_pairs)`.
            bool withinDifferentialPairs = false;
            /// `return_path`'s layer, and the pattern its zones' nets must match, if it gives one.
            std::string referenceLayer{};
            std::optional<std::string> referenceNet{};  ///< The pattern `return_path`'s zones' nets must match, if it gives one.

            friend bool operator==(const SelectedRule&, const SelectedRule&) = default;
        };

        /// A rule found by a constraint that gives no value.
        struct RuleMatch {
            std::string rule;                                 ///< The rule's name.
            std::optional<customRules::Severity> severity{};  ///< The rule's `severity`, if it gives one.

            friend bool operator==(const RuleMatch&, const RuleMatch&) = default;
        };

        /// An assertion that does not hold of an item.
        struct BrokenAssertion {
            std::string expression;  ///< As the rule gives it.
            RuleMatch rule;          ///< The rule it is of.

            friend bool operator==(const BrokenAssertion&, const BrokenAssertion&) = default;
        };

    }  // namespace board

    /// The clearances between the copper items of a board: tracks, track
    /// arcs, vias, pads, zones other than rule areas, and shapes, text, text
    /// boxes, barcodes, dimensions and tables on copper layers, on the board or
    /// in a footprint.
    /// Built once for a board, it holds what every lookup needs (each item's
    /// net, net class and layers, compiled rules, a spatial index), so that
    /// lookups do not repeat that work.  The board, the environment's
    /// project and the rules must outlive it, unchanged; the environment
    /// itself is copied.
    ///
    /// The clearance of two items on a copper layer both are on is the first
    /// of these that applies (the specification's order; conventions of this
    /// library where it is silent are marked *):
    ///  1. *Two items of one footprint with `net_tie_pad_groups`, each a pad
    ///     listed in the same group or a copper shape of that footprint
    ///     (groups list pad numbers separated by commas or spaces): 0.
    ///  2. A pad's override: *its padstack layer's clearance on that layer,
    ///     else its own `clearance`, else its footprint's; the larger of the
    ///     two items' overrides, raised to the board minimum.
    ///  3. The `clearance` constraint of the last custom rule whose layer
    ///     selector takes the layer and whose condition holds with the items
    ///     as A and B in either order.  A rule without `min` sets nothing.
    ///  4. The larger of the two items' net class clearances (a net class
    ///     without one falls back on "Default"'s; against an item with a net,
    ///     an item without one brings no net class), raised to a zone's
    ///     `connect_pads` clearance (else the project's
    ///     `defaults.zones.min_clearance`, else the built-in 0.5 mm) and then
    ///     to the board minimum (the project's `rules.min_clearance`, 0
    ///     without it).
    ///
    /// *In conditions, `Net` is a net's position among the board's nets()
    /// counting from 1, the unconnected net "" being 0.
    ///
    /// Items on the same net (other than the unconnected net "") need no
    /// clearance.  Conditions call functions this library cannot evaluate
    /// (areas, courtyards, `fromTo`, `isStackedVia`) as
    /// undefined, so false: warnings() lists the rules that do, and rules
    /// left unexpanded or with a value that is not a fixed length, which are
    /// skipped.  `length` and `skew` may give times instead, in `ps` or `fs`,
    /// but not both in one constraint.
    ///
    /// `inDiffPair(pattern)` holds of an item whose net is one of a
    /// differential pair, as Board.hpp says the specification recognises one,
    /// whose base name matches `pattern`.  `isCoupledDiffPair()`, of `AB` or
    /// *of either item, holds of two items on the two nets of one pair; tested
    /// of one item alone, as `length` and `skew` are, of an item on either net
    /// of a pair.  `inNetChain(pattern)` holds of an item whose net is a member of
    /// a net chain whose name matches `pattern`, the last record naming a net
    /// deciding its chain; `hasNetChain()` of one in any; and
    /// `inNetChainClass(pattern)` of one whose chain the project's
    /// `net_chain_classes` maps to a class matching `pattern`.
    class ClearanceResolver {
    public:
        /// The clearances of `board` under `environment.project` (none: no
        /// net classes or zone defaults) and `rules` (none: no custom rules).
        ClearanceResolver(const Board& board, const Environment& environment, const CustomRules* rules);
        /// The clearances of `board` under the project and rules of `context`.
        ClearanceResolver(const Board& board, const ProjectContext& context);

        /// The clearances of `board` under `fallbacks` in place of what a project
        /// gives, and `rules` (none: no custom rules).  `environment` is for what
        /// else conditions ask, such as a footprint's component classes.
        ClearanceResolver(const Board& board, const Environment& environment, const drc::Fallbacks& fallbacks, const CustomRules* rules);
        /// The clearances of `board` under `fallbacks` in place of the project's, and the rules of
        /// `context`.
        ClearanceResolver(const Board& board, const ProjectContext& context, const drc::Fallbacks& fallbacks);

        // A temporary board would be gone before the first lookup.
        ClearanceResolver(const Board&& board, const Environment& environment, const CustomRules* rules) = delete;
        ClearanceResolver(const Board&& board, const ProjectContext& context) = delete;
        ClearanceResolver(const Board&& board, const ProjectContext& context, const drc::Fallbacks& fallbacks) = delete;
        ClearanceResolver(const Board&& board, const Environment& environment, const drc::Fallbacks& fallbacks, const CustomRules* rules) = delete;

        ClearanceResolver(ClearanceResolver&&) noexcept;
        ClearanceResolver& operator=(ClearanceResolver&&) noexcept;
        ~ClearanceResolver();

        /// The copper items, in board order (a footprint's children after it).
        [[nodiscard]] const std::vector<board::ItemReference>& copperItems() const noexcept;

        /// The clearance between `a` and `b` on `layer`; none when either is
        /// not a copper item on that layer, when they are the same item, or
        /// when they are on the same net.
        [[nodiscard]] std::optional<board::Clearance> clearance(const board::ItemReference& a, const board::ItemReference& b, const std::string& layer) const;

        /// The clearance `item` keeps on `layer` from copper that brings no
        /// clearance of its own: as for a pair with no override or rule
        /// (step 4), its net class's raised to a zone's own clearance and the
        /// board minimum.  None when `item` is not a copper item on that
        /// layer.
        [[nodiscard]] std::optional<board::Clearance> ownClearance(const board::ItemReference& item, const std::string& layer) const;

        /// @name Physical and other separations
        ///
        /// The other constraints of the custom rules: `physical_clearance`,
        /// `hole_clearance`, `physical_hole_clearance`, `edge_clearance`,
        /// `thermal_relief_gap` and `thermal_spoke_width` (lengths, a rule's
        /// `min`, or `opt` for spoke widths), and `zone_connection`.  A pair
        /// takes the value of the last rule giving the constraint whose layer
        /// selector takes the layer and whose condition holds with the items
        /// as A and B in either order, as `clearance` rules are found; the
        /// items need not be on the layer.  Besides the copper items,
        /// Edge.Cuts and Margin shapes are known, for `edge_clearance`.
        /// @{

        /// The value the rules give the length constraint `type` for `a` and
        /// `b` on `layer`; none when no rule matches, or either is no item
        /// the resolver knows.
        [[nodiscard]] std::optional<double> ruleValue(customRules::ConstraintType type, const board::ItemReference& a, const board::ItemReference& b,
                                                      const std::string& layer) const;
        /// The connection the rules' `zone_connection` gives `a` and `b` on
        /// `layer`, as ruleValue() finds it.
        [[nodiscard]] std::optional<customRules::ZoneConnection> ruleConnection(const board::ItemReference& a, const board::ItemReference& b,
                                                                                const std::string& layer) const;
        /// The largest value the rules give any of those length constraints.
        [[nodiscard]] double largestRuleValue() const noexcept;
        /// @}

        /// @name Bounds that checks measure by
        ///
        /// The bounds of the constraints checks measure by: `hole_clearance`,
        /// `physical_hole_clearance`, `physical_clearance`, `edge_clearance`, `hole_to_hole`,
        /// `hole_size`, `hole_aspect_ratio`, `annular_width`, `via_diameter`,
        /// `microvia_stack_depth`, `track_width`, `track_segment_length`, `track_angle`,
        /// `text_height`, `text_thickness`, `connection_width`, `courtyard_clearance`,
        /// `silk_clearance`, `solder_mask_expansion`, `solder_paste_abs_margin` and
        /// `solder_paste_rel_margin` (their `opt`) and `min_resolved_spokes` (a count, its `min`).  Besides the copper items, a drilled pad with no copper is known here, as are a
        /// table's cells, and if a rule gives `physical_clearance`, `physical_hole_clearance`,
        /// `silk_clearance` or `bridged_mask`,
        /// whatever is on a non-copper physical layer (see detail::physicalLayer()); and if a rule
        /// gives `text_height`,
        /// `text_thickness`, `disallow` or `assertion`, every item on any layer, rule areas and
        /// hidden footprint text too.  A footprint may be either of a pair, by its courtyard, or an
        /// item alone.
        /// @{

        /// The bounds the rules give the constraint `type` for `item` alone on `layer`,
        /// each rule's layer selector taking the layer and its condition holding with the
        /// item as A; none set for an item the resolver does not know.  `layer` empty is
        /// a test made without a layer, for which a rule selecting any layer the board
        /// has is taken, as there is none under test for its selector to refuse.
        [[nodiscard]] board::RuleBounds ruleBounds(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const;
        /// As ruleBounds() for one item, for `a` and `b` in either order.
        [[nodiscard]] board::RuleBounds ruleBounds(customRules::ConstraintType type, const board::ItemReference& a, const board::ItemReference& b,
                                                   const std::string& layer) const;
        /// The largest bound the rules give the constraint `type`; none if none does.
        [[nodiscard]] std::optional<double> largestRuleValue(customRules::ConstraintType type) const;
        /// Each positive `min` the rules give the constraint `type`, once, least first.
        [[nodiscard]] std::vector<double> ruleMinimums(customRules::ConstraintType type) const;
        /// @}

        /// @name Constraints without bounds
        ///
        /// What gives no bounds to measure by: `disallow`, `assertion`, `via_dangling` and
        /// `bridged_mask`.  An
        /// item is tested on each layer it is on, and with none if it is on none the resolver
        /// knows, as far as the first that the rule's layer selector and condition take.
        /// @{

        /// Whether a rule that can be applied gives the constraint `type`.
        [[nodiscard]] bool hasRule(customRules::ConstraintType type) const noexcept;

        /// The last rule whose `disallow` lists `kind` and that selects `item`, if any.  A rule
        /// listing other kinds says nothing of this one, so does not replace an earlier one.
        [[nodiscard]] std::optional<board::RuleMatch> disallowing(customRules::ItemKind kind, const board::ItemReference& item) const;

        /// The last rule giving the constraint `type` that selects `item`, if any.
        [[nodiscard]] std::optional<board::RuleMatch> ruleSelecting(customRules::ConstraintType type, const board::ItemReference& item) const;
        /// The last rule giving the constraint `type` that selects `item`, tested once, on `layer`, and
        /// what it gives, if there is one.  A rule whose value cannot be used is not among them (see
        /// warnings()).
        [[nodiscard]] std::optional<board::SelectedRule> selectedRule(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const;
        /// As ruleSelecting() for `item` tested on `layer` alone, whatever layers it is on.
        [[nodiscard]] std::optional<board::RuleMatch> ruleSelecting(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const;

        /// The assertions of the rules selecting `item` that do not hold of it, in the rules'
        /// order, each once.  One that calls, or whose rule selects by, a function this library
        /// cannot evaluate is not tested: warnings() names it and the function.
        [[nodiscard]] std::vector<board::BrokenAssertion> brokenAssertions(const board::ItemReference& item) const;

        /// Whether the rules give assertions, and none of them can be tested.
        [[nodiscard]] bool assertionsUntestable() const noexcept;

        /// Whether `a` and `b` are tied: of one footprint with `net_tie_pad_groups`,
        /// each a pad listed in the same group or a copper shape of that footprint.
        [[nodiscard]] bool netTied(const board::ItemReference& a, const board::ItemReference& b) const;

        /// The clearance `zone` keeps from each copper item on another net
        /// that is near enough on one of its layers for any clearance to
        /// matter (its bounding box within the largest clearance of the
        /// zone's outline's), by layer in stack order then by item.  Empty
        /// when `zone` is no copper zone.
        [[nodiscard]] std::vector<board::ZoneClearance> zoneClearances(const board::ItemReference& zone) const;

        /// zoneClearances() of every copper zone, in board order.
        [[nodiscard]] std::vector<std::pair<board::ItemReference, std::vector<board::ZoneClearance>>> zoneClearances() const;

        /// The largest clearance any pair of items can have.
        [[nodiscard]] double largestClearance() const noexcept;

        /// What could not be taken into account, each naming its rule.
        [[nodiscard]] const std::vector<Error>& warnings() const noexcept;
        /// @}

    private:
        std::unique_ptr<detail::ClearanceData> _data;
    };

}  // namespace qicad
