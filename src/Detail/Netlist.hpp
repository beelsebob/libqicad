/// @file
/// Internal: what a netlist of a schematic hierarchy is made from (its pages,
/// connection graph, placed symbols and nets, under the export's variants and
/// text variables), and the writers of each format.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Netlist.hpp"

namespace qicad::detail {

    /// The assembly flags in effect for a placed symbol.
    struct AssemblyFlags {
        bool dnp = false;
        bool excludeFromBom = false;
        bool excludeFromBoard = false;
        bool excludeFromSim = false;
        bool excludeFromPositionFiles = false;

        friend bool operator==(const AssemblyFlags&, const AssemblyFlags&) = default;
    };

    /// A placed symbol with a cached definition, on one use of its sheet.
    struct NetlistPlacement {
        std::size_t page = 0;
        /// Its index in its document's items.
        std::size_t item = 0;
        const schematic::SymbolInstanceItem* symbol = nullptr;
        const ResolvedSymbol* resolved = nullptr;
        /// Its reference (SchematicPage::packageReferenceOf()), without a unit suffix, and that lowered (ASCII).
        std::string reference;
        std::string key;
        std::int64_t unit = 1;
        std::string uuid;
        /// A reference starting with `#`: a power or other virtual symbol.
        bool isVirtual = false;
        /// How many logical units its definition has (at least 1).
        std::int64_t units = 1;
        /// Its flags in base and in the active variant: its own (with its
        /// variant record), and in effect (see NetlistDesign::effectiveFlags()).
        AssemblyFlags baseOwn;
        AssemblyFlags activeOwn;
        AssemblyFlags base;
        AssemblyFlags active;
        /// The rule areas of its page that touch it and have flags to give.
        std::vector<const schematic::RuleAreaItem*> areas;
    };

    /// A pin of a placed symbol on a net.
    struct NetlistPin {
        std::size_t placement = 0;
        /// Its index among its symbol's active pins (ResolvedSymbol::pins).
        std::size_t sub = 0;
        /// Where it connects.
        ConnectionPoint at;
    };

    /// A named scalar net and the pins on it.
    struct NetlistNet {
        /// Its index in the connectivity's nets.
        std::size_t net = 0;
        std::vector<NetlistPin> pins;
        /// Whether a no-connect flag marks it.
        bool noConnect = false;
    };

    /// What a netlist is made from.  It points into itself, so is not moved.
    class NetlistDesign {
    public:
        NetlistDesign() = default;
        NetlistDesign(const NetlistDesign&) = delete;
        NetlistDesign& operator=(const NetlistDesign&) = delete;

        const Schematic* root = nullptr;
        /// The project with the job's text variables, when it has any.
        std::shared_ptr<const Project> project;
        /// The variant exported (the current selection).
        std::optional<std::string> variant;
        /// The environment showing the root, without a variant and with
        /// `variant`; their connectivity `graph`'s.
        Environment base;
        Environment active;
        std::vector<SchematicPage> pages;
        /// The human-readable path of each page: `/`, then each sheet's name
        /// shown in its parent's scope, followed by `/`; the first is its
        /// top-level sheet's, shown by the project alone, if it is one of several.
        std::vector<std::string> humanPaths;
        SchematicGraph graph;
        /// For each page, the rule areas of its parent's that touch the sheet
        /// symbol placing it and have flags to give.
        std::vector<std::vector<const schematic::RuleAreaItem*>> sheetAreas;
        /// Page by page, in document order.
        std::vector<NetlistPlacement> placements;
        /// By page and item.
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> placementAt;
        /// The named scalar nets, in the connectivity's order.
        std::vector<NetlistNet> nets;
        /// The variants declared: those the project's `schematic.variants`
        /// names and those symbols, sheets and rule areas record, by name, with
        /// their descriptions (empty for none).
        std::map<std::string, std::string> variants;
        std::string source;
        std::string date;
        std::string tool;
        std::vector<Error> warnings;

        /// The document and sheet instance of a page.
        [[nodiscard]] const Schematic& documentOf(std::size_t page) const { return *pages[page].document; }
        /// The instance path of the use of a sheet at `page`.
        [[nodiscard]] const std::string& pathOf(std::size_t page) const { return pages[page].sheet.path; }

        /// The UUID prefix of a page: `/`, then each sheet UUID below its
        /// top-level sheet followed by `/`.  That of every top-level sheet is so
        /// `/`: only human paths tell several apart.
        [[nodiscard]] std::string uuidPrefix(std::size_t page) const;

        /// The scope a placement's text is shown in under `variantName` (none for
        /// base): its page's, then its own.
        [[nodiscard]] const Environment& symbolScope(std::size_t placement, const std::optional<std::string>& variantName) const;
        /// The scope a page's own text is shown in under the active variant.
        [[nodiscard]] const Environment& sheetScope(std::size_t page) const;

        /// The stored text of a placement's field `name` under `variantName`: its
        /// variant record's value for that use of its sheet, else its own;
        /// none when it has no such field.  Private fields are included.
        [[nodiscard]] std::optional<std::string> storedField(std::size_t placement, std::string_view name, const std::optional<std::string>& variantName) const;
        /// That text as shown (empty when there is none).
        [[nodiscard]] std::string shownField(std::size_t placement, std::string_view name, const std::optional<std::string>& variantName) const;

        /// The flags the sheets a page is in give what is on it in `variantName`
        /// (none for base): those of the sheet symbol placing it, of the rule
        /// areas touching that, and so on of each above it.  Each source is
        /// resolved in the variant alone; a flag any of them sets is set, so an
        /// area's variant can clear only what the area itself sets.
        [[nodiscard]] SheetStatus sheetFlags(std::size_t page, const std::optional<std::string>& variantName) const;
        /// Those and the flags of the rule areas touching a placement.
        [[nodiscard]] SheetStatus flagsAround(const NetlistPlacement& placement, const std::optional<std::string>& variantName) const;
        /// The flags in effect for a placement in `variantName`: its own, those of
        /// the rule areas touching it, and its page's (sheetFlags()).  Areas say
        /// nothing of position files.
        [[nodiscard]] AssemblyFlags effectiveFlags(const NetlistPlacement& placement, const std::optional<std::string>& variantName) const;

        /// The extents of what is drawn on a page under the active variant; those
        /// missing when it cannot be drawn, which adds to `problems` the first time.
        [[nodiscard]] const PageMarks& marks(std::size_t page, std::vector<Error>& problems) const;

        /// A placement's base or active flags.
        [[nodiscard]] const AssemblyFlags& flags(std::size_t placement, bool activeVariant) const {
            return activeVariant ? placements[placement].active : placements[placement].base;
        }

        /// The footprint a reference (matched without regard to case) is
        /// assigned, as shown under `variantName`: the lowest unit's (then
        /// lowest UUID's) nonempty Footprint field.
        [[nodiscard]] std::string referenceFootprint(const std::string& key, const std::optional<std::string>& variantName) const;

        /// The pads pin `sub` of a placement maps to under `variantName`, in
        /// expansion order: none when its footprint's pads are known and it
        /// maps to none of them.
        [[nodiscard]] std::vector<std::string> pads(std::size_t placement, std::size_t sub, const std::optional<std::string>& variantName) const;

        /// The pad numbers of the footprint `id` names, when its library has it
        /// and it has any.
        [[nodiscard]] const std::optional<std::set<std::string>>& footprintPads(const std::string& id) const;

    private:
        mutable std::map<std::pair<std::size_t, std::string>, Environment> _symbolScopes;
        mutable std::map<std::size_t, Environment> _sheetScopes;
        mutable std::map<std::size_t, PageMarks> _marks;

        mutable std::map<std::string, std::optional<std::set<std::string>>> _footprintPads;
        mutable std::map<std::pair<std::string, std::string>, std::string> _referenceFootprints;
    };

    /// The design a netlist of the project `root` is a top-level sheet of
    /// (schematicPages()) is made from, under `environment` and `options`.
    /// Fails with the error of a sheet that cannot be read.
    ///
    /// Our conventions, where the documents leave a choice open:
    ///
    ///  * A multi-unit component's fields are met in page order, then
    ///    placement UUID, for their order of first encounter.
    ///  * The net chains are those of every top-level sheet's file, the first in
    ///    the order of the project's list to have a name giving it.
    ///  * Net names the natural comparator finds equal (`/A01`, `/A1`) are
    ///    ordered by their bytes.
    [[nodiscard]] Result<std::unique_ptr<NetlistDesign>> netlistDesign(const Schematic& root, const Environment& environment, const netlist::Options& options);

    /// The version-E tree: native when `boardTransfer`, else generic XML (BOM
    /// oriented when `bom`).
    [[nodiscard]] netlist::Netlist netlistTree(const NetlistDesign& design, bool boardTransfer, bool bom);

    /// The legacy PCB text formats.
    [[nodiscard]] std::string orcadNetlist(const NetlistDesign& design);
    [[nodiscard]] std::string cadstarNetlist(const NetlistDesign& design);
    [[nodiscard]] std::string padsNetlist(const NetlistDesign& design);
    [[nodiscard]] netlist::Files allegroNetlist(const NetlistDesign& design);

    /// `a` and `b` compared naturally: runs of decimal digits by value, other
    /// characters by byte, ASCII letters folded when `foldCase`.  Negative,
    /// zero or positive.
    [[nodiscard]] int naturalCompare(std::string_view a, std::string_view b, bool foldCase);

    /// `text` with ASCII letters lowered.
    [[nodiscard]] std::string asciiLowered(std::string_view text);

    /// The canonical name of an electrical type (`tri_state`, `power_in`, ...).
    [[nodiscard]] std::string_view pinTypeName(schematic::PinElectricalType type) noexcept;

    /// The logical units a definition has: its highest body unit, at least 1.
    [[nodiscard]] std::int64_t unitCount(const Symbol& definition);

    /// The pins of a definition's unit `unit` (with its unit-0 pins), of every
    /// body style, in document order; every unit's when `unit` is none.
    [[nodiscard]] std::vector<const schematic::LibraryPin*> definitionPins(const Symbol& definition, std::optional<std::int64_t> unit);

    /// A library pin's shown number or name: empty for none, and for a legacy
    /// `~` in a file before 20250318.
    [[nodiscard]] std::string shownPinText(const std::optional<schematic::PinText>& text, std::int64_t version);

    /// A definition's field `name` (mandatory names matched without regard to
    /// case, `ki_description` standing for Description), stored text.
    [[nodiscard]] std::optional<std::string> definitionField(const Symbol& definition, std::string_view name);

    /// A definition's footprint filters, split at white space, escapes decoded.
    [[nodiscard]] StringList footprintFilters(const Symbol& definition);

}  // namespace qicad::detail
