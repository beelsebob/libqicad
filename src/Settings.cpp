/// @file
/// Board and schematic settings by name: the values, the shared page settings,
/// and the project's settings, known (as `docs/Project File Format.md` and the
/// documents it refers to describe them) or merely stored.
#include "Detail/Settings.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <ranges>
#include <tuple>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Project.hpp"
#include "QiCad/Settings.hpp"

namespace qicad {

    std::string_view to_string(SettingFile file) noexcept {
        switch (file) {
            case SettingFile::Board:
                return "board";
            case SettingFile::Schematic:
                return "schematic";
            case SettingFile::Project:
                return "project";
        }
        return "project";
    }

    std::string_view to_string(SettingType type) noexcept {
        switch (type) {
            case SettingType::Boolean:
                return "boolean";
            case SettingType::Integer:
                return "integer";
            case SettingType::Real:
                return "real";
            case SettingType::String:
                return "string";
            case SettingType::Point:
                return "point";
            case SettingType::Colour:
                return "colour";
            case SettingType::Value:
                return "value";
        }
        return "value";
    }

    namespace {

        std::string_view trimmed(std::string_view text) {
            const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
            while (!text.empty() && space(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && space(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        std::optional<double> number(std::string_view text) {
            text = trimmed(text);
            if (!text.empty() && text.front() == '+') {
                text.remove_prefix(1);
            }
            double value = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (text.empty() || error != std::errc() || end != text.data() + text.size() || !std::isfinite(value)) {
                return std::nullopt;
            }
            return value;
        }

        Error notA(std::string_view what, std::string_view text) {
            return Error{ErrorCode::InvalidValue, std::format("'{}' is not {}", text, what)};
        }

    }  // namespace

    Result<Json> parseSettingValue(SettingType type, std::string_view text) {
        switch (type) {
            case SettingType::Boolean: {
                const std::string_view word = trimmed(text);
                if (word == "true" || word == "yes") {
                    return Json(true);
                }
                if (word == "false" || word == "no") {
                    return Json(false);
                }
                return std::unexpected(notA("true or false", text));
            }
            case SettingType::Integer: {
                const std::string_view digits = trimmed(text);
                std::int64_t value = 0;
                const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
                if (digits.empty() || error != std::errc() || end != digits.data() + digits.size()) {
                    return std::unexpected(notA("a whole number", text));
                }
                return Json(value);
            }
            case SettingType::Real: {
                const auto value = number(text);
                if (!value) {
                    return std::unexpected(notA("a number", text));
                }
                return Json(*value);
            }
            case SettingType::String:
                return Json(std::string(text));
            case SettingType::Colour:
                return Json(std::string(trimmed(text)));
            case SettingType::Point: {
                const std::string_view point = trimmed(text);
                if (point.starts_with('[')) {
                    const Json parsed = Json::parse(point, nullptr, false);
                    if (parsed.is_array() && parsed.size() == 2 && parsed[0].is_number() && parsed[1].is_number()) {
                        return parsed;
                    }
                    return std::unexpected(notA("a point, X,Y", text));
                }
                const std::size_t comma = point.find(',');
                const auto x = comma == std::string_view::npos ? std::nullopt : number(point.substr(0, comma));
                const auto y = comma == std::string_view::npos ? std::nullopt : number(point.substr(comma + 1));
                if (!x || !y) {
                    return std::unexpected(notA("a point, X,Y", text));
                }
                return Json::array({*x, *y});
            }
            case SettingType::Value: {
                Json parsed = Json::parse(trimmed(text), nullptr, false);
                if (parsed.is_discarded()) {
                    return std::unexpected(notA("JSON", text));
                }
                return parsed;
            }
        }
        return std::unexpected(notA("a value", text));
    }

    std::string settingText(const Json& value) {
        return value.is_string() ? value.get<std::string>() : value.dump();
    }

}  // namespace qicad

namespace qicad::detail::settings {

    std::vector<std::string> split(std::string_view name) {
        std::vector<std::string> out;
        for (std::size_t start = 0;;) {
            const std::size_t dot = name.find('.', start);
            out.emplace_back(name.substr(start, dot - start));
            if (dot == std::string_view::npos) {
                return out;
            }
            start = dot + 1;
        }
    }

    bool isNumber(std::string_view key) {
        return !key.empty() && key.size() < 10 && key.front() != '0' && key.find_first_not_of("0123456789") == std::string_view::npos;
    }

    std::optional<Keys> keysIn(std::string_view pattern, std::string_view name) {
        std::vector<std::string_view> pieces;
        std::vector<bool> numbered;
        for (std::size_t start = 0;;) {
            const std::size_t wild = pattern.find_first_of("*#", start);
            pieces.push_back(pattern.substr(start, wild - start));
            if (wild == std::string_view::npos) {
                break;
            }
            numbered.push_back(pattern[wild] == '#');
            start = wild + 1;
        }
        if (pieces.size() == 1) {
            return pattern == name ? std::optional(Keys{}) : std::nullopt;
        }
        if (!name.starts_with(pieces.front()) || !name.ends_with(pieces.back()) || name.size() < pieces.front().size() + pieces.back().size()) {
            return std::nullopt;
        }
        Keys keys;
        std::size_t at = pieces.front().size();
        const std::size_t last = name.size() - pieces.back().size();
        for (std::size_t i = 1; i + 1 < pieces.size(); ++i) {
            const std::size_t found = name.find(pieces[i], at + 1);
            if (found == std::string_view::npos || found + pieces[i].size() > last) {
                return std::nullopt;
            }
            keys.emplace_back(name.substr(at, found - at));
            at = found + pieces[i].size();
        }
        if (last <= at) {
            return std::nullopt;
        }
        keys.emplace_back(name.substr(at, last - at));
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (numbered[i] && !isNumber(keys[i])) {
                return std::nullopt;
            }
        }
        return keys;
    }

    SettingDescription instance(SettingDescription description, const Keys& keys) {
        if (!keys.empty()) {
            description.pattern = description.name;
        }
        description.path = split(description.name);
        std::size_t next = 0;
        for (std::string& member : description.path) {
            if ((member == "*" || member == "#") && next < keys.size()) {
                member = keys[next++];
            }
        }
        if (!keys.empty()) {
            description.name.clear();
            for (const std::string& member : description.path) {
                description.name += (description.name.empty() ? "" : ".") + member;
            }
        }
        return description;
    }

    Error noSetting(std::string_view name) {
        return Error{ErrorCode::InvalidArgument, std::format("there is no setting named '{}'", name)};
    }

    Result<void> checkType(const SettingDescription& description, const std::optional<Json>& value) {
        if (!value) {
            return {};
        }
        bool fits = true;
        switch (description.type) {
            case SettingType::Boolean:
                fits = value->is_boolean();
                break;
            case SettingType::Integer:
                fits = value->is_number_integer();
                break;
            case SettingType::Real:
                fits = value->is_number() && std::isfinite(value->get<double>());
                break;
            case SettingType::String:
            case SettingType::Colour:
                fits = value->is_string();
                break;
            case SettingType::Point:
                fits = value->is_array() && value->size() == 2 && (*value)[0].is_number() && (*value)[1].is_number();
                break;
            case SettingType::Value:
                break;
        }
        if (!fits) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, std::format("'{}' takes a {} value, not {}", description.name,
                                                                              to_string(description.type), value->dump())});
        }
        if (!description.choices.empty() && !description.openChoices && !choiceName(description, *value)) {
            std::string choices;
            for (std::size_t i = 0; i < description.choices.size(); ++i) {
                choices += (i == 0 ? "" : i + 1 == description.choices.size() ? " or " : ", ") + description.choices[i];
            }
            return std::unexpected(Error{ErrorCode::InvalidValue, std::format("'{}' is not one of the values of {}: give {}", settingText(*value),
                                                                              description.name, choices)});
        }
        return {};
    }


    // --- changing only the forms that hold settings ------------------------------

    namespace {

        /// Reads the S-expression text a form at a time: strings with their
        /// escapes, and comments, which begin `#` where a line does.
        class FormScanner {
        public:
            explicit FormScanner(std::string_view text) : _text(text) {}

            /// Passes over blanks and comments.
            void skipBlank() {
                while (_at < _text.size()) {
                    const char c = _text[_at];
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                        ++_at;
                    } else if (c == '#' && atLineStart(_at)) {
                        while (_at < _text.size() && _text[_at] != '\n') {
                            ++_at;
                        }
                    } else {
                        return;
                    }
                }
            }

            /// The atom here, passed over (empty if there is none).
            std::string_view atom() {
                const std::size_t start = _at;
                if (_at < _text.size() && _text[_at] == '"') {
                    skipString();
                    return _text.substr(start + 1, _at - start - 2);
                }
                while (_at < _text.size() && !std::string_view(" \t\r\n()\"").contains(_text[_at])) {
                    ++_at;
                }
                return _text.substr(start, _at - start);
            }

            /// Passes over the list or atom here; false if the text ends first.
            bool skipItem() {
                if (_at >= _text.size()) {
                    return false;
                }
                if (_text[_at] != '(') {
                    atom();
                    return true;
                }
                std::size_t depth = 0;
                while (_at < _text.size()) {
                    const char c = _text[_at];
                    if (c == '"') {
                        skipString();
                        continue;
                    }
                    if (c == '#' && atLineStart(_at)) {
                        skipBlank();
                        continue;
                    }
                    ++_at;
                    if (c == '(') {
                        ++depth;
                    } else if (c == ')' && --depth == 0) {
                        return true;
                    }
                }
                return false;
            }

            [[nodiscard]] std::size_t at() const { return _at; }
            [[nodiscard]] bool atEnd() const { return _at >= _text.size(); }
            [[nodiscard]] char here() const { return _text[_at]; }
            void advance() { ++_at; }

            /// Where the blanks before `position` on its line begin.
            [[nodiscard]] std::size_t lineStart(std::size_t position) const {
                std::size_t start = position;
                while (start > 0 && (_text[start - 1] == ' ' || _text[start - 1] == '\t')) {
                    --start;
                }
                return start == 0 || _text[start - 1] == '\n' ? start : position;
            }

        private:
            [[nodiscard]] bool atLineStart(std::size_t position) const { return lineStart(position) != position || position == 0 || _text[position - 1] == '\n'; }

            void skipString() {
                ++_at;
                while (_at < _text.size() && _text[_at] != '"') {
                    _at += _text[_at] == '\\' ? 2U : 1U;
                }
                _at = std::min(_at + 1, _text.size());
            }

            std::string_view _text;
            std::size_t _at = 0;
        };

        Error notADocument(std::string_view root) {
            return Error{ErrorCode::InvalidSyntax, std::format("the text is not one ({} ...) list", root)};
        }

        const TopLevelForm* formNamed(const std::vector<TopLevelForm>& forms, std::string_view head) {
            const auto found = std::ranges::find(forms, head, &TopLevelForm::head);
            return found == forms.end() ? nullptr : &*found;
        }

        /// The text of the `version` form, its blanks left out.
        std::string versionText(std::string_view text, const std::vector<TopLevelForm>& forms) {
            const TopLevelForm* version = formNamed(forms, "version");
            std::string out;
            if (version) {
                for (const char c : text.substr(version->begin, version->end - version->begin)) {
                    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                        out.push_back(c);
                    }
                }
            }
            return out;
        }

        /// The blanks a top-level form of `text` is indented by: those before
        /// the first of `forms` on a line of its own; none if there is none.
        std::string_view indentOf(std::string_view text, const std::vector<TopLevelForm>& forms) {
            for (const auto& form : forms) {
                if (form.lineStart != form.begin) {
                    return text.substr(form.lineStart, form.begin - form.lineStart);
                }
            }
            return {};
        }

        /// `form` with the indentation of each of its lines in units of `from`
        /// made the same number of units of `to`.
        std::string reindented(std::string_view form, std::string_view from, std::string_view to) {
            if (from.empty() || to.empty() || from == to) {
                return std::string(form);
            }
            std::string out;
            for (std::size_t start = 0; start < form.size();) {
                const std::size_t newline = form.find('\n', start);
                std::string_view line = form.substr(start, newline == std::string_view::npos ? std::string_view::npos : newline + 1 - start);
                if (start != 0) {
                    while (line.starts_with(from)) {
                        out += to;
                        line.remove_prefix(from.size());
                    }
                }
                out += line;
                start = newline == std::string_view::npos ? form.size() : newline + 1;
            }
            return out;
        }

    }  // namespace

    Result<std::vector<TopLevelForm>> topLevelForms(std::string_view text, std::string_view root) {
        FormScanner scan(text);
        scan.skipBlank();
        if (scan.atEnd() || scan.here() != '(') {
            return std::unexpected(notADocument(root));
        }
        scan.advance();
        scan.skipBlank();
        if (scan.atom() != root) {
            return std::unexpected(notADocument(root));
        }
        std::vector<TopLevelForm> out;
        while (true) {
            scan.skipBlank();
            if (scan.atEnd()) {
                return std::unexpected(notADocument(root));
            }
            if (scan.here() == ')') {
                return out;
            }
            const std::size_t begin = scan.at();
            if (scan.here() != '(') {
                scan.atom();
                continue;
            }
            FormScanner head = scan;
            head.advance();
            head.skipBlank();
            TopLevelForm form{std::string(head.atom()), begin, 0, scan.lineStart(begin)};
            if (!scan.skipItem()) {
                return std::unexpected(notADocument(root));
            }
            form.end = scan.at();
            out.push_back(std::move(form));
        }
    }

    Result<std::string> withOnly(std::string_view text, std::string_view root, std::span<const std::string_view> heads) {
        auto forms = topLevelForms(text, root);
        if (!forms) {
            return std::unexpected(forms.error());
        }
        std::string out = "(" + std::string(root);
        for (const auto& form : *forms) {
            if (std::ranges::find(heads, form.head) != heads.end()) {
                out += "\n\t";
                out += text.substr(form.begin, form.end - form.begin);
            }
        }
        return out + "\n)\n";
    }

    Result<std::string> splice(std::string_view original, std::string_view written, std::string_view root, std::span<const std::string_view> order,
                               std::span<const std::string_view> changed) {
        auto theirs = topLevelForms(original, root);
        if (!theirs) {
            return std::unexpected(theirs.error());
        }
        auto ours = topLevelForms(written, root);
        if (!ours) {
            return std::unexpected(ours.error());
        }
        if (versionText(original, *theirs) != versionText(written, *ours)) {
            return std::unexpected(Error{ErrorCode::ConversionRefused, "the settings would be written in another format version than the file's"});
        }
        struct Edit {
            std::size_t begin;
            std::size_t end;
            std::string text;
        };
        // The forms written are indented as the file's are.
        const std::string_view ourIndent = indentOf(written, *ours);
        const std::string_view theirIndent = indentOf(original, *theirs);
        std::vector<Edit> edits;
        const auto headed = [](const std::vector<TopLevelForm>& forms, std::string_view head) {
            std::vector<const TopLevelForm*> out;
            for (const auto& form : forms) {
                if (form.head == head) {
                    out.push_back(&form);
                }
            }
            return out;
        };
        const std::string_view indent = !theirIndent.empty() ? theirIndent : !ourIndent.empty() ? ourIndent : std::string_view("\t");
        for (const std::string_view head : changed) {
            // Every form of the head goes, and those written take the place of the first.
            const auto olds = headed(*theirs, head);
            std::string text;
            for (const TopLevelForm* now : headed(*ours, head)) {
                text += (text.empty() ? "" : "\n" + std::string(indent)) + reindented(written.substr(now->begin, now->end - now->begin), ourIndent, theirIndent);
            }
            for (std::size_t i = 0; i < olds.size(); ++i) {
                const TopLevelForm* old = olds[i];
                if (i == 0 && !text.empty()) {
                    edits.push_back(Edit{old->begin, old->end, text});
                    continue;
                }
                // The form goes, with the line break and blanks before it.
                std::size_t begin = old->lineStart;
                if (begin != old->begin && begin > 0) {
                    begin -= original[begin - 1] == '\n' && begin > 1 && original[begin - 2] == '\r' ? 2U : 1U;
                }
                edits.push_back(Edit{begin, old->end, ""});
            }
            if (olds.empty() && !text.empty()) {
                // After the last form before it in order there is, else after the root's head.
                std::size_t after = 0;
                const auto place = std::ranges::find(order, head);
                for (auto each = order.begin(); each != place; ++each) {
                    for (const TopLevelForm* earlier : headed(*theirs, *each)) {
                        after = std::max(after, earlier->end);
                    }
                }
                if (after == 0) {
                    after = original.find(root) + root.size();
                }
                edits.push_back(Edit{after, after, "\n" + std::string(indent) + text});
            }
        }
        std::ranges::sort(edits, std::greater{}, &Edit::begin);
        std::string out(original);
        for (const Edit& edit : edits) {
            out.replace(edit.begin, edit.end - edit.begin, edit.text);
        }
        return out;
    }

    // --- paper and title block --------------------------------------------------

    std::optional<Json> paperText(const std::optional<PageSetup>& page) {
        if (!page) {
            return std::nullopt;
        }
        std::string text;
        if (const auto* name = std::get_if<std::string>(&page->size)) {
            text = *name;
        } else {
            const auto& size = std::get<Vector2d>(page->size);
            text = std::format("User {} {}", size.x(), size.y());
        }
        if (page->portrait) {
            text += " portrait";
        }
        return std::optional<Json>(std::move(text));
    }

    Result<std::optional<PageSetup>> parsePaper(const std::optional<Json>& value) {
        if (!value) {
            return std::optional<PageSetup>();
        }
        const std::string text = value->get<std::string>();
        std::vector<std::string> words;
        std::istringstream in(text);
        for (std::string word; in >> word;) {
            words.push_back(std::move(word));
        }
        PageSetup page;
        if (!words.empty() && words.back() == "portrait") {
            page.portrait = true;
            words.pop_back();
        }
        const auto wrong = [&] {
            return std::unexpected(Error{ErrorCode::InvalidValue,
                                         std::format("'{}' is not a paper: give a size such as A4, or User and a width and height in mm, then portrait if it is", text)});
        };
        if (words.size() == 1 && words.front() != "User") {
            page.size = words.front();
        } else if (words.size() == 3 && words.front() == "User") {
            const auto width = number(words[1]);
            const auto height = number(words[2]);
            if (!width || !height || *width <= 0 || *height <= 0) {
                return wrong();
            }
            page.size = Vector2d(*width, *height);
        } else {
            return wrong();
        }
        return std::optional(std::move(page));
    }

    std::optional<TitleBlock> unlessEmpty(TitleBlock block) {
        if (!block.title && !block.date && !block.revision && !block.company && block.comments.empty() && block.extra.empty()) {
            return std::nullopt;
        }
        return block;
    }

    // --- the project's settings ----------------------------------------------------

    namespace {

        SettingDescription known(std::string name, SettingType type, std::string unit, std::string description, std::optional<Json> defaultValue = {}) {
            auto path = split(name);
            return SettingDescription{std::move(name), std::move(path), SettingFile::Project, type, std::move(unit), std::move(description),
                                      std::move(defaultValue), {}, {}};
        }

        /// Every project setting documented, as far as it is.
        const std::vector<SettingDescription>& catalogue() {
            static const std::vector<SettingDescription> all = [] {
                using enum SettingType;
                std::vector<SettingDescription> out;
                const auto add = [&](std::string name, SettingType type, std::string unit, std::string description, std::optional<Json> defaultValue = {}) {
                    out.push_back(known(std::move(name), type, std::move(unit), std::move(description), std::move(defaultValue)));
                };

                // The values of the last added, when they are few.
                const auto oneOf = [&](std::vector<std::string> choices, std::string kind) {
                    out.back().choices = std::move(choices);
                    out.back().kind = std::move(kind);
                };
                // ... the names of numbers, from `first` on.
                const auto numbered = [&](std::vector<std::string> names, std::string kind, int first = 0) {
                    for (std::size_t i = 0; i < names.size(); ++i) {
                        out.back().choiceValues.emplace_back(first + static_cast<int>(i));
                    }
                    oneOf(std::move(names), std::move(kind));
                };
                // ... names the project gives entries of its own, any other being allowed too.
                const auto naming = [&](std::string kind) {
                    out.back().kind = std::move(kind);
                    out.back().openChoices = true;
                };
                const std::vector<std::string> severities = {"ignore", "warning", "error"};

                add("text_variables.*", String, "", "A text variable, shown for ${NAME} in text");

                // net_settings
                const std::string classes = "net_settings.classes.*.";
                add(classes + "priority", Integer, "", "The class's priority: the lower, the higher (-1 if absent)", -1);
                add(classes + "clearance", Real, "mm", "The class's copper clearance");
                add(classes + "track_width", Real, "mm", "The class's track width");
                add(classes + "via_diameter", Real, "mm", "The class's via diameter");
                add(classes + "via_drill", Real, "mm", "The class's via drill");
                add(classes + "microvia_diameter", Real, "mm", "The class's microvia diameter");
                add(classes + "microvia_drill", Real, "mm", "The class's microvia drill");
                add(classes + "diff_pair_width", Real, "mm", "The class's differential-pair width");
                add(classes + "diff_pair_gap", Real, "mm", "The class's differential-pair gap");
                add(classes + "diff_pair_via_gap", Real, "mm", "The class's differential-pair via gap");
                add(classes + "wire_width", Real, "mils", "The class's schematic wire width");
                add(classes + "bus_width", Real, "mils", "The class's schematic bus width");
                add(classes + "line_style", Integer, "", "The class's wire style");
                numbered({"default", "solid", "dash", "dot", "dash_dot", "dash_dot_dot"}, "line style", -1);
                add(classes + "schematic_color", Colour, "", "The class's schematic colour");
                add(classes + "pcb_color", Colour, "", "The class's board colour");
                add(classes + "tuning_profile", String, "", "The class's tuning profile");
                naming("tuning profile");
                add("net_settings.netclass_assignments.*.#", String, "", "A net class the net is given explicitly");
                naming("net class");
                add("net_settings.netclass_patterns.#.pattern", String, "", "The pattern of net names given the class");
                add("net_settings.netclass_patterns.#.netclass", String, "", "The net class the nets matching the pattern are given");
                naming("net class");
                add("net_settings.net_colors.*", Colour, "", "The colour of the net");

                // board.design_settings
                const std::string ds = "board.design_settings.";
                add(ds + "track_widths.#", Real, "mm", "A track width offered for routing");
                add(ds + "via_dimensions.#.diameter", Real, "mm", "A via diameter offered for routing");
                add(ds + "via_dimensions.#.drill", Real, "mm", "Its drill");
                add(ds + "diff_pair_dimensions.#.width", Real, "mm", "A differential-pair width offered for routing");
                add(ds + "diff_pair_dimensions.#.gap", Real, "mm", "Its gap");
                add(ds + "diff_pair_dimensions.#.via_gap", Real, "mm", "Its via gap");
                add(ds + "rule_severities.*", String, "", "The severity of a design-rule check: ignore, warning or error");
                oneOf(severities, "severity");
                add(ds + "drc_exclusions.#", Value, "", "A design-rule violation excluded");
                const std::string rules = ds + "rules.";
                add(rules + "min_clearance", Real, "mm", "Copper clearance, without a custom rule", 0.0);
                add(rules + "min_connection", Real, "mm", "Zone connection width");
                add(rules + "min_track_width", Real, "mm", "Track and routed-arc width");
                add(rules + "min_via_annular_width", Real, "mm", "Via and drilled-pad annular ring");
                add(rules + "min_via_diameter", Real, "mm", "Via diameter (not microvias)");
                add(rules + "min_through_hole_diameter", Real, "mm", "Via and drilled-pad drill (not microvias)");
                add(rules + "min_microvia_diameter", Real, "mm", "Microvia diameter");
                add(rules + "min_microvia_drill", Real, "mm", "Microvia drill");
                add(rules + "min_hole_to_hole", Real, "mm", "Drill-to-drill clearance");
                add(rules + "min_hole_clearance", Real, "mm", "Drill-to-copper clearance", 0.25);
                add(rules + "min_silk_clearance", Real, "mm", "Silkscreen clearance");
                add(rules + "min_groove_width", Real, "mm", "Routed groove width");
                add(rules + "min_resolved_spokes", Integer, "", "Thermal-relief spokes a connection needs", 2);
                add(rules + "min_text_height", Real, "mm", "Silkscreen text height");
                add(rules + "min_silk_line_width", Real, "mm", "Width of silkscreen text strokes, graphics and text-box borders", 0.08);
                add(rules + "min_text_thickness", Real, "mm", "Silkscreen text stroke thickness, in older projects (now min_silk_line_width)");
                add(rules + "min_copper_edge_clearance", Real, "mm", "Copper-to-Edge.Cuts clearance (-0.01 for half the widest edge stroke)", 0.5);
                add(rules + "max_error", Real, "mm", "How far arcs may be from their approximations");
                add(rules + "solder_mask_clearance", Real, "mm", "Mask expansion, in older projects (now the board's setup.pad_to_mask_clearance)");
                add(rules + "solder_mask_min_width", Real, "mm", "Mask web, in older projects (now the board's setup.solder_mask_min_width)");
                add(rules + "solder_mask_to_copper_clearance", Real, "mm",
                    "Mask aperture to copper, in older projects (now the board's setup.solder_mask_to_copper_clearance)");
                add(rules + "solder_paste_clearance", Real, "mm", "Paste margin, in older projects (now the board's setup.pad_to_paste_clearance)");
                add(rules + "solder_paste_margin_ratio", Real, "", "Paste ratio, in older projects (now the board's setup.pad_to_paste_clearance_ratio)");
                add(rules + "use_height_for_length_calcs", Boolean, "", "Whether lengths include the heights of vias and pads");

                const std::string defaults = ds + "defaults.";
                add(defaults + "board_outline_line_width", Real, "mm", "Line width of new board-outline graphics");
                add(defaults + "copper_line_width", Real, "mm", "Line width of new copper graphics");
                add(defaults + "courtyard_line_width", Real, "mm", "Line width of new courtyard graphics");
                add(defaults + "fab_line_width", Real, "mm", "Line width of new fabrication graphics");
                add(defaults + "other_line_width", Real, "mm", "Line width of new graphics on other layers");
                add(defaults + "silk_line_width", Real, "mm", "Line width of new silkscreen graphics");
                for (const auto& [layer, what] : {std::pair<std::string, std::string>{"copper", "copper"},
                                                  {"fab", "fabrication"},
                                                  {"other", "other-layer"},
                                                  {"silk", "silkscreen"}}) {
                    add(defaults + layer + "_text_size_h", Real, "mm", "Width of new " + what + " text");
                    add(defaults + layer + "_text_size_v", Real, "mm", "Height of new " + what + " text");
                    add(defaults + layer + "_text_thickness", Real, "mm", "Stroke thickness of new " + what + " text");
                    add(defaults + layer + "_text_italic", Boolean, "", "Whether new " + what + " text is italic");
                    add(defaults + layer + "_text_upright", Boolean, "", "Whether new " + what + " text stays upright");
                }
                for (const auto& [kind, what] : {std::pair<std::string, std::string>{"fields", "fields"},
                                                 {"text", "text"},
                                                 {"shapes", "graphics"},
                                                 {"dimensions", "dimensions"},
                                                 {"barcodes", "barcodes"}}) {
                    add(defaults + "apply_defaults_to_fp_" + kind, Boolean, "", "Whether these defaults apply to new footprint " + what);
                }
                add(defaults + "pads.width", Real, "mm", "Width of new pads");
                add(defaults + "pads.height", Real, "mm", "Height of new pads");
                add(defaults + "pads.drill", Real, "mm", "Drill of new pads");
                const std::string zones = defaults + "zones.";
                add(zones + "min_clearance", Real, "mm", "Clearance of new zones", 0.5);
                add(zones + "min_thickness", Real, "mm", "Minimum width of new zones", 0.25);
                add(zones + "fill_mode", Integer, "", "Fill of new zones", 0);
                numbered({"polygon", "hatch", "copper thieving"}, "zone fill");
                add(zones + "hatch_thickness", Real, "mm", "Hatch line width of new zones");
                add(zones + "hatch_gap", Real, "mm", "Hatch gap of new zones");
                add(zones + "hatch_orientation", Real, "degrees", "Hatch angle of new zones");
                add(zones + "hatch_smoothing_level", Integer, "", "Hatch smoothing of new zones");
                add(zones + "hatch_smoothing_value", Real, "", "Hatch smoothing ratio of new zones");
                add(zones + "border_display_style", Integer, "", "Border of new zones");
                numbered({"no hatch", "full diagonal hatch", "edge diagonal hatch", "invisible border"}, "zone border");
                add(zones + "border_hatch_pitch", Real, "mm", "Border hatch pitch of new zones");
                add(zones + "pad_connection", Integer, "", "Pad connection of new zones", 1);
                numbered({"no connection", "thermal", "solid", "thermal for through-hole pads only"}, "pad connection");
                add(zones + "thermal_relief_gap", Real, "mm", "Thermal-relief gap of new zones", 0.5);
                add(zones + "thermal_relief_spoke_width", Real, "mm", "Thermal-relief spoke width of new zones", 0.5);
                add(zones + "corner_smoothing", Integer, "", "Corners of new zones", 0);
                numbered({"none", "chamfer", "fillet"}, "corner smoothing");
                add(zones + "corner_radius", Real, "mm", "Corner chamfer or fillet of new zones");
                add(zones + "remove_islands", Integer, "", "Islands of new zones", 0);
                numbered({"always remove", "never remove", "remove below min_island_area"}, "island removal");
                add(zones + "min_island_area", Real, "mm²", "Smallest island new zones keep", 10.0);
                const std::string dimensions = defaults + "dimensions.";
                add(dimensions + "units_format", Integer, "", "Units format of new dimensions");
                add(dimensions + "text_position", Integer, "", "Text position of new dimensions");
                add(dimensions + "suppress_zeroes", Boolean, "", "Whether new dimensions suppress trailing zeroes");
                add(dimensions + "keep_text_aligned", Boolean, "", "Whether new dimensions keep their text aligned");
                add(dimensions + "arrow_length", Integer, "nm", "Arrow length of new dimensions");
                add(dimensions + "extension_offset", Integer, "nm", "Extension-line offset of new dimensions");
                add(defaults + "dimension_units", Integer, "", "Units of new dimensions");
                add(defaults + "dimension_precision", Integer, "", "Precision of new dimensions");
                const std::string teardrops = ds + "teardrop_parameters.#.";
                add(teardrops + "td_target_name", String, "", "What the teardrop preset is for");
                oneOf({"td_round_shape", "td_rect_shape", "td_track_end"}, "teardrop target");
                add(teardrops + "td_enabled", Boolean, "", "Whether teardrops of the preset are made");
                add(teardrops + "td_allow_use_two_tracks", Boolean, "", "Whether a teardrop may use two tracks");
                add(teardrops + "td_on_pad_in_zone", Boolean, "", "Whether a pad in a zone has teardrops");
                add(teardrops + "td_curve_segcount", Integer, "", "Segments of a curved teardrop");
                add(teardrops + "td_height_ratio", Real, "", "The teardrop's height, as a ratio");
                add(teardrops + "td_length_ratio", Real, "", "The teardrop's length, as a ratio");
                add(teardrops + "td_maxheight", Real, "", "The teardrop's greatest height");
                add(teardrops + "td_maxlen", Real, "", "The teardrop's greatest length");
                add(teardrops + "td_width_to_size_filter_ratio", Real, "", "The track width to pad size ratio above which no teardrop is made");
                const std::string teardropOptions = ds + "teardrop_options.#.";
                add(teardropOptions + "td_onpthpad", Boolean, "", "Teardrops on plated through-hole pads");
                add(teardropOptions + "td_onsmdpad", Boolean, "", "Teardrops on surface-mount pads");
                add(teardropOptions + "td_ontrackend", Boolean, "", "Teardrops on track ends");
                add(teardropOptions + "td_onvia", Boolean, "", "Teardrops on vias");
                add(teardropOptions + "td_onroundshapesonly", Boolean, "", "Teardrops on round shapes only");
                add(ds + "zones_allow_external_fillets", Boolean, "", "Whether zone corner smoothing may round concave corners beyond the outline", false);

                // the rest of board
                add("board.layer_pairs.#.topLayer", Integer, "", "The pair's top layer");
                add("board.layer_pairs.#.bottomLayer", Integer, "", "The pair's bottom layer");
                add("board.layer_pairs.#.enabled", Boolean, "", "Whether the pair is offered");
                add("board.layer_pairs.#.name", String, "", "The pair's name");
                add("board.layer_presets.*.activeLayer", Integer, "", "The preset's active layer");
                add("board.layer_presets.*.flipBoard", Boolean, "", "Whether the preset shows the board flipped");
                add("board.layer_presets.*.layers.#", Integer, "", "A layer the preset shows");
                add("board.layer_presets.*.renderLayers.#", String, "", "A layer of drawing the preset shows");
                for (const char* member : {"x", "y", "w", "h"}) {
                    add(std::string("board.viewports.*.") + member, Real, "", "The saved view's " + std::string(member));
                }
                add("pcbnew.page_layout_descr_file", String, "", "The board's drawing sheet");

                // schematic
                const std::string drawing = "schematic.drawing.";
                add(drawing + "intersheets_ref_show", Boolean, "", "Whether global labels show intersheet references", false);
                add(drawing + "intersheets_ref_own_page", Boolean, "", "Whether intersheet references include the label's own page", true);
                add(drawing + "intersheets_ref_short", Boolean, "", "Whether long intersheet references show only the first and last pages", false);
                add(drawing + "intersheets_ref_prefix", String, "", "Text before intersheet references", "[");
                add(drawing + "intersheets_ref_suffix", String, "", "Text after intersheet references", "]");
                add(drawing + "show_dnp_markers", Boolean, "", "Whether do-not-populate symbols are marked");
                add(drawing + "dashed_lines_dash_length_ratio", Real, "", "Dash length of dashed lines, in line widths", 12.0);
                add(drawing + "dashed_lines_gap_length_ratio", Real, "", "Gap length of dashed lines, in line widths", 3.0);
                add(drawing + "default_line_thickness", Real, "mils", "Width of lines without their own", 6.0);
                add(drawing + "default_text_size", Real, "mils", "Size of new text");
                add(drawing + "text_offset_ratio", Real, "", "Label text offset, in text heights", 0.15);
                add(drawing + "label_size_ratio", Real, "", "Label outline margin, in text heights");
                add(drawing + "overbar_offset_ratio", Real, "", "Overbar height, in text heights");
                add(drawing + "pin_symbol_size", Real, "mils", "Size of pin decorations (0: from the pin text)");
                add(drawing + "junction_size_choice", Integer, "", "Junction size: 0 to 5", 3);
                add(drawing + "hop_over_size_choice", Integer, "", "Wire hop-over size: 0 (none) to 5", 0);
                add(drawing + "operating_point_overlay_v_precision", Integer, "", "Digits of simulated voltages shown");
                add(drawing + "operating_point_overlay_v_range", String, "", "Range of simulated voltages shown");
                add(drawing + "operating_point_overlay_i_precision", Integer, "", "Digits of simulated currents shown");
                add(drawing + "operating_point_overlay_i_range", String, "", "Range of simulated currents shown");
                add("schematic.annotate_start_num", Integer, "", "The number annotation starts after", 0);
                add("schematic.annotation.sort_order", Integer, "", "Annotation order", 0);
                numbered({"X then Y", "Y then X"}, "annotation order");
                add("schematic.annotation.method", Integer, "", "Annotation numbering", 0);
                numbered({"first free after N", "sheet ×100", "sheet ×1000"}, "annotation method");
                add("schematic.annotation.reused_sheet_suffixes", Boolean, "",
                    "Whether uses of a sheet with reference suffixes of their own may repeat numbers", false);
                add("schematic.annotation.increment_pasted_suffix", Boolean, "", "Whether a pasted sheet gets the next reference suffix", true);
                add("schematic.reuse_designators", Boolean, "", "Whether annotation may reuse references given before", true);
                add("schematic.used_designators", String, "", "The references annotation has given, as C1-3,R2");
                add("schematic.subpart_id_separator", Integer, "", "Character code between a reference and its unit (0: none)");
                add("schematic.subpart_first_id", Integer, "", "Character code of the first unit");
                for (const auto& [member, what, on] : {std::tuple<std::string, std::string, bool>{"missing_fields", "missing fields", true},
                                                       {"extra_fields", "extra fields", false},
                                                       {"field_texts", "field text", true},
                                                       {"field_visibilities", "field visibility", false},
                                                       {"field_styles", "field style", false},
                                                       {"field_positions", "field position", false},
                                                       {"pin_name_number_visibilities", "pin name and number visibility", false},
                                                       {"pin_alt_function_definitions", "pin alternate functions", true},
                                                       {"exclude_from_board_flags", "exclude-from-board flags", true},
                                                       {"dnp_flags", "do-not-populate flags", false},
                                                       {"exclude_from_bom_flags", "exclude-from-BOM flags", false},
                                                       {"exclude_from_position_file_flags", "exclude-from-position-file flags", true}}) {
                    add("schematic.compare_symbols." + member, Boolean, "", "Whether library parity compares " + what, on);
                }
                add("schematic.connection_grid_size", Real, "mils", "The grid connection points should be on", 50.0);
                add("schematic.page_layout_descr_file", String, "", "The schematic's drawing sheet");
                add("schematic.plot_directory", String, "", "Where plots are written");
                add("schematic.bom_export_filename", String, "", "The BOM file name");
                add("schematic.ngspice.workbook_filename", String, "", "The simulator workbook", "");
                add("schematic.ngspice.fix_include_paths", Boolean, "", "Whether the simulator gives .include libraries full paths", true);
                add("schematic.ngspice.model_mode", Integer, "",
                    "Simulator compatibility", 4);
                numbered({"user configuration", "native ngspice", "PSpice", "LTspice", "combined LTspice/PSpice", "HSPICE"}, "simulator mode");
                add("schematic.ngspice.options.*", String, "", "A simulator option, such as reltol or method");
                add("schematic.bus_aliases.*.#", String, "", "A member of the bus alias");
                add("schematic.variants.*.description", String, "", "What the variant is", "");
                add(drawing + "field_names.*.visible", Boolean, "", "Whether the template field is shown");
                add(drawing + "field_names.*.url", Boolean, "", "Whether the template field is a URL");
                add("schematic.top_level_sheets.#.name", String, "", "The top-level sheet's name");
                add("schematic.top_level_sheets.#.filename", String, "", "The top-level sheet's file, relative to the project");
                add("schematic.top_level_sheets.#.uuid", String, "", "The top-level sheet's UUID");

                // erc
                add("erc.rule_severities.*", String, "", "The severity of an electrical-rule check: ignore, warning or error");
                oneOf(severities, "severity");
                add("erc.erc_exclusions.#", Value, "", "An electrical-rule violation excluded");
                add("erc.pin_map.#.#", Integer, "", "The conflict of a row's pin type with a column's");
                numbered({"permitted", "warning", "error"}, "pin conflict");
                return out;
            }();
            return all;
        }

        /// The type of a setting not known, from the value stored.
        SettingType typeOf(const Json& value) {
            if (value.is_boolean()) {
                return SettingType::Boolean;
            }
            if (value.is_number_integer()) {
                return SettingType::Integer;
            }
            if (value.is_number()) {
                return SettingType::Real;
            }
            if (value.is_string()) {
                const auto text = value.get<std::string>();
                const bool hex = text.starts_with('#') && (text.size() == 7 || text.size() == 9) &&
                                 text.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
                return hex || text.starts_with("rgb(") || text.starts_with("rgba(") ? SettingType::Colour : SettingType::String;
            }
            return SettingType::Value;
        }

        std::string_view rootOf(std::string_view name) {
            return name.substr(0, name.find('.'));
        }

        bool inRoots(std::string_view name, std::span<const std::string_view> roots) {
            return std::ranges::find(roots, rootOf(name)) != roots.end();
        }

        /// A setting `name` is, and where its value is in the project's JSON.
        struct Found {
            SettingDescription description;
            std::vector<std::string> path;
        };

        bool isPattern(const SettingDescription& description) {
            return description.name.find_first_of("*#") != std::string::npos;
        }

        bool isWild(std::string_view member) {
            return member == "*" || member == "#";
        }

        /// The place, from 0, the key `key` gives an entry of an unnamed list.
        std::size_t place(const std::string& key) {
            return std::stoul(key) - 1;
        }

        /// Whether `node` is a list of groups each with its own `name`, which a
        /// setting takes as a group of them by their names.
        bool isNamedList(const Json& node) {
            if (!node.is_array() || node.empty()) {
                return false;
            }
            std::vector<std::string> names;
            for (const Json& each : node) {
                const auto name = each.is_object() ? each.find("name") : each.end();
                if (!each.is_object() || name == each.end() || !name->is_string() || name->get<std::string>().empty()) {
                    return false;
                }
                names.push_back(name->get<std::string>());
            }
            std::ranges::sort(names);
            return std::ranges::adjacent_find(names) == names.end();
        }

        /// The keys of what `node` holds: its members, but `meta`, or its entries' names.
        std::vector<std::string> keysOf(const Json& node) {
            std::vector<std::string> out;
            if (node.is_object()) {
                for (const auto& [key, value] : node.items()) {
                    if (key != "meta") {
                        out.push_back(key);
                    }
                }
            } else if (isNamedList(node)) {
                for (const Json& each : node) {
                    out.push_back(each.at("name").get<std::string>());
                }
            } else if (node.is_array()) {
                for (std::size_t i = 1; i <= node.size(); ++i) {
                    out.push_back(std::to_string(i));
                }
            }
            return out;
        }

        Json* child(Json& node, const std::string& key) {
            if (node.is_object()) {
                const auto member = node.find(key);
                return member == node.end() ? nullptr : &*member;
            }
            if (isNamedList(node)) {
                for (Json& each : node) {
                    if (each.at("name") == key) {
                        return &each;
                    }
                }
            } else if (node.is_array() && isNumber(key) && place(key) < node.size()) {
                return &node[place(key)];
            }
            return nullptr;
        }

        const Json* child(const Json& node, const std::string& key) {
            return child(const_cast<Json&>(node), key);  // NOLINT(cppcoreguidelines-pro-type-const-cast): child() does not change it
        }

        const Json* at(const Json& document, std::span<const std::string> path) {
            const Json* node = &document;
            for (const std::string& key : path) {
                node = child(*node, key);
                if (!node) {
                    return nullptr;
                }
            }
            return node;
        }

        /// The project's JSON; none without a project.
        Result<std::optional<Json>> jsonOf(const Project* project) {
            if (!project) {
                return std::optional<Json>();
            }
            auto json = project->toJson();
            if (!json) {
                return std::unexpected(json.error());
            }
            return std::optional(std::move(*json));
        }

        /// Whether a setting known has the path `path`, `*` matching any member.
        bool catalogued(std::span<const std::string> path) {
            return std::ranges::any_of(catalogue(), [&](const SettingDescription& each) {
                const auto members = split(each.name);
                return std::ranges::equal(members, path, [](const std::string& a, const std::string& b) { return isWild(a) || a == b; });
            });
        }

        /// The path of a value `node` holds at `rest` of a name.  Its keys, which
        /// may hold `.`, are matched against it.
        bool locate(const Json& node, std::string_view rest, std::vector<std::string>& path) {
            for (const std::string& key : keysOf(node)) {
                if (rest == key) {
                    path.push_back(key);
                    return true;
                }
                if (rest.size() > key.size() && rest.starts_with(key) && rest[key.size()] == '.') {
                    path.push_back(key);
                    if (locate(*child(node, key), rest.substr(key.size() + 1), path)) {
                        return true;
                    }
                    path.pop_back();
                }
            }
            return false;
        }

        /// What `name` is: a setting known, one for an entry of a pattern known,
        /// or else a value `document` stores (not one under `meta`).
        std::optional<Found> resolve(std::string_view name, const std::optional<Json>& document, std::span<const std::string_view> roots) {
            if (!inRoots(name, roots) || name.ends_with('.') || name.find("..") != std::string_view::npos) {
                return std::nullopt;
            }
            for (const auto& each : catalogue()) {
                if (!isPattern(each) && each.name == name) {
                    return Found{each, split(name)};
                }
            }
            // Whether a new entry may be made with the key at `index` of `path`:
            // any key of a map or named list, or the number after the last.
            const auto mayAdd = [&](const std::vector<std::string>& path, std::size_t index, bool numbered) {
                const Json* group = document ? at(*document, std::span(path).first(index)) : nullptr;
                if (!numbered) {
                    return !group || !group->is_array() || !isNumber(path[index]);
                }
                return group ? group->is_array() && place(path[index]) <= group->size() : path[index] == "1";
            };
            const auto exists = [&](const std::vector<std::string>& path, std::size_t count) {
                return document && at(*document, std::span(path).first(count));
            };
            for (const auto& each : catalogue()) {
                if (!isPattern(each)) {
                    continue;
                }
                const auto keys = keysIn(each.name, name);
                if (!keys) {
                    continue;
                }
                Found found{instance(each, *keys), {}};
                found.path = found.description.path;
                // The entry the last wildcard names must be there, unless the name ends with it.
                const auto members = split(each.name);
                const auto last = static_cast<std::size_t>(std::ranges::find_if(std::views::reverse(members), isWild).base() - members.begin()) - 1;
                if (last + 1 == members.size() ? exists(found.path, last + 1) || mayAdd(found.path, last, members[last] == "#") : exists(found.path, last + 1)) {
                    return found;
                }
            }
            // An entry itself of a list or map known: removed, or added whole.
            for (const auto& each : catalogue()) {
                const auto members = split(each.name);
                for (std::size_t w = 0; w + 1 < members.size(); ++w) {
                    if (!isWild(members[w])) {
                        continue;
                    }
                    std::string prefix;
                    for (std::size_t i = 0; i <= w; ++i) {
                        prefix += (i == 0 ? "" : ".") + members[i];
                    }
                    const auto keys = keysIn(prefix, name);
                    if (!keys) {
                        continue;
                    }
                    auto description = instance(known(prefix, SettingType::Value, "", ""), *keys);
                    description.description = "An entry of " + std::string(name.substr(0, name.size() - keys->back().size() - 1));
                    // A key with dots that is an absent entry and a member of it is not a new entry.
                    const auto memberOfNew = [&] {
                        return keys->back().find('.') != std::string::npos && std::ranges::any_of(catalogue(), [&](const SettingDescription& other) {
                                   return other.name.size() > prefix.size() + 1 && other.name.starts_with(prefix + ".") && keysIn(other.name, name);
                               });
                    };
                    if (exists(description.path, w + 1) || (mayAdd(description.path, w, members[w] == "#") && !memberOfNew())) {
                        auto path = description.path;
                        return Found{std::move(description), std::move(path)};
                    }
                }
            }
            std::vector<std::string> path;
            if (document && locate(*document, name, path)) {
                const Json* value = at(*document, path);
                return Found{known(std::string(name), typeOf(*value), "", ""), std::move(path)};
            }
            return std::nullopt;
        }

        /// Adds, for each `*` of `members` from the `index`th on, one setting for
        /// every key `node` has there, with what it holds.
        void expand(const SettingDescription& pattern, const std::vector<std::string>& members, std::size_t index, const Json& node, Keys& keys,
                    std::vector<Setting>& out) {
            if (index == members.size()) {
                out.push_back(Setting{instance(pattern, keys), std::optional<Json>(node)});
                return;
            }
            if (isWild(members[index])) {
                for (const std::string& key : keysOf(node)) {
                    keys.push_back(key);
                    expand(pattern, members, index + 1, *child(node, key), keys, out);
                    keys.pop_back();
                }
                return;
            }
            if (const Json* next = child(node, members[index])) {
                expand(pattern, members, index + 1, *next, keys, out);
            } else if (index + 1 == members.size() && !keys.empty()) {
                out.push_back(Setting{instance(pattern, keys), std::nullopt});
            }
        }

        /// Whether a setting known is an entry, or in an entry, of what is at `path`.
        bool takesEntries(std::span<const std::string> path) {
            return std::ranges::any_of(catalogue(), [&](const SettingDescription& each) {
                const auto members = split(each.name);
                return members.size() > path.size() && isWild(members[path.size()]) &&
                       std::equal(path.begin(), path.end(), members.begin(), [](const std::string& a, const std::string& b) { return isWild(b) || a == b; });
            });
        }

        /// Adds the values at and below `node`, at `path`, that no setting known
        /// accounts for; an entry's `name` is its key, not one of them.  A
        /// `null` for a list or map known is one with no entries.
        void addUnknown(const Json& node, std::vector<std::string>& path, std::vector<Setting>& out) {
            if (catalogued(path) || (node.is_null() && takesEntries(path))) {
                return;
            }
            const bool named = isNamedList(node);
            if (!node.is_object() && !node.is_array()) {
                std::string name;
                for (const std::string& member : path) {
                    name += (name.empty() ? "" : ".") + member;
                }
                auto description = known(name, typeOf(node), "", "");
                description.path = path;
                out.push_back(Setting{std::move(description), std::optional<Json>(node)});
                return;
            }
            for (const std::string& key : keysOf(node)) {
                const Json& value = *child(node, key);
                path.push_back(key);
                if (named) {
                    for (const std::string& member : keysOf(value)) {
                        if (member != "name") {
                            path.push_back(member);
                            addUnknown(value.at(member), path, out);
                            path.pop_back();
                        }
                    }
                } else {
                    addUnknown(value, path, out);
                }
                path.pop_back();
            }
        }

        /// Whether the project's group `root` is the same in `a` and `b`.
        bool sameGroup(const project::Content& a, const project::Content& b, std::string_view root) {
            if (root == "text_variables") {
                return a.textVariables == b.textVariables;
            }
            if (root == "board") {
                return a.boardSettings == b.boardSettings;
            }
            if (root == "schematic") {
                return a.schematicSettings == b.schematicSettings;
            }
            if (root == "erc") {
                return a.ercSettings == b.ercSettings;
            }
            if (root == "net_settings") {
                return a.netSettings == b.netSettings;
            }
            if (root == "pcbnew") {
                return a.pcbnewSettings == b.pcbnewSettings;
            }
            if (root == "component_class_settings") {
                return a.componentClassSettings == b.componentClassSettings;
            }
            return root != "tuning_profiles" || a.tuningProfiles == b.tuningProfiles;
        }

        /// Sets the project's group `root` to that of `from`.
        void setGroup(Mutable<Project>& m, std::string_view root, project::Content& from) {
            if (root == "text_variables") {
                m.setTextVariables(std::move(from.textVariables));
            } else if (root == "board") {
                m.setBoardSettings(std::move(from.boardSettings));
            } else if (root == "schematic") {
                m.setSchematicSettings(std::move(from.schematicSettings));
            } else if (root == "erc") {
                m.setErcSettings(std::move(from.ercSettings));
            } else if (root == "net_settings") {
                m.setNetSettings(std::move(from.netSettings));
            } else if (root == "pcbnew") {
                m.setPcbnewSettings(std::move(from.pcbnewSettings));
            } else if (root == "component_class_settings") {
                m.setComponentClassSettings(std::move(from.componentClassSettings));
            } else if (root == "tuning_profiles") {
                m.setTuningProfiles(std::move(from.tuningProfiles));
            }
        }

    }  // namespace

    bool inProject(std::string_view name, std::span<const std::string_view> roots) {
        return inRoots(name, roots);
    }

    std::vector<SettingDescription> projectDescriptions(std::span<const std::string_view> roots) {
        std::vector<SettingDescription> out;
        std::ranges::copy_if(catalogue(), std::back_inserter(out), [&](const SettingDescription& each) { return inRoots(each.name, roots); });
        return out;
    }

    namespace {

        /// The names of the entries of the list at `path` of `document`, by their `member`.
        std::vector<std::string> namesIn(const Json& document, std::initializer_list<std::string_view> path, std::string_view member) {
            const Json* node = &document;
            for (const auto key : path) {
                if (!node->is_object() || !node->contains(key)) {
                    return {};
                }
                node = &node->at(key);
            }
            std::vector<std::string> out;
            if (node->is_array()) {
                for (const auto& entry : *node) {
                    if (entry.is_object() && entry.contains(member) && entry.at(member).is_string()) {
                        out.push_back(entry.at(member).get<std::string>());
                    }
                }
            }
            return out;
        }

        void addNames(SettingDescription& description, const Json* document) {
            if (!description.openChoices || !document) {
                return;
            }
            if (description.kind == "net class") {
                description.choices = namesIn(*document, {"net_settings", "classes"}, "name");
            } else if (description.kind == "tuning profile") {
                description.choices = namesIn(*document, {"tuning_profiles", "tuning_profiles_impedance_geometric"}, "profile_name");
            }
        }

    }  // namespace

    std::vector<Setting> projectSettings(const Project* project, std::span<const std::string_view> roots) {
        std::optional<Json> document;
        if (auto json = jsonOf(project); json) {
            document = std::move(*json);
        }
        std::vector<Setting> out;
        for (const auto& each : catalogue()) {
            if (!inRoots(each.name, roots)) {
                continue;
            }
            if (!isPattern(each)) {
                const Json* value = document ? at(*document, split(each.name)) : nullptr;
                out.push_back(Setting{instance(each, {}), value ? std::optional(*value) : std::nullopt});
            } else if (document) {
                Keys keys;
                expand(each, split(each.name), 0, *document, keys, out);
            }
        }
        if (document) {
            for (const std::string_view root : roots) {
                std::vector<std::string> path{std::string(root)};
                if (const Json* group = at(*document, path)) {
                    addUnknown(*group, path, out);
                }
            }
            for (auto& each : out) {
                addNames(each.description, &*document);
            }
        }
        return out;
    }

    Result<Setting> projectSetting(std::string_view name, const Project* project, std::span<const std::string_view> roots) {
        auto document = jsonOf(project);
        if (!document) {
            return std::unexpected(document.error());
        }
        auto found = resolve(name, *document, roots);
        if (!found) {
            return std::unexpected(noSetting(name));
        }
        const Json* value = *document ? at(**document, found->path) : nullptr;
        addNames(found->description, *document ? &**document : nullptr);
        return Setting{std::move(found->description), value ? std::optional(*value) : std::nullopt};
    }

    Result<void> setProjectSetting(std::string_view name, const std::optional<Json>& given, Project& project, std::span<const std::string_view> roots) {
        auto document = jsonOf(&project);
        if (!document) {
            return std::unexpected(document.error());
        }
        Json& json = **document;
        auto found = resolve(name, std::optional<Json>(json), roots);
        if (!found) {
            return std::unexpected(noSetting(name));
        }
        const auto value = storedChoice(found->description, given);
        if (auto checked = checkType(found->description, value); !checked) {
            return checked;
        }
        // The value's place, made where it is set, and left as it is where it is removed.
        const auto notAGroup = [&] {
            return std::unexpected(Error{ErrorCode::TypeMismatch, std::format("'{}' is in a member of the project that is not a group of members", name)});
        };
        Json* node = &json;
        for (std::size_t i = 0; i + 1 < found->path.size(); ++i) {
            const std::string& key = found->path[i];
            Json* next = child(*node, key);
            if (!next) {
                if (!value) {
                    return {};
                }
                if (node->is_null()) {
                    *node = Json::object();  // a map with no entries
                }
                if (node->is_object()) {
                    next = &((*node)[key] = Json::object());
                } else if (node->is_array() && !isNumber(key)) {
                    node->push_back(Json{{"name", key}});
                    next = &node->back();
                } else if (node->is_array() && place(key) == node->size()) {
                    node->push_back(Json::object());
                    next = &node->back();
                } else {
                    return notAGroup();
                }
            }
            node = next;
        }
        const std::string& key = found->path.back();
        if (node->is_null() && value) {
            *node = isNumber(key) ? Json::array() : Json::object();  // a map or list with no entries
        }
        if (node->is_object()) {
            if (value) {
                (*node)[key] = *value;
            } else if (!node->contains(key)) {
                return {};
            } else {
                node->erase(key);
            }
        } else if (node->is_array() && (isNamedList(*node) || (node->empty() && !isNumber(key)))) {
            // An entry of a list by its name, which it keeps.
            const auto entry = std::ranges::find_if(*node, [&](const Json& each) { return each.at("name") == key; });
            if (value && !value->is_object()) {
                return std::unexpected(Error{ErrorCode::TypeMismatch, std::format("'{}' is an entry of a list: give it a group of members", name)});
            }
            Json named = value ? *value : Json();
            if (value) {
                named["name"] = key;
            }
            if (entry != node->end()) {
                if (value) {
                    *entry = std::move(named);
                } else {
                    node->erase(entry);
                }
            } else if (value) {
                node->push_back(std::move(named));
            }
        } else if (node->is_array() && isNumber(key)) {
            // An entry of a list by its place; the one after the last is added.
            const std::size_t at = place(key);
            if (at < node->size()) {
                if (value) {
                    (*node)[at] = *value;
                } else {
                    node->erase(node->begin() + static_cast<std::ptrdiff_t>(at));
                }
            } else if (at == node->size() && value) {
                node->push_back(*value);
            } else if (value) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("'{}' has {} entries: the next is {}", name.substr(0, name.size() - key.size() - 1),
                                                                                     node->size(), node->size() + 1)});
            }
        } else {
            return notAGroup();
        }
        auto read = Project::fromJson(json, ReadOptions{.validation = Validation::Strict});
        if (!read) {
            Error error = read.error();
            error.message = std::format("'{}' cannot be {}: {}", name, value ? "set to " + value->dump() : std::string("removed"), error.message);
            return std::unexpected(std::move(error));
        }
        project::Content changed = read->value.content();
        const std::string_view root = rootOf(name);
        if (sameGroup(project.content(), changed, root)) {
            return {};
        }
        return project.transaction(std::format("Set {}", name), [&](Mutable<Project>& m) { setGroup(m, root, changed); });
    }

}  // namespace qicad::detail::settings

namespace qicad {

    std::optional<std::string> choiceName(const SettingDescription& description, const Json& value) {
        for (std::size_t i = 0; i < description.choices.size(); ++i) {
            const Json stored = i < description.choiceValues.size() ? description.choiceValues[i] : Json(description.choices[i]);
            if (stored == value) {
                return description.choices[i];
            }
        }
        return std::nullopt;
    }

    std::optional<Json> storedChoice(const SettingDescription& description, const std::optional<Json>& value) {
        if (!value || !value->is_string() || description.choiceValues.empty()) {
            return value;
        }
        const auto found = std::ranges::find(description.choices, value->get<std::string>());
        if (found == description.choices.end()) {
            return value;
        }
        return std::optional<Json>(description.choiceValues[static_cast<std::size_t>(found - description.choices.begin())]);
    }

    Result<Json> parseSettingValue(const SettingDescription& description, std::string_view text) {
        const std::string_view trimmed = text.substr(0, text.find_last_not_of(" \t") + 1).substr(std::min(text.size(), text.find_first_not_of(" \t")));
        if (std::ranges::contains(description.choices, trimmed)) {
            return Json(std::string(trimmed));
        }
        auto parsed = parseSettingValue(description.type, text);
        if (!parsed && !description.choices.empty() && !description.openChoices) {
            std::string choices;
            for (std::size_t i = 0; i < description.choices.size(); ++i) {
                choices += (i == 0 ? "" : i + 1 == description.choices.size() ? " or " : ", ") + description.choices[i];
            }
            return std::unexpected(Error{ErrorCode::InvalidValue, std::format("'{}' is not one of the values of {}: give {}", trimmed, description.name, choices)});
        }
        return parsed;
    }

    void addProjectChoices(SettingDescription& description, const Project* project) {
        if (auto document = detail::settings::jsonOf(project); document && *document) {
            detail::settings::addNames(description, &**document);
        }
    }

}  // namespace qicad
