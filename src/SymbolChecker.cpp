/// @file
/// Checking library symbols: see SymbolChecker.hpp.
#include "QiCad/SymbolChecker.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "Detail/Netlist.hpp"
#include "Detail/PinNumbers.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad::symbolChecker {

    namespace {

        /// A schematic's internal unit, in millimetres.
        constexpr double internalUnit = 1e-4;
        /// The least grid pins are held to: 25 mil, in internal units.
        constexpr std::int64_t leastPitch = 6350;
        /// The most numbers one pin is expanded to.
        constexpr std::uint64_t mostNumbers = 1'000'000;
        /// The most members KiCad 11 takes a pin's list to have.
        constexpr std::uint64_t mostMembers = 2'147'483'647;

        std::int64_t onGrid(double value) { return static_cast<std::int64_t>(std::llround(value / internalUnit)); }

        bool digit(char c) { return c >= '0' && c <= '9'; }

        std::string_view trimmed(std::string_view text) {
            constexpr std::string_view space = " \t\r\n\v\f";
            const std::size_t first = text.find_first_not_of(space);
            return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(space) - first + 1);
        }

        /// One end of a range: what comes before its number, and that.
        struct RangeEnd {
            std::string_view prefix;
            std::uint64_t number = 0;
        };

        /// None for text with no number at its end, or one past any use.
        std::optional<RangeEnd> rangeEnd(std::string_view text) {
            std::size_t start = text.size();
            while (start > 0 && digit(text[start - 1])) {
                --start;
            }
            RangeEnd out{text.substr(0, start), 0};
            const std::string_view digits = text.substr(start);
            if (digits.empty() || std::from_chars(digits.data(), digits.data() + digits.size(), out.number).ec != std::errc{}) {
                return std::nullopt;
            }
            return out;
        }

        /// A length as people write one: `1.27`, `0.635`.
        std::string shown(double value) {
            std::string out = std::format("{:.4f}", value);
            out.erase(out.find_last_not_of('0') + 1);
            if (out.ends_with('.')) {
                out.pop_back();
            }
            return out == "-0" ? "0" : out;
        }

        /// A pin's number as its file spells it, which is how KiCad has it.
        std::string numberOf(const schematic::LibraryPin& pin) {
            if (!pin.number) {
                return {};
            }
            const std::string& number = pin.number->text.text;
            if (pin.originalNumber) {
                for (const bool literal : {false, true}) {
                    if (detail::respelledPinNumber(*pin.originalNumber, literal) == number) {
                        return *pin.originalNumber;
                    }
                }
            }
            return number;
        }

        /// A pin, and how a finding names it.
        struct Pin {
            const schematic::LibraryPin* pin = nullptr;
            Subject subject;

            /// Pins by number as text, body style and unit.
            [[nodiscard]] auto order() const { return std::tie(subject.number, subject.style, subject.unit); }
        };

        /// Checks a symbol.
        class Checker {
        public:
            /// `own` is the symbol itself, where `symbol` is it with what it inherits.
            Checker(const Symbol& symbol, const Symbol& own, const Options& options) : _symbol(symbol), _own(own), _options(options) { findItems(); }

            Report run(bool inherited) {
                checkReference();
                checkNumbers();
                // What is left goes by number.
                std::ranges::stable_sort(_pins, [](const Pin& a, const Pin& b) { return a.order() < b.order(); });
                if (_symbol.power()) {
                    checkPower();
                }
                checkPins();
                if (!inherited) {
                    checkShapes();
                }
                return std::move(_report);
            }

        private:
            /// A shape, and how a finding names it.
            struct Shape {
                const schematic::ShapeItem* shape = nullptr;
                Subject subject;
            };

            void findItems() {
                _units = detail::unitCount(_symbol);
                std::int64_t styles = 1;
                std::map<std::int64_t, std::string> unitNames;
                const auto& items = _symbol.items();
                for (const auto& item : items) {
                    const auto* body = std::get_if<schematic::SymbolBody>(&item);
                    const auto unitAndStyle = body ? schematic::bodyUnitAndStyle(_symbol, *body) : std::nullopt;
                    if (unitAndStyle) {
                        styles = std::max(styles, unitAndStyle->second);
                        if (body->unitName && !body->unitName->empty()) {
                            unitNames.try_emplace(unitAndStyle->first, *body->unitName);
                        }
                    }
                }
                if (const auto& declared = _symbol.bodyStyles()) {
                    styles = std::max(styles, declared->demorgan ? std::int64_t{2} : static_cast<std::int64_t>(declared->names.size()));
                }
                for (std::size_t b = 0; b < items.size(); ++b) {
                    const auto* body = std::get_if<schematic::SymbolBody>(&items[b]);
                    if (!body) {
                        continue;
                    }
                    const auto unitAndStyle = schematic::bodyUnitAndStyle(_symbol, *body);
                    if (!unitAndStyle) {
                        _report.warnings.push_back({ErrorCode::InvalidValue, "the body \"" + body->name + "\" does not say what unit it is of, so was not checked"});
                        continue;
                    }
                    Subject subject;
                    subject.body = b;
                    std::tie(subject.unit, subject.style) = *unitAndStyle;
                    subject.styled = styles > 1;
                    if (_units > 1 && subject.unit > 0) {
                        const auto named = unitNames.find(subject.unit);
                        subject.unitName = named != unitNames.end() ? named->second : letters(subject.unit);
                    }
                    for (std::size_t i = 0; i < body->items.size(); ++i) {
                        subject.item = i;
                        if (const auto* pin = qicad::getIf<schematic::LibraryPin>(&body->items[i])) {
                            Subject own = subject;
                            own.position = pin->at ? pin->at->position : Point2d{};
                            own.number = numberOf(*pin);
                            own.name = pin->name && pin->name->text.text != "~" ? pin->name->text.text : std::string();
                            _pins.push_back({pin, std::move(own)});
                        } else if (const auto* shape = qicad::getIf<schematic::ShapeItem>(&body->items[i])) {
                            _shapes.push_back({shape, subject});
                        }
                    }
                }
            }

            /// 1 as A, 26 as Z, 27 as AA.
            static std::string letters(std::int64_t unit) {
                std::string out;
                for (std::int64_t n = unit; n > 0; n = (n - 1) / 26) {
                    out.insert(out.begin(), static_cast<char>('A' + (n - 1) % 26));
                }
                return out;
            }

            void found(Check check, std::vector<Subject> subjects = {}, std::string text = {}, std::size_t count = 0) {
                _report.findings.push_back({check, std::move(subjects), std::move(text), count});
            }

            void checkReference() {
                const std::string reference = detail::definitionField(_own, "Reference").value_or(std::string());
                if (reference.empty()) {
                    found(Check::EmptyReference);
                } else if (digit(reference.back()) || reference.back() == '?') {
                    found(Check::NumberedReference, {}, reference);
                }
            }

            void checkNumbers() {
                // By number: the pins it is of, in file order.
                std::map<std::string, std::vector<std::size_t>> users;
                for (std::size_t p = 0; p < _pins.size(); ++p) {
                    const std::string& number = _pins[p].subject.number;
                    auto numbers = pinNumbers(number, _options.release);
                    if (!numbers) {
                        _report.warnings.push_back({ErrorCode::InvalidValue, "the pin number \"" + number + "\" stands for too many to compare, so was compared as it is"});
                        numbers.emplace(1, number);
                    }
                    for (auto& one : *numbers) {
                        users[std::move(one)].push_back(p);
                    }
                }
                for (auto& [number, pins] : users) {
                    std::ranges::stable_sort(pins, {}, [&](std::size_t p) { return std::pair{_pins[p].subject.style, _pins[p].subject.unit}; });
                    for (std::size_t k = 1; k < pins.size(); ++k) {
                        const Subject& first = _pins[pins[k - 1]].subject;
                        const Subject& second = _pins[pins[k]].subject;
                        const bool neverTogether = first.style != 0 && second.style != 0 && first.style != second.style;
                        if (pins[k - 1] != pins[k] && !neverTogether) {
                            found(Check::DuplicatePin, {first, second}, number);
                        }
                    }
                }
            }

            static bool hiddenPowerInput(const Pin& pin) { return pin.pin->type == schematic::PinElectricalType::PowerIn && pin.pin->hide.value_or(false); }

            void checkPower() {
                if (_units != 1) {
                    found(Check::PowerUnits, {}, {}, static_cast<std::size_t>(_units));
                }
                if (_pins.size() != 1) {
                    found(Check::PowerPins, {}, {}, _pins.size());
                }
                if (_pins.empty()) {
                    return;
                }
                const Pin& first = _pins.front();
                if (first.pin->type != schematic::PinElectricalType::PowerIn && first.pin->type != schematic::PinElectricalType::PowerOut) {
                    found(Check::PowerPinType, {first.subject});
                }
                if (hiddenPowerInput(first)) {
                    found(Check::HiddenPowerPin, {first.subject});
                }
            }

            void checkPins() {
                const std::int64_t pitch = std::max(leastPitch, onGrid(_options.gridSpacing));
                for (const Pin& pin : _pins) {
                    if (hiddenPowerInput(pin) && _symbol.power() != schematic::PowerKind::Global) {
                        found(Check::HiddenPowerInput, {pin.subject});
                    }
                    if (onGrid(pin.subject.position.x()) % pitch != 0 || onGrid(pin.subject.position.y()) % pitch != 0) {
                        found(Check::PinOffGrid, {pin.subject});
                    }
                }
            }

            void checkShapes() {
                const bool ellipses = _options.release == CheckerRelease::KiCad11;
                for (auto& [item, subject] : _shapes) {
                    const auto at = [&](const Point2d& point) { return std::vector{atPoint(subject, geo::transformPoint(item->position().matrix(), point))}; };
                    const auto samePlace = [](const geo::Box2d& box) {
                        return onGrid(box.start.x()) == onGrid(box.end.x()) && onGrid(box.start.y()) == onGrid(box.end.y());
                    };
                    const auto noRadius = [](const Vector2d& radii) { return onGrid(radii.x()) <= 0 || onGrid(radii.y()) <= 0; };
                    std::visit(
                        [&](const auto& shape) {
                            using T = std::decay_t<decltype(shape)>;
                            if constexpr (std::is_same_v<T, geo::Box2d>) {
                                if (samePlace(shape)) {
                                    found(Check::EmptyRectangle, at(shape.start));
                                }
                            } else if constexpr (std::is_same_v<T, geo::RoundBox2d>) {
                                if (samePlace(shape.box)) {
                                    found(Check::EmptyRectangle, at(shape.box.start));
                                }
                            } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                                // KiCad makes one of no radius an internal unit's.
                                if (onGrid(shape.radius) < 0) {
                                    found(Check::EmptyCircle, at(shape.center));
                                }
                            } else if constexpr (std::is_same_v<T, geo::Ellipse2d>) {
                                if (ellipses && noRadius(shape.radii)) {
                                    found(Check::EmptyEllipse, at(shape.center));
                                }
                            } else if constexpr (std::is_same_v<T, geo::EllipseArc2d>) {
                                if (ellipses && noRadius(shape.radii)) {
                                    found(Check::EmptyEllipse, at(shape.center));
                                }
                                if (ellipses && shape.sweep.degrees() == 0.0) {
                                    found(Check::EmptyEllipseArc, at(shape.center));
                                }
                            }
                        },
                        item->shape);
                }
            }

            static Subject atPoint(Subject subject, const Point2d& point) {
                subject.position = point;
                return subject;
            }

            const Symbol& _symbol;
            const Symbol& _own;
            const Options& _options;
            std::int64_t _units = 1;
            std::vector<Pin> _pins;
            std::vector<Shape> _shapes;
            Report _report;
        };

        /// A check and its identifier.
        struct CheckInfo {
            Check check;
            std::string_view identifier;
        };

        constexpr std::array checkTable = {
            CheckInfo{Check::EmptyReference, "empty_reference"},
            CheckInfo{Check::NumberedReference, "numbered_reference"},
            CheckInfo{Check::DuplicatePin, "duplicate_pin"},
            CheckInfo{Check::PowerUnits, "power_units"},
            CheckInfo{Check::PowerPins, "power_pins"},
            CheckInfo{Check::PowerPinType, "power_pin_type"},
            CheckInfo{Check::HiddenPowerPin, "hidden_power_pin"},
            CheckInfo{Check::HiddenPowerInput, "hidden_power_input"},
            CheckInfo{Check::PinOffGrid, "pin_off_grid"},
            CheckInfo{Check::EmptyRectangle, "empty_rectangle"},
            CheckInfo{Check::EmptyCircle, "empty_circle"},
            CheckInfo{Check::EmptyEllipse, "empty_ellipse"},
            CheckInfo{Check::EmptyEllipseArc, "empty_ellipse_arc"},
        };

        constexpr auto checks = [] {
            std::array<Check, checkTable.size()> out{};
            for (std::size_t i = 0; i < out.size(); ++i) {
                out[i] = checkTable[i].check;
            }
            return out;
        }();

        /// Where a pin or shape is: `at (1.27, 0) in unit A, body style 2`.
        std::string placeOf(const Subject& subject) {
            std::string out = std::format("at ({}, {})", shown(subject.position.x()), shown(subject.position.y()));
            std::string_view before = " in ";
            if (!subject.unitName.empty()) {
                out += std::format("{}unit {}", before, subject.unitName);
                before = ", ";
            }
            if (subject.styled && subject.style > 0) {
                out += std::format("{}body style {}", before, subject.style);
            }
            return out;
        }

        std::string pinText(const Subject& pin) {
            return std::format("{}{} {}", pin.number.empty() ? "unnumbered pin" : "pin " + pin.number, pin.name.empty() ? "" : " (" + pin.name + ")", placeOf(pin));
        }

    }  // namespace

    std::span<const Check> allChecks() noexcept { return checks; }

    std::string_view to_string(Check check) noexcept {
        const auto found = std::ranges::find(checkTable, check, &CheckInfo::check);
        return found == checkTable.end() ? std::string_view{} : found->identifier;
    }

    std::string_view to_string(Level level) noexcept { return level == Level::Warning ? "warning" : "information"; }

    Level level(Check check) noexcept {
        return check == Check::HiddenPowerPin || check == Check::HiddenPowerInput ? Level::Information : Level::Warning;
    }

    std::optional<std::vector<std::string>> pinNumbers(std::string_view stored, CheckerRelease release) {
        std::string number(stored);
        std::ranges::replace(number, ' ', '_');
        if (number.size() < 2 || number.front() != '[' || number.back() != ']') {
            return std::vector{number};
        }
        const bool quoting = release == CheckerRelease::KiCad11;
        const std::vector<std::string> whole{number};
        struct Member {
            std::string text;
            std::optional<std::size_t> hyphen;  ///< Its first that is not quoted.
        };
        std::vector<Member> members(1);
        for (std::size_t i = 1; i + 1 < number.size(); ++i) {
            const char c = number[i];
            Member& member = members.back();
            if (quoting && c == '\\' && std::string_view("[],-\\").contains(number[i + 1])) {
                if (i + 2 == number.size()) {
                    return whole;  // What ends it is quoted, so nothing does.
                }
                member.text += number[++i];
            } else if (c == ',') {
                members.emplace_back();
            } else {
                if (c == '-' && !member.hyphen) {
                    member.hyphen = member.text.size();
                }
                member.text += c;
            }
        }
        // Counted first, so that nothing is made of one that is too long or wrong.
        struct Run {
            std::string_view text;  ///< The number, or a range's prefix.
            std::optional<std::pair<std::uint64_t, std::uint64_t>> range;
        };
        std::vector<Run> runs;
        std::uint64_t count = 0;
        for (const Member& member : members) {
            const std::string_view text = trimmed(member.text);
            if (text.empty()) {
                continue;
            }
            std::uint64_t more = 1;
            if (member.hyphen) {
                const auto first = rangeEnd(trimmed(std::string_view(member.text).substr(0, *member.hyphen)));
                const auto last = rangeEnd(trimmed(std::string_view(member.text).substr(*member.hyphen + 1)));
                if (!first || !last || first->prefix != last->prefix || first->number > last->number) {
                    return whole;
                }
                more = std::min(last->number - first->number, mostMembers) + 1;
                runs.push_back({first->prefix, std::pair{first->number, last->number}});
            } else {
                runs.push_back({text, std::nullopt});
            }
            count += more;
            if (quoting && count > mostMembers) {
                return whole;
            }
            count = std::min(count, mostMembers + 1);
        }
        if (runs.empty()) {
            return whole;
        }
        if (count > mostNumbers) {
            return std::nullopt;
        }
        std::vector<std::string> out;
        out.reserve(count);
        for (const Run& run : runs) {
            if (!run.range) {
                out.emplace_back(run.text);
                continue;
            }
            for (std::uint64_t n = run.range->first;; ++n) {
                out.push_back(std::string(run.text) + std::to_string(n));
                if (n == run.range->second) {
                    break;
                }
            }
        }
        return out;
    }

    Report check(const Symbol& symbol, const Options& options) { return Checker(symbol, symbol, options).run(false); }

    Result<Report> check(std::string_view name, const std::function<const Symbol*(std::string_view)>& find, const Options& options) {
        const Result<Symbol> whole = flattenedSymbol(name, find);
        if (!whole) {
            return std::unexpected(whole.error());
        }
        const Symbol* own = find(name);
        return Checker(*whole, own ? *own : *whole, options).run(own && own->extends().has_value());
    }

    std::string describe(const Finding& finding) {
        // A finding made by hand may name nothing.
        static const Subject nothing;
        const auto subject = [&](std::size_t i) -> const Subject& { return i < finding.subjects.size() ? finding.subjects[i] : nothing; };
        switch (finding.check) {
            case Check::EmptyReference:
                return "the reference is empty";
            case Check::NumberedReference:
                return std::format("the reference, {}, should not end in {}", finding.text, finding.text.ends_with('?') ? "a question mark" : "a number");
            case Check::DuplicatePin: {
                const std::string shared = finding.text.empty() ? "both have no number" : "are both number " + finding.text;
                return std::format("{} and {} {}", pinText(subject(0)), pinText(subject(1)), shared);
            }
            case Check::PowerUnits:
                return std::format("a power symbol should have one unit, not {}", finding.count);
            case Check::PowerPins:
                return std::format("a power symbol should have one pin, not {}", finding.count);
            case Check::PowerPinType:
                return std::format("{} is a power symbol's, so should be a power input or output", pinText(subject(0)));
            case Check::HiddenPowerPin:
                return std::format("{} is hidden, which a power symbol's pin no longer needs to be", pinText(subject(0)));
            case Check::HiddenPowerInput:
                return std::format("{} is a hidden power input, so its name names the net it is connected to", pinText(subject(0)));
            case Check::PinOffGrid:
                return std::format("{} is off the grid", pinText(subject(0)));
            case Check::EmptyRectangle:
                return std::format("the rectangle {} has no size", placeOf(subject(0)));
            case Check::EmptyCircle:
                return std::format("the circle {} has no radius", placeOf(subject(0)));
            case Check::EmptyEllipse:
                return std::format("the ellipse {} has a radius of nothing", placeOf(subject(0)));
            case Check::EmptyEllipseArc:
                return std::format("the elliptical arc {} ends at the angle it starts at", placeOf(subject(0)));
        }
        return {};
    }

    Json encode(const Report& report) {
        Json findings = Json::array();
        for (const Finding& finding : report.findings) {
            Json items = Json::array();
            const bool pins = finding.check == Check::DuplicatePin || finding.check == Check::PowerPinType || finding.check == Check::HiddenPowerPin ||
                              finding.check == Check::HiddenPowerInput || finding.check == Check::PinOffGrid;
            for (const Subject& subject : finding.subjects) {
                Json item{{"unit", subject.unit}, {"style", subject.style}, {"x", subject.position.x()}, {"y", subject.position.y()}};
                if (pins) {
                    item["number"] = subject.number;
                    item["name"] = subject.name;
                }
                items.push_back(std::move(item));
            }
            Json one{{"check", to_string(finding.check)}, {"level", to_string(finding.level())}, {"message", describe(finding)}, {"items", std::move(items)}};
            if (finding.check == Check::DuplicatePin) {
                one["number"] = finding.text;
            }
            findings.push_back(std::move(one));
        }
        Json warnings = Json::array();
        for (const Error& warning : report.warnings) {
            warnings.push_back(warning.message);
        }
        return Json{{"findings", std::move(findings)}, {"warnings", std::move(warnings)}};
    }

}  // namespace qicad::symbolChecker
