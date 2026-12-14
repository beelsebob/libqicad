// The settings menu of `qicad boardSetting interact`: see SettingsMenu.hpp.
#include "SettingsMenu.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace qicad::tool {

    // --- keys -------------------------------------------------------------------------

    namespace {

        /// How long to wait after an escape for the rest of a sequence, before
        /// taking it as the Escape key.
        constexpr int escapeWait = 50;

        Key key(Key::Kind kind) {
            return Key{kind, {}};
        }

    }  // namespace

    int ByteKeys::byte(int milliseconds) {
        if (!_pending.empty()) {
            const int out = _pending.front();
            _pending.erase(_pending.begin());
            return out;
        }
        return read(milliseconds);
    }

    std::optional<Key> ByteKeys::next() {
        while (true) {
            const int c = byte(-1);
            if (c == ended) {
                return std::nullopt;
            }
            if (c == timedOut) {
                continue;
            }
            switch (c) {
                case '\r':
                case '\n':
                    return key(Key::Kind::Enter);
                case 0x7f:
                case 0x08:
                    return key(Key::Kind::Backspace);
                case '\t':
                    return key(Key::Kind::Tab);
                case 0x03:
                    return key(Key::Kind::Interrupt);
                case 0x0c:
                    return key(Key::Kind::Redraw);
                default:
                    break;
            }
            if (c == 0x1b) {
                const int introducer = byte(escapeWait);
                if (introducer != '[' && introducer != 'O') {
                    if (introducer >= 0) {
                        _pending.insert(_pending.begin(), introducer);
                    }
                    return key(Key::Kind::Escape);
                }
                // CSI or SS3: parameters, then a final byte.
                std::string parameters;
                int final = byte(escapeWait);
                while (final >= 0x20 && final < 0x40) {
                    parameters.push_back(static_cast<char>(final));
                    final = byte(escapeWait);
                }
                if (final < 0) {
                    return key(Key::Kind::Escape);
                }
                const std::string_view first = std::string_view(parameters).substr(0, parameters.find(';'));
                switch (final) {
                    case 'A':
                        return key(Key::Kind::Up);
                    case 'B':
                        return key(Key::Kind::Down);
                    case 'C':
                        return key(Key::Kind::Right);
                    case 'D':
                        return key(Key::Kind::Left);
                    case 'H':
                        return key(Key::Kind::Home);
                    case 'F':
                        return key(Key::Kind::End);
                    case '~':
                        if (first == "1" || first == "7") {
                            return key(Key::Kind::Home);
                        }
                        if (first == "4" || first == "8") {
                            return key(Key::Kind::End);
                        }
                        if (first == "3") {
                            return key(Key::Kind::Delete);
                        }
                        if (first == "5") {
                            return key(Key::Kind::PageUp);
                        }
                        if (first == "6") {
                            return key(Key::Kind::PageDown);
                        }
                        break;
                    default:
                        break;
                }
                continue;  // a key the menu has no use for
            }
            if (c < 0x20) {
                continue;
            }
            // A character, in however many bytes UTF-8 gives it.
            std::string text(1, static_cast<char>(c));
            const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
            for (int i = 0; i < more; ++i) {
                const int continuation = byte(escapeWait);
                if (continuation < 0) {
                    break;
                }
                text.push_back(static_cast<char>(continuation));
            }
            return Key{Key::Kind::Text, std::move(text)};
        }
    }

    int ScriptedKeys::read(int /*milliseconds*/) {
        return _at < _bytes.size() ? static_cast<unsigned char>(_bytes[_at++]) : ended;
    }

    // --- text in columns --------------------------------------------------------------

    namespace {

        bool continues(char c) {
            return (static_cast<unsigned char>(c) & 0xc0) == 0x80;
        }

        /// How many columns `text` takes: a column a character.
        std::size_t columns(std::string_view text) {
            return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) { return !continues(c); }));
        }

        /// Where the character after the one at `at` begins.
        std::size_t after(std::string_view text, std::size_t at) {
            if (at >= text.size()) {
                return text.size();
            }
            ++at;
            while (at < text.size() && continues(text[at])) {
                ++at;
            }
            return at;
        }

        /// Where the character before `at` begins.
        std::size_t before(std::string_view text, std::size_t at) {
            if (at == 0) {
                return 0;
            }
            --at;
            while (at > 0 && continues(text[at])) {
                --at;
            }
            return at;
        }

        /// The first `count` characters of `text`.
        std::string_view first(std::string_view text, std::size_t count) {
            std::size_t at = 0;
            for (std::size_t i = 0; i < count && at < text.size(); ++i) {
                at = after(text, at);
            }
            return text.substr(0, at);
        }

        /// `text` in `width` columns: cut short with `…`, or padded with blanks.
        std::string fit(std::string_view text, std::size_t width, bool pad = false) {
            const std::size_t used = columns(text);
            if (used > width) {
                return width == 0 ? std::string() : std::string(first(text, width - 1)) + "…";
            }
            std::string out(text);
            if (pad) {
                out.append(width - used, ' ');
            }
            return out;
        }

        std::string lower(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        std::string joined(const std::vector<std::string>& path, std::size_t count) {
            std::string out;
            for (std::size_t i = 0; i < count && i < path.size(); ++i) {
                out += (i == 0 ? "" : ".") + path[i];
            }
            return out;
        }

        std::string joined(const std::vector<std::string>& path) {
            return joined(path, path.size());
        }

        std::vector<std::string> members(std::string_view name) {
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

        bool isWild(std::string_view member) {
            return member == "*" || member == "#";
        }

        /// A value as it is typed: a string as it is, a point as `X,Y`.
        std::string typed(const Json& value) {
            if (value.is_array() && value.size() == 2 && value[0].is_number() && value[1].is_number()) {
                return std::format("{},{}", settingText(value[0]), settingText(value[1]));
            }
            return settingText(value);
        }

        std::string listed(const std::vector<std::string>& words) {
            std::string out;
            for (std::size_t i = 0; i < words.size(); ++i) {
                out += (i == 0 ? "" : ", ") + words[i];
            }
            return out;
        }

        // --- lines of spans ---

        constexpr Rgb grey{128, 128, 128};
        constexpr Rgb deleteRed{190, 40, 40};
        constexpr Rgb trueGreen{60, 160, 70};

        SpanStyle fg(Rgb colour) {
            return SpanStyle{colour, std::nullopt};
        }

        SpanStyle bold() {
            SpanStyle out;
            out.bold = true;
            return out;
        }

        void put(ScreenLine& line, std::string text, SpanStyle style = {}) {
            line.spans.push_back(Span{std::move(text), style});
        }

        /// A line's characters, each with its style.
        using Cells = std::vector<std::pair<std::string, SpanStyle>>;

        Cells cells(const ScreenLine& line) {
            Cells out;
            for (const auto& span : line.spans) {
                for (std::size_t at = 0; at < span.text.size();) {
                    const std::size_t next = after(span.text, at);
                    out.emplace_back(span.text.substr(at, next - at), span.style);
                    at = next;
                }
            }
            return out;
        }

        ScreenLine spans(const Cells& cells, bool selected) {
            ScreenLine out;
            out.selected = selected;
            for (const auto& [text, style] : cells) {
                if (!out.spans.empty() && out.spans.back().style == style) {
                    out.spans.back().text += text;
                } else {
                    out.spans.push_back(Span{text, style});
                }
            }
            return out;
        }

        /// `line` in `width` columns: cut short with `…`, padded with blanks
        /// drawn as `pad` when `padded`.
        ScreenLine fitted(const ScreenLine& line, std::size_t width, bool padded = false, SpanStyle pad = {}, bool marked = true) {
            Cells all = cells(line);
            if (all.size() > width) {
                all.resize(width);
                if (width > 0 && marked) {
                    all.back().first = "…";
                }
            }
            while (padded && all.size() < width) {
                all.emplace_back(" ", pad);
            }
            return spans(all, line.selected);
        }

        /// `top` drawn over `line` from `column`.
        void overlay(ScreenLine& line, std::size_t column, const ScreenLine& top) {
            Cells all = cells(line);
            const Cells over = cells(top);
            while (all.size() < column + over.size()) {
                all.emplace_back(" ", SpanStyle{});
            }
            std::ranges::copy(over, all.begin() + static_cast<std::ptrdiff_t>(column));
            line = spans(all, line.selected);
        }

        /// `line` drawn as selected: reversed, but where it has colours of its own.
        void highlight(ScreenLine& line, std::size_t width) {
            line = fitted(line, width, true);
            for (auto& span : line.spans) {
                if (!span.style.background) {
                    span.style.reverse = true;
                }
            }
            line.selected = true;
        }

        // --- colours ---

        /// A colour a setting holds, as it is written there.
        struct HeldColour {
            Rgb rgb;
            double alpha = 1.0;
        };

        std::optional<HeldColour> parseColour(std::string_view text) {
            text = text.substr(0, text.find_last_not_of(" \t") + 1);
            if (text.starts_with('#') && (text.size() == 7 || text.size() == 9) &&
                text.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string_view::npos) {
                const auto hex = [&](std::size_t at) { return std::stoi(std::string(text.substr(at, 2)), nullptr, 16); };
                return HeldColour{{hex(1), hex(3), hex(5)}, text.size() == 9 ? hex(7) / 255.0 : 1.0};
            }
            const bool withAlpha = text.starts_with("rgba(");
            if ((!withAlpha && !text.starts_with("rgb(")) || !text.ends_with(')')) {
                return std::nullopt;
            }
            std::string_view inside = text.substr(withAlpha ? 5 : 4);
            inside.remove_suffix(1);
            std::vector<double> numbers;
            while (!inside.empty()) {
                const std::size_t comma = inside.find(',');
                const std::string part(inside.substr(0, comma));
                try {
                    numbers.push_back(std::stod(part));
                } catch (...) {
                    return std::nullopt;
                }
                inside = comma == std::string_view::npos ? std::string_view() : inside.substr(comma + 1);
            }
            if (numbers.size() != (withAlpha ? 4U : 3U)) {
                return std::nullopt;
            }
            const auto channel = [](double v) { return std::clamp(static_cast<int>(std::lround(v)), 0, 255); };
            return HeldColour{{channel(numbers[0]), channel(numbers[1]), channel(numbers[2])}, withAlpha ? std::clamp(numbers[3], 0.0, 1.0) : 1.0};
        }

        /// `rgb` at `alpha` (0 to 1) written as `old` is (none: as the file
        /// usually writes one); a form with no opacity gains one when it is
        /// less than opaque.
        std::string writeColour(Rgb rgb, double alpha, const std::optional<std::string>& old, SettingFile file) {
            const auto held = old ? parseColour(*old) : std::nullopt;
            const auto byte = [](int v) { return std::format("{:02X}", v); };
            const std::string hex = "#" + byte(rgb.red) + byte(rgb.green) + byte(rgb.blue);
            const std::string hexAlpha = byte(static_cast<int>(std::lround(alpha * 255)));
            if (old && old->starts_with('#') && held) {
                return hex + (old->size() == 9 || alpha < 1 ? hexAlpha : "");
            }
            if (old && old->starts_with("rgb(") && held && alpha >= 1) {
                return std::format("rgb({}, {}, {})", rgb.red, rgb.green, rgb.blue);
            }
            if (file == SettingFile::Project || (old && old->starts_with("rgb"))) {
                return std::format("rgba({}, {}, {}, {:.3f})", rgb.red, rgb.green, rgb.blue, alpha);
            }
            return hex + hexAlpha;
        }

        /// `rgb` at `alpha` over the light or dark square of a checkerboard.
        Rgb overChecks(Rgb rgb, double alpha, bool light) {
            const double under = light ? 204 : 128;
            const auto mix = [&](int v) { return static_cast<int>(std::lround(v * alpha + under * (1 - alpha))); };
            return {mix(rgb.red), mix(rgb.green), mix(rgb.blue)};
        }

        /// Black or white, whichever shows on `background`.
        Rgb contrast(Rgb background) {
            // By relative luminance, as WCAG measures contrast: black where it contrasts more than white.
            const auto linear = [](int v) {
                const double c = v / 255.0;
                return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            };
            const double luminance = 0.2126 * linear(background.red) + 0.7152 * linear(background.green) + 0.0722 * linear(background.blue);
            return (luminance + 0.05) / 0.05 > 1.05 / (luminance + 0.05) ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
        }

        struct Hsl {
            double hue = 0;         ///< 0 to 360
            double saturation = 0;  ///< 0 to 100
            double lightness = 0;   ///< 0 to 100
        };

        Hsl toHsl(Rgb rgb) {
            const double r = rgb.red / 255.0;
            const double g = rgb.green / 255.0;
            const double b = rgb.blue / 255.0;
            const double high = std::max({r, g, b});
            const double low = std::min({r, g, b});
            const double l = (high + low) / 2;
            if (high == low) {
                return {0, 0, l * 100};
            }
            const double d = high - low;
            const double s = l > 0.5 ? d / (2 - high - low) : d / (high + low);
            double h = high == r ? (g - b) / d + (g < b ? 6 : 0) : high == g ? (b - r) / d + 2 : (r - g) / d + 4;
            return {h * 60, s * 100, l * 100};
        }

        Rgb toRgb(Hsl hsl) {
            const double s = hsl.saturation / 100;
            const double l = hsl.lightness / 100;
            const double c = (1 - std::abs(2 * l - 1)) * s;
            const double h = std::fmod(hsl.hue, 360) / 60;
            const double x = c * (1 - std::abs(std::fmod(h, 2) - 1));
            double r = 0;
            double g = 0;
            double b = 0;
            if (h < 1) {
                r = c, g = x;
            } else if (h < 2) {
                r = x, g = c;
            } else if (h < 3) {
                g = c, b = x;
            } else if (h < 4) {
                g = x, b = c;
            } else if (h < 5) {
                r = x, b = c;
            } else {
                r = c, b = x;
            }
            const double m = l - c / 2;
            const auto channel = [&](double v) { return std::clamp(static_cast<int>(std::lround((v + m) * 255)), 0, 255); };
            return {channel(r), channel(g), channel(b)};
        }

    }  // namespace

    // --- the menu ---------------------------------------------------------------------

    namespace {

        constexpr std::size_t gap = 3;  ///< Blanks between columns.

        class Menu {
        public:
            Menu(SettingsSource& source, KeySource& keys, Screen& screen) : _source(source), _keys(keys), _screen(screen) {
                refresh();
                remember();
            }

            bool run() {
                while (!_quit) {
                    draw();
                    const auto key = _keys.next();
                    if (!key) {
                        break;
                    }
                    press(*key);
                }
                return _source.modified();
            }

        private:
            enum class Mode { Browse, Find, Edit, Choose, Colour, Confirm, Help };

            /// A line of the list.
            struct Row {
                enum class Kind { Setting, Group, Add, Delete };
                Kind kind = Kind::Setting;
                std::string label;
                /// A setting's or group's path; for Add and Delete, the group's.
                std::vector<std::string> path;
                std::optional<std::size_t> setting;  ///< Its index in _settings.
                std::size_t depth = 0;
                std::size_t held = 0;  ///< A group's settings.
                bool changed = false;  ///< Since last saved.
                bool expanded = false;
            };

            // --- what is shown ---

            void refresh() {
                _settings = _source.settings();
                _board = std::ranges::any_of(_settings, [](const Setting& each) { return each.description.file == SettingFile::Board; });
                _patterns.clear();
                for (const auto& each : _settings) {
                    _patterns.push_back(each.description.pattern.empty() ? std::vector<std::string>{} : members(each.description.pattern));
                }
                // The friendly name of each setting and group, and the widest of
                // them as deep as it is, so that the columns stay in one place.
                _labels.clear();
                _labelWidth = 0;
                _typeWidth = 0;
                const auto name = [&](const std::vector<std::string>& path, const std::vector<std::string>& pattern, std::size_t count) {
                    const std::string key = joined(path, count);
                    if (_labels.contains(key)) {
                        return;
                    }
                    // By its pattern, unless that names it by its key; else by its own name.
                    std::string label = path[count - 1];
                    if (const auto known = isWild(pattern[count - 1]) ? std::nullopt : settingLabel(joined(pattern, count))) {
                        label = *known;
                    } else if (const auto own = settingLabel(key)) {
                        label = *own;
                    }
                    _labelWidth = std::max(_labelWidth, 2 * count + columns(label));
                    _labels.emplace(key, std::move(label));
                };
                for (std::size_t i = 0; i < _settings.size(); ++i) {
                    const auto& path = _settings[i].description.path;
                    const auto& pattern = _patterns[i].size() == path.size() ? _patterns[i] : path;
                    for (std::size_t count = 1; count <= path.size(); ++count) {
                        name(path, pattern, count);
                    }
                    _typeWidth = std::max(_typeWidth, columns(_settings[i].description.typeName()));
                }
                for (const auto& each : _source.descriptions) {
                    for (std::size_t count = 1; count <= each.path.size() && !isWild(each.path[count - 1]); ++count) {
                        name(each.path, each.path, count);
                    }
                }
            }

            /// The friendly name of the setting or group at `path`, else its key.
            std::string labelOf(const std::vector<std::string>& path) const {
                if (path.empty()) {
                    return {};
                }
                const auto found = _labels.find(joined(path));
                return found == _labels.end() ? path.back() : found->second;
            }

            /// The friendly names of `path` and each group it is in, from the top.
            std::string trail(const std::vector<std::string>& path, std::string_view between) const {
                std::string out;
                for (std::size_t count = 1; count <= path.size(); ++count) {
                    out += (count == 1 ? "" : std::string(between)) + labelOf({path.begin(), path.begin() + static_cast<std::ptrdiff_t>(count)});
                }
                return out;
            }

            /// What each setting was when last saved (or read).
            void remember() {
                _saved.clear();
                for (const auto& each : _settings) {
                    _saved[each.description.name] = each.value;
                }
            }

            bool changed(const Setting& setting) const {
                const auto found = _saved.find(setting.description.name);
                return found == _saved.end() ? setting.value.has_value() : found->second != setting.value;
            }

            bool matches(const Setting& setting) const {
                const std::string name = lower(setting.description.name) + "\n" + lower(trail(setting.description.path, " "));
                std::string_view terms = _filter;
                while (!terms.empty()) {
                    const std::size_t space = terms.find(' ');
                    const std::string_view term = terms.substr(0, space);
                    if (!term.empty() && name.find(lower(term)) == std::string::npos) {
                        return false;
                    }
                    terms = space == std::string_view::npos ? std::string_view() : terms.substr(space + 1);
                }
                return true;
            }

            bool finding() const { return _mode == Mode::Find || !_filter.empty(); }

            static bool under(const std::vector<std::string>& path, const std::vector<std::string>& prefix) {
                return path.size() > prefix.size() && std::equal(prefix.begin(), prefix.end(), path.begin());
            }

            static bool fits(const std::vector<std::string>& pattern, const std::vector<std::string>& path, std::size_t count) {
                return pattern.size() >= count && path.size() >= count &&
                       std::equal(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(count), pattern.begin(),
                                  [](const std::string& a, const std::string& b) { return isWild(b) || a == b; });
            }

            /// Whether the group or setting at `path` is an entry of a list or
            /// map that may be removed.
            bool deletable(const std::vector<std::string>& path) const {
                if (path.empty()) {
                    return false;
                }
                for (std::size_t i = 0; i < _settings.size(); ++i) {
                    const auto& p = _patterns[i];
                    const auto& at = _settings[i].description.path;
                    if ((at == path || under(at, path)) && p.size() >= path.size() && isWild(p[path.size() - 1]) &&
                        (_settings[i].description.file == SettingFile::Project || p.size() == path.size())) {
                        return true;
                    }
                }
                return false;
            }

            /// The settings an entry added to the group at `path` would have: the
            /// patterns with a wildcard for it.  Empty when none may be added.
            std::vector<SettingDescription> addable(const std::vector<std::string>& path) const {
                std::vector<SettingDescription> out;
                const auto takes = [&](const std::vector<std::string>& p, SettingFile file) {
                    return p.size() > path.size() && isWild(p[path.size()]) && (file == SettingFile::Project || p.size() == path.size() + 1);
                };
                bool any = false;
                for (std::size_t i = 0; i < _settings.size(); ++i) {
                    if (!under(_settings[i].description.path, path)) {
                        continue;
                    }
                    any = true;
                    if (takes(_patterns[i], _settings[i].description.file) && fits(_patterns[i], path, path.size()) &&
                        std::ranges::none_of(out, [&](const SettingDescription& d) { return d.name == _settings[i].description.pattern; })) {
                        SettingDescription d = _settings[i].description;
                        d.name = d.pattern;
                        d.path = _patterns[i];
                        d.defaultValue = _settings[i].description.defaultValue;
                        out.push_back(std::move(d));
                    }
                }
                if (any) {
                    return out;
                }
                for (const auto& each : _source.descriptions) {
                    if (takes(each.path, each.file) && fits(each.path, path, path.size())) {
                        out.push_back(each);
                    }
                }
                return out;
            }

            std::vector<Row> rows() const {
                std::vector<Row> out;
                if (finding()) {
                    for (std::size_t i = 0; i < _settings.size(); ++i) {
                        if (matches(_settings[i])) {
                            out.push_back(Row{Row::Kind::Setting, trail(_settings[i].description.path, " › "), _settings[i].description.path, i, 0, 0,
                                              changed(_settings[i])});
                        }
                    }
                    return out;
                }
                build(_path, 0, out);
                return out;
            }

            /// Adds the rows of the group at `prefix`, those of each group in it
            /// that is unfolded below it.
            void build(const std::vector<std::string>& prefix, std::size_t depth, std::vector<Row>& out) const {
                if (!addable(prefix).empty()) {
                    out.push_back(Row{Row::Kind::Add, "Add", prefix, std::nullopt, depth});
                }
                std::vector<Row> children;
                for (std::size_t i = 0; i < _settings.size(); ++i) {
                    const auto& setting = _settings[i];
                    const auto& path = setting.description.path;
                    if (!under(path, prefix)) {
                        continue;
                    }
                    const std::string& name = path[prefix.size()];
                    if (path.size() == prefix.size() + 1) {
                        children.push_back(Row{Row::Kind::Setting, name, path, i, depth, 0, changed(setting)});
                        continue;
                    }
                    auto group = std::ranges::find_if(children, [&](const Row& row) { return row.kind == Row::Kind::Group && row.label == name; });
                    if (group == children.end()) {
                        std::vector<std::string> at(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(prefix.size() + 1));
                        children.push_back(Row{Row::Kind::Group, name, std::move(at), std::nullopt, depth});
                        group = std::prev(children.end());
                    }
                    ++group->held;
                    group->changed = group->changed || changed(setting);
                }
                // A group that takes entries, though it has none yet.
                for (const auto& each : _source.descriptions) {
                    const auto& path = each.path;
                    if (path.size() < prefix.size() + 2 || isWild(path[prefix.size()]) || !isWild(path[prefix.size() + 1]) || !fits(path, prefix, prefix.size())) {
                        continue;
                    }
                    if (std::ranges::none_of(children, [&](const Row& row) { return row.label == path[prefix.size()]; })) {
                        auto at = prefix;
                        at.push_back(path[prefix.size()]);
                        children.push_back(Row{Row::Kind::Group, path[prefix.size()], std::move(at), std::nullopt, depth});
                    }
                }
                for (auto& child : children) {
                    child.expanded = child.kind == Row::Kind::Group && _expanded.contains(joined(child.path));
                    out.push_back(child);
                    if (child.expanded) {
                        build(child.path, depth + 1, out);
                    }
                }
                if (!prefix.empty() && deletable(prefix)) {
                    out.push_back(Row{Row::Kind::Delete, "Delete", prefix, std::nullopt, depth});
                }
            }

            std::string level() const { return joined(_path); }

            std::optional<Row> selectedRow() const {
                const auto list = rows();
                return _selected < list.size() ? std::optional(list[_selected]) : std::nullopt;
            }

            /// Selects the row `predicate` picks, if there is one.
            template <class P>
            void select(P predicate) {
                const auto list = rows();
                const auto found = std::ranges::find_if(list, predicate);
                if (found != list.end()) {
                    _selected = static_cast<std::size_t>(found - list.begin());
                }
            }

            void selectPath(const std::vector<std::string>& path) {
                select([&](const Row& row) { return (row.kind == Row::Kind::Setting || row.kind == Row::Kind::Group) && row.path == path; });
            }

            // --- keys ---

            void press(const Key& key) {
                if (key.kind == Key::Kind::Redraw) {
                    return;
                }
                switch (_mode) {
                    case Mode::Browse:
                        _message.clear();
                        browse(key);
                        break;
                    case Mode::Find:
                        find(key);
                        break;
                    case Mode::Edit:
                        edit(key);
                        break;
                    case Mode::Choose:
                        choose(key);
                        break;
                    case Mode::Colour:
                        pick(key);
                        break;
                    case Mode::Confirm:
                        confirm(key);
                        break;
                    case Mode::Help:
                        _mode = Mode::Browse;
                        break;
                }
            }

            void move(std::ptrdiff_t by, std::size_t count) {
                if (count == 0) {
                    _selected = 0;
                    return;
                }
                const auto at = static_cast<std::ptrdiff_t>(_selected) + by;
                _selected = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(at, 0, static_cast<std::ptrdiff_t>(count) - 1));
            }

            /// Moving through a list of `count`: whether `key` was such a move.
            bool moved(const Key& key, std::size_t count) {
                const auto page = static_cast<std::ptrdiff_t>(std::max<std::size_t>(_listHeight, 2) - 1);
                switch (key.kind) {
                    case Key::Kind::Up:
                        move(-1, count);
                        return true;
                    case Key::Kind::Down:
                        move(1, count);
                        return true;
                    case Key::Kind::PageUp:
                        move(-page, count);
                        return true;
                    case Key::Kind::PageDown:
                        move(page, count);
                        return true;
                    case Key::Kind::Home:
                        _selected = 0;
                        return true;
                    case Key::Kind::End:
                        move(static_cast<std::ptrdiff_t>(count), count);
                        return true;
                    default:
                        return false;
                }
            }

            static bool isText(const Key& key, std::string_view text) { return key.kind == Key::Kind::Text && key.text == text; }

            void browse(const Key& key) {
                const auto list = rows();
                if (moved(key, list.size())) {
                    return;
                }
                if (isText(key, "k") || isText(key, "j")) {
                    move(isText(key, "k") ? -1 : 1, list.size());
                    return;
                }
                if (isText(key, "g") || isText(key, "G")) {
                    move(isText(key, "g") ? -static_cast<std::ptrdiff_t>(list.size()) : static_cast<std::ptrdiff_t>(list.size()), list.size());
                    return;
                }
                const Row* row = _selected < list.size() ? &list[_selected] : nullptr;
                if (key.kind == Key::Kind::Right || isText(key, "l")) {
                    unfold(row);
                    return;
                }
                if (key.kind == Key::Kind::Left || isText(key, "h")) {
                    fold(row, list);
                    return;
                }
                if (key.kind == Key::Kind::Enter) {
                    if (!row) {
                        return;
                    }
                    switch (row->kind) {
                        case Row::Kind::Group:
                            enter(row->path);
                            break;
                        case Row::Kind::Setting:
                            start(*row->setting, false);
                            break;
                        case Row::Kind::Add:
                            add(row->path);
                            break;
                        case Row::Kind::Delete:
                            remove(row->path);
                            break;
                    }
                    return;
                }
                if (key.kind == Key::Kind::Escape || key.kind == Key::Kind::Backspace) {
                    if (!_filter.empty() || !_path.empty()) {
                        back();
                    } else if (key.kind == Key::Kind::Escape) {
                        quit();
                    }
                    return;
                }
                if (isText(key, "/")) {
                    if (_filter.empty()) {
                        _selections[level()] = _selected;
                    }
                    _filter.clear();
                    _mode = Mode::Find;
                    _selected = 0;
                    return;
                }
                if (isText(key, "e") && row && row->setting) {
                    start(*row->setting, true);
                    return;
                }
                if (isText(key, "u") && row && row->setting) {
                    apply(_settings[*row->setting], std::nullopt);
                    return;
                }
                if ((isText(key, "d") || key.kind == Key::Kind::Delete) && row) {
                    if ((row->kind == Row::Kind::Setting || row->kind == Row::Kind::Group) && deletable(row->path)) {
                        remove(row->path);
                    } else if (row->setting) {
                        apply(_settings[*row->setting], std::nullopt);
                    } else {
                        fail("Only an entry of a list can be deleted");
                    }
                    return;
                }
                if (isText(key, "a") && _filter.empty()) {
                    if (row && row->kind == Row::Kind::Group && !addable(row->path).empty()) {
                        add(row->path);
                    } else if (!addable(_path).empty()) {
                        add(_path);
                    } else {
                        fail("Nothing can be added here: only to a list or map, such as text_variables");
                    }
                    return;
                }
                if (isText(key, "z")) {
                    step(_done, _undone, "undo", "Undid", _source.undo);
                    return;
                }
                if (isText(key, "y")) {
                    step(_undone, _done, "redo", "Redid", _source.redo);
                    return;
                }
                if (isText(key, "s")) {
                    save();
                    return;
                }
                if (isText(key, "?")) {
                    _mode = Mode::Help;
                    return;
                }
                if (isText(key, "q") || key.kind == Key::Kind::Interrupt) {
                    quit();
                }
            }

            void quit() {
                if (_source.modified()) {
                    _mode = Mode::Confirm;
                } else {
                    _quit = true;
                }
            }

            /// Right: a folded group unfolds; an unfolded one goes to its first row.
            void unfold(const Row* row) {
                if (!row || row->kind != Row::Kind::Group) {
                    return;
                }
                if (!row->expanded) {
                    _expanded.insert(joined(row->path));
                } else if (_selected + 1 < rows().size()) {
                    ++_selected;
                }
            }

            /// Left: an unfolded group folds; any other row goes to its group's.
            void fold(const Row* row, const std::vector<Row>& list) {
                if (!row) {
                    return;
                }
                if (row->kind == Row::Kind::Group && row->expanded) {
                    _expanded.erase(joined(row->path));
                    return;
                }
                if (row->depth == 0) {
                    return;
                }
                for (std::size_t i = _selected; i-- > 0;) {
                    if (list[i].kind == Row::Kind::Group && list[i].depth + 1 == row->depth) {
                        _selected = i;
                        return;
                    }
                }
            }

            /// Into the group at `path`, as the menu's level.
            void enter(const std::vector<std::string>& path) {
                _selections[level()] = _selected;
                _path = path;
                const auto found = _selections.find(level());
                _selected = found == _selections.end() ? 0 : found->second;
                _top = 0;
            }

            /// Out of a search, to the group of the setting selected, or up a
            /// level, to the group left.
            void back() {
                if (!_filter.empty()) {
                    const auto row = selectedRow();
                    _filter.clear();
                    if (!row || !row->setting) {
                        _selected = _selections[level()];
                        return;
                    }
                    const auto path = row->path;
                    _path.assign(path.begin(), path.end() - 1);
                    _selected = 0;
                    selectPath(path);
                    _top = 0;
                    return;
                }
                if (_path.empty()) {
                    return;
                }
                _selections[level()] = _selected;
                const auto left = _path;
                _path.pop_back();
                _selected = 0;
                selectPath(left);
                _top = 0;
            }

            void find(const Key& key) {
                if (moved(key, rows().size())) {
                    return;
                }
                switch (key.kind) {
                    case Key::Kind::Text:
                        _filter += key.text;
                        _selected = 0;
                        return;
                    case Key::Kind::Backspace:
                        _filter.erase(before(_filter, _filter.size()));
                        _selected = 0;
                        return;
                    case Key::Kind::Enter:
                        _mode = Mode::Browse;
                        if (_filter.empty()) {
                            _selected = _selections[level()];
                        }
                        return;
                    case Key::Kind::Escape:
                    case Key::Kind::Interrupt:
                        _mode = Mode::Browse;
                        _filter.clear();
                        _selected = _selections[level()];
                        return;
                    default:
                        return;
                }
            }

            // --- changing a setting ---

            /// Begins changing the setting `index`.
            void start(std::size_t index, bool asText) { start(_settings[index], asText); }

            /// Begins changing `setting`: a Boolean is turned over at once, a
            /// colour picked, one of a few values chosen, and any other typed
            /// (any at all, `asText`).
            void start(Setting setting, bool asText) {
                if (setting.description.openChoices && setting.description.choices.empty() && _source.complete) {
                    _source.complete(setting.description);
                }
                const auto& description = setting.description;
                const auto value = setting.effectiveValue();
                _target = setting;
                _naming = false;
                if (!asText && description.type == SettingType::Boolean) {
                    apply(setting, Json(!(value && value->is_boolean() && value->get<bool>())));
                    return;
                }
                if (!asText && description.type == SettingType::Colour) {
                    startPicking(value && value->is_string() ? std::optional(value->get<std::string>()) : std::nullopt);
                    return;
                }
                if (!asText && !description.choices.empty()) {
                    _mode = Mode::Choose;
                    const auto name = value ? choiceName(description, *value) : std::nullopt;
                    const auto current = name ? std::ranges::find(description.choices, *name) : description.choices.end();
                    _chosen = current == description.choices.end() ? 0 : static_cast<std::size_t>(current - description.choices.begin());
                    return;
                }
                _mode = Mode::Edit;
                const auto name = value ? choiceName(description, *value) : std::nullopt;
                _buffer = name ? *name : value ? typed(*value) : std::string();
                _cursor = _buffer.size();
                _fresh = true;
            }

            void edit(const Key& key) {
                if (key.kind != Key::Kind::Enter) {
                    _message.clear();
                }
                // What was there goes when something else is typed first.
                if (std::exchange(_fresh, false) && key.kind == Key::Kind::Text) {
                    _buffer.clear();
                    _cursor = 0;
                }
                switch (key.kind) {
                    case Key::Kind::Text:
                        _buffer.insert(_cursor, key.text);
                        _cursor += key.text.size();
                        return;
                    case Key::Kind::Left:
                        _cursor = before(_buffer, _cursor);
                        return;
                    case Key::Kind::Right:
                        _cursor = after(_buffer, _cursor);
                        return;
                    case Key::Kind::Home:
                        _cursor = 0;
                        return;
                    case Key::Kind::End:
                        _cursor = _buffer.size();
                        return;
                    case Key::Kind::Backspace:
                        if (_cursor > 0) {
                            const std::size_t from = before(_buffer, _cursor);
                            _buffer.erase(from, _cursor - from);
                            _cursor = from;
                        }
                        return;
                    case Key::Kind::Delete:
                        _buffer.erase(_cursor, after(_buffer, _cursor) - _cursor);
                        return;
                    case Key::Kind::Escape:
                    case Key::Kind::Interrupt:
                        _mode = Mode::Browse;
                        _message.clear();
                        return;
                    case Key::Kind::Enter:
                        break;
                    default:
                        return;
                }
                if (!_target) {
                    _mode = Mode::Browse;
                    return;
                }
                if (_naming) {
                    if (_buffer.empty()) {
                        fail("Give the new entry a name");
                        return;
                    }
                    _mode = Mode::Browse;
                    created(_target->description.path, _buffer);
                    return;
                }
                const Setting setting = *_target;
                if (_buffer.empty() && setting.description.type != SettingType::String) {
                    fail("Give a value, or press u to unset it");
                    return;
                }
                auto value = parseSettingValue(setting.description, _buffer);
                if (!value) {
                    fail(value.error().message);
                    return;
                }
                if (apply(setting, std::move(*value))) {
                    _mode = Mode::Browse;
                }
            }

            void choose(const Key& key) {
                if (!_target) {
                    _mode = Mode::Browse;
                    return;
                }
                const auto choices = _target->description.choices;
                // moved() moves _selected.
                std::swap(_selected, _chosen);
                const bool chose = moved(key, choices.size());
                std::swap(_selected, _chosen);
                if (chose) {
                    return;
                }
                if (key.kind == Key::Kind::Escape || key.kind == Key::Kind::Interrupt) {
                    _mode = Mode::Browse;
                    return;
                }
                if (key.kind == Key::Kind::Text) {
                    // To the next choice beginning with what was typed.
                    for (std::size_t i = 1; i <= choices.size(); ++i) {
                        const std::size_t at = (_chosen + i) % choices.size();
                        if (lower(choices[at]).starts_with(lower(key.text))) {
                            _chosen = at;
                            break;
                        }
                    }
                    return;
                }
                if (key.kind == Key::Kind::Enter && _chosen < choices.size()) {
                    if (apply(*_target, Json(choices[_chosen]))) {
                        _mode = Mode::Browse;
                    }
                }
            }

            void confirm(const Key& key) {
                if (isText(key, "y") || isText(key, "Y")) {
                    _mode = Mode::Browse;
                    _quit = save();
                } else if (isText(key, "n") || isText(key, "N")) {
                    _quit = true;
                } else if (key.kind == Key::Kind::Escape || key.kind == Key::Kind::Interrupt || isText(key, "c")) {
                    _mode = Mode::Browse;
                    _message.clear();
                }
            }

            // --- adding and removing entries ---

            /// The keys of the entries of the group at `path`.
            std::vector<std::string> entries(const std::vector<std::string>& path) const {
                std::vector<std::string> out;
                for (const auto& each : _settings) {
                    if (under(each.description.path, path) && !std::ranges::contains(out, each.description.path[path.size()])) {
                        out.push_back(each.description.path[path.size()]);
                    }
                }
                return out;
            }

            /// Begins adding an entry to the group at `path`: of a numbered list
            /// at once, else asking first for its name.
            void add(const std::vector<std::string>& path) {
                const auto patterns = addable(path);
                if (patterns.empty()) {
                    fail("Nothing can be added here");
                    return;
                }
                if (patterns.front().path[path.size()] == "#") {
                    created(path, std::to_string(entries(path).size() + 1));
                    return;
                }
                Setting group;
                group.description = patterns.front();
                group.description.path = path;
                group.description.name = joined(path);
                _target = group;
                _naming = true;
                _mode = Mode::Edit;
                _buffer.clear();
                _cursor = 0;
                _fresh = false;
            }

            static Json zero(const SettingDescription& d) {
                if (d.defaultValue) {
                    return *d.defaultValue;
                }
                switch (d.type) {
                    case SettingType::Boolean:
                        return false;
                    case SettingType::Integer:
                        return 0;
                    case SettingType::Real:
                        return 0.0;
                    default:
                        return "";
                }
            }

            /// Makes the entry `key` of the group at `path`: a setting is changed
            /// as any other; an entry of several settings is made as the last
            /// one is, or with what each of its settings is when unset.
            void created(const std::vector<std::string>& path, const std::string& key) {
                auto entry = path;
                entry.push_back(key);
                const std::string name = joined(entry);
                const auto existing = entries(path);
                if (std::ranges::contains(existing, key)) {
                    fail(std::format("There is already {}", name));
                    return;
                }
                const auto patterns = addable(path);
                const auto scalar = std::ranges::find_if(patterns, [&](const SettingDescription& d) { return d.path.size() == path.size() + 1; });
                if (scalar != patterns.end()) {
                    Setting setting;
                    setting.description = *scalar;
                    setting.description.path = entry;
                    setting.description.name = name;
                    _selected = 0;
                    start(setting, false);
                    return;
                }
                Json value = Json::object();
                const bool list = std::ranges::any_of(patterns, [&](const SettingDescription& d) { return d.path.size() > path.size() + 1 && d.path[path.size() + 1] == "#"; });
                const bool numbered = patterns.front().path[path.size()] == "#";
                if (list) {
                    value = Json::array();
                } else if (numbered && !existing.empty()) {
                    for (const auto& each : _settings) {
                        const auto& at = each.description.path;
                        if (at.size() == path.size() + 2 && under(at, path) && at[path.size()] == existing.back() && each.value) {
                            value[at.back()] = *each.value;
                        }
                    }
                } else if (numbered) {
                    for (const auto& d : patterns) {
                        if (d.path.size() == path.size() + 2 && d.type != SettingType::Colour && d.type != SettingType::Value && d.type != SettingType::Point) {
                            value[d.path.back()] = zero(d);
                        }
                    }
                }
                if (auto done = _source.set(name, value); !done) {
                    fail(done.error().message);
                    return;
                }
                refresh();
                _done.emplace_back(name, patterns.front().file);
                _undone.clear();
                tell("Added " + name);
                if (path != _path) {
                    _expanded.insert(joined(path));
                }
                _expanded.insert(name);
                selectPath(entry);
            }

            /// Deletes the entry at `path`.
            void remove(const std::vector<std::string>& path) {
                const std::string name = joined(path);
                SettingFile file = SettingFile::Project;
                for (const auto& each : _settings) {
                    if (each.description.path == path || under(each.description.path, path)) {
                        file = each.description.file;
                        break;
                    }
                }
                if (auto done = _source.set(name, std::nullopt); !done) {
                    fail(done.error().message);
                    return;
                }
                refresh();
                _done.emplace_back(name, file);
                _undone.clear();
                tell("Deleted " + name);
                // Out of what is no more.
                while (!_path.empty() && (_path == path || under(_path, path))) {
                    back();
                }
                const auto count = rows().size();
                _selected = count == 0 ? 0 : std::min(_selected, count - 1);
            }

            // --- picking a colour ---

            void startPicking(const std::optional<std::string>& old) {
                _mode = Mode::Colour;
                _old = old;
                const auto held = old ? parseColour(*old) : std::nullopt;
                _oldRgb = held ? std::optional(held->rgb) : std::nullopt;
                _oldAlpha = held ? held->alpha : 1.0;
                _alpha = _oldAlpha;
                _picked = held ? held->rgb : Rgb{128, 128, 128};
                _hsl = toHsl(_picked);
                _focus = 1;
                _modelOpen = false;
            }

            /// The channels of the model shown, and their greatest values.
            /// The channels of the model shown, then the opacity in percent.
            std::array<double, 4> channels() const {
                if (_byHsl) {
                    return {_hsl.hue, _hsl.saturation, _hsl.lightness, _alpha * 100};
                }
                return {double(_picked.red), double(_picked.green), double(_picked.blue), _alpha * 100};
            }

            std::array<double, 4> greatest() const {
                return _byHsl ? std::array<double, 4>{359, 100, 100, 100} : std::array<double, 4>{255, 255, 255, 100};
            }

            void setChannel(std::size_t which, double value) {
                value = std::clamp(value, 0.0, greatest()[which]);
                if (which == 3) {
                    _alpha = std::round(value) / 100;
                } else if (_byHsl) {
                    (which == 0 ? _hsl.hue : which == 1 ? _hsl.saturation : _hsl.lightness) = value;
                    _picked = toRgb(_hsl);
                } else {
                    const int v = static_cast<int>(std::lround(value));
                    (which == 0 ? _picked.red : which == 1 ? _picked.green : _picked.blue) = v;
                    _hsl = toHsl(_picked);
                }
            }

            void pick(const Key& key) {
                if (_modelOpen) {
                    if (key.kind == Key::Kind::Up || key.kind == Key::Kind::Down) {
                        _modelChoice = 1 - _modelChoice;
                    } else if (key.kind == Key::Kind::Enter) {
                        _byHsl = _modelChoice == 1;
                        _modelOpen = false;
                    } else if (key.kind == Key::Kind::Escape) {
                        _modelOpen = false;
                    }
                    return;
                }
                constexpr int buttons = 5;  // Select; Cancel is 6
                switch (key.kind) {
                    case Key::Kind::Up:
                        _focus = _focus == 6 ? 4 : std::max(0, _focus - 1);
                        return;
                    case Key::Kind::Down:
                    case Key::Kind::Tab:
                        _focus = std::min(buttons, _focus + 1) == buttons && _focus >= buttons ? _focus : std::min(buttons, _focus + 1);
                        return;
                    case Key::Kind::Left:
                    case Key::Kind::Right:
                    case Key::Kind::PageUp:
                    case Key::Kind::PageDown:
                    case Key::Kind::Home:
                    case Key::Kind::End:
                        if (_focus >= buttons) {
                            if (key.kind == Key::Kind::Left || key.kind == Key::Kind::Right) {
                                _focus = _focus == 5 ? 6 : 5;
                            }
                            return;
                        }
                        if (_focus == 0) {
                            if (key.kind == Key::Kind::Left || key.kind == Key::Kind::Right) {
                                _byHsl = !_byHsl;
                            }
                            return;
                        }
                        {
                            const std::size_t which = static_cast<std::size_t>(_focus - 1);
                            const double now = channels()[which];
                            const double big = _byHsl || which == 3 ? 10 : 16;
                            const double to = key.kind == Key::Kind::Left       ? now - 1
                                              : key.kind == Key::Kind::Right    ? now + 1
                                              : key.kind == Key::Kind::PageDown ? now - big
                                              : key.kind == Key::Kind::PageUp   ? now + big
                                              : key.kind == Key::Kind::Home     ? 0
                                                                                : greatest()[which];
                            setChannel(which, which == 0 && _byHsl && (to < 0 || to > 359) ? std::fmod(to + 360, 360) : to);
                        }
                        return;
                    case Key::Kind::Enter:
                        if (_focus == 0) {
                            _modelOpen = true;
                            _modelChoice = _byHsl ? 1 : 0;
                        } else if (_focus == 6) {
                            _mode = Mode::Browse;
                        } else {
                            _mode = Mode::Browse;
                            if (_target) {
                                apply(*_target, Json(writeColour(_picked, _alpha, _old, _target->description.file)));
                            }
                        }
                        return;
                    case Key::Kind::Escape:
                    case Key::Kind::Interrupt:
                        _mode = Mode::Browse;
                        return;
                    default:
                        return;
                }
            }

            // --- changes ---

            void fail(std::string message) {
                _message = std::move(message);
                _failed = true;
            }

            void tell(std::string message) {
                _message = std::move(message);
                _failed = false;
            }

            /// Sets `setting` to `value`, or unsets it.  Returns whether it could be.
            bool apply(const Setting& setting, std::optional<Json> value) {
                const std::string name = setting.description.name;
                const SettingFile file = setting.description.file;
                const auto old = setting.value;
                if (auto done = _source.set(name, value); !done) {
                    fail(done.error().message);
                    return false;
                }
                refresh();
                const auto found = std::ranges::find_if(_settings, [&](const Setting& each) { return each.description.name == name; });
                const auto now = found == _settings.end() ? std::nullopt : found->value;
                const auto text = [&](const std::optional<Json>& v) {
                    const auto name = v ? choiceName(setting.description, *v) : std::nullopt;
                    return name && !v->is_string() ? *name : v ? v->dump() : std::string("(unset)");
                };
                if (now == old) {
                    tell(std::format("{} is already {}", name, text(old)));
                    return true;
                }
                _done.emplace_back(name, file);
                _undone.clear();
                tell(std::format("{}: {} -> {}", name, text(old), text(now)));
                // A new entry is selected.
                if (!finding() && !old && found != _settings.end()) {
                    auto group = found->description.path;
                    group.pop_back();
                    if (group != _path && under(group, _path)) {
                        _expanded.insert(joined(group));
                    }
                    selectPath(found->description.path);
                }
                return true;
            }

            using History = std::vector<std::pair<std::string, SettingFile>>;

            void step(History& from, History& to, std::string_view what, std::string_view done, const std::function<bool(SettingFile)>& action) {
                if (from.empty()) {
                    tell(std::format("Nothing to {}", what));
                    return;
                }
                auto last = from.back();
                from.pop_back();
                if (!action(last.second)) {
                    fail(std::format("Could not {} {}", what, last.first));
                    return;
                }
                refresh();
                tell(std::format("{} {}", done, last.first));
                to.push_back(std::move(last));
            }

            bool save() {
                auto saved = _source.save();
                if (!saved) {
                    fail(saved.error().message);
                    return false;
                }
                remember();
                tell(*saved);
                return true;
            }

            // --- drawing ---

            /// A value on a colour, in black or white, whichever shows on it.
            static SpanStyle badge(Rgb colour) { return SpanStyle{contrast(colour), colour}; }

            /// How the choice `name` of a setting is drawn: a severity, or a net
            /// class, on its colour.
            /// The colour of the net class `name` where this document draws it (a
            /// board its board colour, a schematic its schematic colour), if it
            /// has one that shows.
            std::optional<Rgb> classColour(std::string_view name) const {
                const std::string wanted = std::format("net_settings.classes.{}.{}", name, _board ? "pcb_color" : "schematic_color");
                for (const auto& each : _settings) {
                    if (each.description.name == wanted) {
                        const auto value = each.effectiveValue();
                        const auto colour = value && value->is_string() ? parseColour(value->get<std::string>()) : std::nullopt;
                        return colour && colour->alpha > 0 ? std::optional(colour->rgb) : std::nullopt;
                    }
                }
                return std::nullopt;
            }

            SpanStyle badgeFor(const SettingDescription& d, std::string_view name) const {
                if (d.kind == "net class") {
                    const auto colour = classColour(name);
                    return colour ? badge(*colour) : SpanStyle{};
                }
                if (d.kind == "severity") {
                    if (name == "error") {
                        return badge(deleteRed);
                    }
                    if (name == "warning") {
                        return badge(Rgb{220, 180, 40});
                    }
                    if (name == "ignore") {
                        return badge(Rgb{0, 0, 0});
                    }
                }
                return {};
            }

            /// The background of every other row: the terminal's, a little
            /// lighter where it is dark and darker where it is light.
            Rgb stripeColour() {
                if (!_stripe) {
                    std::optional<Rgb> under = _screen.background();
                    if (!under) {
                        // COLORFGBG, as some terminals set it, ends with the background's colour number.
                        const char* fgbg = std::getenv("COLORFGBG");
                        const std::string_view says = fgbg ? fgbg : "";
                        const std::string_view last = says.substr(says.find_last_of(';') == std::string_view::npos ? 0 : says.find_last_of(';') + 1);
                        under = last == "7" || last == "15" ? Rgb{255, 255, 255} : Rgb{0, 0, 0};
                    }
                    const bool dark = 0.299 * under->red + 0.587 * under->green + 0.114 * under->blue < 128;
                    const auto shift = [&](int v) { return std::clamp(v + (dark ? 18 : -14), 0, 255); };
                    _stripe = Rgb{shift(under->red), shift(under->green), shift(under->blue)};
                }
                return *_stripe;
            }

            /// A setting's value, as it is drawn.
            ScreenLine valueOf(const Setting& setting) const {
                ScreenLine out;
                const auto value = setting.effectiveValue();
                if (!value) {
                    put(out, "(unset)", fg(grey));
                    return out;
                }
                const auto& d = setting.description;
                if (value->is_boolean()) {
                    put(out, value->get<bool>() ? " true " : " false ", badge(value->get<bool>() ? trueGreen : deleteRed));
                } else if (d.type == SettingType::Colour && value->is_string()) {
                    if (const auto colour = parseColour(value->get<std::string>())) {
                        put(out, std::format("({}, {}, {})", colour->rgb.red, colour->rgb.green, colour->rgb.blue),
                            SpanStyle{contrast(colour->rgb), colour->rgb});
                    } else {
                        put(out, value->dump());
                    }
                } else if (!d.choices.empty()) {
                    // One of a few: a control that pops up a list of them.
                    const auto name = choiceName(d, *value);
                    const std::string shown = name ? *name : value->is_string() ? value->get<std::string>() : settingText(*value);
                    put(out, std::format("[ {} ▾ ]", shown), badgeFor(d, shown));
                } else {
                    put(out, value->is_string() ? value->dump() : settingText(*value));
                    if (!d.unit.empty()) {
                        put(out, " " + d.unit);
                    }
                }
                if (!setting.value) {
                    put(out, "  (default)");
                }
                return out;
            }

            std::vector<std::string> details(const Row& row) const {
                switch (row.kind) {
                    case Row::Kind::Add:
                        return {"Add an entry to " + joined(row.path), "", ""};
                    case Row::Kind::Delete:
                        return {"Delete " + joined(row.path), "Undo with z", ""};
                    case Row::Kind::Group:
                        return {joined(row.path), std::format("A group of {} setting{}", row.held, row.held == 1 ? "" : "s"), ""};
                    case Row::Kind::Setting:
                        break;
                }
                return details(_settings[*row.setting].description);
            }

            static std::vector<std::string> details(const SettingDescription& d) {
                std::string about = std::format("{}{}, in the {}", d.typeName(), d.unit.empty() ? "" : " in " + d.unit, to_string(d.file));
                if (d.defaultValue) {
                    about += "; default " + (d.defaultValue->is_string() ? d.defaultValue->dump() : settingText(*d.defaultValue));
                }
                if (!d.choices.empty()) {
                    about += "; one of " + listed(d.choices);
                }
                return {d.name, about, d.description};
            }

            /// The rule along the screen, with `note` at its end.
            static ScreenLine rule(std::size_t width, const std::string& note = {}) {
                std::string text;
                for (std::size_t i = columns(note); i < width; ++i) {
                    text += "─";
                }
                ScreenLine out;
                put(out, text + note);
                return out;
            }

            void draw() {
                const auto [width, height] = _screen.size();
                const std::size_t w = std::max<std::size_t>(width, 30);
                const std::size_t h = std::max<std::size_t>(height, 10);
                if (_mode == Mode::Colour) {
                    drawPicker(w, h);
                    return;
                }
                const std::size_t detailHeight = h >= 16 ? 3 : 0;
                _listHeight = h - 3 - 1 - detailHeight - 2;

                std::vector<ScreenLine> lines;
                const std::string flag = _source.modified() ? " [modified] " : "";
                ScreenLine title;
                put(title, fit(" " + _source.title, w - columns(flag), true), bold());
                put(title, flag, bold());
                lines.push_back(title);

                std::string where;
                if (_mode == Mode::Help) {
                    where = " Keys";
                } else if (finding()) {
                    where = " Settings with: " + _filter;
                } else {
                    where = " /";
                    for (std::size_t count = 1; count <= _path.size(); ++count) {
                        where += " " + labelOf({_path.begin(), _path.begin() + static_cast<std::ptrdiff_t>(count)}) + " /";
                    }
                }
                ScreenLine path;
                put(path, fit(where, w));
                lines.push_back(path);
                lines.push_back(rule(w));

                std::vector<ScreenLine> items;
                std::optional<std::pair<std::size_t, std::size_t>> cursor;  // in items, and column
                const auto list = rows();
                std::size_t valueColumn = 0;
                if (_mode == Mode::Help) {
                    for (const char* text : {"Up, Down, PgUp, PgDn, Home, End (or k, j, g, G)   move",
                                             "Return   open a group, as the menu; change a setting: a yes/no is turned",
                                             "         over, a colour picked, one of a few chosen, any other typed",
                                             "Esc or Backspace   back out of the group, or the search (Esc at the top quits)",
                                             "Right, Left (or l, h)   unfold and fold a group in place",
                                             "/   find settings by name: each word typed is in the name",
                                             "e   type a value, even for a yes/no, a colour or one of a few",
                                             "u   unset: its default is in effect",
                                             "a   add an entry to a list or map: a text variable, a via size, ...",
                                             "d or Delete   delete an entry of a list or map",
                                             "z   undo        y   redo",
                                             "s   save: only what changed is written",
                                             "q or Ctrl-C   quit, asked whether to save any changes",
                                             "*   marks a setting changed since saved, and a group holding one"}) {
                        ScreenLine line;
                        put(line, std::string("  ") + text);
                        items.push_back(line);
                    }
                    _top = 0;
                } else {
                    if (!list.empty()) {
                        _selected = std::min(_selected, list.size() - 1);
                    }
                    // The same columns at every level: as wide as the widest name as deep as it is.
                    const std::size_t labelWidth = std::min(std::max<std::size_t>(_labelWidth, 8), w / 2);
                    const std::size_t typeWidth = _typeWidth;
                    const Rgb stripe = stripeColour();
                    valueColumn = 1 + labelWidth + gap + typeWidth + gap;
                    for (std::size_t i = 0; i < list.size(); ++i) {
                        const Row& row = list[i];
                        ScreenLine line;
                        put(line, row.changed ? "*" : " ");
                        const std::string indent(2 * row.depth, ' ');
                        switch (row.kind) {
                            case Row::Kind::Group:
                                put(line, fit(indent + (row.expanded ? "▾ " : "▸ ") + labelOf(row.path), labelWidth, true));
                                put(line, std::string(gap + typeWidth + gap, ' '));
                                put(line, std::format("{} setting{}", row.held, row.held == 1 ? "" : "s"));
                                break;
                            case Row::Kind::Add:
                                put(line, fit(indent + "+ Add", labelWidth, true));
                                break;
                            case Row::Kind::Delete:
                                put(line, indent + " ");
                                put(line, " − Delete ", badge(deleteRed));
                                put(line, std::string(labelWidth > columns(indent) + 11 ? labelWidth - columns(indent) - 11 : 0, ' '));
                                break;
                            case Row::Kind::Setting: {
                                const Setting& setting = _settings[*row.setting];
                                if (finding()) {
                                    // The whole path, cut at its start rather than its end, so that its name shows.
                                    const std::string whole = "  " + row.label;
                                    const std::size_t used = columns(whole);
                                    put(line, used <= labelWidth ? fit(whole, labelWidth, true)
                                                                 : "  …" + std::string(std::string_view(whole).substr(first(whole, used - labelWidth + 3).size())));
                                } else {
                                    put(line, fit(indent + "  " + labelOf(row.path), labelWidth, true));
                                }
                                put(line, std::string(gap, ' '));
                                put(line, fit(setting.description.typeName(), typeWidth, true));
                                put(line, std::string(gap, ' '));
                                for (const auto& span : valueOf(setting).spans) {
                                    line.spans.push_back(span);
                                }
                                break;
                            }
                        }
                        if (i == _selected && _mode == Mode::Edit) {
                            // The value typed, where the value is.
                            line = fitted(line, valueColumn, true, {}, false);
                            const std::size_t room = w > valueColumn + 1 ? w - valueColumn - 1 : 1;
                            std::string shown = _buffer;
                            std::size_t at = columns(std::string_view(_buffer).substr(0, _cursor));
                            if (at + 1 >= room) {
                                const std::size_t drop = at + 2 - room;
                                shown = std::string(std::string_view(shown).substr(first(shown, drop).size()));
                                at -= drop;
                            }
                            SpanStyle field;
                            field.underline = true;
                            if (shown.empty() && _naming) {
                                put(line, fit("name of the new entry", room, true), field);
                            } else {
                                put(line, fit(shown, room, true), field);
                            }
                            cursor = std::pair(i, valueColumn + at);
                        }
                        const bool highlighted = i == _selected && _mode != Mode::Edit;
                        if (i % 2 == 1 && !highlighted) {
                            // Every other row on a background a little off the terminal's.
                            line = fitted(line, w, true, SpanStyle{std::nullopt, stripe});
                            for (auto& span : line.spans) {
                                if (!span.style.background) {
                                    span.style.background = stripe;
                                }
                            }
                        } else {
                            line = fitted(line, w);
                        }
                        if (highlighted) {
                            highlight(line, w);
                        }
                        items.push_back(line);
                    }
                }
                // Scrolled so that the selection shows.
                const std::size_t count = items.size();
                if (_mode != Mode::Help) {
                    if (_selected < _top) {
                        _top = _selected;
                    } else if (_selected >= _top + _listHeight) {
                        _top = _selected + 1 - _listHeight;
                    }
                    _top = std::min(_top, count > _listHeight ? count - _listHeight : 0);
                }
                const std::size_t listStart = lines.size();
                for (std::size_t i = 0; i < _listHeight; ++i) {
                    const std::size_t at = _top + i;
                    if (at < items.size()) {
                        lines.push_back(items[at]);
                    } else if (at == 0) {
                        ScreenLine empty;
                        put(empty, finding() ? "  (no setting has that in its name)" : "  (nothing here)");
                        lines.push_back(empty);
                    } else {
                        lines.push_back({});
                    }
                }
                // One of a few, chosen in a list over the rows below the value.
                if (_mode == Mode::Choose && _target && _selected >= _top && _selected < _top + _listHeight) {
                    const auto& choices = _target->description.choices;
                    std::size_t longest = 0;
                    for (const auto& choice : choices) {
                        longest = std::max(longest, columns(choice));
                    }
                    // Below the value if it fits there, its border and all, else above it.
                    const std::size_t row = _selected - _top;
                    const std::size_t tall = choices.size() + 2;
                    const std::size_t from = row + 1 + tall <= _listHeight ? row + 1 : row >= tall ? row - tall : 0;
                    std::vector<ScreenLine> listed;
                    for (std::size_t i = 0; i < choices.size(); ++i) {
                        ScreenLine item;
                        SpanStyle style = badgeFor(_target->description, choices[i]);
                        style.reverse = !style.background;
                        style.bold = i == _chosen;
                        put(item, fit(std::string(i == _chosen ? " > " : "   ") + choices[i] + " ", longest + 4, true), style);
                        listed.push_back(std::move(item));
                    }
                    const std::size_t column = std::min(valueColumn > 0 ? valueColumn - 1 : 0, w > longest + 6 ? w - longest - 6 : 0);
                    framed(lines, listStart + from, listStart + _listHeight, column, listed, longest + 4);
                    for (std::size_t i = listStart; i < listStart + _listHeight; ++i) {
                        lines[i] = fitted(lines[i], w);
                    }
                }
                const std::string position = count > _listHeight ? std::format(" {}-{} of {} ", _top + 1, std::min(count, _top + _listHeight), count) : "";
                lines.push_back(rule(w, position));
                if (detailHeight > 0) {
                    std::vector<std::string> about;
                    if ((_mode == Mode::Edit || _mode == Mode::Choose) && _target) {
                        about = _naming ? std::vector<std::string>{"A new entry of " + joined(_target->description.path), "Give its name", ""}
                                        : details(_target->description);
                    } else if (_mode != Mode::Help && _selected < list.size()) {
                        about = details(list[_selected]);
                    }
                    about.resize(detailHeight);
                    for (std::size_t i = 0; i < detailHeight; ++i) {
                        ScreenLine line;
                        put(line, fit(" " + about[i], w), i == 0 ? bold() : SpanStyle{});
                        lines.push_back(line);
                    }
                }
                std::string keys;
                switch (_mode) {
                    case Mode::Browse:
                        keys = " ⏎ open/change  Esc back  →← unfold/fold  / find  a add  d delete  e type  u unset  z undo  y redo  s save  q quit  ? keys";
                        break;
                    case Mode::Find:
                        keys = " Type words of the name  ↑↓ move  ⏎ done  Esc clear";
                        break;
                    case Mode::Edit:
                        keys = _naming ? " Type the new entry's name  ⏎ add  Esc cancel"
                               : _fresh ? " Type a new value, or ←→ to change this one  ⏎ set  Esc cancel"
                                        : " ⏎ set  Esc cancel";
                        break;
                    case Mode::Choose:
                        keys = " ↑↓ choose  ⏎ set  Esc cancel";
                        break;
                    case Mode::Confirm:
                        keys = " y save and quit  n quit without saving  Esc stay";
                        break;
                    case Mode::Help:
                    case Mode::Colour:
                        keys = " Any key to go back";
                        break;
                }
                ScreenLine hints;
                put(hints, fit(keys, w));
                lines.push_back(hints);
                ScreenLine message;
                if (_mode == Mode::Find) {
                    put(message, " Find: " + _filter);
                    cursor.reset();
                    lines.push_back(message);
                    _screen.draw(finish(lines, h), std::pair(lines.size() - 1, columns(" Find: " + _filter)));
                    return;
                }
                if (_mode == Mode::Confirm) {
                    put(message, " Save the changes before quitting? (y/n)", bold());
                } else if (!_message.empty()) {
                    put(message, fit(" " + _message, w - 1), _failed ? bold() : SpanStyle{});
                }
                lines.push_back(message);
                std::optional<std::pair<std::size_t, std::size_t>> shownCursor;
                if (cursor && cursor->first >= _top && cursor->first < _top + _listHeight) {
                    shownCursor = std::pair(listStart + cursor->first - _top, cursor->second);
                }
                _screen.draw(finish(lines, h), shownCursor);
            }

            static std::vector<ScreenLine> finish(std::vector<ScreenLine> lines, std::size_t height) {
                lines.resize(height);
                return lines;
            }

            /// Draws `items`, each `width` wide, in a box over `lines` from row
            /// `top` (its border's) and column `left`, none of it at or past row
            /// `bottom`: a list popped up over what is below it.
            static void framed(std::vector<ScreenLine>& lines, std::size_t top, std::size_t bottom, std::size_t left, const std::vector<ScreenLine>& items,
                               std::size_t width) {
                std::string rule;
                for (std::size_t i = 0; i < width; ++i) {
                    rule += "─";
                }
                const auto at = [&](std::size_t row, ScreenLine line) {
                    if (row < bottom && row < lines.size()) {
                        overlay(lines[row], left, line);
                    }
                };
                at(top, ScreenLine{{Span{"┌" + rule + "┐", SpanStyle{}}}});
                for (std::size_t i = 0; i < items.size(); ++i) {
                    ScreenLine line{{Span{"│", SpanStyle{}}}};
                    for (const auto& span : items[i].spans) {
                        line.spans.push_back(span);
                    }
                    line.spans.push_back(Span{"│", SpanStyle{}});
                    at(top + 1 + i, std::move(line));
                }
                at(top + 1 + items.size(), ScreenLine{{Span{"└" + rule + "┘", SpanStyle{}}}});
            }

            /// The colour picker, over the whole screen.
            void drawPicker(std::size_t w, std::size_t h) {
                std::vector<ScreenLine> lines(h);
                put(lines[0], fit(" Colour of " + (_target ? _target->description.name : std::string()), w), bold());
                lines[1] = rule(w);
                const std::size_t swatchWidth = std::min<std::size_t>(16, w / 5);
                const std::size_t swatchColumn = w - swatchWidth - 2;
                const std::size_t barStart = 6;
                const std::size_t barWidth = swatchColumn > barStart + 12 ? swatchColumn - barStart - 8 : 8;
                const auto focused = [&](int which) {
                    SpanStyle style;
                    style.reverse = _focus == which;
                    style.bold = _focus == which;
                    return style;
                };

                // The model, chosen from a list that opens below it.
                put(lines[3], "  Model  ");
                put(lines[3], std::format("[ {} ▾ ]", _byHsl ? "HSL" : "RGB"), focused(0));

                const auto names = _byHsl ? std::array<const char*, 4>{"H", "S", "L", "A"} : std::array<const char*, 4>{"R", "G", "B", "A"};
                const auto now = channels();
                for (std::size_t which = 0; which < 4; ++which) {
                    ScreenLine& line = lines[5 + 2 * which];
                    put(line, std::format("  {}   ", names[which]), focused(static_cast<int>(which) + 1));
                    const std::size_t marker = static_cast<std::size_t>(std::lround(now[which] / greatest()[which] * static_cast<double>(barWidth - 1)));
                    for (std::size_t i = 0; i < barWidth; ++i) {
                        const double t = static_cast<double>(i) / static_cast<double>(barWidth - 1);
                        Rgb colour;
                        if (which == 3) {
                            colour = overChecks(_picked, t, i % 2 == 0);  // transparent to opaque
                        } else if (!_byHsl) {
                            const int v = static_cast<int>(std::lround(t * 255));
                            colour = which == 0 ? Rgb{v, 0, 0} : which == 1 ? Rgb{0, v, 0} : Rgb{0, 0, v};
                        } else if (which == 0) {
                            colour = toRgb({t * 359, 100, 50});
                        } else if (which == 1) {
                            colour = toRgb({0, t * 100, 50});
                        } else {
                            const int v = static_cast<int>(std::lround(t * 255));
                            colour = {v, v, v};
                        }
                        put(line, i == marker ? "┃" : " ", SpanStyle{contrast(colour), colour, true});
                    }
                    put(line, std::format("  {:>3}{}", static_cast<int>(std::lround(now[which])), which == 3 ? "%" : ""), focused(static_cast<int>(which) + 1));
                }

                // The colour picked, and below it the old one.
                // Drawn over a checkerboard, which shows through as it is transparent.
                const auto swatch = [&](std::size_t from, const char* label, std::optional<Rgb> colour, double alpha) {
                    overlay(lines[from], swatchColumn, ScreenLine{{Span{fit(label, swatchWidth, true), SpanStyle{}}}});
                    for (std::size_t i = 1; i <= 3; ++i) {
                        ScreenLine row;
                        for (std::size_t x = 0; x < swatchWidth; ++x) {
                            if (colour) {
                                put(row, " ", SpanStyle{std::nullopt, overChecks(*colour, alpha, (x / 2 + i) % 2 == 0)});
                            } else {
                                put(row, i == 2 && x >= 2 && x < 6 ? std::string("none").substr(x - 2, 1) : " ");
                            }
                        }
                        overlay(lines[from + i], swatchColumn, row);
                    }
                };
                swatch(3, "New", _picked, _alpha);
                swatch(8, "Old", _oldRgb, _oldAlpha);
                put(lines[14], "  ");
                put(lines[14], "[ Select ]", focused(5));
                put(lines[14], "   ");
                put(lines[14], "[ Cancel ]", focused(6));

                if (_modelOpen) {
                    std::vector<ScreenLine> items;
                    for (std::size_t i = 0; i < 2; ++i) {
                        SpanStyle style;
                        style.reverse = true;
                        style.bold = _modelChoice == i;
                        items.push_back(ScreenLine{{Span{std::string(_modelChoice == i ? " > " : "   ") + (i == 0 ? "RGB " : "HSL "), style}}});
                    }
                    framed(lines, 4, h - 1, 8, items, 7);
                }
                put(lines[h - 1],
                    fit(" ↑↓ move  ←→ change (PgUp/PgDn by more, Home/End to the ends)  ⏎ select  Esc cancel", w));
                for (auto& line : lines) {
                    line = fitted(line, w);
                }
                _screen.draw(lines, std::nullopt);
            }

            SettingsSource& _source;
            KeySource& _keys;
            Screen& _screen;
            std::vector<Setting> _settings;
            std::vector<std::vector<std::string>> _patterns;  ///< Each setting's pattern, split.
            std::unordered_map<std::string, std::string> _labels;  ///< Friendly names, by path.
            bool _board = false;  ///< Whether a board's settings are edited, else a schematic's.
            std::size_t _labelWidth = 0;
            std::size_t _typeWidth = 0;
            std::optional<Rgb> _stripe;
            std::map<std::string, std::optional<Json>> _saved;

            Mode _mode = Mode::Browse;
            std::vector<std::string> _path;
            std::set<std::string> _expanded;
            std::map<std::string, std::size_t> _selections;
            std::size_t _selected = 0;
            std::size_t _top = 0;
            std::size_t _listHeight = 10;
            std::string _filter;

            std::optional<Setting> _target;  ///< What is being changed.
            bool _naming = false;            ///< Asking for the name of a new entry.
            std::string _buffer;
            std::size_t _cursor = 0;
            bool _fresh = false;  ///< Nothing typed yet.
            std::size_t _chosen = 0;

            std::optional<std::string> _old;  ///< The colour being changed, as it is written.
            std::optional<Rgb> _oldRgb;
            double _oldAlpha = 1.0;
            double _alpha = 1.0;  ///< The opacity picked, 0 to 1.
            Rgb _picked;
            Hsl _hsl;
            bool _byHsl = false;
            int _focus = 1;  ///< 0 the model, 1 to 3 the sliders, 4 opacity, 5 Select, 6 Cancel.
            bool _modelOpen = false;
            std::size_t _modelChoice = 0;

            std::string _message;
            bool _failed = false;
            History _done;
            History _undone;
            bool _quit = false;
        };

    }  // namespace

    bool runSettingsMenu(SettingsSource& source, KeySource& keys, Screen& screen) {
        return Menu(source, keys, screen).run();
    }

    // --- the terminal -----------------------------------------------------------------

    namespace {

        /// Whether the terminal draws any colour, rather than 256 of them.
        bool trueColour() {
            const char* colourTerm = std::getenv("COLORTERM");
            const std::string_view says = colourTerm ? colourTerm : "";
            return says == "truecolor" || says == "24bit";
        }

        /// The nearest of the terminal's 256 colours to `rgb`.
        int nearest256(Rgb rgb) {
            const auto level = [](int v) { return v < 48 ? 0 : v < 115 ? 1 : (v - 35) / 40; };
            const int r = level(rgb.red);
            const int g = level(rgb.green);
            const int b = level(rgb.blue);
            constexpr std::array<int, 6> steps = {0, 95, 135, 175, 215, 255};
            const int cube = 16 + 36 * r + 6 * g + b;
            const int average = (rgb.red + rgb.green + rgb.blue) / 3;
            const int greyIndex = average > 238 ? 23 : std::max(0, (average - 3) / 10);
            const int greyLevel = 8 + 10 * greyIndex;
            const auto distance = [&](int cr, int cg, int cb) { return (cr - rgb.red) * (cr - rgb.red) + (cg - rgb.green) * (cg - rgb.green) + (cb - rgb.blue) * (cb - rgb.blue); };
            return distance(greyLevel, greyLevel, greyLevel) < distance(steps[static_cast<std::size_t>(r)], steps[static_cast<std::size_t>(g)], steps[static_cast<std::size_t>(b)]) ? 232 + greyIndex : cube;
        }

        std::string styleCode(const SpanStyle& style, bool full) {
            std::string out = "\x1b[0";
            if (style.bold) {
                out += ";1";
            }
            if (style.underline) {
                out += ";4";
            }
            if (style.reverse) {
                out += ";7";
            }
            const auto colour = [&](int base, const Rgb& rgb) {
                return full ? std::format(";{};2;{};{};{}", base, rgb.red, rgb.green, rgb.blue) : std::format(";{};5;{}", base, nearest256(rgb));
            };
            if (style.foreground) {
                out += colour(38, *style.foreground);
            }
            if (style.background) {
                out += colour(48, *style.background);
            }
            return out + "m";
        }

        /// Taking the terminal's alternate screen and hiding its cursor, and back.
        constexpr std::string_view enterScreen = "\x1b[?1049h\x1b[?25l\x1b[H\x1b[2J";
        constexpr std::string_view leaveScreen = "\x1b[0m\x1b[?25h\x1b[?1049l";

    }  // namespace

#if defined(_WIN32)

    struct MenuTerminal::State {
        HANDLE input = INVALID_HANDLE_VALUE;
        HANDLE output = INVALID_HANDLE_VALUE;
        DWORD inputMode = 0;
        DWORD outputMode = 0;
        UINT codePage = 0;
        std::string pending;  ///< Bytes of keys read and not yet taken.
        wchar_t highSurrogate = 0;
    };

    Result<std::unique_ptr<MenuTerminal>> MenuTerminal::open() {
        auto state = std::make_unique<State>();
        state->input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        state->output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (state->input == INVALID_HANDLE_VALUE || state->output == INVALID_HANDLE_VALUE || !GetConsoleMode(state->input, &state->inputMode) ||
            !GetConsoleMode(state->output, &state->outputMode)) {
            if (state->input != INVALID_HANDLE_VALUE) {
                CloseHandle(state->input);
            }
            if (state->output != INVALID_HANDLE_VALUE) {
                CloseHandle(state->output);
            }
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no console to interact in"});
        }
        SetConsoleMode(state->input, ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS);
        SetConsoleMode(state->output, state->outputMode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        state->codePage = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        std::unique_ptr<MenuTerminal> terminal(new MenuTerminal(std::move(state)));
        terminal->write(std::string(enterScreen));
        return terminal;
    }

    MenuTerminal::~MenuTerminal() {
        write(std::string(leaveScreen));
        SetConsoleMode(_state->input, _state->inputMode);
        SetConsoleMode(_state->output, _state->outputMode);
        SetConsoleOutputCP(_state->codePage);
        CloseHandle(_state->input);
        CloseHandle(_state->output);
    }

    int MenuTerminal::read(int milliseconds) {
        while (_state->pending.empty()) {
            const DWORD wait = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
            const DWORD ready = WaitForSingleObject(_state->input, wait);
            if (ready == WAIT_TIMEOUT) {
                return timedOut;
            }
            if (ready != WAIT_OBJECT_0) {
                return ended;
            }
            INPUT_RECORD record{};
            DWORD read = 0;
            if (!ReadConsoleInputW(_state->input, &record, 1, &read)) {
                return ended;
            }
            if (read == 0) {
                continue;
            }
            if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
                _state->pending += '\x0c';
                continue;
            }
            if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) {
                continue;
            }
            const auto& event = record.Event.KeyEvent;
            std::string bytes;
            switch (event.wVirtualKeyCode) {
                case VK_UP:
                    bytes = "\x1b[A";
                    break;
                case VK_DOWN:
                    bytes = "\x1b[B";
                    break;
                case VK_RIGHT:
                    bytes = "\x1b[C";
                    break;
                case VK_LEFT:
                    bytes = "\x1b[D";
                    break;
                case VK_HOME:
                    bytes = "\x1b[H";
                    break;
                case VK_END:
                    bytes = "\x1b[F";
                    break;
                case VK_PRIOR:
                    bytes = "\x1b[5~";
                    break;
                case VK_NEXT:
                    bytes = "\x1b[6~";
                    break;
                case VK_DELETE:
                    bytes = "\x1b[3~";
                    break;
                case VK_ESCAPE:
                    bytes = "\x1b";
                    break;
                case VK_RETURN:
                    bytes = "\r";
                    break;
                case VK_BACK:
                    bytes = "\x7f";
                    break;
                case VK_TAB:
                    bytes = "\t";
                    break;
                default: {
                    const wchar_t c = event.uChar.UnicodeChar;
                    if (c == 0) {
                        break;
                    }
                    if (c >= 0xd800 && c < 0xdc00) {
                        _state->highSurrogate = c;
                        break;
                    }
                    char32_t code = c;
                    if (c >= 0xdc00 && c < 0xe000) {
                        code = 0x10000 + ((static_cast<char32_t>(_state->highSurrogate) - 0xd800) << 10) + (c - 0xdc00);
                    }
                    if (code < 0x80) {
                        bytes += static_cast<char>(code);
                    } else if (code < 0x800) {
                        bytes += static_cast<char>(0xc0 | (code >> 6));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    } else if (code < 0x10000) {
                        bytes += static_cast<char>(0xe0 | (code >> 12));
                        bytes += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    } else {
                        bytes += static_cast<char>(0xf0 | (code >> 18));
                        bytes += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
                        bytes += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    }
                }
            }
            for (WORD i = 0; i < std::max<WORD>(event.wRepeatCount, 1); ++i) {
                _state->pending += bytes;
            }
        }
        const int out = static_cast<unsigned char>(_state->pending.front());
        _state->pending.erase(0, 1);
        return out;
    }

    std::optional<Rgb> MenuTerminal::askBackground() {
        return std::nullopt;  // the console does not say; COLORFGBG may
    }

    std::pair<std::size_t, std::size_t> MenuTerminal::size() {
        CONSOLE_SCREEN_BUFFER_INFO info;
        if (GetConsoleScreenBufferInfo(_state->output, &info)) {
            return {static_cast<std::size_t>(info.srWindow.Right - info.srWindow.Left + 1), static_cast<std::size_t>(info.srWindow.Bottom - info.srWindow.Top + 1)};
        }
        return {80, 24};
    }

    void MenuTerminal::write(const std::string& text) {
        std::size_t at = 0;
        while (at < text.size()) {
            DWORD written = 0;
            if (!WriteFile(_state->output, text.data() + at, static_cast<DWORD>(text.size() - at), &written, nullptr) || written == 0) {
                return;
            }
            at += written;
        }
    }

#else

    struct MenuTerminal::State {
        int descriptor = -1;
        termios was{};
    };

    Result<std::unique_ptr<MenuTerminal>> MenuTerminal::open() {
        auto state = std::make_unique<State>();
        state->descriptor = ::open("/dev/tty", O_RDWR | O_CLOEXEC);
        if (state->descriptor < 0) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no terminal to interact in"});
        }
        if (tcgetattr(state->descriptor, &state->was) != 0) {
            ::close(state->descriptor);
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no terminal to interact in"});
        }
        termios raw = state->was;
        raw.c_iflag &= ~static_cast<tcflag_t>(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON | IEXTEN | ISIG);
        raw.c_cflag |= CS8;
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(state->descriptor, TCSAFLUSH, &raw);
        std::unique_ptr<MenuTerminal> terminal(new MenuTerminal(std::move(state)));
        terminal->write(std::string(enterScreen));
        terminal->_background = terminal->askBackground();
        return terminal;
    }

    std::optional<Rgb> MenuTerminal::askBackground() {
        // OSC 11 asks the terminal its background: it answers `ESC ] 11 ; rgb:RRRR/GGGG/BBBB`,
        // ended by BEL or ESC \, or, if it does not know the question, not at all.
        write("\x1b]11;?\x1b\\");
        std::string answer;
        while (answer.size() < 64) {
            const int c = read(200);
            if (c < 0) {
                break;
            }
            if (c == 0x07 || (c == '\\' && answer.ends_with('\x1b'))) {
                break;
            }
            answer.push_back(static_cast<char>(c));
        }
        const std::size_t at = answer.find("rgb:");
        if (at == std::string::npos) {
            return std::nullopt;
        }
        std::array<int, 3> channels{};
        std::size_t from = at + 4;
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t end = answer.find_first_of("/\x1b", from);
            const std::string hex = answer.substr(from, end - from);
            if (hex.empty() || hex.size() > 4 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                return std::nullopt;
            }
            // 1 to 4 hex digits: scaled to 0-255.
            const double most = std::pow(16.0, static_cast<double>(hex.size())) - 1;
            channels[i] = static_cast<int>(std::lround(std::stoi(hex, nullptr, 16) / most * 255));
            from = end + 1;
        }
        return Rgb{channels[0], channels[1], channels[2]};
    }

    MenuTerminal::~MenuTerminal() {
        write(std::string(leaveScreen));
        tcsetattr(_state->descriptor, TCSAFLUSH, &_state->was);
        ::close(_state->descriptor);
    }

    int MenuTerminal::read(int milliseconds) {
        while (true) {
            // Waiting without end, it looks now and then whether the terminal's size changed.
            // select, as poll does not work on a terminal device on macOS.
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(_state->descriptor, &ready);
            const int wait = milliseconds < 0 ? 250 : milliseconds;
            timeval timeout{wait / 1000, static_cast<decltype(timeval::tv_usec)>((wait % 1000) * 1000)};
            const int polled = select(_state->descriptor + 1, &ready, nullptr, nullptr, &timeout);
            if (polled < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return ended;
            }
            if (polled == 0) {
                if (milliseconds >= 0) {
                    return timedOut;
                }
                if (size() != _drawnSize) {
                    return 0x0c;
                }
                continue;
            }
            unsigned char c = 0;
            const auto got = ::read(_state->descriptor, &c, 1);
            if (got == 1) {
                return c;
            }
            if (got < 0 && errno == EINTR) {
                continue;
            }
            return ended;
        }
    }

    std::pair<std::size_t, std::size_t> MenuTerminal::size() {
        winsize size{};
        if (ioctl(_state->descriptor, TIOCGWINSZ, &size) == 0 && size.ws_col > 0 && size.ws_row > 0) {
            return {size.ws_col, size.ws_row};
        }
        return {80, 24};
    }

    void MenuTerminal::write(const std::string& text) {
        std::size_t at = 0;
        while (at < text.size()) {
            const auto written = ::write(_state->descriptor, text.data() + at, text.size() - at);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                return;
            }
            at += static_cast<std::size_t>(written);
        }
    }

#endif

    MenuTerminal::MenuTerminal(std::unique_ptr<State> state) : _state(std::move(state)) {}

    void MenuTerminal::draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> cursor) {
        _drawnSize = size();
        static const bool full = trueColour();
        std::string frame = "\x1b[?25l\x1b[H";
        for (std::size_t row = 0; row < lines.size(); ++row) {
            for (const auto& span : lines[row].spans) {
                frame += styleCode(span.style, full);
                frame += span.text;
            }
            frame += "\x1b[0m\x1b[K";
            if (row + 1 < lines.size()) {
                frame += "\r\n";
            }
        }
        if (cursor) {
            frame += std::format("\x1b[{};{}H\x1b[?25h", cursor->first + 1, cursor->second + 1);
        }
        write(frame);
    }

}  // namespace qicad::tool
