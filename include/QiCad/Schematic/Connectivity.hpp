/// @file
/// The connectivity of a schematic hierarchy, as Schematic::connectivity()
/// gives it: its nets, and which of each sheet instance's items are on which.
/// It is derived, never stored: see `docs/Schematic Connectivity.md`.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/JobToken.hpp"
#include "QiCad/Project/NetSettings.hpp"

namespace qicad::erc {
    struct Report;
}  // namespace qicad::erc

namespace qicad::schematic {

    /// A job a schematic can run (see Schematic's `jobs` section), in an
    /// order in which each needs only those before it.
    enum class JobKind : std::size_t {
        Snapshot,         ///< The hierarchy as it stood, and the standard inputs.
        Connectivity,     ///< Schematic::connectivity(): the hierarchy's nets.
        ElectricalRules,  ///< Schematic::electricalRuleReport(): the rules checked.
        count,            ///< How many kinds there are.
    };

    /// A net of the hierarchy: one connected component, every sheet
    /// instance's part of it joined by name, hierarchy and geometry.
    struct ConnectedNet {
        /// Its full name: a global name as it stands, a local one after its
        /// sheet instance's human-readable path (`/A/SDA`), an automatic one
        /// (`Net-(R1-Pad2)`) as it stands.  Empty when nothing names it
        /// (wires with no label and no pin).
        std::string name;
        /// Whether it is a bus (a bundle of member nets).
        bool bus = false;
        /// A bus's member nets, by full name, in the order its name expands.
        std::vector<std::string> members;
        /// The classes the schematic itself gives it (`Netclass` fields of
        /// its labels and directive labels, and the rule areas it lies in),
        /// each once, in the order found; a member net's include its bus's.
        std::vector<std::string> assignedClasses;
        /// Its effective net class, composed from the project's assignments
        /// and patterns and `assignedClasses`: its name (`Default` for a net
        /// with no name), and its settings.
        std::string netClass = "Default";
        project::NetClass settings;  ///< The settings of `netClass`.

        friend bool operator==(const ConnectedNet&, const ConnectedNet&) = default;
    };

    /// What is connected to what on one sheet instance (one page).  Each map
    /// gives an index into Connectivity::nets.
    struct SheetConnections {
        /// The sheet instance's path (SchematicSheet::path).
        std::string path;
        /// By the index of an item in its document's `items`: the net of a
        /// wire or bus, junction, label (a directive label only when it
        /// touches a net), and a bus entry (the net of its wire side).
        std::map<std::size_t, std::size_t> items;
        /// By the index of a sheet symbol and of a pin in its `pins`.
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> sheetPins;
        /// By the index of a placed symbol and of a pin among its active pins
        /// (those of its selected unit and body style, in document order).
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> symbolPins;
        /// The junctions (by item index) touching a bus.
        std::set<std::size_t> busJunctions;
        /// Each item's local name, keyed as `items`, `sheetPins` and
        /// `symbolPins` are: the name its own island gives its net on this
        /// sheet, before any collision suffix and without a hierarchical
        /// prefix (`SHORT_NET_NAME`).  A child's hierarchical label `PORT`
        /// keeps `PORT` though its net is named `/SDA` by the parent.  Empty
        /// when nothing names the net.
        std::map<std::size_t, std::string> itemLocalNames;
        /// The local names of sheet pins, as `itemLocalNames`.
        std::map<std::pair<std::size_t, std::size_t>, std::string> sheetPinLocalNames;
        /// The local names of symbol pins, as `itemLocalNames`.
        std::map<std::pair<std::size_t, std::size_t>, std::string> symbolPinLocalNames;

        friend bool operator==(const SheetConnections&, const SheetConnections&) = default;
    };

    /// The nets of a hierarchy, and where they are.
    struct Connectivity {
        std::vector<ConnectedNet> nets;  ///< The nets.
        /// One for each use of a sheet; find one by its path with sheet().
        std::vector<SheetConnections> sheets;

        /// The connections of the sheet instance whose path is `path`, or null.
        [[nodiscard]] const SheetConnections* sheet(std::string_view path) const {
            for (const auto& s : sheets) {
                if (s.path == path) {
                    return &s;
                }
            }
            return nullptr;
        }

        /// The net of item `item` on the sheet instance `path`, or null.
        [[nodiscard]] const ConnectedNet* netOf(std::string_view path, std::size_t item) const {
            const SheetConnections* s = sheet(path);
            if (s == nullptr) {
                return nullptr;
            }
            const auto found = s->items.find(item);
            return found == s->items.end() ? nullptr : &nets[found->second];
        }

        /// The net named `name`, or null.
        [[nodiscard]] const ConnectedNet* net(std::string_view name) const {
            for (const auto& n : nets) {
                if (!n.name.empty() && n.name == name) {
                    return &n;
                }
            }
            return nullptr;
        }

        friend bool operator==(const Connectivity&, const Connectivity&) = default;
    };

    /// What a job of kind `Kind` makes, as its `Type`: void for one whose result
    /// only other jobs use.
    template <JobKind Kind>
    struct JobResult;

    /// Used by other jobs alone.
    template <>
    struct JobResult<JobKind::Snapshot> {
        using Type = void;  ///< Nothing to give.
    };

    /// The hierarchy's nets.
    template <>
    struct JobResult<JobKind::Connectivity> {
        using Type = Connectivity;  ///< As Schematic::connectivity().
    };

    /// What breaks the electrical rules.
    template <>
    struct JobResult<JobKind::ElectricalRules> {
        using Type = erc::Report;  ///< As Schematic::electricalRuleReport().
    };

    /// What a job of kind `Kind` makes (JobResult).
    template <JobKind Kind>
    using JobResult_t = typename JobResult<Kind>::Type;

    /// What a finished job of kind `Kind` gives: its result, never a null
    /// pointer, or why it failed.  The result stays as it is, however the
    /// schematic changes, for as long as it is held.
    template <JobKind Kind>
    using JobOutcome = Result<std::conditional_t<std::is_void_v<JobResult_t<Kind>>, void, std::shared_ptr<const JobResult_t<Kind>>>>;

    /// A job of kind `Kind` that a schematic was asked for.
    template <JobKind Kind>
    using JobToken = qicad::JobToken<Kind>;

}  // namespace qicad::schematic
