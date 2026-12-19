/// @file
/// The text variables of a schematic's pages and symbols.
#include "Detail/SchematicText.hpp"
#include "Detail/ProjectSheets.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/Symbol.hpp"

namespace qicad::detail {

    namespace {

        /// How many cross-references deep the current expansion is.
        thread_local int crossReferenceDepth = 0;

        /// The cross-references being resolved further up the stack, by
        /// symbol, page and member.
        thread_local std::set<std::tuple<const schematic::SymbolInstanceItem*, std::string, std::string>> resolving;

        /// `text` lowered, ASCII letters only.
        std::string lowered(std::string text) {
            for (char& c : text) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            return text;
        }

        /// The non-private fields of `properties` by name, the first of each
        /// name.
        StringMap fieldsOf(const std::vector<schematic::Property>& properties) {
            StringMap out;
            for (const schematic::Property& property : properties) {
                if (!property.isPrivate) {
                    out.emplace(property.name, property.text.text);
                }
            }
            return out;
        }

        /// The value of the field `name` of `properties`, private or not.
        std::optional<std::string> fieldOf(const std::vector<schematic::Property>& properties, std::string_view name) {
            for (const schematic::Property& property : properties) {
                if (property.name == name) {
                    return property.text.text;
                }
            }
            return std::nullopt;
        }

        /// The definition field `name` of `definition`.
        std::optional<std::string> definitionField(const Symbol& definition, std::string_view name) {
            for (const auto& item : definition.items()) {
                if (const auto* property = std::get_if<schematic::Property>(&item); property && property->name == name) {
                    return property->text.text;
                }
            }
            return std::nullopt;
        }

        /// `text` split at its first `:`: all name, and no library, without one.
        std::pair<std::string, std::string> splitLibraryId(const std::string& text) {
            const std::size_t colon = text.find(':');
            return colon == std::string::npos ? std::pair(std::string{}, text) : std::pair(text.substr(0, colon), text.substr(colon + 1));
        }

        /// The whole-number page value, if `page` is one.  KiCad puts these
        /// before every non-integer page value.
        std::optional<std::int64_t> integerPageNumber(std::string_view page) {
            while (!page.empty() && std::isspace(static_cast<unsigned char>(page.front()))) {
                page.remove_prefix(1);
            }
            while (!page.empty() && std::isspace(static_cast<unsigned char>(page.back()))) {
                page.remove_suffix(1);
            }
            if (page.empty()) {
                return std::nullopt;
            }
            if (page.front() == '+') {
                page.remove_prefix(1);
            }
            std::int64_t value;
            const auto [at, error] = std::from_chars(page.data(), page.data() + page.size(), value);
            if (error != std::errc{} || at != page.data() + page.size()) {
                return std::nullopt;
            }
            return value;
        }

        /// A case-sensitive natural comparison for a non-integer page string.
        /// Digits compare as whole runs, so `A2` precedes `A10`.
        int naturalPageCompare(std::string_view left, std::string_view right) {
            std::size_t l = 0;
            std::size_t r = 0;
            while (l < left.size() && r < right.size()) {
                const bool leftDigit = std::isdigit(static_cast<unsigned char>(left[l]));
                const bool rightDigit = std::isdigit(static_cast<unsigned char>(right[r]));
                if (leftDigit && rightDigit) {
                    const std::size_t leftBegin = l;
                    const std::size_t rightBegin = r;
                    while (l < left.size() && std::isdigit(static_cast<unsigned char>(left[l]))) {
                        ++l;
                    }
                    while (r < right.size() && std::isdigit(static_cast<unsigned char>(right[r]))) {
                        ++r;
                    }
                    const std::string_view leftDigits = left.substr(leftBegin, l - leftBegin);
                    const std::string_view rightDigits = right.substr(rightBegin, r - rightBegin);
                    const std::size_t leftFirst = leftDigits.find_first_not_of('0');
                    const std::size_t rightFirst = rightDigits.find_first_not_of('0');
                    const std::string_view leftValue = leftFirst == std::string_view::npos ? std::string_view("0") : leftDigits.substr(leftFirst);
                    const std::string_view rightValue = rightFirst == std::string_view::npos ? std::string_view("0") : rightDigits.substr(rightFirst);
                    if (leftValue.size() != rightValue.size()) {
                        return leftValue.size() < rightValue.size() ? -1 : 1;
                    }
                    if (const int result = leftValue.compare(rightValue); result != 0) {
                        return result < 0 ? -1 : 1;
                    }
                    continue;
                }
                if (left[l] != right[r]) {
                    return static_cast<unsigned char>(left[l]) < static_cast<unsigned char>(right[r]) ? -1 : 1;
                }
                ++l;
                ++r;
            }
            if (l == left.size() && r == right.size()) {
                return 0;
            }
            return l == left.size() ? -1 : 1;
        }

        /// KiCad's page comparison: complete integers are numeric and precede
        /// every other page value; the remaining strings compare naturally.
        int comparePageNumbers(std::string_view left, std::string_view right) {
            if (left == right) {
                return 0;
            }
            const auto leftInteger = integerPageNumber(left);
            const auto rightInteger = integerPageNumber(right);
            if (leftInteger && rightInteger) {
                if (*leftInteger == *rightInteger) {
                    return 0;
                }
                return *leftInteger < *rightInteger ? -1 : 1;
            }
            if (leftInteger) {
                return -1;
            }
            if (rightInteger) {
                return 1;
            }
            return naturalPageCompare(left, right);
        }

        /// The instance recorded for `symbol` on the use of its sheet at
        /// `sheetPath`, in any project, or null.
        const schematic::SymbolSheetInstance* instanceOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            for (const auto& project : symbol.instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == sheetPath) {
                        return &instance;
                    }
                }
            }
            return nullptr;
        }

        /// `symbol`'s base reference on the use of its sheet at `sheetPath`.
        std::optional<std::string> baseReferenceOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            if (const auto* instance = instanceOf(symbol, sheetPath); instance && instance->reference) {
                return instance->reference;
            }
            return fieldOf(symbol.properties, "Reference");
        }

        /// The unit `symbol` shows on the use of its sheet at `sheetPath`.
        std::int64_t unitOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            if (const auto* instance = instanceOf(symbol, sheetPath); instance && instance->unit) {
                return *instance->unit;
            }
            return symbol.unit.value_or(1);
        }

        /// `symbol`'s displayed reference on the use of its sheet at
        /// `sheetPath`, placed in `document`.
        std::optional<std::string> displayedReferenceOf(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath,
                                                        const Environment& environment) {
            auto base = baseReferenceOf(symbol, sheetPath);
            if (base) {
                *base += unitSuffix(document.librarySymbol(symbol), unitOf(symbol, sheetPath), environment);
            }
            return base;
        }

        /// `status` with `variant`'s overrides of its flags.
        void applyVariant(SheetStatus& status, const schematic::Variant& variant) {
            status.dnp = variant.dnp.value_or(status.dnp);
            status.excludeFromBom = variant.inBom ? !*variant.inBom : status.excludeFromBom;
            status.excludeFromBoard = variant.onBoard ? !*variant.onBoard : status.excludeFromBoard;
            status.excludeFromSim = variant.excludeFromSimulation.value_or(status.excludeFromSim);
        }

        StringMap valuesOf(const Symbol* definition, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment,
                           const SheetStatus& status) {
            StringMap out = fieldsOf(symbol.properties);
            const schematic::SymbolSheetInstance* instance = instanceOf(symbol, sheetPath);
            if (instance && environment.variant) {
                for (const schematic::Variant& variant : instance->variants) {
                    if (variant.name != *environment.variant) {
                        continue;
                    }
                    for (const VariantField& field : variant.fields) {
                        out[field.name] = field.value;
                    }
                }
            }
            const std::string suffix = unitSuffix(definition, unitOf(symbol, sheetPath), environment);
            if (auto base = baseReferenceOf(symbol, sheetPath)) {
                out["Reference"] = *base + suffix;
                out["REFERENCE"] = *base + suffix;
                out["SHORT_REFERENCE"] = *base;
            }
            out["UNIT"] = suffix;
            const auto copy = [&](const char* from, const char* to) {
                if (const auto found = out.find(from); found != out.end()) {
                    out[to] = found->second;
                }
            };
            copy("Value", "VALUE");
            copy("Footprint", "FOOTPRINT");
            copy("Datasheet", "DATASHEET");
            copy("Description", "DESCRIPTION");
            if (const auto footprint = out.find("Footprint"); footprint != out.end()) {
                // Without a colon the whole field is the library.
                const std::size_t colon = footprint->second.find(':');
                out["FOOTPRINT_LIBRARY"] = footprint->second.substr(0, colon);
                out["FOOTPRINT_NAME"] = colon == std::string::npos ? std::string() : footprint->second.substr(colon + 1);
            }
            auto [library, name] = splitLibraryId(symbol.libraryId);
            out["SYMBOL_LIBRARY"] = std::move(library);
            out["SYMBOL_NAME"] = std::move(name);
            if (definition) {
                out["SYMBOL_DESCRIPTION"] = definitionField(*definition, "Description").value_or("");
                out["SYMBOL_KEYWORDS"] = definitionField(*definition, "ki_keywords").value_or("");
            }
            // The status flags, the variant's overrides winning and the
            // enclosing sheets' status included; false flags are empty.
            SheetStatus own{symbol.doNotPopulate, !symbol.inBom, !symbol.onBoard, symbol.excludeFromSimulation};
            if (instance && environment.variant) {
                for (const schematic::Variant& variant : instance->variants) {
                    if (variant.name == *environment.variant) {
                        applyVariant(own, variant);
                    }
                }
            }
            const auto flag = [&](const char* key, bool set, const char* text) { out[key] = set ? text : ""; };
            flag("DNP", own.dnp || status.dnp, "DNP");
            flag("EXCLUDE_FROM_BOM", own.excludeFromBom || status.excludeFromBom, "Excluded from BOM");
            flag("EXCLUDE_FROM_BOARD", own.excludeFromBoard || status.excludeFromBoard, "Excluded from board");
            flag("EXCLUDE_FROM_SIM", own.excludeFromSim || status.excludeFromSim, "Excluded from simulation");
            const auto power = definition ? definition->power() : std::nullopt;
            flag("SYMBOL_IS_POWER", power.has_value(), "Power Symbol");
            flag("SYMBOL_IS_LOCAL_POWER", power == schematic::PowerKind::Local, "Local Power Symbol");
            return out;
        }

        Environment symbolScope(const Environment& environment, StringMap values) {
            return environment.withTextScope({}, [values = std::move(values)](const std::string& name) { return symbolValue(values, name); });
        }

        void addTitleBlock(StringMap& values, const std::optional<TitleBlock>& titleBlock) {
            const auto add = [&](const std::string& name, const std::optional<std::string>& value) { values.emplace(name, value.value_or("")); };
            add("TITLE", titleBlock ? titleBlock->title : std::nullopt);
            add("ISSUE_DATE", titleBlock ? titleBlock->date : std::nullopt);
            add("REVISION", titleBlock ? titleBlock->revision : std::nullopt);
            add("COMPANY", titleBlock ? titleBlock->company : std::nullopt);
            for (int index = 1; index <= 9; ++index) {
                std::optional<std::string> comment;
                if (titleBlock) {
                    if (const auto found = titleBlock->comments.find(index); found != titleBlock->comments.end()) {
                        comment = found->second;
                    }
                }
                add("COMMENT" + std::to_string(index), comment);
            }
        }

        /// A symbol found on a page.
        struct Target {
            const schematic::SymbolInstanceItem* symbol = nullptr;
            std::size_t page = 0;
        };

        /// The symbol `target` names among `pages` (see schematicCrossReference()).
        std::optional<Target> findTarget(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& target) {
            const std::vector<std::size_t> order = pageNumberOrder(pages);
            std::optional<Target> byParent;
            for (const bool byPath : {true, false}) {
                for (const std::size_t index : order) {
                    const SchematicPage& page = pages[index];
                    for (const schematic::Item& item : page.document->items()) {
                        const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item);
                        if (!symbol) {
                            continue;
                        }
                        if (byPath) {
                            if (symbol->uuid() && page.sheet.path + "/" + symbol->uuid()->str() == target) {
                                return Target{symbol, index};
                            }
                            continue;
                        }
                        const auto reference = displayedReferenceOf(*page.document, *symbol, page.sheet.path, environment);
                        if (!reference) {
                            continue;
                        }
                        if (*reference == target) {
                            return Target{symbol, index};
                        }
                        // The last parent reference with a one-letter suffix.
                        if (reference->size() == target.size() + 1 && reference->starts_with(target) && reference->back() >= 'A' && reference->back() <= 'Z') {
                            byParent = Target{symbol, index};
                        }
                    }
                }
            }
            return byParent;
        }

    }  // namespace

    std::string unitSuffix(const Symbol* definition, std::int64_t unit, const Environment& environment) {
        if (!definition) {
            return {};
        }
        std::int64_t units = 0;
        std::optional<std::string> unitName;
        for (const auto& item : definition->items()) {
            const auto* body = std::get_if<schematic::SymbolBody>(&item);
            if (!body) {
                continue;
            }
            if (const auto unitAndStyle = schematic::bodyUnitAndStyle(*definition, *body)) {
                units = std::max(units, unitAndStyle->first);
                if (unitAndStyle->first == unit && body->unitName && !unitName) {
                    unitName = body->unitName;
                }
            }
        }
        if (units <= 1) {
            return {};
        }
        std::int64_t separator = 0;
        std::int64_t first = 'A';
        if (environment.project && environment.project->schematicSettings()) {
            const auto& settings = *environment.project->schematicSettings();
            separator = settings.subpartIdSeparator.value_or(0);
            first = settings.subpartFirstId.value_or('A');
        }
        std::string out;
        if (separator > 0 && separator < 128) {
            out += static_cast<char>(separator);
        }
        if (unitName) {
            return out + *unitName;
        }
        if (first >= '0' && first <= '9') {
            return out + std::to_string(unit);  // one-based, whatever the digit
        }
        const bool lower = first >= 'a' && first <= 'z';
        const char base = lower ? 'a' : 'A';
        // Counted bijectively in base 26 from the first identifier.
        std::int64_t n = unit - 1 + ((lower || (first >= 'A' && first <= 'Z')) ? first - base : 0);
        if (n < 0) {
            return out;
        }
        std::string letters;
        for (++n; n > 0; n = (n - 1) / 26) {
            letters.insert(letters.begin(), static_cast<char>(base + (n - 1) % 26));
        }
        return out + letters;
    }

    namespace {

        /// `pages` in `order`, each still with its own parent.
        std::vector<SchematicPage> reordered(std::vector<SchematicPage> pages, const std::vector<std::size_t>& order) {
            std::vector<std::size_t> newIndex(pages.size());
            for (std::size_t index = 0; index < order.size(); ++index) {
                newIndex[order[index]] = index;
            }
            std::vector<SchematicPage> out;
            out.reserve(pages.size());
            for (const std::size_t page : order) {
                out.push_back(std::move(pages[page]));
                if (out.back().parent) {
                    out.back().parent = newIndex[*out.back().parent];
                }
            }
            return out;
        }

    }  // namespace

    std::string unreadSheetName(const std::string& parentPath) {
        return parentPath.empty() ? std::string("a top-level sheet of the project") : "a sheet placed on " + parentPath;
    }

    std::vector<SchematicPage> recordedPages(const Schematic& root, const Environment& environment, const UnreadSheet& onError, std::vector<Error>* warnings) {
        std::vector<Error> unused;
        const auto trees = projectTrees(root, environment, warnings ? *warnings : unused, [&onError](const Error& error) {
            if (onError) {
                onError({}, error);
            }
        });
        return joinedPages(trees, onError);
    }

    std::vector<const SchematicPage*> pagesAsWalked(const std::vector<SchematicPage>& pages) {
        std::vector<const SchematicPage*> out;
        for (const SchematicPage& page : pages) {
            out.push_back(&page);
        }
        std::ranges::sort(out, {}, &SchematicPage::walk);
        return out;
    }

    std::vector<std::string> repairedPageNumbers(const std::vector<SchematicPage>& pages) {
        std::set<std::string> recorded;
        for (const SchematicPage& page : pages) {
            recorded.insert(page.sheet.page.value_or(""));
        }

        // By the document holding its record, and the use it is of: a sheet
        // placed twice with one UUID has one record, so one number.
        std::map<std::pair<const Schematic*, std::string>, std::string> numbers;
        std::set<std::string> claimed;
        std::int64_t lowest = 1;
        std::vector<std::string> out(pages.size());
        for (const std::size_t page : pageNumberOrder(pages)) {
            const Schematic* holder = pages[page].parent ? pages[*pages[page].parent].document : pages[page].document;
            const auto [number, first] = numbers.try_emplace({holder, pages[page].sheet.path});
            if (first) {
                const std::string own = pages[page].sheet.page.value_or("");
                if (!own.empty() && claimed.insert(own).second) {
                    number->second = own;
                } else {
                    while (recorded.contains(std::to_string(lowest))) {
                        ++lowest;
                    }
                    number->second = std::to_string(lowest++);
                }
            }
            out[page] = number->second;
        }
        return out;
    }

    std::vector<SchematicPage> schematicPages(const Schematic& root, const Environment& environment, const UnreadSheet& onError, std::vector<Error>* warnings) {
        std::vector<SchematicPage> pages = recordedPages(root, environment, onError, warnings);
        const std::vector<std::string> numbers = repairedPageNumbers(pages);
        for (std::size_t page = 0; page < pages.size(); ++page) {
            pages[page].sheet.page = numbers[page];
        }
        return inPlotOrder(std::move(pages));
    }

    std::vector<SchematicPage> inPlotOrder(std::vector<SchematicPage> pages) {
        // KiCad's plotter sorts the complete hierarchy by the page number at
        // the first divergent sheet.  Consequently a parent's whole subtree
        // stays together, even if a child page number crosses a sibling's.
        const std::vector<std::size_t> walked = hierarchyWalk(pages);
        std::vector<std::vector<std::size_t>> ancestry;
        for (std::size_t page = 0; page < pages.size(); ++page) {
            ancestry.push_back(pageAncestry(pages, page));
        }
        std::vector<std::size_t> order(pages.size());
        std::iota(order.begin(), order.end(), 0);
        std::ranges::stable_sort(order, [&](std::size_t left, std::size_t right) {
            const std::vector<std::size_t>& leftPath = ancestry[left];
            const std::vector<std::size_t>& rightPath = ancestry[right];
            std::size_t common = 0;
            while (common < leftPath.size() && common < rightPath.size() && leftPath[common] == rightPath[common]) {
                ++common;
            }
            if (common == leftPath.size() || common == rightPath.size()) {
                return leftPath.size() < rightPath.size();
            }
            const std::size_t leftSibling = leftPath[common];
            const std::size_t rightSibling = rightPath[common];
            const int comparison = comparePageNumbers(pages[leftSibling].sheet.page.value_or(""), pages[rightSibling].sheet.page.value_or(""));
            if (comparison != 0) {
                return comparison < 0;
            }
            return std::pair(walked[leftSibling], pages[leftPath.front()].walk) < std::pair(walked[rightSibling], pages[rightPath.front()].walk);
        });
        return reordered(std::move(pages), order);
    }

    std::vector<std::size_t> pageAncestry(const std::vector<SchematicPage>& pages, std::size_t index) {
        std::vector<std::size_t> out;
        for (std::optional<std::size_t> at = index; at; at = pages[*at].parent) {
            out.push_back(*at);
        }
        std::ranges::reverse(out);
        return out;
    }

    std::vector<std::size_t> hierarchyWalk(const std::vector<SchematicPage>& pages) {
        // Each page's children as they are walked; one with no sheet symbol to
        // place it by goes last.
        std::vector<std::vector<std::size_t>> children(pages.size());
        std::vector<std::size_t> roots;
        for (std::size_t page = 0; page < pages.size(); ++page) {
            (pages[page].parent ? children[*pages[page].parent] : roots).push_back(page);
        }
        const auto place = [&pages](std::size_t page) {
            const schematic::SheetItem* sheet = pages[page].placing;
            const ConnectionPoint at = sheet ? connectionPoint(sheet->position().position) : ConnectionPoint();
            return std::tuple(sheet == nullptr, at, sheet && sheet->uuid() ? sheet->uuid()->str() : std::string(), pages[page].walk);
        };
        std::vector<std::size_t> walked(pages.size());
        for (const std::size_t root : roots) {
            std::vector<std::size_t> waiting{root};
            for (std::size_t next = 0; !waiting.empty(); ++next) {
                const std::size_t page = waiting.back();
                waiting.pop_back();
                walked[page] = next;
                std::ranges::sort(children[page], std::ranges::greater(), place);
                waiting.insert(waiting.end(), children[page].begin(), children[page].end());
            }
        }
        return walked;
    }

    std::vector<std::size_t> projectWalk(const std::vector<SchematicPage>& pages) {
        // Each tree starts where those before it end.
        std::map<std::size_t, std::size_t> sizes;
        std::vector<std::size_t> roots;
        for (std::size_t page = 0; page < pages.size(); ++page) {
            roots.push_back(pages[pageAncestry(pages, page).front()].walk);
            ++sizes[roots.back()];
        }
        std::size_t start = 0;
        for (auto& [root, size] : sizes) {
            size = std::exchange(start, start + size);
        }
        std::vector<std::size_t> out = hierarchyWalk(pages);
        for (std::size_t page = 0; page < pages.size(); ++page) {
            out[page] += sizes.at(roots[page]);
        }
        return out;
    }

    std::vector<std::size_t> pageNumberOrder(const std::vector<SchematicPage>& pages) {
        const std::vector<std::size_t> walked = hierarchyWalk(pages);
        const std::vector<std::size_t> joined = projectWalk(pages);
        std::vector<std::size_t> order(pages.size());
        std::iota(order.begin(), order.end(), 0);
        std::ranges::sort(order, [&](std::size_t left, std::size_t right) {
            const int comparison = comparePageNumbers(pages[left].sheet.page.value_or(""), pages[right].sheet.page.value_or(""));
            return comparison != 0 ? comparison < 0 : std::pair(walked[left], joined[left]) < std::pair(walked[right], joined[right]);
        });
        return order;
    }

    std::vector<std::size_t> pageNumberPlaces(const std::vector<SchematicPage>& pages) {
        const std::vector<std::size_t> order = pageNumberOrder(pages);
        std::vector<std::size_t> out(pages.size());
        for (std::size_t place = 0; place < order.size(); ++place) {
            out[order[place]] = place;
        }
        return out;
    }

    std::vector<SchematicPage> byPageNumber(std::vector<SchematicPage> pages) {
        const std::vector<std::size_t> order = pageNumberOrder(pages);
        return reordered(std::move(pages), order);
    }

    std::vector<std::int64_t> sheetNumbers(const std::vector<SchematicPage>& pages) {
        const std::vector<std::size_t> places = pageNumberPlaces(pages);
        std::vector<std::int64_t> numbers(pages.size());
        for (std::size_t page = 0; page < pages.size(); ++page) {
            numbers[page] = integerPageNumber(pages[page].sheet.page.value_or("")).value_or(static_cast<std::int64_t>(places[page]) + 1);
        }
        return numbers;
    }

    Environment inSheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index) {
        // Outermost first, as each scope is searched before those already added.
        Environment out = environment;
        for (const std::size_t at : pageAncestry(pages, index)) {
            if (pages[at].placing) {
                out = out.withTextScope(fieldsOf(pages[at].placing->properties));
            }
        }
        const SchematicPage& page = pages[index];
        StringMap values;
        values["#"] = page.sheet.page.value_or("");
        values["##"] = std::to_string(pages.size());
        values["SHEETNAME"] = page.sheet.name.value_or(page.parent ? "" : "Root");
        values["SHEETPATH"] = page.sheetPath;
        if (page.sheet.filePath) {
            values["FILENAME"] = page.sheet.filePath->filename().string();
        } else if (environment.schematicPath) {
            values["FILENAME"] = environment.schematicPath->filename().string();
        }
        addTitleBlock(values, page.document->titleBlock());
        return out.withTextScope(std::move(values));
    }

    SheetStatus sheetStatus(const std::vector<SchematicPage>& pages, std::size_t index, const std::optional<std::string>& variant) {
        SheetStatus out;
        for (std::optional<std::size_t> at = index; at; at = pages[*at].parent) {
            const SchematicPage& page = pages[*at];
            if (!page.placing || !page.parent) {
                continue;
            }
            const schematic::SheetItem& sheet = *page.placing;
            SheetStatus own{sheet.doNotPopulate, !sheet.inBom, !sheet.onBoard, sheet.excludeFromSimulation};
            if (variant) {
                for (const auto& project : sheet.instances) {
                    for (const auto& instance : project.paths) {
                        if (instance.path != pages[*page.parent].sheet.path) {
                            continue;
                        }
                        for (const schematic::Variant& v : instance.variants) {
                            if (v.name == *variant) {
                                applyVariant(own, v);
                            }
                        }
                    }
                }
            }
            out.dnp = out.dnp || own.dnp;
            out.excludeFromBom = out.excludeFromBom || own.excludeFromBom;
            out.excludeFromBoard = out.excludeFromBoard || own.excludeFromBoard;
            out.excludeFromSim = out.excludeFromSim || own.excludeFromSim;
        }
        return out;
    }

    StringMap symbolValues(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment,
                           const SheetStatus& status) {
        return valuesOf(document.librarySymbol(symbol), symbol, sheetPath, environment, status);
    }

    StringMap symbolValues(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
        return valuesOf(nullptr, symbol, sheetPath, environment, {});
    }

    std::optional<std::string> symbolValue(const StringMap& values, const std::string& name) {
        if (const auto exact = values.find(name); exact != values.end()) {
            return exact->second;
        }
        constexpr std::string_view prefix = "PROPERTY.";
        std::string wanted = lowered(name);
        if (lowered(name.substr(0, std::min(name.size(), prefix.size()))) == lowered(std::string(prefix))) {
            wanted = wanted.substr(prefix.size());
            std::ranges::replace(wanted, '_', ' ');
        }
        for (const auto& [key, value] : values) {
            if (lowered(key) == wanted) {
                return value;
            }
        }
        return std::nullopt;
    }

    Environment inSymbolScope(const Environment& environment, const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath,
                              const SheetStatus& status) {
        return symbolScope(environment, symbolValues(document, symbol, sheetPath, environment, status));
    }

    Environment inSymbolScope(const Environment& environment, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
        return symbolScope(environment, symbolValues(symbol, sheetPath, environment));
    }

    Environment inFieldScope(const Environment& environment, const std::vector<schematic::Property>& fields) {
        return environment.withTextScope(fieldsOf(fields));
    }

    std::optional<std::string> schematicCrossReference(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& name) {
        const std::size_t colon = name.find(':');
        if (colon == std::string::npos || crossReferenceDepth >= std::max(environment.textVariableDepth, 0) + 1) {
            return std::nullopt;
        }
        const std::string target = name.substr(0, colon);
        const std::string member = name.substr(colon + 1);
        const auto found = findTarget(pages, environment, target);
        if (!found) {
            return target.starts_with('/') ? "<Unknown reference: " + target + ">" : "<Unresolved: " + target + ">";
        }
        const SchematicPage& page = pages[found->page];
        const StringMap values = symbolValues(*page.document, *found->symbol, page.sheet.path, environment, sheetStatus(pages, found->page, environment.variant));
        const auto value = symbolValue(values, member);
        if (!value) {
            // Its pin-qualified net functions, after its own values.
            if (auto pinNet = symbolPinNet(pages, found->page, *found->symbol, member, environment)) {
                return pinNet;
            }
            return "<Unresolved: " + target + ":" + member + ">";
        }
        const auto key = std::tuple(found->symbol, page.sheet.path, member);
        if (!resolving.insert(key).second) {
            return std::nullopt;
        }
        // Shown in its own place: the asking text's scopes left out.
        Environment own = environment;
        own.textVariables.clear();
        own.textResolvers.clear();
        ++crossReferenceDepth;
        std::string shown = symbolScope(inSheetScope(own, pages, found->page), values).shownText(*value);
        --crossReferenceDepth;
        resolving.erase(key);
        return shown;
    }

    namespace {
        thread_local int connectivityInput = 0;

        std::optional<std::string_view> shapeName(schematic::LabelShape shape) {
            switch (shape) {
                case schematic::LabelShape::Input: return "Input";
                case schematic::LabelShape::Output: return "Output";
                case schematic::LabelShape::Bidirectional: return "Bidirectional";
                case schematic::LabelShape::TriState: return "Tri-State";
                case schematic::LabelShape::Passive: return "Passive";
                default: return std::nullopt;
            }
        }

        /// `NAME(ARG)` split, when NAME is a pin-qualified net function.
        std::optional<std::pair<std::string, std::string>> pinFunction(const std::string& member) {
            for (const char* function : {"NET_NAME", "SHORT_NET_NAME", "NET_CLASS"}) {
                const std::string_view f = function;
                if (member.size() > f.size() + 1 && member.starts_with(f) && member[f.size()] == '(' && member.back() == ')') {
                    return std::pair{std::string(f), member.substr(f.size() + 1, member.size() - f.size() - 2)};
                }
            }
            return std::nullopt;
        }

        std::string pinNetText(const std::string& function, const schematic::ConnectedNet* net, const std::string& local) {
            if (!net) {
                return {};
            }
            if (function == "NET_NAME") {
                return net->name;
            }
            if (function == "NET_CLASS") {
                return net->netClass;
            }
            std::string lower = local.substr(0, 11);
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return lower == "unconnected" ? std::string("NC") : local;
        }

        /// The item index of `symbol` in `document`, if it is there.
        std::optional<std::size_t> indexIn(const Schematic& document, const schematic::SymbolInstanceItem& symbol) {
            const auto& items = document.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (qicad::getIf<schematic::SymbolInstanceItem>(&items[i]) == &symbol) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// The value of `function` for the active pin numbered `number` of
        /// `symbol` on `pages[page]`; none when it has no such pin.
        std::optional<std::string> activePinNet(const std::vector<SchematicPage>& pages, std::size_t page, const schematic::SymbolInstanceItem& symbol,
                                                const std::string& function, const std::string& number, const Environment& environment) {
            const SchematicPage& on = pages[page];
            auto resolved = resolveSymbol(*on.document, symbol, on.sheet.path);
            if (!resolved) {
                return std::nullopt;
            }
            for (std::size_t k = 0; k < resolved->pins.size(); ++k) {
                if (resolved->pins[k].number != number) {
                    continue;
                }
                const schematic::SheetConnections* connections = environment.connectivity ? environment.connectivity->sheet(on.sheet.path) : nullptr;
                const auto item = indexIn(*on.document, symbol);
                if (!connections || !item) {
                    return std::string();
                }
                const auto net = connections->symbolPins.find({*item, k});
                if (net == connections->symbolPins.end()) {
                    return std::string();
                }
                const auto local = connections->symbolPinLocalNames.find({*item, k});
                return pinNetText(function, &environment.connectivity->nets[net->second],
                                  local == connections->symbolPinLocalNames.end() ? std::string() : local->second);
            }
            return std::nullopt;
        }
    }  // namespace

    ConnectivityInputScope::ConnectivityInputScope() { ++connectivityInput; }
    ConnectivityInputScope::~ConnectivityInputScope() { --connectivityInput; }

    StringMap netValues(const schematic::ConnectedNet* net, const std::string& local, std::optional<schematic::LabelShape> shape) {
        StringMap out{{"NET_NAME", net && !connectivityInput ? net->name : std::string()},
                      {"SHORT_NET_NAME", net && !connectivityInput ? local : std::string()},
                      {"NET_CLASS", net && !connectivityInput ? net->netClass : std::string()}};
        if (const auto name = shape ? shapeName(*shape) : std::nullopt) {
            out.emplace("CONNECTION_TYPE", *name);
        }
        return out;
    }

    StringMap unresolvedPinNets(const std::vector<std::string>& numbers) {
        StringMap out;
        for (const auto& number : numbers) {
            for (const char* function : {"NET_NAME", "SHORT_NET_NAME", "NET_CLASS"}) {
                out.emplace(std::string(function) + "(" + number + ")", std::string());
            }
        }
        return out;
    }

    std::optional<std::string> symbolPinNet(const std::vector<SchematicPage>& pages, std::size_t page, const schematic::SymbolInstanceItem& symbol,
                                            const std::string& member, const Environment& environment) {
        const auto function = pinFunction(member);
        if (!function) {
            return std::nullopt;
        }
        if (connectivityInput) {
            return std::string();
        }
        const auto& [name, number] = *function;
        if (auto found = activePinNet(pages, page, symbol, name, number, environment)) {
            return found;
        }
        // Another unit of its definition, placed under the same reference.
        const Schematic& document = *pages[page].document;
        const Symbol* definition = document.librarySymbol(symbol);
        std::optional<std::int64_t> unit;
        if (definition) {
            for (const auto& item : definition->items()) {
                const auto* body = std::get_if<schematic::SymbolBody>(&item);
                const auto unitAndStyle = body ? schematic::bodyUnitAndStyle(*definition, *body) : std::nullopt;
                if (!unitAndStyle || unitAndStyle->first == 0) {
                    continue;
                }
                for (const auto& bodyItem : body->items) {
                    const auto* pin = std::get_if<schematic::LibraryPin>(&bodyItem);
                    // A legacy `~` is an empty number.
                    const std::string stored = pin && pin->number ? pin->number->text.text : std::string();
                    if (pin && pin->number && (stored == "~" && document.version() < 20250318 ? std::string() : stored) == number) {
                        unit = unitAndStyle->first;
                        break;
                    }
                }
                if (unit) {
                    break;
                }
            }
        }
        if (!unit) {
            return "<Unresolved: pin " + number + ">";
        }
        const auto reference = baseReferenceOf(symbol, pages[page].sheet.path);
        for (const std::size_t index : pageNumberOrder(pages)) {
            for (const schematic::Item& item : pages[index].document->items()) {
                const auto* other = qicad::getIf<schematic::SymbolInstanceItem>(&item);
                if (other && baseReferenceOf(*other, pages[index].sheet.path) == reference &&
                    unitOf(*other, pages[index].sheet.path) == *unit) {
                    return activePinNet(pages, index, *other, name, number, environment).value_or(std::string());
                }
            }
        }
        return "<Unit " + unitSuffix(definition, *unit, environment) + " not placed>";
    }

    std::string decodedBraceEscapes(const std::string& text) {
        static constexpr std::pair<std::string_view, std::string_view> escapes[] = {
            {"{slash}", "/"},  {"{backslash}", "\\"}, {"{dblquote}", "\""}, {"{quote}", "'"},   {"{lt}", "<"},
            {"{gt}", ">"},     {"{bar}", "|"},         {"{comma}", ","},      {"{colon}", ":"},   {"{space}", " "},
            {"{dollar}", "$"}, {"{tab}", "\t"},        {"{return}", "\n"},    {"{brace}", "{"},
        };
        if (text.find('{') == std::string::npos) {
            return text;
        }
        std::string out;
        out.reserve(text.size());
        for (std::size_t i = 0; i < text.size();) {
            const bool introduced = i > 0 && std::string_view("$~^_").find(text[i - 1]) != std::string_view::npos;
            bool matched = false;
            if (text[i] == '{' && !introduced) {
                for (const auto& [escape, character] : escapes) {
                    if (std::string_view(text).substr(i, escape.size()) == escape) {
                        out += character;
                        i += escape.size();
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                out += text[i++];
            }
        }
        return out;
    }

}  // namespace qicad::detail

namespace qicad::schematic {

    namespace {

        /// `symbol`'s fields as stored on the use of its sheet at `sheetPath`,
        /// with the overrides of `environment.variant`.
        StringMap storedFields(const SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
            StringMap out;
            for (const Property& property : symbol.properties) {
                out.emplace(property.name, property.text.text);
            }
            // A project saved under another name keeps the old one's records too.
            const std::string project = environment.projectPath ? environment.projectPath->stem().string() : std::string();
            const SymbolSheetInstance* recorded = nullptr;
            bool own = false;
            for (const auto& each : symbol.instances) {
                for (const SymbolSheetInstance& instance : each.paths) {
                    if (instance.path == sheetPath && (!recorded || (!own && each.name == project))) {
                        recorded = &instance;
                        own = each.name == project;
                    }
                }
            }
            if (!recorded) {
                return out;
            }
            for (const Variant& variant : recorded->variants) {
                if (environment.variant && variant.name == *environment.variant) {
                    for (const VariantField& field : variant.fields) {
                        out.insert_or_assign(field.name, field.value);
                    }
                }
            }
            if (recorded->reference) {
                out.insert_or_assign("Reference", *recorded->reference);
            }
            return out;
        }

        /// `environment` for the text of `symbol` on the use of its sheet at
        /// `sheetPath`; none when its schematic has no such sheet.
        std::optional<Environment> scopeOf(const SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
            if (!environment.schematic) {
                return std::nullopt;
            }
            const std::vector<detail::SchematicPage> pages = detail::schematicPages(*environment.schematic, environment);
            const auto page = std::ranges::find_if(pages, [&](const detail::SchematicPage& each) { return each.sheet.path == sheetPath; });
            if (page == pages.end()) {
                return std::nullopt;
            }
            const auto index = static_cast<std::size_t>(page - pages.begin());
            return detail::inSymbolScope(detail::inSheetScope(environment, pages, index), *page->document, symbol, sheetPath,
                                         detail::sheetStatus(pages, index, environment.variant));
        }

    }  // namespace

    std::optional<std::string> SymbolInstanceItem::field(std::string_view name, std::string_view sheetPath, const Environment& environment) const {
        const StringMap stored = storedFields(*this, sheetPath, environment);
        const auto found = stored.find(std::string(name));
        if (found == stored.end()) {
            return std::nullopt;
        }
        if (found->second.contains('{')) {
            if (const auto scope = scopeOf(*this, sheetPath, environment)) {
                return scope->shownText(found->second);
            }
        }
        return found->second;
    }

    std::string SymbolInstanceItem::reference(std::string_view sheetPath, const Environment& environment) const {
        return field("Reference", sheetPath, environment).value_or("");
    }

    ComponentProperties SymbolInstanceItem::componentProperties(std::string_view sheetPath, const Environment& environment) const {
        StringMap fields = storedFields(*this, sheetPath, environment);
        if (std::ranges::any_of(fields, [](const auto& field) { return field.second.contains('{'); })) {
            if (const auto scope = scopeOf(*this, sheetPath, environment)) {
                for (auto& [name, value] : fields) {
                    if (value.contains('{')) {
                        value = scope->shownText(value);
                    }
                }
            }
        }
        const auto found = fields.find("Reference");
        std::string reference = found == fields.end() ? std::string() : found->second;
        return {std::move(reference), std::move(fields)};
    }

}  // namespace qicad::schematic
