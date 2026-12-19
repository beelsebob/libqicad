/// @file
/// Checking library symbols as KiCad's Symbol Checker does, as
/// `docs/Symbol Checker.md` describes it: suspect references, pins with one
/// number, power symbols that are not one power pin, hidden power inputs, pins
/// off the grid and shapes with no size.  It looks at the symbol alone, and
/// changes nothing.  Lengths are millimetres, and y is positive upwards, as in a
/// symbol library.
///
///     const Symbol* symbol = library.find("LM358");
///     for (const auto& finding : symbolChecker::check(*symbol).findings) {
///         std::println("{}", symbolChecker::describe(finding));
///     }
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/CheckerRelease.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::symbolChecker {

    /// What is checked of a symbol.
    enum class Check {
        EmptyReference,     ///< The reference is empty.
        NumberedReference,  ///< The reference ends in a digit or `?`.
        DuplicatePin,       ///< Two pins have a number in common.
        PowerUnits,         ///< A power symbol has other than one unit.
        PowerPins,          ///< A power symbol has other than one pin.
        PowerPinType,       ///< A power symbol's first pin is no power input or output.
        HiddenPowerPin,     ///< A power symbol's first pin is a power input hidden with no need.
        HiddenPowerInput,   ///< A hidden power input, whose name names the net it is on.
        PinOffGrid,         ///< A pin off the connection grid.
        EmptyRectangle,     ///< A rectangle's corners are one point.
        EmptyCircle,        ///< A circle with a radius of nothing.
        EmptyEllipse,       ///< An ellipse or elliptical arc with a radius of nothing (KiCad 11).
        EmptyEllipseArc,    ///< An elliptical arc that ends at the angle it starts at (KiCad 11).
    };

    /// Every check, in the order of Check.
    [[nodiscard]] std::span<const Check> allChecks() noexcept;
    /// An identifier of this library's own, as the checks have none in KiCad:
    /// `empty_reference`, and so on.
    [[nodiscard]] std::string_view to_string(Check check) noexcept;

    /// How much a finding matters.  KiCad lists both alike, and neither is an
    /// error.
    enum class Level {
        Warning,      ///< Every other check.
        Information,  ///< HiddenPowerPin and HiddenPowerInput.
    };

    /// The level's name: `warning` or `information`.
    [[nodiscard]] std::string_view to_string(Level level) noexcept;
    /// How much what `check` finds matters.
    [[nodiscard]] Level level(Check check) noexcept;

    /// A pin or shape a finding is about.
    struct Subject {
        std::size_t body = 0;    ///< Its body's index among the items of the symbol checked.
        std::size_t item = 0;    ///< Its index among the body's items.
        std::int64_t unit = 0;   ///< 0 for one shared by every unit.
        std::int64_t style = 0;  ///< Its body style, 0 for one shared by them all.
        /// A pin's connection point, a rectangle's start or a centre.
        Point2d position;
        std::string number;  ///< A pin's number, as its file spells it.
        std::string name;    ///< A pin's name; empty for a placeholder (`~`) too.
        /// The unit as people know it, its own name or `A`, `B` and so on: empty
        /// for one shared by every unit, or when the symbol has only one.
        std::string unitName;
        /// Whether the symbol has more than one body style.
        bool styled = false;

        friend bool operator==(const Subject&, const Subject&) = default;
    };

    /// Something wrong with a symbol.
    struct Finding {
        Check check{};  ///< The check that found it.
        /// The pins at fault, two for DuplicatePin, or the shape; none for what is
        /// wrong with the symbol as a whole.
        std::vector<Subject> subjects;
        /// DuplicatePin: the number they share, one of those a stacked pin stands
        /// for.  EmptyReference and NumberedReference: the reference.
        std::string text;
        /// PowerUnits and PowerPins: how many there are.
        std::size_t count = 0;

        /// How much it matters.
        [[nodiscard]] Level level() const noexcept { return symbolChecker::level(check); }

        friend bool operator==(const Finding&, const Finding&) = default;
    };

    /// How a symbol is checked.
    struct Options {
        CheckerRelease release = CheckerRelease::KiCad10;  ///< The release of KiCad whose checks are made.
        /// The editor's horizontal grid spacing.  No file holds it: this is 50 mil.
        /// Pins must be on multiples of it, or of 25 mil if that is more, on both
        /// axes.
        double gridSpacing = 1.27;

        friend bool operator==(const Options&, const Options&) = default;
    };

    /// What a check of a symbol found.
    struct Report {
        /// In KiCad's order: the reference, duplicate pins, the power symbol, each
        /// pin, and the shapes.
        std::vector<Finding> findings;
        /// What could not be checked, and why.
        std::vector<Error> warnings;

        friend bool operator==(const Report&, const Report&) = default;
    };

    /// Checks `symbol`, every unit, body style and hidden pin of it.  One that
    /// extends another has none of its parent's pins: check it by name, below.
    ///
    /// Where the specification is silent, this library's own conventions are:
    ///  * Duplicate pins are listed by the number they share, as text, and single
    ///    pins by number, body style and then unit.  Those level are in file order.
    ///  * A pin number standing for over a million is compared as it is written,
    ///    with a warning.
    ///  * A power symbol with no pins has that reported as KiCad 11 does, though
    ///    KiCad 10 may not finish checking one.
    [[nodiscard]] Report check(const Symbol& symbol, const Options& options = {});

    /// Checks the symbol named `name` of a library whose symbols `find` gives by
    /// name, with the pins it inherits but its own reference alone (see
    /// flattenedSymbol(), which also gives the symbol the findings' indices are
    /// into, and its errors).  Inherited shapes
    /// are left to the check of the symbol that draws them.
    [[nodiscard]] Result<Report> check(std::string_view name, const std::function<const Symbol*(std::string_view)>& find, const Options& options = {});

    /// The numbers a pin numbered `number` stands for, in order: those of a
    /// stacked pin's list (`[1,4-6]`), else `number` alone, as for one not well
    /// formed.  `number` is as a file spells it.  KiCad 11 takes a backslash in a
    /// list to quote what follows, whatever the file's version, so `[A\,B,7]` is
    /// `A,B` and `7`; KiCad 10 has no quoting, and takes it as `A\`, `B` and `7`.
    /// Spaces become underscores, as KiCad loads them.  None for over a million.
    [[nodiscard]] std::optional<std::vector<std::string>> pinNumbers(std::string_view number, CheckerRelease release);

    /// What `finding` says, for a person, in this library's own words, positions
    /// in millimetres.
    [[nodiscard]] std::string describe(const Finding& finding);

    /// `report` as JSON:
    ///
    ///     {"findings": [{"check": ID, "level": LEVEL, "message": TEXT, "number": NUMBER?,
    ///                    "items": [{"unit": N, "style": N, "x": X, "y": Y, "number": NUMBER?, "name": NAME?}]}],
    ///      "warnings": [TEXT]}
    [[nodiscard]] Json encode(const Report& report);

}  // namespace qicad::symbolChecker
