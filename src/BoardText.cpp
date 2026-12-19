/// @file
/// A board's text as it is drawn, expanded only where something it read has changed.
#include "Detail/BoardText.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/DrillTotals.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::detail {

    namespace {

        thread_local TextInputs* recording = nullptr;

        /// Fewer items than this are not worth waking other threads for.
        constexpr std::size_t worthSharing = 64;

        [[nodiscard]] bool mayShowVariables(const std::string& text) { return text.find("${") != std::string::npos || text.find("@{") != std::string::npos; }

        /// Calls `visit` with each text `part` holds, and what makes its local
        /// values: the layer it is drawn on, and a table cell's place.  `part` is
        /// a board item or a footprint's child, on `footprintLayer` if it names none.
        template <class T, class F>
        void forEachText(T& part, const std::string& footprintLayer, F&& visit) {
            using V = std::remove_const_t<T>;
            if constexpr (std::is_same_v<V, board::FootprintText> || std::is_same_v<V, board::FootprintProperty>) {
                visit(part.attributes.text.text, [&] { return StringMap{{"LAYER", part.attributes.layer.value_or(footprintLayer)}}; });
            } else if constexpr (std::is_same_v<V, board::TextItem> || std::is_same_v<V, board::TextBoxItem>) {
                visit(part.text.text, [&] { return StringMap{{"LAYER", part.layer()}}; });
            } else if constexpr (std::is_same_v<V, board::BarcodeItem>) {
                if (part.text) {
                    visit(*part.text, [&] { return StringMap{{"LAYER", part.layer()}}; });
                }
            } else if constexpr (std::is_same_v<V, board::DimensionItem>) {
                const auto local = [&] { return StringMap{{"LAYER", part.layer}}; };
                if (part.text) {
                    visit(part.text->text.text, local);
                }
                // What a dimension draws is made from these, not its text.
                if (part.format) {
                    for (auto* member : {&part.format->prefix, &part.format->suffix, &part.format->overrideValue}) {
                        if (*member) {
                            visit(**member, local);
                        }
                    }
                }
            } else if constexpr (std::is_base_of_v<board::TableItem, V>) {
                // Each cell's `ROW` and `COL` count from 1, in row-major order; its
                // `ADDR` is a letter for its column, from A, again from A after Z,
                // and its row.
                const std::size_t across = static_cast<std::size_t>(std::max<std::int64_t>(part.columnCount.value_or(1), 1));
                for (std::size_t i = 0; i < part.cells.size(); ++i) {
                    visit(part.cells[i].text.text, [&part, i, across] {
                        const std::string row = std::to_string(i / across + 1);
                        return StringMap{{"ROW", row},
                                         {"COL", std::to_string(i % across + 1)},
                                         {"ADDR", std::string(1, static_cast<char>('A' + i % across % 26)) + row},
                                         {"LAYER", part.layer.value_or(std::string{})}};
                    });
                }
            }
        }

        /// Whether any text of `item` may show variables.
        [[nodiscard]] bool showsVariables(const board::Item& item) {
            bool found = false;
            const auto look = [&](const auto& text, const auto& /*local*/) { found = found || mayShowVariables(text); };
            qicad::visit(
                [&](const auto& value) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                        for (const auto& child : value.footprint.items) {
                            qicad::visit([&](const auto& held) { forEachText(held, value.layer(), look); }, child);
                        }
                    } else {
                        forEachText(value, std::string{}, look);
                    }
                },
                item);
            return found;
        }

        /// `stored`, one of `board`'s items, with its text expanded, noting what that read.
        [[nodiscard]] std::shared_ptr<const ShownItem> expanded(const board::Item& stored, const Board& board, const Environment& environment) {
            auto made = std::make_shared<ShownItem>(ShownItem{stored, {}});
            const RecordingTextInputs noting(made->inputs);
            qicad::visit(
                [&](auto& value) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                        // What the footprint supplies is worked out once, from the
                        // footprint as stored, for all its text.
                        std::shared_ptr<const FootprintValues> values;
                        const auto expand = [&](auto& text, const auto& local) {
                            if (mayShowVariables(text)) {
                                if (!values) {
                                    values = std::make_shared<const FootprintValues>(footprintValues(qicad::get<board::FootprintInstanceItem>(stored), board, environment));
                                }
                                text = board.expandTextVariables(text, inFootprintScope(environment, values, local()));
                            }
                        };
                        for (auto& child : value.footprint.items) {
                            qicad::visit([&](auto& held) { forEachText(held, value.layer(), expand); }, child);
                        }
                    } else {
                        forEachText(value, std::string{}, [&](auto& text, const auto& local) {
                            if (mayShowVariables(text)) {
                                Environment scope = environment;
                                scope.textVariables.insert(scope.textVariables.begin(), local());
                                text = board.expandTextVariables(text, scope);
                            }
                        });
                    }
                },
                made->item);
            return made;
        }

        [[nodiscard]] std::string lowered(std::string text) {
            std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return text;
        }

        /// Each item's position on `board`, by its identifier.
        [[nodiscard]] std::vector<std::uint32_t> positionsOn(const Board& board) {
            constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
            std::uint64_t highest = 0;
            for (const ItemId id : board.itemIds()) {
                highest = std::max(highest, id.value);
            }
            std::vector<std::uint32_t> out(highest + 1, none);
            for (std::size_t i = 0; i < board.itemIds().size(); ++i) {
                out[board.itemIds()[i].value] = static_cast<std::uint32_t>(i);
            }
            return out;
        }

        /// What differs between two revisions of a board, as text can read it.
        struct TextChanges {
            /// The UUIDs of the items changed, and the references of the
            /// footprints among them, as they were and as they are, lowered.
            std::set<std::string> targets;
            bool anyItem = false;
            bool anyFootprint = false;
            bool unrecognized = false;
            bool titleBlock = false;
            bool properties = false;
            /// Worked out only if something asks, as it looks at every item.
            std::optional<bool> drills;

            void note(const board::Item& item) {
                anyItem = true;
                if (const Uuid* uuid = uuidOf(item)) {
                    targets.insert(lowered(uuid->str()));
                }
                unrecognized = unrecognized || qicad::holdsAlternative<Unrecognized>(item);
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    anyFootprint = true;
                    for (const auto& child : footprint->footprint.items) {
                        const auto* field = qicad::getIf<board::FootprintProperty>(&child);
                        if (field && field->name == "Reference") {
                            targets.insert(lowered(field->attributes.text.text));
                        }
                    }
                }
            }

            /// Whether what `inputs` lists could read differently now.
            [[nodiscard]] bool reach(const TextInputs& inputs, const Board& before, const Board& now) {
                if (inputs.changesByItself || (inputs.titleBlock && titleBlock) || (inputs.properties && properties) || (inputs.variants && unrecognized) ||
                    (inputs.componentClasses && anyFootprint)) {
                    return true;
                }
                if (inputs.drills) {
                    if (!drills) {
                        const DrillTotals was = drillTotals(before.content());
                        const DrillTotals is = drillTotals(now.content());
                        drills = was.operations != is.operations || was.sites != is.sites || was.groups != is.groups;
                    }
                    if (*drills) {
                        return true;
                    }
                }
                return std::ranges::any_of(inputs.crossReferences, [&](const std::string& target) { return targets.contains(target); });
            }
        };

    }  // namespace

    RecordingTextInputs::RecordingTextInputs(TextInputs& into) noexcept : _previous(recording) { recording = &into; }

    RecordingTextInputs::~RecordingTextInputs() { recording = _previous; }

    TextInputs* RecordingTextInputs::current() noexcept { return recording; }

    ShownText shownText(const Board& board, const Environment& environment, const ShownText* previous, std::shared_ptr<const Board> keeping) {
        ShownText out;
        out.board = std::move(keeping);
        const std::vector<ItemId>& ids = board.itemIds();
        const std::vector<board::Item>& items = board.items();
        // The positions to expand.
        std::vector<std::size_t> expanding;
        if (previous != nullptr && previous->board != nullptr) {
            const Board& before = *previous->board;
            const std::uint64_t revision = BoardAccess::revision(before);
            const std::vector<std::uint64_t>& changes = BoardAccess::itemChanges(board);
            const std::vector<std::uint32_t> positions = positionsOn(board);
            const std::vector<std::uint32_t> positionsBefore = positionsOn(before);
            constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
            const auto positionIn = [&](const std::vector<std::uint32_t>& table, ItemId id) { return id.value < table.size() ? table[id.value] : none; };

            TextChanges changed;
            changed.titleBlock = before.titleBlock() != board.titleBlock();
            changed.properties = before.properties() != board.properties();
            for (std::size_t i = 0; i < before.itemIds().size(); ++i) {
                if (positionIn(positions, before.itemIds()[i]) == none) {
                    changed.note(before.items()[i]);
                }
            }
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (changes[i] > revision) {
                    changed.note(items[i]);
                    if (const std::uint32_t was = positionIn(positionsBefore, ids[i]); was != none) {
                        changed.note(before.items()[was]);
                    }
                }
            }
            // Setup can change what counts towards the drill totals.
            if (before.setup() != board.setup()) {
                changed.anyItem = true;
            }
            for (const auto& [id, held] : previous->items) {
                const std::uint32_t position = positionIn(positions, id);
                if (position == none || changes[position] > revision) {
                    continue;  // Gone, or looked at below.
                }
                out.items.emplace(id, held);
                if (changed.reach(held->inputs, before, board)) {
                    expanding.push_back(position);
                }
            }
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (changes[i] > revision && showsVariables(items[i])) {
                    expanding.push_back(i);
                }
            }
        } else {
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (showsVariables(items[i])) {
                    expanding.push_back(i);
                }
            }
        }

        std::vector<std::shared_ptr<const ShownItem>> made(expanding.size());
        const auto work = [&](std::size_t k) { made[k] = expanded(items[expanding[k]], board, environment); };
        if (expanding.size() < worthSharing) {
            for (std::size_t k = 0; k < expanding.size(); ++k) {
                work(k);
            }
        } else {
            threadPool().forEach(expanding.size(), work);
        }
        for (std::size_t k = 0; k < expanding.size(); ++k) {
            const ItemId id = ids[expanding[k]];
            out.expanded.insert(id);
            const auto was = previous != nullptr ? previous->held(id) : nullptr;
            out.items.insert_or_assign(id, was && was->item == made[k]->item && was->inputs == made[k]->inputs ? was : made[k]);
        }
        return out;
    }

    Result<ShownText> JobTraits<board::JobKind::TextSubstitution>::run(const JobRun<ShownText>& job, const BoardSnapshot& snapshot) {
        // Text expanded under other inputs may read otherwise.
        const ShownText* previous = job.previous && job.previousTag && job.previousTag->inputs == job.tag.inputs ? job.previous : nullptr;
        return shownText(*snapshot.board, snapshot.inputs->environment, previous, snapshot.board);
    }

}  // namespace qicad::detail
