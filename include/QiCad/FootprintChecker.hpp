// Checking footprints as KiCad's Footprint Checker does, as
// `docs/Footprint Checker.md` describes it: courtyards, the declared mounting
// type, how pads are made, holes and pads too near one another, net ties, and
// silkscreen over openings in the mask.  It looks at the footprint alone, and
// changes nothing: for clearances on a board, see Board::checkDesignRules().
// Lengths are millimetres, in the footprint's own frame.
//
//     const auto footprint = Footprint::read("R_0603.kicad_mod");
//     for (const auto& finding : footprintChecker::check(footprint->content(), environment).findings) {
//         std::println("{}", footprintChecker::describe(finding, footprint->content()));
//     }
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/CheckerRelease.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Json.hpp"

namespace qicad::footprintChecker {

    /// What is wrong, by the category (checkOf()) it is reported under.
    enum class Problem {
        // malformed_courtyard
        OpenCourtyard,       ///< A run of shapes that does not close.
        CrossingCourtyard,   ///< One that crosses itself or another, or is drawn twice.
        // missing_courtyard
        MissingCourtyard,
        // footprint_type_mismatch
        WrongMountingType,   ///< The pads are not of the type the footprint declares.
        // padstack_invalid
        NoSize,
        SeparateCustomShapes,    ///< A custom pad's shapes do not make one.
        ExcessiveTrapezoidDelta,
        NegativeRatio,           ///< A corner radius or chamfer ratio.
        ExcessiveChamfer,
        DrillOnSurfacePad,
        DrillTooSmall,
        NonComponentPadWithoutCopper,
        InnerPadWithMaskOrPaste,  ///< A non-component pad on no outer copper.
        // through_hole_pad_without_hole
        NoHole,
        // padstack
        ExcessiveRadius,
        HoleLeavesNoCopper,
        HoleOutsidePad,
        HoleWithoutOuterCopper,
        ConnectorWithPaste,
        BothOuterCopperLayers,   ///< KiCad 10.
        SeveralCopperLayers,     ///< KiCad 11.
        OnlyInnerCopper,
        WrongSideMask,
        WrongSidePaste,
        PropertyDoesNotFit,      ///< The fabrication property, with the pad's type or hole.
        NegativeClearance,
        MaskMarginTooNegative,
        NoPasteLeft,
        InnerPadWithoutStackup,  ///< A non-component pad's, of a footprint that takes a board's inner layers.
        // holes_co_located
        HolesCoLocated,
        // hole_to_hole
        HoleCentreInHole,
        // shorting_items
        PadsTouch,
        CopperBridgesPads,       ///< In a net tie, between pads it does not tie.
        // footprint
        UnknownNetTiePad,        ///< A net tie names a number no pad has.
        PadInSeveralNetTies,     ///< KiCad 11.
        // silk_over_copper
        SilkscreenOverMaskOpening,
    };

    /// The check a problem is reported under, whose identifier is
    /// `drc::to_string(checkOf(problem))`.
    [[nodiscard]] drc::Check checkOf(Problem problem) noexcept;
    /// What is wrong, as a person reads it: `the hole leaves no copper`.
    [[nodiscard]] std::string_view to_string(Problem problem) noexcept;

    struct Finding {
        Problem problem{};
        Severity severity = Severity::Error;
        Point2d position;
        /// The items at fault, as indices into the footprint's `items`; none for
        /// what is wrong with the footprint as a whole.  Of two pads, the earlier
        /// first; of a bridge, the two pads and then the copper; of silkscreen, the
        /// silkscreen and then what opens the mask.
        std::vector<std::size_t> items;
        /// The layer it is on; for how a pad is made, the padstack's record for that
        /// layer, when it has more than one.
        std::optional<std::string> layer;
        /// UnknownNetTiePad and PadInSeveralNetTies: the pad number.
        std::string number;

        [[nodiscard]] drc::Check check() const noexcept { return checkOf(problem); }

        friend bool operator==(const Finding&, const Finding&) = default;
    };

    struct Options {
        CheckerRelease release = CheckerRelease::KiCad10;
        /// Whether the footprint is a board's copy rather than a library's, which
        /// makes a missing courtyard a warning.
        bool onBoard = false;
        /// Severities to use in place of defaultSeverity()'s, as a KiCad 11 tab may
        /// have.  What is found at Severity::Ignore is still reported, as that.
        std::map<drc::Check, Severity> severities;
        /// The mask's expansion set in the board's settings, in millimetres, for
        /// pads and exposed copper with none of their own.  KiCad 11's alone looks
        /// at it.
        double maskExpansion = 0.0;

        friend bool operator==(const Options&, const Options&) = default;
    };

    /// The severity KiCad 10's Footprint Editor gives `check`, which is KiCad 11's
    /// as it is reset.
    [[nodiscard]] Severity defaultSeverity(drc::Check check, bool onBoard = false) noexcept;

    struct Report {
        /// Courtyards, mounting type, each pad, pairs of pads, net ties and then
        /// silkscreen.
        std::vector<Finding> findings;
        /// What could not be checked, and why: text in a font that is not found.
        std::vector<Error> warnings;

        friend bool operator==(const Report&, const Report&) = default;
    };

    /// Checks `footprint`, a library's or a board's copy, unplaced and unscaled.
    /// `environment` gives the fonts for text on copper, silkscreen and mask.
    ///
    /// A copper layer is one the footprint's `stackup` lists or an item names,
    /// F.Cu and B.Cu always, and without a `stackup` In1.Cu, which stands for every
    /// inner layer.  Shapes are exact, where KiCad makes lines of curves.
    ///
    /// Shapes that only touch are in contact if both have straight edges alone (or
    /// one is the outline of copper between pads, and a pad of straight edges meets
    /// a straight edge of it), and not if either is round anywhere, even where they
    /// meet along a straight side.  A nanometre of overlap is always contact.
    ///
    /// A copper zone is its stored fill, and nothing if it has none.  Non-component
    /// pads, which KiCad 10 does not have, are checked as KiCad 11 does whichever
    /// release is asked for.
    ///
    /// Where the specification is silent, or this differs from it on purpose, this
    /// library's own conventions are:
    ///  * Custom rules' mask expansions are not looked at.
    ///  * KiCad 10's bridge check can take a pad to be on a layer it has no copper
    ///    on, reporting a bridge that is not there.  This does not.
    [[nodiscard]] Report check(const board::FootprintContent& footprint, const Environment& environment, const Options& options = {});

    /// The pad numbers of a net-tie group, as the checker reads one: separated by
    /// commas, space round each left out, a backslash quoting what follows it.
    [[nodiscard]] std::vector<std::string> netTiePads(std::string_view group);

    /// What `finding` says of `footprint`, the one checked, for a person, in this
    /// library's own words: `pad 1 and pad 2 touch`.
    [[nodiscard]] std::string describe(const Finding& finding, const board::FootprintContent& footprint);

    /// `{"findings": [{"check": ID, "severity": SEVERITY, "message": TEXT, "x": X, "y": Y,
    ///  "layer": LAYER?, "items": [{"index": N, "description": TEXT, "uuid": UUID?}]}], "warnings": [TEXT]}`
    [[nodiscard]] Json encode(const Report& report, const board::FootprintContent& footprint);

}  // namespace qicad::footprintChecker
