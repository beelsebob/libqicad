// Flipping footprints between the front and the back of a board.
#include <algorithm>
#include <charconv>
#include <cstdint>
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

        // Mirroring in the footprint's own frame, across its y axis (x -> -x).
        // A placement angle A becomes -A, since mirroring a shape turned by A
        // is turning the mirrored shape by -A.

        void mirror(Point2d& p) {
            p.x() = -p.x();
        }

        void mirror(std::optional<Point2d>& p) {
            if (p) {
                mirror(*p);
            }
        }

        void mirror(std::optional<Angled>& angle) {
            if (angle) {
                *angle = -*angle;
            }
        }

        void mirror(geometry::RigidTransform& placement) {
            mirror(placement.position);
            mirror(placement.angle);
        }

        void mirror(std::vector<PathElement>& points) {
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
        void mirror(Text& text) {
            mirror(text.placement);
            auto justification = text.justification.value_or(Justification{});
            justification.mirror = !justification.mirror;
            // Centred, unmirrored text needs no justification.
            text.justification = justification == Justification{} ? std::nullopt : std::optional(justification);
        }

        void flip(board::GraphicItem& g, const LayerFlipper& layers) {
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

        void flip(board::TextAttributes& a, const LayerFlipper& layers) {
            mirror(a.text);
            layers(a.layer);
        }

        void flip(board::TextItem& t, const LayerFlipper& layers) {
            mirror(t.text);
            layers(t.layer);
        }

        void flip(board::TextBoxItem& t, const LayerFlipper& layers) {
            mirror(t.text);
            mirror(t.end);
            mirror(t.points);
            layers(t.layer);
        }

        void flip(board::TableItem& t, const LayerFlipper& layers) {
            for (auto& cell : t.cells) {
                mirror(cell.text);
                mirror(cell.end);
                mirror(cell.points);
                layers(cell.layer);
            }
            layers(t.layer);
        }

        void flip(board::DimensionItem& d, const LayerFlipper& layers) {
            mirror(d.points);
            // The height is measured across the dimension line, whose sides swap;
            // an orthogonal dimension's is across its axis, which a horizontal one keeps.
            const bool horizontal = d.type == board::DimensionType::Orthogonal && d.orientation.value_or(0) == 0;
            if (d.height && !horizontal) {
                *d.height = -*d.height;
            }
            if (d.text) {
                flip(*d.text, layers);
            }
            layers(d.layer);
        }

        void flip(board::ZoneItem& z, const LayerFlipper& layers) {
            for (auto& polygon : z.polygons) {
                mirror(polygon.points);
            }
            for (auto& polygon : z.filledPolygons) {
                mirror(polygon.points);
                layers(polygon.layer);
            }
            layers(z.layers);
        }

        void flip(std::vector<board::PadPrimitive>& primitives, const LayerFlipper& layers) {
            for (auto& primitive : primitives) {
                if (auto* g = std::get_if<board::GraphicItem>(&primitive)) {
                    flip(*g, layers);
                }
            }
        }

        /// Mirrors a pad's shape in its own frame: a trapezoid's taper across x,
        /// and chamfers from one side to the other.
        template <class P>
        void mirrorShape(P& p, const LayerFlipper& layers) {
            if (p.rectangleDelta) {
                p.rectangleDelta->x() = -p.rectangleDelta->x();
            }
            if (p.chamfer) {
                std::swap(p.chamfer->topLeft, p.chamfer->topRight);
                std::swap(p.chamfer->bottomLeft, p.chamfer->bottomRight);
            }
            flip(p.primitives, layers);
        }

        void flip(board::Pad& p, const LayerFlipper& layers) {
            if (p.at) {
                mirror(*p.at);
            }
            mirrorShape(p, layers);
            if (p.drill) {
                mirror(p.drill->offset);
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
                    mirrorShape(layer, layers);
                    mirror(layer.offset);
                }
            }
        }

        void flip(board::FootprintItem& item, const LayerFlipper& layers) {
            std::visit(
                [&](auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, board::FootprintProperty> || std::is_same_v<T, board::FootprintText>) {
                        flip(value.attributes, layers);
                    } else if constexpr (std::is_same_v<T, board::GraphicItem> || std::is_same_v<T, board::TextBoxItem> ||
                                         std::is_same_v<T, board::TableItem> || std::is_same_v<T, board::DimensionItem> || std::is_same_v<T, board::Pad> ||
                                         std::is_same_v<T, board::ZoneItem>) {
                        flip(value, layers);
                    } else if constexpr (std::is_same_v<T, board::ImageItem> || std::is_same_v<T, board::ReferencePointItem>) {
                        mirror(value.at);
                        layers(value.layer);
                    } else if constexpr (std::is_same_v<T, board::ExtrudedBody>) {
                        layers(value.layer);
                    }
                    // 3D models follow the footprint's side when drawn; groups,
                    // variants and kept records carry no geometry.
                },
                item);
        }

    }  // namespace

    Result<board::FootprintInstanceItem> Board::flipped(const board::FootprintInstanceItem& footprint) const {
        if (footprint.unresolvedFrame) {
            return std::unexpected(Error{ErrorCode::ConversionRefused, "a footprint with children kept in its legacy frame cannot be flipped"});
        }
        const LayerFlipper layers(*this);
        board::FootprintInstanceItem out = footprint;
        out.layer = layers(out.layer.value_or("F.Cu"));
        if (out.transform) {
            out.transform->rotate = -out.transform->rotate;
        }
        layers(out.footprint.privateLayers);
        for (auto& item : out.footprint.items) {
            flip(item, layers);
        }
        return out;
    }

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
        auto found = document().find(uuid);
        if (!found) {
            return std::unexpected(found.error());
        }
        const auto& ids = document().itemIds();
        const auto index = static_cast<std::size_t>(*found - document().items().data());
        return flip(ids[index]);
    }

}  // namespace kicad
