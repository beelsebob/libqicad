// Flipping footprints between the front and the back of a board.
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "KiCad/Board.hpp"

namespace kicad {

    namespace {

        /// Maps a layer name to the one on the other side of the board: `F.X`
        /// and `B.X` swap, and inner copper layer `InK.Cu` becomes
        /// `In(N-1-K).Cu` of the board's N copper layers.  Other names
        /// (`*.Cu`, `F&B.Cu`, `Edge.Cuts`, `User.1`, ...) are kept.
        class LayerFlipper {
        public:
            explicit LayerFlipper(const Board& board) {
                for (const auto& def : board.layers()) {
                    if (def.name == "F.Cu" || def.name == "B.Cu" || (def.name.starts_with("In") && def.name.ends_with(".Cu"))) {
                        ++_copperLayers;
                    }
                }
            }

            [[nodiscard]] std::string operator()(const std::string& name) const {
                if (name.starts_with("F.")) {
                    return "B." + name.substr(2);
                }
                if (name.starts_with("B.")) {
                    return "F." + name.substr(2);
                }
                if (name.starts_with("In") && name.ends_with(".Cu") && _copperLayers > 2) {
                    std::int64_t k = 0;
                    const char* first = name.data() + 2;
                    const char* last = name.data() + name.size() - 3;
                    if (auto [end, ec] = std::from_chars(first, last, k); ec == std::errc{} && end == last && k >= 1 && k <= _copperLayers - 2) {
                        return "In" + std::to_string(_copperLayers - 1 - k) + ".Cu";
                    }
                }
                return name;
            }

            void operator()(std::optional<std::string>& name) const {
                if (name) {
                    *name = (*this)(*name);
                }
            }

            void operator()(StringList& names) const {
                for (auto& name : names) {
                    name = (*this)(name);
                }
            }

        private:
            std::int64_t _copperLayers = 0;
        };

        /// Mirrors geometry across the vertical line x = `axis` and moves it to
        /// the layers on the other side.  A placement angle A becomes -A, since
        /// mirroring a shape turned by A is turning the mirrored shape by -A.
        struct Flipper {
            const LayerFlipper& layers;
            double axis = 0.0;

            /// The same flip, in a footprint's own frame (about its y axis).
            [[nodiscard]] Flipper local() const { return {layers, 0.0}; }

            void mirror(Point2d& p) const { p.x() = 2 * axis - p.x(); }

            void mirror(std::optional<Point2d>& p) const {
                if (p) {
                    mirror(*p);
                }
            }

            static void mirror(std::optional<Angled>& angle) {
                if (angle) {
                    *angle = -*angle;
                }
            }

            void mirror(geometry::RigidTransform& placement) const {
                mirror(placement.position);
                mirror(placement.angle);
            }

            void mirror(std::vector<PathElement>& points) const {
                for (auto& element : points) {
                    if (auto* p = std::get_if<Point2d>(&element)) {
                        mirror(*p);
                    } else if (auto* arc = std::get_if<PathArc>(&element)) {
                        mirror(arc->start);
                        mirror(arc->mid);
                        mirror(arc->end);
                    }
                }
            }

            /// Text reads backwards from the other side, so its mirror flag is toggled.
            void mirror(Text& text) const {
                mirror(text.placement);
                auto justification = text.justification.value_or(Justification{});
                justification.mirror = !justification.mirror;
                // Centred, unmirrored text needs no justification.
                text.justification = justification == Justification{} ? std::nullopt : std::optional(justification);
            }

            void operator()(board::GraphicItem& g) const {
                mirror(g.start);
                mirror(g.mid);
                mirror(g.end);
                mirror(g.center);
                mirror(g.points);
                mirror(g.rotationAngle);
                // The arc runs the other way round, so its ends swap.
                if (g.startAngle || g.endAngle) {
                    std::swap(g.startAngle, g.endAngle);
                    mirror(g.startAngle);
                    mirror(g.endAngle);
                }
                layers(g.layer);
            }

            void operator()(board::TextAttributes& a) const {
                mirror(a.text);
                layers(a.layer);
            }

            void operator()(board::FootprintProperty& p) const { (*this)(p.attributes); }
            void operator()(board::FootprintText& t) const { (*this)(t.attributes); }

            void operator()(board::TextItem& t) const {
                mirror(t.text);
                layers(t.layer);
            }

            void operator()(board::TextBoxItem& t) const {
                mirror(t.text);
                mirror(t.end);
                mirror(t.points);
                layers(t.layer);
            }

            void operator()(board::TableItem& t) const {
                for (auto& cell : t.cells) {
                    mirror(cell.text);
                    mirror(cell.end);
                    mirror(cell.points);
                    layers(cell.layer);
                }
                layers(t.layer);
            }

            void operator()(board::DimensionItem& d) const {
                mirror(d.points);
                // The height is measured across the dimension line, whose sides swap;
                // an orthogonal dimension's is across its axis, which a horizontal one keeps.
                const bool horizontal = d.type == board::DimensionType::Orthogonal && d.orientation.value_or(0) == 0;
                if (d.height && !horizontal) {
                    *d.height = -*d.height;
                }
                if (d.text) {
                    (*this)(*d.text);
                }
                layers(d.layer);
            }

            void operator()(board::ZoneItem& z) const {
                for (auto& polygon : z.polygons) {
                    mirror(polygon.points);
                }
                for (auto& polygon : z.filledPolygons) {
                    mirror(polygon.points);
                    layers(polygon.layer);
                }
                layers(z.layers);
            }

            void operator()(board::ImageItem& i) const {
                mirror(i.at);
                layers(i.layer);
            }

            void operator()(board::ReferencePointItem& r) const {
                mirror(r.at);
                layers(r.layer);
            }

            void operator()(board::TargetItem& t) const {
                mirror(t.at);
                layers(t.layer);
            }

            void operator()(board::SegmentItem& s) const {
                mirror(s.start);
                mirror(s.end);
                layers(s.layer);
            }

            void operator()(board::TrackArcItem& a) const {
                mirror(a.start);
                mirror(a.mid);
                mirror(a.end);
                layers(a.layer);
            }

            void operator()(board::ViaItem& v) const {
                mirror(v.at);
                // The span keeps running from the front: its ends swap sides and places.
                if (v.layers) {
                    v.layers = board::ViaLayers{layers(v.layers->end), layers(v.layers->start)};
                }
            }

            void operator()(board::GeneratedItem& g) const { layers(g.layer); }

            void operator()(board::ExtrudedBody& b) const { layers(b.layer); }

            /// Mirrors a pad's shape in its own frame: a trapezoid's taper across x,
            /// and chamfers from one side to the other.
            template <class P>
            void mirrorShape(P& p) const {
                if (p.rectangleDelta) {
                    p.rectangleDelta->x() = -p.rectangleDelta->x();
                }
                if (p.chamfer) {
                    std::swap(p.chamfer->topLeft, p.chamfer->topRight);
                    std::swap(p.chamfer->bottomLeft, p.chamfer->bottomRight);
                }
                const Flipper shape = local();
                for (auto& primitive : p.primitives) {
                    if (auto* g = std::get_if<board::GraphicItem>(&primitive)) {
                        shape(*g);
                    }
                }
            }

            void operator()(board::Pad& p) const {
                if (p.at) {
                    mirror(*p.at);
                }
                mirrorShape(p);
                if (p.drill) {
                    local().mirror(p.drill->offset);
                }
                layers(p.layers);
                layers(p.zoneLayerConnections);
                for (auto* drill : {&p.backdrill, &p.tertiaryDrill}) {
                    if (*drill) {
                        layers((*drill)->startLayer);
                        layers((*drill)->endLayer);
                    }
                }
                std::swap(p.frontPostMachining, p.backPostMachining);
                if (p.padstack) {
                    for (auto& layer : p.padstack->layers) {
                        layer.name = layers(layer.name);
                        mirrorShape(layer);
                        local().mirror(layer.offset);
                    }
                }
            }

            /// The footprint turns over about the vertical line through `axis`;
            /// its children, in its own frame, about its y axis.
            Result<void> operator()(board::FootprintInstanceItem& f) const {
                if (f.unresolvedFrame) {
                    return std::unexpected(Error{ErrorCode::ConversionRefused, "a footprint with children kept in its legacy frame cannot be flipped"});
                }
                f.layer = layers(f.layer.value_or("F.Cu"));
                if (f.transform) {
                    mirror(f.transform->translate);
                    f.transform->rotate = -f.transform->rotate;
                }
                layers(f.footprint.privateLayers);
                const Flipper children = local();
                for (auto& item : f.footprint.items) {
                    std::visit(
                        [&](auto& value) {
                            if constexpr (std::is_invocable_v<const Flipper&, decltype(value)>) {
                                children(value);
                            }
                            // 3D models follow the footprint's side when drawn; groups,
                            // variants and kept records carry no geometry.
                        },
                        item);
                }
                return {};
            }

            Result<void> operator()(board::Item& item) const {
                return std::visit(
                    [&](auto& value) -> Result<void> {
                        using T = std::decay_t<decltype(value)>;
                        if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                            return (*this)(value);
                        } else if constexpr (std::is_same_v<T, Unrecognized>) {
                            return std::unexpected(Error{ErrorCode::InvalidArgument, "an item kept as read cannot be flipped"});
                        } else if constexpr (std::is_invocable_v<const Flipper&, T&>) {
                            (*this)(value);
                        }
                        // Groups and comments carry no geometry.
                        return {};
                    },
                    item);
            }
        };

    }  // namespace

    Result<board::Item> Board::flipped(const board::Item& item, double axis) const {
        const LayerFlipper layers(*this);
        board::Item out = item;
        if (auto r = Flipper{layers, axis}(out); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    Result<board::FootprintInstanceItem> Board::flipped(const board::FootprintInstanceItem& footprint) const {
        const double axis = footprint.transform ? footprint.transform->translate.x() : 0.0;
        return flipped(board::Item{footprint}, axis).transform([](board::Item item) { return std::get<board::FootprintInstanceItem>(std::move(item)); });
    }

    namespace {

        Result<ItemId> idOf(const Board& board, const Uuid& uuid) {
            return board.find(uuid).transform([&](const board::Item* found) { return board.itemIds()[static_cast<std::size_t>(found - board.items().data())]; });
        }

    }  // namespace

    Result<void> Mutable<Board>::flip(ItemId id) {
        const auto* item = document().find(id);
        const auto* footprint = item ? std::get_if<board::FootprintInstanceItem>(item) : nullptr;
        if (!footprint) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "no footprint has that identifier"});
        }
        auto flippedFootprint = document().flipped(*footprint);
        if (!flippedFootprint) {
            return std::unexpected(flippedFootprint.error());
        }
        return replaceItem(id, std::move(*flippedFootprint));
    }

    Result<void> Mutable<Board>::flip(const Uuid& uuid) {
        return idOf(document(), uuid).and_then([this](ItemId id) { return flip(id); });
    }

    Result<void> Mutable<Board>::flip(ItemId id, double axis) {
        const auto* item = document().find(id);
        if (!item) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "no item has that identifier"});
        }
        auto flippedItem = document().flipped(*item, axis);
        if (!flippedItem) {
            return std::unexpected(flippedItem.error());
        }
        return replaceItem(id, std::move(*flippedItem));
    }

    Result<void> Mutable<Board>::flip(const Uuid& uuid, double axis) {
        return idOf(document(), uuid).and_then([&](ItemId id) { return flip(id, axis); });
    }

    Result<void> Mutable<Board>::flip(std::span<const ItemId> ids, double axis) {
        for (const auto id : ids) {
            if (auto r = flip(id, axis); !r) {
                return r;
            }
        }
        return {};
    }

}  // namespace kicad
