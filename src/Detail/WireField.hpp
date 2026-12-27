/// @file
/// What is in the way of the wires of some nets on a layer of a board, by its rules. Internal to the library.
#pragma once

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/TrackRouting.hpp"

namespace qicad::routing::detail {

    inline constexpr double infinite = std::numeric_limits<double>::infinity();
    /// How wide tracks are when nothing says, and at the least.
    inline constexpr double defaultTrackWidth = 0.2, leastTrackWidth = 0.1;
    /// Rounding may take this much from a clearance.
    inline constexpr double slack = 1e-6;

    inline double lengthOf(const Vector2d& vector) {
        return std::hypot(vector.x(), vector.y());
    }

    /// All along `points`.
    double lengthOfWay(const std::vector<Point2d>& points);
    /// How far `p` is from the line from `a` to `b`.
    double segmentDistance(const Point2d& p, const Point2d& a, const Point2d& b);

    /// Empty for none.
    inline std::string netName(const std::optional<NetName>& net) {
        return net ? net->name : std::string();
    }

    /// Calls `body` with the track that `item` is, straight or an arc.
    void withTrack(const board::Item& item, const auto& body) {
        if (const auto* track = getIf<board::SegmentItem>(&item)) {
            body(*track);
        } else if (const auto* arc = getIf<board::TrackArcItem>(&item)) {
            body(*arc);
        }
    }

    /// What is in the way of a net's tracks on a layer, and how wide they are.
    struct WireField {
        /// None if that can't be told.
        std::shared_ptr<const TrackField> field;
        /// How far it is round what is in that, for as long as it is kept.
        std::shared_ptr<const TrackSurvey> survey;
        double width = defaultTrackWidth;
        double least = leastTrackWidth;
        /// Whether a rule says how wide.
        bool isRuled = false;
        /// All of `field` but the vias, which the wires of a bus only step aside for; none if there are none.
        std::shared_ptr<const TrackField> open;
        /// All of `field`, its vias each only a place that is kept further from, which takes much less to look at; if there are any.
        std::shared_ptr<const TrackField> dotted;

        /// Has `all` be what is in the way.
        void obstruct(std::shared_ptr<const TrackField> all);
    };

    /// The layer that wires are to go on, with what the rules are to be asked about them by: a track of each of their nets, on a copy of the board that has them
    /// too.
    struct TrackTrial {
        std::shared_ptr<const Board> board;
        std::optional<ClearanceResolver> resolver;
        std::string layer;
        std::vector<std::string> nets;
        /// How wide each net's class has its wires; and the place in the board's list of the first track that wide, and of the first as wide as any is by default.
        std::vector<double> widths;
        std::size_t first = 0, firstPlain = 0;

        /// What each item has on the layer, and at the edge of the board, flat.
        struct Flat {
            std::optional<std::size_t> child;
            std::optional<NetName> net;
            TrackObstacle shape;
        };

        struct FlatItem {
            std::vector<TrackObstacle> keepouts;
            std::vector<Flat> copper, edges;
        };

        std::vector<FlatItem> flat;

        /// Without a resolver, if that can't be done.
        TrackTrial(const RoutedBoard& routed, const ProjectContext& context, std::vector<std::string> given, const std::string& on);

    private:
        void flatten(const RoutedBoard& routed, const ProjectContext& context);
    };

    /// What is in the way of a wire of the net at `which` in `trial`, made of `routed`. `start` is what one of no net starts from: with a net, all that is on it is.
    /// Unless it `mindsOwn`: then that is in the way too.
    WireField wireField(const RoutedBoard& routed, const ProjectContext& context, const TrackTrial& trial, std::size_t which, const board::ItemReference& start,
                        bool mindsOwn = false);

    /// How far apart tracks of each two of some nets have to be, from edge to edge.
    using Gaps = std::vector<std::vector<double>>;

    /// Those of the nets of `trial`: for a differential pair, `pairGap` if that is more. None if that can't be told.
    std::optional<Gaps> busGaps(const TrackTrial& trial, double pairGap, bool isPair);

    /// What is in the way of a wire of each of the nets of `trial`, made of `routed`, and last, of all of them: their own pads too, and otherwise as for that at
    /// `lead`.
    std::vector<WireField> busFields(const RoutedBoard& routed, const ProjectContext& context, const TrackTrial& trial, const board::ItemReference& start,
                                     std::size_t lead);

}  // namespace qicad::routing::detail
