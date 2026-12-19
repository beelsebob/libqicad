/// @file
/// The footprint assigner of `qicad assignFootprints`: a full-screen list of
/// the components of a schematic, gathered into rows of those alike (of one
/// symbol and footprint, with the same fields), each row saying what tells it
/// from the others of its symbol, in order of those (see componentKinds()).
/// A row's footprint is shown at the right of its references (or that it has
/// several), the row on green; the lines describing the row chosen are
/// highlighted.  Rows can be grouped together and their components split off
/// into rows of their own, so that each row is given one footprint.
/// It reads keys from a KeySource and draws on a Screen (Terminal.hpp), so that
/// it can be driven by a script as well as by the terminal.
///
/// Rows are in sections by the letters their first references start with
/// (Capacitors for C, Capacitor networks for CN, Resistors for R: IEEE
/// 315-1975's class designation letters, and others in common use), each under a
/// header saying how many components it has, and how many have footprints (on
/// green when all do).  The sections are folded at first.
///
/// Keys:
///  * Up, Down, PageUp, PageDown, Home, End choose a section's header or a row
///    of an unfolded section.  Right unfolds a section, or goes into one
///    unfolded; Left goes from a row up to its header, or folds it.  Return on
///    a header shows that section alone, unfolded, until Esc.
///  * Return opens the footprint picker for the row: the libraries in a column
///    on the left, `All` first then by name, and the footprints of the one
///    chosen on the right (all of them, by library ID, for `All`).  Up, Down,
///    PageUp, PageDown, Home and End choose in the column in use; Right, Return
///    or Tab go from the libraries to the footprints, Left or Tab back.  Typing
///    finds a name in the column in use (nearestName(); in `All`, with or
///    without its library), what is typed starting afresh after a second
///    without typing; Backspace takes a character back and Esc stops finding.  Return
///    on a footprint gives it to the row's components (written by `w`), and Esc
///    goes back without.  It opens in the libraries' column: at the row's
///    footprint if it has one, else on the first of likelyLibraries() there is.
///  * Space on a row starts marking rows: the row is marked `*`, Space marks
///    and unmarks others, Return opens the picker for all of them (Esc there
///    goes back to the marks), `g` joins those marked into one row, where the
///    first of them was, and Esc leaves them unmarked.
///  * `s` splits the row: Left and Right choose among its references, Space
///    marks them, `c` takes those marked (or that chosen) into a new row below
///    it, and `m` moves them into another row, chosen with Up and Down and
///    Return (Esc does not).  Esc or `s` ends it.
///  * `w` saves the footprints given since last saved (FootprintSource::save);
///    a row with any not saved has `*` after its footprint.
///  * `:` writes a command in a bar at the bottom, as vi does; Return runs it,
///    Esc (or Backspace on nothing) leaves it.  `set smallestPackage SIZE`
///    (`0402`, `1005Metric`; `none`) gives no default footprint smaller.  `w`
///    saves, `q` quits if nothing is unsaved, `q!` quits without saving, and
///    `wq` saves and quits (staying if the save fails).
///  * `q`, Esc or Ctrl-C quits, asking first whether to save any not saved.
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Terminal.hpp"

namespace qicad::tool {

    /// A field's name and value.
    using FieldValue = std::pair<std::string, std::string>;

    /// A component, as the assigner sees it.
    struct AssignableComponent {
        std::string reference;
        /// The library ID of its symbol, `LIBRARY:NAME`.
        std::string symbol;
        /// The fields that tell components apart, in its order: Value, then the
        /// fields of its own (not Reference, Footprint, Datasheet or
        /// Description).
        std::vector<FieldValue> fields;
        /// The footprint it has, if any.
        std::string footprint;

        friend bool operator==(const AssignableComponent&, const AssignableComponent&) = default;
    };

    /// Components alike: of one symbol and footprint, with the same fields, a
    /// field without a value being the same as none.
    struct ComponentKind {
        std::string symbol;
        /// Those with values: its quantity field, then Value, then the others in
        /// the order of the first component of the kind.
        std::vector<FieldValue> fields;
        /// The field holding the quantity the kind is chosen by, as its
        /// reference tells (modification::quantityField(): `Capacitance` for a
        /// capacitor), spelled as its fields spell it; empty for none.
        std::string primary;
        /// What tells this kind from the others of its symbol (none when it
        /// is the only one), in the order of `fields`.
        ///
        /// Our convention: the fields whose values differ among the kinds of
        /// the symbol, those with values here; less any value more than half
        /// of those kinds share (a `Value` of `C` on most capacitors), unless
        /// that leaves nothing, or two kinds shown alike.
        std::vector<FieldValue> shown;
        /// The footprint its components have; empty for none.
        std::string footprint;

        friend bool operator==(const ComponentKind&, const ComponentKind&) = default;
    };

    /// The kinds of `components`, in order, and which each component is of, by
    /// index.  Those without a footprint come first.  They are ordered by their
    /// symbols, then by their quantity fields, then their Values, then their
    /// other fields, field by field, then their footprints;
    /// numbers in SI or RKM notation by their size (as
    /// modification::parseQuantity() reads them) before text, in the order of
    /// referenceLess(), and no value last.
    ///
    /// Our convention: for ordering only, a Value of quantities separated by
    /// commas is read as the fields their units give, in place of the Value:
    /// `100nF, 100V` as Capacitance `100nF` and Voltage `100V`, and a quantity
    /// without a unit as the kind's quantity field (`4k7` a resistor's
    /// Resistance).  Fields the kind has keep their own values, and a Value
    /// with anything else in it is left as it is.
    [[nodiscard]] std::pair<std::vector<ComponentKind>, std::vector<std::size_t>> componentKinds(const std::vector<AssignableComponent>& components);

    /// Whether reference `a` comes before `b`: by their letters, then their
    /// numbers as numbers (`C2` before `C10`).
    [[nodiscard]] bool referenceLess(std::string_view a, std::string_view b);

    /// The footprint libraries the footprint picker offers.
    struct FootprintCatalogue {
        /// The libraries' nicknames, in any order: they are shown by name.
        std::vector<std::string> libraries;
        /// The names of the footprints in the library `nickname`, sorted;
        /// none for a library that cannot be listed.  Each library is asked for
        /// once, when first shown.
        std::function<std::vector<std::string>(const std::string& nickname)> footprints;
    };

    /// A footprint given to the component with reference `reference`.
    struct FootprintChange {
        std::string reference;
        std::string footprint;

        friend bool operator==(const FootprintChange&, const FootprintChange&) = default;
    };

    /// What the assigner works on.
    struct FootprintSource {
        /// What the components are of, for its title.
        std::string title;
        std::vector<AssignableComponent> components;
        FootprintCatalogue catalogue;
        /// Writes the footprints given since last saved, in the order of
        /// `components`; says what was written, or why nothing was.  None when
        /// they cannot be saved.
        std::function<Result<std::string>(const std::vector<FootprintChange>& changes)> save = {};
    };

    /// The footprint libraries components with references starting `prefix`
    /// (`C`, `R`, `U`: upper case) are likely in, most likely first, by the
    /// nicknames of KiCad's standard libraries: our own table, until libraries
    /// say in their metadata what their footprints are for, which KiCad's format
    /// does not yet.  None for a prefix not in it.
    std::span<const std::string_view> likelyLibraries(std::string_view prefix);

    /// Of `names`, the one nearest `typed`, ignoring case: the first that
    /// starts with it; else, of those agreeing with it longest, the one whose
    /// next character is nearest the one typed there (the first of those
    /// equally near), so `C_122` finds `C_1210` among `C_1206` and `C_1210`.
    /// With `afterColon`, a name is also read from after its first `:`, as a
    /// footprint without its library (`C_0402` finds `Capacitor_SMD:C_0402`),
    /// as near as the nearer of the two.  0 for no names.
    std::size_t nearestName(std::span<const std::string> names, std::string_view typed, bool afterColon = false);

    /// How a board's parts are mounted, mostly.
    enum class Mounting { SurfaceMount, ThroughHole };

    /// The footprint, by library ID, a passive of kind `kind` with references
    /// starting `prefix` (`C`, `R` or `L`) is most likely to have, mounted
    /// as `mounting`: the smallest standard size in which parts of its value
    /// and rating are plentiful (a 1µF 100V capacitor is to be had in 0603,
    /// but few; in 0805, hundreds).  Read from the kind's fields as it is
    /// sorted by, its Value read as quantities (`100nF, 100V`):
    ///
    ///  * capacitors: Capacitance and Voltage (or Rated Voltage); aluminium
    ///    electrolytic when the symbol's name starts `CP` or says it is
    ///    polarised (`Device:C_Polarized`), else ceramic: in chip sizes,
    ///    or vertical cans, surface mounted; discs and radial cans through
    ///    hole;
    ///  * resistors: Resistance and Power (or Rated Power): thick-film chips,
    ///    or axial film resistors (DIN 0207 and up) lying flat;
    ///  * inductors, surface mounted only: Inductance and Current (or Rated
    ///    Current, Saturation Current), in chip sizes.
    ///
    /// A rating not given is taken as the least, as for logic-level use; none
    /// when the value is not given, or nothing standard holds it.
    ///
    /// Our own table, of our estimates of where parts grow plentiful, not of
    /// any vendor's data; the footprints by KiCad's standard library names
    /// (`Capacitor_SMD:C_0402_1005Metric`).
    ///
    /// No package smaller than metric size `smallestMetric` (metricSize()) is
    /// given, where a footprint's name says its size (`_1005Metric`,
    /// `EIA-3216`): the smallest at least that size instead.  0: any size.
    std::optional<std::string> likelyFootprint(std::string_view prefix, const ComponentKind& kind, Mounting mounting = Mounting::SurfaceMount,
                                               int smallestMetric = 0);

    /// The footprint a passive of kind `kind` is likely to have, as
    /// likelyFootprint() gives it, in library `library` (its nickname, ignoring
    /// case): mounted as the library's name says (`THT` or `SMD`), else either
    /// way, and for a capacitor of its own dielectric if that has one there,
    /// else another's (an electrolytic opened in `Capacitor_SMD` takes its
    /// can, a ceramic opened in `Capacitor_Tantalum_SMD` the tantalum case).
    /// None when none of those is in the library.
    std::optional<std::string> likelyFootprintIn(std::string_view prefix, const ComponentKind& kind, std::string_view library, int smallestMetric = 0);

    /// The metric size code of a chip package written `package`: imperial
    /// (`0402`: 1005) or metric (`1005Metric`, `1005M`); none for others.
    /// Packages compare by it, length then width: 0603 (1608) is smaller
    /// than 0805 (2012), and 1206 (3216) than 1210 (3225).
    std::optional<int> metricSize(std::string_view package);

    /// The time, as the assigner tells how long since a key was typed.
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    /// Runs the assigner on `source` until it is quit or the keys end, timing
    /// keys by `now`.  Returns whether it was left with footprints given that
    /// are not saved.
    bool runFootprintAssigner(const FootprintSource& source, KeySource& keys, Screen& screen, Clock now = std::chrono::steady_clock::now);

}  // namespace qicad::tool
