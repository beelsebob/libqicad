/// @file
/// Updating a board from its schematic (forward annotation): what
/// Board::updateFromSchematic() and Board::updateFromNetlist() are asked to
/// do, and what they report.  `docs/Schematic and Board Synchronization.md`
/// describes the operation.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad {

    /// What an update between schematic and board could not do, or needs a
    /// look, and the component it is about, if any.
    struct UpdateWarning {
        ErrorCode code{};     ///< What kind of problem it is.
        std::string message;  ///< What is wrong, for a person to read.
        /// The reference of the component it is about; empty when it is
        /// about none (a net, a group).
        std::string reference;
        /// Where the footprint with that reference is on the board after the
        /// update (before it, for a dry run), in board coordinates; none when
        /// no footprint, or more than one, has it.
        std::optional<Point2d> position;

        friend bool operator==(const UpdateWarning&, const UpdateWarning&) = default;
    };

}  // namespace qicad

namespace qicad::board {

    /// The choices of an update from the schematic.  The defaults are our own.
    struct SchematicUpdateOptions {
        /// Match footprints to components by reference, rather than by the
        /// schematic path they store, and give each matched footprint its
        /// component's path.  A reference two components share, or two
        /// footprints, matches nothing.
        bool relinkByReference = false;
        /// Replace a footprint whose library ID differs from the one its
        /// component is assigned with that from the libraries, keeping its
        /// placement and board identity; and delete a component's stale
        /// variant alternatives.  Without it the footprint is kept as it is.
        bool replaceFootprints = true;
        /// Delete footprints no component matches, unless `board_only`.
        /// Without it they are kept, their stored path cleared.
        bool deleteUnusedFootprints = false;
        /// Replace and delete locked footprints too; without it a locked
        /// footprint that would be is kept, with a warning.
        bool overrideLocks = false;
        /// Make each schematic group of symbols a board group of their
        /// footprints, by name.
        bool groupFootprints = false;
        /// Set footprints' fields to their components' (but `Footprint`), by
        /// name, adding those they lack.
        bool updateFields = true;
        /// Remove footprints' user fields their components lack (never
        /// `Reference`, `Value`, `Datasheet`, `Description` or a private
        /// `ki_` field).
        bool removeExtraFields = false;
        /// Work out and report the changes, changing nothing: the preview.
        bool dryRun = false;

        friend bool operator==(const SchematicUpdateOptions&, const SchematicUpdateOptions&) = default;
    };

    /// What an update does to an item.
    enum class SchematicUpdateAction {
        /// A footprint added for a component that had none: it is at the
        /// board's origin, on the front, to be placed.
        Add,
        /// A footprint's content replaced from the libraries.
        Replace,
        /// A footprint deleted.
        Delete,
        /// A footprint no component matches kept, its stored path cleared.
        Unlink,
        /// A field or attribute of an item changed.
        Change,
    };

    /// One change of an update from the schematic.
    struct SchematicUpdateChange {
        SchematicUpdateAction action = SchematicUpdateAction::Change;  ///< What was done.
        /// The item's type, as `@type` names it (`FootprintInstance`,
        /// `Segment`, `Via`, `Zone`, `Group`), or `Variants` for the board's
        /// list of variants.
        std::string type;
        /// The item's UUID, if it has one.
        std::optional<Uuid> uuid;
        /// What it is called: a footprint's reference (its component's, but
        /// for Delete and Unlink), a track's, via's or zone's net, a group's
        /// name.
        std::string name;
        /// For Change: a field's name, an attribute's with its `@`
        /// (`@footprint`, `@path`, `@doNotPopulate`, `@net`, ...), or a
        /// pad's net, pin function or pin type as `pad NUMBER @net`,
        /// `pad NUMBER @pinFunction`, `pad NUMBER @pinType`.
        std::string field;
        /// As text; none for a field or value the item had not, or has no
        /// more.  For Replace, the library IDs.
        std::optional<std::string> before;
        std::optional<std::string> after;  ///< What it is after the change, as `before`.

        friend bool operator==(const SchematicUpdateChange&, const SchematicUpdateChange&) = default;
    };

    /// What an update from the schematic did, or with
    /// SchematicUpdateOptions::dryRun would do.
    struct SchematicUpdateReport {
        /// Footprint by footprint in board order, those added last; then
        /// tracks, vias and zones whose nets follow; then groups and the
        /// list of variants.
        std::vector<SchematicUpdateChange> changes;
        /// The UUIDs of the footprints added, to be placed.
        std::vector<Uuid> added;
        /// What could not be done, or needs a look: a component with no
        /// footprint assigned, or one the libraries lack; a locked footprint
        /// left as it is; copper whose net cannot be decided; ...
        std::vector<UpdateWarning> warnings;
        /// Whether the board was changed (false for a dry run, and when
        /// nothing differs).
        bool applied = false;
    };

}  // namespace qicad::board
