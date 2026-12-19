/// @file
/// Updating a schematic from its board (back annotation): what
/// Schematic::updateFromBoard() is asked to do, and what it reports.
/// `docs/Schematic and Board Synchronization.md` describes the operation.
/// The conventions of Schematic.hpp apply.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/SchematicUpdate.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"

namespace qicad::schematic {

    /// The choices of an update from the board, by default those KiCad's
    /// dialog starts with.
    struct BoardUpdateOptions {
        /// Match symbols to footprints by reference, rather than by the path
        /// the footprint stores; references are then not updated, and the
        /// board is relinked (see Schematic::updateFromBoard()).
        bool relinkByReference = false;
        /// Give each use of a symbol its footprint's reference.
        bool references = true;
        /// Set each symbol's Value to its footprint's.
        bool values = true;
        /// Set each symbol's Footprint field to its footprint's library ID.
        bool footprints = true;
        /// Set each symbol's DNP, Exclude from BOM and Exclude from Position
        /// Files to its footprint's.
        bool attributes = true;
        /// Set each symbol's other fields to its footprint's by name, adding
        /// those it lacks and removing those the footprint lacks.
        bool otherFields = true;
        /// Change the schematic's nets to the names the footprints' pads have.
        bool netNames = true;
        /// With netNames: where swapping units of one component explains the
        /// change, swap them rather than editing labels.
        bool preferUnitSwaps = true;
        /// With netNames: where swapping two pins of one symbol explains the
        /// change, swap them rather than editing labels, if
        /// allowUnconstrainedPinSwaps.
        bool preferPinSwaps = true;
        /// Whether pins may be swapped at all: KiCad's per-user
        /// `input.allow_unconstrained_pin_swaps` (in `eeschema.json`), off by
        /// default.
        bool allowUnconstrainedPinSwaps = false;
        /// Work out and report the changes, changing nothing: the preview.
        bool dryRun = false;

        friend bool operator==(const BoardUpdateOptions&, const BoardUpdateOptions&) = default;
    };

    /// What an update from the board does to an item.
    enum class BoardUpdateAction {
        /// A field or attribute changed.
        Change,
        /// A field added.
        AddField,
        /// A field removed.
        RemoveField,
        /// A label renamed, or a sheet pin, to change a net's name.
        RenameNet,
        /// A local label added at a pin, to name its net.
        AddLabel,
        /// A use's unit changed, swapping units of one component.
        SwapUnit,
        /// Two pins of a symbol's cached definition swapped places.
        SwapPins,
    };

    /// One change of an update from the board.
    struct BoardUpdateChange {
        BoardUpdateAction action = BoardUpdateAction::Change;  ///< What was done.
        /// The file of the document holding the item; none for the schematic
        /// itself.
        std::optional<std::filesystem::path> file;
        /// The item's type, as `@type` names it (`SymbolInstance`, `Text` for
        /// a label, `Sheet`).
        std::string type;
        /// The item's UUID, if it has one.
        std::optional<Uuid> uuid;
        /// The use it is told by: its instance path, and its path as people
        /// read it.
        std::string sheetPath;
        std::string sheetName;  ///< The path, as people read it, of the use it is told by.
        /// What the item is called: a symbol's reference on that use before
        /// the change, a label's text, a sheet's name.
        std::string name;
        /// A field's name, or an attribute's with its `@` (`@doNotPopulate`,
        /// `@excludeFromBoM`, `@unit`, `@text`, `@pinMap`, or a sheet pin's
        /// `pin NAME`).
        std::string field;
        /// As text; none for a field the item had not, or has no more.
        std::optional<std::string> before;
        std::optional<std::string> after;  ///< What it is after the change, as `before`.

        friend bool operator==(const BoardUpdateChange&, const BoardUpdateChange&) = default;
    };

    /// What Schematic::updateFromBoard() did, or with
    /// BoardUpdateOptions::dryRun would do.
    struct BoardUpdateReport {
        /// Symbol by symbol, in the order of the footprints matched, each
        /// symbol's in the order of the options; then the nets' changes.
        std::vector<BoardUpdateChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        /// What the board was relinked with (BoardUpdateOptions::relinkByReference).
        std::optional<board::SchematicUpdateReport> board;
        /// What could not be done: a footprint matching no symbol, or two
        /// matching one; a field whose text holds text variables; a net a
        /// power symbol names; ...
        std::vector<UpdateWarning> warnings;
        /// Whether the schematic was changed.
        bool applied = false;
    };

}  // namespace qicad::schematic
