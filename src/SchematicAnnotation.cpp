/// @file
/// Annotating a schematic: giving its placed symbols reference designators, and
/// clearing them, as `docs/Schematic Annotation.md` describes.
///
/// Where the document leaves a choice open, our conventions are listed with
/// Schematic's API for it (Schematic.hpp).
#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Annotation.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/ProjectSheets.hpp"
#include "Detail/Schematic.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Annotation.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace detail {

        namespace {

            bool isDigit(char c) {
                return c >= '0' && c <= '9';
            }

            /// `a` before `b` in natural order, then by their exact text.
            bool naturallyBefore(const std::string& a, const std::string& b) {
                const int comparison = naturalCompare(a, b, false);
                return comparison != 0 ? comparison < 0 : a < b;
            }

            /// `digits` as a number, if it is one no more than maximumReferenceNumber.
            std::optional<std::int64_t> numberOf(std::string_view digits) {
                std::int64_t value = 0;
                const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
                if (digits.empty() || !isDigit(digits.front()) || error != std::errc{} || end != digits.data() + digits.size() ||
                    value > maximumReferenceNumber) {
                    return std::nullopt;
                }
                return value;
            }

            /// `text` with the characters the history gives a meaning escaped.
            std::string escapedDesignator(const std::string& text) {
                std::string out;
                for (const char c : text) {
                    if (c == ',' || c == '-' || c == '\\') {
                        out += '\\';
                    }
                    out += c;
                }
                return out;
            }

        }  // namespace

        ReferenceParts referenceParts(std::string_view reference) {
            std::size_t end = reference.size();
            while (end > 0 && isDigit(reference[end - 1])) {
                --end;
            }
            if (end < reference.size()) {
                return {std::string(reference.substr(0, end)), true, numberOf(reference.substr(end))};
            }
            if (reference.ends_with('?')) {
                reference.remove_suffix(1);
            }
            return {std::string(reference), false, std::nullopt};
        }

        DesignatorHistory::DesignatorHistory(std::string_view text) {
            std::size_t at = 0;
            while (at < text.size()) {
                // One entry: as written, and decoded, with its last unescaped
                // hyphen, which can only be a range's.
                const std::size_t start = at;
                std::string entry;
                std::optional<std::size_t> hyphen;
                for (; at < text.size() && text[at] != ','; ++at) {
                    if (text[at] == '\\' && at + 1 < text.size()) {
                        ++at;
                    } else if (text[at] == '-') {
                        hyphen = entry.size();
                    }
                    entry += text[at];
                }
                const std::string_view written = text.substr(start, at - start);
                ++at;  // the comma
                if (entry.empty()) {
                    continue;
                }
                const ReferenceParts first = referenceParts(std::string_view(entry).substr(0, hyphen.value_or(entry.size())));
                if (!hyphen) {
                    if (first.number) {
                        add(first.prefix, *first.number, *first.number);
                    } else if (!first.numbered) {
                        _prefixes[entry].alone = true;
                    } else {
                        _unread.emplace_back(written);
                    }
                    continue;
                }
                const auto last = numberOf(std::string_view(entry).substr(*hyphen + 1));
                if (first.number && last && *last >= *first.number) {
                    add(first.prefix, *first.number, *last);
                } else {
                    _unread.emplace_back(written);
                }
            }
        }

        std::optional<std::int64_t> DesignatorHistory::rangeEnd(const std::string& prefix, std::int64_t number) const {
            const auto found = _prefixes.find(prefix);
            if (found == _prefixes.end()) {
                return std::nullopt;
            }
            const auto& ranges = found->second.ranges;
            const auto after = ranges.upper_bound(number);
            if (after == ranges.begin() || std::prev(after)->second < number) {
                return std::nullopt;
            }
            return std::prev(after)->second;
        }

        bool DesignatorHistory::add(const std::string& prefix, std::int64_t number) {
            if (rangeEnd(prefix, number)) {
                return false;
            }
            add(prefix, number, number);
            return true;
        }

        void DesignatorHistory::add(const std::string& prefix, std::int64_t first, std::int64_t last) {
            auto& ranges = _prefixes[prefix].ranges;
            // Take in every range this one overlaps, or touches if it has a
            // prefix.
            const std::int64_t reach = prefix.empty() ? 0 : 1;
            auto at = ranges.upper_bound(first);
            if (at != ranges.begin() && std::prev(at)->second >= first - reach) {
                --at;
            }
            while (at != ranges.end() && at->first <= last + reach) {
                first = std::min(first, at->first);
                last = std::max(last, at->second);
                at = ranges.erase(at);
            }
            ranges.emplace(first, last);
        }

        std::string DesignatorHistory::str() const {
            std::string out;
            const auto append = [&out](const std::string& entry) {
                out += (out.empty() ? "" : ",") + entry;
            };
            for (const auto& [prefix, numbers] : _prefixes) {
                const std::string written = escapedDesignator(prefix);
                bool alone = numbers.alone;
                for (const auto& [start, last] : numbers.ranges) {
                    const bool zero = start == 0 && !prefix.empty();
                    alone = alone || zero;
                    const std::int64_t first = zero ? 1 : start;
                    if (first <= last) {
                        append(written + std::to_string(first) + (last > first ? "-" + std::to_string(last) : std::string()));
                    }
                }
                if (alone) {
                    append(written);
                }
            }
            for (const auto& entry : _unread) {
                append(entry);
            }
            return out;
        }

        std::vector<AnnotationFinding> annotationFindings(const std::vector<AnnotatedUse>& uses) {
            using erc::Check;
            std::vector<AnnotationFinding> out;
            const auto annotated = [](const AnnotatedUse& use) {
                return !use.base.empty() && !use.base.ends_with('?');
            };
            std::vector<std::size_t> order(uses.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                order[i] = i;
            }
            std::ranges::stable_sort(order, [&uses](std::size_t a, std::size_t b) {
                if (const int comparison = naturalCompare(uses[a].base, uses[b].base, false); comparison != 0) {
                    return comparison < 0;
                }
                return naturalCompare(uses[a].value, uses[b].value, false) < 0;
            });
            // The first unannotated reference, or unit beyond its definition's
            // count, ends the first pass.
            for (const std::size_t index : order) {
                const AnnotatedUse& use = uses[index];
                if (!annotated(use)) {
                    out.push_back({Check::Unannotated, index, std::nullopt});
                    break;
                }
                if (use.units && use.unit > *use.units) {
                    out.push_back({Check::ExtraUnits, index, std::nullopt});
                    break;
                }
            }
            std::erase_if(order, [&](std::size_t index) { return !annotated(uses[index]); });
            for (std::size_t i = 0; i + 1 < order.size(); ++i) {
                const AnnotatedUse& a = uses[order[i]];
                const AnnotatedUse& b = uses[order[i + 1]];
                if (a.base != b.base) {
                    continue;
                }
                const bool known = a.units && b.units;
                if (a.unit == b.unit || (known && (*a.units != *b.units || *a.units == 1))) {
                    out.push_back({Check::DuplicateReference, order[i], order[i + 1]});
                } else if (known && a.value != b.value && a.unit <= *a.units && b.unit <= *b.units) {
                    out.push_back({Check::UnitValueMismatch, order[i], order[i + 1]});
                }
            }
            return out;
        }

    }  // namespace detail

    namespace {

        using detail::AnnotatedUse;
        using detail::AnnotationFinding;
        using detail::DesignatorHistory;
        using detail::ProjectSheets;
        using detail::ReferenceParts;
        using detail::SchematicPage;
        using schematic::AnnotationNumbering;
        using schematic::AnnotationOptions;
        using schematic::AnnotationOrder;
        using schematic::AnnotationReport;
        using schematic::AnnotationScope;
        using schematic::SymbolInstanceItem;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// One use of a placed symbol.
        struct Placement {
            std::size_t page = 0;
            std::size_t item = 0;
            std::size_t file = 0;
            const SymbolInstanceItem* symbol = nullptr;
            /// Null when the schematic does not hold it.
            const Symbol* definition = nullptr;
            Uuid uuid;
            std::int64_t unit = 1;
            std::int64_t units = 1;
            /// Its resolved Value, `~` when it is empty.
            std::string value;
            bool inScope = false;
            std::string before;
            std::string after;
            /// The suffix of its sheet or package, which `after` ends in.
            std::string suffix;
            std::string base;  ///< `before` without its suffix.
            /// The other uses of its sheet that are to have its number, each under
            /// its own suffix (see shareBases()); those have it as their `leader`.
            std::vector<std::size_t> followers;
            std::optional<std::size_t> leader;
            /// The parts of `before`, less that.
            ReferenceParts parts;
        };

        /// The UUID of `item` itself (none for one that can have none), as a
        /// pointer to it.
        template <class Item>
        auto* heldUuidOf(Item& item) {
            using Held = std::conditional_t<std::is_const_v<Item>, const std::optional<Uuid>, std::optional<Uuid>>;
            return qicad::visit(
                [](auto& held) -> Held* {
                    if constexpr (requires { held.uuid(); }) {
                        return &held.uuid();
                    } else if constexpr (requires { held.uuid.has_value(); }) {
                        return &held.uuid;
                    } else {
                        return nullptr;
                    }
                },
                item);
        }

        /// Annotates, or clears, the project `root` is a top-level sheet of:
        /// finds what is to change without changing anything, then changes it.
        class Annotator {
        public:
            explicit Annotator(ProjectSheets project) : _project(std::move(project)) {}

            Result<AnnotationReport> annotate(const AnnotationOptions& options) {
                repairDuplicateUuids();
                findPlacements();
                if (auto scoped = applyScope(options.scope); !scoped) {
                    return std::unexpected(scoped.error());
                }
                resolveValues();
                if (auto numbered = number(options); !numbered) {
                    return std::unexpected(numbered.error());
                }
                recordReferences();
                validate();
                return commit("Annotate schematic");
            }

            Result<AnnotationReport> clear(const AnnotationScope& scope) {
                findPlacements();
                if (auto scoped = applyScope(scope); !scoped) {
                    return std::unexpected(scoped.error());
                }
                for (Placement& placement : _placements) {
                    if (placement.inScope && placement.parts.numbered) {
                        placement.after = placement.parts.prefix + "?";
                    }
                }
                recordReferences();
                return commit("Clear annotation");
            }

        private:
            // --- reading ------------------------------------------------------------

            const project::SchematicSettings* projectSettings() const {
                return _project.environment.project && _project.environment.project->schematicSettings() ? &*_project.environment.project->schematicSettings()
                                                                                                         : nullptr;
            }

            /// Gives a fresh UUID to each item repeating that of one before it, a
            /// document at a time in the order of the walk, and to the groups of
            /// its document listing it.  Sheets keep theirs, which the references
            /// of all the symbols below them are recorded under.
            void repairDuplicateUuids() {
                std::set<std::string> seen;
                for (ProjectSheets::File& file : _project.files) {
                    const std::string name = file.path ? file.path->string() : std::string("this schematic");
                    std::set<std::string> kept;
                    std::map<std::string, Uuid> replaced;
                    std::size_t count = 0;
                    for (std::size_t index = 0; index < file.document->items().size(); ++index) {
                        const schematic::Item& item = file.document->items()[index];
                        const std::optional<Uuid>* uuid = heldUuidOf(item);
                        if (!uuid || !*uuid || (*uuid)->empty()) {
                            continue;
                        }
                        const std::string& text = (*uuid)->str();
                        if (seen.insert(text).second) {
                            kept.insert(text);
                        } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                            _report.warnings.push_back(
                                {ErrorCode::DuplicateEntry, name + ": the sheet \"" + sheet->sheetName().value_or("") + "\" has the UUID of another item, " +
                                                                text + ", and keeps it, as references are recorded under it"});
                            kept.insert(text);
                        } else {
                            const Uuid fresh = newUuid();
                            replaced.try_emplace(text, fresh);
                            *heldUuidOf(_project.editable(file, index)) = fresh;
                            ++count;
                        }
                    }
                    if (count == 0) {
                        continue;
                    }
                    _report.warnings.push_back(
                        {ErrorCode::DuplicateEntry, name + ": " + std::to_string(count) + " UUID(s) were already in use, and were replaced with new ones"});
                    const auto stale = [&](const Uuid& member) {
                        return !kept.contains(member.str()) && replaced.contains(member.str());
                    };
                    for (std::size_t index = 0; index < file.document->items().size(); ++index) {
                        const auto* group = qicad::getIf<GroupItem>(&_project.itemOf(file, index));
                        if (group && std::ranges::any_of(group->members, stale)) {
                            for (Uuid& member : qicad::get<GroupItem>(_project.editable(file, index)).members) {
                                if (stale(member)) {
                                    member = replaced.at(member.str());
                                }
                            }
                        }
                    }
                }
            }

            /// What `symbol` records for the use of its sheet at `path`: under
            /// this project, else under any.
            const schematic::SymbolSheetInstance* instanceOf(const SymbolInstanceItem& symbol, const std::string& path) const {
                const schematic::SymbolSheetInstance* first = nullptr;
                for (const auto& project : symbol.instances) {
                    for (const auto& instance : project.paths) {
                        if (instance.path == path) {
                            if (project.name == _project.projectName) {
                                return &instance;
                            }
                            first = first ? first : &instance;
                        }
                    }
                }
                return first;
            }

            void findPlacements() {
                // A sheet placed twice with one UUID is one use of its symbols.
                std::set<std::pair<const Schematic*, std::string>> seen;
                for (std::size_t page = 0; page < _project.pages.size(); ++page) {
                    const Schematic& document = *_project.pages[page].document;
                    const std::string& path = _project.pages[page].sheet.path;
                    if (!seen.emplace(&document, path).second) {
                        continue;
                    }
                    const std::size_t file = _project.fileOf.at(&document);
                    for (std::size_t item = 0; item < document.items().size(); ++item) {
                        const auto* symbol = qicad::getIf<SymbolInstanceItem>(&document.items()[item]);
                        if (!symbol) {
                            continue;
                        }
                        Placement placement;
                        placement.page = page;
                        placement.item = item;
                        placement.file = file;
                        placement.symbol = symbol;
                        placement.definition = document.librarySymbol(*symbol);
                        placement.uuid = qicad::get<SymbolInstanceItem>(_project.itemOf(_project.files[file], item)).uuid().value_or(Uuid());
                        const auto* instance = instanceOf(*symbol, path);
                        placement.unit = instance && instance->unit ? *instance->unit : symbol->unit.value_or(1);
                        placement.units = placement.definition ? detail::unitCount(*placement.definition) : 1;
                        if (instance && instance->reference) {
                            placement.before = *instance->reference;
                        } else if (const auto* field = fieldOf(*symbol, "Reference")) {
                            placement.before = field->text.text;
                        }
                        placement.after = placement.before;
                        placement.suffix = _project.pages[page].referenceSuffix;
                        placement.base = _project.pages[page].baseOf(*symbol, placement.before);
                        placement.parts = detail::referenceParts(placement.base);
                        _placements.push_back(std::move(placement));
                    }
                }
            }

            static const schematic::Property* fieldOf(const SymbolInstanceItem& symbol, std::string_view name) {
                const auto found = std::ranges::find(symbol.properties, name, &schematic::Property::name);
                return found == symbol.properties.end() ? nullptr : &*found;
            }

            /// The page at `path`: its instance path, or its path as people read
            /// it when only one has that.
            Result<std::size_t> pageAt(const std::string& path) const {
                const std::string name = path.ends_with('/') ? path : path + "/";
                std::vector<std::size_t> named;
                for (std::size_t page = 0; page < _project.pages.size(); ++page) {
                    if (_project.pages[page].sheet.path == path) {
                        return page;
                    }
                    if (_project.pages[page].sheetPath == name) {
                        named.push_back(page);
                    }
                }
                if (named.empty()) {
                    return failure(ErrorCode::InvalidArgument, "there is no sheet " + path);
                }
                if (named.size() > 1) {
                    std::string message = std::to_string(named.size()) + " sheets are named " + path + ": give the instance path of one, ";
                    for (const std::size_t page : named) {
                        message += (page == named.front() ? "" : " or ") + _project.pages[page].sheet.path;
                    }
                    return failure(ErrorCode::InvalidArgument, std::move(message));
                }
                return named.front();
            }

            Result<void> applyScope(const AnnotationScope& scope) {
                using Extent = AnnotationScope::Extent;
                if (scope.extent == Extent::Schematic) {
                    for (Placement& placement : _placements) {
                        placement.inScope = true;
                    }
                    return {};
                }
                const auto found = pageAt(scope.sheetPath);
                if (!found) {
                    return std::unexpected(found.error());
                }
                const std::size_t shown = *found;

                // The pages wholly in scope, and the symbols selected.
                std::vector<bool> whole(_project.pages.size(), false);
                std::set<std::size_t> selected;
                whole[shown] = scope.extent == Extent::Sheet;
                if (scope.extent == Extent::Selection) {
                    const auto& items = _project.pages[shown].document->items();
                    std::set<Uuid> chosen(scope.selected.begin(), scope.selected.end());
                    if (scope.recursive) {
                        for (std::size_t page = 0; page < _project.pages.size(); ++page) {
                            whole[page] = _project.pages[page].parent == shown && _project.pages[page].sheet.sheetId &&
                                          chosen.contains(*_project.pages[page].sheet.sheetId);
                        }
                    }
                    // Then what groups hold, until nothing more is found.
                    for (std::size_t before = 0; before != chosen.size();) {
                        before = chosen.size();
                        for (const schematic::Item& item : items) {
                            if (const auto* group = qicad::getIf<GroupItem>(&item); group && group->uuid && chosen.contains(*group->uuid)) {
                                chosen.insert(group->members.begin(), group->members.end());
                            }
                        }
                    }
                    for (std::size_t index = 0; index < items.size(); ++index) {
                        const auto* symbol = qicad::getIf<SymbolInstanceItem>(&items[index]);
                        if (symbol && symbol->uuid() && chosen.contains(*symbol->uuid())) {
                            selected.insert(index);
                        }
                    }
                }
                if (scope.recursive) {
                    // A parent is before its descendants.
                    for (std::size_t page = 0; page < _project.pages.size(); ++page) {
                        if (_project.pages[page].parent && whole[*_project.pages[page].parent]) {
                            whole[page] = true;
                        }
                    }
                }
                for (Placement& placement : _placements) {
                    placement.inScope = whole[placement.page] || (placement.page == shown && selected.contains(placement.item));
                }
                return {};
            }

            void resolveValues() {
                std::optional<std::size_t> page;
                Environment scope;
                detail::SheetStatus status;
                for (Placement& placement : _placements) {
                    if (page != placement.page) {
                        page = placement.page;
                        scope = detail::inSheetScope(_project.environment, _project.pages, *page);
                        status = detail::effectiveStatus(_project.pages, *page, _project.environment, _project.environment.variant);
                    }
                    if (const auto* field = fieldOf(*placement.symbol, "Value")) {
                        const SchematicPage& here = _project.pages[*page];
                        placement.value = detail::inSymbolScope(scope, *here.document, *placement.symbol, here.sheet.path, status).shownText(field->text.text);
                    }
                    if (placement.value.empty()) {
                        placement.value = "~";
                    }
                }
            }

            // --- numbering ----------------------------------------------------------

            /// Whether `options` has `placement` numbered.
            bool isCandidate(const Placement& placement, const AnnotationOptions& options) const {
                // One sharing its number with other uses of its sheet is numbered when any is in scope.
                const bool reached =
                    placement.inScope || std::ranges::any_of(placement.followers, [this](std::size_t index) { return _placements[index].inScope; });
                return reached && !placement.leader && placement.definition && !placement.before.starts_with('#') &&
                       ((options.reset && placement.inScope) || !placement.parts.numbered);
            }

            /// Where the project says so, has the uses of each reused sheet share
            /// numbers: those of one symbol that show one unit of it follow its
            /// first use, whose number all have, each with its own suffix, if any of
            /// them is in scope.  Uses that show another unit are numbered apart.
            /// Fails when two uses of a file in scope have the same suffix, which
            /// would give them the same references.
            Result<void> shareBases() {
                std::set<std::size_t> scoped;
                std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> uses;
                for (std::size_t index = 0; index < _placements.size(); ++index) {
                    const Placement& placement = _placements[index];
                    if (placement.inScope) {
                        scoped.insert(placement.file);
                    }
                    uses[{placement.file, placement.item}].push_back(index);
                }
                std::map<std::pair<std::size_t, std::string>, std::size_t> suffixes;
                std::set<std::pair<std::size_t, std::string>> seen;
                for (std::size_t page = 0; page < _project.pages.size(); ++page) {
                    const SchematicPage& here = _project.pages[page];
                    const std::size_t file = _project.fileOf.at(here.document);
                    if (!scoped.contains(file) || !seen.emplace(file, here.sheet.path).second) {
                        continue;
                    }
                    if (const auto [other, fresh] = suffixes.try_emplace({file, here.referenceSuffix}, page); !fresh) {
                        return failure(
                            ErrorCode::InvalidValue,
                            "the sheets " + _project.pages[other->second].sheetPath + " and " + here.sheetPath + " are uses of one file with " +
                                (here.referenceSuffix.empty() ? std::string("no reference suffix") : "the reference suffix " + here.referenceSuffix) +
                                ", so their symbols cannot share numbers: give each a Reference Suffix of its own");
                    }
                }
                const std::vector<std::size_t> places = detail::pageNumberPlaces(_project.pages);
                for (auto& [item, all] : uses) {
                    if (!_placements[all.front()].definition || _placements[all.front()].before.starts_with('#') ||
                        std::ranges::none_of(all, [this](std::size_t index) { return _placements[index].inScope; })) {
                        continue;
                    }
                    const std::size_t first = *std::ranges::min_element(all, {}, [&](std::size_t index) { return places[_placements[index].page]; });
                    for (const std::size_t index : all) {
                        Placement& other = _placements[index];
                        if (index != first && other.unit == _placements[first].unit && !other.before.starts_with('#')) {
                            other.leader = first;
                            _placements[first].followers.push_back(index);
                        }
                    }
                }
                return {};
            }

            /// `placement`, then those that follow it.
            std::vector<std::size_t> sharing(std::size_t index) const {
                std::vector<std::size_t> out{index};
                out.insert(out.end(), _placements[index].followers.begin(), _placements[index].followers.end());
                return out;
            }

            /// Whether the units `units` of a symbol like `placement` can join
            /// those that have a number now, on each of the suffixes it is given.
            bool canJoin(const Placement& placement, const std::set<std::int64_t>& units, const std::vector<std::size_t>& owners) const {
                // Units on sheets of several suffixes are one package while none is there twice.
                std::set<std::int64_t> taken;
                const bool repeats = std::ranges::any_of(owners, [&](std::size_t index) { return !taken.insert(_placements[index].unit).second; });
                if (!repeats && std::ranges::any_of(units, [&taken](std::int64_t unit) { return taken.contains(unit); })) {
                    return false;
                }
                const auto joins = [&](const std::string& suffix) {
                    bool some = false;
                    for (const std::size_t index : owners) {
                        const Placement& owner = _placements[index];
                        if (owner.suffix == suffix) {
                            some = true;
                            if (units.contains(owner.unit)) {
                                return false;
                            }
                        }
                    }
                    return some;
                };
                return placement.units > 1 &&
                       std::ranges::all_of(owners,
                                           [&](std::size_t index) {
                                               const Placement& owner = _placements[index];
                                               return owner.symbol->libraryId == placement.symbol->libraryId && owner.value == placement.value;
                                           }) &&
                       joins(placement.suffix) && std::ranges::all_of(placement.followers, [&](std::size_t index) { return joins(_placements[index].suffix); });
            }

            /// Has `index` and those that follow it own `number`.
            void own(std::size_t index, std::int64_t number) {
                auto& owners = _owners[_placements[index].parts.prefix][number];
                for (const std::size_t each : sharing(index)) {
                    owners.push_back(each);
                    occupy(_placements[each].after);
                }
            }

            /// Notes that a symbol has `reference`, for those whose suffixes could make it of another number.
            void occupy(const std::string& reference) {
                if (_suffixed) {
                    _occupied.insert(reference);
                }
            }

            /// Whether `number` makes a reference that another symbol has, though its
            /// number is another: `R1` with the suffix `1` is `R11`.
            bool isOccupied(std::size_t index, std::int64_t number) const {
                if (!_suffixed || number < 0) {
                    return false;
                }
                const std::string base = _placements[index].parts.prefix + std::to_string(number);
                return std::ranges::any_of(sharing(index),
                                           [&](std::size_t each) { return _occupied.contains(detail::withReferenceSuffix(base, _placements[each].suffix)); });
            }

            /// The first number from `from` that `units` of a symbol like
            /// `placement` can have; none when there is none.  Symbols' numbers
            /// are compared under its own prefix, the history's as the whole
            /// reference will be read: `R1?` given 1 is 11 of `R` there.
            std::optional<std::int64_t> freeNumber(const Placement& placement, const std::set<std::int64_t>& units, std::int64_t from) {
                const std::string& prefix = placement.parts.prefix;
                // Numbers are only ever taken, so one that no symbol of a single
                // unit could have stays so.
                std::int64_t* reached = nullptr;
                if (placement.units <= 1) {
                    reached = &_reached.try_emplace({prefix, from}, from).first->second;
                    from = *reached;
                }
                const auto& owners = _owners[prefix];
                for (std::int64_t number = from; number <= detail::maximumReferenceNumber;) {
                    const auto at = owners.lower_bound(number);
                    if (at != owners.end() && at->first == number) {
                        if (canJoin(placement, units, at->second)) {
                            return number;
                        }
                        ++number;
                        continue;
                    }
                    std::optional<std::int64_t> last;
                    ReferenceParts read;
                    if (number >= 0) {
                        read = detail::referenceParts(prefix + std::to_string(number));
                        if (!read.number) {
                            return std::nullopt;
                        }
                        last = _reuse ? std::nullopt : _history.rangeEnd(read.prefix, *read.number);
                    }
                    if (!last) {
                        if (reached) {
                            *reached = number;
                        }
                        return number;
                    }
                    // Past the numbers given before, but not past one a symbol has.
                    std::int64_t step = *last + 1 - *read.number;
                    if (at != owners.end()) {
                        step = std::min(step, at->first - number);
                    }
                    if (read.prefix != prefix) {
                        // As read, numbers of as many digits follow each other.
                        std::int64_t longer = 10;
                        while (longer <= number) {
                            longer *= 10;
                        }
                        step = std::min(step, longer - number);
                    }
                    number += step;
                }
                return std::nullopt;
            }

            /// The first number to look at on each page.
            Result<std::vector<std::int64_t>> firstNumbers(AnnotationNumbering numbering, std::int64_t after) const {
                if (numbering == AnnotationNumbering::FirstFree) {
                    if (after >= detail::maximumReferenceNumber) {
                        return failure(ErrorCode::InvalidArgument, "there are no reference numbers after " + std::to_string(after));
                    }
                    return std::vector<std::int64_t>(_project.pages.size(), after + 1);
                }
                const std::int64_t factor = numbering == AnnotationNumbering::SheetTimes100 ? 100 : 1000;
                std::vector<std::int64_t> out;
                for (const std::int64_t sheet : _sheetNumbers) {
                    constexpr std::int64_t most = detail::maximumReferenceNumber;
                    if (sheet >= most / factor || sheet <= -most / factor) {
                        return failure(ErrorCode::InvalidValue, "the page number " + std::to_string(sheet) + " is too large to number references from");
                    }
                    out.push_back(sheet * factor + 1);
                }
                return out;
            }

            /// The candidates in the order they are numbered in.
            std::vector<std::size_t> candidates(const AnnotationOptions& options, AnnotationOrder order) const {
                std::vector<std::size_t> out;
                for (std::size_t index = 0; index < _placements.size(); ++index) {
                    if (isCandidate(_placements[index], options)) {
                        out.push_back(index);
                    }
                }
                std::ranges::stable_sort(out, [&](std::size_t left, std::size_t right) {
                    const Placement& a = _placements[left];
                    const Placement& b = _placements[right];
                    if (a.parts.prefix != b.parts.prefix) {
                        return detail::naturallyBefore(a.parts.prefix, b.parts.prefix);
                    }
                    const auto place = [&](const Placement& placement) {
                        const detail::ConnectionPoint at = detail::connectionPoint(placement.symbol->position().position);
                        const bool byX = order == AnnotationOrder::ByX;
                        return std::tuple(_sheetNumbers[placement.page], byX ? at.x : at.y, byX ? at.y : at.x);
                    };
                    const auto placeA = place(a);
                    const auto placeB = place(b);
                    return placeA != placeB ? placeA < placeB : a.uuid < b.uuid;
                });
                return out;
            }

            /// The units that shared a reference and are to be kept together.
            struct Package {
                std::set<std::int64_t> units;
                std::optional<std::int64_t> number;
            };

            /// Their reference, library ID and Value.
            using PackageKey = std::tuple<std::string, std::string, std::string>;

            static PackageKey packageOf(const Placement& placement) { return {placement.before, placement.symbol->libraryId, placement.value}; }

            std::map<PackageKey, Package> packages(const std::vector<std::size_t>& order, const AnnotationOptions& options) const {
                std::map<PackageKey, Package> out;
                if (options.reset && options.regroupUnits) {
                    return out;
                }
                std::set<std::pair<std::string, std::int64_t>> seen;
                std::set<std::string> broken;
                for (const std::size_t index : order) {
                    const Placement& placement = _placements[index];
                    if (placement.units > 1 && !placement.before.ends_with('?')) {
                        out[packageOf(placement)].units.insert(placement.unit);
                        if (!seen.emplace(placement.before, placement.unit).second && options.reset) {
                            broken.insert(placement.before);
                        }
                    }
                }
                std::erase_if(out, [&broken](const auto& entry) { return broken.contains(std::get<0>(entry.first)); });
                return out;
            }

            Result<void> number(const AnnotationOptions& options) {
                const auto* settings = projectSettings();
                const auto* stored = settings && settings->annotationSettings ? &*settings->annotationSettings : nullptr;
                const AnnotationOrder order = options.order.value_or(stored && stored->sortOrder == 1 ? AnnotationOrder::ByY : AnnotationOrder::ByX);
                const AnnotationNumbering numbering = options.numbering.value_or(stored && stored->method == 1   ? AnnotationNumbering::SheetTimes100
                                                                                 : stored && stored->method == 2 ? AnnotationNumbering::SheetTimes1000
                                                                                                                 : AnnotationNumbering::FirstFree);
                const std::int64_t after = options.firstFreeAfter.value_or(settings ? settings->annotateStartNumber.value_or(0) : 0);
                _reuse = options.reuseReferences.value_or(settings ? settings->reuseDesignators.value_or(true) : true);
                _suffixed = std::ranges::any_of(_project.pages, [](const SchematicPage& page) { return !page.referenceSuffix.empty(); });
                if (stored && stored->reusedSheetSuffixes.value_or(false)) {
                    if (auto shared = shareBases(); !shared) {
                        return std::unexpected(shared.error());
                    }
                }
                _history = DesignatorHistory(settings ? settings->usedDesignators.value_or("") : std::string());
                _sheetNumbers = detail::sheetNumbers(_project.pages);

                const auto first = firstNumbers(numbering, after);
                if (!first) {
                    return std::unexpected(first.error());
                }
                for (std::size_t index = 0; index < _placements.size(); ++index) {
                    Placement& placement = _placements[index];
                    if (placement.leader || isCandidate(placement, options)) {
                        continue;
                    }
                    // It keeps its number, but under the suffix its sheet has now.
                    if (placement.inScope) {
                        placement.after = detail::withReferenceSuffix(placement.base, placement.suffix);
                    }
                    for (const std::size_t follower : placement.followers) {
                        _placements[follower].after = detail::withReferenceSuffix(placement.base, _placements[follower].suffix);
                    }
                    // One with no definition takes no number; the check
                    // afterwards finds any other symbol given its reference.
                    if (placement.parts.number && placement.definition) {
                        own(index, *placement.parts.number);
                    } else {
                        occupy(placement.after);
                    }
                }
                const std::vector<std::size_t> ordered = candidates(options, order);
                std::map<PackageKey, Package> kept = packages(ordered, options);
                bool given = false;
                for (const std::size_t index : ordered) {
                    Placement& placement = _placements[index];
                    const auto found = kept.find(packageOf(placement));
                    Package* package = placement.units > 1 && found != kept.end() ? &found->second : nullptr;
                    const std::set<std::int64_t> unit{placement.unit};
                    std::optional<std::int64_t> chosen;
                    if (package && package->number) {
                        // The package's number has an owner: its first unit.
                        if (canJoin(placement, unit, _owners[placement.parts.prefix][*package->number])) {
                            chosen = package->number;
                        }
                    }
                    if (!chosen) {
                        const bool leads = package && !package->number;
                        const std::set<std::int64_t>& units = leads ? package->units : unit;
                        chosen = freeNumber(placement, units, (*first)[placement.page]);
                        while (chosen && _owners[placement.parts.prefix][*chosen].empty() && isOccupied(index, *chosen)) {
                            chosen = freeNumber(placement, units, *chosen + 1);
                        }
                        if (!chosen) {
                            return failure(ErrorCode::OutOfRange, "there is no free number for " + placement.before);
                        }
                        if (leads) {
                            package->number = chosen;
                        }
                    }
                    const bool fresh = _owners[placement.parts.prefix][*chosen].empty();
                    const std::string base = placement.parts.prefix + (*chosen < 0 ? std::string("?") : std::to_string(*chosen));
                    for (const std::size_t each : sharing(index)) {
                        _placements[each].after = detail::withReferenceSuffix(base, _placements[each].suffix);
                    }
                    if (*chosen >= 0 && fresh) {
                        const ReferenceParts read = detail::referenceParts(base);
                        given = _history.add(read.prefix, *read.number) || given;
                    }
                    own(index, *chosen);
                }
                if (given) {
                    if (std::string history = _history.str(); !settings || history != settings->usedDesignators) {
                        _report.usedDesignators = std::move(history);
                    }
                }
                return {};
            }

            // --- changing -----------------------------------------------------------

            /// Records `reference` and `unit` in `symbol` for the use of its
            /// sheet at `path`, under this project, or where it is recorded
            /// when there is no project.
            void record(SymbolInstanceItem& symbol, const std::string& path, const std::string& reference, std::int64_t unit) const {
                auto& projects = symbol.instances;
                const auto isUse = [&path](const schematic::SymbolSheetInstance& instance) {
                    return instance.path == path;
                };
                const auto [own, at] = _project.recordOf(projects, path, isUse);
                projects[own].paths[at].reference = reference;
                projects[own].paths[at].unit = unit;
                // Elsewhere, the first record of a use is the one read.
                const auto first = std::ranges::find_if(projects, [&isUse](const auto& project) { return std::ranges::any_of(project.paths, isUse); });
                const auto there = projects.begin() + static_cast<std::ptrdiff_t>(own);
                if (first < there) {
                    std::rotate(first, there, there + 1);
                }
            }

            /// Puts the references changed in the symbols' items and the report.
            /// Each symbol changed records all its uses, as those with no record
            /// are read from its Reference field, which takes that of the first
            /// (isFirstUse()), as its own unit does.
            void recordReferences() {
                std::map<std::pair<std::size_t, std::size_t>, std::vector<const Placement*>> uses;
                std::set<std::pair<std::size_t, std::size_t>> changed;
                for (const Placement& placement : _placements) {
                    uses[{placement.file, placement.item}].push_back(&placement);
                    if (placement.after == placement.before) {
                        continue;
                    }
                    changed.emplace(placement.file, placement.item);
                    const SchematicPage& page = _project.pages[placement.page];
                    schematic::ReferenceChange change;
                    change.sheetPath = page.sheet.path;
                    change.sheetName = page.sheetPath;
                    change.item = placement.item;
                    change.uuid = placement.uuid;
                    change.position = placement.symbol->position().position;
                    change.unit = placement.unit;
                    change.unitSuffix = detail::unitSuffix(placement.definition, placement.unit, _project.environment);
                    change.before = placement.before;
                    change.after = placement.after;
                    const std::string tail = placement.before.substr(std::min(placement.base.size(), placement.before.size()));
                    change.shownBefore = detail::displayedReference(placement.base, change.unitSuffix, tail);
                    change.shownAfter = detail::displayedReference(baseAfter(placement), change.unitSuffix, placement.suffix);
                    _report.changes.push_back(std::move(change));
                }
                for (const auto& [file, item] : changed) {
                    auto& symbol = qicad::get<SymbolInstanceItem>(_project.editable(_project.files[file], item));
                    const auto& all = uses.at({file, item});
                    for (const Placement* placement : all) {
                        record(symbol, _project.pages[placement->page].sheet.path, placement->after, placement->unit);
                    }
                    const auto field = std::ranges::find(symbol.properties, "Reference", &schematic::Property::name);
                    const Placement& first = **std::ranges::min_element(
                        all, [this](const Placement* a, const Placement* b) { return detail::isFirstUse(_project.pages, a->page, b->page); });
                    if (field != symbol.properties.end()) {
                        field->text.text = first.after;
                    }
                    symbol.unit = first.unit;
                }
                if (!changed.empty()) {
                    updateNetChains();
                }
            }

            /// The reference at `end` of a net chain as it will be, which is
            /// that of the symbol it names now; none, with a warning, when its
            /// reference and pin do not tell which that is.
            std::optional<std::string> chainReference(const std::string& chain, const schematic::NetChainEnd& end) {
                const auto hasPin = [&end](const Placement& placement) {
                    return placement.definition && std::ranges::any_of(detail::definitionPins(*placement.definition, placement.unit),
                                                                       [&end](const auto* pin) { return pin->number && pin->number->text.text == end.pin; });
                };
                bool renumbered = false;
                std::vector<const Placement*> named;
                for (const Placement& placement : _placements) {
                    if (placement.before == end.reference) {
                        renumbered = renumbered || placement.after != placement.before;
                        if (hasPin(placement)) {
                            named.push_back(&placement);
                        }
                    }
                }
                if (!renumbered) {
                    return std::nullopt;
                }
                const std::string start = "the net chain \"" + chain + "\" ends at pin " + end.pin + " of ";
                if (named.size() != 1) {
                    _report.warnings.push_back(
                        {ErrorCode::InvalidValue, start + end.reference +
                                                      (named.empty() ? ", which no symbol with that reference has" : ", which more than one symbol has") +
                                                      ": it was left as it is, though the reference has changed"});
                    return std::nullopt;
                }
                const std::string& after = named.front()->after;
                if (std::ranges::count_if(_placements, [&](const Placement& placement) { return placement.after == after && hasPin(placement); }) > 1) {
                    _report.warnings.push_back(
                        {ErrorCode::InvalidValue, start + end.reference + ", now " + after +
                                                      " as another symbol is: which one it is can no longer be told, and KiCad drops such a chain"});
                }
                return after;
            }

            /// Has the ends of the net chains, which only top-level sheets'
            /// files hold, name the symbols they do by their new references.
            void updateNetChains() {
                for (const detail::ProjectTree& tree : _project.trees) {
                    ProjectSheets::File& file = _project.files[_project.fileOf.at(tree.root)];
                    for (std::size_t index = 0; index < tree.root->items().size(); ++index) {
                        const auto* chain = qicad::getIf<schematic::NetChainItem>(&tree.root->items()[index]);
                        if (!chain) {
                            continue;
                        }
                        for (const auto end : {&schematic::NetChainItem::from, &schematic::NetChainItem::to}) {
                            if (!(chain->*end)) {
                                continue;
                            }
                            if (const auto reference = chainReference(chain->name, *(chain->*end)); reference && *reference != (chain->*end)->reference) {
                                (qicad::get<schematic::NetChainItem>(_project.editable(file, index)).*end)->reference = *reference;
                            }
                        }
                    }
                }
            }

            /// The reference `placement` will have without the suffix of its sheet.
            static std::string baseAfter(const Placement& placement) {
                return placement.after == placement.before ? placement.base : detail::withoutReferenceSuffix(placement.after, placement.suffix);
            }

            /// Checks the annotation in scope as it will be.
            void validate() {
                // The component each is, or is a unit of.
                std::vector<detail::SuffixedUnit> units;
                std::vector<std::size_t> unitAt;
                std::vector<std::string> components;
                for (const Placement& placement : _placements) {
                    const std::string base = baseAfter(placement);
                    if (placement.units > 1 && !base.empty() && !base.ends_with('?')) {
                        unitAt.push_back(components.size());
                        units.push_back({base, placement.symbol->libraryId, placement.unit, placement.suffix});
                    }
                    components.push_back(detail::withReferenceSuffix(base, placement.suffix));
                }
                const std::vector<std::string> suffixes = detail::packageSuffixes(units);
                for (std::size_t unit = 0; unit < units.size(); ++unit) {
                    components[unitAt[unit]] = detail::withReferenceSuffix(units[unit].base, suffixes[unit]);
                }
                std::vector<AnnotatedUse> uses;
                std::vector<std::size_t> placed;
                for (std::size_t index = 0; index < _placements.size(); ++index) {
                    const Placement& placement = _placements[index];
                    if ((placement.inScope || placement.after != placement.before) && !placement.after.starts_with('#')) {
                        uses.push_back(
                            {components[index], placement.unit, placement.definition ? std::optional(placement.units) : std::nullopt, placement.value});
                        placed.push_back(index);
                    }
                }
                for (const AnnotationFinding& finding : detail::annotationFindings(uses)) {
                    erc::Violation violation;
                    violation.check = finding.check;
                    violation.severity = erc::defaultSeverity(finding.check);
                    violation.items.push_back(violationItem(_placements[placed[finding.first]]));
                    if (finding.second) {
                        violation.items.push_back(violationItem(_placements[placed[*finding.second]]));
                    }
                    violation.locations.push_back({violation.items.front().sheet, violation.items.front().position});
                    if (finding.check == erc::Check::UnitValueMismatch) {
                        violation.detail = erc::Names{{uses[finding.first].value, uses[*finding.second].value}};
                    }
                    _report.problems.push_back(std::move(violation));
                }
            }

            erc::ViolationItem violationItem(const Placement& placement) const {
                erc::ViolationItem out;
                out.kind = erc::ItemKind::Symbol;
                out.sheet = _project.pages[placement.page].sheet.path;
                out.item = placement.item;
                out.uuid = placement.uuid;
                out.position = placement.symbol->position().position;
                out.reference = detail::displayedReference(baseAfter(placement), detail::unitSuffix(placement.definition, placement.unit, _project.environment),
                                                           placement.suffix);
                out.baseReference = placement.after;
                out.libraryItem = symbolLibraries::splitLibraryId(placement.symbol->libraryId).item;
                return out;
            }

            /// Makes the changes, the schematic's own last: nothing here looks at
            /// its items afterwards.
            Result<AnnotationReport> commit(const std::string& name) {
                auto changed = _project.commit(name);
                if (!changed) {
                    return std::unexpected(changed.error());
                }
                _report.sheets = std::move(*changed);
                _report.warnings.insert(_report.warnings.begin(), _project.warnings.begin(), _project.warnings.end());
                _report.sheetNames = std::move(_project.sheetNames);
                return std::move(_report);
            }

            ProjectSheets _project;
            /// In page order and then document order.
            std::vector<Placement> _placements;
            std::vector<std::int64_t> _sheetNumbers;
            /// The placements with each number.
            std::map<std::string, std::map<std::int64_t, std::vector<std::size_t>>> _owners;
            /// How far the search from a number for a single unit has come.
            std::map<std::pair<std::string, std::int64_t>, std::int64_t> _reached;
            /// Whether any sheet gives its references a suffix, and if so every reference taken.
            bool _suffixed = false;
            std::set<std::string> _occupied;
            DesignatorHistory _history;
            bool _reuse = true;
            AnnotationReport _report;
        };

    }  // namespace

    Result<schematic::AnnotationReport> Schematic::annotate(const Environment& environment, const schematic::AnnotationOptions& options) {
        if (auto error = detail::sch::unmovedInstances(*this)) {
            return std::unexpected(std::move(*error));
        }
        auto project = detail::ProjectSheets::read(*this, environment);
        return project ? Annotator(std::move(*project)).annotate(options) : std::unexpected(project.error());
    }

    Result<schematic::AnnotationReport> Schematic::clearAnnotation(const Environment& environment, const schematic::AnnotationScope& scope) {
        if (auto error = detail::sch::unmovedInstances(*this)) {
            return std::unexpected(std::move(*error));
        }
        auto project = detail::ProjectSheets::read(*this, environment);
        return project ? Annotator(std::move(*project)).clear(scope) : std::unexpected(project.error());
    }

}  // namespace qicad
