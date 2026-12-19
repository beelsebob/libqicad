/// @file
/// Internal: where Board::updateFromSchematic() and Board::updateFromNetlist()
/// put the footprints they add, relative to one another.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Schematic/Netlist.hpp"

namespace qicad::detail {

    class NetlistDesign;

    /// A footprint to be placed, unturned.
    struct PlacementPart {
        /// Its component's reference.
        std::string reference;
        /// What it takes up, relative to its position: its pads and drawings,
        /// but no silkscreen and no text.
        geo::Box2d extent;
        /// Its pads' nets and centres, relative to its position; pads with no
        /// net left out.
        std::vector<std::pair<std::string, Point2d>> pads;
        /// How many pads it has, with a net or not.
        std::size_t padCount = 0;
        /// The box round the centres of all its pads, with a net or not,
        /// relative to its position; none for a part with no pads.
        std::optional<geo::Box2d> padBox;
        /// Whether it has a courtyard (which `extent` takes in): then it may
        /// touch another's.
        bool courtyard = false;
    };

    /// Where a part goes: its position, and the turn to give it, in degrees,
    /// on top of any it has.
    struct PartPlace {
        Point2d position;
        double turn = 0.0;
    };

    /// The places of `parts`, in a frame of their own, by these conventions
    /// of ours:
    ///
    ///  * The ICs and connectors (references starting U, IC, J, P or CON, or
    ///    with 8 pads or pins or more, but for passives: references starting
    ///    R, RN, RP, RA, RM, C, CN, CP, L, FB, D, DS, LED, TP or Q; CN is a
    ///    capacitor network, as the reference designator standard has it,
    ///    never a connector) each
    ///    head a group; every other part
    ///    joins the one it has the cheapest route to through the schematic,
    ///    counting 1 for each wire, 2 for each other component passed
    ///    through, 2 for a local label, 5 for a hierarchical label or sheet
    ///    pin, 10 for a global label or power symbol, and 0.01 for each
    ///    millimetre between the two on the schematic (with the pages drawn
    ///    one above another, 10 mm apart, left edges level).  Through the netlist alone
    ///    (`design` null), each net crossed counts 1, or 10 for one named as
    ///    a supply, and distance nothing.  Of two equally cheap, it joins the
    ///    one it shares more nets with.  Parts with no route to one make a
    ///    group of their own.
    ///  * A group is laid out from its head, centred on the origin, in rounds.
    ///    Each round places the parts that share a net with those already
    ///    placed, whatever the net carries (no kind of part or net goes
    ///    first), and last, all those left.  Cheapest route first, each goes
    ///    where one of its pads on such a net comes nearest a placed pad on
    ///    it, overlapping nothing
    ///    placed (silkscreen and text aside): courtyards may touch, and a part
    ///    with none keeps 0.125 mm clear round it.  It is turned by 0°, 90°,
    ///    180° or 270° to point away from the head: the pad of it that joins
    ///    a placed pad the end nearest the head, and the middle of its pads
    ///    out from there (its own +x axis, for a part with one pad), along
    ///    the cardinal direction that the placed pad lies in from the middle
    ///    of the head's pads, as a share of their half width and half height
    ///    (across when as much in both, as at a corner).  So a pin in an
    ///    outer column of an IC sends its part out sideways, and one in an
    ///    end row, but for the corners, up or down.  Joining placed pads on
    ///    more than one side, it takes the turn that lands it nearest one
    ///    (the least turn of those as near).
    ///  * Within a round, the parts going beside a pin of the head (the pin
    ///    each would be placed by, were the head alone) are placed side by
    ///    side of the head, top, right, bottom, left: each side's sorted
    ///    from the most anticlockwise to the most clockwise of their pins
    ///    along it, and placed from the middle of that list out (the lower of
    ///    two middles), alternately anticlockwise and clockwise of it,
    ///    anticlockwise first.  Then the round's other parts, by route cost
    ///    and reference.
    ///  * Before that, a round's decoupling capacitors (references starting
    ///    C, two pads, one on a ground and the other on a supply named like
    ///    VCC or +3V3 with pins on the head) are shared among the head's
    ///    sides by supply: its capacitors per pin on the head, times its
    ///    pins on each side, rounded down, what is left over going to the
    ///    sides with the largest fractions (those with more of its pins
    ///    first, then top, right, bottom, left).  In reference order, each
    ///    side's are spread evenly over the supply's pins on it, from the most
    ///    anticlockwise, and each is placed by its pin there alone.
    ///  * A two-pad part both of whose nets are on placed pads when its round
    ///    comes: if one of them is a ground (by its name: GND, AGND, VSS, 0V
    ///    and the like) and the other not, it is placed by the other alone;
    ///    if neither is, it is placed, turned whichever way, where the sum
    ///    of the distances from each pad to the nearest placed pad on its
    ///    net is least (the least turn of those as near).
    ///  * A part whose nearest room beside a pin of the head (were the head
    ///    alone) is taken by a part placed before goes beside that part, on
    ///    the side of it the pin is on along the head's side, however near
    ///    the other side is; past any part that leaves it no room there.
    ///    The part it goes beside, if that too stands beside a pin on the
    ///    same side of the head, slides the other way, as far as nothing
    ///    stops it: far enough to make room for the newcomer, or further,
    ///    until each is as far along the side from its own pin as the
    ///    other, the newcomer following it.
    ///  * The groups, each padded by 0.5 mm, go page by page: each on the
    ///    page its head is on (that most of its units are on), and the parts
    ///    with no route to one in a group for each page.  A page's groups keep
    ///    their heads' places on it (the loose parts' middle), spread by a
    ///    factor of the page's own just enough that none overlap; the pages'
    ///    layouts go one above another, in page order, left edges level.
    ///    Through the netlist alone the groups go in rows, 1 mm apart.
    [[nodiscard]] std::vector<PartPlace> laidOutParts(const std::vector<PlacementPart>& parts, const netlist::Netlist& netlist, const NetlistDesign* design);

}  // namespace qicad::detail
