// Checking footprints, text and layers an item at a time: how a footprint declares its net ties
// and its type, whether it is scaled, which way text reads on each side, and what is placed on
// a copper layer the board does not have.
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Indirect.hpp"

namespace kicad::detail {

    namespace {

        using drc::Check;

        const std::array<std::string_view, 4> frontLayers{"F.Cu", "F.SilkS", "F.Mask", "F.Fab"};
        const std::array<std::string_view, 4> backLayers{"B.Cu", "B.SilkS", "B.Mask", "B.Fab"};

        /// Whether `name` names a copper layer, the board's or not.
        bool copperName(std::string_view name) {
            return name == "F.Cu" || name == "B.Cu" || (name.starts_with("In") && name.ends_with(".Cu"));
        }

        /// A layer's canonical numeric ID, which orders layers as KiCad does in choosing a pad's
        /// principal layer, copper and technical layers interleaved; none for a name with none.
        std::optional<int> canonicalId(std::string_view name) {
            static constexpr std::array<std::string_view, 16> first{"F.Cu",   "F.Mask",  "B.Cu",   "B.Mask",  "In1.Cu", "F.SilkS", "In2.Cu",  "B.SilkS",
                                                                    "In3.Cu", "F.Adhes", "In4.Cu", "B.Adhes", "In5.Cu", "F.Paste", "In6.Cu", "B.Paste"};
            static constexpr std::array<std::string_view, 11> odd{"Dwgs.User", "Cmts.User", "Eco1.User", "Eco2.User", "Edge.Cuts", "Margin",
                                                                  "B.CrtYd",   "F.CrtYd",   "B.Fab",     "F.Fab",     "Rescue"};
            if (const auto at = std::ranges::find(first, name); at != first.end()) {
                return static_cast<int>(at - first.begin());
            }
            if (const auto at = std::ranges::find(odd, name); at != odd.end()) {
                return 17 + 2 * static_cast<int>(at - odd.begin());
            }
            // The rest of the inner copper layers at the even IDs, and the user layers at the odd ones.
            const auto numbered = [&](std::string_view prefix, std::string_view suffix) -> std::optional<int> {
                if (!name.starts_with(prefix) || !name.ends_with(suffix) || name.size() <= prefix.size() + suffix.size()) {
                    return std::nullopt;
                }
                int number = 0;
                for (const char ch : name.substr(prefix.size(), name.size() - prefix.size() - suffix.size())) {
                    if (ch < '0' || ch > '9') {
                        return std::nullopt;
                    }
                    number = number * 10 + (ch - '0');
                }
                return number;
            };
            if (const auto inner = numbered("In", ".Cu"); inner && *inner >= 1 && *inner <= 30) {
                return 2 * *inner + 2;
            }
            if (const auto user = numbered("User.", ""); user && *user >= 1 && *user <= 45) {
                return 37 + 2 * *user;
            }
            return std::nullopt;
        }

        /// The layers a pad's `layers` resolve to: each it names, and for a wildcard (`*.Cu`,
        /// `F&B.Cu`, `*.Mask` and the like) the layers of the board it matches.
        std::vector<std::string> resolvedLayers(const board::PadItem& pad, const Board& board, const std::vector<std::string>& stack) {
            std::vector<std::string> out;
            for (const std::string& name : pad.layers) {
                if (name == "*.Cu") {
                    out.insert(out.end(), stack.begin(), stack.end());
                } else if (name == "F&B.Cu") {
                    out.insert(out.end(), {"F.Cu", "B.Cu"});
                } else if (name.starts_with("*.")) {
                    for (const char* side : {"F", "B"}) {
                        const std::string matched = side + name.substr(1);
                        if (std::ranges::find(board.layers(), matched, &board::LayerDefinition::name) != board.layers().end()) {
                            out.push_back(matched);
                        }
                    }
                } else {
                    out.push_back(name);
                }
            }
            return out;
        }

        /// What a footprint's pads say it is: through-hole if any is plated through-hole, else
        /// surface-mount if any is a surface pad on copper, else nothing.  Connector pads, holes
        /// with no plating and pads made for something special (fiducials, heatsinks, castellated
        /// and mechanical pads) say nothing.
        /// Whether a pad with `property` is made for something special, and says nothing of its
        /// footprint's type.
        bool special(board::PadProperty property) {
            switch (property) {
                case board::PadProperty::FiducialGlobal:
                case board::PadProperty::FiducialLocal:
                case board::PadProperty::Heatsink:
                case board::PadProperty::Castellated:
                case board::PadProperty::Mechanical:
                    return true;
                default:
                    return false;
            }
        }

        enum class ImpliedType : char {
            None,
            Surface,
            Through,
        };

        ImpliedType impliedTypeOf(const board::FootprintInstanceItem& footprint) {
            ImpliedType out = ImpliedType::None;
            for (const auto& child : footprint.footprint.items) {
                const auto* pad = kicad::getIf<board::PadItem>(&child);
                if (!pad || (pad->property && special(*pad->property))) {
                    continue;
                }
                if (pad->type == board::PadType::ThroughHole) {
                    return ImpliedType::Through;
                }
                if (pad->type == board::PadType::Smd && std::ranges::any_of(pad->layers, [](const std::string& name) { return name == "*.Cu" || name == "F&B.Cu" || copperName(name); })) {
                    out = ImpliedType::Surface;
                }
            }
            return out;
        }

        bool hasPads(const board::FootprintInstanceItem& footprint) {
            return std::ranges::any_of(footprint.footprint.items, [](const auto& child) { return kicad::holdsAlternative<board::PadItem>(child); });
        }

        /// The pad numbers a footprint's net-tie groups name of no pad it has, and those a group names
        /// again, each once for its group.
        std::vector<drc::NetTieFault> netTieFaults(const board::FootprintInstanceItem& footprint) {
            std::set<std::string> numbers;
            for (const auto& child : footprint.footprint.items) {
                if (const auto* pad = kicad::getIf<board::PadItem>(&child)) {
                    numbers.insert(pad->number);
                }
            }
            std::vector<drc::NetTieFault> out;
            const auto groups = netTieGroups(footprint);
            for (std::size_t g = 0; g < groups.size(); ++g) {
                std::set<std::string> seen;
                std::set<std::string> repeated;
                for (const auto& number : groups[g]) {
                    if (!seen.insert(number).second) {
                        if (repeated.insert(number).second) {
                            out.push_back({g, number, true});
                        }
                    } else if (!numbers.contains(number)) {
                        out.push_back({g, number, false});
                    }
                }
            }
            return out;
        }

        /// The copper layer the item `value` is placed on that the board does not have, if any:
        /// a graphic's, text's or track's own; a surface or connector pad's principal layer, the
        /// first of all it resolves to by canonical ID; a via's top or bottom.  A through-hole pad or
        /// a zone is never on one, and a table's cells are looked at apart.
        template <class T>
        std::optional<std::string> disabledLayerOf(const T& value, const Board& board, const std::vector<std::string>& stack) {
            const auto disabled = [&](const std::string& name) { return copperName(name) && std::ranges::find(stack, name) == stack.end(); };
            if constexpr (std::is_same_v<T, board::ViaItem>) {
                if (value.layers) {
                    for (const std::string* end : {&value.layers->start, &value.layers->end}) {
                        if (disabled(*end)) {
                            return *end;
                        }
                    }
                }
                return std::nullopt;
            } else if constexpr (std::is_same_v<T, board::PadItem>) {
                if (value.type != board::PadType::Smd && value.type != board::PadType::Connect) {
                    return std::nullopt;
                }
                const std::optional<std::string> principal = principalLayer(value, board, stack);
                return principal && disabled(*principal) ? principal : std::nullopt;
            } else if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem> || std::is_same_v<T, board::ShapeItem> ||
                                 std::is_same_v<T, board::BarcodeItem> || std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem>) {
                return disabled(value.layer()) ? std::optional(value.layer()) : std::nullopt;
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                return value.attributes.layer && disabled(*value.attributes.layer) ? value.attributes.layer : std::nullopt;
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                return disabled(value.layer) ? std::optional(value.layer) : std::nullopt;
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                return value.layer && disabled(*value.layer) ? value.layer : std::nullopt;
            } else {
                return std::nullopt;
            }
        }

    }  // namespace

    std::optional<std::string> principalLayer(const board::PadItem& pad, const Board& board, const std::vector<std::string>& stack) {
        // A layer with no canonical ID comes after all that have one.
        const auto order = [](const std::string& name) { return canonicalId(name).value_or(std::numeric_limits<int>::max()); };
        std::optional<std::string> principal;
        for (const std::string& name : resolvedLayers(pad, board, stack)) {
            if (!principal || order(name) < order(*principal)) {
                principal = name;
            }
        }
        return principal;
    }

    struct StandaloneChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        bool any = false;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// Adds a violation of `check` by the item at `reference` alone, at its position, its
        /// location on `layer`.
        void report(Check check, const board::ItemReference& reference, const std::optional<std::string>& layer, std::vector<drc::Violation>& found,
                    drc::Detail detail = drc::NoDetail{}) const {
            const Reporting reporting = reportingOf(inputs, check, std::nullopt);
            drc::Violation violation = itemViolation(inputs.board, check, reporting.severity, {reference, uuidOf(inputs.board, reference), positionOn(inputs.board, reference)});
            violation.locations.front().layer = layer;
            violation.detail = std::move(detail);
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        void checkFootprint(std::size_t item, const board::FootprintInstanceItem& footprint, std::vector<drc::Violation>& found) const {
            const board::ItemReference reference{item, std::nullopt};
            if (runs(Check::Footprint)) {
                for (drc::NetTieFault& fault : netTieFaults(footprint)) {
                    report(Check::Footprint, reference, footprint.layer(), found, std::move(fault));
                }
            }
            if (runs(Check::FootprintTypeMismatch)) {
                const auto& attributes = footprint.footprint.attributes;
                const bool surface = std::ranges::find(attributes, "smd") != attributes.end();
                const bool through = std::ranges::find(attributes, "through_hole") != attributes.end();
                const ImpliedType pads = impliedTypeOf(footprint);
                if (surface != through && pads != ImpliedType::None && (pads == ImpliedType::Through) != through) {
                    report(Check::FootprintTypeMismatch, reference, footprint.layer(), found);
                }
            }
            const Vector2d& scale = footprint.scale;
            if (runs(Check::FootprintScaledWithPads) && (scale.x() != 1.0 || scale.y() != 1.0) && hasPads(footprint)) {
                report(Check::FootprintScaledWithPads, reference, footprint.layer(), found);
            }
        }

        /// Reports text that reads the wrong way for its side: mirrored on a front layer, or not
        /// mirrored on a back one, if it shows and the board has the layer and does not hide it.
        void checkText(const board::Item& shown, const board::ItemReference& reference, std::vector<drc::Violation>& found) const {
            const kicad::Text* text = textOf(shown, reference);
            if (!text || text->hidden.value_or(false)) {
                return;
            }
            std::optional<std::string> layer = soleLayerOf(inputs.board, reference);
            if (reference.cell) {
                if (const std::string& own = tableAt(inputs.board, reference)->cells[*reference.cell].layer(); !own.empty()) {
                    layer = own;
                }
            }
            const auto& defined = inputs.board.layers();
            const auto definition = layer ? std::ranges::find(defined, *layer, &board::LayerDefinition::name) : defined.end();
            if (definition == defined.end() || definition->hidden) {
                return;
            }
            const bool mirrored = text->justification && text->justification->mirror;
            if (mirrored && std::ranges::find(frontLayers, *layer) != frontLayers.end() && runs(Check::MirroredTextOnFrontLayer)) {
                report(Check::MirroredTextOnFrontLayer, reference, layer, found);
            } else if (!mirrored && std::ranges::find(backLayers, *layer) != backLayers.end() && runs(Check::NonmirroredTextOnBackLayer)) {
                report(Check::NonmirroredTextOnBackLayer, reference, layer, found);
            }
        }

        void checkLayer(const auto& item, const board::ItemReference& reference, std::vector<drc::Violation>& found) const {
            const auto layer = kicad::visit([&](const auto& value) { return disabledLayerOf(value, inputs.board, stack); }, item);
            if (layer) {
                report(Check::ItemOnDisabledLayer, reference, layer, found);
            }
        }

        /// Looks at the top-level item `i` and what it holds.
        void check(std::size_t i, std::vector<drc::Violation>& found) const {
            const Board& board = inputs.board;
            const board::Item& item = board.items()[i];
            const board::Item& shown = inputs.shown.of(board.itemIds()[i], item);
            const bool text = runs(Check::MirroredTextOnFrontLayer) || runs(Check::NonmirroredTextOnBackLayer);
            const bool layers = runs(Check::ItemOnDisabledLayer);
            // Each item that can hold text, a table by its cells.
            const auto look = [&](const auto& value, const board::ItemReference& reference) {
                if (layers) {
                    checkLayer(value, reference, found);
                    // A cell is on its own layer, or its table's.
                    if (const auto* table = kicad::getIf<board::TableItem>(&value)) {
                        for (std::size_t k = 0; k < table->cells.size(); ++k) {
                            const std::string& own = table->cells[k].layer();
                            if (const auto layer = own.empty() ? table->layer : std::optional(own);
                                layer && copperName(*layer) && std::ranges::find(stack, *layer) == stack.end()) {
                                report(Check::ItemOnDisabledLayer, {reference.item, reference.child, k}, layer, found);
                            }
                        }
                    }
                }
                if (!text) {
                    return;
                }
                if (const auto* table = kicad::getIf<board::TableItem>(&value)) {
                    for (std::size_t k = 0; k < table->cells.size(); ++k) {
                        checkText(shown, {reference.item, reference.child, k}, found);
                    }
                } else {
                    checkText(shown, reference, found);
                }
            };
            if (const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item)) {
                checkFootprint(i, *footprint, found);
                for (std::size_t c = 0; c < footprint->footprint.items.size(); ++c) {
                    look(footprint->footprint.items[c], {i, c});
                }
            } else {
                look(item, {i, std::nullopt});
            }
        }
    };

    bool StandaloneChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::Footprint:
            case Check::FootprintTypeMismatch:
            case Check::FootprintScaledWithPads:
            case Check::MirroredTextOnFrontLayer:
            case Check::NonmirroredTextOnBackLayer:
            case Check::ItemOnDisabledLayer:
                return true;
            default:
                return false;
        }
    }

    StandaloneChecks::StandaloneChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        data.any = std::ranges::any_of(inputs.rules.checks, [](const auto& entry) { return covers(entry.first); });
    }

    StandaloneChecks::~StandaloneChecks() = default;

    std::size_t StandaloneChecks::total() const noexcept {
        return _data->any ? _data->inputs.board.items().size() : 0;
    }

    bool StandaloneChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        if (!data.any) {
            return true;
        }
        return inBatches(data.inputs, report, data.inputs.board.items().size(), [&](std::size_t i, std::vector<drc::Violation>& found) { data.check(i, found); }, advanced);
    }

}  // namespace kicad::detail
