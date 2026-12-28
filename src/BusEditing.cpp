/// @file
/// Laying the buses that a board has out again, and finding wires to go in them.
#include "QiCad/Routing/BusEditing.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <future>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <type_traits>
#include <utility>

#include "Detail/BusPath.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/Parallel.hpp"
#include "QiCad/Project.hpp"

namespace qicad::routing {
    using namespace detail;

    bool BusWires::straighten(bool closing) {
        bool isAny = false;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            isAny = routing::straighten(paths[i], half[i], least, longest) || isAny;
        }
        if (isAny && closing) {
            closed = closeUp(paths);
        }
        return isAny;
    }

    double BusWires::spread() const {
        std::vector<double> lengths;
        for (const CornerPath& path : paths) {
            lengths.push_back(lengthOf(path));
        }
        return std::ranges::max(lengths) - std::ranges::min(lengths);
    }

    double BusWires::radius() const {
        double most = 0;
        for (const CornerPath& path : paths) {
            most = std::max(most, std::ranges::max(path.radii));
        }
        return most;
    }

    bool BusWires::isSquare() const {
        for (const CornerPath& path : paths) {
            for (std::size_t i = 1; i < path.points.size(); ++i) {
                const Vector2d way = path.points[i] - path.points[i - 1];
                if (std::min(std::abs(way.x()), std::abs(way.y())) > 1e-2 * way.magnitude()) {
                    return false;
                }
            }
        }
        return true;
    }

    std::optional<BusWires> wiresOf(const std::vector<board::Trace>& traces, std::span<const board::Item> items) {
        BusWires wires;
        for (const auto& trace : traces) {
            std::optional<Point2d> start;
            std::optional<double> width;
            std::vector<geo::OutlineSide> sides;
            bool isOne = true;
            for (const auto& piece : trace.pieces) {
                withTrack(items[piece.item], [&](const auto& track) {
                    if (!start) {
                        start = piece.reversed ? track.endPoint() : track.startPoint();
                    }
                    geo::OutlineSide side{.end = piece.reversed ? track.startPoint() : track.endPoint()};
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(track)>, board::TrackArcItem>) {
                        side.through = geo::BRep2d::pointAlong(track.centreline().loops.front().edges.front(), 0.5);
                    }
                    sides.push_back(side);
                    if (wires.layer.empty()) {
                        wires.layer = track.layer();
                    }
                    const double own = track.width.value_or(0);
                    isOne = isOne && track.layer() == wires.layer && (!width || std::abs(*width - own) < 1e-6);
                    width = own;
                });
            }
            if (!isOne || !start || !width) {
                return std::nullopt;
            }
            auto path = cornerPath(*start, sides);
            if (!path) {
                return std::nullopt;
            }
            wires.paths.push_back(std::move(*path));
            wires.half.push_back(*width / 2);
            withTrack(items[trace.pieces.front().item], [&](const auto& track) {
                if (!track.trace || !track.trace->meanders) {
                    return;
                }
                wires.least = track.trace->meanders->shortest;
                if (track.trace->meanders->mode == board::BusMeanders::Mode::Interleaved) {
                    wires.longest = track.trace->meanders->longest;
                }
            });
        }
        return wires;
    }

    board::BusMeanders meandersOf(const board::Trace& trace, std::span<const board::Item> items) {
        std::optional<board::BusMeanders> meanders;
        withTrack(items[trace.pieces.front().item], [&](const auto& track) {
            if (track.trace) {
                meanders = track.trace->meanders;
            }
        });
        return meanders.value_or(board::BusMeanders{});
    }

    std::vector<double> gapsBy(const std::vector<std::vector<double>>& rules, const std::optional<BusLayout>& layout) {
        const std::size_t count = rules.size();
        std::vector<double> gaps;
        if (layout) {
            for (std::size_t i = 1; i < count; ++i) {
                gaps.push_back(rules[layout->order[i - 1]][layout->order[i]]);
            }
            return gaps;
        }
        double least = infinite;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = i + 1; j < count; ++j) {
                least = std::min(least, rules[i][j]);
            }
        }
        return std::vector<double>(count - 1, least);
    }

    namespace {

        /// How far apart the design rules have wires of the nets of `trial` side by side, each two of them: for a differential pair, as far as those are.
        std::optional<Gaps> busRuleGaps(const TrackTrial& trial, const ProjectContext& context) {
            const auto& nets = trial.nets;
            double pairGap = 0;
            // As for one being drawn.
            const bool isPair =
                nets.size() == 2 && !nets[0].empty() && busNets(nets[0], nets).size() == 2 && !std::isdigit(static_cast<unsigned char>(nets[0].back()));
            if (isPair && context.project) {
                for (const std::string& net : nets) {
                    pairGap = std::max(pairGap, context.project->effectiveNetClass(NetName{net}).settings.differentialPairGap.value_or(0));
                }
            }
            return busGaps(trial, pairGap, isPair);
        }

    }  // namespace

    struct BusGround::Parts {
    public:
        /// The board without it, for as long as that can be made; what of it is made of that; and how far apart the rules have its wires, at the least and side by side.
        struct Rest {
            std::shared_ptr<const RoutedBoard> board;
            std::shared_ptr<const TrackTrial> trial;
            std::optional<Gaps> rules, asked;
        };

        Parts(std::string layer, std::vector<std::string> nets, std::shared_ptr<const ProjectContext> context,
              std::function<std::shared_ptr<const RoutedBoard>()> make)
            : _layer(std::move(layer)), _nets(std::move(nets)), _context(std::move(context)), _make(std::move(make)) {}

        const std::shared_ptr<const ProjectContext>& context() const { return _context; }

        const Rest& rest() const {
            std::call_once(_cleared, [this] {
                _rest.board = std::exchange(_make, nullptr)();
                if (!_rest.board) {
                    return;
                }
                _rest.trial = std::make_shared<const TrackTrial>(*_rest.board, *_context, _nets, _layer);
                _rest.rules = busGaps(*_rest.trial, 0, false);
                _rest.asked = busRuleGaps(*_rest.trial, *_context);
            });
            return _rest;
        }

        /// As `busFields` has them; none if they can't be made.
        const std::vector<WireField>& fields() const {
            const Rest& own = rest();
            std::call_once(_found, [&] {
                if (!own.board) {
                    return;
                }
                _fields = busFields(*own.board, *_context, *own.trial, {own.board->board->items().size(), std::nullopt}, 0);
                if (std::ranges::any_of(_fields, [](const WireField& each) { return !each.field; })) {
                    _fields.clear();
                }
            });
            return _fields;
        }

        /// The ways of its wires as it was last laid out again on this, and which of them go the other way; `ways` is empty if there isn't room to.
        struct Laid {
            std::vector<CornerPath> ways;
            std::vector<char> reversed;
        };

        /// That for all that `key` says of how it is asked for: what `make` made of it the first time, waited for if that is still being made. Null if `make` gives up, or
        /// `isMoot` says that it is no longer wanted.
        std::shared_ptr<const Laid> laid(const std::vector<double>& key, const std::function<bool()>& isMoot,
                                         const std::function<std::optional<Laid>()>& make) const {
            std::unique_lock guard(_laidLock);
            for (;;) {
                const auto found = _laid.find(key);
                if (found == _laid.end()) {
                    break;
                }
                if (found->second) {
                    return found->second;
                }
                if (isMoot && isMoot()) {
                    return nullptr;
                }
                _isLaid.wait_for(guard, std::chrono::milliseconds(2));
            }
            // For a few settings, each with a few distances apart.
            constexpr std::size_t most = 32;
            if (_laid.size() >= most) {
                std::erase_if(_laid, [](const auto& each) { return each.second != nullptr; });
            }
            _laid.emplace(key, nullptr);
            guard.unlock();
            auto made = make();
            guard.lock();
            std::shared_ptr<const Laid> kept;
            if (made) {
                _laid[key] = kept = std::make_shared<const Laid>(std::move(*made));
            } else {
                _laid.erase(key);
            }
            _isLaid.notify_all();
            return kept;
        }

    private:
        std::string _layer;
        std::vector<std::string> _nets;
        std::shared_ptr<const ProjectContext> _context;
        mutable std::function<std::shared_ptr<const RoutedBoard>()> _make;
        mutable std::once_flag _cleared, _found;
        mutable Rest _rest;
        mutable std::vector<WireField> _fields;
        mutable std::mutex _laidLock;
        mutable std::condition_variable _isLaid;
        /// Null for one that is still being made.
        mutable std::map<std::vector<double>, std::shared_ptr<const Laid>> _laid;
    };

    BusGround::BusGround(std::string layer, std::vector<std::string> nets, std::shared_ptr<const ProjectContext> context,
                         std::function<std::shared_ptr<const RoutedBoard>()> make)
        : _parts(std::make_unique<Parts>(std::move(layer), std::move(nets), std::move(context), std::move(make))) {}

    BusGround::~BusGround() = default;

    const std::optional<std::vector<std::vector<double>>>& BusGround::asked() const {
        return _parts->rest().asked;
    }

    namespace {
        using What = BusChange::What;
        using Made = std::expected<LaidOutBus, BusFailure>;

        MeanderShape shapeOf(const board::BusMeanders& meanders) {
            using enum board::BusMeanders::Sides;
            using enum board::BusMeanders::Style;
            return {
                .furthest = meanders.furthest,
                .longest = meanders.longest,
                .least = meanders.shortest,
                .isLeft = meanders.sides != Right,
                .isRight = meanders.sides != Left,
                .isOneSided = meanders.sides != Both,
                .isSquare = meanders.style == Square || meanders.style == SquareRound,
                .isRound = meanders.style == SlantedRound || meanders.style == SquareRound,
                .mode = static_cast<MeanderMode>(meanders.mode)};
        }

        /// Which of `ways` go against the way that a bus of `wires` goes, for the left and right of it: from its left to its right, or if it is taller than wide, up.
        /// Or when `isDrawn`, the way that its first wire does, for its start and end.
        std::vector<char> againstBus(const std::vector<CornerPath>& ways, const std::vector<CornerPath>& wires, bool isDrawn = false) {
            Point2d from = wires.front().points.front(), to = wires.front().points.back();
            const Vector2d way = to - from;
            if (!isDrawn && (std::abs(way.x()) >= std::abs(way.y()) ? way.x() < 0 : way.y() > 0)) {
                std::swap(from, to);
            }
            std::vector<char> against;
            for (const CornerPath& each : ways) {
                const auto &a = each.points.front(), &b = each.points.back();
                against.push_back(lengthOf(b - from) + lengthOf(a - to) < lengthOf(a - from) + lengthOf(b - to));
            }
            return against;
        }

        /// How the wires of a bus being laid out are to be as long as each other.
        struct BusBalance {
            /// How much their lengths can differ by.
            double within;
            /// How far apart they are, where there is room, meanders and all: they themselves may be further, to make that.
            double gap;
            /// The least that there has been room for them to differ by.
            double best;
            /// What the meanders that do that are like.
            board::BusMeanders meanders;
            /// Whether there was a way to lay the bus out at all, whatever the lengths of its wires.
            bool isLaidOut = false;
            /// Whether it is no longer wanted, asked from any thread.
            std::function<bool()> isMoot = nullptr;
            /// Waits for what `best` is, where that is still being looked for at the same time.
            std::function<double()> known = nullptr;
            /// What to do where there isn't room, given what finds how near to it they can be, which it is to call.
            std::function<void(const std::function<void()>&)> otherwise = nullptr;
            /// Told as soon as it is sure not to be balanced, before how near it can be is found.
            std::function<void()> hasFailed = nullptr;
            /// Whether the bus is only to be laid out, for when it is wanted, and nothing changed.
            bool isOnlyLaid = false;
        };

        /// How much further apart the wires of a bus are tried, where there isn't room for their meanders.
        constexpr std::array furtherApart = {0.4, 0.8, 1.5, 2.5};

        /// What has wires that are `gap` apart that much further.
        BusChange spreadBy(double gap, std::size_t n) {
            return {.what = What::Spacing, .value = std::round((gap + furtherApart[n]) * 1e4) / 1e4};
        }

        /// Finds the ways of `wires` again by `path`, which has their nets, widths and corners and what is in their way, as if they were being drawn: from what they
        /// start on to what each ends on, and those that end on nothing to about where they do, at least `spacing` apart, or as `rules` have them if that is more.
        /// In the order of `wires`, `reversed` saying which go the other way from it. None if there isn't room for all of them.
        std::optional<WireRoutes> waysAgainOf(const BusWires& wires, const std::optional<BusLayout>& layout, double spacing, BusPath::Wires path,
                                              const Gaps& rules, const std::function<bool(std::size_t, const Point2d&)>& isOn, std::vector<char>& reversed) {
            const std::size_t count = wires.paths.size();
            const auto endOf = [&](std::size_t i, bool isLast) {
                return isLast == (reversed[i] != 0) ? wires.paths[i].points.front() : wires.paths[i].points.back();
            };
            if (layout) {
                reversed = layout->reversed;
            } else {
                // Each the way that it is nearest to the first at both ends.
                reversed.assign(count, 0);
                const Point2d first = endOf(0, false), last = endOf(0, true);
                for (std::size_t i = 1; i < count; ++i) {
                    const Point2d a = endOf(i, false), b = endOf(i, true);
                    reversed[i] = lengthOf(b - first) + lengthOf(a - last) < lengthOf(a - first) + lengthOf(b - last);
                }
            }
            // From the end that more of them are on something at.
            std::size_t started = 0, ended = 0;
            for (std::size_t i = 0; i < count; ++i) {
                started += isOn(i, endOf(i, false));
                ended += isOn(i, endOf(i, true));
            }
            if (ended > started) {
                for (char& each : reversed) {
                    each = !each;
                }
            }

            std::vector<std::optional<Point2d>> ends(count);
            std::vector<std::size_t> loose;
            for (std::size_t i = 0; i < count; ++i) {
                path.joints.push_back(endOf(i, false));
                if (isOn(i, endOf(i, true))) {
                    ends[i] = endOf(i, true);
                } else {
                    loose.push_back(i);
                }
            }
            // One by itself goes to where it did.
            if (loose.size() == 1) {
                ends[loose[0]] = endOf(loose[0], true);
                loose.clear();
            }
            path.start = path.joints[0];
            path.lanes.apart = rules;
            for (auto& some : path.lanes.apart) {
                for (double& each : some) {
                    each = std::max(each, spacing);
                }
            }
            Point2d target;
            std::vector<Point2d> along;
            if (!loose.empty()) {
                // To the middle of where they stop, the way that the one in the middle went.
                Vector2d sum(0, 0);
                for (const std::size_t i : loose) {
                    sum = sum + (endOf(i, true) - Point2d(0, 0));
                }
                target = Point2d(0, 0) + sum * (1 / static_cast<double>(loose.size()));
                const std::size_t middle = *std::ranges::min_element(loose, {}, [&](std::size_t i) { return lengthOf(endOf(i, true) - target); });
                along = wires.paths[middle].points;
                if (reversed[middle]) {
                    std::ranges::reverse(along);
                }
            }
            const WireCorners corners = cornersOf(layout ? layout->isSquare : wires.isSquare(), *path.radius > 0);
            return BusPath(std::move(path)).wiresTo(ends, target, std::move(along), corners);
        }

        /// As `layOutBus`. `given` is how the lengths of its wires are balanced; without, as they were. `closing` is whether those opened out for that go straight on
        /// again. `ground` is null until it has been asked for.
        Made layOut(const std::vector<board::Trace>& traces, std::span<const board::Item> items, const BusChange& change, BusBalance* given, bool closing,
                    std::shared_ptr<const BusGround> ground, const GroundOf& groundOf) {
            using namespace board;
            const auto fail = [](std::string message) -> Made {
                return std::unexpected(BusFailure{std::move(message)});
            };
            // Where they can't be balanced to within `within`, but can to within `best`.
            const auto failBalancing = [](const std::string& what, double within, double best) -> Made {
                const double nearest = std::ceil(best * 10 - 1e-6) / 10;
                return std::unexpected(BusFailure{
                    std::format("{} to within {:g} mm: {:.1f} mm is about as near as they can be", what, std::round(within * 1e3) / 1e3, nearest), nearest});
            };
            auto wires = wiresOf(traces, items);
            BusMeanders meanders = given ? given->meanders : meandersOf(traces.front(), items);
            const bool isOfMeanders = change.what == What::Meanders;
            if (isOfMeanders) {
                meanders = change.meanders.value_or(meanders);
            }
            if (isOfMeanders && meanders.shortest > meanders.longest) {
                return fail("The least serpentine length of a bus can't be more than the most that its deviations can take up");
            }
            const std::optional<BusMeanders> kept = meanders == BusMeanders{} ? std::nullopt : std::optional(meanders);
            if (isOfMeanders) {
                // Without any, it is only for when it has.
                auto plain = wires;
                if (!plain || !plain->straighten()) {
                    return LaidOutBus{{}, {}, {}, kept};
                }
            }
            // It is laid out without its meanders, and balanced again as it was.
            const bool isBalancing = change.what == What::LengthSpread || isOfMeanders;
            std::optional<BusBalance> own;
            if (wires && traces.size() > 1) {
                const double spread = wires->spread();
                const bool wasBalanced = wires->straighten(closing);
                if (!given && (wasBalanced || isBalancing)) {
                    own = BusBalance{change.what == What::LengthSpread ? change.value : change.lengthSpread.value_or(spread), 0, wires->spread(), meanders};
                }
            }
            BusBalance* balancing = given ? given : own ? &*own : nullptr;
            const auto layout = wires ? layoutOf(wires->paths, wires->half) : std::nullopt;
            const std::size_t count = traces.size();
            if (!wires || count < 2) {
                return fail("The wires of the bus aren't all on one layer, each as wide all along, so it can't be laid out again");
            }
            std::vector<double> gaps = layout ? layout->gaps(wires->half) : std::vector<double>(count - 1, leastGap(wires->paths, wires->half));
            std::vector<double> half = wires->half;
            double radius = layout ? layout->radius : wires->radius();
            if (!std::isfinite(change.value) || change.value < 0) {
                return fail("The bus can't take that value");
            }
            if (change.what == What::Spacing) {
                std::ranges::fill(gaps, change.value);
            }
            if (change.what == What::CornerRadius) {
                radius = change.value;
            }
            if (change.what == What::Width) {
                if (change.value <= 0) {
                    return fail("The bus can't take that value");
                }
                std::ranges::fill(half, change.value / 2);
            }

            // The board without it, to find ways on.
            std::vector<std::string> nets;
            for (const Trace& trace : traces) {
                withTrack(items[trace.pieces.front().item], [&](const auto& track) { nets.push_back(netName(track.net)); });
            }
            if (!ground) {
                ground = groundOf(wires->layer, nets);
            }
            const auto& rest = ground ? ground->parts().rest().board : nullptr;
            if (!rest) {
                return fail("The bus can't be laid out again");
            }
            const auto& rules = ground->parts().rest().rules;
            if (!rules) {
                return fail("The bus can't be laid out again");
            }
            if (change.what == What::RuleSpacing) {
                const auto& asked = ground->parts().rest().asked;
                if (!asked) {
                    return fail("The bus can't be laid out again");
                }
                gaps = gapsBy(*asked, layout);
            }
            if (own) {
                own->gap = std::ranges::min(gaps);
            }
            if (change.what == What::Spacing) {
                double least = 0;
                for (std::size_t i = 1; layout && i < count; ++i) {
                    least = std::max(least, (*rules)[layout->order[i - 1]][layout->order[i]]);
                }
                for (std::size_t i = 0; !layout && i < count; ++i) {
                    least = std::max(least, std::ranges::max((*rules)[i]));
                }
                if (change.value < least - 1e-6) {
                    return fail(std::format("The wires of the bus have to be at least {:g} mm apart", least));
                }
            }

            std::vector<WireField> fields = ground->parts().fields();
            if (fields.empty()) {
                return fail("The bus can't be laid out again");
            }

            // Where something else has them go as they do, they aren't to go straight on.
            if (std::ranges::any_of(wires->closed,
                                    [&](const ClosedWire& each) { return !fields[each.wire].field->isClear(each.from, each.to, half[each.wire] - 1e-3); })) {
                return layOut(traces, items, change, given, false, std::move(ground), groundOf);
            }

            // What finds its ways, but for what they start on.
            BusPath::Wires path{
                .layer = wires->layer, .net = nets.front(), .nets = nets, .spine = fields.back().field, .openSpine = fields.back().open, .radius = radius};
            fields.pop_back();
            path.fields = std::move(fields);
            path.lanes.half = half;
            if (balancing) {
                path.isMoot = balancing->isMoot;
            }
            const std::vector<std::shared_ptr<const TrackField>> clearings = BusPath(path).clearings();

            const MeanderShape shape = shapeOf(meanders);
            if (balancing && balancing->best > balancing->within && shape.longest < shape.shortest(std::ranges::max(half)) - 1e-6) {
                return fail(std::format("Meanders of wires as wide as the bus's have to be at least {:g} mm long",
                                        std::ceil(shape.shortest(std::ranges::max(half)) * 1e3 - 1e-6) / 1e3));
            }

            // Its tracks go along the new ways, more added and those left over deleted.
            const auto along = [&](std::vector<CornerPath> ways, const std::vector<char>& reversed) -> Made {
                // One that goes past where it is to turn off, and back beside itself, turns off there, if that is clear.
                for (std::size_t i = 0; i < count; ++i) {
                    CornerPath shorter = ways[i];
                    if (!cutBack(shorter, half[i])) {
                        continue;
                    }
                    const auto flat = shorter.flattened(1e-3);
                    bool isClear = true;
                    for (std::size_t k = 1; k < flat.size() && isClear; ++k) {
                        isClear = clearings[i]->isClear(flat[k - 1], flat[k], half[i] - 1e-3);
                    }
                    for (std::size_t j = 0; j < count && isClear; ++j) {
                        isClear = j == i || leastGap({shorter, ways[j]}, {half[i], half[j]}) > (*rules)[i][j] - 2e-3;
                    }
                    if (isClear) {
                        ways[i] = std::move(shorter);
                    }
                }
                if (balancing) {
                    balancing->isLaidOut = true;
                    // As they are laid out now, which without meanders needn't be how they were.
                    if (own && !isBalancing) {
                        balancing->best = BusWires{.paths = ways}.spread();
                    }
                    auto apart = *rules;
                    for (auto& some : apart) {
                        for (double& each : some) {
                            each = std::max(each, balancing->gap);
                        }
                    }
                    const auto isBack = againstBus(ways, wires->paths), isFromEnd = againstBus(ways, wires->paths, true);
                    const auto plain = ways;
                    const auto balanced = [&](double within, const std::function<bool()>& isMoot) -> std::optional<std::vector<CornerPath>> {
                        auto made = plain;
                        const auto isDone = [&](const std::vector<std::vector<double>>& by, bool canOpen) {
                            return balance(made, half, by, within, shape, isBack, isFromEnd, clearings, *path.spine, canOpen, isMoot);
                        };
                        // Those further apart than they have to be have room between them for meanders, before they need go any further for that.
                        if (apart != *rules && (isDone(apart, false) || isDone(*rules, false))) {
                            return made;
                        }
                        if ((apart == *rules || !given) && isDone(apart, !given)) {
                            return made;
                        }
                        return std::nullopt;
                    };
                    if (auto made = balanced(balancing->within, balancing->isMoot)) {
                        ways = std::move(*made);
                    } else {
                        // How near to that it can be.
                        const auto findNearest = [&] {
                            constexpr double nearer = 0.1;
                            if (balancing->hasFailed) {
                                balancing->hasFailed();
                            }
                            if (balancing->known) {
                                balancing->best = balancing->known();
                            }
                            double low = balancing->within, high = balancing->best;
                            if (high - low > nearer && balanced(high - nearer, balancing->isMoot)) {
                                high -= nearer;
                                while (high - low > nearer && !(balancing->isMoot && balancing->isMoot())) {
                                    // Halving what is left, with all that the next few steps could ask tried at once: the middle of it, those of its halves and so on, as in a heap.
                                    constexpr std::size_t steps = 3, tried = (1 << steps) - 1;
                                    std::array<std::pair<double, double>, tried> spans;
                                    spans[0] = {low, high};
                                    for (std::size_t n = 1; n < tried; ++n) {
                                        const auto [from, to] = spans[(n - 1) / 2];
                                        const double middle = (from + to) / 2;
                                        spans[n] = n % 2 ? std::pair(from, middle) : std::pair(middle, to);
                                    }
                                    enum class Room : char {
                                        Unknown,
                                        None,
                                        Some
                                    };
                                    std::array<std::atomic<Room>, tried> rooms{};
                                    geo::forEachIndex(tried, [&](std::size_t n) {
                                        const auto [from, to] = spans[n];
                                        // Nor is it wanted once one that it is a half of turns out to go on with the other.
                                        const auto isPassed = [&] {
                                            for (std::size_t each = n; each > 0; each = (each - 1) / 2) {
                                                const Room found = rooms[(each - 1) / 2];
                                                if (found != Room::Unknown && (found == Room::Some) != (each % 2 == 1)) {
                                                    return true;
                                                }
                                            }
                                            return balancing->isMoot && balancing->isMoot();
                                        };
                                        rooms[n] = to - from > nearer && !isPassed() && balanced((from + to) / 2, isPassed) ? Room::Some : Room::None;
                                    });
                                    for (std::size_t n = 0; n < tried && high - low > nearer;) {
                                        const double middle = (low + high) / 2;
                                        const bool isRoom = rooms[n] == Room::Some;
                                        (isRoom ? high : low) = middle;
                                        n = n * 2 + (isRoom ? 1 : 2);
                                    }
                                }
                                balancing->best = high;
                            }
                        };
                        if (balancing->otherwise) {
                            balancing->otherwise(findNearest);
                        } else {
                            findNearest();
                        }
                        return failBalancing("There isn't room to lay the bus out like that with its lengths still balanced", balancing->within,
                                             balancing->best);
                    }
                }
                return LaidOutBus{std::move(ways), reversed, half, kept};
            };
            const WireRouter router(ground->parts().context(), rest);
            path.router = router;
            path.board = rest;
            // Whether what is there is anything for the wire of net `i` to be on.
            const auto isOn = [&](std::size_t i, const Point2d& point) {
                return router.jointNear(point, 1e-3, {wires->layer}, nets[i]).has_value();
            };
            const auto pathsOf = [](const WireRoutes& finished) {
                std::vector<CornerPath> paths;
                for (const WireRoutePtr& each : finished) {
                    paths.push_back(each->path ? *each->path : CornerPath{each->points, std::vector<double>(each->points.size(), 0)});
                }
                return paths;
            };
            const auto again = [&]() -> Made {
                // It is the same again for as long as the bus itself is, whatever its lengths are to be. Where that is comes out hardly any different with one meander or another taken out.
                const auto nearly = [](double at) {
                    return std::round(at * 1e4);
                };
                std::vector<double> key{std::ranges::min(gaps), radius};
                for (std::size_t i = 0; i < count; ++i) {
                    key.push_back(half[i]);
                    key.push_back(wires->half[i]);
                    key.push_back(static_cast<double>(wires->paths[i].points.size()));
                    for (std::size_t k = 0; k < wires->paths[i].points.size(); ++k) {
                        key.insert(key.end(), {nearly(wires->paths[i].points[k].x()), nearly(wires->paths[i].points[k].y()), nearly(wires->paths[i].radii[k])});
                    }
                }
                const auto laid = ground->parts().laid(key, path.isMoot, [&]() -> std::optional<BusGround::Parts::Laid> {
                    std::vector<char> reversed;
                    const auto finished = waysAgainOf(*wires, layout, std::ranges::min(gaps), path, *rules, isOn, reversed);
                    // One that was given up says nothing.
                    if (path.isMoot && path.isMoot()) {
                        return std::nullopt;
                    }
                    return BusGround::Parts::Laid{finished ? pathsOf(*finished) : std::vector<CornerPath>(), std::move(reversed)};
                });
                if (!laid || (balancing && balancing->isOnlyLaid)) {
                    return fail({});
                }
                return laid->ways.empty() ? fail("There isn't room to lay the bus out like that") : along(laid->ways, laid->reversed);
            };
            if (isBalancing) {
                // As it is, or if there isn't room for meanders, with its wires further apart, as little as does.
                struct Spread {
                    BusBalance balance;
                    std::optional<LaidOutBus> made;
                    std::atomic<bool> isDone = false, isFound = false;
                };

                std::array<Spread, furtherApart.size()> spreads;
                // The first by which it is done, or that there is no way to lay it out by, as nor is there with them further apart than that: those after it needn't go on.
                std::atomic<std::size_t> last = furtherApart.size();
                const double most = balancing->best;
                balancing->otherwise = [&](const std::function<void()>& findNearest) {
                    // While it is found how near they can be as it is, which is no longer wanted once it is sure to be done by one of these.
                    balancing->isMoot = [&] {
                        const std::size_t first = last;
                        return first < spreads.size() && spreads[first].isFound &&
                               std::all_of(
                                   spreads.begin(), spreads.begin() + static_cast<std::ptrdiff_t>(first),
                                   [](const Spread& each) { return each.isDone.load(); });
                    };
                    std::promise<double> nearest;
                    const std::shared_future<double> known = nearest.get_future().share();
                    for (std::size_t n = 0; n < spreads.size(); ++n) {
                        BusBalance& own = spreads[n].balance;
                        own = {.within = balancing->within, .gap = balancing->gap, .best = most, .meanders = balancing->meanders};
                        own.isMoot = [&last, n] {
                            return last.load(std::memory_order_relaxed) < n;
                        };
                        own.known = [known] {
                            return known.get();
                        };
                        own.hasFailed = [&each = spreads[n]] {
                            each.isDone = true;
                        };
                    }
                    geo::forEachIndex(spreads.size() + 1, [&](std::size_t index) {
                        // This is always begun before those that wait for it.
                        if (index == 0) {
                            findNearest();
                            nearest.set_value(balancing->best);
                            return;
                        }
                        const std::size_t n = index - 1;
                        Spread& trying = spreads[n];
                        if (auto made = layOut(traces, items, spreadBy(trying.balance.gap, n), &trying.balance, closing, ground, groundOf)) {
                            trying.made = std::move(*made);
                        }
                        trying.isFound = trying.made.has_value();
                        if (!trying.balance.isMoot() && (trying.made || !trying.balance.isLaidOut)) {
                            for (std::size_t before = last.load(); n < before && !last.compare_exchange_weak(before, n);) {}
                        }
                        trying.isDone = true;
                    });
                };
                if (Made made = along(wires->paths, std::vector<char>(count, 0))) {
                    return made;
                }
                for (const Spread& each : spreads) {
                    if (each.made) {
                        return *each.made;
                    }
                    if (!each.balance.isLaidOut) {
                        break;
                    }
                    balancing->best = std::min(balancing->best, each.balance.best);
                }
                return failBalancing("There isn't room for the wires of the bus to be as long as each other", balancing->within, balancing->best);
            }
            if (!layout) {
                return again();
            }

            // Where they come together they needn't be further apart than rules have them.
            const double least = std::max(std::ranges::min(gaps), 0.0);
            path.lanes.apart = *rules;
            for (auto& some : path.lanes.apart) {
                for (double& each : some) {
                    each = std::min(each, least);
                }
            }
            BusLanes lanes = path.lanes;
            lanes.offsets.assign(count, 0);
            double across = 0;
            for (std::size_t i = 1; i < count; ++i) {
                const std::size_t before = layout->order[i - 1], wire = layout->order[i];
                across += half[before] + gaps[i - 1] + half[wire];
                lanes.offsets[wire] = across;
            }
            const double middle = (across + half[layout->order.back()] - half[layout->order.front()]) / 2;
            for (double& offset : lanes.offsets) {
                offset -= middle;
            }

            // What each is on at the ends of it: pads, vias and other tracks.
            std::vector<std::optional<Point2d>> starts(count), ends(count);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& points = wires->paths[i].points;
                const auto on = [&](const Point2d& point) {
                    return isOn(i, point) ? std::optional(point) : std::nullopt;
                };
                starts[i] = on(layout->reversed[i] ? points.back() : points.front());
                ends[i] = on(layout->reversed[i] ? points.front() : points.back());
            }
            std::vector<Point2d> spine = layout->spine;
            const auto wayTo = [](const Point2d& from, const Point2d& to) {
                return (to - from) * (1 / lengthOf(to - from));
            };
            const Vector2d first = wayTo(spine[0], spine[1]), last = wayTo(spine[spine.size() - 2], spine.back());
            const WireCorners corners = cornersOf(layout->isSquare, radius > 0);
            const auto isNone = [](const auto& joint) {
                return !joint;
            };
            auto start = std::make_shared<BusStart>();
            start->nets = nets;
            start->lanes = lanes;
            start->end = BusEnd{spine.front(), first, spine.front(), std::vector<std::vector<Point2d>>(count)};
            std::shared_ptr<const BusEnd> end;
            const bool startsFree = std::ranges::all_of(starts, isNone), endsFree = std::ranges::all_of(ends, isNone);
            // Out from what they are on at one end, about where the bus is there; or where it goes along a row of those, each turning into its lane beside it, else
            // as near the row as there is room for.
            const auto come = [&](const auto& joints, const Vector2d& way, const Point2d& line, bool isLast, bool isStraight) {
                Gathering how{.isTrial = path.isMoot != nullptr,
                              .isLast = isLast,
                              .isSquare = layout->isSquare,
                              .radius = radius,
                              .line = line,
                              .isStraight = isStraight};
                auto found = gather(joints, lanes, way, how, clearings, *path.spine);
                how.isBesideRow = true;
                if (!found) {
                    found = gather(joints, lanes, way, how, clearings, *path.spine);
                }
                if (!found && spine.size() > 2) {
                    how.line = std::nullopt;
                    found = gather(joints, lanes, way, how, clearings, *path.spine);
                }
                return found;
            };
            const auto cross = [](const Vector2d& a, const Vector2d& b) {
                return a.x() * b.y() - a.y() * b.x();
            };
            // Has the stretch of it between `end`, which goes `way`, and `corner` in line with `middle`.
            const auto bringTo = [&](std::size_t end, std::size_t corner, std::size_t after, const Vector2d& way, const Point2d& middle) {
                if (spine.size() > 2 && std::abs(cross(way, middle - spine[corner])) > 1e-6) {
                    const Vector2d on = wayTo(spine[corner], spine[after]);
                    spine[corner] = spine[corner] + on * (cross(middle - spine[corner], way) / cross(on, way));
                }
                spine[end] = middle;
            };
            // Of those that don't reach what they are on by one jog each, any way that they can.
            for (const bool isStraight : {true, false}) {
                spine = layout->spine;
                if (!startsFree) {
                    auto found = come(starts, first, spine.front(), false, isStraight);
                    if (!found) {
                        continue;
                    }
                    start->end = std::move(*found);
                }
                if (!endsFree) {
                    auto found = come(ends, last * -1.0, spine.back(), true, isStraight);
                    if (!found) {
                        continue;
                    }
                    end = std::make_shared<const BusEnd>(std::move(*found));
                }
                bringTo(0, 1, 2, first, start->end.middle);
                if (end) {
                    bringTo(spine.size() - 1, spine.size() - 2, spine.size() - 3, last, end->middle);
                }
                // They come together before it turns, and before they go apart again.
                if ((spine[1] - spine[0]).dot(first) < 1e-3 || (spine.back() - spine[spine.size() - 2]).dot(last) < 1e-3) {
                    continue;
                }
                const auto finished = BusPath(path).finishedAlong(spine, lanes.reach() * 2, start, end, corners);
                if (!finished || finished->size() != count) {
                    continue;
                }
                return along(pathsOf(*finished), layout->reversed);
            }
            return again();
        }

    }  // namespace

    std::expected<LaidOutBus, BusFailure> layOutBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, const BusChange& change,
                                                    const GroundOf& groundOf) {
        return layOut(traces, items, change, nullptr, true, nullptr, groundOf);
    }

    void prepareBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, double gap, const std::shared_ptr<const BusGround>& ground,
                    const std::function<bool()>& isMoot) {
        if (ground->parts().fields().empty() || traces.size() < 2) {
            return;
        }
        geo::forEachIndex(furtherApart.size(), [&](std::size_t n) {
            BusBalance only{.within = 0, .gap = gap, .best = 0, .meanders = meandersOf(traces.front(), items)};
            only.isMoot = isMoot;
            only.isOnlyLaid = true;
            if (!isMoot()) {
                (void)layOut(traces, items, spreadBy(gap, n), &only, true, ground, nullptr);
            }
        });
    }

    std::expected<WireForBus, std::string> wireForBus(const std::string& net, const std::vector<board::Trace>& traces,
                                                      const std::shared_ptr<const RoutedBoard>& routed, const std::shared_ptr<const ProjectContext>& context) {
        using namespace board;
        const auto fail = [](std::string message) {
            return std::unexpected(std::move(message));
        };
        if (net.empty()) {
            return fail("A bus's wires each have to be of a net");
        }
        const auto& items = routed->board->items();
        const auto netOf = [&](const Trace& trace) {
            std::string own;
            withTrack(items[trace.pieces.front().item], [&](const auto& track) { own = netName(track.net); });
            return own;
        };
        if (std::ranges::any_of(traces, [&](const Trace& trace) { return netOf(trace) == net; })) {
            return fail(std::format("The bus already has a wire of {}", net));
        }
        const auto wires = wiresOf(traces, items);
        if (!wires) {
            return fail("The wires of the bus aren't all on one layer, each as wide all along, so none can be added");
        }

        // The nearest that isn't of another; of those as near, the longest.
        constexpr double asNear = 0.5;
        std::optional<Trace> found;
        double away = infinite, longest = 0;
        bool isOfOther = false;
        const std::vector<Trace> all = board::traces(items);
        std::set<std::size_t> taken;
        for (const auto& bus : buses(items, all)) {
            taken.insert(bus.begin(), bus.end());
        }
        for (std::size_t n = 0; n < all.size(); ++n) {
            const Trace& trace = all[n];
            if (netOf(trace) != net) {
                continue;
            }
            const auto own = wiresOf({trace}, items);
            if (!own || own->layer != wires->layer) {
                continue;
            }
            if (taken.contains(n)) {
                isOfOther = true;
                continue;
            }
            double off = infinite;
            for (std::size_t i = 0; i < wires->paths.size(); ++i) {
                off = std::min(off, std::max(0.0, leastGap({own->paths[0], wires->paths[i]}, {own->half[0], wires->half[i]})));
            }
            const double length = lengthOf(own->paths[0]);
            if (off < away - asNear || (off < away + asNear && length > longest)) {
                found = trace;
                away = off;
                longest = length;
            }
        }
        if (found) {
            return WireForBus{std::move(found), {}};
        }
        if (isOfOther) {
            return fail(std::format("The wire of {} is of another bus", net));
        }

        // A new one, between what of the net is nearest each end of it.
        std::vector<Point2d> lands;
        for (const board::Item& item : items) {
            if (const auto* via = getIf<ViaItem>(&item)) {
                if (netName(via->net) == net) {
                    lands.push_back(via->position().position);
                }
            } else if (const auto* footprint = getIf<FootprintInstanceItem>(&item)) {
                for (const auto& child : footprint->footprint.items) {
                    const auto* pad = std::get_if<PadItem>(&child);
                    if (pad && netName(pad->net) == net) {
                        lands.push_back(pad->toBoardSpace().position().position);
                    }
                }
            }
        }
        std::string shown = wires->layer;
        for (const auto& each : routed->board->copperLayers()) {
            if (each.name == wires->layer) {
                shown = each.shownName();
            }
        }
        const WireRouter router(context, routed);
        std::vector<WireJoint> joints;
        for (const auto& land : lands) {
            if (auto joint = router.jointNear(land, 1e-3, {wires->layer}, net)) {
                joints.push_back(std::move(*joint));
            }
        }
        if (joints.size() < 2) {
            return fail(std::format("{} has no wire on {} to add, nor two pads there for a new one to go between", net, shown));
        }
        // How far each is from where the wires start, and where they end; and which wire goes nearest to both.
        std::vector<CornerPath> ways = wires->paths;
        const auto against = againstBus(ways, wires->paths);
        for (std::size_t i = 0; i < ways.size(); ++i) {
            if (against[i]) {
                std::ranges::reverse(ways[i].points);
            }
        }

        struct Between {
            std::size_t from, to, beside;
        };

        std::optional<Between> best;
        double least = infinite;
        for (std::size_t from = 0; from < joints.size(); ++from) {
            for (std::size_t to = 0; to < joints.size(); ++to) {
                if (from == to) {
                    continue;
                }
                const Point2d &a = joints[from].point, &b = joints[to].point;
                for (std::size_t i = 0; i < ways.size(); ++i) {
                    const double off = lengthOf(a - ways[i].points.front()) + lengthOf(b - ways[i].points.back());
                    if (off >= least) {
                        continue;
                    }
                    least = off;
                    best = {from, to, i};
                }
            }
        }
        if (const auto path = router.path(joints[best->from], wires->layer)) {
            // By the wire that it is to go beside, or if there is no way by that, any.
            for (const std::vector<Point2d>& guide : {ways[best->beside].points, std::vector<Point2d>()}) {
                const WireRoutePtr route = path->route(
                    {.start = joints[best->from].point,
                     .end = joints[best->to].point,
                     .guide = guide,
                     .tolerance = 1,
                     .corners = cornersOf(wires->isSquare(), wires->radius() > 0)});
                if (!route->arrives) {
                    continue;
                }
                auto finished = path->finished({route});
                if (finished && !finished->empty()) {
                    return WireForBus{std::nullopt, std::move(*finished)};
                }
            }
        }
        return fail(std::format("There is no way for a new wire of {} on {}", net, shown));
    }

}  // namespace qicad::routing
