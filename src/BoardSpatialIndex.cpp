// Where a board's items are, by layer.
#include "QiCad/Board/SpatialIndex.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/BoardText.hpp"
#include "Detail/Copper.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BoxTree.hpp"

namespace qicad::board {

    namespace {

        constexpr std::uint32_t notOnBoard = std::numeric_limits<std::uint32_t>::max();

        /// The trees that are no layer of the board.
        constexpr std::uint32_t wholeItems = 0;
        constexpr std::uint32_t holes = 1;
        constexpr std::array<std::string_view, 2> notLayers = {"(items)", "(holes)"};

        /// Fewer items than this are not worth waking other threads for.
        constexpr std::size_t worthSharing = 64;

        geo::Box2d anywhere() {
            const double nan = std::numeric_limits<double>::quiet_NaN();
            return geo::Box2d{Point2d{nan, nan}, Point2d{nan, nan}};
        }

        bool isAnywhere(const geo::Box2d& box) { return std::isnan(box.start.x()) || std::isnan(box.start.y()) || std::isnan(box.end.x()) || std::isnan(box.end.y()); }

        /// Whether two boxes are the same, those anywhere included.
        bool sameBox(const geo::Box2d& a, const geo::Box2d& b) {
            return (isAnywhere(a) && isAnywhere(b)) || (a.start == b.start && a.end == b.end);
        }

        geo::Box2d enclosing(const geo::Box2d& a, const geo::Box2d& b) {
            if (isAnywhere(a) || isAnywhere(b)) {
                return anywhere();
            }
            return geo::Box2d{Point2d{std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                              Point2d{std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        /// The net of an item or part, if it has one.
        template <class T>
        std::optional<NetName> netOf(const T& value) {
            if constexpr (std::is_same_v<T, ZoneItem>) {
                return value.effectiveNet();
            } else if constexpr (requires { requires std::is_same_v<std::remove_cvref_t<decltype(value.net)>, std::optional<NetName>>; }) {
                return value.net;
            } else {
                return std::nullopt;
            }
        }

        /// Calls `visit` with each name `value` lists itself on.
        template <class T, class F>
        void forEachLayerName(const T& value, const std::string& footprintLayer, F&& visit) {
            if constexpr (std::is_same_v<T, ViaItem>) {
                // On the copper layers it spans: see spannedLayers().
            } else if constexpr (std::is_same_v<T, ZoneItem> || std::is_same_v<T, PadItem>) {
                for (const auto& name : value.layers) {
                    visit(name);
                }
            } else if constexpr (std::is_same_v<T, FootprintText> || std::is_same_v<T, FootprintProperty>) {
                visit(value.attributes.layer.value_or(footprintLayer));
            } else if constexpr (requires { requires std::is_same_v<std::remove_cvref_t<decltype(value.layer())>, std::string>; }) {
                visit(value.layer());
            } else if constexpr (requires { requires std::is_same_v<std::remove_cvref_t<decltype(value.layer)>, std::string>; }) {
                visit(value.layer);
            } else if constexpr (requires { requires std::is_same_v<std::remove_cvref_t<decltype(value.layer)>, std::optional<std::string>>; }) {
                if (value.layer) {
                    visit(*value.layer);
                }
            }
        }

    }  // namespace

    /// Names by number, numbered in the order they were first met.  Names are
    /// only ever added, so that a later index's numbers agree with an earlier's.
    struct SpatialIndex::Names {
        std::vector<std::string> names;
        std::unordered_map<std::string, std::uint32_t> numbers;

        std::uint32_t add(const std::string& name) {
            const auto [found, added] = numbers.try_emplace(name, static_cast<std::uint32_t>(names.size()));
            if (added) {
                names.push_back(name);
            }
            return found->second;
        }

        [[nodiscard]] std::optional<std::uint32_t> find(const std::string& name) const {
            const auto found = numbers.find(name);
            return found == numbers.end() ? std::nullopt : std::optional(found->second);
        }
    };

    /// One item on one layer.
    struct SpatialIndex::Slot {
        ItemId item;
        std::optional<std::size_t> child;
        geo::Box2d box;
        std::uint32_t net = 0;
    };

    /// The items on one layer, in board order, and a tree of their boxes, by index.
    struct SpatialIndex::Tree {
        std::vector<Slot> slots;
        geo::BoxTree2d boxes;
    };

    /// Where a top-level item is, on every layer: a function of the item, the
    /// layers of the board, and the environment, and nothing else on the board.
    struct SpatialIndex::ItemRecord {
        struct Placement {
            std::uint32_t layer = 0;
            std::optional<std::size_t> child;
            geo::Box2d box;
            std::uint32_t net = 0;

            friend bool operator==(const Placement& a, const Placement& b) {
                return a.layer == b.layer && a.child == b.child && a.net == b.net && sameBox(a.box, b.box);
            }
        };

        ItemId id;
        std::vector<Placement> placements;
        /// The item with its text expanded, which it was worked out from, if it
        /// shows variables: it stands until the board's shown text differs.
        std::shared_ptr<const detail::ShownItem> shown;
    };

    namespace {

        /// What working out an item's placements needs of the board.
        struct BoardLayers {
            /// The board's own layers.
            std::vector<std::string> names;
            /// Its copper layers, in stack order.
            std::vector<std::string> stack;

            /// Calls `visit` with each layer `name` stands for: a wildcard the
            /// board's layers it matches, or any other name itself.
            template <class F>
            void expand(const std::string& name, F&& visit) const {
                if (name.starts_with("*.")) {
                    const std::string_view suffix = std::string_view(name).substr(1);
                    for (const auto& layer : names) {
                        if (layer.ends_with(suffix)) {
                            visit(layer);
                        }
                    }
                } else if (name.starts_with("F&B.")) {
                    const std::string suffix = name.substr(3);
                    visit("F" + suffix);
                    visit("B" + suffix);
                } else if (!name.empty()) {
                    visit(name);
                }
            }

            /// Calls `visit` with each copper layer `via` spans.
            template <class F>
            void forEachSpanned(const ViaItem& via, F&& visit) const {
                if (!via.layers) {
                    for (const auto& layer : stack) {
                        visit(layer);
                    }
                    return;
                }
                auto start = std::ranges::find(stack, via.layers->start);
                auto end = std::ranges::find(stack, via.layers->end);
                if (start == stack.end() || end == stack.end()) {
                    return;
                }
                if (start > end) {
                    std::swap(start, end);
                }
                for (auto layer = start; layer <= end; ++layer) {
                    visit(*layer);
                }
            }
        };

        /// Calls `visit` with each part of `item` that the index holds apart: each
        /// child of a footprint, or else the item itself.
        template <class F>
        void forEachPart(const Item& item, F&& visit) {
            qicad::visit(
                [&](const auto& value) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, FootprintInstanceItem>) {
                        for (std::size_t i = 0; i < value.footprint.items.size(); ++i) {
                            qicad::visit([&](const auto& child) { visit(child, std::optional(i), value.layer()); }, value.footprint.items[i]);
                        }
                    } else {
                        visit(value, std::optional<std::size_t>{}, std::string{});
                    }
                },
                item);
        }

        /// Calls `visit` with each layer `part` is on.
        template <class T, class F>
        void forEachLayerOf(const T& part, const std::string& footprintLayer, const BoardLayers& layers, F&& visit) {
            if constexpr (std::is_same_v<T, ViaItem>) {
                layers.forEachSpanned(part, visit);
            } else {
                forEachLayerName(part, footprintLayer, [&](const std::string& name) { layers.expand(name, visit); });
            }
        }

        /// The box of `part`, in the frame of what holds it: none when it has no
        /// place in the index, and a none within when it could not be bounded.
        template <class T>
        std::optional<std::optional<geo::Box2d>> partBox(const T& part, const FootprintInstanceItem* footprint, const Environment& environment) {
            if constexpr (std::is_same_v<T, FootprintProperty>) {
                if (!part.drawn()) {
                    return std::nullopt;
                }
                return detail::footprintTextBox(part.attributes, part.position, *footprint, environment);
            } else if constexpr (std::is_same_v<T, FootprintText>) {
                return detail::footprintTextBox(part.attributes, part.position, *footprint, environment);
            } else if constexpr (requires { part.boundingBox(environment); }) {
                const auto box = part.boundingBox(environment);
                return box ? std::optional<geo::Box2d>(*box) : std::optional<geo::Box2d>{};
            } else {
                return std::nullopt;
            }
        }

        /// `box`, in `footprint`'s frame, on the board: around all that the child
        /// could cover there, since an uneven scale does not only stretch a child
        /// (see Board::copperShapes(): it may be scaled in its own axes, and its
        /// strokes are not stretched), though it moves no point further than the
        /// larger scale would.
        geo::Box2d placedInFootprint(const geo::Box2d& box, const FootprintInstanceItem& footprint, const Matrix3x3d& frame) {
            const Vector2d scale = footprint.transform().scale;
            const bool scaled = std::isfinite(scale.x()) && scale.x() > 0.0 && std::isfinite(scale.y()) && scale.y() > 0.0 && scale.x() != scale.y();
            geo::Box2d local = box;
            if (scaled) {
                const double spread = std::abs(scale.x() - scale.y());
                const Point2d low = box.min();
                const Point2d high = box.max();
                const Vector2d grow{spread * (high.x() - low.x()) / scale.x(), spread * (high.y() - low.y()) / scale.y()};
                local = geo::Box2d{low - grow, high + grow};
            }
            return local.transformed(frame).boundingBox();
        }

    }  // namespace

    SpatialIndex::SpatialIndex() : _layers(std::make_shared<const Names>()), _nets(std::make_shared<const Names>()) {}

    SpatialIndex::SpatialIndex(const Board& board, const Environment& environment) { build(nullptr, board, environment, detail::shownText(board, environment, nullptr, nullptr)); }

    SpatialIndex::SpatialIndex(const SpatialIndex& previous, const Board& board, const Environment& environment) {
        build(&previous, board, environment, detail::shownText(board, environment, nullptr, nullptr));
    }

    SpatialIndex::SpatialIndex(const SpatialIndex* previous, const Board& board, const Environment& environment, const detail::ShownText& shown) {
        build(previous, board, environment, shown);
    }

    void SpatialIndex::build(const SpatialIndex* previous, const Board& board, const Environment& given, const detail::ShownText& shown) {
        _revision = detail::BoardAccess::revision(board);
        // The text is as it is drawn already.
        Environment environment = given;
        environment.board = nullptr;
        const std::vector<ItemId>& ids = board.itemIds();
        const std::vector<Item>& items = board.items();
        const std::vector<std::uint64_t>& changes = detail::BoardAccess::itemChanges(board);

        BoardLayers layers;
        for (const auto& layer : board.layers()) {
            layers.names.push_back(layer.name);
        }
        layers.stack = detail::copperStack(board);

        // Only the layer table can change where an item is but the item itself.
        const bool reusing = previous != nullptr && !previous->_trees.empty() && !detail::BoardAccess::layersChangedSince(board, previous->_revision);

        const auto recordOf = [&](ItemId id) -> const std::shared_ptr<const ItemRecord>* {
            if (!reusing || id.value >= previous->_positions.size() || previous->_positions[id.value] == notOnBoard) {
                return nullptr;
            }
            return &previous->_records[previous->_positions[id.value]];
        };

        // Each item's place, by identifier.
        std::uint64_t highest = 0;
        for (const ItemId id : ids) {
            highest = std::max(highest, id.value);
        }
        _positions.assign(highest + 1, notOnBoard);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            _positions[ids[i].value] = static_cast<std::uint32_t>(i);
        }

        // Which items need working out: those changed, and those whose text now
        // shows something else, though nothing about them has changed.
        std::vector<char> textChanged(items.size(), 0);
        if (reusing) {
            for (const auto& [id, held] : shown.items) {
                if (const auto* kept = recordOf(id); kept && (*kept)->shown != held) {
                    textChanged[_positions[id.value]] = 1;
                }
            }
        }
        _records.assign(items.size(), nullptr);
        std::vector<std::size_t> changed;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (const auto* kept = recordOf(ids[i]); kept && changes[i] <= previous->_revision && !textChanged[i]) {
                _records[i] = *kept;
            } else {
                changed.push_back(i);
            }
        }

        // Names first, so that the threads below only read them.  An earlier
        // index's tables are shared unless a name is new to them.
        std::shared_ptr<const Names> layerNames = reusing ? previous->_layers : std::make_shared<const Names>();
        std::shared_ptr<const Names> netNames = reusing ? previous->_nets : std::make_shared<const Names>();
        std::shared_ptr<Names> growingLayers;
        std::shared_ptr<Names> growingNets;
        const auto add = [](std::shared_ptr<const Names>& table, std::shared_ptr<Names>& growing, const std::string& name) {
            if (!table->find(name)) {
                if (!growing) {
                    growing = std::make_shared<Names>(*table);
                    table = growing;
                }
                (void)growing->add(name);
            }
        };
        if (!reusing) {
            for (const auto name : notLayers) {
                add(layerNames, growingLayers, std::string(name));
            }
            for (const auto& name : layers.names) {
                add(layerNames, growingLayers, name);
            }
            add(netNames, growingNets, "");
        }
        for (const std::size_t i : changed) {
            forEachPart(items[i], [&](const auto& part, std::optional<std::size_t> /*child*/, const std::string& footprintLayer) {
                using T = std::decay_t<decltype(part)>;
                if constexpr (requires { part.boundingBox(environment); } || std::is_same_v<T, FootprintText> || std::is_same_v<T, FootprintProperty>) {
                    forEachLayerOf(part, footprintLayer, layers, [&](const std::string& name) { add(layerNames, growingLayers, name); });
                    if (const auto net = netOf(part)) {
                        add(netNames, growingNets, net->name);
                    }
                }
            });
        }

        const auto numberOfNet = [&](const std::optional<NetName>& net) { return net ? *netNames->find(net->name) : 0U; };

        // The boxes, which take the time, on as many threads as are free.
        std::vector<std::shared_ptr<ItemRecord>> worked(changed.size());
        const auto work = [&](std::size_t k) {
            const std::size_t i = changed[k];
            auto record = std::make_shared<ItemRecord>();
            record->id = ids[i];
            record->shown = shown.held(ids[i]);
            const Item& item = record->shown ? record->shown->item : items[i];
            // What the item as a whole covers, if that can be said: an item this
            // library cannot bound could be anywhere.
            std::optional<geo::Box2d> whole = qicad::visit(
                [&](const auto& value) -> std::optional<geo::Box2d> {
                    if constexpr (requires { value.boundingBox(environment); }) {
                        const auto box = value.boundingBox(environment);
                        return box ? std::optional(*box) : std::nullopt;
                    } else {
                        return std::nullopt;
                    }
                },
                item);

            const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item);
            const Matrix3x3d frame = footprint ? detail::footprintFrame(*footprint) : Matrix3x3d::identity();

            forEachPart(item, [&](const auto& part, std::optional<std::size_t> child, const std::string& footprintLayer) {
                const auto local = partBox(part, footprint, environment);
                if (!local) {
                    return;
                }
                const geo::Box2d box = !*local ? anywhere() : footprint ? placedInFootprint(**local, *footprint, frame) : **local;
                const std::uint32_t net = numberOfNet(netOf(part));
                forEachLayerOf(part, footprintLayer, layers, [&](const std::string& name) {
                    const std::uint32_t layer = *layerNames->find(name);
                    // A wildcard may match what another name has already listed.
                    const auto same = [&](const ItemRecord::Placement& placed) { return placed.layer == layer && placed.child == child; };
                    if (std::ranges::none_of(record->placements, same)) {
                        record->placements.push_back({layer, child, box, net});
                    }
                });
                if (whole) {
                    whole = enclosing(*whole, box);
                }
            });
            // The item's drills, on any layers they go through.
            const auto* via = qicad::getIf<ViaItem>(&item);
            const std::string holeLayer = via && via->layers ? via->layers->start : layers.stack.empty() ? std::string{} : layers.stack.front();
            for (const auto& [child, hole] : detail::drilledHoles(item, holeLayer, layers.stack)) {
                const board::PadItem* pad = footprint && child ? qicad::getIf<PadItem>(&footprint->footprint.items[*child]) : nullptr;
                record->placements.push_back({holes, child, hole.boundingBox(), numberOfNet(pad ? pad->net : via ? via->net : std::nullopt)});
            }
            record->placements.push_back({wholeItems, std::nullopt, whole.value_or(anywhere()), 0U});
            worked[k] = std::move(record);
        };
        if (changed.size() < worthSharing) {
            for (std::size_t k = 0; k < changed.size(); ++k) {
                work(k);
            }
        } else {
            detail::threadPool().forEach(changed.size(), work);
        }

        // Which layers now differ from those of `previous`.
        std::vector<char> differs(layerNames->names.size(), reusing ? 0 : 1);
        if (reusing) {
            std::fill(differs.begin() + static_cast<std::ptrdiff_t>(previous->_trees.size()), differs.end(), 1);
        }
        const auto markLayers = [&](const ItemRecord& record) {
            for (const auto& placed : record.placements) {
                differs[placed.layer] = 1;
            }
        };
        for (std::size_t k = 0; k < changed.size(); ++k) {
            const std::size_t i = changed[k];
            const auto* kept = recordOf(ids[i]);
            if (kept && (*kept)->placements == worked[k]->placements) {
                // Changed in no way that matters here, so the trees stand.
                _records[i] = worked[k]->shown == (*kept)->shown ? *kept : std::move(worked[k]);
            } else {
                if (kept) {
                    markLayers(**kept);
                }
                markLayers(*worked[k]);
                _records[i] = std::move(worked[k]);
            }
        }

        if (reusing) {
            for (const auto& record : previous->_records) {
                if (record->id.value >= _positions.size() || _positions[record->id.value] == notOnBoard) {
                    markLayers(*record);  // Gone from the board.
                }
            }
        }

        // The trees of layers that differ, from every item on them in board
        // order; the others are as they were, as items keep their relative order.
        std::vector<std::vector<Slot>> slots(layerNames->names.size());
        for (const auto& record : _records) {
            for (const auto& placed : record->placements) {
                if (differs[placed.layer]) {
                    slots[placed.layer].push_back({record->id, placed.child, placed.box, placed.net});
                }
            }
        }
        _trees.assign(layerNames->names.size(), nullptr);
        std::vector<std::size_t> building;
        for (std::size_t layer = 0; layer < _trees.size(); ++layer) {
            if (differs[layer]) {
                building.push_back(layer);
            } else {
                _trees[layer] = previous->_trees[layer];
            }
        }
        detail::threadPool().forEach(building.size(), [&](std::size_t k) {
            const std::size_t layer = building[k];
            auto tree = std::make_shared<Tree>();
            tree->slots = std::move(slots[layer]);
            std::vector<geo::Box2d> boxes;
            boxes.reserve(tree->slots.size());
            for (const auto& slot : tree->slots) {
                boxes.push_back(slot.box);
            }
            tree->boxes = geo::BoxTree2d(boxes);
            _trees[layer] = std::move(tree);
        });
        _layers = std::move(layerNames);
        _nets = std::move(netNames);
    }

    SpatialIndex::Entry SpatialIndex::entryOf(const Slot& slot) const {
        return {ItemReference{_positions[slot.item.value], slot.child}, slot.box, slot.net};
    }

    const SpatialIndex::Tree* SpatialIndex::treeOf(const std::string& layer) const {
        const auto number = _layers->find(layer);
        return number && *number >= notLayers.size() ? _trees[*number].get() : nullptr;
    }

    std::vector<SpatialIndex::Entry> SpatialIndex::found(const Tree& tree, const geo::Box2d& region) const {
        std::vector<Entry> out;
        for (const std::size_t k : tree.boxes.overlapping(region)) {
            out.push_back(entryOf(tree.slots[k]));
        }
        return out;
    }

    std::vector<std::string> SpatialIndex::layers() const {
        if (_layers->names.size() <= notLayers.size()) {
            return {};
        }
        return {_layers->names.begin() + static_cast<std::ptrdiff_t>(notLayers.size()), _layers->names.end()};
    }

    std::vector<SpatialIndex::Entry> SpatialIndex::entries(const std::string& layer) const {
        std::vector<Entry> out;
        if (const Tree* tree = treeOf(layer)) {
            out.reserve(tree->slots.size());
            for (const auto& slot : tree->slots) {
                out.push_back(entryOf(slot));
            }
        }
        return out;
    }

    std::vector<SpatialIndex::Entry> SpatialIndex::overlapping(const std::string& layer, const geo::Box2d& region) const {
        const Tree* tree = treeOf(layer);
        return tree ? found(*tree, region) : std::vector<Entry>{};
    }

    void SpatialIndex::forEachPair(const std::string& layer, double distance, const std::function<void(const Entry&, const Entry&)>& visit) const {
        const Tree* tree = treeOf(layer);
        if (tree == nullptr) {
            return;
        }
        const Vector2d margin{distance, distance};
        for (std::size_t k = 0; k < tree->slots.size(); ++k) {
            const Slot& slot = tree->slots[k];
            const Entry first = entryOf(slot);
            if (isAnywhere(slot.box)) {
                for (std::size_t other = k + 1; other < tree->slots.size(); ++other) {
                    visit(first, entryOf(tree->slots[other]));
                }
                continue;
            }
            for (const std::size_t other : tree->boxes.overlapping(geo::Box2d{slot.box.min() - margin, slot.box.max() + margin})) {
                if (other > k) {
                    visit(first, entryOf(tree->slots[other]));
                }
            }
        }
    }

    std::vector<SpatialIndex::Entry> SpatialIndex::overlappingHoles(const geo::Box2d& region) const {
        return _trees.empty() ? std::vector<Entry>{} : found(*_trees[holes], region);
    }

    std::vector<std::size_t> SpatialIndex::overlappingItems(const geo::Box2d& region) const {
        std::vector<std::size_t> out;
        if (!_trees.empty()) {
            const Tree& tree = *_trees[wholeItems];
            for (const std::size_t k : tree.boxes.overlapping(region)) {
                out.push_back(_positions[tree.slots[k].item.value]);
            }
        }
        return out;
    }

    std::optional<std::size_t> SpatialIndex::positionOf(ItemId id) const {
        if (id.value >= _positions.size() || _positions[id.value] == notOnBoard) {
            return std::nullopt;
        }
        return _positions[id.value];
    }

    std::vector<SpatialIndex::Placement> SpatialIndex::placementsOf(ItemId id) const {
        std::vector<Placement> out;
        if (const auto position = positionOf(id)) {
            for (const auto& placed : _records[*position]->placements) {
                if (placed.layer != wholeItems) {
                    out.push_back({placed.layer == holes ? nullptr : &_layers->names[placed.layer], placed.child, placed.box});
                }
            }
        }
        return out;
    }

    const std::string& SpatialIndex::netName(std::size_t net) const { return _nets->names.at(net); }

    std::size_t SpatialIndex::treesSharedWith(const SpatialIndex& other) const {
        std::size_t shared = 0;
        for (std::size_t layer = notLayers.size(); layer < std::min(_trees.size(), other._trees.size()); ++layer) {
            if (_trees[layer] == other._trees[layer]) {
                ++shared;
            }
        }
        return shared;
    }

}  // namespace qicad::board
