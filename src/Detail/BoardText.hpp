/// @file
/// Internal: a board's text as it is drawn, its variables expanded.  Expanded text
/// is derived from the board, so jobs hold it apart from the items, and expand
/// only what an edit could have changed: a text is expanded again when its own
/// item changes, or when something it was seen to read does.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"

namespace qicad::detail {

    /// What expanding a text read of the board, beyond its own item.  The
    /// environment and project are not listed: new ones expand everything.
    struct TextInputs {
        /// The targets of `${TARGET:MEMBER}` it looked up, lowered: found or not.
        std::set<std::string> crossReferences;
        bool titleBlock = false;
        /// The board's legacy properties.
        bool properties = false;
        /// The board's drill totals (`${DRILL_SITES}` and so on).
        bool drills = false;
        /// The descriptions of the board's variants.
        bool variants = false;
        /// A footprint's component classes, which may come from every footprint's sheet.
        bool componentClasses = false;
        /// The clock or the repository, which change with no edit to the board.
        bool changesByItself = false;

        friend bool operator==(const TextInputs&, const TextInputs&) = default;
    };

    /// While one exists on a thread, expanding text there notes what it reads.
    class RecordingTextInputs {
    public:
        /// Notes in `into` what this thread reads from now on.
        explicit RecordingTextInputs(TextInputs& into) noexcept;
        RecordingTextInputs(const RecordingTextInputs&) = delete;
        RecordingTextInputs& operator=(const RecordingTextInputs&) = delete;
        ~RecordingTextInputs();

        /// Where this thread is noting what it reads, if it is.
        [[nodiscard]] static TextInputs* current() noexcept;

    private:
        TextInputs* _previous;
    };

    /// An item whose text shows variables, that text expanded as it is drawn.
    struct ShownItem {
        board::Item item;
        TextInputs inputs;
    };

    /// The items of a board whose text shows variables, as they are drawn.  An item
    /// expanded to what it was before keeps its ShownItem, so that an item's
    /// shown text has changed exactly when its pointer has.
    struct ShownText {
        std::map<ItemId, std::shared_ptr<const ShownItem>> items;
        /// The board it was made from, for a later run to compare with; null for
        /// one made to be used at once.
        std::shared_ptr<const Board> board;
        /// The items this run actually expanded.
        std::set<ItemId> expanded;

        /// What is held for the item `id`; null for nothing.
        [[nodiscard]] std::shared_ptr<const ShownItem> held(ItemId id) const {
            const auto found = items.find(id);
            return found == items.end() ? nullptr : found->second;
        }

        /// The item with identifier `id` as it is drawn, `stored` being as it is held.
        [[nodiscard]] const board::Item& of(ItemId id, const board::Item& stored) const {
            const auto found = items.find(id);
            return found == items.end() ? stored : found->second->item;
        }
    };

    /// The shown text of `board` under `environment`, expanding only what could
    /// have changed since `previous`, if that was made from this board or a copy
    /// under the same environment and project, and has one to compare with.
    /// `keeping` is what the result's `board` is to be.
    [[nodiscard]] ShownText shownText(const Board& board, const Environment& environment, const ShownText* previous, std::shared_ptr<const Board> keeping);

}  // namespace qicad::detail
