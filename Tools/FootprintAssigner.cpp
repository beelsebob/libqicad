/// @file
/// The footprint assigner of `qicad assignFootprints`: see FootprintAssigner.hpp.
#include "FootprintAssigner.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <tuple>

#include "QiCad/Modification.hpp"

namespace qicad::tool {

    namespace {

        bool continues(char c) {
            return (static_cast<unsigned char>(c) & 0xc0) == 0x80;
        }

        /// How many columns `text` takes: a column a character.
        std::size_t columns(std::string_view text) {
            return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) { return !continues(c); }));
        }

        /// `text` in at most `width` columns, cut short with `…`.
        std::string fit(std::string_view text, std::size_t width) {
            if (columns(text) <= width) {
                return std::string(text);
            }
            std::string out;
            std::size_t used = 0;
            for (std::size_t at = 0; at < text.size() && used + 1 < width; ++used) {
                std::size_t next = at + 1;
                while (next < text.size() && continues(text[next])) {
                    ++next;
                }
                out += text.substr(at, next - at);
                at = next;
            }
            return width == 0 ? std::string() : out + "…";
        }

        /// Whether `n` is odd, for striping.  Not written `n++ % 2 == 1` in the
        /// loops: Visual C++ 19.44 compiles that the wrong way round for ARM64,
        /// where several things are then chosen by it.
        constexpr bool isOdd(std::size_t n) {
            return (n & 1) != 0;
        }

        bool isDigit(char c) {
            return std::isdigit(static_cast<unsigned char>(c)) != 0;
        }

        bool sameIgnoringCase(std::string_view a, std::string_view b) {
            return std::ranges::equal(a, b, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
        }

        /// Whether name `a` comes before `b`: ignoring case, then by bytes.
        bool nameLess(const std::string& a, const std::string& b) {
            const auto folded = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
            const auto aFolded = a | std::views::transform(folded);
            const auto bFolded = b | std::views::transform(folded);
            if (!std::ranges::equal(aFolded, bFolded)) {
                return std::ranges::lexicographical_compare(aFolded, bFolded);
            }
            return a < b;
        }

        /// Where field `name` comes among the fields of a kind whose quantity
        /// field is `primary`: it first, then Value, then the others.
        int rank(std::string_view name, std::string_view primary) {
            return !primary.empty() && sameIgnoringCase(name, primary) ? 0 : name == "Value" ? 1 : 2;
        }

        /// -1, 0 or 1 as value `a` comes before, with or after `b`: numbers
        /// (SI and RKM notation, as parseQuantity() reads them) by their size,
        /// then their unit, before text, in the order of referenceLess(); no
        /// value last.
        int compareValues(std::string_view a, std::string_view b) {
            if (a.empty() || b.empty()) {
                return a.empty() == b.empty() ? 0 : a.empty() ? 1 : -1;
            }
            const auto x = modification::parseQuantity(a);
            const auto y = modification::parseQuantity(b);
            if (x.has_value() != y.has_value()) {
                return x ? -1 : 1;
            }
            if (x && x->value != y->value) {
                return x->value < y->value ? -1 : 1;
            }
            if (x && x->unit != y->unit) {
                return x->unit < y->unit ? -1 : 1;
            }
            return referenceLess(a, b) ? -1 : referenceLess(b, a) ? 1 : 0;
        }

        /// The value of field `name` in `fields`; empty when there is none.
        std::string valueOf(const std::vector<FieldValue>& fields, std::string_view name) {
            const auto found = std::ranges::find(fields, name, &FieldValue::first);
            return found == fields.end() ? std::string() : found->second;
        }

        /// The field a quantity in unit `unit` is held in, when a Value is read
        /// as fields (our table); empty for a unit with none.
        std::string_view fieldOfUnit(std::string_view unit) {
            static constexpr std::pair<std::string_view, std::string_view> fields[] = {
                {"F", "Capacitance"}, {"Ω", "Resistance"}, {"H", "Inductance"}, {"V", "Voltage"}, {"A", "Current"},
                {"W", "Power"},       {"Hz", "Frequency"}, {"Ah", "Capacity"},  {"%", "Tolerance"},
            };
            const auto* const found = std::ranges::find(fields, unit, &std::pair<std::string_view, std::string_view>::first);
            return found == std::ranges::end(fields) ? std::string_view() : found->second;
        }

        /// `fields` holds one named `name`, ignoring case.
        bool holds(const std::vector<FieldValue>& fields, std::string_view name) {
            return std::ranges::any_of(fields, [&](const FieldValue& field) { return sameIgnoringCase(field.first, name); });
        }

        /// The fields `kind` is sorted by: its own, with its Value read as the
        /// fields it gives, when it can be, in place of it.
        ///
        /// Our convention: a Value of quantities separated by commas
        /// (`100nF, 100V`), each read as parseQuantity() does, gives each to the
        /// field of its unit (fieldOfUnit(): Capacitance for `100nF`, Voltage
        /// for `100V`), and one without a unit (`4k7`) to the kind's quantity
        /// field.  A field the kind has already keeps its own value.  A Value
        /// with a part that is not a quantity, or that gives no field, or the
        /// same field twice, stays as it is.
        std::vector<FieldValue> sortingFields(const ComponentKind& kind) {
            const std::string value = valueOf(kind.fields, "Value");
            std::vector<FieldValue> given;
            bool read = !value.empty();
            for (std::size_t start = 0; read && start <= value.size();) {
                const std::size_t comma = std::min(value.find(',', start), value.size());
                std::string_view part = std::string_view(value).substr(start, comma - start);
                part.remove_prefix(std::min(part.find_first_not_of(" \t"), part.size()));
                part = part.substr(0, part.find_last_not_of(" \t") + 1);
                const auto quantity = modification::parseQuantity(part);
                const std::string_view field = !quantity ? std::string_view() : quantity->unit.empty() ? std::string_view(kind.primary) : fieldOfUnit(quantity->unit);
                read = !field.empty() && !holds(given, field);
                given.emplace_back(field, part);
                start = comma + 1;
            }
            if (!read) {
                return kind.fields;
            }
            std::vector<FieldValue> out;
            std::ranges::copy_if(kind.fields, std::back_inserter(out), [](const FieldValue& field) { return field.first != "Value"; });
            for (auto& field : given) {
                if (!holds(out, field.first)) {
                    out.push_back(std::move(field));
                }
            }
            return out;
        }

        /// Whether `a` comes before `b`: those without a footprint first, then by
        /// symbol, then quantity, Value and
        /// the other fields, in turn, of their sortingFields(), each by
        /// compareValues().
        bool kindLess(const ComponentKind& a, const ComponentKind& b) {
            if (a.footprint.empty() != b.footprint.empty()) {
                return a.footprint.empty();
            }
            if (a.symbol != b.symbol) {
                return referenceLess(a.symbol, b.symbol);
            }
            const std::vector<FieldValue> aFields = sortingFields(a);
            const std::vector<FieldValue> bFields = sortingFields(b);
            const auto compare = [&](std::string_view aName, std::string_view bName) {
                return compareValues(aName.empty() ? std::string() : valueOf(aFields, aName), bName.empty() ? std::string() : valueOf(bFields, bName));
            };
            if (const int order = compare(a.primary, b.primary); order != 0) {
                return order < 0;
            }
            if (const int order = compare("Value", "Value"); order != 0) {
                return order < 0;
            }
            std::vector<std::string> others;
            for (const auto& [kind, fields] : {std::pair(&a, &aFields), std::pair(&b, &bFields)}) {
                for (const auto& field : *fields) {
                    if (rank(field.first, kind->primary) == 2 && !std::ranges::contains(others, field.first)) {
                        others.push_back(field.first);
                    }
                }
            }
            for (const auto& name : others) {
                if (const int order = compare(name, name); order != 0) {
                    return order < 0;
                }
            }
            return referenceLess(a.footprint, b.footprint);
        }

    }  // namespace

    bool referenceLess(std::string_view a, std::string_view b) {
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < a.size() && j < b.size()) {
            if (isDigit(a[i]) && isDigit(b[j])) {
                std::size_t aEnd = i;
                std::size_t bEnd = j;
                while (aEnd < a.size() && isDigit(a[aEnd])) {
                    ++aEnd;
                }
                while (bEnd < b.size() && isDigit(b[bEnd])) {
                    ++bEnd;
                }
                std::string_view aNumber = a.substr(i, aEnd - i);
                std::string_view bNumber = b.substr(j, bEnd - j);
                aNumber.remove_prefix(std::min(aNumber.find_first_not_of('0'), aNumber.size()));
                bNumber.remove_prefix(std::min(bNumber.find_first_not_of('0'), bNumber.size()));
                if (aNumber.size() != bNumber.size()) {
                    return aNumber.size() < bNumber.size();
                }
                if (aNumber != bNumber) {
                    return aNumber < bNumber;
                }
                i = aEnd;
                j = bEnd;
                continue;
            }
            if (a[i] != b[j]) {
                return a[i] < b[j];
            }
            ++i;
            ++j;
        }
        if (a.size() - i != b.size() - j) {
            return a.size() - i < b.size() - j;
        }
        return a < b;  // alike but for leading zeros
    }

    std::pair<std::vector<ComponentKind>, std::vector<std::size_t>> componentKinds(const std::vector<AssignableComponent>& components) {
        std::vector<ComponentKind> kinds;
        std::vector<std::size_t> kindOf;
        std::map<std::tuple<std::string, std::string, std::vector<FieldValue>>, std::size_t> found;
        for (const auto& component : components) {
            std::vector<FieldValue> fields;
            for (const auto& field : component.fields) {
                if (!field.second.empty() && !std::ranges::contains(fields, field.first, &FieldValue::first)) {
                    fields.push_back(field);
                }
            }
            auto key = std::tuple(component.symbol, component.footprint, fields);
            std::ranges::sort(std::get<2>(key));
            const auto [at, added] = found.emplace(std::move(key), kinds.size());
            if (added) {
                ComponentKind kind{component.symbol, {}, std::string(modification::quantityField(component.reference)), {}, component.footprint};
                if (const auto named = std::ranges::find_if(fields, [&](const FieldValue& field) { return rank(field.first, kind.primary) == 0; });
                    named != fields.end()) {
                    kind.primary = named->first;  // as the component spells it
                }
                std::ranges::stable_sort(fields, {}, [&](const FieldValue& field) { return rank(field.first, kind.primary); });
                kind.fields = std::move(fields);
                kinds.push_back(std::move(kind));
            }
            kindOf.push_back(at->second);
        }

        // What tells each kind from the others of its symbol.
        std::map<std::string, std::vector<std::size_t>> bySymbol;
        for (std::size_t k = 0; k < kinds.size(); ++k) {
            bySymbol[kinds[k].symbol].push_back(k);
        }
        for (const auto& [symbol, alike] : bySymbol) {
            if (alike.size() < 2) {
                continue;
            }
            std::vector<std::string> names;
            for (const std::size_t k : alike) {
                for (const auto& field : kinds[k].fields) {
                    if (!std::ranges::contains(names, field.first)) {
                        names.push_back(field.first);
                    }
                }
            }
            const std::string& primary = kinds[alike.front()].primary;
            std::ranges::stable_sort(names, {}, [&](const std::string& name) { return rank(name, primary); });
            std::vector<std::string> varying;
            std::map<std::string, std::string> common;  // a value more than half share
            for (const auto& name : names) {
                std::map<std::string, std::size_t> counts;
                for (const std::size_t k : alike) {
                    ++counts[valueOf(kinds[k].fields, name)];
                }
                if (counts.size() < 2) {
                    continue;
                }
                varying.push_back(name);
                for (const auto& [value, count] : counts) {
                    if (!value.empty() && count * 2 > alike.size()) {
                        common[name] = value;
                    }
                }
            }
            std::map<std::size_t, std::vector<FieldValue>> full;
            for (const std::size_t k : alike) {
                for (const auto& name : varying) {
                    if (std::string value = valueOf(kinds[k].fields, name); !value.empty()) {
                        full[k].emplace_back(name, std::move(value));
                    }
                }
                for (const auto& field : full[k]) {
                    const auto shared = common.find(field.first);
                    if (shared == common.end() || shared->second != field.second) {
                        kinds[k].shown.push_back(field);
                    }
                }
                if (kinds[k].shown.empty()) {
                    kinds[k].shown = full[k];
                }
            }
            // Two kinds shown alike are shown in full.
            for (bool again = true; again;) {
                again = false;
                for (const std::size_t a : alike) {
                    for (const std::size_t b : alike) {
                        if (a < b && kinds[a].shown == kinds[b].shown && (kinds[a].shown != full[a] || kinds[b].shown != full[b])) {
                            kinds[a].shown = full[a];
                            kinds[b].shown = full[b];
                            again = true;
                        }
                    }
                }
            }
        }

        // In order, each field in turn.
        std::vector<std::size_t> order(kinds.size());
        for (std::size_t k = 0; k < order.size(); ++k) {
            order[k] = k;
        }
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return kindLess(kinds[a], kinds[b]); });
        std::vector<ComponentKind> sorted;
        std::vector<std::size_t> placed(kinds.size());
        for (const std::size_t k : order) {
            placed[k] = sorted.size();
            sorted.push_back(std::move(kinds[k]));
        }
        for (std::size_t& k : kindOf) {
            k = placed[k];
        }
        return {std::move(sorted), std::move(kindOf)};
    }

    namespace {

        SpanStyle reversed() {
            SpanStyle out;
            out.reverse = true;
            return out;
        }

        SpanStyle bold() {
            SpanStyle out;
            out.bold = true;
            return out;
        }

        /// `line` padded with blanks to `width` columns, or cut short to it.
        ScreenLine fitted(ScreenLine line, std::size_t width) {
            std::size_t used = 0;
            std::vector<Span> spans;
            for (auto& span : line.spans) {
                if (used >= width) {
                    break;
                }
                const std::size_t taken = columns(span.text);
                if (used + taken > width) {
                    span.text = fit(span.text, width - used);
                }
                used += columns(span.text);
                spans.push_back(std::move(span));
            }
            if (used < width) {
                spans.push_back(Span{std::string(width - used, ' '), spans.empty() ? SpanStyle{} : spans.back().style});
            }
            line.spans = std::move(spans);
            return line;
        }

        /// The assigner as it runs: the rows it shows, and what each key does to them.
        class Assigner {
        public:
            Assigner(const FootprintSource& source, KeySource& keys, Screen& screen, Clock now)
                : _source(source), _keys(keys), _screen(screen), _now(std::move(now)) {
                for (const auto& component : source.components) {
                    _footprints.push_back(component.footprint);
                }
                _saved = _footprints;
                _sources = source.catalogue.libraries;
                std::ranges::sort(_sources, nameLess);
                _sources.insert(_sources.begin(), std::string(allLibraries));
                auto [kinds, kindOf] = componentKinds(source.components);
                _kinds = std::move(kinds);
                _kindOf = std::move(kindOf);
                for (std::size_t k = 0; k < _kinds.size(); ++k) {
                    Group group;
                    for (std::size_t c = 0; c < _kindOf.size(); ++c) {
                        if (_kindOf[c] == k) {
                            group.push_back(c);
                        }
                    }
                    sortMembers(group);
                    _groups.push_back(std::move(group));
                }
                _header = sections().front();  // every section folded
            }

            /// Runs until quit or the keys end; whether it was left with
            /// footprints given that are not saved.
            bool run() {
                draw();
                while (auto key = _keys.next()) {
                    if (!handle(*key)) {
                        break;
                    }
                    draw();
                }
                return unsaved();
            }

        private:
            /// What keys are taken for.
            enum class Mode {
                Browse,
                Split,      ///< Choosing among the references of a row.
                Move,       ///< Choosing the row they go to.
                Footprint,  ///< Choosing a row's footprint.
                Quitting,   ///< Asking whether to save before quitting.
                Command,    ///< Writing a command after `:`.
                Multiple,   ///< Marking rows to give one footprint, or to group.
            };

            /// Components, by index, in reference order.
            using Group = std::vector<std::size_t>;

            // --- saving ---

            /// Whether a component has been given a footprint since saved.
            [[nodiscard]] bool unsaved() const { return _footprints != _saved; }

            /// Whether a component of row `g` has.
            [[nodiscard]] bool unsaved(std::size_t g) const {
                return std::ranges::any_of(_groups[g], [&](std::size_t c) { return _footprints[c] != _saved[c]; });
            }

            /// Quits, or asks first whether to save; whether to go on.
            bool quit() {
                if (!unsaved()) {
                    return false;
                }
                _mode = Mode::Quitting;
                return true;
            }

            /// Saves the footprints given since saved; whether it did.
            bool save() {
                _mode = Mode::Browse;
                std::vector<FootprintChange> changes;
                for (std::size_t c = 0; c < _footprints.size(); ++c) {
                    if (_footprints[c] != _saved[c]) {
                        changes.push_back(FootprintChange{reference(c), _footprints[c]});
                    }
                }
                if (changes.empty()) {
                    _message = "Nothing has changed to save";
                    return true;
                }
                if (!_source.save) {
                    _message = "These footprints cannot be saved";
                    _failed = true;
                    return false;
                }
                const auto saved = _source.save(changes);
                if (!saved) {
                    _message = "Not saved: " + saved.error().message;
                    _failed = true;
                    return false;
                }
                _saved = _footprints;
                _message = *saved;
                return true;
            }

            [[nodiscard]] const std::string& reference(std::size_t component) const { return _source.components[component].reference; }

            void sortMembers(Group& group) const {
                std::ranges::sort(group, [&](std::size_t a, std::size_t b) { return referenceLess(reference(a), reference(b)); });
            }

            /// The kinds of the components of `group`, in order.
            [[nodiscard]] std::vector<std::size_t> kindsOf(const Group& group) const {
                std::vector<std::size_t> out;
                for (const std::size_t c : group) {
                    if (!std::ranges::contains(out, _kindOf[c])) {
                        out.push_back(_kindOf[c]);
                    }
                }
                std::ranges::sort(out);
                return out;
            }

            [[nodiscard]] std::string references(const std::vector<std::size_t>& components) const {
                std::string out;
                for (const std::size_t c : components) {
                    out += (out.empty() ? "" : ", ") + reference(c);
                }
                return out;
            }

            [[nodiscard]] std::string countOf(std::size_t count, std::string_view what) const {
                return std::format("{} {}{}", count, what, count == 1 ? "" : "s");
            }

            // --- keys ---

            bool handle(const Key& key) {
                _message.clear();
                _failed = false;
                if (key.kind == Key::Kind::Interrupt && _mode != Mode::Quitting) {
                    return quit();
                }
                if (key.kind == Key::Kind::Redraw) {
                    return true;
                }
                switch (_mode) {
                    case Mode::Browse:
                        return browse(key);
                    case Mode::Quitting:
                        if (key == Key{Key::Kind::Text, "y"}) {
                            return !save();
                        }
                        if (key == Key{Key::Kind::Text, "n"}) {
                            return false;
                        }
                        if (key.kind == Key::Kind::Escape || key.kind == Key::Kind::Interrupt) {
                            _mode = Mode::Browse;
                        }
                        return true;
                    case Mode::Split:
                        split(key);
                        return true;
                    case Mode::Move:
                        move(key);
                        return true;
                    case Mode::Footprint:
                        pick(key);
                        return true;
                    case Mode::Command:
                        return command(key);
                    case Mode::Multiple:
                        multiple(key);
                        return true;
                }
                return true;
            }

            // --- commands ---

            /// Takes a key of the command being written after `:`: Return runs
            /// it, Esc (or Backspace with nothing written) leaves it unrun;
            /// whether to go on.
            bool command(const Key& key) {
                if (key.kind == Key::Kind::Escape || (key.kind == Key::Kind::Backspace && _command.empty())) {
                    _mode = Mode::Browse;
                } else if (key.kind == Key::Kind::Backspace) {
                    do {
                        _command.pop_back();
                    } while (!_command.empty() && (static_cast<unsigned char>(_command.back()) & 0xC0) == 0x80);
                } else if (key.kind == Key::Kind::Text && !key.text.empty() && static_cast<unsigned char>(key.text.front()) >= 0x20) {
                    _command += key.text;
                } else if (key.kind == Key::Kind::Enter) {
                    _mode = Mode::Browse;
                    return runCommand(_command);
                }
                return true;
            }

            /// Runs command `line` (without its `:`), saying what came of it;
            /// whether to go on.
            ///
            ///  * `w` saves; `q` quits, unless there is something unsaved; `q!`
            ///    quits without saving; `wq` saves and quits, unless saving
            ///    fails.
            ///  * `set smallestPackage SIZE` (or `=SIZE`): no default footprint
            ///    of a package smaller than SIZE (metricSize()), `none` for any;
            ///    `set smallestPackage` says what it is.
            bool runCommand(std::string_view line) {
                std::vector<std::string> words;
                for (std::size_t at = 0; at < line.size();) {
                    const std::size_t start = line.find_first_not_of(" \t", at);
                    if (start == std::string_view::npos) {
                        break;
                    }
                    const std::size_t end = std::min(line.find_first_of(" \t", start), line.size());
                    words.emplace_back(line.substr(start, end - start));
                    at = end;
                }
                if (words.empty()) {
                    return true;
                }
                const auto fail = [&](std::string message) {
                    _message = std::move(message);
                    _failed = true;
                    return true;
                };
                const bool alone = words.size() == 1;
                if (alone && words[0] == "w") {
                    save();
                    return true;
                }
                if (alone && words[0] == "q") {
                    return unsaved() ? fail("Not saved: write :wq to save and quit, :q! to quit without saving") : false;
                }
                if (alone && words[0] == "q!") {
                    return false;
                }
                if (alone && words[0] == "wq") {
                    return !save();
                }
                if (words[0] != "set") {
                    return fail(std::format("No command {}", words[0]));
                }
                if (words.size() == 2 && words[1].find('=') != std::string::npos) {
                    const std::size_t equals = words[1].find('=');
                    words.push_back(words[1].substr(equals + 1));
                    words[1].resize(equals);
                }
                if (words.size() < 2 || words.size() > 3) {
                    return fail("Write set NAME VALUE");
                }
                if (words[1] != "smallestPackage") {
                    return fail(std::format("No setting {}", words[1]));
                }
                if (words.size() == 2) {
                    _message = _smallestPackage.empty() ? std::string("smallestPackage is none") : "smallestPackage is " + _smallestPackage;
                    return true;
                }
                if (words[2] == "none") {
                    _smallestPackage.clear();
                    _smallestMetric = 0;
                    _message = "Default footprints may be of any size";
                    return true;
                }
                const auto metric = metricSize(words[2]);
                if (!metric) {
                    return fail(std::format("{} is not a chip size: write one as 0402 or 1005Metric", words[2]));
                }
                _smallestPackage = words[2];
                _smallestMetric = *metric;
                _message = std::format("Default footprints are {} or larger", words[2]);
                return true;
            }

            // --- sections ---

            /// The section of row `g`: the letters its first reference starts
            /// with, in upper case (`?` for none).
            [[nodiscard]] std::string sectionOf(std::size_t g) const {
                std::string letters;
                for (const char c : reference(_groups[g].front())) {
                    if (std::isalpha(static_cast<unsigned char>(c)) == 0) {
                        break;
                    }
                    letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                return letters.empty() ? std::string("?") : letters;
            }

            /// The sections there are, in order of their names (sectionName()).
            [[nodiscard]] std::vector<std::string> sections() const {
                std::vector<std::string> out;
                for (std::size_t g = 0; g < _groups.size(); ++g) {
                    if (std::string section = sectionOf(g); !std::ranges::contains(out, section)) {
                        out.push_back(std::move(section));
                    }
                }
                std::ranges::sort(out, [](const std::string& a, const std::string& b) { return nameLess(sectionName(a), sectionName(b)); });
                return out;
            }

            [[nodiscard]] bool expanded(const std::string& section) const { return _focused == section || _expanded.contains(section); }

            /// A line that can be chosen: a section's header, or a row.
            struct Item {
                std::optional<std::string> header;
                std::size_t group = 0;
            };

            /// What can be chosen, in order: each section's header and, when it
            /// is unfolded, its rows; only the section filling the screen, if one is.
            [[nodiscard]] std::vector<Item> items() const {
                std::vector<Item> out;
                for (const auto& section : sections()) {
                    if (_focused && *_focused != section) {
                        continue;
                    }
                    out.push_back(Item{section, 0});
                    if (expanded(section)) {
                        for (std::size_t g = 0; g < _groups.size(); ++g) {
                            if (sectionOf(g) == section) {
                                out.push_back(Item{std::nullopt, g});
                            }
                        }
                    }
                }
                return out;
            }

            /// Where the one chosen is among items().
            [[nodiscard]] std::size_t chosenItem(const std::vector<Item>& all) const {
                const auto found = std::ranges::find_if(all, [&](const Item& item) { return _header ? item.header == _header : !item.header && item.group == _selected; });
                return found == all.end() ? 0 : static_cast<std::size_t>(found - all.begin());
            }

            void chooseItem(const Item& item) {
                if (item.header) {
                    _header = item.header;
                } else {
                    chooseRow(item.group);
                }
            }

            /// Chooses row `g`, unfolding its section.
            void chooseRow(std::size_t g) {
                _header.reset();
                _selected = g;
                _expanded.insert(sectionOf(g));
                if (_focused && *_focused != sectionOf(g)) {
                    _focused.reset();
                }
            }

            /// Moves the line chosen with Up, Down and the like, and unfolds and
            /// folds sections with Right and Left; whether it was one of those.
            bool choose(const Key& key) {
                const std::vector<Item> all = items();
                const std::size_t at = chosenItem(all);
                const std::size_t last = all.size() - 1;
                std::size_t to = at;
                switch (key.kind) {
                    case Key::Kind::Up:
                        to = at > 0 ? at - 1 : 0;
                        break;
                    case Key::Kind::Down:
                        to = std::min(at + 1, last);
                        break;
                    case Key::Kind::PageUp:
                        to = at > _page ? at - _page : 0;
                        break;
                    case Key::Kind::PageDown:
                        to = std::min(at + _page, last);
                        break;
                    case Key::Kind::Home:
                        to = 0;
                        break;
                    case Key::Kind::End:
                        to = last;
                        break;
                    case Key::Kind::Right:
                        // Unfolds a section, or goes into one unfolded.
                        if (_header && !expanded(*_header)) {
                            _expanded.insert(*_header);
                            return true;
                        }
                        to = _header ? std::min(at + 1, last) : at;
                        break;
                    case Key::Kind::Left:
                        // Goes up to a row's section, or folds it.
                        if (!_header) {
                            _header = sectionOf(_selected);
                        } else if (_focused) {
                            _focused.reset();
                        } else {
                            _expanded.erase(*_header);
                        }
                        return true;
                    default:
                        return false;
                }
                chooseItem(all[to]);
                return true;
            }

            bool browse(const Key& key) {
                if (choose(key)) {
                    return true;
                }
                if (key.kind == Key::Kind::Escape && _focused) {
                    _focused.reset();
                    return true;
                }
                if (key.kind == Key::Kind::Escape || key == Key{Key::Kind::Text, "q"}) {
                    return quit();
                }
                if (key == Key{Key::Kind::Text, ":"}) {
                    _command.clear();
                    _mode = Mode::Command;
                } else if (key == Key{Key::Kind::Text, " "} && !_header) {
                    // Space on a row marks it, and starts marking rows.
                    _marked = {_selected};
                    _mode = Mode::Multiple;
                } else if (key == Key{Key::Kind::Text, "w"}) {
                    save();
                } else if (_header) {
                    // A section's header: Return fills the screen with it.
                    if (key.kind == Key::Kind::Enter) {
                        _focused = _header;
                    }
                } else if (key.kind == Key::Kind::Enter) {
                    openPicker();
                } else if (key == Key{Key::Kind::Text, "s"}) {
                    if (_groups[_selected].size() < 2) {
                        _message = "There is only one component in this row";
                    } else {
                        startSplit(_selected);
                    }
                }
                return true;
            }

            /// Takes a key while marking rows: Space marks and unmarks the row
            /// chosen, Return opens the picker for those marked, `g` joins them
            /// into one row, Esc leaves them unmarked.
            void multiple(const Key& key) {
                if (choose(key)) {
                    return;
                }
                if (key.kind == Key::Kind::Escape) {
                    _marked.clear();
                    _mode = Mode::Browse;
                } else if (_header) {
                    return;  // a section's header: no row to mark
                } else if (key == Key{Key::Kind::Text, " "}) {
                    if (!_marked.erase(_selected)) {
                        _marked.insert(_selected);
                    }
                } else if (key == Key{Key::Kind::Text, "g"}) {
                    if (_marked.size() < 2) {
                        _message = "Mark two or more rows to group";
                        return;
                    }
                    joinMarked();
                    _mode = Mode::Browse;
                } else if (key.kind == Key::Kind::Enter) {
                    if (_marked.empty()) {
                        _message = "Mark rows with Space first";
                        return;
                    }
                    openPicker(std::vector<std::size_t>(_marked.begin(), _marked.end()));
                }
            }

            /// Joins the rows marked into one, where the first of them was, and
            /// chooses it.
            void joinMarked() {
                const std::size_t at = *_marked.begin();
                Group joined;
                for (const std::size_t g : _marked) {
                    joined.insert(joined.end(), _groups[g].begin(), _groups[g].end());
                }
                sortMembers(joined);
                for (auto g = _marked.rbegin(); g != _marked.rend(); ++g) {
                    _groups.erase(_groups.begin() + static_cast<std::ptrdiff_t>(*g));
                }
                _groups.insert(_groups.begin() + static_cast<std::ptrdiff_t>(at), std::move(joined));
                _message = std::format("Grouped {} rows", _marked.size());
                _marked.clear();
                chooseRow(at);
            }

            void startSplit(std::size_t group) {
                _mode = Mode::Split;
                _selected = group;
                _cursor = 0;
                _chosen.clear();
            }

            /// The components marked in the row being split, else the one chosen.
            [[nodiscard]] std::vector<std::size_t> taken() const {
                const Group& group = _groups[_selected];
                std::vector<std::size_t> out;
                std::ranges::copy_if(group, std::back_inserter(out), [&](std::size_t c) { return _chosen.contains(c); });
                if (out.empty()) {
                    out.push_back(group[_cursor]);
                }
                return out;
            }

            /// Takes `components` out of row `from`.
            void remove(std::size_t from, const std::vector<std::size_t>& components) {
                std::erase_if(_groups[from], [&](std::size_t c) { return std::ranges::contains(components, c); });
            }

            void split(const Key& key) {
                Group& group = _groups[_selected];
                switch (key.kind) {
                    case Key::Kind::Left:
                        _cursor = _cursor > 0 ? _cursor - 1 : 0;
                        return;
                    case Key::Kind::Right:
                    case Key::Kind::Tab:
                        _cursor = std::min(_cursor + 1, group.size() - 1);
                        return;
                    case Key::Kind::Home:
                        _cursor = 0;
                        return;
                    case Key::Kind::End:
                        _cursor = group.size() - 1;
                        return;
                    case Key::Kind::Escape:
                        _mode = Mode::Browse;
                        return;
                    default:
                        break;
                }
                if (key == Key{Key::Kind::Text, "s"}) {
                    _mode = Mode::Browse;
                } else if (key == Key{Key::Kind::Text, " "}) {
                    if (!_chosen.erase(group[_cursor])) {
                        _chosen.insert(group[_cursor]);
                    }
                } else if (key == Key{Key::Kind::Text, "c"}) {
                    const auto moving = taken();
                    if (moving.size() == group.size()) {
                        _message = "That is every component of the row";
                        return;
                    }
                    remove(_selected, moving);
                    _groups.insert(_groups.begin() + static_cast<std::ptrdiff_t>(_selected) + 1, moving);
                    _message = std::format("Made a new row of {}", references(moving));
                    _chosen.clear();
                    _cursor = std::min(_cursor, _groups[_selected].size() - 1);
                } else if (key == Key{Key::Kind::Text, "m"}) {
                    if (_groups.size() < 2) {
                        _message = "There is no other row";
                        return;
                    }
                    _moving = taken();
                    _from = _selected;
                    _mode = Mode::Move;
                }
            }

            void move(const Key& key) {
                if (choose(key)) {
                    return;
                }
                if (key.kind == Key::Kind::Escape) {
                    chooseRow(_from);
                    _mode = Mode::Split;
                    return;
                }
                if (key.kind != Key::Kind::Enter || _header) {
                    return;
                }
                if (_selected == _from) {
                    chooseRow(_from);
                    _mode = Mode::Split;
                    return;
                }
                const std::size_t to = _selected;
                Group& target = _groups[to];
                target.insert(target.end(), _moving.begin(), _moving.end());
                sortMembers(target);
                remove(_from, _moving);
                _message = std::format("Moved {}", references(_moving));
                _chosen.clear();
                if (_groups[_from].empty()) {
                    _groups.erase(_groups.begin() + static_cast<std::ptrdiff_t>(_from));
                    chooseRow(to > _from ? to - 1 : to);
                    _mode = Mode::Browse;
                } else {
                    chooseRow(_from);
                    _cursor = std::min(_cursor, _groups[_from].size() - 1);
                    _mode = Mode::Split;
                }
            }

            // --- the footprint picker ---

            static constexpr std::string_view allLibraries = "All";

            /// The footprints of library `source` (of _sources): names, or for
            /// `All` library IDs.
            const std::vector<std::string>& footprintsOf(std::size_t source) {
                if (source == 0) {
                    if (!_all) {
                        _all.emplace();
                        for (std::size_t i = 1; i < _sources.size(); ++i) {
                            for (const auto& name : footprintsOf(i)) {
                                _all->push_back(_sources[i] + ":" + name);
                            }
                        }
                    }
                    return *_all;
                }
                const std::string& nickname = _sources[source];
                auto found = _listed.find(nickname);
                if (found == _listed.end()) {
                    found = _listed.emplace(nickname, _source.catalogue.footprints ? _source.catalogue.footprints(nickname) : std::vector<std::string>{}).first;
                }
                return found->second;
            }

            /// The library ID of footprint `item` of library `source`.
            std::string libraryId(std::size_t source, std::size_t item) {
                const std::string& name = footprintsOf(source)[item];
                return source == 0 ? name : _sources[source] + ":" + name;
            }

            /// How the board's parts are mostly mounted, by the footprints given
            /// so far: through hole when more are in libraries whose names say
            /// `THT` than say `SMD` (ignoring case), else surface mounted.
            [[nodiscard]] Mounting mounting() const {
                std::ptrdiff_t lean = 0;  // through hole less surface mounted
                for (const auto& footprint : _footprints) {
                    std::string library = footprint.substr(0, footprint.find(':'));
                    std::ranges::transform(library, library.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    lean += (library.find("THT") != std::string::npos ? 1 : 0) - (library.find("SMD") != std::string::npos ? 1 : 0);
                }
                return lean > 0 ? Mounting::ThroughHole : Mounting::SurfaceMount;
            }

            /// The footprint row `g`'s components are likely to have
            /// (likelyFootprint()), or in library `library` if one is given
            /// (likelyFootprintIn()), when that of each of its kinds is the same.
            [[nodiscard]] std::string likelyFootprintOf(std::size_t g, std::optional<std::string_view> library = std::nullopt) const {
                std::optional<std::string> likely;
                for (const std::size_t k : kindsOf(_groups[g])) {
                    const auto of = library ? likelyFootprintIn(sectionOf(g), _kinds[k], *library, _smallestMetric)
                                            : likelyFootprint(sectionOf(g), _kinds[k], mounting(), _smallestMetric);
                    if (!of || (likely && *likely != *of)) {
                        return {};
                    }
                    likely = of;
                }
                return likely.value_or(std::string());
            }

            /// Opens the picker on the row chosen, in the libraries' column, at its
            /// footprint if it has one, else at the one it is likely to have
            /// (likelyFootprintOf()) if there is that,
            /// else on the first library there is of those its references'
            /// letters are likely in (likelyLibraries()), else on All.
            void openPicker(std::vector<std::size_t> targets = {}) {
                _targets = targets.empty() ? std::vector<std::size_t>{_selected} : std::move(targets);
                _mode = Mode::Footprint;
                _typed.clear();
                // Its rows, as drawPicker() will have them, to centre in.
                _pickerRows = std::max<std::size_t>(_screen.size().second, 6) - 5;
                _library = 0;
                _item = 0;
                _libraryTop = 0;
                _itemTop = 0;
                _inItems = false;  // in the libraries
                const auto footprint = targetsFootprint();
                if (!footprint) {
                    return;  // several: All
                }
                if (!footprint->empty() && openAt(*footprint)) {
                    return;
                }
                if (footprint->empty() && openAt(targetsLikely())) {
                    return;
                }
                // The libraries likely, those for how the board is mounted first.
                std::vector<std::string_view> likely(std::from_range, likelyLibraries(sectionOf(_targets.front())));
                if (mounting() == Mounting::ThroughHole) {
                    std::ranges::stable_partition(likely, [](std::string_view name) { return name.find("THT") != std::string_view::npos; });
                }
                for (const std::string_view name : likely) {
                    if (const auto library = libraryNamed(name)) {
                        _library = *library;
                        chooseDefaultItem();
                        return;
                    }
                }
            }

            /// The library of `_sources` named `nickname`, or else so named
            /// ignoring case; none when there is none.
            [[nodiscard]] std::optional<std::size_t> libraryNamed(std::string_view nickname) const {
                auto library = std::ranges::find(_sources.begin() + 1, _sources.end(), nickname);
                if (library == _sources.end()) {
                    library = std::ranges::find_if(_sources.begin() + 1, _sources.end(), [&](const std::string& name) { return sameIgnoringCase(name, nickname); });
                }
                return library == _sources.end() ? std::nullopt : std::optional(static_cast<std::size_t>(library - _sources.begin()));
            }

            /// Chooses footprint `id`'s library, and it in its library if it is
            /// there; whether its library is.
            bool openAt(const std::string& id) {
                const std::size_t colon = id.find(':');
                if (colon == std::string::npos) {
                    return false;
                }
                const auto library = libraryNamed(std::string_view(id).substr(0, colon));
                if (!library) {
                    return false;
                }
                _library = *library;
                const auto& names = footprintsOf(_library);
                if (const auto at = std::ranges::find(names, id.substr(colon + 1)); at != names.end()) {
                    _item = static_cast<std::size_t>(at - names.begin());
                }
                centre(_item, names.size(), _itemTop);
                centre(_library, _sources.size(), _libraryTop);
                return true;
            }

            /// Chooses, in the library chosen, the row's footprint if it is
            /// there, else the one the row is likely to have there
            /// (likelyFootprintIn()), else the first; shown in the middle.
            void chooseDefaultItem() {
                _item = 0;
                _itemTop = 0;
                const std::vector<std::string>& names = footprintsOf(_library);
                const auto choose = [&](const std::string& id) {
                    const std::size_t colon = id.find(':');
                    if (id.empty() || colon == std::string::npos) {
                        return false;
                    }
                    const bool all = _library == 0;
                    if (!all && !sameIgnoringCase(std::string_view(id).substr(0, colon), _sources[_library])) {
                        return false;
                    }
                    const auto at = std::ranges::find(names, all ? id : id.substr(colon + 1));
                    if (at == names.end()) {
                        return false;
                    }
                    _item = static_cast<std::size_t>(at - names.begin());
                    return true;
                };
                const auto footprint = targetsFootprint();
                if (!(footprint && choose(*footprint))) {
                    choose(_library == 0 ? targetsLikely() : targetsLikely(std::string_view(_sources[_library])));
                }
                // Shown in the middle of the footprints, as what typing finds is.
                centre(_item, names.size(), _itemTop);
            }

            /// Moves `at`, among `count`, as Up, Down and the like do; whether it was one of those.
            bool step(const Key& key, std::size_t& at, std::size_t count) const {
                if (count == 0) {
                    return false;
                }
                const std::size_t last = count - 1;
                const std::size_t page = std::max<std::size_t>(1, _pickerRows - 1);
                switch (key.kind) {
                    case Key::Kind::Up:
                        at = at > 0 ? at - 1 : 0;
                        return true;
                    case Key::Kind::Down:
                        at = std::min(at + 1, last);
                        return true;
                    case Key::Kind::PageUp:
                        at = at > page ? at - page : 0;
                        return true;
                    case Key::Kind::PageDown:
                        at = std::min(at + page, last);
                        return true;
                    case Key::Kind::Home:
                        at = 0;
                        return true;
                    case Key::Kind::End:
                        at = last;
                        return true;
                    default:
                        return false;
                }
            }

            void pick(const Key& key) {
                if (key.kind == Key::Kind::Escape && !_typed.empty()) {
                    _typed.clear();
                    return;
                }
                if (key.kind == Key::Kind::Escape) {
                    // Back to the rows marked, if it was opened for them.
                    _mode = _marked.empty() ? Mode::Browse : Mode::Multiple;
                    return;
                }
                // Typing finds a name in the column in use (nearestName()).
                const bool typing = (key.kind == Key::Kind::Text && !key.text.empty() && static_cast<unsigned char>(key.text.front()) >= 0x20) ||
                                    (key.kind == Key::Kind::Backspace && !_typed.empty());
                if (!typing) {
                    _typed.clear();
                } else {
                    // What is typed after a second without typing starts afresh.
                    const auto at = _now();
                    if (key.kind == Key::Kind::Text && at - _typedAt > std::chrono::seconds(1)) {
                        _typed.clear();
                    }
                    _typedAt = at;
                    if (key.kind == Key::Kind::Backspace) {
                        // Back a whole character of UTF-8.
                        do {
                            _typed.pop_back();
                        } while (!_typed.empty() && (static_cast<unsigned char>(_typed.back()) & 0xC0) == 0x80);
                    } else {
                        _typed += key.text;
                    }
                    if (_typed.empty()) {
                        return;
                    }
                    // What is found is shown in the middle of its column.
                    if (_inItems) {
                        const auto& names = footprintsOf(_library);
                        _item = nearestName(names, _typed, _library == 0);
                        centre(_item, names.size(), _itemTop);
                    } else {
                        const std::size_t before = _library;
                        _library = nearestName(_sources, _typed);
                        centre(_library, _sources.size(), _libraryTop);
                        if (_library != before) {
                            chooseDefaultItem();
                        }
                    }
                    return;
                }
                const std::size_t count = footprintsOf(_library).size();
                if (_inItems) {
                    if (step(key, _item, count)) {
                        return;
                    }
                    if (key.kind == Key::Kind::Left || key.kind == Key::Kind::Tab) {
                        _inItems = false;
                    } else if (key.kind == Key::Kind::Enter && count > 0) {
                        const std::string id = libraryId(_library, _item);
                        for (const std::size_t c : targetComponents()) {
                            _footprints[c] = id;
                        }
                        _message = std::format("{} given {}", references(targetComponents()), id);
                        _marked.clear();
                        _mode = Mode::Browse;
                    }
                    return;
                }
                const std::size_t before = _library;
                if (step(key, _library, _sources.size())) {
                    if (_library != before) {
                        chooseDefaultItem();
                    }
                    return;
                }
                if ((key.kind == Key::Kind::Right || key.kind == Key::Kind::Tab || key.kind == Key::Kind::Enter) && count > 0) {
                    _inItems = true;
                }
            }

            /// `top` moved so that `at`, among `count`, is in the middle of the
            /// picker's rows, as near as there are those before and after it.
            void centre(std::size_t at, std::size_t count, std::size_t& top) const {
                const std::size_t rows = std::max<std::size_t>(1, _pickerRows);
                const std::size_t last = count > rows ? count - rows : 0;
                top = std::min(at > rows / 2 ? at - rows / 2 : 0, last);
            }

            /// `top` moved so that `at` is among the `rows` shown from it.
            static void keepShown(std::size_t at, std::size_t rows, std::size_t& top) {
                if (at < top) {
                    top = at;
                } else if (at >= top + rows) {
                    top = at + 1 - rows;
                }
            }

            /// The colours drawn with, a shade off the terminal's background:
            /// lighter where it is dark and darker where it is light.
            struct Shades {
                Rgb stripe;       ///< every other row, and every other footprint
                Rgb column;       ///< the libraries' column: darker than the background
                Rgb green;        ///< a row with a footprint
                Rgb chosenGreen;  ///< chosen
                Rgb greenStripe;  ///< every other one
            };

            [[nodiscard]] Shades shades() const {
                std::optional<Rgb> under = _screen.background();
                if (!under) {
                    // COLORFGBG, as some terminals set it, ends with the background's colour number.
                    const char* fgbg = std::getenv("COLORFGBG");
                    const std::string_view says = fgbg ? fgbg : "";
                    const std::size_t semicolon = says.find_last_of(';');
                    const std::string_view last = says.substr(semicolon == std::string_view::npos ? 0 : semicolon + 1);
                    under = last == "7" || last == "15" ? Rgb{255, 255, 255} : Rgb{0, 0, 0};
                }
                const bool light = under->red * 299 + under->green * 587 + under->blue * 114 >= 128 * 1000;
                const auto shaded = [&](Rgb colour, int by) {
                    const auto shift = [&](int v) { return std::clamp(v + (light ? -by : by), 0, 255); };
                    return Rgb{shift(colour.red), shift(colour.green), shift(colour.blue)};
                };
                const Rgb green = light ? Rgb{200, 235, 205} : Rgb{28, 68, 38};
                // The column darker still on a light background; on a dark one a
                // little darker, or where the background is too near black for
                // that, a little lighter, less so than the stripes.
                const bool nearBlack = std::max({under->red, under->green, under->blue}) < 12;
                const Rgb column = light ? shaded(*under, 28) : nearBlack ? shaded(*under, 8) : shaded(*under, -12);
                return Shades{shaded(*under, light ? 14 : 18), column, green,
                              light ? Rgb{140, 205, 150} : Rgb{50, 120, 62}, shaded(green, light ? 14 : 18)};
            }

            void drawPicker(std::vector<ScreenLine>& lines, std::size_t w, std::size_t h) {
                const std::vector<std::string>& items = footprintsOf(_library);
                std::size_t longest = columns(allLibraries);
                for (const auto& name : _sources) {
                    longest = std::max(longest, columns(name));
                }
                // The libraries' column on a shade, a column's room after them, a
                // double rule, then a column's room before the footprints, every
                // other one on a paler shade.
                const std::size_t left = std::clamp<std::size_t>(longest + 3, 9, std::max<std::size_t>(9, w / 3));
                const std::size_t right = w - left - 1;
                const Shades shade = shades();
                SpanStyle column;
                column.background = shade.column;
                const auto onColumn = [&](ScreenLine line, std::size_t width) {
                    line = fitted(std::move(line), width);
                    for (auto& span : line.spans) {
                        if (!span.style.reverse && !span.style.background) {
                            span.style.background = shade.column;
                        }
                    }
                    return line;
                };
                const auto append = [](ScreenLine& to, const ScreenLine& from) { to.spans.insert(to.spans.end(), from.spans.begin(), from.spans.end()); };
                _pickerRows = h - 5;
                keepShown(_library, _pickerRows, _libraryTop);
                keepShown(_item, _pickerRows, _itemTop);

                lines[0].spans.push_back(Span{fit("Footprint for " + references(targetComponents()), w), bold()});
                std::string rule;
                for (std::size_t i = 0; i < w; ++i) {
                    rule += "─";
                }
                lines[1].spans.push_back(Span{rule, {}});
                const std::string heading = _library == 0 ? std::format("All footprints ({})", items.size())
                                                         : std::format("{} ({})", _sources[_library], items.size());
                SpanStyle columnBold = bold();
                columnBold.background = shade.column;
                lines[2] = onColumn(ScreenLine{{Span{" Libraries", columnBold}}}, left);
                lines[2].spans.push_back(Span{"║", {}});
                lines[2].spans.push_back(Span{fit("  " + heading, right), bold()});

                // The one chosen in the column in use reversed, in the other on grey.
                const auto chosenStyle = [](bool inUse) {
                    SpanStyle style;
                    if (inUse) {
                        style.reverse = true;
                    } else {
                        style.background = Rgb{90, 90, 90};
                        style.foreground = Rgb{255, 255, 255};
                    }
                    return style;
                };
                for (std::size_t row = 0; row < _pickerRows; ++row) {
                    ScreenLine& line = lines[3 + row];
                    const std::size_t source = _libraryTop + row;
                    ScreenLine cell;
                    if (source < _sources.size()) {
                        cell.spans.push_back(Span{" " + fit(_sources[source], left - 2), source == _library ? chosenStyle(!_inItems) : column});
                        cell.selected = source == _library && !_inItems;
                    }
                    line = onColumn(std::move(cell), left);
                    line.spans.push_back(Span{"║", {}});
                    const std::size_t item = _itemTop + row;
                    SpanStyle ground;
                    if (item % 2 == 1) {
                        ground.background = shade.stripe;
                    }
                    if (item < items.size()) {
                        SpanStyle style = item == _item ? chosenStyle(_inItems) : ground;
                        ScreenLine shown{{Span{" ", ground}, Span{" " + fit(items[item], right - 2), style}}};
                        shown = fitted(std::move(shown), right);
                        for (auto& span : shown.spans) {
                            if (!span.style.reverse && !span.style.background) {
                                span.style.background = ground.background;
                            }
                        }
                        append(line, shown);
                        line.selected = line.selected || (item == _item && _inItems);
                    } else if (items.empty() && row == 0) {
                        SpanStyle grey;
                        grey.foreground = Rgb{128, 128, 128};
                        line.spans.push_back(Span{fit("  No footprints", right), grey});
                    }
                }
                lines[h - 1].spans.push_back(Span{fit(" ↑↓ choose  ←→ libraries or footprints  ⏎ pick  Esc back", w), {}});
                for (auto& line : lines) {
                    line = fitted(std::move(line), w);
                }
                _screen.draw(lines, std::nullopt);
            }

            // --- drawing ---

            /// The lines describing row `g`, a line for each of its kinds.
            void describe(std::size_t g, std::vector<ScreenLine>& out) const {
                const bool marked = _mode == Mode::Multiple && _marked.contains(g);
                bool first = true;
                std::string symbol;
                for (const std::size_t k : kindsOf(_groups[g])) {
                    const ComponentKind& kind = _kinds[k];
                    ScreenLine line;
                    line.spans.push_back(Span{marked ? "* " : "  ", bold()});
                    const std::string named = "symbol = " + kind.symbol;
                    const bool again = !first && kind.symbol == symbol && !kind.shown.empty();
                    std::string text = again ? std::string(columns(named), ' ') : named;
                    for (const auto& [name, value] : kind.shown) {
                        text += std::format("  |  {} = {}", name, value);
                    }
                    line.spans.push_back(Span{std::move(text), {}});
                    out.push_back(std::move(line));
                    symbol = kind.symbol;
                    first = false;
                }
            }

            /// What the components of section `letters` are, by the class
            /// designation letters of their references: IEEE 315-1975's, and
            /// those in common use besides (`FB`, `JP`, `LED`, `RN`, `SW`), our
            /// own table; the letters themselves for others.
            static std::string sectionName(std::string_view letters) {
                static constexpr std::pair<std::string_view, std::string_view> names[] = {
                    // IEEE 315-1975's class designation letters.
                    {"A", "Assemblies"},
                    {"AR", "Amplifiers"},
                    {"AT", "Attenuators"},
                    {"B", "Motors and fans"},
                    {"BT", "Batteries"},
                    {"C", "Capacitors"},
                    {"CB", "Circuit breakers"},
                    {"CN", "Capacitor networks"},
                    {"CP", "Couplers"},
                    {"CR", "Diodes"},
                    {"D", "Diodes"},
                    {"DC", "Directional couplers"},
                    {"DL", "Delay lines"},
                    {"DS", "Displays and lamps"},
                    {"E", "Miscellaneous parts"},
                    {"EQ", "Equalisers"},
                    {"F", "Fuses"},
                    {"FL", "Filters"},
                    {"G", "Generators and oscillators"},
                    {"H", "Hardware"},
                    {"HR", "Heaters"},
                    {"HS", "Handsets"},
                    {"HT", "Headphones"},
                    {"HY", "Circulators"},
                    {"J", "Jacks"},
                    {"K", "Relays"},
                    {"L", "Inductors"},
                    {"LS", "Loudspeakers"},
                    {"M", "Meters"},
                    {"MG", "Motor-generators"},
                    {"MK", "Microphones"},
                    {"MP", "Mechanical parts"},
                    {"MT", "Mode transducers"},
                    {"N", "Subassemblies"},
                    {"P", "Plugs"},
                    {"PS", "Power supplies"},
                    {"Q", "Transistors"},
                    {"R", "Resistors"},
                    {"RT", "Thermistors"},
                    {"RV", "Varistors"},
                    {"S", "Switches"},
                    {"T", "Transformers"},
                    {"TB", "Terminal boards"},
                    {"TC", "Thermocouples"},
                    {"TP", "Test points"},
                    {"U", "Integrated circuits"},
                    {"V", "Electron tubes"},
                    {"VR", "Voltage regulators"},
                    {"W", "Wires and cables"},
                    {"X", "Sockets"},
                    {"Y", "Crystals"},
                    {"Z", "Networks"},
                    // In common use besides.
                    {"BR", "Bridge rectifiers"},
                    {"DN", "Diode networks"},
                    {"FB", "Ferrite beads"},
                    {"FD", "Fiducials"},
                    {"FID", "Fiducials"},
                    {"IC", "Integrated circuits"},
                    {"JP", "Jumpers"},
                    {"LED", "LEDs"},
                    {"MH", "Mounting holes"},
                    {"OP", "Opto-isolators"},
                    {"RN", "Resistor networks"},
                    {"SW", "Switches"},
                    {"ZD", "Zener diodes"},
                };
                const auto* const found = std::ranges::find(names, letters, &std::pair<std::string_view, std::string_view>::first);
                return found == std::ranges::end(names) ? std::string(letters) : std::format("{} ({})", found->second, letters);
            }

            /// The header of section `letters`: folded `▸` or unfolded `▾`, what its
            /// components are, how many in how many rows, and how many have
            /// footprints (`*` when any given is not saved); on green when all do.
            /// `ground` is its background: shaded for every other section.
            [[nodiscard]] ScreenLine sectionLine(const std::string& letters, std::size_t w, bool chosen, std::optional<Rgb> ground, Rgb green, Rgb chosenGreen) const {
                std::size_t rows = 0;
                std::size_t components = 0;
                std::size_t assigned = 0;
                bool changed = false;
                for (std::size_t g = 0; g < _groups.size(); ++g) {
                    if (sectionOf(g) != letters) {
                        continue;
                    }
                    ++rows;
                    components += _groups[g].size();
                    assigned += static_cast<std::size_t>(std::ranges::count_if(_groups[g], [&](std::size_t c) { return !_footprints[c].empty(); }));
                    changed = changed || unsaved(g);
                }
                const std::string left = std::format("{} {}  ·  {} in {}", expanded(letters) ? "▾" : "▸", sectionName(letters),
                                                     countOf(components, "component"), countOf(rows, "row"));
                const std::string right = std::format("{} of {} with footprints{}", assigned, components, changed ? " *" : "  ");
                ScreenLine line = fitted(ScreenLine{{Span{left, bold()}}}, w > columns(right) + 2 ? w - columns(right) - 2 : 0);
                line.spans.push_back(Span{"  " + right, {}});
                line = fitted(std::move(line), w);
                line.selected = chosen;
                const bool complete = assigned == components;
                for (auto& span : line.spans) {
                    span.style.background = complete ? (chosen ? chosenGreen : green) : ground;
                    if (chosen && !complete) {
                        span.style.background.reset();
                        span.style.reverse = true;
                    }
                }
                return line;
            }

            /// The footprint every component of row `g` has (empty when none
            /// has one); none when they differ.
            /// The components of the rows the picker gives to, in reference order.
            [[nodiscard]] Group targetComponents() const {
                Group out;
                for (const std::size_t g : _targets) {
                    out.insert(out.end(), _groups[g].begin(), _groups[g].end());
                }
                sortMembers(out);
                return out;
            }

            /// The footprint every component the picker gives to has; none
            /// when they have different ones.
            [[nodiscard]] std::optional<std::string> targetsFootprint() const {
                std::optional<std::string> common;
                for (const std::size_t g : _targets) {
                    const auto of = footprintOf(g);
                    if (!of || (common && *common != *of)) {
                        return std::nullopt;
                    }
                    common = of;
                }
                return common;
            }

            /// The footprint every row the picker gives to is likely to have
            /// (likelyFootprintOf()), in `library` if one is given; empty when
            /// they differ.
            [[nodiscard]] std::string targetsLikely(std::optional<std::string_view> library = std::nullopt) const {
                std::optional<std::string> common;
                for (const std::size_t g : _targets) {
                    const std::string of = likelyFootprintOf(g, library);
                    if (of.empty() || (common && *common != of)) {
                        return {};
                    }
                    common = of;
                }
                return common.value_or(std::string());
            }

            [[nodiscard]] std::optional<std::string> footprintOf(std::size_t g) const {
                const std::string& first = _footprints[_groups[g].front()];
                for (const std::size_t c : _groups[g]) {
                    if (_footprints[c] != first) {
                        return std::nullopt;
                    }
                }
                return first;
            }

            /// The lines of row `g`'s references, wrapped to `width` (the first
            /// to `firstWidth`); sets `cursorLine` to the one with the reference
            /// chosen, when split.
            void listReferences(std::size_t g, std::size_t width, std::size_t firstWidth, std::vector<ScreenLine>& out, std::size_t& cursorLine) const {
                const bool splitting = (_mode == Mode::Split || _mode == Mode::Move) && g == (_mode == Mode::Move ? _from : _selected) && (_mode == Mode::Move || !_header);
                // Indented under the lines describing the row.
                const std::string indent = "    ";
                ScreenLine line{{Span{indent, {}}}};
                std::size_t used = indent.size();
                const Group& group = _groups[g];
                for (std::size_t i = 0; i < group.size(); ++i) {
                    const std::size_t c = group[i];
                    const bool marked = splitting && (_mode == Mode::Move ? std::ranges::contains(_moving, c) : _chosen.contains(c));
                    const std::string text = (marked ? "*" : "") + reference(c);
                    const std::string separator = i + 1 < group.size() ? "," : "";
                    const std::size_t needs = columns(text) + separator.size() + 1;
                    if (used > indent.size() && used + needs > (out.empty() ? firstWidth : width)) {
                        out.push_back(std::move(line));
                        line = ScreenLine{{Span{indent, {}}}};
                        used = indent.size();
                    }
                    SpanStyle style;
                    if (splitting && _mode == Mode::Split && i == _cursor) {
                        style = reversed();
                        cursorLine = out.size();
                    } else if (marked) {
                        style = bold();
                    }
                    line.spans.push_back(Span{text, style});
                    line.spans.push_back(Span{separator + " ", {}});
                    used += needs;
                }
                out.push_back(std::move(line));
            }

            void draw() {
                const auto [width, height] = _screen.size();
                const std::size_t w = std::max<std::size_t>(width, 20);
                const std::size_t h = std::max<std::size_t>(height, 6);
                std::vector<ScreenLine> lines(h);

                if (_mode == Mode::Footprint) {
                    drawPicker(lines, w, h);
                    return;
                }

                // Rows with a footprint are drawn on green, a stronger one chosen;
                // every other row of a section a shade off the background, or the
                // green.
                const Shades shade = shades();
                const Rgb green = shade.green;
                const Rgb chosenGreen = shade.chosenGreen;
                const Rgb stripe = shade.stripe;
                const Rgb greenStripe = shade.greenStripe;
                std::size_t inSection = 0;  // rows drawn of the section so far
                std::size_t headers = 0;    // sections drawn so far

                // Every row's lines, then those that fit.
                std::vector<ScreenLine> body;
                std::size_t start = 0;
                std::size_t end = 0;
                std::size_t focus = 0;
                for (const Item& item : items()) {
                    const bool chosen = _header ? item.header == _header : !item.header && item.group == _selected;
                    if (item.header) {
                        if (chosen) {
                            start = focus = body.size();
                            end = start + 1;
                        }
                        const bool shaded = isOdd(headers);
                        ++headers;
                        body.push_back(sectionLine(*item.header, w, chosen, shaded ? std::optional(stripe) : std::nullopt,
                                                   shaded ? greenStripe : green, chosenGreen));
                        inSection = 0;
                        continue;
                    }
                    const std::size_t g = item.group;
                    if (chosen) {
                        start = body.size();
                    }
                    const std::size_t first = body.size();
                    // Rows are indented under their sections' headers.
                    constexpr std::size_t indent = 2;
                    const std::size_t rowWidth = w - indent;
                    describe(g, body);
                    const std::size_t described = body.size();
                    // Its footprint, at the right of its references.
                    const auto footprint = footprintOf(g);
                    std::string label = !footprint ? std::string("several footprints") : *footprint;
                    if (!label.empty()) {
                        label = "  " + fit(label, rowWidth / 2) + (unsaved(g) ? " *" : "  ");
                    }
                    const std::size_t reserved = columns(label);
                    std::vector<ScreenLine> listed;
                    std::size_t cursorLine = 0;
                    listReferences(g, rowWidth, rowWidth - reserved, listed, cursorLine);
                    if (!label.empty()) {
                        listed.front() = fitted(std::move(listed.front()), rowWidth - reserved);
                        SpanStyle style;
                        if (!footprint) {
                            style.foreground = Rgb{128, 128, 128};
                        }
                        listed.front().spans.push_back(Span{label, style});
                    }
                    if (chosen) {
                        focus = body.size() + cursorLine;
                    }
                    body.insert(body.end(), listed.begin(), listed.end());
                    // The lines describing the row chosen are highlighted (only made
                    // bold while it is split), a row with a footprint is on green, and
                    // every other row is shaded.
                    const bool assigned = footprint && !footprint->empty();
                    const bool striped = isOdd(inSection);
                    ++inSection;
                    const std::optional<Rgb> ground = assigned ? std::optional(striped ? greenStripe : green)
                                                      : striped  ? std::optional(stripe)
                                                                 : std::nullopt;
                    for (std::size_t i = first; i < body.size(); ++i) {
                        body[i] = fitted(std::move(body[i]), rowWidth);
                        const bool describing = i < described;
                        for (auto& span : body[i].spans) {
                            if (!span.style.reverse) {
                                span.style.background = ground;
                            }
                            if (!chosen || !describing) {
                                continue;
                            }
                            if (_mode == Mode::Split) {
                                span.style.bold = true;
                            } else if (assigned) {
                                span.style.background = chosenGreen;
                                span.style.bold = true;
                            } else {
                                span.style.background.reset();
                                span.style.reverse = true;
                            }
                        }
                    }
                    // The indent on the row's background, but not highlighted.
                    for (std::size_t i = first; i < body.size(); ++i) {
                        SpanStyle margin;
                        margin.background = ground;
                        body[i].spans.insert(body[i].spans.begin(), Span{std::string(indent, ' '), margin});
                    }
                    body[first].selected = chosen;
                    if (chosen) {
                        end = body.size();
                    }
                }

                const std::size_t room = h - 4;
                _page = std::max<std::size_t>(1, room / 4);
                if (_mode == Mode::Split) {
                    // The reference chosen, and as much of its row as fits.
                    if (focus < _top) {
                        _top = focus;
                    }
                    if (focus >= _top + room) {
                        _top = focus + 1 - room;
                    }
                    if (end <= _top + room && start < _top) {
                        _top = start;
                    }
                } else {
                    if (end > _top + room) {
                        _top = end - room;
                    }
                    if (start < _top) {
                        _top = start;
                    }
                }
                _top = std::min(_top, body.size() > room ? body.size() - room : 0);

                std::size_t components = 0;
                for (const auto& group : _groups) {
                    components += group.size();
                }
                lines[0].spans.push_back(Span{fit(std::format("Assign footprints  ·  {}  ·  {} in {}{}", _source.title, countOf(components, "component"),
                                                              countOf(_groups.size(), "row"), unsaved() ? "  ·  not saved" : ""),
                                                  w),
                                              bold()});
                for (std::size_t i = 0; i < room && _top + i < body.size(); ++i) {
                    lines[2 + i] = body[_top + i];
                }
                std::string hints;
                switch (_mode) {
                    case Mode::Browse:
                        hints = _header ? std::string(" ↑↓ choose  → unfold  ← fold  ⏎ this section alone") + (_focused ? "  Esc all sections" : "") + "  w save  q quit"
                                        : " ↑↓ choose  ← section  ⏎ footprint  Space mark  s split  w save  q quit";
                        break;
                    case Mode::Split:
                        hints = " ←→ choose  Space mark  c new row  m move to another row  Esc done";
                        break;
                    case Mode::Move:
                        hints = " ↑↓ choose the row  ⏎ move here  Esc cancel";
                        break;
                    case Mode::Footprint:
                        break;
                    case Mode::Quitting:
                        hints = " y save and quit  n quit without saving  Esc stay";
                        break;
                    case Mode::Command:
                        hints = ":" + _command;
                        break;
                    case Mode::Multiple:
                        hints = " ↑↓ choose  Space mark  ⏎ footprint for those marked  g group them  Esc cancel";
                        break;
                }
                std::string message = _message;
                if (_mode == Mode::Quitting) {
                    message = "Save the footprints given before quitting? (y/n)";
                }
                if (message.empty() && _mode == Mode::Move) {
                    message = std::format("Move {} to which row?", references(_moving));
                }
                SpanStyle said;
                said.bold = _mode == Mode::Quitting;
                if (_failed) {
                    said.foreground = Rgb{220, 60, 60};
                }
                lines[h - 2].spans.push_back(Span{fit(" " + message, w), said});
                lines[h - 1].spans.push_back(Span{fit(hints, w), {}});
                for (auto& line : lines) {
                    line = fitted(std::move(line), w);
                }
                // The cursor after the command being written.
                std::optional<std::pair<std::size_t, std::size_t>> cursor;
                if (_mode == Mode::Command) {
                    cursor = std::pair{h - 1, std::min(columns(hints), w - 1)};
                }
                _screen.draw(lines, cursor);
            }

            const FootprintSource& _source;
            KeySource& _keys;
            Screen& _screen;
            std::vector<ComponentKind> _kinds;
            std::vector<std::size_t> _kindOf;  ///< Each component's kind.
            std::vector<Group> _groups;

            Mode _mode = Mode::Browse;
            std::size_t _selected = 0;                ///< The row chosen,
            std::optional<std::string> _header;       ///< unless a section's header is.
            std::set<std::string> _expanded;           ///< The sections unfolded.
            std::optional<std::string> _focused;       ///< The section filling the screen.
            std::size_t _top = 0;
            std::size_t _page = 5;
            std::string _message;

            std::set<std::size_t> _marked;                     ///< Rows marked, to give one footprint or to group.

            std::size_t _cursor = 0;          ///< The reference chosen in the row being split.
            std::set<std::size_t> _chosen;    ///< The components marked there.
            std::vector<std::size_t> _moving;  ///< Those being moved,
            std::size_t _from = 0;             ///< from this row.

            std::vector<std::string> _footprints;  ///< Each component's footprint, as given here,
            std::vector<std::string> _saved;       ///< and as last saved.
            bool _failed = false;                  ///< The message says what failed.

            std::vector<std::string> _sources;  ///< `All`, then the libraries by name.
            std::map<std::string, std::vector<std::string>> _listed;  ///< Footprints by library, as listed.
            std::optional<std::vector<std::string>> _all;  ///< Every footprint, by library ID, once listed.
            std::vector<std::size_t> _targets;  ///< The rows the picker gives to.
            std::string _command;          ///< The command being written after `:`.
            std::string _smallestPackage;  ///< As set, and
            int _smallestMetric = 0;       ///< its metric size; 0 for none.
            std::string _typed;           ///< What has been typed to find, in the picker,
            std::chrono::steady_clock::time_point _typedAt;  ///< and when last.
            Clock _now;
            std::size_t _library = 0;     ///< The library chosen (of _sources),
            std::size_t _libraryTop = 0;  ///< the first shown.
            std::size_t _item = 0;       ///< The footprint chosen,
            std::size_t _itemTop = 0;    ///< the first shown.
            bool _inItems = false;       ///< Choosing among the footprints, else the libraries.
            std::size_t _pickerRows = 10;
        };

    }  // namespace

    std::span<const std::string_view> likelyLibraries(std::string_view prefix) {
        using Libraries = std::span<const std::string_view>;
        // Surface mount before through hole, as boards are mostly made now.
        static constexpr std::string_view capacitors[] = {"Capacitor_SMD", "Capacitor_THT", "Capacitor_Tantalum_SMD"};
        static constexpr std::string_view resistors[] = {"Resistor_SMD", "Resistor_THT"};
        static constexpr std::string_view inductors[] = {"Inductor_SMD", "Inductor_THT"};
        static constexpr std::string_view diodes[] = {"Diode_SMD", "Diode_THT", "Package_TO_SOT_SMD"};
        static constexpr std::string_view leds[] = {"LED_SMD", "LED_THT"};
        static constexpr std::string_view transistors[] = {"Package_TO_SOT_SMD", "Package_TO_SOT_THT"};
        static constexpr std::string_view ics[] = {"Package_SO",        "Package_QFP", "Package_DFN_QFN",    "Package_BGA",
                                                   "Package_TO_SOT_SMD", "Package_DIP", "Package_CSP",       "Package_LGA"};
        static constexpr std::string_view connectors[] = {"Connector_PinHeader_2.54mm", "Connector_PinSocket_2.54mm", "Connector_JST",
                                                          "Connector_USB",              "Connector_Molex",           "Connector"};
        static constexpr std::string_view switches[] = {"Button_Switch_SMD", "Button_Switch_THT"};
        static constexpr std::string_view crystals[] = {"Crystal", "Oscillator"};
        static constexpr std::string_view relays[] = {"Relay_SMD", "Relay_THT"};
        static constexpr std::string_view transformers[] = {"Transformer_SMD", "Transformer_THT"};
        static constexpr std::string_view fuses[] = {"Fuse"};
        static constexpr std::string_view batteries[] = {"Battery"};
        static constexpr std::string_view jumpers[] = {"Jumper", "Connector_PinHeader_2.54mm"};
        static constexpr std::string_view testPoints[] = {"TestPoint"};
        static constexpr std::string_view holes[] = {"MountingHole"};
        static constexpr std::string_view fiducials[] = {"Fiducial"};
        static constexpr std::string_view variable[] = {"Potentiometer_SMD", "Potentiometer_THT", "Varistor"};
        static constexpr std::string_view varistors[] = {"Varistor"};
        static constexpr std::string_view speakers[] = {"Buzzer_Beeper"};
        static constexpr std::string_view displays[] = {"Display", "Display_7Segment", "LED_SMD", "LED_THT"};
        static constexpr std::string_view oscillators[] = {"Oscillator", "Crystal"};
        static constexpr std::string_view opto[] = {"Package_SO", "Package_DIP", "OptoDevice"};
        static constexpr std::string_view supplies[] = {"Converter_DCDC", "Converter_ACDC"};
        static constexpr std::string_view sockets[] = {"Socket"};
        static constexpr std::pair<std::string_view, Libraries> table[] = {
            {"BR", diodes},       {"BT", batteries},  {"C", capacitors},  {"CN", capacitors},   {"CR", diodes},      {"D", diodes},
            {"DN", diodes},       {"DS", displays},   {"F", fuses},       {"FB", inductors},    {"FD", fiducials},   {"FID", fiducials},
            {"G", oscillators},   {"H", holes},       {"IC", ics},        {"J", connectors},    {"JP", jumpers},     {"K", relays},
            {"L", inductors},     {"LED", leds},      {"LS", speakers},   {"MH", holes},        {"OP", opto},        {"P", connectors},
            {"PS", supplies},     {"Q", transistors}, {"R", resistors},   {"RN", resistors},    {"RT", resistors},   {"RV", variable},
            {"S", switches},      {"SW", switches},   {"T", transformers}, {"TP", testPoints},  {"U", ics},          {"VR", variable},
            {"X", sockets},       {"Y", crystals},    {"Z", varistors},   {"ZD", diodes},
        };
        const auto* const found = std::ranges::find(table, prefix, &std::pair<std::string_view, Libraries>::first);
        return found == std::ranges::end(table) ? Libraries{} : found->second;
    }

    namespace {

        /// For parts rated up to `rating`, the most of the value plentiful in
        /// each size of a family, smallest first (0 for none, and past its sizes).
        struct RatingRow {
            double rating;
            std::array<double, 8> most;
        };

        /// Sizes of one kind of part, by footprint, and how much of a value is
        /// plentiful in each by rating.
        struct Family {
            std::span<const std::string_view> sizes;
            std::span<const RatingRow> rows;
        };

        /// The number field `names` (any, ignoring case) holds, read as a
        /// quantity; none when none holds one.
        std::optional<double> quantityOf(const std::vector<FieldValue>& fields, std::initializer_list<std::string_view> names) {
            for (const std::string_view name : names) {
                const auto found = std::ranges::find_if(fields, [&](const FieldValue& field) { return sameIgnoringCase(field.first, name); });
                if (found == fields.end()) {
                    continue;
                }
                if (const auto quantity = modification::parseQuantity(found->second)) {
                    return quantity->value;
                }
            }
            return std::nullopt;
        }

        constexpr double slack = 1.0 + 1e-9;  ///< a rating of exactly 6.3V is in the 6.3V row

        /// The smallest size of `family`, by its first row rated `rating` or
        /// more (the first row for no rating), whose most is `value` or more;
        /// none when none is.
        /// The metric size code of footprint `id`'s package, as its name says
        /// (`C_0402_1005Metric`: 1005; `CP_EIA-3216-18_Kemet-A`: 3216); none
        /// for a footprint not named by one.
        std::optional<int> footprintMetric(std::string_view id) {
            const auto digits = [&](std::size_t at) -> std::optional<int> {
                if (at + 4 > id.size() || !std::ranges::all_of(id.substr(at, 4), [](char c) { return c >= '0' && c <= '9'; })) {
                    return std::nullopt;
                }
                return std::stoi(std::string(id.substr(at, 4)));
            };
            if (const std::size_t metric = id.find("Metric"); metric != std::string_view::npos && metric >= 4) {
                return digits(metric - 4);
            }
            if (const std::size_t eia = id.find("EIA-"); eia != std::string_view::npos) {
                return digits(eia + 4);
            }
            return std::nullopt;
        }

        /// Whether footprint `id` is of a package smaller than metric size
        /// `smallestMetric` (0: none is).
        bool tooSmall(std::string_view id, int smallestMetric) {
            const auto metric = footprintMetric(id);
            return smallestMetric > 0 && metric && *metric < smallestMetric;
        }

        std::optional<std::string> smallest(const Family& family, double value, std::optional<double> rating, int smallestMetric) {
            for (const auto& row : family.rows) {
                if (rating && *rating > row.rating * slack) {
                    continue;
                }
                for (std::size_t size = 0; size < family.sizes.size(); ++size) {
                    if (value <= row.most[size] * slack && !tooSmall(family.sizes[size], smallestMetric)) {
                        return std::string(family.sizes[size]);
                    }
                }
                return std::nullopt;
            }
            return std::nullopt;
        }

        constexpr double n = 1e-9;
        constexpr double u = 1e-6;

        /// Multilayer ceramic chip capacitors (X5R, X7R; C0G at the small
        /// values), by rated voltage.
        constexpr std::string_view ceramicChipSizes[] = {
            "Capacitor_SMD:C_0201_0603Metric", "Capacitor_SMD:C_0402_1005Metric", "Capacitor_SMD:C_0603_1608Metric", "Capacitor_SMD:C_0805_2012Metric",
            "Capacitor_SMD:C_1206_3216Metric", "Capacitor_SMD:C_1210_3225Metric", "Capacitor_SMD:C_1812_4532Metric", "Capacitor_SMD:C_2220_5650Metric",
        };
        constexpr RatingRow ceramicChipRows[] = {
            //       0201      0402      0603      0805      1206      1210      1812      2220
            {6.3, {220 * n, 4.7 * u, 10 * u, 22 * u, 47 * u, 100 * u, 100 * u, 100 * u}},
            {10, {100 * n, 2.2 * u, 10 * u, 22 * u, 47 * u, 100 * u, 100 * u, 100 * u}},
            {16, {100 * n, 1 * u, 4.7 * u, 10 * u, 22 * u, 47 * u, 47 * u, 47 * u}},
            {25, {10 * n, 1 * u, 2.2 * u, 10 * u, 22 * u, 22 * u, 22 * u, 22 * u}},
            {50, {1 * n, 100 * n, 1 * u, 4.7 * u, 10 * u, 10 * u, 10 * u, 22 * u}},
            {100, {0, 10 * n, 100 * n, 1 * u, 2.2 * u, 4.7 * u, 10 * u, 10 * u}},
            {250, {0, 0, 10 * n, 47 * n, 220 * n, 470 * n, 1 * u, 1 * u}},
            {630, {0, 0, 1 * n, 10 * n, 47 * n, 100 * n, 220 * n, 470 * n}},
            {1000, {0, 0, 0, 1 * n, 10 * n, 22 * n, 47 * n, 100 * n}},
            {2000, {0, 0, 0, 0, 1 * n, 4.7 * n, 10 * n, 22 * n}},
        };

        /// Leaded ceramic capacitors (radial multilayer and disc), by rated
        /// voltage, by body diameter.
        constexpr std::string_view ceramicLeadedSizes[] = {
            "Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm", "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm",
            "Capacitor_THT:C_Disc_D7.5mm_W5.0mm_P5.00mm", "Capacitor_THT:C_Disc_D10.0mm_W2.5mm_P5.00mm",
        };
        constexpr RatingRow ceramicLeadedRows[] = {
            //       D3        D5        D7.5      D10
            {50, {100 * n, 1 * u, 4.7 * u, 10 * u}},
            {100, {47 * n, 220 * n, 1 * u, 2.2 * u}},
            {500, {1 * n, 4.7 * n, 10 * n, 22 * n}},
            {1000, {0.47 * n, 2.2 * n, 4.7 * n, 10 * n}},
            {2000, {0, 1 * n, 2.2 * n, 4.7 * n}},
            {3000, {0, 0.47 * n, 1 * n, 2.2 * n}},
        };

        /// Aluminium electrolytic chip capacitors (vertical cans), by rated
        /// voltage, by can diameter × height.
        constexpr std::string_view electrolyticChipSizes[] = {
            "Capacitor_SMD:CP_Elec_4x5.4",    "Capacitor_SMD:CP_Elec_5x5.4", "Capacitor_SMD:CP_Elec_6.3x5.4",   "Capacitor_SMD:CP_Elec_6.3x7.7",
            "Capacitor_SMD:CP_Elec_8x10",     "Capacitor_SMD:CP_Elec_10x10", "Capacitor_SMD:CP_Elec_12.5x13.5", "Capacitor_SMD:CP_Elec_16x17.5",
        };
        constexpr RatingRow electrolyticChipRows[] = {
            //       4x5.4    5x5.4    6.3x5.4  6.3x7.7  8x10      10x10     12.5x13.5 16x17.5
            {6.3, {47 * u, 100 * u, 220 * u, 330 * u, 1000 * u, 1500 * u, 3300 * u, 6800 * u}},
            {10, {33 * u, 47 * u, 100 * u, 220 * u, 680 * u, 1000 * u, 2200 * u, 4700 * u}},
            {16, {22 * u, 47 * u, 100 * u, 220 * u, 470 * u, 1000 * u, 1500 * u, 3300 * u}},
            {25, {10 * u, 22 * u, 47 * u, 100 * u, 330 * u, 470 * u, 1000 * u, 2200 * u}},
            {35, {4.7 * u, 10 * u, 33 * u, 47 * u, 220 * u, 330 * u, 680 * u, 1500 * u}},
            {50, {2.2 * u, 4.7 * u, 10 * u, 22 * u, 100 * u, 220 * u, 470 * u, 1000 * u}},
            {63, {1 * u, 2.2 * u, 4.7 * u, 10 * u, 47 * u, 100 * u, 220 * u, 470 * u}},
            {100, {0, 1 * u, 2.2 * u, 4.7 * u, 22 * u, 47 * u, 100 * u, 220 * u}},
            {250, {0, 0, 0, 0, 4.7 * u, 10 * u, 22 * u, 47 * u}},
            {400, {0, 0, 0, 0, 2.2 * u, 4.7 * u, 10 * u, 33 * u}},
        };

        /// Aluminium electrolytic radial capacitors, by rated voltage, by can
        /// diameter (in the heights usual for each).
        constexpr std::string_view electrolyticLeadedSizes[] = {
            "Capacitor_THT:CP_Radial_D5.0mm_P2.00mm",  "Capacitor_THT:CP_Radial_D6.3mm_P2.50mm",  "Capacitor_THT:CP_Radial_D8.0mm_P3.50mm",
            "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm", "Capacitor_THT:CP_Radial_D12.5mm_P5.00mm", "Capacitor_THT:CP_Radial_D16.0mm_P7.50mm",
            "Capacitor_THT:CP_Radial_D18.0mm_P7.50mm",
        };
        constexpr RatingRow electrolyticLeadedRows[] = {
            //       D5        D6.3      D8        D10       D12.5     D16        D18
            {6.3, {220 * u, 470 * u, 1000 * u, 2200 * u, 4700 * u, 10000 * u, 15000 * u}},
            {10, {100 * u, 330 * u, 680 * u, 1500 * u, 3300 * u, 6800 * u, 10000 * u}},
            {16, {100 * u, 220 * u, 470 * u, 1000 * u, 2200 * u, 4700 * u, 6800 * u}},
            {25, {47 * u, 100 * u, 330 * u, 680 * u, 1500 * u, 3300 * u, 4700 * u}},
            {35, {33 * u, 100 * u, 220 * u, 470 * u, 1000 * u, 2200 * u, 3300 * u}},
            {50, {22 * u, 47 * u, 100 * u, 220 * u, 470 * u, 1000 * u, 2200 * u}},
            {63, {10 * u, 33 * u, 68 * u, 100 * u, 330 * u, 680 * u, 1000 * u}},
            {100, {4.7 * u, 10 * u, 33 * u, 47 * u, 100 * u, 330 * u, 470 * u}},
            {200, {0, 2.2 * u, 4.7 * u, 10 * u, 33 * u, 68 * u, 100 * u}},
            {400, {0, 0, 2.2 * u, 4.7 * u, 10 * u, 33 * u, 47 * u}},
            {450, {0, 0, 1 * u, 4.7 * u, 10 * u, 22 * u, 33 * u}},
        };

        /// Solid tantalum chip capacitors (manganese dioxide), by rated voltage,
        /// by EIA case (Kemet's letter).
        constexpr std::string_view tantalumChipSizes[] = {
            "Capacitor_Tantalum_SMD:CP_EIA-2012-12_Kemet-R", "Capacitor_Tantalum_SMD:CP_EIA-3216-18_Kemet-A",
            "Capacitor_Tantalum_SMD:CP_EIA-3528-21_Kemet-B", "Capacitor_Tantalum_SMD:CP_EIA-6032-28_Kemet-C",
            "Capacitor_Tantalum_SMD:CP_EIA-7343-31_Kemet-D", "Capacitor_Tantalum_SMD:CP_EIA-7343-43_Kemet-X",
        };
        constexpr RatingRow tantalumChipRows[] = {
            //       R (2012)  A (3216)  B (3528)  C (6032)  D (7343)  X (7343-43)
            {4, {10 * u, 47 * u, 100 * u, 220 * u, 470 * u, 1000 * u}},
            {6.3, {4.7 * u, 22 * u, 47 * u, 150 * u, 330 * u, 680 * u}},
            {10, {2.2 * u, 10 * u, 22 * u, 100 * u, 220 * u, 470 * u}},
            {16, {1 * u, 4.7 * u, 10 * u, 47 * u, 100 * u, 220 * u}},
            {20, {0.47 * u, 2.2 * u, 6.8 * u, 22 * u, 68 * u, 100 * u}},
            {25, {0, 1 * u, 4.7 * u, 10 * u, 47 * u, 68 * u}},
            {35, {0, 0.47 * u, 2.2 * u, 6.8 * u, 22 * u, 47 * u}},
            {50, {0, 0.1 * u, 0.47 * u, 2.2 * u, 4.7 * u, 15 * u}},
        };

        /// Dipped tantalum bead capacitors, by rated voltage, by bead diameter.
        constexpr std::string_view tantalumLeadedSizes[] = {
            "Capacitor_THT:CP_Radial_Tantal_D4.5mm_P2.50mm", "Capacitor_THT:CP_Radial_Tantal_D5.0mm_P2.50mm",
            "Capacitor_THT:CP_Radial_Tantal_D6.0mm_P2.50mm", "Capacitor_THT:CP_Radial_Tantal_D7.0mm_P2.50mm",
            "Capacitor_THT:CP_Radial_Tantal_D8.0mm_P5.00mm", "Capacitor_THT:CP_Radial_Tantal_D10.5mm_P5.00mm",
        };
        constexpr RatingRow tantalumLeadedRows[] = {
            //       D4.5      D5        D6        D7        D8        D10.5
            {6.3, {10 * u, 22 * u, 47 * u, 100 * u, 150 * u, 330 * u}},
            {10, {6.8 * u, 15 * u, 33 * u, 68 * u, 100 * u, 220 * u}},
            {16, {4.7 * u, 10 * u, 22 * u, 33 * u, 68 * u, 100 * u}},
            {25, {2.2 * u, 4.7 * u, 10 * u, 15 * u, 33 * u, 47 * u}},
            {35, {1 * u, 2.2 * u, 4.7 * u, 10 * u, 22 * u, 33 * u}},
            {50, {0.47 * u, 1 * u, 2.2 * u, 4.7 * u, 10 * u, 15 * u}},
        };

        /// Chip ferrite beads, by rated current: the most impedance (at
        /// 100MHz) plentiful in each size.
        constexpr std::string_view beadChipSizes[] = {
            "Inductor_SMD:L_0201_0603Metric", "Inductor_SMD:L_0402_1005Metric", "Inductor_SMD:L_0603_1608Metric",
            "Inductor_SMD:L_0805_2012Metric", "Inductor_SMD:L_1206_3216Metric",
        };
        constexpr RatingRow beadChipRows[] = {
            //       0201  0402  0603  0805  1206
            {0.2, {600, 1800, 2200, 2500, 2500}},
            {0.5, {120, 600, 1000, 1500, 2000}},
            {1, {0, 220, 600, 1000, 1000}},
            {2, {0, 120, 220, 600, 600}},
            {3, {0, 0, 120, 220, 330}},
            {6, {0, 0, 0, 120, 120}},
        };

        /// Chip inductors (multilayer and wire-wound), by rated current.
        constexpr std::string_view inductorChipSizes[] = {
            "Inductor_SMD:L_0201_0603Metric", "Inductor_SMD:L_0402_1005Metric", "Inductor_SMD:L_0603_1608Metric",
            "Inductor_SMD:L_0805_2012Metric", "Inductor_SMD:L_1206_3216Metric", "Inductor_SMD:L_1210_3225Metric",
        };
        constexpr RatingRow inductorChipRows[] = {
            //        0201     0402      0603      0805      1206      1210
            {0.1, {100 * n, 1 * u, 10 * u, 22 * u, 47 * u, 100 * u}},
            {0.3, {22 * n, 220 * n, 1 * u, 4.7 * u, 10 * u, 22 * u}},
            {0.5, {10 * n, 47 * n, 470 * n, 2.2 * u, 4.7 * u, 10 * u}},
            {1, {0, 10 * n, 100 * n, 1 * u, 2.2 * u, 4.7 * u}},
            {2, {0, 0, 0, 470 * n, 1 * u, 2.2 * u}},
            {3, {0, 0, 0, 0, 470 * n, 1 * u}},
        };

        constexpr Family ceramicChip{ceramicChipSizes, ceramicChipRows};
        constexpr Family ceramicLeaded{ceramicLeadedSizes, ceramicLeadedRows};
        constexpr Family electrolyticChip{electrolyticChipSizes, electrolyticChipRows};
        constexpr Family electrolyticLeaded{electrolyticLeadedSizes, electrolyticLeadedRows};
        constexpr Family inductorChip{inductorChipSizes, inductorChipRows};
        constexpr Family tantalumChip{tantalumChipSizes, tantalumChipRows};
        constexpr Family tantalumLeaded{tantalumLeadedSizes, tantalumLeadedRows};
        constexpr Family beadChip{beadChipSizes, beadChipRows};

        /// Resistors: each size's rated power, and the range of resistance
        /// plentiful in it (0Ω jumpers in every size).  Thick-film chips, and
        /// leaded metal and carbon film (the larger wire-wound too, below 1Ω),
        /// lying flat.
        struct ResistorSize {
            std::string_view footprint;
            double power;
            double least;
            double most;
        };
        constexpr ResistorSize resistorChipSizes[] = {
            {"Resistor_SMD:R_0201_0603Metric", 0.05, 1, 10e6},       {"Resistor_SMD:R_0402_1005Metric", 0.0625, 1, 10e6},
            {"Resistor_SMD:R_0603_1608Metric", 0.1, 0.1, 10e6},      {"Resistor_SMD:R_0805_2012Metric", 0.125, 0.01, 10e6},
            {"Resistor_SMD:R_1206_3216Metric", 0.25, 0.005, 10e6},   {"Resistor_SMD:R_1210_3225Metric", 0.5, 0.01, 1e6},
            {"Resistor_SMD:R_2010_5025Metric", 0.75, 0.01, 1e6},     {"Resistor_SMD:R_2512_6332Metric", 1, 0.001, 1e6},
        };
        /// DIN 0207 (¼W) before 0204 (⅛W): it is the one with the most parts.
        constexpr ResistorSize resistorLeadedSizes[] = {
            {"Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal", 0.25, 1, 10e6},
            {"Resistor_THT:R_Axial_DIN0309_L9.0mm_D3.2mm_P12.70mm_Horizontal", 0.5, 1, 10e6},
            {"Resistor_THT:R_Axial_DIN0411_L9.9mm_D3.6mm_P12.70mm_Horizontal", 1, 0.1, 1e6},
            {"Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal", 2, 0.1, 1e6},
            {"Resistor_THT:R_Axial_DIN0516_L15.5mm_D5.0mm_P20.32mm_Horizontal", 3, 0.1, 1e6},
        };

        std::optional<std::string> smallestResistor(std::span<const ResistorSize> sizes, double resistance, std::optional<double> power, int smallestMetric) {
            for (const auto& size : sizes) {
                if (tooSmall(size.footprint, smallestMetric)) {
                    continue;
                }
                if (power && *power > size.power * slack) {
                    continue;
                }
                if (resistance == 0 || (resistance * slack >= size.least && resistance <= size.most * slack)) {
                    return std::string(size.footprint);
                }
            }
            return std::nullopt;
        }

        /// Whether symbol `symbol` (a library ID) is of a polarised capacitor:
        /// its name, ignoring case, starts `CP` or holds `Polari`.
        bool polarised(std::string_view symbol) {
            std::string name(symbol.substr(symbol.find(':') == std::string_view::npos ? 0 : symbol.find(':') + 1));
            std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return name.starts_with("cp") || name.find("polari") != std::string::npos;
        }

        /// Whether `text` holds `word`, ignoring case.
        bool says(std::string_view text, std::string_view word) {
            std::string folded(text);
            std::ranges::transform(folded, folded.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return folded.find(word) != std::string::npos;
        }

        /// Whether a capacitor of kind `kind` is tantalum: its symbol's name
        /// or a field's value says `tantal`, ignoring case.
        bool tantalum(const ComponentKind& kind) {
            return says(kind.symbol, "tantal") || std::ranges::any_of(kind.fields, [](const FieldValue& field) { return says(field.second, "tantal"); });
        }

        /// A ferrite bead's impedance (at the frequency it is rated at) and
        /// rated current: from its Impedance and Current (or Rated Current)
        /// fields, else its Value's parts (`600R@100MHz, 1A`, `120Ω`), its
        /// impedance the part before any `@`, without a unit or in Ω.
        std::pair<std::optional<double>, std::optional<double>> beadRatings(const ComponentKind& kind) {
            std::optional<double> impedance = quantityOf(kind.fields, {"Impedance"});
            std::optional<double> current = quantityOf(kind.fields, {"Current", "Rated Current"});
            const std::string value = valueOf(kind.fields, "Value");
            for (std::size_t start = 0; start <= value.size();) {
                const std::size_t comma = std::min(value.find(',', start), value.size());
                std::string_view part = std::string_view(value).substr(start, comma - start);
                part = part.substr(0, part.find('@'));
                part.remove_prefix(std::min(part.find_first_not_of(" \t"), part.size()));
                part = part.substr(0, part.find_last_not_of(" \t") + 1);
                if (const auto quantity = modification::parseQuantity(part)) {
                    if ((quantity->unit.empty() || quantity->unit == "Ω") && !impedance) {
                        impedance = quantity->value;
                    } else if (quantity->unit == "A" && !current) {
                        current = quantity->value;
                    }
                }
                start = comma + 1;
            }
            return {impedance, current};
        }

    }  // namespace

    namespace {

        /// What a capacitor's dielectric is, as far as the choice of footprint goes.
        enum class Dielectric { Ceramic, Electrolytic, Tantalum };

        /// likelyFootprint(), through hole if `leaded`, and for a capacitor,
        /// taken as of `dielectric`.
        std::optional<std::string> likelyOf(std::string_view prefix, const ComponentKind& kind, bool leaded, Dielectric dielectric, int smallestMetric) {
            const std::vector<FieldValue> fields = sortingFields(kind);
            if (prefix == "C") {
                const auto capacitance = quantityOf(fields, {"Capacitance"});
                if (!capacitance || *capacitance <= 0) {
                    return std::nullopt;
                }
                const Family& family = dielectric == Dielectric::Tantalum       ? (leaded ? tantalumLeaded : tantalumChip)
                                       : dielectric == Dielectric::Electrolytic ? (leaded ? electrolyticLeaded : electrolyticChip)
                                                                                : (leaded ? ceramicLeaded : ceramicChip);
                return smallest(family, *capacitance, quantityOf(fields, {"Voltage", "Rated Voltage"}), smallestMetric);
            }
            if (prefix == "R") {
                const auto resistance = quantityOf(fields, {"Resistance"});
                if (!resistance || *resistance < 0) {
                    return std::nullopt;
                }
                return smallestResistor(leaded ? std::span<const ResistorSize>(resistorLeadedSizes) : std::span<const ResistorSize>(resistorChipSizes),
                                        *resistance, quantityOf(fields, {"Power", "Rated Power"}), smallestMetric);
            }
            if (prefix == "FB" && !leaded) {
                const auto [impedance, current] = beadRatings(kind);
                if (!impedance || *impedance <= 0) {
                    return std::nullopt;
                }
                return smallest(beadChip, *impedance, current, smallestMetric);
            }
            if (prefix == "L" && !leaded) {
                const auto inductance = quantityOf(fields, {"Inductance"});
                if (!inductance || *inductance <= 0) {
                    return std::nullopt;
                }
                return smallest(inductorChip, *inductance, quantityOf(fields, {"Current", "Rated Current", "Saturation Current"}), smallestMetric);
            }
            return std::nullopt;
        }

        Dielectric dielectricOf(const ComponentKind& kind) {
            return tantalum(kind) ? Dielectric::Tantalum : polarised(kind.symbol) ? Dielectric::Electrolytic : Dielectric::Ceramic;
        }

    }  // namespace

    std::optional<std::string> likelyFootprint(std::string_view prefix, const ComponentKind& kind, Mounting mounting, int smallestMetric) {
        return likelyOf(prefix, kind, mounting == Mounting::ThroughHole, dielectricOf(kind), smallestMetric);
    }

    std::optional<std::string> likelyFootprintIn(std::string_view prefix, const ComponentKind& kind, std::string_view library, int smallestMetric) {
        const auto in = [&](const std::optional<std::string>& id) {
            return id && id->find(':') != std::string::npos && sameIgnoringCase(std::string_view(*id).substr(0, id->find(':')), library);
        };
        // Its own dielectric first, then the others; mounted as the library's
        // name says, else either way.
        const Dielectric own = dielectricOf(kind);
        std::vector<Dielectric> dielectrics{own};
        for (const Dielectric other : {Dielectric::Ceramic, Dielectric::Electrolytic, Dielectric::Tantalum}) {
            if (other != own) {
                dielectrics.push_back(other);
            }
        }
        std::vector<bool> leaded;
        if (says(library, "tht")) {
            leaded = {true};
        } else if (says(library, "smd")) {
            leaded = {false};
        } else {
            leaded = {false, true};
        }
        for (const Dielectric dielectric : dielectrics) {
            for (const bool through : leaded) {
                if (auto id = likelyOf(prefix, kind, through, dielectric, smallestMetric); in(id)) {
                    return id;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<int> metricSize(std::string_view package) {
        // Imperial chip sizes, by their metric codes.
        static constexpr std::pair<std::string_view, int> imperial[] = {
            {"01005", 402}, {"0201", 603}, {"0402", 1005}, {"0603", 1608}, {"0805", 2012}, {"1206", 3216},
            {"1210", 3225}, {"1806", 4516}, {"1812", 4532}, {"2010", 5025}, {"2220", 5650}, {"2512", 6332},
        };
        const auto* const found = std::ranges::find(imperial, package, &std::pair<std::string_view, int>::first);
        if (found != std::ranges::end(imperial)) {
            return found->second;
        }
        // Metric: `1005Metric`, `1005M` or `1005m`.
        std::string_view code = package;
        for (const std::string_view suffix : {"Metric", "metric", "M", "m"}) {
            if (code.ends_with(suffix)) {
                code.remove_suffix(suffix.size());
                break;
            }
        }
        if (code == package || code.size() != 4 || code.find_first_not_of("0123456789") != std::string_view::npos) {
            return std::nullopt;
        }
        return std::stoi(std::string(code));
    }

    std::size_t nearestName(std::span<const std::string> names, std::string_view typed, bool afterColon) {
        const auto fold = [](char c) { return static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c))); };
        // How near `name` is: how long it agrees with what was typed, and then
        // how far its next character is from the one typed there (none past
        // its end counting as the least character).
        const auto nearness = [&](std::string_view name) {
            std::size_t agree = 0;
            while (agree < name.size() && agree < typed.size() && fold(name[agree]) == fold(typed[agree])) {
                ++agree;
            }
            const int next = agree < name.size() ? fold(name[agree]) : 0;
            const int apart = agree == typed.size() ? 0 : std::abs(next - fold(typed[agree]));
            return std::pair{agree, apart};
        };
        const auto nearer = [](std::pair<std::size_t, int> a, std::pair<std::size_t, int> b) {
            return a.first > b.first || (a.first == b.first && a.second < b.second);
        };
        std::size_t best = 0;
        std::optional<std::pair<std::size_t, int>> bestNearness;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::string_view name = names[i];
            auto near = nearness(name);
            if (const std::size_t colon = name.find(':'); afterColon && colon != std::string_view::npos) {
                if (const auto bare = nearness(name.substr(colon + 1)); nearer(bare, near)) {
                    near = bare;
                }
            }
            if (!bestNearness || nearer(near, *bestNearness)) {
                best = i;
                bestNearness = near;
            }
        }
        return best;
    }

    bool runFootprintAssigner(const FootprintSource& source, KeySource& keys, Screen& screen, Clock now) {
        if (source.components.empty()) {
            return false;
        }
        return Assigner(source, keys, screen, std::move(now)).run();
    }

}  // namespace qicad::tool
