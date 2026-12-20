/// @file
/// Internal: the connection graph a schematic hierarchy's connectivity is
/// derived from, as `docs/Schematic Connectivity.md` builds it: each sheet
/// instance's electrical nodes and their ports, the geometric islands they make,
/// the names they claim, and the final nets the islands join into.  The public
/// schematic::Connectivity is one product of it; electrical rule checking reads
/// the rest.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"

namespace qicad::detail {

    /// Where something connects, in the schematic's internal units (100 nm
    /// each).  Points are compared for connection as these, exactly.  This is
    /// not the project's connection grid, the coarser drawing grid that the
    /// endpoint_off_grid check measures these against.
    struct ConnectionPoint {
        std::int64_t x = 0;
        std::int64_t y = 0;

        friend auto operator<=>(const ConnectionPoint&, const ConnectionPoint&) = default;
    };

    /// Internal units in a millimetre.
    inline constexpr double schematicUnitsPerMillimetre = 10000.0;

    /// `p`, in millimetres, as a connection point (rounded to the nearest
    /// internal unit).
    [[nodiscard]] ConnectionPoint connectionPoint(const Point2d& p);

    /// Whether `p` lies on the segment from `a` to `b`: its squared distance
    /// from it at most 3 units squared, as the documents' containment test.
    [[nodiscard]] bool onSegment(const ConnectionPoint& p, const ConnectionPoint& a, const ConnectionPoint& b);

    /// What a node of a page is: a conductor or a port.
    enum class NodeKind { Wire, Bus, Junction, Label, Pin, SheetPin, Entry };

    /// An electrical object of a page: an item of its document, or one of the
    /// pins of a placed symbol or a sheet.
    struct GraphNode {
        NodeKind kind = NodeKind::Wire;
        /// The index of its item in its document's `items`.
        std::size_t item = 0;
        /// A pin's index among its symbol's active pins (ResolvedSymbol::pins),
        /// or a sheet pin's among its sheet's `pins`.
        std::size_t sub = 0;
    };

    /// How a port propagates (the documents' table of compatible ports).
    enum class Contact { Anchor, Wire, Bus, EntryWire, BusBus, Inert };

    /// Whether ports of kinds `a` and `b` at one place join.
    [[nodiscard]] bool compatible(Contact a, Contact b);

    /// A point at which a node connects.
    struct GraphPort {
        ConnectionPoint at;
        Point2d where;
        std::size_t node = 0;
        Contact contact = Contact::Anchor;
    };

    /// A straight piece of a wire or bus, which joins what lies on it.
    struct GraphSegment {
        ConnectionPoint a;
        ConnectionPoint b;
        Point2d from;
        Point2d to;
        std::size_t node = 0;
        bool bus = false;
        /// The stored stroke width (0 for none, or a default).
        double width = 0.0;
    };

    /// A name an item gives its net, with what ranks it.
    struct NameClaim {
        /// The global island it names (an index across all pages).
        std::size_t island = 0;
        /// 1 (global label) to 7 (sheet pin), as the documents rank drivers;
        /// ordinary pins' automatic names are not claims.
        int priority = 8;
        /// The name as resolved and escaped, and as the net's full name.
        std::string name;
        std::string full;
        std::size_t depth = 0;
        /// Within a priority, lower first: an actual power symbol, an output
        /// sheet pin.
        int preference = 0;
        std::string uuid;
        std::string path;
        /// Whether it is global (a global label or power pin).
        bool global = false;
        std::size_t page = 0;
        /// The node on its page claiming it.
        std::size_t node = 0;
        /// A bus member's name a scalar label takes from a bus (priority 3),
        /// made by the graph rather than by an item.
        bool synthetic = false;
    };

    /// Whether `a` ranks before (is a stronger driver than) `b`.
    [[nodiscard]] bool ranksBefore(const NameClaim& a, const NameClaim& b);

    /// An ordinary pin, for automatic names.
    struct PinWitness {
        std::size_t island = 0;
        std::size_t page = 0;
        std::size_t node = 0;
        std::size_t depth = 0;
        bool onPowerSymbol = false;
        bool names = true;
        bool noConnectType = false;
        /// The reference R of its component (SchematicPage::packageReferenceOf()),
        /// that displayed for its unit U, the library base
        /// name N and the shown number P.
        std::string reference;
        std::string displayed;
        std::string name;
        std::string number;
        /// The pad number P: the first contact of a stacked number.
        std::string pad;
        bool nameDuplicated = false;
        std::string uuid;
        std::string path;
    };

    /// One page (sheet instance) of the graph.
    struct GraphPage {
        std::vector<GraphNode> nodes;
        std::vector<GraphPort> ports;
        std::vector<GraphSegment> segments;
        /// The island of each node, numbered on this page, and how many.
        std::vector<std::size_t> island;
        std::size_t islands = 0;
        /// Each island's: whether it is a bus (bundle); its classes.
        std::vector<bool> bus;
        std::vector<std::vector<std::string>> classes;
        std::set<std::size_t> busJunctions;
        /// Each island's lowest item UUID, for ordering weak names.
        std::vector<std::string> lowestUuid;
        /// The placed symbols that could be resolved, by item index.
        std::map<std::size_t, ResolvedSymbol> symbols;
        /// The directive labels (by node) on the edge of a rule area.
        std::set<std::size_t> attachedDirectives;
    };

    /// The members a bus expression names.
    using BusAliases = std::map<std::string, std::vector<std::string>>;

    /// The connection graph of a hierarchy, and the connectivity derived from it.
    struct SchematicGraph {
        /// By page, as the pages it was made from.
        std::vector<GraphPage> pages;
        /// The first global island of each page; one more than the pages, the
        /// last the number of islands.
        std::vector<std::size_t> offset;
        /// The net (index into connectivity.nets) of each global island.
        std::vector<std::size_t> netOfIsland;
        /// Every name claim, the synthetic bus-member claims last.
        std::vector<NameClaim> claims;
        /// The strongest claim on each global island, if any (an index into
        /// `claims`, synthetic ones included).
        std::vector<std::optional<std::size_t>> islandDriver;
        /// The claim naming each net (connectivity.nets), if any: none for a
        /// net named by its pins, or by nothing.
        std::vector<std::optional<std::size_t>> netDriver;
        std::vector<PinWitness> witnesses;
        /// Each page's net path: `/`, then its sheets' names (a `/` within
        /// one spelt `{slash}`), each followed by `/`.
        std::vector<std::string> netPath;
        BusAliases aliases;
        schematic::Connectivity connectivity;

        /// The page holding global island `island`.
        [[nodiscard]] std::size_t pageOf(std::size_t island) const;
        /// The global island of node `node` of page `page`.
        [[nodiscard]] std::size_t islandOf(std::size_t page, std::size_t node) const { return offset[page] + pages[page].island[node]; }
        /// The net of node `node` of page `page`.
        [[nodiscard]] const schematic::ConnectedNet& netOf(std::size_t page, std::size_t node) const {
            return connectivity.nets[netOfIsland[islandOf(page, node)]];
        }
    };

    /// A rule area's outline, as a closed polygon: its boundary's vertices,
    /// joined straight.
    struct RuleAreaOutline {
        std::vector<Point2d> points;

        /// The distance from `p` to the outline, in millimetres.
        [[nodiscard]] double distance(const Point2d& p) const;
        /// Whether `p` is inside, or on the outline within `tolerance`.
        [[nodiscard]] bool contains(const Point2d& p, double tolerance) const;
        /// Whether the segment `a`-`b` overlaps the area: either end in it,
        /// or crossing its outline.
        [[nodiscard]] bool overlaps(const Point2d& a, const Point2d& b, double tolerance) const;
        /// Whether the area and `box` meet: overlap or contact.
        [[nodiscard]] bool touches(const geo::Box2d& box) const;
    };

    /// The outline of a rule area whose boundary is `shape`.
    [[nodiscard]] RuleAreaOutline ruleAreaOutline(const schematic::GraphicShape& shape);

    /// The graph of the hierarchy whose pages are `pages` (see
    /// schematicConnectivity() for what it derives and its conventions).
    [[nodiscard]] Result<SchematicGraph> schematicGraph(const std::vector<SchematicPage>& pages, const Environment& environment,
                                                        const std::atomic<bool>* stop = nullptr);

    /// `text` with the net-name encoding: each `/` spelt `{slash}`, and
    /// carriage returns and line feeds removed; nothing else changed.
    [[nodiscard]] std::string escapedNetName(std::string_view text);

    /// A vector's members: PREFIX[M..N]SUFFIX, ascending, zero-padded when a
    /// bound has a leading zero.  None when `text` is no vector.
    [[nodiscard]] std::optional<std::vector<std::string>> vectorMembers(std::string_view text);

    /// The leaves of the bus label `text`; none when it is no bus, or its
    /// aliases are cyclic (then it is a scalar name).
    [[nodiscard]] std::optional<std::vector<std::string>> busLeaves(std::string_view text, const BusAliases& aliases);

    /// A pin number's first contact: the first item its stacked notation
    /// (`[ITEM,...]`, from 20250901; items escaped with `\\` from 20260622)
    /// expands to, a range `A1-A3` giving its start without padding; the
    /// whole number when it is not stacked or is malformed.
    [[nodiscard]] std::string firstPinContact(const std::string& number, std::int64_t version);

    /// Every contact a stacked pin number expands to, in order; none when its
    /// notation is malformed.  A number that is not stacked (before 20250901,
    /// or not bracketed) is its own one contact.
    [[nodiscard]] std::optional<std::vector<std::string>> pinContacts(const std::string& number, std::int64_t version);

    /// An item's own UUID text; empty without one.
    [[nodiscard]] std::string schematicItemUuid(const schematic::Item& item);

}  // namespace qicad::detail
