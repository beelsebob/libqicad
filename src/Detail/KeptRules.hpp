/// @file
/// Internal: what the DesignRules job keeps of a check for the next one to build on, so
/// that after an edit only what the edit could change is checked again.
///
/// Each family of checks works through lists: pairs of items, items near the edge, layers to
/// scan.  What each entry of a list came to is kept by the items it is of.  At the next
/// check the lists are made afresh, and an entry whose items are as they were, with nothing
/// changed near enough to matter to it, stands: what it came to before is taken over, and
/// only the others are looked at.  So an entry is either checked again or taken over, never
/// both, and one whose items have gone is on no list.  What is found by looking across
/// entries (stretches of clearance, repeats, islands, what joins a net) is worked out from all
/// of them each time.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/BoardText.hpp"
#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Board/ZoneFills.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BoxTree.hpp"

namespace qicad::detail {

    /// The lists whose outcomes are kept.
    enum class RuleWork : unsigned char {
        Copper,
        HoleAndCopper,
        HoleAndOther,
        HolePair,
        Edge,
        Physical,
        PhysicalWithin,
        PhysicalOther,
        ViaConnection,
        Keepout,
        Necks,
        Text,
        FootprintInKeepout,
        Connection,
        TrackEnds,
        Thermal,
        Courtyards,
        HoleInCourtyard,
        Silkscreen,
        SilkscreenOpening,
        SilkscreenEdge,
        SilkscreenTarget,
        MaskOwn,
        MaskReach,
        MaskPair,
        Slivers,
    };

    /// What an entry of a list is of: two items, or one twice.
    struct WorkKey {
        board::ItemReference a;
        board::ItemReference b;

        friend bool operator==(const WorkKey&, const WorkKey&) = default;
        friend auto operator<=>(const WorkKey&, const WorkKey&) = default;
    };

    /// What an entry came to.
    struct Outcome {
        /// Null for no violations.
        std::shared_ptr<const std::vector<drc::Violation>> violations;
        /// What else its list notes of it, 0 where that is nothing.
        std::int64_t value = 0;
    };

    /// The outcomes of one list, leaving out those with neither violations nor a value.
    class Outcomes {
    public:
        void add(const WorkKey& key, Outcome outcome) { _entries.emplace_back(key, std::move(outcome)); }

        /// Makes it ready to look in, once all are added.
        void sort();

        /// Null for an entry that came to nothing, or was not there.
        [[nodiscard]] const Outcome* find(const WorkKey& key) const;

    private:
        std::vector<std::pair<WorkKey, Outcome>> _entries;
    };

    /// What one check leaves for the next.
    struct DrcState {
        std::shared_ptr<const Board> board;
        ShownText shown;
        board::SpatialIndex index;
        board::ZoneFills fills;
        /// By list and layer, "" for a list of no layer.
        std::map<std::pair<RuleWork, std::string>, Outcomes> outcomes;
    };

    /// What of a board stands since the check that left a DrcState.
    class DrcScope {
    public:
        /// An entry as it was: under what key, and whether a fill it is of has changed elsewhere.
        struct Was {
            WorkKey key;
            bool refilled = false;
        };

        /// What stands of `now` since `state`, made under the same rules, environment and
        /// project; null where so much could have changed that all is to be checked:
        ///  * Anything but the items: the layers, the setup, the title block.
        ///  * An item this library does not read, as net chains are: it could say anything.
        ///  * Under custom rules, which can look at them, the nets, a group, or a footprint
        ///    when component classes come from the sheets of all the board's footprints.
        ///  * Items that stand, but in another order.
        ///  * An item that could be anywhere.
        ///  * Most of the board.
        [[nodiscard]] static std::unique_ptr<const DrcScope> between(const DrcState& state, const DrcInputs& now);

        /// Whether the item at `reference` is as it was, and all of its lands there as they were.
        [[nodiscard]] bool stands(const board::ItemReference& reference) const { return !_changed[reference.item]; }

        /// Whether nothing on Edge.Cuts or Margin has changed.
        [[nodiscard]] bool edgeStands() const noexcept { return _edgeStands; }

        /// Whether the item at `reference` is no zone whose fill on `layer` has changed.
        [[nodiscard]] bool fillStands(const board::ItemReference& reference, const std::string& layer) const { return !changeOf(reference, layer); }

        /// Whether anything on `layer` within `box` has changed, come or gone.
        [[nodiscard]] bool disturbed(const std::string& layer, const geo::Box2d& box) const;

        /// Whether nothing at all on `layer` has changed, come or gone.
        [[nodiscard]] bool layerStands(const std::string& layer) const { return !_disturbed.contains(layer); }

        /// The pair of `a` on `layerA` and `b` on `layerB` as it was, if it stands: both items as
        /// they were, and neither near where the fill of the other has changed.
        [[nodiscard]] std::optional<Was> was(const board::ItemReference& a, const std::string& layerA, const board::ItemReference& b,
                                             const std::string& layerB) const;

        /// `reference`, of an item that was there, as it was then.
        [[nodiscard]] board::ItemReference before(board::ItemReference reference) const {
            reference.item = _before[reference.item];
            return reference;
        }

        /// Which `filled_polygon` the one at `polygon` of the zone at `reference` was: the one it
        /// shares outline with, where neither shares any with another.
        [[nodiscard]] std::optional<std::size_t> partBefore(const board::ItemReference& reference, const std::string& layer, std::size_t polygon) const;

        /// What the entry of `work` on `layer` under `key` came to; null for nothing.
        [[nodiscard]] const Outcome* find(RuleWork work, const std::string& layer, const WorkKey& key) const;

        /// `violations`, of items that stand, with those items where they are now.
        [[nodiscard]] std::shared_ptr<const std::vector<drc::Violation>> carried(const std::shared_ptr<const std::vector<drc::Violation>>& violations) const;

    private:
        /// How the fill of a zone that stands has changed on one layer.
        struct FillChange {
            /// Around everywhere it differs.
            std::vector<geo::Box2d> boxes;
            /// By polygon: which it was.
            std::map<std::size_t, std::size_t> partBefore;
            /// By item: whether it is near enough to one of `boxes` for anything to measure.
            std::vector<char> near;
        };

        explicit DrcScope(const DrcState& state) : _state(state) {}

        [[nodiscard]] const FillChange* changeOf(const board::ItemReference& reference, const std::string& layer) const;

        /// How `now` differs from `then`, polygons of a zone's fill, those on `layer`.
        [[nodiscard]] static std::optional<FillChange> fillChange(const board::ZoneFills::Zone* then, const board::ZoneFills::Zone* now,
                                                                  const board::ZoneItem& zone, const std::string& layer, const Matrix3x3d& frame);

        const DrcState& _state;
        /// By item: whether it has changed, and where it was.
        std::vector<char> _changed;
        std::vector<std::size_t> _before;
        /// By where it was: where it is, for one that stands.
        std::vector<std::size_t> _now;
        bool _moved = false;
        bool _edgeStands = true;
        std::map<std::pair<board::ItemReference, std::string>, FillChange> _fills;
        /// By layer, around all that has changed there.
        std::map<std::string, geo::BoxTree<2, double>> _disturbed;
    };

    /// A list of work, and which of its entries stand from the last check.
    class KeptWork {
    public:
        /// The entry at a position as it was, if it stands.
        using Finder = std::function<std::optional<DrcScope::Was>(std::size_t)>;

        KeptWork() = default;

        /// The `count` entries of `work` on `layer`, each under the key `keyOf` gives, no two the
        /// same.  `was` says which stand; without it, those whose pair does.  An entry with
        /// violations of a zone whose fill has changed anywhere never does, as they say which part
        /// of the fill they are of.
        KeptWork(const DrcInputs& inputs, RuleWork work, std::string layer, std::size_t count, std::function<WorkKey(std::size_t)> keyOf,
                 const Finder& was = {});

        [[nodiscard]] std::size_t size() const noexcept { return _values.size(); }

        /// Whether the entry at `k` needs no checking.
        [[nodiscard]] bool stands(std::size_t k) const { return !_standing.empty() && _standing[k] != 0; }

        /// Has the entry at `k` checked after all.
        void recheck(std::size_t k) {
            if (!_standing.empty()) {
                _standing[k] = 0;
            }
        }

        /// Adds to `out` the items of the violations that stand and that `wanted` takes, by where they are now.
        void standingItems(const DrcInputs& inputs, const std::function<bool(const drc::Violation&)>& wanted, std::vector<std::size_t>& out) const;

        /// What is noted of the entry at `k`, once it has been checked if it does not stand.
        [[nodiscard]] std::int64_t value(std::size_t k) const { return _values[k]; }

        /// Notes `value` of the entry at `k`: from any thread, one for each entry.
        void note(std::size_t k, std::int64_t value) { _values[k] = value; }

    private:
        friend bool inBatches(const DrcInputs& inputs, drc::Report& report, KeptWork& work,
                              const std::function<void(std::size_t, std::vector<drc::Violation>&)>& visit, const Advanced& advanced);

        RuleWork _work = RuleWork::Copper;
        std::string _layer;
        std::function<WorkKey(std::size_t)> _keyOf;
        std::vector<std::int64_t> _values;
        /// Empty when none stand.
        std::vector<char> _standing;
        /// By entry, for those that stand; null for nothing.
        std::vector<const Outcome*> _outcomes;
    };

    /// As the other inBatches(), calling `visit` for those entries of `work` that do not stand,
    /// and adding what the others came to before in their places, so that the report is made in
    /// the same order either way.  Keeps what each came to where `inputs.keeping` is set.
    [[nodiscard]] bool inBatches(const DrcInputs& inputs, drc::Report& report, KeptWork& work,
                                 const std::function<void(std::size_t, std::vector<drc::Violation>&)>& visit, const Advanced& advanced);

}  // namespace qicad::detail
