/// @file
/// Electrical rule checking of a schematic hierarchy, as `docs/Electrical Rule
/// Checking.md` describes it, on the connection graph its connectivity was
/// derived from (Detail/SchematicGraph.hpp); and Schematic's API for it.
///
/// Where the documents leave a choice open, our conventions are listed with
/// Schematic's API for it (Schematic.hpp).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/Annotation.hpp"
#include "Detail/ElectricalRules.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/SymbolParity.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/WorksheetDrawing.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace detail {

        namespace {

            using erc::Check;
            using schematic::PinElectricalType;
            using schematic::TextKind;

            /// How many items a marker names at most.
            constexpr std::size_t markerItemLimit = 4;

            std::string trimmed(std::string_view text) {
                const auto space = [](char c) {
                    return std::isspace(static_cast<unsigned char>(c)) != 0;
                };
                while (!text.empty() && space(text.front())) {
                    text.remove_prefix(1);
                }
                while (!text.empty() && space(text.back())) {
                    text.remove_suffix(1);
                }
                return std::string(text);
            }

            std::string lowered(std::string_view text) {
                std::string out(text);
                for (char& c : out) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                return out;
            }

            std::string raised(std::string_view text) {
                std::string out(text);
                for (char& c : out) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                return out;
            }

            bool isDigit(char c) {
                return c >= '0' && c <= '9';
            }

            /// Natural order: runs of digits compared by value, the rest by bytes.
            int naturalCompare(std::string_view a, std::string_view b) {
                std::size_t i = 0;
                std::size_t j = 0;
                while (i < a.size() && j < b.size()) {
                    if (isDigit(a[i]) && isDigit(b[j])) {
                        std::size_t ei = i;
                        std::size_t ej = j;
                        while (ei < a.size() && isDigit(a[ei])) {
                            ++ei;
                        }
                        while (ej < b.size() && isDigit(b[ej])) {
                            ++ej;
                        }
                        std::string_view da = a.substr(i, ei - i);
                        std::string_view db = b.substr(j, ej - j);
                        while (da.size() > 1 && da.front() == '0') {
                            da.remove_prefix(1);
                        }
                        while (db.size() > 1 && db.front() == '0') {
                            db.remove_prefix(1);
                        }
                        if (da.size() != db.size()) {
                            return da.size() < db.size() ? -1 : 1;
                        }
                        if (const int c = da.compare(db); c != 0) {
                            return c < 0 ? -1 : 1;
                        }
                        i = ei;
                        j = ej;
                    } else {
                        if (a[i] != b[j]) {
                            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]) ? -1 : 1;
                        }
                        ++i;
                        ++j;
                    }
                }
                if (i < a.size()) {
                    return 1;
                }
                return j < b.size() ? -1 : 0;
            }

            /// Whether `text` matches `pattern`, `*` any run and `?` any one byte.
            bool wildcardMatch(std::string_view pattern, std::string_view text) {
                std::size_t p = 0;
                std::size_t t = 0;
                std::optional<std::size_t> star;
                std::size_t mark = 0;
                while (t < text.size()) {
                    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                        ++p;
                        ++t;
                    } else if (p < pattern.size() && pattern[p] == '*') {
                        star = p++;
                        mark = t;
                    } else if (star) {
                        p = *star + 1;
                        t = ++mark;
                    } else {
                        return false;
                    }
                }
                while (p < pattern.size() && pattern[p] == '*') {
                    ++p;
                }
                return p == pattern.size();
            }

            /// The marker form of an instance path: its UUIDs, the root's first.
            erc::SheetPath uuidPath(std::string_view path) {
                erc::SheetPath out;
                std::size_t start = 0;
                while (start < path.size()) {
                    const std::size_t slash = std::min(path.find('/', start), path.size());
                    if (slash > start) {
                        out.emplace_back(std::string(path.substr(start, slash - start)));
                    }
                    start = slash + 1;
                }
                return out;
            }

            /// The `${...}` references of `text` at its top level, left to right,
            /// each with its braces; a `\` before the `$` keeps one inert.
            std::vector<std::string> references(std::string_view text) {
                std::vector<std::string> out;
                std::size_t i = 0;
                while (i + 1 < text.size()) {
                    if (text[i] == '\\' && text[i + 1] == '$') {
                        i += 2;
                        continue;
                    }
                    if (text[i] == '$' && text[i + 1] == '{') {
                        std::size_t depth = 0;
                        std::size_t j = i + 1;
                        for (; j < text.size(); ++j) {
                            if (text[j] == '{') {
                                ++depth;
                            } else if (text[j] == '}' && --depth == 0) {
                                break;
                            }
                        }
                        if (j >= text.size()) {
                            break;
                        }
                        out.emplace_back(text.substr(i, j - i + 1));
                        i = j + 1;
                        continue;
                    }
                    ++i;
                }
                return out;
            }

            /// Whether `name` is a ground name, as the ground-pin heuristic tells.
            bool groundName(std::string_view name) {
                const std::string upper = raised(name);
                return upper.find("GND") != std::string::npos || upper == "EARTH" || upper.starts_with("EARTH_") || upper == "VSS" || upper == "VSSA";
            }

            /// The length of the SI infix ending just before `end` in `text`, if one
            /// is: `p n µ μ u m L R F k K M G T`, the micro signs in UTF-8.
            std::size_t infixBefore(std::string_view text, std::size_t end) {
                if (end >= 2) {
                    const std::string_view two = text.substr(end - 2, 2);
                    if (two == "\xC2\xB5" || two == "\xCE\xBC") {
                        return 2;
                    }
                }
                if (end >= 1 && std::string_view("pnumLRFkKMGT").find(text[end - 1]) != std::string_view::npos) {
                    return 1;
                }
                return 0;
            }

            /// Whether `units`, trimmed, may follow an SI infix: none, or `F`, `Hz`,
            /// `W`, `V`, `A` or `H` in any case.
            bool infixUnits(std::string_view units) {
                const std::string unit = lowered(trimmed(units));
                return unit.empty() || unit == "f" || unit == "hz" || unit == "w" || unit == "v" || unit == "a" || unit == "h";
            }

            /// The similarity key of a name: trimmed; split at its last digit into a
            /// prefix, a number and units, the number taking digits, points and
            /// commas back from that digit and at most one SI infix (made a point,
            /// and put before the units) where the units allow one; a leading `+`
            /// dropped from the prefix; micro signs in the units made `u`;
            /// lower-cased.  `3V3` is `3v3`; `+3.3V` is `3.3v`; `4k7` is `4.7k`.
            std::string similarityKey(std::string_view name) {
                const std::string text = trimmed(name);
                std::size_t last = text.size();
                while (last > 0 && !isDigit(text[last - 1])) {
                    --last;
                }
                if (last == 0) {
                    return lowered(text.starts_with('+') ? text.substr(1) : text);
                }
                std::string units = text.substr(last);
                std::string number;
                std::size_t start = last;
                bool infixed = false;
                while (start > 0) {
                    const char c = text[start - 1];
                    if (isDigit(c) || c == '.' || c == ',') {
                        number.insert(number.begin(), c);
                        --start;
                        continue;
                    }
                    const std::size_t infix = infixed ? 0 : infixBefore(text, start);
                    if (infix == 0 || !infixUnits(text.substr(last))) {
                        break;
                    }
                    units.insert(0, text.substr(start - infix, infix));
                    number.insert(number.begin(), '.');
                    start -= infix;
                    infixed = true;
                }
                std::string prefix = text.substr(0, start);
                if (prefix.starts_with('+')) {
                    prefix.erase(0, 1);
                }
                for (const std::string_view micro : {std::string_view("\xC2\xB5"), std::string_view("\xCE\xBC")}) {
                    for (std::size_t at = units.find(micro); at != std::string::npos; at = units.find(micro, at + 1)) {
                        units.replace(at, micro.size(), "u");
                    }
                }
                return lowered(prefix + number + units);
            }

            /// The number of units a definition has: its bodies' highest unit, at least one.
            std::int64_t unitCount(const Symbol& definition) {
                std::int64_t out = 1;
                for (const auto& item : definition.items()) {
                    if (const auto* body = std::get_if<schematic::SymbolBody>(&item)) {
                        if (const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body)) {
                            out = std::max(out, unitAndStyle->first);
                        }
                    }
                }
                return out;
            }

            /// The electrical types of unit `unit`'s pins, of every style, and of the pins its units share.
            std::set<PinElectricalType> unitPinTypes(const Symbol& definition, std::int64_t unit) {
                std::set<PinElectricalType> out;
                for (const auto& item : definition.items()) {
                    const auto* body = std::get_if<schematic::SymbolBody>(&item);
                    if (body == nullptr) {
                        continue;
                    }
                    const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body);
                    if (!unitAndStyle || (unitAndStyle->first != unit && unitAndStyle->first != 0)) {
                        continue;
                    }
                    for (const auto& element : body->items) {
                        if (const auto* pin = std::get_if<schematic::LibraryPin>(&element)) {
                            out.insert(pin->type);
                        }
                    }
                }
                return out;
            }

            /// Every pin number of a definition, of every unit and style, and every contact a stacked one expands to.
            std::set<std::string> definitionPinNumbers(const Symbol& definition, std::int64_t version) {
                std::set<std::string> out;
                for (const auto& item : definition.items()) {
                    const auto* body = std::get_if<schematic::SymbolBody>(&item);
                    if (body == nullptr) {
                        continue;
                    }
                    for (const auto& element : body->items) {
                        const auto* pin = std::get_if<schematic::LibraryPin>(&element);
                        if (pin == nullptr || !pin->number) {
                            continue;
                        }
                        const std::string& number = pin->number->text.text;
                        out.insert(number);
                        if (const auto contacts = pinContacts(number, version)) {
                            out.insert(contacts->begin(), contacts->end());
                        }
                    }
                }
                return out;
            }

            /// A footprint library ID as footprint_link_issues first parses it.
            struct FootprintId {
                std::string nickname;
                std::string item;
            };

            /// `id` split at its first colon (all of it the item, with no
            /// nickname, when it has none), each of `< > " \ :`, tab, LF and CR
            /// in the item made `_`.  Nothing makes this parse fail.
            FootprintId parsedFootprintId(std::string_view id) {
                const auto named = symbolLibraries::splitLibraryId(id);
                FootprintId out{named.nickname, named.item};
                for (char& c : out.item) {
                    if (std::string_view("<>\"\\:\t\n\r").find(c) != std::string_view::npos) {
                        c = '_';
                    }
                }
                return out;
            }

            /// The default pin weights, highest first, by matrix type.
            int pinWeight(PinElectricalType type) {
                switch (type) {
                    case PinElectricalType::Free:
                        return 11;
                    case PinElectricalType::Unspecified:
                        return 10;
                    case PinElectricalType::Passive:
                        return 9;
                    case PinElectricalType::OpenCollector:
                        return 8;
                    case PinElectricalType::OpenEmitter:
                        return 7;
                    case PinElectricalType::Input:
                        return 6;
                    case PinElectricalType::TriState:
                        return 5;
                    case PinElectricalType::Bidirectional:
                        return 4;
                    case PinElectricalType::Output:
                        return 3;
                    case PinElectricalType::PowerIn:
                        return 2;
                    case PinElectricalType::PowerOut:
                        return 1;
                    case PinElectricalType::NoConnect:
                        return 0;
                }
                return 0;
            }

            /// A pin matrix pair's classification.
            enum class PairClass {
                Ok,
                Warning,
                Error
            };

            /// Which sheet paths a violation's marker has: the specification's sheet
            /// specificity, and its explicit item paths.
            enum class Paths {
                None,      ///< Of a document whatever its instance: none.
                Specific,  ///< The sheet instance it is on.
                Main,      ///< That, and its main item's.
                Both,      ///< Those, and its auxiliary item's (the main item's when it has one).
            };

            /// The paths a check's markers have, where the check does not say otherwise.
            Paths pathsOf(Check check) {
                switch (check) {
                    case Check::PinMapStalePin:
                    case Check::PinMapDuplicatePad:
                    case Check::PinMapBadPad:
                    case Check::Unannotated:
                    case Check::ExtraUnits:
                    case Check::UnitValueMismatch:
                    case Check::DuplicateReference:
                        return Paths::None;
                    case Check::PinNotConnected:
                    case Check::NoConnectConnected:
                    case Check::HierLabelMismatch:
                    case Check::SingleGlobalLabel:
                    case Check::PinMapUnmappedPin:
                    case Check::MissingUnit:
                    case Check::MissingInputPin:
                    case Check::MissingBidiPin:
                    case Check::MissingPowerPin:
                    case Check::PinNotDriven:
                    case Check::PowerPinNotDriven:
                    case Check::WiredImplicitPower:
                    case Check::GroundPinNotGround:
                    case Check::StackedPinName:
                    case Check::EmptyLabelName:
                    case Check::EmptyPowerValue:
                    case Check::EndpointOffGrid:
                    case Check::UndefinedNetclass:
                    case Check::UnresolvedVariable:
                    case Check::GenericWarning:
                    case Check::GenericError:
                    case Check::LibSymbolIssues:
                    case Check::LibSymbolMismatch:
                    case Check::FootprintLinkIssues:
                    case Check::FootprintFilter:
                    case Check::SimulationModelIssue:
                    case Check::VariantSymbolInvalid:
                    case Check::VariantSymbolIncompatible:
                    case Check::ReferenceSuffixMismatch:
                        return Paths::Main;
                    case Check::DuplicateSheetNames:
                    case Check::FieldNameWhitespace:
                    case Check::MultipleNetNames:
                    case Check::SimilarLabels:
                    case Check::SimilarPower:
                    case Check::SimilarLabelAndPower:
                    case Check::SameLocalGlobalLabel:
                    case Check::SameLocalGlobalPower:
                    case Check::DifferentUnitFootprint:
                    case Check::DifferentUnitNet:
                    case Check::DuplicateSheetSuffix:
                    case Check::DuplicatePins:
                    case Check::PinToPin:
                    case Check::PinToPinError:
                        return Paths::Both;
                    // The rest name their sheet instance only: a marker's naming an
                    // item does not add its path.
                    default:
                        return Paths::Specific;
                }
            }

            /// How a violation's marker is made.
            struct Marking {
                /// Its check's, unless given.
                std::optional<Paths> paths;
                /// The text found, for a text check: as stored.
                std::optional<std::string> child;
            };

            /// Where an item is, as a report gives it: a line's start, else its position.
            Point2d itemPosition(const schematic::Item& item) {
                Point2d out;
                std::visit(
                    [&](const auto& held) {
                        if constexpr (requires { held->points; }) {
                            for (const auto& element : held->points) {
                                if (const auto* point = std::get_if<Point2d>(&element)) {
                                    out = *point;
                                    return;
                                }
                            }
                        } else if constexpr (requires { held->position().position; }) {
                            out = held->position().position;
                        }
                    },
                    item);
                return out;
            }

            /// The explicit text assertions of a text, its warnings before its errors:
            /// each `${ERC_WARNING message}` or `${ERC_ERROR message}` (not escaped by a
            /// `\` before its `$`), its message running to the first closing brace,
            /// as written.
            std::vector<std::pair<Check, std::string>> assertionsOf(std::string_view text) {
                std::vector<std::pair<Check, std::string>> out;
                for (const auto& [keyword, check] :
                     {std::pair{std::string_view("${ERC_WARNING"), Check::GenericWarning}, std::pair{std::string_view("${ERC_ERROR"), Check::GenericError}}) {
                    for (std::size_t at = text.find(keyword); at != std::string_view::npos; at = text.find(keyword, at + 1)) {
                        const std::size_t after = at + keyword.size();
                        if ((at > 0 && text[at - 1] == '\\') || after >= text.size() ||
                            !(text[after] == '}' || std::isspace(static_cast<unsigned char>(text[after])))) {
                            continue;
                        }
                        const std::size_t close = text.find('}', after);
                        if (close == std::string_view::npos) {
                            continue;
                        }
                        out.emplace_back(check, trimmed(text.substr(after, close - after)));
                    }
                }
                return out;
            }

            /// A pin node of a page.
            struct PinAt {
                std::size_t page = 0;
                std::size_t node = 0;

                friend auto operator<=>(const PinAt&, const PinAt&) = default;
            };

            /// Checks a hierarchy against the electrical rules.
            class Checker {
            public:
                explicit Checker(const ErcInputs& inputs) : _in(inputs), _graph(inputs.graph), _pages(inputs.pages) {}

                Result<erc::Report> run() {
                    prepare();
                    const auto& checks = _in.rules.checks;
                    _total = checks.size();
                    tell();
                    using Step = std::pair<std::vector<Check>, void (Checker::*)()>;
                    const bool libraries = _in.environment.symbolLibraries != nullptr;
                    const bool footprints = _in.environment.footprintLibraries != nullptr;
                    std::vector<Step> steps{
                        {{Check::Unannotated, Check::ExtraUnits, Check::UnitValueMismatch, Check::DuplicateReference}, &Checker::annotation},
                        {{Check::DuplicateSheetNames}, &Checker::duplicateSheetNames},
                        {{Check::DuplicateSheetSuffix, Check::ReferenceSuffixMismatch}, &Checker::referenceSuffixes},
                        {{Check::PinMapStalePin, Check::PinMapDuplicatePad}, &Checker::pinMaps},
                        {{Check::MultipleNetNames}, &Checker::multipleNetNames},
                        {{Check::BusToNetConflict}, &Checker::busToNetConflict},
                        {{Check::BusToBusConflict}, &Checker::busToBusConflict},
                        {{Check::NetNotBusMember}, &Checker::netNotBusMember},
                        {{Check::BusDefinitionConflict, Check::BusEntryNeeded}, &Checker::nothing},
                        {{Check::UnconnectedWireEndpoint}, &Checker::unconnectedWireEndpoints},
                        {{Check::NoConnectConnected, Check::NoConnectDangling}, &Checker::noConnectFlags},
                        {{Check::PinNotConnected}, &Checker::pinNotConnected},
                        {{Check::WiredImplicitPower}, &Checker::wiredImplicitPower},
                        {{Check::HierLabelMismatch}, &Checker::hierLabelMismatch},
                        {{Check::LabelDangling, Check::IsolatedPinLabel}, &Checker::labels},
                        {{Check::SingleGlobalLabel}, &Checker::singleGlobalLabel},
                        {{Check::WireDangling}, &Checker::wireDangling},
                        {{Check::DifferentUnitFootprint}, &Checker::differentUnitFootprint},
                        {{Check::MissingUnit, Check::MissingInputPin, Check::MissingBidiPin, Check::MissingPowerPin}, &Checker::missingUnits},
                        {{Check::DifferentUnitNet}, &Checker::differentUnitNet},
                        {{Check::DuplicatePins}, &Checker::duplicatePins},
                        {{Check::PinToPin, Check::PinToPinError}, &Checker::pinToPin},
                        {{Check::PinNotDriven, Check::PowerPinNotDriven}, &Checker::drivers},
                        {{Check::GroundPinNotGround}, &Checker::groundPins},
                        {{Check::StackedPinName}, &Checker::stackedPinNames},
                        {{Check::SimilarLabels, Check::SimilarPower, Check::SimilarLabelAndPower}, &Checker::similarNames},
                        {{Check::SameLocalGlobalLabel, Check::SameLocalGlobalPower}, &Checker::sameLocalGlobal},
                        {{Check::UnresolvedVariable, Check::GenericWarning, Check::GenericError}, &Checker::textVariables},
                        {{Check::FieldNameWhitespace}, &Checker::fieldNames},
                        {{Check::EmptyPowerValue}, &Checker::emptyPowerValues},
                        {{Check::EmptyLabelName}, &Checker::emptyLabelNames},
                        {{Check::NoConnectConnected}, &Checker::noConnectPins},
                        {{Check::FootprintFilter}, &Checker::footprintFilters},
                        {{Check::EndpointOffGrid}, &Checker::endpointsOffGrid},
                        {{Check::FourWayJunction}, &Checker::fourWayJunctions},
                        {{Check::LabelMultipleWires}, &Checker::labelsOnCrossings},
                        {{Check::UndefinedNetclass}, &Checker::undefinedNetClasses},
                    };
                    if (libraries) {
                        steps.push_back({{Check::LibSymbolIssues, Check::LibSymbolMismatch}, &Checker::librarySymbols});
                        steps.push_back({{Check::VariantSymbolInvalid, Check::VariantSymbolIncompatible}, &Checker::variantSymbols});
                    }
                    if (footprints) {
                        steps.push_back({{Check::FootprintLinkIssues}, &Checker::footprintLinks});
                        steps.push_back({{Check::PinMapBadPad}, &Checker::pinMapPads});
                        steps.push_back({{Check::PinMapUnmappedPin}, &Checker::unmappedPins});
                    }
                    std::set<Check> counted;
                    for (const auto& [covered, step] : steps) {
                        if (std::ranges::none_of(covered, [&](Check check) { return runs(check); })) {
                            continue;
                        }
                        if (stopped()) {
                            return std::unexpected(Error{ErrorCode::DocumentChanged, "the schematic changed"});
                        }
                        (this->*step)();
                        for (const Check check : covered) {
                            if (runs(check) && counted.insert(check).second) {
                                ++_checked;
                            }
                        }
                        tell();
                    }
                    // What needs what no file holds, or is not made.
                    for (const auto& [check, reason] : std::initializer_list<std::pair<Check, erc::Unavailability>>{
                             {Check::PinMapBadPad, erc::Unavailability::NeedsFootprintLibraries},
                             {Check::PinMapUnmappedPin, erc::Unavailability::NeedsFootprintLibraries},
                             {Check::FootprintLinkIssues, erc::Unavailability::NeedsFootprintLibraries},
                             {Check::LibSymbolIssues, erc::Unavailability::NeedsSymbolLibraries},
                             {Check::LibSymbolMismatch, erc::Unavailability::NeedsSymbolLibraries},
                             {Check::VariantSymbolInvalid, erc::Unavailability::NeedsSymbolLibraries},
                             {Check::VariantSymbolIncompatible, erc::Unavailability::NeedsSymbolLibraries},
                             {Check::SimulationModelIssue, erc::Unavailability::NeedsSimulator},
                             {Check::LibraryPartNotReleased, erc::Unavailability::NeedsWorkspace},
                         }) {
                        const bool have = reason == erc::Unavailability::NeedsSymbolLibraries      ? libraries
                                          : reason == erc::Unavailability::NeedsFootprintLibraries ? footprints
                                                                                                   : false;
                        if (have) {
                            continue;
                        }
                        if (runs(check)) {
                            _report.skipped.insert({check, reason});
                            if (counted.insert(check).second) {
                                ++_checked;
                            }
                        }
                    }
                    _checked = _total;
                    tell();
                    // Exclusions, marked once everything is found.
                    for (auto& violation : _report.violations) {
                        if (!violation.marker) {
                            continue;
                        }
                        for (const auto& exclusion : _in.rules.exclusions) {
                            if (erc::matches(exclusion, *violation.marker)) {
                                violation.exclusion = exclusion;
                                break;
                            }
                        }
                    }
                    return std::move(_report);
                }

            private:
                const ErcInputs& _in;
                const SchematicGraph& _graph;
                const std::vector<SchematicPage>& _pages;
                erc::Report _report;
                std::size_t _checked = 0;
                std::size_t _total = 0;

                /// Each page's text scope (its sheet's, with the connectivity).
                std::vector<Environment> _scopes;
                std::vector<SheetStatus> _status;
                /// Whether each page is the first use of its document.
                std::vector<bool> _firstUse;
                /// The page placing each page's sheet symbol's item index in its parent.
                std::vector<std::optional<std::size_t>> _placingItem;
                /// Each page's child pages, by the item index of their sheet symbol.
                std::vector<std::map<std::size_t, std::size_t>> _children;
                /// Each page's ports by place, and each node's first port.
                std::vector<std::map<ConnectionPoint, std::vector<std::size_t>>> _portsAt;
                std::vector<std::vector<std::size_t>> _firstPort;
                /// Each page's no-connect flags: item index and place.
                std::vector<std::vector<std::pair<std::size_t, ConnectionPoint>>> _flags;
                /// By global island: its nodes, its claims (synthetic ones included),
                /// whether a no-connect flag is on it.
                std::vector<std::vector<std::size_t>> _nodesOf;
                std::vector<std::vector<std::size_t>> _claimsOf;
                std::vector<bool> _flagged;
                /// By net: its islands, its pins, its claims.
                std::vector<std::vector<std::size_t>> _islandsOfNet;
                std::vector<std::vector<PinAt>> _pinsOfNet;
                std::vector<std::vector<std::size_t>> _claimsOfNet;
                /// The claim (not synthetic) a node makes, by page and node.
                std::vector<std::map<std::size_t, std::size_t>> _claimOfNode;
                /// The first page an island driven by a claim of each document and UUID is on.
                std::map<std::pair<const Schematic*, std::string>, std::size_t> _firstDriven;
                std::map<std::pair<std::size_t, std::size_t>, StringMap> _values;
                /// The pad numbers of each footprint looked up; none for one that cannot be had.
                std::map<std::string, std::optional<std::set<std::string>>> _padsOf;

                // --- the inputs ----------------------------------------------------

                bool runs(Check check) const { return _in.rules.checks.contains(check); }

                bool stopped() const { return _in.stop && _in.stop->load(std::memory_order_relaxed); }

                void tell() {
                    if (_in.progress && *_in.progress) {
                        (*_in.progress)(erc::Progress{_checked, _total, _report});
                    }
                }

                const Schematic& document(std::size_t page) const { return *_pages[page].document; }

                const std::vector<schematic::Item>& itemsOf(std::size_t page) const { return document(page).items(); }

                const std::string& pathOf(std::size_t page) const { return _pages[page].sheet.path; }

                const GraphPage& graphOf(std::size_t page) const { return _graph.pages[page]; }

                const GraphNode& nodeOf(std::size_t page, std::size_t node) const { return _graph.pages[page].nodes[node]; }

                std::size_t islandOf(std::size_t page, std::size_t node) const { return _graph.islandOf(page, node); }

                std::size_t netOf(std::size_t page, std::size_t node) const { return _graph.netOfIsland[islandOf(page, node)]; }

                const std::string& netName(std::size_t net) const { return _graph.connectivity.nets[net].name; }

                const NameClaim& claim(std::size_t index) const { return _graph.claims[index]; }

                const ResolvedPin& pinOf(const PinAt& pin) const {
                    const GraphNode& node = nodeOf(pin.page, pin.node);
                    return graphOf(pin.page).symbols.at(node.item).pins[node.sub];
                }

                const ResolvedSymbol& symbolOf(const PinAt& pin) const { return graphOf(pin.page).symbols.at(nodeOf(pin.page, pin.node).item); }

                bool onPowerSymbol(const PinAt& pin) const {
                    const ResolvedSymbol& symbol = symbolOf(pin);
                    return symbol.definition && symbol.definition->power();
                }

                bool visible(const PinAt& pin) const { return !pinOf(pin).library->hide.value_or(false); }

                const GraphPort& portOf(std::size_t page, std::size_t node) const { return graphOf(page).ports[_firstPort[page][node]]; }

                bool hasPort(std::size_t page, std::size_t node) const { return _firstPort[page][node] != static_cast<std::size_t>(-1); }

                std::string pinUuid(const PinAt& pin) const {
                    const ResolvedPin& resolved = pinOf(pin);
                    if (resolved.placed && resolved.placed->uuid) {
                        return resolved.placed->uuid->str();
                    }
                    return schematicItemUuid(itemsOf(pin.page)[nodeOf(pin.page, pin.node).item]);
                }

                const StringMap& valuesOf(std::size_t page, std::size_t item) {
                    const auto found = _values.find({page, item});
                    if (found != _values.end()) {
                        return found->second;
                    }
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                    return _values.emplace(std::pair{page, item}, symbolValues(document(page), symbol, pathOf(page), _scopes[page], _status[page]))
                        .first->second;
                }

                std::string valueOf(std::size_t page, std::size_t item, const char* name) {
                    const StringMap& values = valuesOf(page, item);
                    const auto found = values.find(name);
                    return found == values.end() ? std::string() : found->second;
                }

                /// The scope of a placed symbol's text.
                Environment symbolScope(std::size_t page, std::size_t item) const {
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                    const TextResolver pinNets = [this, page, symbol = &symbol](const std::string& name) {
                        return symbolPinNet(_pages, page, *symbol, name, _scopes[page]);
                    };
                    return inSymbolScope(_scopes[page].withTextScope({}, pinNets), document(page), symbol, pathOf(page), _status[page]);
                }

                /// A field of a placed symbol, as its symbol shows it; empty without one.
                std::string symbolField(std::size_t page, std::size_t item, std::string_view name) const {
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                    for (const auto& property : symbol.properties) {
                        if (property.name == name) {
                            return symbolScope(page, item).shownText(property.text.text);
                        }
                    }
                    return {};
                }

                /// The scope of a label's text and fields.
                Environment labelScope(std::size_t page, std::size_t item) const {
                    const auto& label = qicad::get<schematic::TextItem>(itemsOf(page)[item]);
                    const schematic::SheetConnections* connections = _graph.connectivity.sheet(pathOf(page));
                    const schematic::ConnectedNet* net = nullptr;
                    std::string local;
                    if (connections) {
                        if (const auto found = connections->items.find(item); found != connections->items.end()) {
                            net = &_graph.connectivity.nets[found->second];
                        }
                        if (const auto found = connections->itemLocalNames.find(item); found != connections->itemLocalNames.end()) {
                            local = found->second;
                        }
                    }
                    const bool typed = label.kind == TextKind::GlobalLabel || label.kind == TextKind::HierarchicalLabel;
                    Environment out = inFieldScope(_scopes[page], label.properties).withTextScope(netValues(net, local, typed ? label.shape : std::nullopt));
                    // A global label supplies its intersheet references; what they
                    // are does not matter here, only that they resolve.
                    return label.kind == TextKind::GlobalLabel ? out.withTextScope(StringMap{{"INTERSHEET_REFS", "?"}}) : out;
                }

                // --- items as a report names them ------------------------------------

                erc::Location at(std::size_t page, const Point2d& point) const { return {pathOf(page), point}; }

                erc::ViolationItem itemAt(std::size_t page, std::size_t index) {
                    const auto& item = itemsOf(page)[index];
                    erc::ViolationItem out;
                    out.sheet = pathOf(page);
                    out.item = index;
                    out.uuid = Uuid(schematicItemUuid(item));
                    out.position = itemPosition(item);
                    if (const auto* wire = qicad::getIf<schematic::WireItem>(&item)) {
                        out.kind = wire->bus ? erc::ItemKind::Bus : erc::ItemKind::Wire;
                        for (const auto& element : wire->points) {
                            if (const auto* point = std::get_if<Point2d>(&element)) {
                                out.end = *point;
                            }
                        }
                    } else if (qicad::getIf<schematic::JunctionItem>(&item)) {
                        out.kind = erc::ItemKind::Junction;
                    } else if (qicad::getIf<schematic::NoConnectItem>(&item)) {
                        out.kind = erc::ItemKind::NoConnect;
                    } else if (qicad::getIf<schematic::BusEntryItem>(&item)) {
                        out.kind = erc::ItemKind::BusEntry;
                    } else if (const auto* text = qicad::getIf<schematic::TextItem>(&item)) {
                        switch (text->kind) {
                            case TextKind::Text:
                                out.kind = erc::ItemKind::Text;
                                break;
                            case TextKind::Label:
                                out.kind = erc::ItemKind::Label;
                                break;
                            case TextKind::GlobalLabel:
                                out.kind = erc::ItemKind::GlobalLabel;
                                break;
                            case TextKind::HierarchicalLabel:
                                out.kind = erc::ItemKind::HierarchicalLabel;
                                break;
                            case TextKind::DirectiveLabel:
                                out.kind = erc::ItemKind::DirectiveLabel;
                                break;
                        }
                        out.text = text->kind == TextKind::Text ? text->text.text : decodedBraceEscapes(text->text.text);
                        if (text->kind == TextKind::DirectiveLabel && !text->properties.empty()) {
                            const auto& field = text->properties.front();
                            out.firstField = std::pair(field.name, labelScope(page, index).shownText(field.text.text));
                        }
                    } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(&item)) {
                        out.kind = erc::ItemKind::TextBox;
                        out.text = box->text.text;
                    } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
                        out.kind = erc::ItemKind::Symbol;
                        out.reference = valueOf(page, index, "Reference");
                        out.baseReference = valueOf(page, index, "SHORT_REFERENCE");
                        out.libraryItem = symbolLibraries::splitLibraryId(symbol->libraryId).item;
                    } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                        out.kind = erc::ItemKind::Sheet;
                        out.reference = sheet->sheetName().value_or(std::string());
                    }
                    if (const schematic::SheetConnections* connections = _graph.connectivity.sheet(out.sheet)) {
                        if (const auto found = connections->items.find(index); found != connections->items.end()) {
                            out.net = netName(found->second);
                        }
                    }
                    return out;
                }

                erc::ViolationItem pinAt(const PinAt& pin) {
                    const GraphNode& node = nodeOf(pin.page, pin.node);
                    const ResolvedPin& resolved = pinOf(pin);
                    erc::ViolationItem out;
                    out.kind = erc::ItemKind::Pin;
                    out.sheet = pathOf(pin.page);
                    out.item = node.item;
                    out.sub = node.sub;
                    out.uuid = Uuid(pinUuid(pin));
                    out.reference = valueOf(pin.page, node.item, "Reference");
                    out.baseReference = valueOf(pin.page, node.item, "SHORT_REFERENCE");
                    out.text = resolved.number;
                    out.name = resolved.name;
                    out.pinType = resolved.type;
                    out.pinShape = resolved.style;
                    out.hidden = resolved.library->hide.value_or(false);
                    out.net = netName(netOf(pin.page, pin.node));
                    if (hasPort(pin.page, pin.node)) {
                        out.position = portOf(pin.page, pin.node).where;
                    }
                    return out;
                }

                erc::ViolationItem sheetPinAt(std::size_t page, std::size_t item, std::size_t index) {
                    const auto& sheet = qicad::get<schematic::SheetItem>(itemsOf(page)[item]);
                    const auto& pin = sheet.pins[index];
                    erc::ViolationItem out;
                    out.kind = erc::ItemKind::SheetPin;
                    out.sheet = pathOf(page);
                    out.item = item;
                    out.sub = index;
                    out.uuid = pin.uuid() ? *pin.uuid() : Uuid(schematicItemUuid(itemsOf(page)[item]));
                    out.reference = sheet.sheetName().value_or(std::string());
                    out.text = decodedBraceEscapes(pin.text.text);
                    out.position = pin.position().position;
                    if (const schematic::SheetConnections* connections = _graph.connectivity.sheet(out.sheet)) {
                        if (const auto found = connections->sheetPins.find({item, index}); found != connections->sheetPins.end()) {
                            out.net = netName(found->second);
                        }
                    }
                    return out;
                }

                erc::ViolationItem nodeAt(std::size_t page, std::size_t index) {
                    const GraphNode& node = nodeOf(page, index);
                    switch (node.kind) {
                        case NodeKind::Pin:
                            return pinAt({page, index});
                        case NodeKind::SheetPin:
                            return sheetPinAt(page, node.item, node.sub);
                        default: {
                            erc::ViolationItem out = itemAt(page, node.item);
                            out.net = netName(netOf(page, index));
                            if (const auto found = _claimOfNode[page].find(index); found != _claimOfNode[page].end()) {
                                out.text = claim(found->second).name;
                            }
                            return out;
                        }
                    }
                }

                erc::ViolationItem claimAt(std::size_t index) { return nodeAt(claim(index).page, claim(index).node); }

                /// A field of the item `owner` of a page: a symbol's, a sheet's or a label's.
                erc::ViolationItem fieldAt(std::size_t page, std::size_t owner, std::size_t index, const schematic::Property& field, std::string shown) {
                    erc::ViolationItem out = itemAt(page, owner);
                    out.kind = erc::ItemKind::Field;
                    out.sub = index;
                    out.name = field.name;
                    out.text = std::move(shown);
                    out.net.clear();
                    out.position = field.position.position;
                    return out;
                }

                /// Report a violation of `check`; its marker from its first location and items.
                void emit(Check check, std::vector<erc::ViolationItem> items, std::vector<erc::Location> locations, erc::Detail detail = erc::NoDetail{},
                          Marking marking = {}) {
                    erc::Violation violation;
                    violation.check = check;
                    violation.severity = _in.rules.checks.at(check);
                    // The pin matrix's classifications report at their own severities.
                    if (check == Check::PinToPin) {
                        violation.severity = Severity::Warning;
                    } else if (check == Check::PinToPinError) {
                        violation.severity = Severity::Error;
                    }
                    const Paths paths = marking.paths.value_or(pathsOf(check));
                    erc::Marker marker;
                    marker.type = erc::markerType(check);
                    if (!locations.empty()) {
                        const ConnectionPoint point = connectionPoint(locations.front().point);
                        marker.xNanometres = point.x * 100;
                        marker.yNanometres = point.y * 100;
                        if (paths != Paths::None) {
                            marker.sheetSpecificPath = uuidPath(locations.front().sheet);
                        }
                    }
                    for (const auto& item : items) {
                        if (marker.items.size() < markerItemLimit && !item.uuid.empty()) {
                            marker.items.push_back(item.uuid);
                        }
                    }
                    // Only an item of the schematic's has a path (not the worksheet's text).
                    const bool named = !items.empty() && !items[0].uuid.empty();
                    if (named && (paths == Paths::Main || paths == Paths::Both)) {
                        marker.mainItemSheetPath = uuidPath(items[0].sheet);
                    }
                    if (named && paths == Paths::Both) {
                        marker.auxItemSheetPath = uuidPath(items[items.size() > 1 ? 1 : 0].sheet);
                    }
                    marker.child = std::move(marking.child);
                    violation.items = std::move(items);
                    violation.locations = std::move(locations);
                    violation.marker = std::move(marker);
                    violation.detail = std::move(detail);
                    _report.violations.push_back(std::move(violation));
                }

                // --- preparing ----------------------------------------------------------

                void prepare() {
                    const std::size_t count = _pages.size();
                    _report.warnings = _in.rules.warnings;
                    const std::vector<std::size_t> walked = projectWalk(_pages);
                    Environment connected = _in.environment;
                    connected.connectivity = &_graph.connectivity;
                    for (std::size_t page = 0; page < count; ++page) {
                        const SchematicSheet& sheet = _pages[page].sheet;
                        _report.sheets.push_back({sheet.path, _pages[page].sheetPath, sheet.page, uuidPath(sheet.path), walked[page]});
                        Environment scope = inSheetScope(_in.environment, _pages, page);
                        scope.connectivity = &_graph.connectivity;
                        _scopes.push_back(std::move(scope));
                        _status.push_back(effectiveStatus(_pages, page, connected, _in.environment.variant));
                    }
                    std::set<const Schematic*> seen;
                    _placingItem.assign(count, std::nullopt);
                    _children.assign(count, {});
                    for (std::size_t page = 0; page < count; ++page) {
                        _firstUse.push_back(seen.insert(_pages[page].document).second);
                        if (const auto parent = _pages[page].parent) {
                            const auto& items = itemsOf(*parent);
                            for (std::size_t i = 0; i < items.size(); ++i) {
                                if (qicad::getIf<schematic::SheetItem>(&items[i]) == _pages[page].placing) {
                                    _placingItem[page] = i;
                                    _children[*parent][i] = page;
                                    break;
                                }
                            }
                        }
                    }
                    const std::size_t islands = _graph.offset.back();
                    _nodesOf.assign(islands, {});
                    _claimsOf.assign(islands, {});
                    _flagged.assign(islands, false);
                    _islandsOfNet.assign(_graph.connectivity.nets.size(), {});
                    _pinsOfNet.assign(_graph.connectivity.nets.size(), {});
                    _claimsOfNet.assign(_graph.connectivity.nets.size(), {});
                    _claimOfNode.assign(count, {});
                    for (std::size_t island = 0; island < islands; ++island) {
                        _islandsOfNet[_graph.netOfIsland[island]].push_back(island);
                    }
                    for (std::size_t page = 0; page < count; ++page) {
                        const GraphPage& graph = graphOf(page);
                        auto& portsAt = _portsAt.emplace_back();
                        auto& firstPort = _firstPort.emplace_back(graph.nodes.size(), static_cast<std::size_t>(-1));
                        for (std::size_t p = 0; p < graph.ports.size(); ++p) {
                            portsAt[graph.ports[p].at].push_back(p);
                            if (firstPort[graph.ports[p].node] == static_cast<std::size_t>(-1)) {
                                firstPort[graph.ports[p].node] = p;
                            }
                        }
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            const std::size_t island = islandOf(page, n);
                            _nodesOf[island].push_back(n);
                            if (graph.nodes[n].kind == NodeKind::Pin) {
                                _pinsOfNet[_graph.netOfIsland[island]].push_back({page, n});
                            }
                        }
                        auto& flags = _flags.emplace_back();
                        const auto& items = itemsOf(page);
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            if (const auto* flag = qicad::getIf<schematic::NoConnectItem>(&items[i])) {
                                const ConnectionPoint point = connectionPoint(flag->position().position);
                                flags.emplace_back(i, point);
                                for (const std::size_t island : islandsAt(page, point)) {
                                    _flagged[island] = true;
                                }
                            }
                        }
                        // Symbols whose definition the cache has not got.
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&items[i]);
                                symbol && !graph.symbols.contains(i) && _firstUse[page]) {
                                _report.warnings.push_back(
                                    {ErrorCode::InvalidValue, "the symbol " + valueOf(page, i, "Reference") + " (" + symbol->libraryId + ") on " +
                                                                  _pages[page].sheetPath + " has no definition, so its pins are not checked"});
                            }
                        }
                    }
                    for (std::size_t c = 0; c < _graph.claims.size(); ++c) {
                        const NameClaim& named = claim(c);
                        _claimsOf[named.island].push_back(c);
                        _claimsOfNet[_graph.netOfIsland[named.island]].push_back(c);
                        if (!named.synthetic) {
                            _claimOfNode[named.page].emplace(named.node, c);
                        }
                    }
                    for (std::size_t island = 0; island < islands; ++island) {
                        if (const auto driver = _graph.islandDriver[island]) {
                            const NameClaim& named = claim(*driver);
                            if (!named.uuid.empty()) {
                                _firstDriven.emplace(std::pair{_pages[named.page].document, named.uuid}, named.page);
                            }
                        }
                    }
                }

                /// The islands of what is at `point` on a page and can connect there: ports
                /// that join, and lines passing through.
                std::set<std::size_t> islandsAt(std::size_t page, const ConnectionPoint& point) const {
                    std::set<std::size_t> out;
                    const GraphPage& graph = graphOf(page);
                    if (const auto found = _portsAt[page].find(point); found != _portsAt[page].end()) {
                        for (const std::size_t p : found->second) {
                            if (graph.ports[p].contact != Contact::Inert) {
                                out.insert(islandOf(page, graph.ports[p].node));
                            }
                        }
                    }
                    for (const auto& segment : graph.segments) {
                        if (onSegment(point, segment.a, segment.b)) {
                            out.insert(islandOf(page, segment.node));
                        }
                    }
                    return out;
                }

                /// Whether a page's island is tested on this page: one with a driver
                /// only on the first page its document's driver is on.
                bool testedHere(std::size_t page, std::size_t island) const {
                    const auto driver = _graph.islandDriver[island];
                    if (!driver || claim(*driver).uuid.empty()) {
                        return true;
                    }
                    const auto found = _firstDriven.find({_pages[page].document, claim(*driver).uuid});
                    return found == _firstDriven.end() || found->second == page;
                }

                bool flagAt(std::size_t page, const ConnectionPoint& point) const {
                    return std::ranges::any_of(_flags[page], [&](const auto& flag) { return flag.second == point; });
                }

                bool isBusName(const std::string& name) const { return busLeaves(name, _graph.aliases).has_value(); }

                /// Whether two pins are equivalent stacked pins: of one placed symbol on
                /// one page, at one place with one name, and of one type or one of them
                /// passive or free.
                bool equivalent(const PinAt& a, const PinAt& b) const {
                    if (a.page != b.page || nodeOf(a.page, a.node).item != nodeOf(b.page, b.node).item) {
                        return false;
                    }
                    const ResolvedPin& pa = pinOf(a);
                    const ResolvedPin& pb = pinOf(b);
                    if (portOf(a.page, a.node).at != portOf(b.page, b.node).at || pa.name != pb.name) {
                        return false;
                    }
                    const auto loose = [](PinElectricalType type) {
                        return type == PinElectricalType::Passive || type == PinElectricalType::Free;
                    };
                    return pa.type == pb.type || loose(pa.type) || loose(pb.type);
                }

                /// How many groups of independent pins `pins` make.
                std::size_t independentGroups(const std::vector<PinAt>& pins) const {
                    std::vector<PinAt> representatives;
                    for (const auto& pin : pins) {
                        if (std::ranges::none_of(representatives, [&](const PinAt& other) { return equivalent(pin, other); })) {
                            representatives.push_back(pin);
                        }
                    }
                    return representatives.size();
                }

                /// The ordinary pins of a net: on no power symbol, of no no-connect type.
                std::vector<PinAt> ordinaryPins(std::size_t net) const {
                    std::vector<PinAt> out;
                    for (const auto& pin : _pinsOfNet[net]) {
                        if (!onPowerSymbol(pin) && pinOf(pin).type != PinElectricalType::NoConnect) {
                            out.push_back(pin);
                        }
                    }
                    return out;
                }

                /// Whether a pin is a power flag: a power output of a local or global power symbol.
                bool powerFlag(const PinAt& pin) const { return onPowerSymbol(pin) && pinOf(pin).type == PinElectricalType::PowerOut; }

                /// Whether a net is a member of a bus: a bus member's name names it, or a bus lists it.
                bool busMember(std::size_t net) const {
                    if (std::ranges::any_of(_claimsOfNet[net], [&](std::size_t c) { return claim(c).synthetic; })) {
                        return true;
                    }
                    const std::string& name = netName(net);
                    return std::ranges::any_of(_graph.connectivity.nets, [&](const schematic::ConnectedNet& other) {
                        return other.bus && std::ranges::find(other.members, name) != other.members.end();
                    });
                }

                bool netFlagged(std::size_t net) const {
                    return std::ranges::any_of(_islandsOfNet[net], [&](std::size_t island) { return _flagged[island]; });
                }

                /// The local island of a global one.
                std::size_t localIsland(std::size_t island) const { return island - _graph.offset[_graph.pageOf(island)]; }

                // --- annotation -----------------------------------------------------------

                /// A symbol on one use of its sheet.
                struct Use {
                    std::size_t page = 0;
                    std::size_t item = 0;
                    std::string base;
                    std::int64_t unit = 1;
                    std::int64_t units = 1;
                    std::string value;
                    const Symbol* definition = nullptr;
                };

                /// The reference of the component the symbol `item` of `page` is, or is a unit of.
                std::string packageReference(std::size_t page, std::size_t item) const {
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                    return _pages[page].packageReferenceOf(symbol, recordedReference(symbol, pathOf(page)));
                }

                /// Every placed symbol with a definition, in page and then document order.
                std::vector<Use> uses() {
                    std::vector<Use> out;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            Use use;
                            use.page = page;
                            use.item = item;
                            use.base = packageReference(page, item);
                            use.unit = resolved.unit;
                            use.definition = resolved.definition;
                            use.units = resolved.definition ? unitCount(*resolved.definition) : 1;
                            use.value = symbolField(page, item, "Value");
                            out.push_back(std::move(use));
                        }
                    }
                    return out;
                }

                static bool annotated(const std::string& base) { return !base.empty() && !base.ends_with('?'); }

                erc::Location symbolLocation(std::size_t page, std::size_t item) const {
                    return at(page, qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]).position().position);
                }

                void annotation() {
                    const std::vector<Use> all = uses();
                    std::vector<AnnotatedUse> seen;
                    for (const auto& use : all) {
                        seen.push_back({use.base, use.unit, use.units, use.value});
                    }
                    for (const auto& finding : annotationFindings(seen)) {
                        if (!runs(finding.check)) {
                            continue;
                        }
                        const Use& a = all[finding.first];
                        std::vector<erc::ViolationItem> items{itemAt(a.page, a.item)};
                        erc::Detail detail = erc::NoDetail{};
                        if (finding.second) {
                            const Use& b = all[*finding.second];
                            items.push_back(itemAt(b.page, b.item));
                            if (finding.check == Check::UnitValueMismatch) {
                                detail = erc::Names{{a.value, b.value}};
                            }
                        }
                        emit(finding.check, std::move(items), {symbolLocation(a.page, a.item)}, std::move(detail));
                    }
                }

                // --- step 1: sheet names and pin maps ------------------------------------

                void duplicateSheetNames() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        std::vector<std::pair<std::size_t, std::string>> names;
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&items[i])) {
                                const std::string shown = inFieldScope(_scopes[page], sheet->properties).shownText(sheet->sheetName().value_or(std::string()));
                                names.emplace_back(i, lowered(shown));
                            }
                        }
                        for (std::size_t a = 0; a < names.size(); ++a) {
                            for (std::size_t b = a + 1; b < names.size(); ++b) {
                                if (names[a].second == names[b].second) {
                                    const auto& first = qicad::get<schematic::SheetItem>(items[names[a].first]);
                                    emit(Check::DuplicateSheetNames, {itemAt(page, names[a].first), itemAt(page, names[b].first)},
                                         {at(page, first.position().position)});
                                }
                            }
                        }
                    }
                }

                /// The sheet symbol placing a page.
                erc::ViolationItem placingItemAt(std::size_t page) { return itemAt(*_pages[page].parent, *_placingItem[page]); }

                /// What is wrong with the references of reused sheets, where the project has their
                /// uses share numbers: two with the same whole suffix, none included, each
                /// against the first with it; and each symbol whose reference was recorded
                /// without its suffix, or is not the number its symbol has on the first use
                /// that shows the same unit.
                void referenceSuffixes() {
                    const Project* project = _in.environment.project;
                    const auto& settings = project ? project->schematicSettings() : std::nullopt;
                    if (!settings || !settings->annotationSettings || !settings->annotationSettings->reusedSheetSuffixes.value_or(false)) {
                        return;
                    }
                    std::map<const Schematic*, std::vector<std::size_t>> uses;
                    std::set<std::pair<const Schematic*, std::string>> seen;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        if (seen.emplace(_pages[page].document, pathOf(page)).second) {
                            uses[_pages[page].document].push_back(page);
                        }
                    }
                    const std::vector<std::size_t> places = pageNumberPlaces(_pages);
                    for (auto& [file, all] : uses) {
                        std::ranges::sort(all, {}, [&places](std::size_t page) { return places[page]; });
                    }
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const std::vector<std::size_t>& all = uses.at(_pages[page].document);
                        if (std::ranges::find(all, page) == all.end()) {
                            continue;
                        }
                        const std::string& suffix = _pages[page].referenceSuffix;
                        if (runs(Check::DuplicateSheetSuffix) && _pages[page].parent && _placingItem[page]) {
                            const std::size_t first = *std::ranges::find_if(all, [&](std::size_t other) { return _pages[other].referenceSuffix == suffix; });
                            if (first != page && _pages[first].parent && _placingItem[first]) {
                                const erc::ViolationItem placing = placingItemAt(page);
                                emit(Check::DuplicateSheetSuffix, {placing, placingItemAt(first)}, {{placing.sheet, placing.position}}, erc::Names{{suffix}});
                            }
                        }
                        if (!runs(Check::ReferenceSuffixMismatch)) {
                            continue;
                        }
                        const std::size_t first = all.front();
                        const auto& items = itemsOf(page);
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&items[i]);
                            if (!symbol) {
                                continue;
                            }
                            const std::string recorded = recordedReference(*symbol, pathOf(page));
                            if (!annotated(recorded)) {
                                continue;
                            }
                            const std::string base = _pages[page].baseOf(*symbol, recorded);
                            if (_pages[page].lacksSuffix(*symbol, recorded)) {
                                emit(Check::ReferenceSuffixMismatch, {itemAt(page, i)}, {symbolLocation(page, i)}, erc::ReferenceMismatch{recorded, suffix});
                                continue;
                            }
                            const std::string original = recordedReference(*symbol, pathOf(first));
                            if (page != first && annotated(original) && !recorded.starts_with('#') && !original.starts_with('#') &&
                                recordedUnit(*symbol, pathOf(page)) == recordedUnit(*symbol, pathOf(first)) &&
                                _pages[first].baseOf(*symbol, original) != base) {
                                emit(Check::ReferenceSuffixMismatch, {itemAt(page, i)}, {symbolLocation(page, i)},
                                     erc::ReferenceMismatch{_pages[page].referenceOf(*symbol, recorded), {}, _pages[first].referenceOf(*symbol, original)});
                            }
                        }
                    }
                }

                /// Whether two of `definition`'s pins have the same number (each stacked
                /// one's contacts counted, when it is valid) in the same style or where
                /// either is common to all styles, whatever their units, but for one
                /// whose duplicate numbers are jumpers.
                static bool clashingPinNumbers(const Symbol& definition, std::int64_t version) {
                    if (definition.duplicatePinNumbersAreJumpers().value_or(false)) {
                        return false;
                    }
                    std::vector<std::pair<std::string, std::int64_t>> seen;
                    for (const auto& item : definition.items()) {
                        const auto* body = std::get_if<schematic::SymbolBody>(&item);
                        if (body == nullptr) {
                            continue;
                        }
                        const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body);
                        const std::int64_t style = unitAndStyle ? unitAndStyle->second : 0;
                        for (const auto& element : body->items) {
                            const auto* pin = std::get_if<schematic::LibraryPin>(&element);
                            if (pin == nullptr || !pin->number) {
                                continue;
                            }
                            const std::string& number = pin->number->text.text;
                            const auto contacts = pinContacts(number, version);
                            for (const auto& contact : contacts ? *contacts : std::vector<std::string>{number}) {
                                if (std::ranges::any_of(seen, [&](const auto& other) {
                                        return other.first == contact && (other.second == style || other.second == 0 || style == 0);
                                    })) {
                                    return true;
                                }
                                seen.emplace_back(contact, style);
                            }
                        }
                    }
                    return false;
                }

                /// Each placed symbol with a cached definition against its library's:
                /// whether the library has it, and whether the cached copy matches it.
                /// A library's symbol is compared with a cached definition once, and
                /// each use of it on each sheet instance reported.
                void librarySymbols() {
                    const SymbolLibraries& libraries = *_in.environment.symbolLibraries;
                    const Project* project = _in.environment.project;
                    const project::SymbolComparison options = project && project->schematicSettings() && project->schematicSettings()->compareSymbols
                                                                  ? *project->schematicSettings()->compareSymbols
                                                                  : project::SymbolComparison{};
                    std::map<std::pair<const Symbol*, std::string>, bool> matched;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            if (resolved.definition == nullptr) {
                                continue;
                            }
                            const std::string& id = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]).libraryId;
                            const auto named = symbolLibraries::splitLibraryId(id);
                            const symbolLibraries::Lookup lookup = libraries.find(id);
                            if (!lookup) {
                                if (runs(Check::LibSymbolIssues)) {
                                    emit(Check::LibSymbolIssues, {itemAt(page, item)}, {symbolLocation(page, item)},
                                         erc::LibrarySymbol{
                                             named.nickname, named.item, std::string(symbolLibraries::to_string(lookup.error().problem)),
                                             lookup.error().message, lookup.error().uri});
                                }
                                continue;
                            }
                            if (!runs(Check::LibSymbolMismatch)) {
                                continue;
                            }
                            auto found = matched.find({resolved.definition, id});
                            if (found == matched.end()) {
                                // A cached definition whose pin numbers clash is left to duplicate_pins.
                                const bool same = clashingPinNumbers(*resolved.definition, document(page).version()) ||
                                                  matchesLibrary(**lookup, *resolved.definition, options);
                                found = matched.emplace(std::pair(resolved.definition, id), same).first;
                            }
                            if (!found->second) {
                                emit(Check::LibSymbolMismatch, {itemAt(page, item)}, {symbolLocation(page, item)},
                                     erc::LibrarySymbol{named.nickname, named.item, {}, {}, {}});
                            }
                        }
                    }
                }

                void pinMaps() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        if (!_firstUse[page]) {
                            continue;
                        }
                        const std::int64_t version = document(page).version();
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            const Symbol* definition = resolved.definition;
                            if (!definition || !definition->pinMaps()) {
                                continue;
                            }
                            const std::set<std::string> numbers = definitionPinNumbers(*definition, version);
                            const auto sameJumperGroup = [&](const std::string& a, const std::string& b) {
                                return std::ranges::any_of(definition->jumperPinGroups(), [&](const StringList& group) {
                                    return std::ranges::find(group, a) != group.end() && std::ranges::find(group, b) != group.end();
                                });
                            };
                            const erc::Location where = symbolLocation(page, item);
                            for (const auto& map : definition->pinMaps()->maps) {
                                if (runs(Check::PinMapStalePin)) {
                                    for (const auto& entry : map.entries) {
                                        if (!numbers.contains(entry.pin)) {
                                            emit(Check::PinMapStalePin, {itemAt(page, item)}, {where}, erc::PinMapEntry{map.name, entry.pin, entry.pad});
                                        }
                                    }
                                }
                                if (runs(Check::PinMapDuplicatePad)) {
                                    std::map<std::string, std::string> pinOfPad;
                                    for (const auto& entry : map.entries) {
                                        for (const auto& pad : pinContacts(entry.pad, version).value_or(std::vector<std::string>{entry.pad})) {
                                            const auto [found, fresh] = pinOfPad.emplace(pad, entry.pin);
                                            if (!fresh && found->second != entry.pin && !sameJumperGroup(found->second, entry.pin)) {
                                                emit(Check::PinMapDuplicatePad, {itemAt(page, item)}, {where}, erc::PinMapEntry{map.name, entry.pin, pad});
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // --- footprint libraries --------------------------------------------------

                /// The instance a placed symbol records for the use of its sheet at `sheetPath`, in any project.
                static const schematic::SymbolSheetInstance* instanceAt(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
                    for (const auto& project : symbol.instances) {
                        for (const auto& instance : project.paths) {
                            if (instance.path == sheetPath) {
                                return &instance;
                            }
                        }
                    }
                    return nullptr;
                }

                /// A placed symbol's Footprint field as its page shows it: the
                /// active variant's value, its text variables expanded.
                std::string assignedFootprint(std::size_t page, std::size_t item) {
                    return symbolScope(page, item).shownText(valueOf(page, item, "Footprint"));
                }

                /// The pin-map override a placed symbol has on a page, before
                /// delegation: the active variant's, if the instance has a record
                /// for it (its own, else the base's), else the base's.
                schematic::PinMapOverride ownOverride(std::size_t page, std::size_t item) const {
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                    schematic::PinMapOverride out = symbol.pinMapOverride.value_or(schematic::PinMapOverride{});
                    const auto& variant = _in.environment.variant;
                    if (const auto* instance = instanceAt(symbol, pathOf(page)); instance && variant) {
                        for (const auto& record : instance->variants) {
                            if (record.name == *variant && record.pinMapOverride) {
                                out = *record.pinMapOverride;
                            }
                        }
                    }
                    return out;
                }

                /// The pin-map override in effect for a placed symbol on a page: a
                /// delegating one on a later unit is unit 1's of the same base
                /// reference (compared without regard to case), the first such
                /// placement in page order; library default when there is
                /// none, or it delegates too, or the symbol is unit 1 itself.
                schematic::PinMapOverride effectiveOverride(std::size_t page, std::size_t item) {
                    schematic::PinMapOverride own = ownOverride(page, item);
                    if (own.mode != schematic::PinMapMode::Delegate) {
                        return own;
                    }
                    const auto found = graphOf(page).symbols.find(item);
                    const std::int64_t unit = found == graphOf(page).symbols.end() ? 1 : found->second.unit;
                    if (unit == 1) {
                        return {};
                    }
                    const std::string base = lowered(packageReference(page, item));
                    for (std::size_t other = 0; other < _pages.size(); ++other) {
                        for (const auto& [index, resolved] : graphOf(other).symbols) {
                            if (resolved.unit != 1 || lowered(packageReference(other, index)) != base) {
                                continue;
                            }
                            schematic::PinMapOverride first = ownOverride(other, index);
                            return first.mode == schematic::PinMapMode::Delegate ? schematic::PinMapOverride{} : first;
                        }
                    }
                    return {};
                }

                /// The distinct nonempty pad numbers of a footprint's pads, but those that are no
                /// part of its component, which no pin is for.
                static std::set<std::string> padNumbers(const Footprint& footprint) {
                    std::set<std::string> out;
                    for (auto pad = footprint.pads(); pad != FootprintPadIterator(); ++pad) {
                        if (!pad->number.empty()) {
                            out.insert(pad->number);
                        }
                    }
                    return out;
                }

                /// The pad numbers of the footprint `libraryId` names; none when it cannot be had.
                std::optional<std::set<std::string>> padsOf(const std::string& libraryId) {
                    const auto found = _padsOf.find(libraryId);
                    if (found != _padsOf.end()) {
                        return found->second;
                    }
                    std::optional<std::set<std::string>> pads;
                    if (const auto lookup = _in.environment.footprintLibraries->find(libraryId)) {
                        pads = padNumbers(**lookup);
                    }
                    return _padsOf.emplace(libraryId, std::move(pads)).first->second;
                }

                /// The last of a definition's pin maps named `name`.
                static const schematic::SymbolPinMap* namedMap(const Symbol& definition, const std::string& name) {
                    const schematic::SymbolPinMap* out = nullptr;
                    if (definition.pinMaps()) {
                        for (const auto& map : definition.pinMaps()->maps) {
                            if (map.name == name) {
                                out = &map;
                            }
                        }
                    }
                    return out;
                }

                /// Each placed symbol's Footprint field, on each use of its sheet:
                /// a library ID whose library the configuration has, enabled, with
                /// the footprint in it.
                void footprintLinks() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        for (std::size_t item = 0; item < items.size(); ++item) {
                            if (!qicad::getIf<schematic::SymbolInstanceItem>(&items[item])) {
                                continue;
                            }
                            const std::string id = assignedFootprint(page, item);
                            if (id.empty()) {
                                continue;
                            }
                            const FootprintId parsed = parsedFootprintId(id);
                            const auto lookup = _in.environment.footprintLibraries->find(id);
                            if (lookup || lookup.error().problem == footprintLibraries::Problem::Unreadable) {
                                continue;
                            }
                            emit(Check::FootprintLinkIssues, {itemAt(page, item)}, {symbolLocation(page, item)},
                                 erc::FootprintLink{
                                     id, parsed.nickname, parsed.item, std::string(footprintLibraries::to_string(lookup.error().problem)),
                                     lookup.error().message, lookup.error().uri});
                        }
                    }
                }

                /// Each placed symbol's footprint associations that bind a pin map,
                /// once for each document: every pad the map names on the
                /// footprint's pads.
                void pinMapPads() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        if (!_firstUse[page]) {
                            continue;
                        }
                        const std::int64_t version = document(page).version();
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            const Symbol* definition = resolved.definition;
                            if (!definition || !definition->associatedFootprints()) {
                                continue;
                            }
                            for (const auto& association : definition->associatedFootprints()->footprints) {
                                if (!association.map) {
                                    continue;
                                }
                                const schematic::SymbolPinMap* map = namedMap(*definition, *association.map);
                                if (map == nullptr) {
                                    continue;
                                }
                                const auto pads = padsOf(association.footprint);
                                if (!pads || pads->empty()) {
                                    continue;
                                }
                                for (const auto& entry : map->entries) {
                                    for (const auto& pad : pinContacts(entry.pad, version).value_or(std::vector<std::string>{entry.pad})) {
                                        if (!pads->contains(pad)) {
                                            emit(Check::PinMapBadPad, {itemAt(page, item)}, {symbolLocation(page, item)},
                                                 erc::FootprintPad{map->name, entry.pin, pad, association.footprint});
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                /// Each connected pin of a placed symbol with footprint associations,
                /// on each use of its sheet: a pad of its assigned footprint that it
                /// maps to, by its override, its map, or its own number.
                void unmappedPins() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        const std::int64_t version = document(page).version();
                        std::map<std::size_t, std::map<std::size_t, std::size_t>> nodeOfPin;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind == NodeKind::Pin) {
                                nodeOfPin[graph.nodes[n].item][graph.nodes[n].sub] = n;
                            }
                        }
                        for (const auto& [item, resolved] : graph.symbols) {
                            const Symbol* definition = resolved.definition;
                            if (!definition || !definition->associatedFootprints() || definition->associatedFootprints()->footprints.empty()) {
                                continue;
                            }
                            const std::string footprint = assignedFootprint(page, item);
                            if (footprint.empty()) {
                                continue;
                            }
                            const auto pads = padsOf(footprint);
                            if (!pads || pads->empty()) {
                                continue;
                            }
                            const schematic::PinMapOverride mapping = effectiveOverride(page, item);
                            const bool identity = mapping.mode == schematic::PinMapMode::Identity;
                            const schematic::SymbolPinMap* map = nullptr;
                            if (!identity) {
                                if (mapping.mode == schematic::PinMapMode::NamedMap) {
                                    map = namedMap(*definition, mapping.map);
                                }
                                if (map == nullptr) {
                                    for (const auto& association : definition->associatedFootprints()->footprints) {
                                        if (association.footprint == footprint) {
                                            map = association.map ? namedMap(*definition, *association.map) : nullptr;
                                            break;
                                        }
                                    }
                                }
                            }
                            const auto explicitlyMapped = [&](const std::string& number) {
                                if (identity) {
                                    return false;
                                }
                                if (std::ranges::any_of(mapping.edits, [&](const schematic::PinMapEdit& edit) { return edit.pin == number; })) {
                                    return true;
                                }
                                return map != nullptr &&
                                       std::ranges::any_of(map->entries, [&](const schematic::SymbolPinMapEntry& entry) { return entry.pin == number; });
                            };
                            const auto pinNodes = nodeOfPin.find(item);
                            for (std::size_t sub = 0; sub < resolved.pins.size(); ++sub) {
                                const ResolvedPin& pin = resolved.pins[sub];
                                if (explicitlyMapped(pin.number) || pinNodes == nodeOfPin.end()) {
                                    continue;
                                }
                                const auto node = pinNodes->second.find(sub);
                                if (node == pinNodes->second.end()) {
                                    continue;
                                }
                                const bool bypass = pin.type == PinElectricalType::NoConnect || pin.type == PinElectricalType::Free;
                                if (!bypass && danglingPin(page, node->second)) {
                                    continue;
                                }
                                if (pads->contains(pin.number)) {
                                    continue;
                                }
                                const auto contacts = pinContacts(pin.number, version);
                                if (contacts && std::ranges::any_of(*contacts, [&](const std::string& contact) { return pads->contains(contact); })) {
                                    continue;
                                }
                                const PinAt at{page, node->second};
                                emit(Check::PinMapUnmappedPin, {pinAt(at)}, {this->at(page, hasPort(page, at.node) ? portOf(page, at.node).where : Point2d{})},
                                     erc::FootprintPad{{}, pin.number, {}, footprint});
                            }
                        }
                    }
                }

                /// Whether nothing closes a pin's connection point: a pin of another
                /// symbol, a label, a sheet pin, a no-connect flag, a junction or a
                /// wire (its end or its length).  Its own symbol's pins, buses, bus
                /// entries and artwork do not.
                bool danglingPin(std::size_t page, std::size_t node) const {
                    const GraphPage& graph = graphOf(page);
                    const std::size_t item = graph.nodes[node].item;
                    const auto closes = [&](const ConnectionPoint& point) {
                        if (flagAt(page, point)) {
                            return true;
                        }
                        if (const auto found = _portsAt[page].find(point); found != _portsAt[page].end()) {
                            for (const std::size_t q : found->second) {
                                const GraphNode& other = graph.nodes[graph.ports[q].node];
                                switch (other.kind) {
                                    case NodeKind::Pin:
                                        if (other.item != item) {
                                            return true;
                                        }
                                        break;
                                    case NodeKind::Wire:
                                    case NodeKind::Junction:
                                    case NodeKind::Label:
                                    case NodeKind::SheetPin:
                                        return true;
                                    case NodeKind::Bus:
                                    case NodeKind::Entry:
                                        break;
                                }
                            }
                        }
                        return std::ranges::any_of(graph.segments,
                                                   [&](const GraphSegment& segment) { return !segment.bus && onSegment(point, segment.a, segment.b); });
                    };
                    for (const auto& port : graph.ports) {
                        if (port.node == node && closes(port.at)) {
                            return false;
                        }
                    }
                    return true;
                }

                // --- variants ------------------------------------------------------------------

                /// A library pin as variant compatibility compares it.
                struct VariantPin {
                    std::int64_t unit = 0;
                    std::int64_t style = 0;
                    std::string number;
                    std::int64_t x = 0;  ///< 100 nm, y down.
                    std::int64_t y = 0;
                    PinElectricalType type = PinElectricalType::Unspecified;
                };

                static std::vector<VariantPin> variantPins(const Symbol& definition) {
                    std::vector<VariantPin> out;
                    for (const auto& element : definition.items()) {
                        const auto* body = std::get_if<schematic::SymbolBody>(&element);
                        if (body == nullptr) {
                            continue;
                        }
                        const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body);
                        for (const auto& item : body->items) {
                            const auto* pin = std::get_if<schematic::LibraryPin>(&item);
                            if (pin == nullptr) {
                                continue;
                            }
                            VariantPin p;
                            p.unit = unitAndStyle ? unitAndStyle->first : 0;
                            p.style = unitAndStyle ? unitAndStyle->second : 0;
                            p.number = pin->number ? pin->number->text.text : std::string();
                            if (pin->at) {
                                p.x = std::llround(pin->at->position.x() * schematicUnitsPerMillimetre);
                                p.y = -std::llround(pin->at->position.y() * schematicUnitsPerMillimetre);
                            }
                            p.type = pin->type;
                            out.push_back(std::move(p));
                        }
                    }
                    return out;
                }

                /// Two for De Morgan, else the declared style names' count, at least one.
                static std::int64_t styleCount(const Symbol& definition) {
                    if (definition.bodyStyles()) {
                        if (definition.bodyStyles()->demorgan) {
                            return 2;
                        }
                        return std::max<std::int64_t>(1, static_cast<std::int64_t>(definition.bodyStyles()->names.size()));
                    }
                    for (const auto& element : definition.items()) {
                        if (const auto* body = std::get_if<schematic::SymbolBody>(&element)) {
                            if (const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body); unitAndStyle && unitAndStyle->second == 2) {
                                return 2;
                            }
                        }
                    }
                    return 1;
                }

                static std::string_view typeKeyword(PinElectricalType type) {
                    switch (type) {
                        case PinElectricalType::Input:
                            return "input";
                        case PinElectricalType::Output:
                            return "output";
                        case PinElectricalType::Bidirectional:
                            return "bidirectional";
                        case PinElectricalType::TriState:
                            return "tri_state";
                        case PinElectricalType::Passive:
                            return "passive";
                        case PinElectricalType::Free:
                            return "free";
                        case PinElectricalType::Unspecified:
                            return "unspecified";
                        case PinElectricalType::PowerIn:
                            return "power_in";
                        case PinElectricalType::PowerOut:
                            return "power_out";
                        case PinElectricalType::OpenCollector:
                            return "open_collector";
                        case PinElectricalType::OpenEmitter:
                            return "open_emitter";
                        case PinElectricalType::NoConnect:
                            return "no_connect";
                    }
                    return "unspecified";
                }

                /// Every incompatibility of `candidate` with `base`, in KiCad's English.
                static std::vector<std::string> incompatibilities(const Symbol& base, const Symbol& candidate) {
                    std::vector<std::string> out;
                    const std::int64_t baseUnits = unitCount(base);
                    const std::int64_t candidateUnits = unitCount(candidate);
                    if (candidateUnits < baseUnits) {
                        out.push_back(std::format("Candidate has {} unit(s), base requires {}", candidateUnits, baseUnits));
                    }
                    const std::int64_t baseStyles = styleCount(base);
                    const std::int64_t candidateStyles = styleCount(candidate);
                    if (baseStyles > 1 && candidateStyles < baseStyles) {
                        out.push_back(std::format("Candidate has {} body style(s), base requires {}", candidateStyles, baseStyles));
                    }
                    const std::vector<VariantPin> basePins = variantPins(base);
                    const std::vector<VariantPin> candidatePins = variantPins(candidate);
                    std::vector<bool> used(candidatePins.size(), false);
                    const auto sameTriple = [](const VariantPin& a, const VariantPin& b) {
                        return a.unit == b.unit && a.style == b.style && a.number == b.number;
                    };
                    const auto samePlace = [](const VariantPin& a, const VariantPin& b) {
                        return a.x == b.x && a.y == b.y;
                    };
                    const auto prefix = [](const VariantPin& p) {
                        return std::format("Unit {}, body style {}: ", p.unit, p.style);
                    };
                    for (const auto& pin : basePins) {
                        std::optional<std::size_t> chosen;
                        for (int pass = 0; pass < 3 && !chosen; ++pass) {
                            for (std::size_t i = 0; i < candidatePins.size(); ++i) {
                                const VariantPin& other = candidatePins[i];
                                if (used[i] || !sameTriple(pin, other)) {
                                    continue;
                                }
                                if ((pass == 0 && samePlace(pin, other) && pin.type == other.type) || (pass == 1 && samePlace(pin, other)) || pass == 2) {
                                    chosen = i;
                                    break;
                                }
                            }
                        }
                        if (!chosen) {
                            out.push_back(prefix(pin) + std::format("pin '{}' not found in candidate", pin.number));
                            continue;
                        }
                        used[*chosen] = true;
                        const VariantPin& other = candidatePins[*chosen];
                        if (!samePlace(pin, other)) {
                            out.push_back(prefix(pin) +
                                          std::format("pin '{}' position mismatch ({},{}) vs ({},{})", pin.number, pin.x, pin.y, other.x, other.y));
                        }
                        if (pin.type != other.type) {
                            out.push_back(prefix(pin) +
                                          std::format("pin '{}' type mismatch ('{}' vs '{}')", pin.number, typeKeyword(pin.type), typeKeyword(other.type)));
                        }
                    }
                    for (std::size_t i = 0; i < candidatePins.size(); ++i) {
                        if (!used[i]) {
                            out.push_back(prefix(candidatePins[i]) + std::format("candidate has extra pin '{}'", candidatePins[i].number));
                        }
                    }
                    return out;
                }

                /// Every symbol override of every variant of each placed symbol's
                /// instance on each use of its sheet: the alternate can be had,
                /// and has the pins of the symbol's cached definition.
                void variantSymbols() {
                    const SymbolLibraries& libraries = *_in.environment.symbolLibraries;
                    std::map<std::pair<const Symbol*, std::string>, std::vector<std::string>> compared;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        for (std::size_t item = 0; item < items.size(); ++item) {
                            const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&items[item]);
                            if (symbol == nullptr) {
                                continue;
                            }
                            const auto* instance = instanceAt(*symbol, pathOf(page));
                            if (instance == nullptr) {
                                continue;
                            }
                            const Symbol* base = document(page).librarySymbol(*symbol);
                            for (const auto& variant : instance->variants) {
                                if (!variant.symbolOverride || *variant.symbolOverride == symbol->libraryId) {
                                    continue;
                                }
                                const std::string& alternate = *variant.symbolOverride;
                                const symbolLibraries::Lookup lookup = libraries.find(alternate);
                                if (!lookup) {
                                    if (runs(Check::VariantSymbolInvalid)) {
                                        emit(Check::VariantSymbolInvalid, {itemAt(page, item)}, {symbolLocation(page, item)},
                                             erc::VariantSymbol{variant.name, alternate});
                                    }
                                    continue;
                                }
                                if (base == nullptr || !runs(Check::VariantSymbolIncompatible)) {
                                    continue;
                                }
                                auto found = compared.find({base, alternate});
                                if (found == compared.end()) {
                                    found = compared.emplace(std::pair(base, alternate), incompatibilities(*base, **lookup)).first;
                                }
                                for (const auto& finding : found->second) {
                                    emit(Check::VariantSymbolIncompatible, {itemAt(page, item)}, {symbolLocation(page, item)},
                                         erc::VariantSymbol{variant.name, alternate, finding});
                                }
                            }
                        }
                    }
                }

                // --- step 2: connectivity ---------------------------------------------------

                /// The claims (not synthetic) on a global island, strongest first.
                std::vector<std::size_t> rankedClaims(std::size_t island) const {
                    std::vector<std::size_t> out;
                    for (const std::size_t c : _claimsOf[island]) {
                        if (!claim(c).synthetic) {
                            out.push_back(c);
                        }
                    }
                    std::ranges::stable_sort(out, [&](std::size_t a, std::size_t b) { return ranksBefore(claim(a), claim(b)); });
                    return out;
                }

                void multipleNetNames() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t local = 0; local < graph.islands; ++local) {
                            const std::size_t island = _graph.offset[page] + local;
                            if (!testedHere(page, island)) {
                                continue;
                            }
                            std::vector<std::size_t> strong = rankedClaims(island);
                            std::erase_if(strong, [&](std::size_t c) { return claim(c).priority > 6; });
                            if (strong.size() < 2) {
                                continue;
                            }
                            const NameClaim& top = claim(strong[0]);
                            for (std::size_t k = 1; k < strong.size(); ++k) {
                                const NameClaim& other = claim(strong[k]);
                                if (other.name != top.name) {
                                    emit(Check::MultipleNetNames, {claimAt(strong[0]), claimAt(strong[k])}, {at(page, portOf(page, other.node).where)},
                                         erc::Names{{top.name, other.name}});
                                    break;
                                }
                            }
                        }
                    }
                }

                /// Items in order of their UUIDs, those without last.
                static void byUuid(std::vector<erc::ViolationItem>& items) {
                    std::ranges::stable_sort(items, [](const erc::ViolationItem& a, const erc::ViolationItem& b) {
                        if (a.uuid.empty() != b.uuid.empty()) {
                            return b.uuid.empty();
                        }
                        return a.uuid.str() < b.uuid.str();
                    });
                }

                /// A page's nodes in order of their items' UUIDs (none last), then of nodes.
                void sortByUuid(std::size_t page, std::vector<std::size_t>& nodes) const {
                    const auto& items = itemsOf(page);
                    std::ranges::stable_sort(nodes, [&](std::size_t a, std::size_t b) {
                        const std::string ua = schematicItemUuid(items[nodeOf(page, a).item]);
                        const std::string ub = schematicItemUuid(items[nodeOf(page, b).item]);
                        if (ua.empty() != ub.empty()) {
                            return ub.empty();
                        }
                        return ua < ub;
                    });
                }

                void busToNetConflict() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t local = 0; local < graph.islands; ++local) {
                            const std::size_t island = _graph.offset[page] + local;
                            if (!testedHere(page, island)) {
                                continue;
                            }
                            std::vector<std::size_t> scalars;
                            std::vector<std::size_t> buses;
                            for (const std::size_t n : _nodesOf[island]) {
                                const NodeKind kind = graph.nodes[n].kind;
                                if (kind == NodeKind::Wire) {
                                    scalars.push_back(n);
                                } else if (kind == NodeKind::Bus) {
                                    buses.push_back(n);
                                } else if (kind == NodeKind::Label) {
                                    if (const auto found = _claimOfNode[page].find(n); found != _claimOfNode[page].end()) {
                                        (isBusName(claim(found->second).name) ? buses : scalars).push_back(n);
                                    }
                                }
                            }
                            if (scalars.empty() || buses.empty()) {
                                continue;
                            }
                            sortByUuid(page, scalars);
                            sortByUuid(page, buses);
                            emit(Check::BusToNetConflict, {nodeAt(page, scalars[0]), nodeAt(page, buses[0])}, {at(page, portOf(page, scalars[0]).where)});
                        }
                    }
                }

                void busToBusConflict() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t local = 0; local < graph.islands; ++local) {
                            const std::size_t island = _graph.offset[page] + local;
                            if (!testedHere(page, island)) {
                                continue;
                            }
                            std::vector<std::size_t> declarations = rankedClaims(island);
                            std::erase_if(declarations, [&](std::size_t c) { return !isBusName(claim(c).name); });
                            if (declarations.size() < 2) {
                                continue;
                            }
                            const NameClaim& canonical = claim(declarations[0]);
                            const auto leaves = *busLeaves(canonical.name, _graph.aliases);
                            const bool vector = vectorMembers(canonical.name).has_value();
                            for (std::size_t k = 1; k < declarations.size(); ++k) {
                                const NameClaim& other = claim(declarations[k]);
                                const auto otherLeaves = *busLeaves(other.name, _graph.aliases);
                                const bool shared =
                                    std::ranges::any_of(otherLeaves, [&](const std::string& leaf) { return std::ranges::find(leaves, leaf) != leaves.end(); });
                                if (vector != vectorMembers(other.name).has_value() || !shared) {
                                    emit(Check::BusToBusConflict, {claimAt(declarations[0]), claimAt(declarations[k])},
                                         {at(page, portOf(page, canonical.node).where)}, erc::Names{{canonical.name, other.name}});
                                    break;
                                }
                            }
                        }
                    }
                }

                void netNotBusMember() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Entry) {
                                continue;
                            }
                            std::optional<std::size_t> busNode;
                            bool wireSide = false;
                            for (const auto& port : graph.ports) {
                                if (port.node != n) {
                                    continue;
                                }
                                if (port.contact == Contact::Inert) {
                                    for (const auto& segment : graph.segments) {
                                        if (segment.bus && !busNode && onSegment(port.at, segment.a, segment.b)) {
                                            busNode = segment.node;
                                        }
                                    }
                                } else {
                                    wireSide = true;
                                }
                            }
                            if (!busNode || !wireSide) {
                                continue;
                            }
                            const std::size_t island = islandOf(page, n);
                            if (!testedHere(page, island)) {
                                continue;
                            }
                            const std::size_t scalar = _graph.netOfIsland[island];
                            const auto driver = _graph.netDriver[scalar];
                            if (!driver || ((claim(*driver).priority == 1 || claim(*driver).priority == 2) && claim(*driver).global)) {
                                continue;
                            }
                            const std::size_t bus = netOf(page, *busNode);
                            const auto& members = _graph.connectivity.nets[bus].members;
                            const bool member = std::ranges::find(members, netName(scalar)) != members.end() ||
                                                std::ranges::any_of(_claimsOfNet[scalar],
                                                                    [&](std::size_t c) { return std::ranges::find(members, claim(c).full) != members.end(); });
                            if (!member) {
                                const auto& entry = qicad::get<schematic::BusEntryItem>(itemsOf(page)[graph.nodes[n].item]);
                                emit(Check::NetNotBusMember, {nodeAt(page, n), nodeAt(page, *busNode)}, {at(page, entry.position().position)},
                                     erc::Names{{netName(scalar), netName(bus)}});
                            }
                        }
                    }
                }

                void nothing() {}

                void unconnectedWireEndpoints() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        std::set<ConnectionPoint> reported;
                        for (const auto& port : graph.ports) {
                            const NodeKind kind = graph.nodes[port.node].kind;
                            if (!((kind == NodeKind::Wire && port.contact == Contact::Wire) ||
                                  (kind == NodeKind::Entry && port.contact == Contact::EntryWire))) {
                                continue;
                            }
                            bool closed = flagAt(page, port.at);  // A no-connect flag closes a wire end.
                            for (const std::size_t q : _portsAt[page].at(port.at)) {
                                closed = closed || (graph.ports[q].node != port.node && compatible(port.contact, graph.ports[q].contact));
                            }
                            for (const auto& segment : graph.segments) {
                                closed = closed || (segment.node != port.node && onSegment(port.at, segment.a, segment.b) &&
                                                    compatible(port.contact, segment.bus ? Contact::Bus : Contact::Wire));
                            }
                            if (closed || !testedHere(page, islandOf(page, port.node)) || !reported.insert(port.at).second) {
                                continue;
                            }
                            emit(Check::UnconnectedWireEndpoint, {nodeAt(page, port.node)}, {at(page, port.where)});
                        }
                    }
                }

                void noConnectFlags() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (const auto& [item, point] : _flags[page]) {
                            const auto& flag = qicad::get<schematic::NoConnectItem>(itemsOf(page)[item]);
                            std::vector<std::size_t> touching;
                            if (const auto found = _portsAt[page].find(point); found != _portsAt[page].end()) {
                                for (const std::size_t p : found->second) {
                                    touching.push_back(graph.ports[p].node);
                                }
                            }
                            bool onBus = false;
                            for (const auto& segment : graph.segments) {
                                if (onSegment(point, segment.a, segment.b)) {
                                    touching.push_back(segment.node);
                                    onBus = onBus || segment.bus;
                                }
                            }
                            // A bus's no-connect is its members', handled apart.
                            if (onBus || std::ranges::any_of(touching, [&](std::size_t n) { return graph.nodes[n].kind == NodeKind::Bus; })) {
                                continue;
                            }
                            const auto hierarchical = [&](std::size_t n) {
                                const GraphNode& node = graph.nodes[n];
                                return node.kind == NodeKind::SheetPin ||
                                       (node.kind == NodeKind::Label &&
                                        qicad::get<schematic::TextItem>(itemsOf(page)[node.item]).kind == TextKind::HierarchicalLabel);
                            };
                            // On an electrical no-connect pin, a hierarchical label or a sheet
                            // pin: as it should be.
                            if (std::ranges::any_of(touching, [&](std::size_t n) {
                                    return hierarchical(n) || (graph.nodes[n].kind == NodeKind::Pin && pinOf({page, n}).type == PinElectricalType::NoConnect);
                                })) {
                                continue;
                            }
                            const std::set<std::size_t> islands = islandsAt(page, point);
                            bool pins = false;
                            bool labels = false;
                            bool ports = false;
                            bool witnesses = false;
                            for (const std::size_t island : islands) {
                                for (const std::size_t n : _nodesOf[island]) {
                                    const NodeKind kind = graph.nodes[n].kind;
                                    if (kind == NodeKind::Pin) {
                                        pins = true;
                                        witnesses = witnesses || (!onPowerSymbol({page, n}) && pinOf({page, n}).type != PinElectricalType::NoConnect);
                                    } else if (hierarchical(n)) {
                                        ports = true;
                                        labels = labels || kind == NodeKind::Label;
                                    } else if (kind == NodeKind::Label) {
                                        labels = true;
                                        witnesses = true;
                                    }
                                }
                            }
                            // An island that ends in the hierarchy, with no ordinary pin and no
                            // local, global or directive label.
                            if (ports && !witnesses) {
                                continue;
                            }
                            const bool first = islands.empty() || testedHere(page, *islands.begin());
                            const erc::Location where = at(page, flag.position().position);
                            if (!pins && !labels) {
                                if (runs(Check::NoConnectDangling) && first) {
                                    emit(Check::NoConnectDangling, {itemAt(page, item)}, {where});
                                }
                                continue;
                            }
                            if (!runs(Check::NoConnectConnected) || !first) {
                                continue;
                            }
                            // Independent ordinary pins, counted over the final component.
                            std::set<std::size_t> nets;
                            for (const std::size_t island : islands) {
                                nets.insert(_graph.netOfIsland[island]);
                            }
                            std::vector<PinAt> ordinary;
                            for (const std::size_t net : nets) {
                                const auto found = ordinaryPins(net);
                                ordinary.insert(ordinary.end(), found.begin(), found.end());
                            }
                            if (independentGroups(ordinary) < 2) {
                                continue;
                            }
                            // A pin at the flag represents them, else the first; then the flag.
                            const auto here =
                                std::ranges::find_if(ordinary, [&](const PinAt& pin) { return pin.page == page && portOf(page, pin.node).at == point; });
                            emit(Check::NoConnectConnected, {pinAt(here != ordinary.end() ? *here : ordinary.front()), itemAt(page, item)}, {where});
                        }
                    }
                }

                void pinNotConnected() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        const auto& items = itemsOf(page);
                        for (std::size_t local = 0; local < graph.islands; ++local) {
                            const std::size_t island = _graph.offset[page] + local;
                            std::vector<PinAt> pins;
                            bool label = false;
                            bool sheetPin = false;
                            for (const std::size_t n : _nodesOf[island]) {
                                const NodeKind kind = graph.nodes[n].kind;
                                if (kind == NodeKind::Pin) {
                                    pins.push_back({page, n});
                                } else if (kind == NodeKind::SheetPin) {
                                    sheetPin = true;
                                } else if (kind == NodeKind::Label &&
                                           qicad::get<schematic::TextItem>(items[graph.nodes[n].item]).kind != TextKind::DirectiveLabel) {
                                    label = true;
                                }
                            }
                            if (pins.empty() || !testedHere(page, island) || _flagged[island]) {
                                continue;
                            }
                            const std::size_t net = _graph.netOfIsland[island];
                            // Power symbols' pins: a contact, and a real counterpart in the net.
                            for (const auto& pin : pins) {
                                if (!onPowerSymbol(pin) || pinOf(pin).type == PinElectricalType::NoConnect) {
                                    continue;
                                }
                                const std::size_t symbolItem = graph.nodes[pin.node].item;
                                const bool contact = std::ranges::any_of(_nodesOf[island], [&](std::size_t n) {
                                    return !(graph.nodes[n].kind == NodeKind::Pin && graph.nodes[n].item == symbolItem);
                                });
                                bool counterpart = !ordinaryPins(net).empty();
                                for (const std::size_t other : _islandsOfNet[net]) {
                                    const std::size_t otherPage = _graph.pageOf(other);
                                    for (const std::size_t n : _nodesOf[other]) {
                                        const GraphNode& node = nodeOf(otherPage, n);
                                        counterpart =
                                            counterpart || (node.kind == NodeKind::Label &&
                                                            qicad::get<schematic::TextItem>(itemsOf(otherPage)[node.item]).kind != TextKind::DirectiveLabel);
                                    }
                                }
                                if (!contact || !counterpart) {
                                    emit(Check::PinNotConnected, {pinAt(pin)}, {at(page, portOf(page, pin.node).where)});
                                }
                            }
                            std::vector<PinAt> ordinary;
                            std::vector<PinAt> witnesses;
                            for (const auto& pin : pins) {
                                if (onPowerSymbol(pin)) {
                                    continue;
                                }
                                witnesses.push_back(pin);
                                const PinElectricalType type = pinOf(pin).type;
                                if (type != PinElectricalType::NoConnect && type != PinElectricalType::Free) {
                                    ordinary.push_back(pin);
                                }
                            }
                            if (ordinary.empty() || label || sheetPin || independentGroups(witnesses) > 1) {
                                continue;
                            }
                            // A driver of hierarchical-label priority or stronger on the final
                            // component, other than a power flag or these pins.
                            const bool driven = std::ranges::any_of(_claimsOfNet[net], [&](std::size_t c) {
                                const NameClaim& named = claim(c);
                                if (named.priority > 6 || named.synthetic) {
                                    return false;
                                }
                                if (nodeOf(named.page, named.node).kind != NodeKind::Pin) {
                                    return true;
                                }
                                const PinAt by{named.page, named.node};
                                return !powerFlag(by) && std::ranges::none_of(witnesses, [&](const PinAt& pin) { return pin == by || equivalent(pin, by); });
                            });
                            if (driven) {
                                continue;
                            }
                            std::ranges::stable_sort(ordinary, [&](const PinAt& a, const PinAt& b) {
                                const auto rank = [&](const PinAt& pin) {
                                    return std::pair{visible(pin) ? 0 : 1, pinOf(pin).type == PinElectricalType::PowerIn ? 0 : 1};
                                };
                                return rank(a) < rank(b);
                            });
                            emit(Check::PinNotConnected, {pinAt(ordinary.front())}, {at(page, portOf(page, ordinary.front().node).where)});
                        }
                        // Sheet pins with nothing at their anchors.
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            const GraphNode& node = graph.nodes[n];
                            const std::size_t island = islandOf(page, n);
                            if (node.kind == NodeKind::SheetPin && _nodesOf[island].size() == 1) {
                                emit(Check::PinNotConnected, {sheetPinAt(page, node.item, node.sub)}, {at(page, portOf(page, n).where)});
                            }
                        }
                        // Hierarchical labels on the root, which has no parent.
                        if (!_pages[page].parent) {
                            for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                                const GraphNode& node = graph.nodes[n];
                                if (node.kind == NodeKind::Label && qicad::get<schematic::TextItem>(items[node.item]).kind == TextKind::HierarchicalLabel) {
                                    emit(Check::PinNotConnected, {nodeAt(page, n)}, {at(page, portOf(page, n).where)}, erc::NoDetail{}, {.paths = Paths::None});
                                }
                            }
                        }
                    }
                }

                void wiredImplicitPower() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Pin) {
                                continue;
                            }
                            const PinAt pin{page, n};
                            if (pinOf(pin).type != PinElectricalType::PowerIn || visible(pin) || onPowerSymbol(pin)) {
                                continue;
                            }
                            const std::size_t island = islandOf(page, n);
                            const bool wired =
                                std::ranges::any_of(_nodesOf[island], [&](std::size_t other) { return graph.nodes[other].kind == NodeKind::Wire; });
                            if (wired) {
                                emit(Check::WiredImplicitPower, {pinAt(pin)}, {at(page, portOf(page, n).where)});
                            }
                        }
                    }
                }

                void hierLabelMismatch() {
                    for (std::size_t child = 0; child < _pages.size(); ++child) {
                        const auto parent = _pages[child].parent;
                        if (!parent || !_placingItem[child]) {
                            continue;
                        }
                        const std::size_t sheetItem = *_placingItem[child];
                        // Each name's first sheet pin, and first hierarchical label.
                        std::map<std::string, std::size_t> pinClaims;
                        std::map<std::string, std::size_t> labelClaims;
                        for (std::size_t c = 0; c < _graph.claims.size(); ++c) {
                            const NameClaim& named = claim(c);
                            if (named.synthetic) {
                                continue;
                            }
                            if (named.page == *parent && named.priority == 7 && nodeOf(*parent, named.node).item == sheetItem) {
                                pinClaims.emplace(named.name, c);
                            } else if (named.page == child && named.priority == 6) {
                                labelClaims.emplace(named.name, c);
                            }
                        }
                        for (const auto& [name, c] : pinClaims) {
                            if (!labelClaims.contains(name)) {
                                emit(Check::HierLabelMismatch, {claimAt(c)}, {at(*parent, portOf(*parent, claim(c).node).where)}, erc::Names{{name}});
                            }
                        }
                        for (const auto& [name, c] : labelClaims) {
                            if (!pinClaims.contains(name)) {
                                emit(Check::HierLabelMismatch, {claimAt(c)}, {at(child, portOf(child, claim(c).node).where)}, erc::Names{{name}});
                            }
                        }
                    }
                }

                void labels() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        const auto& items = itemsOf(page);
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Label) {
                                continue;
                            }
                            const auto& label = qicad::get<schematic::TextItem>(items[graph.nodes[n].item]);
                            const std::size_t island = islandOf(page, n);
                            const bool open = _nodesOf[island].size() == 1;
                            if (label.kind == TextKind::DirectiveLabel) {
                                if (open && !graph.attachedDirectives.contains(n) && runs(Check::LabelDangling)) {
                                    emit(Check::LabelDangling, {nodeAt(page, n)}, {at(page, portOf(page, n).where)});
                                }
                                continue;
                            }
                            if (label.kind == TextKind::HierarchicalLabel && !_pages[page].parent) {
                                continue;
                            }
                            const auto own = _claimOfNode[page].find(n);
                            if (own == _claimOfNode[page].end() || isBusName(claim(own->second).name) || !testedHere(page, island)) {
                                continue;
                            }
                            const std::size_t net = _graph.netOfIsland[island];
                            const std::vector<PinAt> pins = ordinaryPins(net);
                            std::size_t count = independentGroups(pins);
                            std::set<std::pair<std::size_t, std::string>> ports;
                            // Hierarchical ports on its own sheet instance.
                            std::size_t portsHere = 0;
                            for (const std::size_t other : _islandsOfNet[net]) {
                                const std::size_t otherPage = _graph.pageOf(other);
                                for (const std::size_t m : _nodesOf[other]) {
                                    const GraphNode& node = nodeOf(otherPage, m);
                                    if (otherPage == page && m == n) {
                                        continue;
                                    }
                                    if (node.kind == NodeKind::SheetPin) {
                                        ++count;
                                        portsHere += otherPage == page ? 1 : 0;
                                    } else if (node.kind == NodeKind::Label && _pages[otherPage].parent &&
                                               qicad::get<schematic::TextItem>(itemsOf(otherPage)[node.item]).kind == TextKind::HierarchicalLabel) {
                                        const auto found = _claimOfNode[otherPage].find(m);
                                        if (ports.insert({otherPage, found != _claimOfNode[otherPage].end() ? claim(found->second).name : std::string()})
                                                .second) {
                                            ++count;
                                        }
                                        portsHere += otherPage == page ? 1 : 0;
                                    }
                                }
                            }
                            for (const std::size_t c : _claimsOfNet[net]) {
                                if (claim(c).synthetic && claim(c).page != page) {
                                    ++count;
                                }
                            }
                            const bool waived = netFlagged(net);
                            // An orphan: a local label with no pin on its sheet (power symbols'
                            // counted), though the net has several elsewhere, and no hierarchy
                            // routing to explain it.
                            const auto& allPins = _pinsOfNet[net];
                            const std::size_t pinsHere =
                                static_cast<std::size_t>(std::ranges::count_if(allPins, [&](const PinAt& pin) { return pin.page == page; }));
                            const bool routed = portsHere > 1 || (portsHere == 1 && busMember(net));
                            const bool orphan = label.kind == TextKind::Label && pinsHere == 0 && allPins.size() >= 2 && !routed && !waived;
                            const erc::Location where = at(page, portOf(page, n).where);
                            if ((open || count == 0 || orphan) && runs(Check::LabelDangling)) {
                                emit(Check::LabelDangling, {nodeAt(page, n)}, {where});
                            }
                            if (count == 1 && !waived && runs(Check::IsolatedPinLabel)) {
                                emit(Check::IsolatedPinLabel, {nodeAt(page, n)}, {where});
                            }
                        }
                    }
                }

                void singleGlobalLabel() {
                    std::map<std::string, std::vector<std::size_t>> byName;
                    for (std::size_t c = 0; c < _graph.claims.size(); ++c) {
                        if (claim(c).priority == 1 && !claim(c).synthetic) {
                            byName[claim(c).name].push_back(c);
                        }
                    }
                    std::vector<std::size_t> single;
                    for (const auto& [name, list] : byName) {
                        if (list.size() == 1) {
                            single.push_back(list.front());
                        }
                    }
                    std::ranges::sort(single);
                    for (const std::size_t c : single) {
                        emit(Check::SingleGlobalLabel, {claimAt(c)}, {at(claim(c).page, portOf(claim(c).page, claim(c).node).where)});
                    }
                }

                void wireDangling() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t local = 0; local < graph.islands; ++local) {
                            const std::size_t island = _graph.offset[page] + local;
                            const std::size_t net = _graph.netOfIsland[island];
                            if (_graph.netDriver[net] || !_pinsOfNet[net].empty()) {
                                continue;
                            }
                            std::vector<std::pair<erc::ViolationItem, std::size_t>> lines;
                            for (const std::size_t n : _nodesOf[island]) {
                                if (graph.nodes[n].kind == NodeKind::Wire || graph.nodes[n].kind == NodeKind::Entry) {
                                    lines.emplace_back(nodeAt(page, n), n);
                                }
                            }
                            if (lines.empty()) {
                                continue;
                            }
                            // The first four by UUID, marked at the first one's first end.
                            std::ranges::stable_sort(lines, {}, [](const auto& line) { return line.first.uuid.str(); });
                            const erc::Location where = at(page, portOf(page, lines.front().second).where);
                            std::vector<erc::ViolationItem> named;
                            for (std::size_t k = 0; k < lines.size() && k < markerItemLimit; ++k) {
                                named.push_back(std::move(lines[k].first));
                            }
                            emit(Check::WireDangling, std::move(named), {where});
                        }
                    }
                }

                // --- step 3: units ----------------------------------------------------------

                /// Annotated placed symbols by base reference, in page and document order.
                std::map<std::string, std::vector<Use>> components() {
                    std::map<std::string, std::vector<Use>> out;
                    for (auto& use : uses()) {
                        if (annotated(use.base)) {
                            out[use.base].push_back(std::move(use));
                        }
                    }
                    return out;
                }

                void differentUnitFootprint() {
                    for (const auto& [base, list] : components()) {
                        if (list.size() < 2 || list.front().units < 2) {
                            continue;
                        }
                        std::optional<std::pair<const Use*, std::string>> first;
                        for (const auto& use : list) {
                            const std::string footprint = symbolField(use.page, use.item, "Footprint");
                            if (footprint.empty()) {
                                continue;
                            }
                            if (!first) {
                                first.emplace(&use, footprint);
                            } else if (footprint != first->second) {
                                emit(Check::DifferentUnitFootprint, {itemAt(use.page, use.item), itemAt(first->first->page, first->first->item)},
                                     {symbolLocation(use.page, use.item)}, erc::Names{{footprint, first->second}});
                            }
                        }
                    }
                }

                /// A unit's display name: its suffix in a reference, without a separator.
                static std::string unitDisplayName(const Symbol* definition, std::int64_t unit, const Environment& scope) {
                    std::string out = unitSuffix(definition, unit, scope);
                    if (scope.project && scope.project->schematicSettings()) {
                        const std::int64_t separator = scope.project->schematicSettings()->subpartIdSeparator.value_or(0);
                        if (separator > 0 && separator < 128 && out.starts_with(static_cast<char>(separator))) {
                            out.erase(0, 1);
                        }
                    }
                    return out;
                }

                void missingUnits() {
                    for (const auto& [base, list] : components()) {
                        const Use& first = list.front();
                        if (!first.definition || first.units < 2) {
                            continue;
                        }
                        std::set<std::int64_t> placed;
                        for (const auto& use : list) {
                            placed.insert(use.unit);
                        }
                        std::vector<std::int64_t> missing;
                        for (std::int64_t unit = 1; unit <= first.units; ++unit) {
                            if (!placed.contains(unit)) {
                                missing.push_back(unit);
                            }
                        }
                        if (missing.empty()) {
                            continue;
                        }
                        const auto report = [&](Check check, const std::vector<std::int64_t>& units) {
                            if (units.empty() || !runs(check)) {
                                return;
                            }
                            erc::MissingUnits detail;
                            for (std::size_t k = 0; k < units.size() && k < 3; ++k) {
                                detail.units.push_back(unitDisplayName(first.definition, units[k], _scopes[first.page]));
                            }
                            detail.more = units.size() > 3;
                            emit(check, {itemAt(first.page, first.item)}, {symbolLocation(first.page, first.item)}, std::move(detail));
                        };
                        const auto having = [&](PinElectricalType type) {
                            std::vector<std::int64_t> out;
                            for (const std::int64_t unit : missing) {
                                if (unitPinTypes(*first.definition, unit).contains(type)) {
                                    out.push_back(unit);
                                }
                            }
                            return out;
                        };
                        report(Check::MissingUnit, missing);
                        report(Check::MissingInputPin, having(PinElectricalType::Input));
                        report(Check::MissingBidiPin, having(PinElectricalType::Bidirectional));
                        report(Check::MissingPowerPin, having(PinElectricalType::PowerIn));
                    }
                }

                void differentUnitNet() {
                    struct Entry {
                        std::string net;
                        std::string uuid;
                        std::string path;
                        PinAt pin;
                    };

                    std::map<std::pair<std::string, std::string>, std::vector<Entry>> groups;
                    std::vector<std::pair<std::string, std::string>> order;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Pin) {
                                continue;
                            }
                            const PinAt pin{page, n};
                            const ResolvedSymbol& symbol = symbolOf(pin);
                            if (!symbol.definition || unitCount(*symbol.definition) < 2) {
                                continue;
                            }
                            const std::string base = packageReference(page, graph.nodes[n].item);
                            const std::string& net = netName(netOf(page, n));
                            if (!annotated(base) || net.empty()) {
                                continue;
                            }
                            const std::pair key{base, pinOf(pin).number};
                            auto& group = groups[key];
                            if (group.empty()) {
                                order.push_back(key);
                            }
                            group.push_back({net, pinUuid(pin), pathOf(page), pin});
                        }
                    }
                    for (const auto& key : order) {
                        auto list = groups.at(key);
                        std::ranges::sort(list,
                                          [](const Entry& a, const Entry& b) { return std::tie(a.net, a.uuid, a.path) < std::tie(b.net, b.uuid, b.path); });
                        const auto other = std::ranges::find_if(list, [&](const Entry& e) { return e.net != list.front().net; });
                        if (other == list.end()) {
                            continue;
                        }
                        const PinAt& first = list.front().pin;
                        emit(Check::DifferentUnitNet, {pinAt(first), pinAt(other->pin)}, {at(first.page, portOf(first.page, first.node).where)},
                             erc::Names{{list.front().net, other->net}});
                    }
                }

                // --- step 4: pins ------------------------------------------------------------

                void duplicatePins() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        std::map<std::size_t, std::vector<std::size_t>> pinsOfSymbol;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind == NodeKind::Pin) {
                                pinsOfSymbol[graph.nodes[n].item].push_back(n);
                            }
                        }
                        for (const auto& [item, nodes] : pinsOfSymbol) {
                            const ResolvedSymbol& symbol = graph.symbols.at(item);
                            if (symbol.definition && symbol.definition->duplicatePinNumbersAreJumpers().value_or(false)) {
                                continue;
                            }
                            std::map<std::string, std::vector<std::size_t>> byNumber;
                            std::vector<std::string> order;
                            for (const std::size_t n : nodes) {
                                auto& list = byNumber[pinOf({page, n}).number];
                                if (list.empty()) {
                                    order.push_back(pinOf({page, n}).number);
                                }
                                list.push_back(n);
                            }
                            for (const auto& number : order) {
                                const auto& list = byNumber.at(number);
                                bool found = false;
                                for (std::size_t a = 0; a < list.size() && !found; ++a) {
                                    for (std::size_t b = a + 1; b < list.size() && !found; ++b) {
                                        const std::string& na = netName(netOf(page, list[a]));
                                        const std::string& nb = netName(netOf(page, list[b]));
                                        if (na != nb) {
                                            emit(Check::DuplicatePins, {pinAt({page, list[a]}), pinAt({page, list[b]})},
                                                 {at(page, portOf(page, list[a]).where)}, erc::Names{{na, nb}});
                                            found = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                /// A net's pins in the order the pin checks take them: natural
                /// reference, natural number, sheet path, pin UUID.
                std::vector<PinAt> sortedPins(std::size_t net) { return sortedPins(_pinsOfNet[net]); }

                std::vector<PinAt> sortedPins(std::vector<PinAt> pins) {
                    struct Key {
                        std::string reference;
                        std::string number;
                        std::string path;
                        std::string uuid;
                    };

                    std::map<PinAt, Key> keys;
                    for (const auto& pin : pins) {
                        keys[pin] = {valueOf(pin.page, nodeOf(pin.page, pin.node).item, "Reference"), pinOf(pin).number, pathOf(pin.page), pinUuid(pin)};
                    }
                    std::ranges::stable_sort(pins, [&](const PinAt& a, const PinAt& b) {
                        const Key& ka = keys.at(a);
                        const Key& kb = keys.at(b);
                        if (const int c = naturalCompare(ka.reference, kb.reference); c != 0) {
                            return c < 0;
                        }
                        if (const int c = naturalCompare(ka.number, kb.number); c != 0) {
                            return c < 0;
                        }
                        return std::tie(ka.path, ka.uuid) < std::tie(kb.path, kb.uuid);
                    });
                    return pins;
                }

                /// A pair's classification: the matrix's entry for the first pin's type
                /// (in the pins' sorted order) and the second's, directionally.  Any value
                /// but 0 and 1 (2 an error, 3 unconnected) is an error.
                PairClass classify(PinElectricalType first, PinElectricalType second) const {
                    const auto row = static_cast<std::size_t>(erc::pinType(first));
                    const auto column = static_cast<std::size_t>(erc::pinType(second));
                    const int value = static_cast<int>(_in.rules.pinMap[row][column]);
                    return value == 0 ? PairClass::Ok : value == 1 ? PairClass::Warning : PairClass::Error;
                }

                /// Whether pin-matrix findings of a classification are reported: its
                /// check is run and not ignored.
                bool reported(PairClass kind) const {
                    const Check check = kind == PairClass::Warning ? Check::PinToPin : Check::PinToPinError;
                    const auto found = _in.rules.checks.find(check);
                    return kind != PairClass::Ok && found != _in.rules.checks.end() && found->second != Severity::Ignore;
                }

                /// The committed net chains: those of the hierarchy's documents, each once.
                std::vector<const schematic::NetChainItem*> netChains() const {
                    std::vector<const schematic::NetChainItem*> out;
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        if (!_firstUse[page]) {
                            continue;
                        }
                        for (const auto& item : itemsOf(page)) {
                            if (const auto* chain = qicad::getIf<schematic::NetChainItem>(&item)) {
                                out.push_back(chain);
                            }
                        }
                    }
                    return out;
                }

                std::vector<std::size_t> netsNamed(const StringList& names) const {
                    std::vector<std::size_t> out;
                    for (std::size_t net = 0; net < _graph.connectivity.nets.size(); ++net) {
                        if (!_graph.connectivity.nets[net].bus && std::ranges::find(names, netName(net)) != names.end()) {
                            out.push_back(net);
                        }
                    }
                    return out;
                }

                void pinToPin() {
                    for (std::size_t net = 0; net < _graph.connectivity.nets.size(); ++net) {
                        if (_graph.connectivity.nets[net].bus || _pinsOfNet[net].size() < 2) {
                            continue;
                        }
                        const std::vector<PinAt> pins = sortedPins(net);
                        const std::size_t count = pins.size();
                        std::vector<std::vector<PairClass>> pairs(count, std::vector<PairClass>(count, PairClass::Ok));
                        for (std::size_t a = 0; a < count; ++a) {
                            for (std::size_t b = a + 1; b < count; ++b) {
                                if (equivalent(pins[a], pins[b])) {
                                    continue;
                                }
                                const PairClass kind = classify(pinOf(pins[a]).type, pinOf(pins[b]).type);
                                if (reported(kind)) {
                                    pairs[a][b] = pairs[b][a] = kind;
                                }
                            }
                        }
                        std::vector<std::size_t> offending;
                        for (std::size_t a = 0; a < count; ++a) {
                            if (std::ranges::any_of(pairs[a], [](PairClass kind) { return kind != PairClass::Ok; })) {
                                offending.push_back(a);
                            }
                        }
                        std::ranges::stable_sort(offending,
                                                 [&](std::size_t a, std::size_t b) { return pinWeight(pinOf(pins[a]).type) > pinWeight(pinOf(pins[b]).type); });
                        for (const std::size_t source : offending) {
                            std::optional<std::size_t> nearest;
                            double distance = 0.0;
                            std::optional<std::size_t> across;
                            const GraphPort& from = portOf(pins[source].page, pins[source].node);
                            for (std::size_t other = 0; other < count; ++other) {
                                if (pairs[source][other] == PairClass::Ok) {
                                    continue;
                                }
                                if (pins[other].page != pins[source].page) {
                                    across = other;
                                    continue;
                                }
                                const GraphPort& to = portOf(pins[other].page, pins[other].node);
                                const double d = std::hypot(to.where.x() - from.where.x(), to.where.y() - from.where.y());
                                if (!nearest || d < distance) {
                                    nearest = other;
                                    distance = d;
                                }
                            }
                            const std::optional<std::size_t> partner = nearest ? nearest : across;
                            if (!partner) {
                                continue;
                            }
                            const PairClass kind = pairs[source][*partner];
                            for (std::size_t other = 0; other < count; ++other) {
                                pairs[source][other] = pairs[other][source] = PairClass::Ok;
                            }
                            emit(kind == PairClass::Warning ? Check::PinToPin : Check::PinToPinError, {pinAt(pins[source]), pinAt(pins[*partner])},
                                 {at(pins[source].page, from.where)});
                        }
                    }
                    // Net chains: every incompatible pair across their member nets, each
                    // pair in the pins' sorted order.
                    for (const auto* chain : netChains()) {
                        const std::vector<std::size_t> members = netsNamed(chain->nets);
                        for (std::size_t i = 0; i < members.size(); ++i) {
                            for (std::size_t j = i + 1; j < members.size(); ++j) {
                                std::vector<PinAt> both = _pinsOfNet[members[i]];
                                both.insert(both.end(), _pinsOfNet[members[j]].begin(), _pinsOfNet[members[j]].end());
                                both = sortedPins(std::move(both));
                                for (std::size_t a = 0; a < both.size(); ++a) {
                                    for (std::size_t b = a + 1; b < both.size(); ++b) {
                                        const PinAt& pa = both[a];
                                        const PinAt& pb = both[b];
                                        if (netOf(pa.page, pa.node) == netOf(pb.page, pb.node)) {
                                            continue;
                                        }
                                        const PairClass kind = classify(pinOf(pa).type, pinOf(pb).type);
                                        if (reported(kind)) {
                                            emit(kind == PairClass::Warning ? Check::PinToPin : Check::PinToPinError, {pinAt(pa), pinAt(pb)},
                                                 {at(pa.page, portOf(pa.page, pa.node).where)}, erc::NetChain{chain->name});
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                void drivers() {
                    // Nets driven by a power output, for net chains.
                    std::vector<bool> powerDriven(_graph.connectivity.nets.size(), false);
                    for (std::size_t net = 0; net < powerDriven.size(); ++net) {
                        powerDriven[net] =
                            std::ranges::any_of(_pinsOfNet[net], [&](const PinAt& pin) { return pinOf(pin).type == PinElectricalType::PowerOut; });
                    }
                    const auto chains = netChains();
                    for (std::size_t net = 0; net < _graph.connectivity.nets.size(); ++net) {
                        if (_graph.connectivity.nets[net].bus || _pinsOfNet[net].empty()) {
                            continue;
                        }
                        const std::vector<PinAt> pins = sortedPins(net);
                        const auto typed = [&](PinElectricalType type) {
                            return std::ranges::any_of(pins, [&](const PinAt& pin) { return pinOf(pin).type == type; });
                        };
                        const bool power = typed(PinElectricalType::PowerIn);
                        bool driven = false;
                        if (power) {
                            driven = powerDriven[net];
                            for (const auto* chain : chains) {
                                const auto members = netsNamed(chain->nets);
                                if (std::ranges::find(members, net) != members.end()) {
                                    driven = driven || std::ranges::any_of(members, [&](std::size_t other) { return other != net && powerDriven[other]; });
                                }
                            }
                        } else {
                            driven = std::ranges::any_of(pins, [&](const PinAt& pin) {
                                switch (pinOf(pin).type) {
                                    case PinElectricalType::Output:
                                    case PinElectricalType::PowerOut:
                                    case PinElectricalType::Passive:
                                    case PinElectricalType::TriState:
                                    case PinElectricalType::Bidirectional:
                                        return true;
                                    default:
                                        return false;
                                }
                            });
                        }
                        const PinElectricalType needing = power ? PinElectricalType::PowerIn : PinElectricalType::Input;
                        std::vector<PinAt> needy;
                        for (const auto& pin : pins) {
                            if (pinOf(pin).type == needing) {
                                needy.push_back(pin);
                            }
                        }
                        if (driven || needy.empty() || netFlagged(net)) {
                            continue;
                        }
                        const Check check = power ? Check::PowerPinNotDriven : Check::PinNotDriven;
                        if (!runs(check)) {
                            continue;
                        }
                        std::vector<PinAt> reportedPins;
                        if (_in.rules.showAllErrors) {
                            reportedPins = needy;
                            if (!power) {
                                std::vector<PinAt> explicitPins;
                                for (const auto& pin : needy) {
                                    if (!(pinOf(pin).type == PinElectricalType::PowerIn && !visible(pin))) {
                                        explicitPins.push_back(pin);
                                    }
                                }
                                if (!explicitPins.empty()) {
                                    reportedPins = std::move(explicitPins);
                                }
                            }
                        } else if (power) {
                            reportedPins = {needy.front()};
                        } else {
                            const auto shown = std::ranges::find_if(needy, [&](const PinAt& pin) { return visible(pin); });
                            reportedPins = {shown != needy.end() ? *shown : needy.front()};
                        }
                        for (const auto& pin : reportedPins) {
                            emit(check, {pinAt(pin)}, {at(pin.page, portOf(pin.page, pin.node).where)});
                        }
                    }
                }

                // --- step 5: names ----------------------------------------------------------

                void groundPins() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        std::map<std::size_t, std::vector<std::size_t>> powerPins;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Pin) {
                                continue;
                            }
                            const PinElectricalType type = pinOf({page, n}).type;
                            if (type == PinElectricalType::PowerIn || type == PinElectricalType::PowerOut) {
                                powerPins[graph.nodes[n].item].push_back(n);
                            }
                        }
                        for (const auto& [item, nodes] : powerPins) {
                            const auto groundNet = [&](std::size_t n) {
                                const std::size_t net = netOf(page, n);
                                std::string name = netName(net);
                                if (const auto driver = _graph.netDriver[net]) {
                                    name = claim(*driver).name;
                                } else if (const std::size_t slash = name.rfind('/'); slash != std::string::npos) {
                                    name = name.substr(slash + 1);
                                }
                                return !name.empty() && groundName(name);
                            };
                            if (std::ranges::none_of(nodes, groundNet)) {
                                continue;
                            }
                            for (const std::size_t n : nodes) {
                                if (groundName(pinOf({page, n}).name) && !groundNet(n)) {
                                    emit(Check::GroundPinNotGround, {pinAt({page, n})}, {at(page, portOf(page, n).where)},
                                         erc::Names{{netName(netOf(page, n))}});
                                }
                            }
                        }
                    }
                }

                void stackedPinNames() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        const std::int64_t version = document(page).version();
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind == NodeKind::Pin && !pinContacts(pinOf({page, n}).number, version)) {
                                emit(Check::StackedPinName, {pinAt({page, n})}, {at(page, portOf(page, n).where)});
                            }
                        }
                    }
                }

                /// A label or power name a name check compares.
                struct Spelling {
                    std::size_t claim = 0;
                    std::string name;
                    std::string path;
                    std::string uuid;
                    bool power = false;
                    bool local = false;
                };

                std::vector<Spelling> spellings(bool hierarchical) const {
                    std::vector<Spelling> out;
                    for (std::size_t c = 0; c < _graph.claims.size(); ++c) {
                        const NameClaim& named = claim(c);
                        if (named.synthetic || named.name.empty()) {
                            continue;
                        }
                        const bool label = named.priority == 1 || named.priority == 5 || (hierarchical && named.priority == 6);
                        // Power names: of power symbols, and of legacy hidden power pins.
                        const bool power = named.priority == 2 || named.priority == 4;
                        if (label || power) {
                            out.push_back({c, named.name, named.path, named.uuid, power, named.priority == 4 || named.priority == 5});
                        }
                    }
                    return out;
                }

                void similarNames() {
                    // Every instance of every item, in order of sheet path and then UUID.
                    std::vector<Spelling> all = spellings(true);
                    std::ranges::stable_sort(all, [](const Spelling& a, const Spelling& b) { return std::tie(a.path, a.uuid) < std::tie(b.path, b.uuid); });
                    std::vector<std::string> keys;
                    for (const auto& s : all) {
                        keys.push_back(similarityKey(s.name));
                    }
                    for (std::size_t a = 0; a < all.size(); ++a) {
                        for (std::size_t b = a + 1; b < all.size(); ++b) {
                            if (keys[a] != keys[b] || all[a].name == all[b].name) {
                                continue;
                            }
                            const bool localLabels = !all[a].power && !all[b].power && claim(all[a].claim).priority == 5 && claim(all[b].claim).priority == 5;
                            if (localLabels && all[a].path != all[b].path) {
                                continue;
                            }
                            const Check check = all[a].power && all[b].power   ? Check::SimilarPower
                                                : all[a].power || all[b].power ? Check::SimilarLabelAndPower
                                                                               : Check::SimilarLabels;
                            if (!runs(check)) {
                                continue;
                            }
                            const NameClaim& first = claim(all[a].claim);
                            emit(check, {claimAt(all[a].claim), claimAt(all[b].claim)}, {at(first.page, portOf(first.page, first.node).where)},
                                 erc::Names{{all[a].name, all[b].name}});
                        }
                    }
                }

                void sameLocalGlobal() {
                    std::map<std::string, std::pair<std::optional<Spelling>, std::optional<Spelling>>> byName;
                    std::vector<std::string> order;
                    const auto better = [](const Spelling& a, const Spelling& b) {
                        if (a.uuid != b.uuid) {
                            return a.uuid < b.uuid;
                        }
                        return a.path.size() < b.path.size();
                    };
                    for (auto& s : spellings(false)) {
                        auto& [local, global] = byName[s.name];
                        if (!local && !global) {
                            order.push_back(s.name);
                        }
                        auto& slot = s.local ? local : global;
                        if (!slot || better(s, *slot)) {
                            slot = s;
                        }
                    }
                    for (const auto& name : order) {
                        const auto& [local, global] = byName.at(name);
                        if (!local || !global) {
                            continue;
                        }
                        const Check check = local->power && global->power ? Check::SameLocalGlobalPower : Check::SameLocalGlobalLabel;
                        if (!runs(check)) {
                            continue;
                        }
                        // At the global item, which is first.
                        const NameClaim& first = claim(global->claim);
                        emit(check, {claimAt(global->claim), claimAt(local->claim)}, {at(first.page, portOf(first.page, first.node).where)},
                             erc::Names{{name}});
                    }
                }

                // --- step 6: text ------------------------------------------------------------

                /// Whether the text assertions are looked for: only with unresolved
                /// variables, and not when those are ignored.
                bool asserting() const {
                    const auto found = _in.rules.checks.find(Check::UnresolvedVariable);
                    return found != _in.rules.checks.end() && found->second != Severity::Ignore;
                }

                /// Check one text, as stored, shown in `scope`: its assertions, else its
                /// first unresolved reference.  `child` locates a field's assertions
                /// within its owner; a field's unresolved reference names its owner only
                /// (the item's UUID), and other texts are not located by their text.
                void checkText(const std::string& text, const Environment& scope, const std::function<erc::ViolationItem()>& item, const erc::Location& where,
                               const std::optional<std::string>& child) {
                    if (text.find("${") == std::string::npos) {
                        return;
                    }
                    const auto assertions = assertionsOf(text);
                    if (asserting()) {
                        for (const auto& [check, message] : assertions) {
                            if (runs(check)) {
                                emit(check, {item()}, {where}, erc::Assertion{message}, {.child = child});
                            }
                        }
                    }
                    if (!assertions.empty()) {
                        return;
                    }
                    for (const auto& reference : references(text)) {
                        if (scope.shownText(reference).find("${") != std::string::npos) {
                            emit(Check::UnresolvedVariable, {item()}, {where}, erc::UnresolvedReference{reference});
                            return;
                        }
                    }
                }

                void textVariables() {
                    if (!runs(Check::UnresolvedVariable)) {
                        return;  // Assertions are processed only with it.
                    }
                    worksheetText();
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        const Environment& scope = _scopes[page];
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            const auto& item = items[i];
                            if (const auto* text = qicad::getIf<schematic::TextItem>(&item)) {
                                const erc::Location where = at(page, text->position().position);
                                if (text->kind == TextKind::Text) {
                                    checkText(text->text.text, scope, [&] { return itemAt(page, i); }, where, std::nullopt);
                                    continue;
                                }
                                // A label's fields are located by their text, as stored.
                                const Environment label = labelScope(page, i);
                                if (text->kind != TextKind::DirectiveLabel) {
                                    checkText(decodedBraceEscapes(text->text.text), label, [&] { return itemAt(page, i); }, where, std::nullopt);
                                }
                                for (std::size_t k = 0; k < text->properties.size(); ++k) {
                                    const auto& field = text->properties[k];
                                    checkText(
                                        field.text.text, label, [&] { return fieldAt(page, i, k, field, field.text.text); }, at(page, field.position.position),
                                        field.text.text);
                                }
                            } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(&item)) {
                                checkText(box->text.text, scope, [&] { return itemAt(page, i); }, at(page, box->position().position), std::nullopt);
                            } else if (const auto* table = qicad::getIf<schematic::TableItem>(&item)) {
                                for (std::size_t k = 0; k < table->cells.size(); ++k) {
                                    const auto& cell = table->cells[k];
                                    const auto named = [&] {
                                        erc::ViolationItem out = itemAt(page, i);
                                        out.kind = erc::ItemKind::TableCell;
                                        out.sub = k;
                                        if (const std::int64_t columns = table->columnCount.value_or(1); columns > 0) {
                                            const auto column = static_cast<std::int64_t>(k) % columns;
                                            const auto row = static_cast<std::int64_t>(k) / columns;
                                            out.firstField =
                                                std::pair(std::string(1, static_cast<char>('A' + column % 26)) + std::to_string(row), std::string());
                                        }
                                        out.text = cell.text.text;
                                        out.position = cell.position().position;
                                        if (cell.uuid()) {
                                            out.uuid = *cell.uuid();
                                        }
                                        return out;
                                    };
                                    checkText(cell.text.text, scope, named, at(page, cell.position().position), std::nullopt);
                                }
                            } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
                                const Environment own = symbolScope(page, i);
                                for (std::size_t k = 0; k < symbol->properties.size(); ++k) {
                                    const auto& field = symbol->properties[k];
                                    checkText(
                                        field.text.text, own, [&] { return fieldAt(page, i, k, field, field.text.text); }, at(page, field.position.position),
                                        field.text.text);
                                }
                                if (const auto found = graphOf(page).symbols.find(i); found != graphOf(page).symbols.end()) {
                                    const ResolvedSymbol& resolved = found->second;
                                    for (std::size_t k = 0; k < resolved.items.size(); ++k) {
                                        const auto* bodyText = qicad::getIf<schematic::TextItem>(resolved.items[k]);
                                        if (bodyText == nullptr) {
                                            continue;
                                        }
                                        const Point2d placed = geo::transformPoint(resolved.matrix, bodyText->position().position);
                                        const auto named = [&] {
                                            erc::ViolationItem out = itemAt(page, i);
                                            out.kind = erc::ItemKind::LibraryText;
                                            out.sub = k;
                                            out.text = bodyText->text.text;
                                            out.position = placed;
                                            return out;
                                        };
                                        // Named by its symbol's UUID, and not located by its text.
                                        checkText(bodyText->text.text, own, named, at(page, placed), std::nullopt);
                                    }
                                }
                            } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                                const Environment fields = inFieldScope(scope, sheet->properties);
                                for (std::size_t k = 0; k < sheet->properties.size(); ++k) {
                                    const auto& field = sheet->properties[k];
                                    checkText(
                                        field.text.text, fields, [&] { return fieldAt(page, i, k, field, field.text.text); }, at(page, field.position.position),
                                        field.text.text);
                                }
                                const auto child = _children[page].find(i);
                                const Environment& pinScope = child != _children[page].end() ? _scopes[child->second] : scope;
                                const schematic::SheetConnections* connections = _graph.connectivity.sheet(pathOf(page));
                                for (std::size_t k = 0; k < sheet->pins.size(); ++k) {
                                    const auto& pin = sheet->pins[k];
                                    const schematic::ConnectedNet* net = nullptr;
                                    std::string local;
                                    if (connections) {
                                        if (const auto found = connections->sheetPins.find({i, k}); found != connections->sheetPins.end()) {
                                            net = &_graph.connectivity.nets[found->second];
                                        }
                                        if (const auto found = connections->sheetPinLocalNames.find({i, k}); found != connections->sheetPinLocalNames.end()) {
                                            local = found->second;
                                        }
                                    }
                                    checkText(
                                        decodedBraceEscapes(pin.text.text), pinScope.withTextScope(netValues(net, local, pin.shape)),
                                        [&] { return sheetPinAt(page, i, k); }, at(page, pin.position().position), std::nullopt);
                                }
                            }
                        }
                    }
                }

                /// The worksheet's text on each page, its variables the page's, where the
                /// worksheet can be read.
                void worksheetText() {
                    auto worksheet = schematicWorksheet(_in.environment);
                    if (!worksheet) {
                        _report.warnings.push_back(
                            {worksheet.error().code, "the worksheet could not be read, so its text was not checked: " + worksheet.error().message});
                        return;
                    }
                    if (!*worksheet) {
                        return;
                    }
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto paper = paperSize(document(page).pageSetup());
                        if (!paper) {
                            continue;
                        }
                        Environment scope = worksheetScope(_in.environment, _pages, page);
                        scope.connectivity = &_graph.connectivity;
                        for (const auto& text : worksheetTexts(**worksheet, *paper, static_cast<std::int64_t>(page + 1))) {
                            const auto named = [&] {
                                erc::ViolationItem out;
                                out.kind = erc::ItemKind::WorksheetText;
                                out.sheet = pathOf(page);
                                out.item = text.item;
                                out.sub = static_cast<std::size_t>(text.copy);
                                out.text = text.text;
                                out.position = text.position;
                                return out;
                            };
                            // No item of the schematic's: on its page, at its place.
                            checkText(text.text, scope, named, at(page, text.position), std::nullopt);
                        }
                    }
                }

                void fieldNames() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            const std::vector<schematic::Property>* fields = nullptr;
                            if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&items[i])) {
                                fields = &symbol->properties;
                            } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&items[i])) {
                                fields = &sheet->properties;
                            }
                            if (fields == nullptr) {
                                continue;
                            }
                            for (std::size_t k = 0; k < fields->size(); ++k) {
                                const auto& field = (*fields)[k];
                                if (trimmed(field.name) != field.name) {
                                    emit(Check::FieldNameWhitespace, {fieldAt(page, i, k, field, field.text.text)}, {at(page, field.position.position)});
                                }
                            }
                        }
                    }
                }

                void emptyPowerValues() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            if (!resolved.definition || !resolved.definition->power() ||
                                std::ranges::none_of(resolved.pins, [](const ResolvedPin& pin) { return pin.type == PinElectricalType::PowerIn; })) {
                                continue;
                            }
                            const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(itemsOf(page)[item]);
                            std::string value;
                            for (const auto& property : symbol.properties) {
                                if (property.name == "Value") {
                                    value = symbolScope(page, item).shownText(decodedBraceEscapes(property.text.text));
                                    break;
                                }
                            }
                            if (trimmed(value).empty()) {
                                emit(Check::EmptyPowerValue, {itemAt(page, item)}, {symbolLocation(page, item)});
                            }
                        }
                    }
                }

                void emptyLabelNames() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            const auto* label = qicad::getIf<schematic::TextItem>(&items[i]);
                            if (label &&
                                (label->kind == TextKind::Label || label->kind == TextKind::GlobalLabel || label->kind == TextKind::HierarchicalLabel) &&
                                trimmed(label->text.text).empty()) {
                                emit(Check::EmptyLabelName, {itemAt(page, i)}, {at(page, label->position().position)});
                            }
                        }
                    }
                }

                void noConnectPins() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        std::map<ConnectionPoint, std::pair<std::vector<std::size_t>, std::vector<std::size_t>>> found;
                        std::vector<ConnectionPoint> order;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind != NodeKind::Pin || pinOf({page, n}).type != PinElectricalType::NoConnect || !hasPort(page, n)) {
                                continue;
                            }
                            const ConnectionPoint point = portOf(page, n).at;
                            auto& [pins, others] = found[point];
                            if (pins.empty()) {
                                order.push_back(point);
                            }
                            pins.push_back(n);
                        }
                        for (const auto& point : order) {
                            auto& [pins, others] = found.at(point);
                            const auto add = [&](std::size_t n) {
                                const GraphNode& node = graph.nodes[n];
                                if (node.kind == NodeKind::Pin && (pinOf({page, n}).type == PinElectricalType::NoConnect || powerFlag({page, n}))) {
                                    return;  // Other no-connect pins, and power flags.
                                }
                                if (std::ranges::find(others, n) == others.end()) {
                                    others.push_back(n);
                                }
                            };
                            for (const std::size_t p : _portsAt[page].at(point)) {
                                add(graph.ports[p].node);
                            }
                            for (const auto& segment : graph.segments) {
                                if (onSegment(point, segment.a, segment.b)) {
                                    add(segment.node);
                                }
                            }
                            if (others.empty()) {
                                continue;
                            }
                            // Up to three of the pins, then the other contacts, by UUID: four
                            // in all, one at least of the others.
                            std::vector<erc::ViolationItem> offending;
                            for (const std::size_t n : pins) {
                                offending.push_back(pinAt({page, n}));
                            }
                            std::vector<erc::ViolationItem> contacts;
                            for (const std::size_t n : others) {
                                contacts.push_back(nodeAt(page, n));
                            }
                            byUuid(offending);
                            byUuid(contacts);
                            offending.resize(std::min(offending.size(), markerItemLimit - 1));
                            for (auto& contact : contacts) {
                                if (offending.size() < markerItemLimit) {
                                    offending.push_back(std::move(contact));
                                }
                            }
                            emit(Check::NoConnectConnected, std::move(offending), {at(page, portOf(page, pins.front()).where)}, erc::NoDetail{},
                                 {.paths = Paths::Specific});
                        }
                    }
                }

                // --- step 7: the rest --------------------------------------------------------

                void footprintFilters() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        for (const auto& [item, resolved] : graphOf(page).symbols) {
                            if (!resolved.definition) {
                                continue;
                            }
                            std::vector<std::string> filters;
                            for (const auto& element : resolved.definition->items()) {
                                const auto* property = std::get_if<schematic::Property>(&element);
                                if (property == nullptr || property->name != "ki_fp_filters") {
                                    continue;
                                }
                                std::string current;
                                for (const char c : property->text.text + " ") {
                                    if (std::isspace(static_cast<unsigned char>(c))) {
                                        if (!current.empty()) {
                                            filters.push_back(lowered(current));
                                        }
                                        current.clear();
                                    } else {
                                        current += c;
                                    }
                                }
                            }
                            if (filters.empty()) {
                                continue;
                            }
                            const std::string footprint = lowered(symbolField(page, item, "Footprint"));
                            if (footprint.empty()) {
                                continue;
                            }
                            const std::size_t colon = footprint.find(':');
                            const std::string name = colon == std::string::npos ? footprint : footprint.substr(colon + 1);
                            const bool matched = std::ranges::any_of(filters, [&](const std::string& filter) {
                                return wildcardMatch(filter, filter.find(':') != std::string::npos ? footprint : name);
                            });
                            if (!matched) {
                                emit(Check::FootprintFilter, {itemAt(page, item)}, {symbolLocation(page, item)});
                            }
                        }
                    }
                }

                void endpointsOffGrid() {
                    const auto grid = static_cast<std::int64_t>(std::llround(_in.rules.connectionGrid * schematicUnitsPerMillimetre));
                    if (grid <= 0) {
                        return;
                    }
                    const auto off = [&](const ConnectionPoint& p) {
                        return p.x % grid != 0 || p.y % grid != 0;
                    };
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        if (!_firstUse[page]) {
                            continue;
                        }
                        const GraphPage& graph = graphOf(page);
                        std::map<std::size_t, std::vector<std::size_t>> pinsOfSymbol;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            const NodeKind kind = graph.nodes[n].kind;
                            if (kind == NodeKind::Wire || kind == NodeKind::Bus) {
                                for (const auto& port : graph.ports) {
                                    if (port.node == n && off(port.at)) {
                                        emit(Check::EndpointOffGrid, {nodeAt(page, n)}, {at(page, port.where)});
                                        break;
                                    }
                                }
                            } else if (kind == NodeKind::Entry) {
                                for (const auto& port : graph.ports) {
                                    if (port.node == n && off(port.at)) {
                                        emit(Check::EndpointOffGrid, {nodeAt(page, n)}, {at(page, port.where)});
                                    }
                                }
                            } else if (kind == NodeKind::Pin && pinOf({page, n}).type != PinElectricalType::NoConnect && off(portOf(page, n).at)) {
                                pinsOfSymbol[graph.nodes[n].item].push_back(n);
                            }
                        }
                        for (const auto& [item, nodes] : pinsOfSymbol) {
                            const std::size_t lowest = *std::ranges::min_element(nodes, {}, [&](std::size_t n) { return pinUuid({page, n}); });
                            emit(Check::EndpointOffGrid, {pinAt({page, lowest})}, {at(page, portOf(page, lowest).where)});
                        }
                    }
                }

                void fourWayJunctions() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        for (const auto& [point, ports] : _portsAt[page]) {
                            std::map<std::size_t, std::size_t> symbolPin;
                            std::vector<std::size_t> lines;
                            for (const std::size_t p : ports) {
                                const std::size_t n = graph.ports[p].node;
                                const NodeKind kind = graph.nodes[n].kind;
                                if (kind == NodeKind::Wire || kind == NodeKind::Bus) {
                                    lines.push_back(n);
                                } else if (kind == NodeKind::Pin) {
                                    const auto [found, fresh] = symbolPin.emplace(graph.nodes[n].item, n);
                                    if (!fresh) {
                                        const auto rank = [&](std::size_t m) {
                                            return std::pair{visible({page, m}) ? 0 : 1, pinUuid({page, m})};
                                        };
                                        if (rank(n) < rank(found->second)) {
                                            found->second = n;
                                        }
                                    }
                                }
                            }
                            if (symbolPin.size() + lines.size() < 4) {
                                continue;
                            }
                            // The pins by UUID, then the lines by UUID, four at most.
                            std::vector<erc::ViolationItem> named;
                            for (const auto& [item, n] : symbolPin) {
                                named.push_back(pinAt({page, n}));
                            }
                            byUuid(named);
                            std::vector<erc::ViolationItem> ends;
                            for (const std::size_t n : lines) {
                                ends.push_back(nodeAt(page, n));
                            }
                            byUuid(ends);
                            named.insert(named.end(), std::make_move_iterator(ends.begin()), std::make_move_iterator(ends.end()));
                            named.resize(std::min(named.size(), markerItemLimit));
                            emit(Check::FourWayJunction, std::move(named), {at(page, graph.ports[ports.front()].where)});
                        }
                    }
                }

                void labelsOnCrossings() {
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const GraphPage& graph = graphOf(page);
                        std::map<ConnectionPoint, std::vector<std::size_t>> labelsAt;
                        for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                            if (graph.nodes[n].kind == NodeKind::Label && hasPort(page, n)) {
                                labelsAt[portOf(page, n).at].push_back(n);
                            }
                        }
                        for (auto& [point, labelNodes] : labelsAt) {
                            std::vector<std::size_t> lines;
                            for (const auto& segment : graph.segments) {
                                if (onSegment(point, segment.a, segment.b) && point != segment.a && point != segment.b &&
                                    std::ranges::find(lines, segment.node) == lines.end()) {
                                    lines.push_back(segment.node);
                                }
                            }
                            if (lines.size() < 2) {
                                continue;
                            }
                            sortByUuid(page, labelNodes);
                            sortByUuid(page, lines);
                            // The label with the lowest UUID, then three of the lines at most.
                            std::vector<erc::ViolationItem> named{nodeAt(page, labelNodes.front())};
                            for (std::size_t k = 0; k < lines.size() && named.size() < markerItemLimit; ++k) {
                                named.push_back(nodeAt(page, lines[k]));
                            }
                            emit(Check::LabelMultipleWires, std::move(named), {at(page, portOf(page, labelNodes.front()).where)});
                        }
                    }
                }

                void undefinedNetClasses() {
                    std::set<std::string> defined{"Default"};
                    if (_in.environment.project && _in.environment.project->netSettings()) {
                        for (const auto& netClass : _in.environment.project->netSettings()->classes) {
                            defined.insert(netClass.name);
                        }
                    }
                    // The `Netclass` fields of labels, symbols and sheets.
                    for (std::size_t page = 0; page < _pages.size(); ++page) {
                        const auto& items = itemsOf(page);
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            const std::vector<schematic::Property>* fields = nullptr;
                            std::optional<Environment> scope;
                            if (const auto* label = qicad::getIf<schematic::TextItem>(&items[i]); label && label->kind != TextKind::Text) {
                                fields = &label->properties;
                                scope = inFieldScope(_scopes[page], label->properties);
                            } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&items[i])) {
                                fields = &symbol->properties;
                                scope = symbolScope(page, i);
                            } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&items[i])) {
                                fields = &sheet->properties;
                                scope = inFieldScope(_scopes[page], sheet->properties);
                            }
                            if (fields == nullptr) {
                                continue;
                            }
                            for (std::size_t k = 0; k < fields->size(); ++k) {
                                const auto& field = (*fields)[k];
                                if (field.name != "Netclass") {
                                    continue;
                                }
                                const std::string name = scope->shownText(field.text.text);
                                if (!name.empty() && !defined.contains(name)) {
                                    emit(Check::UndefinedNetclass, {fieldAt(page, i, k, field, name)}, {at(page, field.position.position)}, erc::Names{{name}});
                                }
                            }
                        }
                    }
                }
            };

        }  // namespace

        Result<erc::Report> checkElectricalRules(const ErcInputs& inputs) {
            try {
                return Checker(inputs).run();
            } catch (const std::exception& e) {
                return std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
            }
        }

        Result<erc::Report> JobTraits<schematic::JobKind::ElectricalRules>::run(const JobRun<erc::Report>& job, const SchematicSnapshot& snapshot,
                                                                                const SchematicGraph& graph) {
            const erc::RuleSet rules = snapshot.root->electricalRules(snapshot.environment);
            auto report = checkElectricalRules({snapshot.pages, graph, snapshot.environment, rules, job.stop, nullptr});
            if (report) {
                report->job = std::make_shared<const ErcJob>(ErcJob{job.tag.revision});
            }
            return report;
        }

    }  // namespace detail

    namespace {

        /// A check asked for directly: what it reads, held for another thread.
        struct ErcRequest {
            std::shared_ptr<const detail::SchematicSnapshot> snapshot;
            std::shared_ptr<const erc::RuleSet> rules;
            std::uint64_t revision = 0;
            std::vector<Error> warnings;
        };

        ErcRequest ercRequest(const Schematic& schematic, std::uint64_t revision, erc::RuleSet rules, std::optional<Environment> environment) {
            Environment inputs = environment ? std::move(*environment) : Environment{};
            auto project = inputs.project ? std::make_shared<const Project>(*inputs.project) : nullptr;
            inputs.project = project.get();
            ErcRequest out;
            Environment shown = inputs;
            shown.schematic = &schematic;
            const auto pages = detail::byPageNumber(detail::schematicPages(
                schematic, shown,
                [&](const std::string& parentPath, const Error& error) {
                    out.warnings.push_back({error.code, detail::unreadSheetName(parentPath) + " could not be read, so is not checked: " + error.message});
                },
                &out.warnings));
            out.snapshot = detail::schematicSnapshot(schematic, pages, inputs, std::move(project));
            out.rules = std::make_shared<const erc::RuleSet>(std::move(rules));
            out.revision = revision;
            return out;
        }

        Result<erc::Report> checkRequest(const ErcRequest& request, const erc::ProgressCallback& progress) {
            const detail::SchematicSnapshot& snapshot = *request.snapshot;
            auto graph = detail::schematicGraph(snapshot.pages, snapshot.environment);
            if (!graph) {
                return std::unexpected(graph.error());
            }
            auto report = detail::checkElectricalRules({snapshot.pages, *graph, snapshot.environment, *request.rules, nullptr, progress ? &progress : nullptr});
            if (report) {
                report->warnings.insert(report->warnings.begin(), request.warnings.begin(), request.warnings.end());
                report->job = std::make_shared<const detail::ErcJob>(detail::ErcJob{request.revision});
            }
            return report;
        }

    }  // namespace

    erc::RuleSet Schematic::electricalRules(const Environment& environment) const {
        erc::RuleSet out;
        for (const erc::Check check : erc::allChecks()) {
            out.checks.emplace(check, erc::defaultSeverity(check));
        }
        const Project* project = environment.project;
        // The connection grid, in mils: to the nearest 100 nm, then 25 to 10000 mil.
        if (project && project->schematicSettings() && project->schematicSettings()->connectionGridSize) {
            constexpr double unitsPerMil = 254.0;  // Of 100 nm.
            const double mils = *project->schematicSettings()->connectionGridSize;
            const double units = std::round(mils * unitsPerMil);
            if (std::isfinite(units) && units >= 25 * unitsPerMil && units <= 10000 * unitsPerMil) {
                out.connectionGrid = units / 10000.0;
            } else {
                out.warnings.push_back(
                    {ErrorCode::InvalidValue, std::format("the connection grid size, {} mil, is not 25 to 10000 mil, so 50 mil is used", mils)});
            }
        }
        if (!project || !project->ercSettings()) {
            return out;
        }
        const auto& settings = *project->ercSettings();
        if (settings.ruleSeverities) {
            for (const auto& [key, severity] : *settings.ruleSeverities) {
                if (const auto check = erc::check(key); check && !erc::hasFixedSeverity(*check)) {
                    // `pin_to_pin` can disable the matrix's warnings, but not make them errors.
                    out.checks[*check] = *check == erc::Check::PinToPin && severity != Severity::Ignore ? Severity::Warning : severity;
                }
            }
        }
        if (settings.pinMap) {
            out.pinMap = *settings.pinMap;
        }
        for (const auto& entry : settings.ercExclusions) {
            if (auto exclusion = erc::decodeExclusion(entry)) {
                out.exclusions.push_back(std::move(*exclusion));
            } else {
                out.warnings.push_back({ErrorCode::InvalidValue, "an ERC exclusion has no marker that can be read, so is not applied: " + entry.dump()});
            }
        }
        return out;
    }

    void Schematic::checkElectricalRules(erc::RuleSet rules, std::optional<Environment> environment, erc::Completion completion,
                                         erc::ProgressCallback progress) const {
        detail::threadPool().submit([request = ercRequest(*this, revision(), std::move(rules), std::move(environment)), completion = std::move(completion),
                                     progress = std::move(progress)] { completion(checkRequest(request, progress)); });
    }

    void Schematic::checkElectricalRules(const Environment& environment, erc::Completion completion, erc::ProgressCallback progress) const {
        checkElectricalRules(electricalRules(environment), environment, std::move(completion), std::move(progress));
    }

    Result<erc::Report> Schematic::checkElectricalRulesAndWait(erc::RuleSet rules, std::optional<Environment> environment,
                                                               erc::ProgressCallback progress) const {
        return checkRequest(ercRequest(*this, revision(), std::move(rules), std::move(environment)), progress);
    }

    Result<erc::Report> Schematic::checkElectricalRulesAndWait(const Environment& environment, erc::ProgressCallback progress) const {
        return checkElectricalRulesAndWait(electricalRules(environment), environment, std::move(progress));
    }

    bool Schematic::isCurrent(const erc::Report& report) const {
        return report.job && report.job->revision == revision();
    }

    std::shared_ptr<const erc::Report> Schematic::electricalRuleReport() const noexcept {
        if (!jobCurrent(schematic::JobKind::ElectricalRules)) {
            return nullptr;
        }
        const auto& held = _jobs.get()->engine.slot<schematic::JobKind::ElectricalRules>();
        return held.error ? nullptr : held.value;
    }

}  // namespace qicad
