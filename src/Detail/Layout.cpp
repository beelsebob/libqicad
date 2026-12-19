/// @file
/// Internal: version-control-friendly writing (see Layout.hpp): the JSON span
/// parser, structural hashing and comparison, and the layout merge.
#include "Detail/Layout.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Detail/Reader.hpp"

namespace qicad::detail::layout {
    namespace {

        constexpr std::string_view bom = "\xEF\xBB\xBF";

        // --- JSON span parser -------------------------------------------------------------

        /// A JSON reader that keeps positions.  Members of an object are containers
        /// (opening part `"key": `, one child: the value); a document is a container
        /// holding the root value.
        class JsonSpans {
        public:
            JsonSpans(std::string_view text, bool comments) : _text(text), _comments(comments) {}

            std::optional<SpanNode> run() {
                SpanNode root;
                root.kind = Kind::Container;
                root.key = "#document";
                if (!skipSpace()) {
                    return std::nullopt;
                }
                auto value = parseValue(0);
                if (!value || !skipSpace() || _position != _text.size()) {
                    return std::nullopt;
                }
                root.children.push_back(std::move(*value));
                root.end = root.closeBegin = _text.size();
                return root;
            }

        private:
            static constexpr int maxDepth = 512;

            /// Skips whitespace and, when allowed, comments.  False on a bad comment.
            bool skipSpace() {
                while (_position < _text.size()) {
                    const char c = _text[_position];
                    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                        ++_position;
                    } else if (_comments && c == '/' && _position + 1 < _text.size() && _text[_position + 1] == '/') {
                        while (_position < _text.size() && _text[_position] != '\n') {
                            ++_position;
                        }
                    } else if (_comments && c == '/' && _position + 1 < _text.size() && _text[_position + 1] == '*') {
                        const auto close = _text.find("*/", _position + 2);
                        if (close == std::string_view::npos) {
                            return false;
                        }
                        _position = close + 2;
                    } else {
                        break;
                    }
                }
                return true;
            }

            std::optional<SpanNode> parseValue(int depth) {
                if (_position >= _text.size() || depth > maxDepth) {
                    return std::nullopt;
                }
                const char c = _text[_position];
                if (c == '{' || c == '[') {
                    return parseContainer(depth, c == '{');
                }
                SpanNode node;
                node.begin = _position;
                node.group = "#value";
                if (c == '"') {
                    auto text = parseString();
                    if (!text) {
                        return std::nullopt;
                    }
                    node.key = "s" + *text;
                } else if (c == '-' || (c >= '0' && c <= '9')) {
                    if (!parseNumber(node)) {
                        return std::nullopt;
                    }
                } else {
                    for (const std::string_view literal : {"true", "false", "null"}) {
                        if (_text.substr(_position).starts_with(literal)) {
                            node.key = "l" + std::string(literal);
                            _position += literal.size();
                            break;
                        }
                    }
                    if (node.key.empty()) {
                        return std::nullopt;
                    }
                }
                node.end = _position;
                return node;
            }

            std::optional<SpanNode> parseContainer(int depth, bool object) {
                SpanNode node;
                node.kind = Kind::Container;
                node.begin = _position;
                node.openEnd = ++_position;
                node.key = object ? "{" : "[";
                node.group = "#value";
                const char close = object ? '}' : ']';
                if (!skipSpace()) {
                    return std::nullopt;
                }
                if (_position < _text.size() && _text[_position] == close) {
                    node.closeBegin = _position;
                    node.end = ++_position;
                    return node;
                }
                while (true) {
                    auto child = object ? parseMember(depth + 1) : parseValue(depth + 1);
                    if (!child || !skipSpace() || _position >= _text.size()) {
                        return std::nullopt;
                    }
                    node.children.push_back(std::move(*child));
                    if (_text[_position] == close) {
                        node.closeBegin = _position;
                        node.end = ++_position;
                        return node;
                    }
                    if (_text[_position] != ',') {
                        return std::nullopt;
                    }
                    node.commas.push_back(_position++);
                    if (!skipSpace()) {
                        return std::nullopt;
                    }
                }
            }

            std::optional<SpanNode> parseMember(int depth) {
                if (_position >= _text.size() || _text[_position] != '"') {
                    return std::nullopt;
                }
                SpanNode member;
                member.kind = Kind::Container;
                member.begin = _position;
                auto name = parseString();
                if (!name || !skipSpace() || _position >= _text.size() || _text[_position] != ':') {
                    return std::nullopt;
                }
                ++_position;
                if (!skipSpace()) {
                    return std::nullopt;
                }
                member.openEnd = _position;
                member.key = "m" + *name;
                member.group = member.key;
                auto value = parseValue(depth);
                if (!value) {
                    return std::nullopt;
                }
                member.end = member.closeBegin = value->end;
                member.children.push_back(std::move(*value));
                return member;
            }

            /// The decoded string at _position (the opening quote).
            std::optional<std::string> parseString() {
                std::string out;
                ++_position;
                while (_position < _text.size()) {
                    const char c = _text[_position++];
                    if (c == '"') {
                        return out;
                    }
                    if (static_cast<unsigned char>(c) < 0x20) {
                        return std::nullopt;
                    }
                    if (c != '\\') {
                        out.push_back(c);
                        continue;
                    }
                    if (_position >= _text.size()) {
                        return std::nullopt;
                    }
                    const char e = _text[_position++];
                    switch (e) {
                        case '"':
                            out.push_back('"');
                            break;
                        case '\\':
                            out.push_back('\\');
                            break;
                        case '/':
                            out.push_back('/');
                            break;
                        case 'b':
                            out.push_back('\b');
                            break;
                        case 'f':
                            out.push_back('\f');
                            break;
                        case 'n':
                            out.push_back('\n');
                            break;
                        case 'r':
                            out.push_back('\r');
                            break;
                        case 't':
                            out.push_back('\t');
                            break;
                        case 'u': {
                            auto unit = hex4();
                            if (!unit) {
                                return std::nullopt;
                            }
                            char32_t cp = *unit;
                            if (cp >= 0xD800 && cp <= 0xDBFF) {
                                if (_position + 1 >= _text.size() || _text[_position] != '\\' || _text[_position + 1] != 'u') {
                                    return std::nullopt;
                                }
                                _position += 2;
                                auto low = hex4();
                                if (!low || *low < 0xDC00 || *low > 0xDFFF) {
                                    return std::nullopt;
                                }
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (*low - 0xDC00);
                            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                                return std::nullopt;
                            }
                            appendUtf8(out, cp);
                            break;
                        }
                        default:
                            return std::nullopt;
                    }
                }
                return std::nullopt;
            }

            std::optional<char32_t> hex4() {
                if (_text.size() - _position < 4) {
                    return std::nullopt;
                }
                std::uint32_t value = 0;
                const auto [ptr, ec] = std::from_chars(_text.data() + _position, _text.data() + _position + 4, value, 16);
                if (ec != std::errc{} || ptr != _text.data() + _position + 4) {
                    return std::nullopt;
                }
                _position += 4;
                return static_cast<char32_t>(value);
            }

            static void appendUtf8(std::string& out, char32_t cp) {
                if (cp < 0x80) {
                    out.push_back(static_cast<char>(cp));
                } else if (cp < 0x800) {
                    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                } else if (cp < 0x10000) {
                    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                } else {
                    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                }
            }

            /// Numbers are compared by value, whatever their spelling: `6`, `6.0`
            /// and `6e0` are the same number.  (Where the kind matters to a format,
            /// reading the merged text back tells.)
            bool parseNumber(SpanNode& node) {
                const std::size_t start = _position;
                if (_text[_position] == '-') {
                    ++_position;
                }
                const auto digits = [&] {
                    const std::size_t from = _position;
                    while (_position < _text.size() && _text[_position] >= '0' && _text[_position] <= '9') {
                        ++_position;
                    }
                    return _position - from;
                };
                if (digits() == 0) {
                    return false;
                }
                bool real = false;
                if (_position < _text.size() && _text[_position] == '.') {
                    ++_position;
                    real = true;
                    if (digits() == 0) {
                        return false;
                    }
                }
                if (_position < _text.size() && (_text[_position] == 'e' || _text[_position] == 'E')) {
                    ++_position;
                    real = true;
                    if (_position < _text.size() && (_text[_position] == '+' || _text[_position] == '-')) {
                        ++_position;
                    }
                    if (digits() == 0) {
                        return false;
                    }
                }
                const std::string_view spelling = _text.substr(start, _position - start);
                double value = 0;
                const auto [ptr, ec] = std::from_chars(spelling.data(), spelling.data() + spelling.size(), value);
                if (ec != std::errc{} && ec != std::errc::result_out_of_range) {
                    return false;
                }
                // Integers too large for a double keep their spelling as identity.
                node.key = "n" + (real ? std::string() : std::string(spelling));
                node.number = value;
                if (!real && std::abs(value) < 9007199254740992.0) {
                    node.key = "n";
                }
                return true;
            }

            std::string_view _text;
            bool _comments;
            std::size_t _position = 0;
        };

        // --- hashing and comparison -------------------------------------------------------

        std::uint64_t mix(std::uint64_t seed, std::uint64_t value) {
            return seed ^ (value + 0x9E3779B97F4A7C15ULL + (seed << 6) + (seed >> 2));
        }

        void computeHashes(SpanNode& node) {
            std::uint64_t hash = std::hash<int>{}(static_cast<int>(node.kind));
            if (node.number) {
                const double value = *node.number == 0.0 ? 0.0 : *node.number;  // -0 is 0
                hash = mix(hash, std::hash<double>{}(value));
            } else {
                hash = mix(hash, std::hash<std::string>{}(node.key));
            }
            for (auto& child : node.children) {
                computeHashes(child);
                hash = mix(hash, child.hash);
            }
            node.hash = hash;
        }

        bool sameScalar(const SpanNode& a, const SpanNode& b) {
            if (a.number && b.number) {
                // By value (and, for JSON integers beyond a double's precision, by
                // spelling as well).
                return *a.number == *b.number && (a.key == b.key || a.key.size() <= 1 || b.key.size() <= 1);
            }
            return !a.number && !b.number && a.key == b.key;
        }

        bool equal(const SpanNode& a, const SpanNode& b) {
            if (a.hash != b.hash || a.kind != b.kind || a.children.size() != b.children.size()) {
                return false;
            }
            if (a.kind != Kind::Container) {
                return sameScalar(a, b);
            }
            if (a.key != b.key) {
                return false;
            }
            for (std::size_t i = 0; i < a.children.size(); ++i) {
                if (!equal(a.children[i], b.children[i])) {
                    return false;
                }
            }
            return true;
        }

        /// Whether two unequal nodes may be merged in place (one edited into the
        /// other) rather than replaced.
        bool pairable(const SpanNode& a, const SpanNode& b) {
            if (a.kind != b.kind || a.kind == Kind::Comment) {
                return false;
            }
            return a.kind == Kind::Scalar || a.key == b.key;
        }

        /// A container whose children do not all follow its opening part (a comment
        /// between `(` and the head) is never merged, only copied or replaced.
        bool mergeable(const SpanNode& node) {
            return std::ranges::all_of(node.children, [&](const SpanNode& c) { return c.begin >= node.openEnd; });
        }

        // --- alignment ----------------------------------------------------------------------

        constexpr std::size_t npos = static_cast<std::size_t>(-1);

        /// Order-preserving matches between `a` and `b` (indices into `oldChildren`
        /// and `newChildren`): equal nodes are matched, then unmatched pairable
        /// nodes between consecutive matches are paired in order.
        void alignGroup(const std::vector<SpanNode>& oldChildren, const std::vector<SpanNode>& newChildren, const std::vector<std::size_t>& a,
                        const std::vector<std::size_t>& b, std::vector<std::size_t>& oldPartner, std::vector<std::size_t>& newPartner,
                        std::vector<bool>& exact) {
            const auto eq = [&](std::size_t i, std::size_t j) {
                return equal(oldChildren[a[i]], newChildren[b[j]]);
            };
            std::vector<std::pair<std::size_t, std::size_t>> matches;
            // Common prefix and suffix.
            std::size_t prefix = 0;
            while (prefix < a.size() && prefix < b.size() && eq(prefix, prefix)) {
                matches.emplace_back(prefix, prefix);
                ++prefix;
            }
            std::size_t suffix = 0;
            while (suffix < a.size() - prefix && suffix < b.size() - prefix && eq(a.size() - 1 - suffix, b.size() - 1 - suffix)) {
                ++suffix;
            }
            const std::size_t aEnd = a.size() - suffix;
            const std::size_t bEnd = b.size() - suffix;
            const std::size_t m = aEnd - prefix;
            const std::size_t n = bEnd - prefix;
            if (m > 0 && n > 0) {
                if (m * n <= 4'000'000) {
                    // Longest common subsequence.
                    std::vector<std::uint32_t> table((m + 1) * (n + 1), 0);
                    const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& {
                        return table[i * (n + 1) + j];
                    };
                    for (std::size_t i = m; i-- > 0;) {
                        for (std::size_t j = n; j-- > 0;) {
                            at(i, j) = eq(prefix + i, prefix + j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
                        }
                    }
                    for (std::size_t i = 0, j = 0; i < m && j < n;) {
                        if (eq(prefix + i, prefix + j)) {
                            matches.emplace_back(prefix + i, prefix + j);
                            ++i;
                            ++j;
                        } else if (at(i + 1, j) >= at(i, j + 1)) {
                            ++i;
                        } else {
                            ++j;
                        }
                    }
                } else {
                    // Too large: match equal nodes greedily, in order.
                    std::unordered_multimap<std::uint64_t, std::size_t> byHash;
                    for (std::size_t i = prefix; i < aEnd; ++i) {
                        byHash.emplace(oldChildren[a[i]].hash, i);
                    }
                    std::size_t last = prefix;
                    for (std::size_t j = prefix; j < bEnd; ++j) {
                        std::size_t best = npos;
                        const auto [first, end] = byHash.equal_range(newChildren[b[j]].hash);
                        for (auto it = first; it != end; ++it) {
                            if (it->second >= last && it->second < best && eq(it->second, j)) {
                                best = it->second;
                            }
                        }
                        if (best != npos) {
                            matches.emplace_back(best, j);
                            last = best + 1;
                        }
                    }
                }
            }
            for (std::size_t k = 0; k < suffix; ++k) {
                matches.emplace_back(aEnd + k, bEnd + k);
            }
            std::ranges::sort(matches);
            // Record the matches, and pair what lies between them.
            std::size_t i0 = 0;
            std::size_t j0 = 0;
            const auto pairGap = [&](std::size_t i1, std::size_t j1) {
                for (std::size_t i = i0, j = j0; i < i1 && j < j1;) {
                    if (pairable(oldChildren[a[i]], newChildren[b[j]])) {
                        oldPartner[a[i]] = b[j];
                        newPartner[b[j]] = a[i];
                        ++i;
                        ++j;
                    } else if (oldChildren[a[i]].kind == Kind::Comment) {
                        ++i;
                    } else {
                        ++j;
                    }
                }
            };
            for (const auto& [i, j] : matches) {
                pairGap(i, j);
                oldPartner[a[i]] = b[j];
                newPartner[b[j]] = a[i];
                exact[a[i]] = true;
                i0 = i + 1;
                j0 = j + 1;
            }
            pairGap(a.size(), b.size());
        }

        // --- the merge ----------------------------------------------------------------------

        /// Puts the changes a canonical text makes into a text, keeping the rest of its layout.
        class Merger {
        public:
            Merger(std::string_view base, std::string_view canonical, Syntax syntax, bool baseOrder)
                : _base(base), _canonical(canonical), _syntax(syntax), _baseOrder(baseOrder) {
                _newline = base.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
                _unit = indentUnit(base);
                _canonicalUnit = indentUnit(canonical);
            }

            std::string run(const SpanNode& oldRoot, const SpanNode& newRoot) {
                mergeChildren(oldRoot, newRoot);
                return std::move(_out);
            }

        private:
            /// The indentation of the first indented line: one level, in a typical
            /// file.
            static std::string indentUnit(std::string_view text) {
                for (std::size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) {
                    const std::size_t start = at + 1;
                    const std::size_t end = text.find_first_not_of(" \t", start);
                    if (end != std::string_view::npos && end > start && text[end] != '\n' && text[end] != '\r') {
                        return std::string(text.substr(start, end - start));
                    }
                }
                return "  ";
            }

            static std::string_view lineIndent(std::string_view text, std::size_t at) {
                const std::size_t line = text.rfind('\n', at == 0 ? 0 : at - 1);
                const std::size_t start = line == std::string_view::npos || at == 0 ? 0 : line + 1;
                const std::size_t end = text.find_first_not_of(" \t", start);
                return text.substr(start, std::min(end, text.size()) - start);
            }

            /// The indentation of the line being written.
            [[nodiscard]] std::string currentIndent() const { return std::string(lineIndent(_out, _out.size())); }

            void copyBase(std::size_t from, std::size_t to) { _out.append(_base.substr(from, to - from)); }

            /// A canonical node, re-indented from where it lies in the canonical text
            /// to where it is written, with the file's newline convention.
            void copyCanonical(const SpanNode& node) {
                const std::string_view slice = _canonical.substr(node.begin, node.end - node.begin);
                const std::string_view fromIndent = lineIndent(_canonical, node.begin);
                const std::string toIndent = currentIndent();
                std::size_t start = 0;
                while (true) {
                    const std::size_t lineEnd = slice.find('\n', start);
                    _out.append(slice.substr(start, lineEnd == std::string_view::npos ? std::string_view::npos : lineEnd - start));
                    if (lineEnd == std::string_view::npos) {
                        return;
                    }
                    _out += _newline;
                    start = lineEnd + 1;
                    const std::size_t textAt = std::min(slice.find_first_not_of(" \t", start), slice.size());
                    std::string_view indent = slice.substr(start, textAt - start);
                    if (indent.starts_with(fromIndent)) {
                        indent.remove_prefix(fromIndent.size());
                    }
                    _out += toIndent;
                    // Canonical levels become the file's levels.
                    std::size_t levels = 0;
                    while (!_canonicalUnit.empty() && indent.starts_with(_canonicalUnit)) {
                        indent.remove_prefix(_canonicalUnit.size());
                        ++levels;
                    }
                    for (std::size_t k = 0; k < levels; ++k) {
                        _out += _unit;
                    }
                    _out.append(indent);
                    start = textAt;
                }
            }

            /// The gap before old child `i` of `node`, without its JSON comma.
            [[nodiscard]] std::string gapBefore(const SpanNode& node, std::size_t i) const {
                const std::size_t from = i == 0 ? node.openEnd : node.children[i - 1].end;
                std::string gap(_base.substr(from, node.children[i].begin - from));
                if (_syntax == Syntax::Json && i > 0) {
                    const std::size_t comma = node.commas[i - 1] - from;
                    if (comma < gap.size()) {
                        gap.erase(comma, 1);
                    }
                }
                return gap;
            }

            void merge(const SpanNode& oldNode, const SpanNode& newNode, bool exact) {
                if (exact) {
                    copyBase(oldNode.begin, oldNode.end);
                    return;
                }
                if (oldNode.kind != Kind::Container || newNode.kind != Kind::Container || oldNode.key != newNode.key || !mergeable(oldNode) ||
                    !mergeable(newNode) || oldNode.children.empty() || newNode.children.empty()) {
                    copyCanonical(newNode);
                    return;
                }
                copyBase(oldNode.begin, oldNode.openEnd);
                mergeChildren(oldNode, newNode);
                copyBase(oldNode.closeBegin, oldNode.end);
            }

            /// A child of the old container, of the new one, or of both.
            struct Slot {
                std::size_t oldIndex = npos;
                std::size_t newIndex = npos;
            };

            /// The children of a pair of containers, and the old text between them,
            /// up to the old closing part.
            void mergeChildren(const SpanNode& oldNode, const SpanNode& newNode) {
                const auto& oldChildren = oldNode.children;
                const auto& newChildren = newNode.children;
                std::vector<std::size_t> oldPartner(oldChildren.size(), npos);
                std::vector<std::size_t> newPartner(newChildren.size(), npos);
                std::vector<bool> exact(oldChildren.size(), false);
                {
                    std::unordered_map<std::string, std::pair<std::vector<std::size_t>, std::vector<std::size_t>>> groups;
                    std::vector<std::string> order;
                    for (std::size_t i = 0; i < oldChildren.size(); ++i) {
                        auto [it, inserted] = groups.try_emplace(oldChildren[i].group);
                        if (inserted) {
                            order.push_back(oldChildren[i].group);
                        }
                        it->second.first.push_back(i);
                    }
                    for (std::size_t j = 0; j < newChildren.size(); ++j) {
                        auto [it, inserted] = groups.try_emplace(newChildren[j].group);
                        if (inserted) {
                            order.push_back(newChildren[j].group);
                        }
                        it->second.second.push_back(j);
                    }
                    for (const auto& group : order) {
                        const auto& [a, b] = groups[group];
                        alignGroup(oldChildren, newChildren, a, b, oldPartner, newPartner, exact);
                    }
                }

                // The output order.
                std::vector<Slot> slots;
                if (_baseOrder) {
                    for (std::size_t i = 0; i < oldChildren.size(); ++i) {
                        if (oldPartner[i] != npos) {
                            slots.push_back(Slot{i, oldPartner[i]});
                        }
                    }
                    std::vector<std::size_t> slotOf(newChildren.size(), npos);
                    const auto renumber = [&] {
                        std::ranges::fill(slotOf, npos);
                        for (std::size_t s = 0; s < slots.size(); ++s) {
                            slotOf[slots[s].newIndex] = s;
                        }
                    };
                    renumber();
                    for (std::size_t j = 0; j < newChildren.size(); ++j) {
                        if (newPartner[j] != npos) {
                            continue;
                        }
                        // Beside the nearest placed sibling of the same group, else of
                        // any group: after a preceding one, before a following one.
                        // A comment belongs with its neighbours, not with other
                        // comments: before the sibling it precedes, else after the
                        // one it follows.
                        const auto find = [&](bool sameGroup, bool before) -> std::size_t {
                            if (before) {
                                for (std::size_t k = j; k-- > 0;) {
                                    if (slotOf[k] != npos && (!sameGroup || newChildren[k].group == newChildren[j].group)) {
                                        return slotOf[k] + 1;
                                    }
                                }
                            } else {
                                for (std::size_t k = j + 1; k < newChildren.size(); ++k) {
                                    if (slotOf[k] != npos && (!sameGroup || newChildren[k].group == newChildren[j].group)) {
                                        return slotOf[k];
                                    }
                                }
                            }
                            return npos;
                        };
                        using Search = std::pair<bool, bool>;  // same group, look before
                        static constexpr std::array<Search, 4> itemOrder{{{true, true}, {true, false}, {false, true}, {false, false}}};
                        static constexpr std::array<Search, 2> commentOrder{{{false, false}, {false, true}}};
                        std::size_t at = npos;
                        for (const auto& [same, before] :
                             newChildren[j].kind == Kind::Comment ? std::span<const Search>(commentOrder) : std::span<const Search>(itemOrder)) {
                            if (at == npos) {
                                at = find(same, before);
                            }
                        }
                        if (at == npos) {
                            at = slots.size();
                        }
                        slots.insert(slots.begin() + static_cast<std::ptrdiff_t>(at), Slot{npos, j});
                        renumber();
                    }
                } else {
                    for (std::size_t j = 0; j < newChildren.size(); ++j) {
                        slots.push_back(Slot{newPartner[j], j});
                    }
                }

                // A new child is laid out like the nearest written old sibling of the
                // same kind, if any: the slots of old children, by group.
                std::unordered_map<std::string_view, std::vector<std::size_t>> oldSlots;
                for (std::size_t s = 0; s < slots.size(); ++s) {
                    if (slots[s].oldIndex != npos) {
                        oldSlots[oldChildren[slots[s].oldIndex].group].push_back(s);
                    }
                }
                const auto layoutTemplate = [&](std::size_t s) -> const SpanNode* {
                    const SpanNode& node = newChildren[slots[s].newIndex];
                    const auto found = oldSlots.find(node.group);
                    if (node.kind != Kind::Container || found == oldSlots.end()) {
                        return nullptr;
                    }
                    // The nearest one before and after it: the one sharing more
                    // children with it, else the nearer, else the one before.
                    const auto& candidates = found->second;
                    const auto after = std::ranges::lower_bound(candidates, s);
                    const auto distance = [&](std::size_t k) {
                        return k > s ? k - s : s - k;
                    };
                    const auto shared = [&](std::size_t k) {
                        const SpanNode& sibling = oldChildren[slots[k].oldIndex];
                        std::unordered_multiset<std::uint64_t> hashes;
                        for (const auto& child : sibling.children) {
                            hashes.insert(child.hash);
                        }
                        std::size_t count = 0;
                        for (const auto& child : node.children) {
                            if (const auto it = hashes.find(child.hash); it != hashes.end()) {
                                hashes.erase(it);
                                ++count;
                            }
                        }
                        return count;
                    };
                    auto chosen = after == candidates.end() ? std::prev(after) : after;
                    if (after != candidates.begin() && after != candidates.end()) {
                        const std::size_t beforeShared = shared(*std::prev(after));
                        const std::size_t afterShared = shared(*after);
                        if (beforeShared > afterShared || (beforeShared == afterShared && distance(*std::prev(after)) <= distance(*after))) {
                            chosen = std::prev(after);
                        }
                    }
                    const SpanNode& sibling = oldChildren[slots[*chosen].oldIndex];
                    return sibling.kind == Kind::Container && sibling.key == node.key ? &sibling : nullptr;
                };

                // The text.
                const bool hasOld = !oldChildren.empty();
                const std::string typical = typicalGap(oldNode);
                for (std::size_t s = 0; s < slots.size(); ++s) {
                    const Slot& slot = slots[s];
                    std::string gap;
                    if (s == 0) {
                        gap = hasOld ? gapBefore(oldNode, 0) : typical;
                    } else if (slot.oldIndex != npos && slot.oldIndex > 0) {
                        gap = gapBefore(oldNode, slot.oldIndex);
                    } else {
                        gap = neighbourGap(oldNode, slots, s, typical);
                    }
                    if (s > 0 && _syntax == Syntax::Json) {
                        _out += ',';
                    }
                    const SpanNode& written = slot.newIndex != npos ? newChildren[slot.newIndex] : oldChildren[slot.oldIndex];
                    // A comment owns the rest of its line.
                    const bool afterComment = s > 0 && slotKind(oldChildren, newChildren, slots[s - 1]) == Kind::Comment;
                    if ((written.kind == Kind::Comment || afterComment) && gap.find('\n') == std::string::npos && !_out.empty()) {
                        gap = _newline + currentIndent();
                    }
                    _out += gap;
                    if (slot.oldIndex != npos && slot.newIndex != npos) {
                        merge(oldChildren[slot.oldIndex], newChildren[slot.newIndex], exact[slot.oldIndex]);
                    } else if (const SpanNode* sibling = layoutTemplate(s)) {
                        // Merged into the sibling's layout: its content is replaced,
                        // its line structure kept.
                        merge(*sibling, newChildren[slot.newIndex], false);
                    } else {
                        copyCanonical(newChildren[slot.newIndex]);
                    }
                }
                // The closing gap: after the last old child, or the inside of an
                // empty old container.
                std::size_t from = hasOld ? oldChildren.back().end : oldNode.openEnd;
                std::string closing(_base.substr(from, oldNode.closeBegin - from));
                if (!slots.empty() && slotKind(oldChildren, newChildren, slots.back()) == Kind::Comment && closing.find('\n') == std::string::npos) {
                    closing = _newline + closing;
                }
                _out += closing;
            }

            static Kind slotKind(const std::vector<SpanNode>& oldChildren, const std::vector<SpanNode>& newChildren, const Slot& slot) {
                return slot.newIndex != npos ? newChildren[slot.newIndex].kind : oldChildren[slot.oldIndex].kind;
            }

            /// For a new child: the gap of the old child it is placed before, else
            /// of the one it follows, else the container's typical gap.
            [[nodiscard]] std::string neighbourGap(const SpanNode& oldNode, const std::vector<Slot>& slots, std::size_t s, const std::string& typical) const {
                for (std::size_t k = s + 1; k < slots.size(); ++k) {
                    if (slots[k].oldIndex != npos && slots[k].oldIndex > 0) {
                        return gapBefore(oldNode, slots[k].oldIndex);
                    }
                    if (slots[k].oldIndex != npos) {
                        break;
                    }
                }
                for (std::size_t k = s; k-- > 0;) {
                    if (slots[k].oldIndex != npos && slots[k].oldIndex > 0) {
                        return gapBefore(oldNode, slots[k].oldIndex);
                    }
                }
                return typical;
            }

            /// The gap between siblings in this container: the first one between
            /// old children, else (for one child) the gap before it when that starts
            /// a new line, else a space.
            [[nodiscard]] std::string typicalGap(const SpanNode& node) const {
                if (node.children.size() > 1) {
                    return gapBefore(node, 1);
                }
                if (!node.children.empty()) {
                    std::string gap = gapBefore(node, 0);
                    if (gap.find('\n') != std::string::npos) {
                        return gap;
                    }
                }
                return " ";
            }

            std::string_view _base;
            std::string_view _canonical;
            Syntax _syntax;
            bool _baseOrder;
            std::string _newline;
            std::string _unit;
            std::string _canonicalUnit;
            std::string _out;
        };

    }  // namespace

    std::optional<SpanNode> parseSpans(std::string_view text, const LayoutSyntax& syntax) {
        std::optional<SpanNode> root;
        switch (syntax.syntax) {
            case Syntax::Sexpr:
                root = sexprSpans(text, syntax.sexprOptions, syntax.splitBars);
                break;
            case Syntax::Json:
                root = JsonSpans(text, syntax.jsonComments).run();
                break;
            case Syntax::LibraryTable:
                root = libraryTableSpans(text);
                break;
        }
        if (root) {
            computeHashes(*root);
        }
        return root;
    }

    std::optional<std::string> merge(std::string_view base, std::string_view canonical, const LayoutSyntax& syntax, bool baseOrder) {
        // The output has no byte-order mark, as every writer's output.
        if (base.starts_with(bom)) {
            base.remove_prefix(bom.size());
        }
        const auto oldRoot = parseSpans(base, syntax);
        const auto newRoot = parseSpans(canonical, syntax);
        if (!oldRoot || !newRoot) {
            return std::nullopt;
        }
        return Merger(base, canonical, syntax.syntax, baseOrder).run(*oldRoot, *newRoot);
    }

}  // namespace qicad::detail::layout
