// Internal: version-control-friendly writing (see layout.hpp): the JSON span
// parser, structural hashing and comparison, and the layout merge.
#include "detail/layout.hpp"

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

#include "detail/reader.hpp"

namespace kicad::detail::layout {
    namespace {

        constexpr std::string_view bom = "\xEF\xBB\xBF";

        // --- JSON span parser -------------------------------------------------------------

        /// A JSON reader that keeps positions.  Members of an object are containers
        /// (opening part `"key": `, one child: the value); a document is a container
        /// holding the root value.
        class JsonSpans {
        public:
            JsonSpans(std::string_view text, bool comments) : text_(text), comments_(comments) {}

            std::optional<SpanNode> run() {
                SpanNode root;
                root.kind = Kind::Container;
                root.key = "#document";
                if (!skip_space()) {
                    return std::nullopt;
                }
                auto value = parse_value(0);
                if (!value || !skip_space() || pos_ != text_.size()) {
                    return std::nullopt;
                }
                root.children.push_back(std::move(*value));
                root.end = root.close_begin = text_.size();
                return root;
            }

        private:
            static constexpr int max_depth = 512;

            /// Skips whitespace and, when allowed, comments.  False on a bad comment.
            bool skip_space() {
                while (pos_ < text_.size()) {
                    const char c = text_[pos_];
                    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                        ++pos_;
                    } else if (comments_ && c == '/' && pos_ + 1 < text_.size() && text_[pos_ + 1] == '/') {
                        while (pos_ < text_.size() && text_[pos_] != '\n') {
                            ++pos_;
                        }
                    } else if (comments_ && c == '/' && pos_ + 1 < text_.size() && text_[pos_ + 1] == '*') {
                        const auto close = text_.find("*/", pos_ + 2);
                        if (close == std::string_view::npos) {
                            return false;
                        }
                        pos_ = close + 2;
                    } else {
                        break;
                    }
                }
                return true;
            }

            std::optional<SpanNode> parse_value(int depth) {
                if (pos_ >= text_.size() || depth > max_depth) {
                    return std::nullopt;
                }
                const char c = text_[pos_];
                if (c == '{' || c == '[') {
                    return parse_container(depth, c == '{');
                }
                SpanNode node;
                node.begin = pos_;
                node.group = "#value";
                if (c == '"') {
                    auto text = parse_string();
                    if (!text) {
                        return std::nullopt;
                    }
                    node.key = "s" + *text;
                } else if (c == '-' || (c >= '0' && c <= '9')) {
                    if (!parse_number(node)) {
                        return std::nullopt;
                    }
                } else {
                    for (const std::string_view literal : {"true", "false", "null"}) {
                        if (text_.substr(pos_).starts_with(literal)) {
                            node.key = "l" + std::string(literal);
                            pos_ += literal.size();
                            break;
                        }
                    }
                    if (node.key.empty()) {
                        return std::nullopt;
                    }
                }
                node.end = pos_;
                return node;
            }

            std::optional<SpanNode> parse_container(int depth, bool object) {
                SpanNode node;
                node.kind = Kind::Container;
                node.begin = pos_;
                node.open_end = ++pos_;
                node.key = object ? "{" : "[";
                node.group = "#value";
                const char close = object ? '}' : ']';
                if (!skip_space()) {
                    return std::nullopt;
                }
                if (pos_ < text_.size() && text_[pos_] == close) {
                    node.close_begin = pos_;
                    node.end = ++pos_;
                    return node;
                }
                while (true) {
                    auto child = object ? parse_member(depth + 1) : parse_value(depth + 1);
                    if (!child || !skip_space() || pos_ >= text_.size()) {
                        return std::nullopt;
                    }
                    node.children.push_back(std::move(*child));
                    if (text_[pos_] == close) {
                        node.close_begin = pos_;
                        node.end = ++pos_;
                        return node;
                    }
                    if (text_[pos_] != ',') {
                        return std::nullopt;
                    }
                    node.commas.push_back(pos_++);
                    if (!skip_space()) {
                        return std::nullopt;
                    }
                }
            }

            std::optional<SpanNode> parse_member(int depth) {
                if (pos_ >= text_.size() || text_[pos_] != '"') {
                    return std::nullopt;
                }
                SpanNode member;
                member.kind = Kind::Container;
                member.begin = pos_;
                auto name = parse_string();
                if (!name || !skip_space() || pos_ >= text_.size() || text_[pos_] != ':') {
                    return std::nullopt;
                }
                ++pos_;
                if (!skip_space()) {
                    return std::nullopt;
                }
                member.open_end = pos_;
                member.key = "m" + *name;
                member.group = member.key;
                auto value = parse_value(depth);
                if (!value) {
                    return std::nullopt;
                }
                member.end = member.close_begin = value->end;
                member.children.push_back(std::move(*value));
                return member;
            }

            /// The decoded string at pos_ (the opening quote).
            std::optional<std::string> parse_string() {
                std::string out;
                ++pos_;
                while (pos_ < text_.size()) {
                    const char c = text_[pos_++];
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
                    if (pos_ >= text_.size()) {
                        return std::nullopt;
                    }
                    const char e = text_[pos_++];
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
                                if (pos_ + 1 >= text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                                    return std::nullopt;
                                }
                                pos_ += 2;
                                auto low = hex4();
                                if (!low || *low < 0xDC00 || *low > 0xDFFF) {
                                    return std::nullopt;
                                }
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (*low - 0xDC00);
                            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                                return std::nullopt;
                            }
                            append_utf8(out, cp);
                            break;
                        }
                        default:
                            return std::nullopt;
                    }
                }
                return std::nullopt;
            }

            std::optional<char32_t> hex4() {
                if (text_.size() - pos_ < 4) {
                    return std::nullopt;
                }
                std::uint32_t value = 0;
                const auto [ptr, ec] = std::from_chars(text_.data() + pos_, text_.data() + pos_ + 4, value, 16);
                if (ec != std::errc{} || ptr != text_.data() + pos_ + 4) {
                    return std::nullopt;
                }
                pos_ += 4;
                return static_cast<char32_t>(value);
            }

            static void append_utf8(std::string& out, char32_t cp) {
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
            bool parse_number(SpanNode& node) {
                const std::size_t start = pos_;
                if (text_[pos_] == '-') {
                    ++pos_;
                }
                const auto digits = [&] {
                    const std::size_t from = pos_;
                    while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                        ++pos_;
                    }
                    return pos_ - from;
                };
                if (digits() == 0) {
                    return false;
                }
                bool real = false;
                if (pos_ < text_.size() && text_[pos_] == '.') {
                    ++pos_;
                    real = true;
                    if (digits() == 0) {
                        return false;
                    }
                }
                if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
                    ++pos_;
                    real = true;
                    if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                        ++pos_;
                    }
                    if (digits() == 0) {
                        return false;
                    }
                }
                const std::string_view spelling = text_.substr(start, pos_ - start);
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

            std::string_view text_;
            bool comments_;
            std::size_t pos_ = 0;
        };

        // --- hashing and comparison -------------------------------------------------------

        std::uint64_t mix(std::uint64_t seed, std::uint64_t value) {
            return seed ^ (value + 0x9E3779B97F4A7C15ULL + (seed << 6) + (seed >> 2));
        }

        void compute_hashes(SpanNode& node) {
            std::uint64_t hash = std::hash<int>{}(static_cast<int>(node.kind));
            if (node.number) {
                const double value = *node.number == 0.0 ? 0.0 : *node.number;  // -0 is 0
                hash = mix(hash, std::hash<double>{}(value));
            } else {
                hash = mix(hash, std::hash<std::string>{}(node.key));
            }
            for (auto& child : node.children) {
                compute_hashes(child);
                hash = mix(hash, child.hash);
            }
            node.hash = hash;
        }

        bool same_scalar(const SpanNode& a, const SpanNode& b) {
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
                return same_scalar(a, b);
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
            return std::ranges::all_of(node.children, [&](const SpanNode& c) { return c.begin >= node.open_end; });
        }

        // --- alignment ----------------------------------------------------------------------

        constexpr std::size_t npos = static_cast<std::size_t>(-1);

        /// Order-preserving matches between `a` and `b` (indices into `old_children`
        /// and `new_children`): equal nodes are matched, then unmatched pairable
        /// nodes between consecutive matches are paired in order.
        void align_group(const std::vector<SpanNode>& old_children, const std::vector<SpanNode>& new_children, const std::vector<std::size_t>& a,
                         const std::vector<std::size_t>& b, std::vector<std::size_t>& old_partner, std::vector<std::size_t>& new_partner,
                         std::vector<bool>& exact) {
            const auto eq = [&](std::size_t i, std::size_t j) {
                return equal(old_children[a[i]], new_children[b[j]]);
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
            const std::size_t a_end = a.size() - suffix;
            const std::size_t b_end = b.size() - suffix;
            const std::size_t m = a_end - prefix;
            const std::size_t n = b_end - prefix;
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
                    std::unordered_multimap<std::uint64_t, std::size_t> by_hash;
                    for (std::size_t i = prefix; i < a_end; ++i) {
                        by_hash.emplace(old_children[a[i]].hash, i);
                    }
                    std::size_t last = prefix;
                    for (std::size_t j = prefix; j < b_end; ++j) {
                        std::size_t best = npos;
                        const auto [first, end] = by_hash.equal_range(new_children[b[j]].hash);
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
                matches.emplace_back(a_end + k, b_end + k);
            }
            std::ranges::sort(matches);
            // Record the matches, and pair what lies between them.
            std::size_t i0 = 0;
            std::size_t j0 = 0;
            const auto pair_gap = [&](std::size_t i1, std::size_t j1) {
                for (std::size_t i = i0, j = j0; i < i1 && j < j1;) {
                    if (pairable(old_children[a[i]], new_children[b[j]])) {
                        old_partner[a[i]] = b[j];
                        new_partner[b[j]] = a[i];
                        ++i;
                        ++j;
                    } else if (old_children[a[i]].kind == Kind::Comment) {
                        ++i;
                    } else {
                        ++j;
                    }
                }
            };
            for (const auto& [i, j] : matches) {
                pair_gap(i, j);
                old_partner[a[i]] = b[j];
                new_partner[b[j]] = a[i];
                exact[a[i]] = true;
                i0 = i + 1;
                j0 = j + 1;
            }
            pair_gap(a.size(), b.size());
        }

        // --- the merge ----------------------------------------------------------------------

        class Merger {
        public:
            Merger(std::string_view base, std::string_view canonical, Syntax syntax, bool base_order)
                : base_(base), canonical_(canonical), syntax_(syntax), base_order_(base_order) {
                newline_ = base.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
                unit_ = indent_unit(base);
                canonical_unit_ = indent_unit(canonical);
            }

            std::string run(const SpanNode& old_root, const SpanNode& new_root) {
                merge_children(old_root, new_root);
                return std::move(out_);
            }

        private:
            /// The indentation of the first indented line: one level, in a typical
            /// file.
            static std::string indent_unit(std::string_view text) {
                for (std::size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) {
                    const std::size_t start = at + 1;
                    const std::size_t end = text.find_first_not_of(" \t", start);
                    if (end != std::string_view::npos && end > start && text[end] != '\n' && text[end] != '\r') {
                        return std::string(text.substr(start, end - start));
                    }
                }
                return "  ";
            }

            static std::string_view line_indent(std::string_view text, std::size_t at) {
                const std::size_t line = text.rfind('\n', at == 0 ? 0 : at - 1);
                const std::size_t start = line == std::string_view::npos || at == 0 ? 0 : line + 1;
                const std::size_t end = text.find_first_not_of(" \t", start);
                return text.substr(start, std::min(end, text.size()) - start);
            }

            /// The indentation of the line being written.
            [[nodiscard]] std::string current_indent() const { return std::string(line_indent(out_, out_.size())); }

            void copy_base(std::size_t from, std::size_t to) { out_.append(base_.substr(from, to - from)); }

            /// A canonical node, re-indented from where it lies in the canonical text
            /// to where it is written, with the file's newline convention.
            void copy_canonical(const SpanNode& node) {
                const std::string_view slice = canonical_.substr(node.begin, node.end - node.begin);
                const std::string_view from_indent = line_indent(canonical_, node.begin);
                const std::string to_indent = current_indent();
                std::size_t start = 0;
                while (true) {
                    const std::size_t line_end = slice.find('\n', start);
                    out_.append(slice.substr(start, line_end == std::string_view::npos ? std::string_view::npos : line_end - start));
                    if (line_end == std::string_view::npos) {
                        return;
                    }
                    out_ += newline_;
                    start = line_end + 1;
                    const std::size_t text_at = std::min(slice.find_first_not_of(" \t", start), slice.size());
                    std::string_view indent = slice.substr(start, text_at - start);
                    if (indent.starts_with(from_indent)) {
                        indent.remove_prefix(from_indent.size());
                    }
                    out_ += to_indent;
                    // Canonical levels become the file's levels.
                    std::size_t levels = 0;
                    while (!canonical_unit_.empty() && indent.starts_with(canonical_unit_)) {
                        indent.remove_prefix(canonical_unit_.size());
                        ++levels;
                    }
                    for (std::size_t k = 0; k < levels; ++k) {
                        out_ += unit_;
                    }
                    out_.append(indent);
                    start = text_at;
                }
            }

            /// The gap before old child `i` of `node`, without its JSON comma.
            [[nodiscard]] std::string gap_before(const SpanNode& node, std::size_t i) const {
                const std::size_t from = i == 0 ? node.open_end : node.children[i - 1].end;
                std::string gap(base_.substr(from, node.children[i].begin - from));
                if (syntax_ == Syntax::Json && i > 0) {
                    const std::size_t comma = node.commas[i - 1] - from;
                    if (comma < gap.size()) {
                        gap.erase(comma, 1);
                    }
                }
                return gap;
            }

            void merge(const SpanNode& old_node, const SpanNode& new_node, bool exact) {
                if (exact) {
                    copy_base(old_node.begin, old_node.end);
                    return;
                }
                if (old_node.kind != Kind::Container || new_node.kind != Kind::Container || old_node.key != new_node.key || !mergeable(old_node) ||
                    !mergeable(new_node) || old_node.children.empty() || new_node.children.empty()) {
                    copy_canonical(new_node);
                    return;
                }
                copy_base(old_node.begin, old_node.open_end);
                merge_children(old_node, new_node);
                copy_base(old_node.close_begin, old_node.end);
            }

            struct Slot {
                std::size_t old_index = npos;
                std::size_t new_index = npos;
            };

            /// The children of a pair of containers, and the old text between them,
            /// up to the old closing part.
            void merge_children(const SpanNode& old_node, const SpanNode& new_node) {
                const auto& old_children = old_node.children;
                const auto& new_children = new_node.children;
                std::vector<std::size_t> old_partner(old_children.size(), npos);
                std::vector<std::size_t> new_partner(new_children.size(), npos);
                std::vector<bool> exact(old_children.size(), false);
                {
                    std::unordered_map<std::string, std::pair<std::vector<std::size_t>, std::vector<std::size_t>>> groups;
                    std::vector<std::string> order;
                    for (std::size_t i = 0; i < old_children.size(); ++i) {
                        auto [it, inserted] = groups.try_emplace(old_children[i].group);
                        if (inserted) {
                            order.push_back(old_children[i].group);
                        }
                        it->second.first.push_back(i);
                    }
                    for (std::size_t j = 0; j < new_children.size(); ++j) {
                        auto [it, inserted] = groups.try_emplace(new_children[j].group);
                        if (inserted) {
                            order.push_back(new_children[j].group);
                        }
                        it->second.second.push_back(j);
                    }
                    for (const auto& group : order) {
                        const auto& [a, b] = groups[group];
                        align_group(old_children, new_children, a, b, old_partner, new_partner, exact);
                    }
                }

                // The output order.
                std::vector<Slot> slots;
                if (base_order_) {
                    for (std::size_t i = 0; i < old_children.size(); ++i) {
                        if (old_partner[i] != npos) {
                            slots.push_back(Slot{i, old_partner[i]});
                        }
                    }
                    std::vector<std::size_t> slot_of(new_children.size(), npos);
                    const auto renumber = [&] {
                        std::ranges::fill(slot_of, npos);
                        for (std::size_t s = 0; s < slots.size(); ++s) {
                            slot_of[slots[s].new_index] = s;
                        }
                    };
                    renumber();
                    for (std::size_t j = 0; j < new_children.size(); ++j) {
                        if (new_partner[j] != npos) {
                            continue;
                        }
                        // Beside the nearest placed sibling of the same group, else of
                        // any group: after a preceding one, before a following one.
                        // A comment belongs with its neighbours, not with other
                        // comments: before the sibling it precedes, else after the
                        // one it follows.
                        const auto find = [&](bool same_group, bool before) -> std::size_t {
                            if (before) {
                                for (std::size_t k = j; k-- > 0;) {
                                    if (slot_of[k] != npos && (!same_group || new_children[k].group == new_children[j].group)) {
                                        return slot_of[k] + 1;
                                    }
                                }
                            } else {
                                for (std::size_t k = j + 1; k < new_children.size(); ++k) {
                                    if (slot_of[k] != npos && (!same_group || new_children[k].group == new_children[j].group)) {
                                        return slot_of[k];
                                    }
                                }
                            }
                            return npos;
                        };
                        using Search = std::pair<bool, bool>;  // same group, look before
                        static constexpr std::array<Search, 4> item_order{{{true, true}, {true, false}, {false, true}, {false, false}}};
                        static constexpr std::array<Search, 2> comment_order{{{false, false}, {false, true}}};
                        std::size_t at = npos;
                        for (const auto& [same, before] :
                             new_children[j].kind == Kind::Comment ? std::span<const Search>(comment_order) : std::span<const Search>(item_order)) {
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
                    for (std::size_t j = 0; j < new_children.size(); ++j) {
                        slots.push_back(Slot{new_partner[j], j});
                    }
                }

                // A new child is laid out like the nearest written old sibling of the
                // same kind, if any: the slots of old children, by group.
                std::unordered_map<std::string_view, std::vector<std::size_t>> old_slots;
                for (std::size_t s = 0; s < slots.size(); ++s) {
                    if (slots[s].old_index != npos) {
                        old_slots[old_children[slots[s].old_index].group].push_back(s);
                    }
                }
                const auto layout_template = [&](std::size_t s) -> const SpanNode* {
                    const SpanNode& node = new_children[slots[s].new_index];
                    const auto found = old_slots.find(node.group);
                    if (node.kind != Kind::Container || found == old_slots.end()) {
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
                        const SpanNode& sibling = old_children[slots[k].old_index];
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
                        const std::size_t before_shared = shared(*std::prev(after));
                        const std::size_t after_shared = shared(*after);
                        if (before_shared > after_shared || (before_shared == after_shared && distance(*std::prev(after)) <= distance(*after))) {
                            chosen = std::prev(after);
                        }
                    }
                    const SpanNode& sibling = old_children[slots[*chosen].old_index];
                    return sibling.kind == Kind::Container && sibling.key == node.key ? &sibling : nullptr;
                };

                // The text.
                const bool has_old = !old_children.empty();
                const std::string typical = typical_gap(old_node);
                for (std::size_t s = 0; s < slots.size(); ++s) {
                    const Slot& slot = slots[s];
                    std::string gap;
                    if (s == 0) {
                        gap = has_old ? gap_before(old_node, 0) : typical;
                    } else if (slot.old_index != npos && slot.old_index > 0) {
                        gap = gap_before(old_node, slot.old_index);
                    } else {
                        gap = neighbour_gap(old_node, slots, s, typical);
                    }
                    if (s > 0 && syntax_ == Syntax::Json) {
                        out_ += ',';
                    }
                    const SpanNode& written = slot.new_index != npos ? new_children[slot.new_index] : old_children[slot.old_index];
                    // A comment owns the rest of its line.
                    const bool after_comment = s > 0 && slot_kind(old_children, new_children, slots[s - 1]) == Kind::Comment;
                    if ((written.kind == Kind::Comment || after_comment) && gap.find('\n') == std::string::npos && !out_.empty()) {
                        gap = newline_ + current_indent();
                    }
                    out_ += gap;
                    if (slot.old_index != npos && slot.new_index != npos) {
                        merge(old_children[slot.old_index], new_children[slot.new_index], exact[slot.old_index]);
                    } else if (const SpanNode* sibling = layout_template(s)) {
                        // Merged into the sibling's layout: its content is replaced,
                        // its line structure kept.
                        merge(*sibling, new_children[slot.new_index], false);
                    } else {
                        copy_canonical(new_children[slot.new_index]);
                    }
                }
                // The closing gap: after the last old child, or the inside of an
                // empty old container.
                std::size_t from = has_old ? old_children.back().end : old_node.open_end;
                std::string closing(base_.substr(from, old_node.close_begin - from));
                if (!slots.empty() && slot_kind(old_children, new_children, slots.back()) == Kind::Comment && closing.find('\n') == std::string::npos) {
                    closing = newline_ + closing;
                }
                out_ += closing;
            }

            static Kind slot_kind(const std::vector<SpanNode>& old_children, const std::vector<SpanNode>& new_children, const Slot& slot) {
                return slot.new_index != npos ? new_children[slot.new_index].kind : old_children[slot.old_index].kind;
            }

            /// For a new child: the gap of the old child it is placed before, else
            /// of the one it follows, else the container's typical gap.
            [[nodiscard]] std::string neighbour_gap(const SpanNode& old_node, const std::vector<Slot>& slots, std::size_t s, const std::string& typical) const {
                for (std::size_t k = s + 1; k < slots.size(); ++k) {
                    if (slots[k].old_index != npos && slots[k].old_index > 0) {
                        return gap_before(old_node, slots[k].old_index);
                    }
                    if (slots[k].old_index != npos) {
                        break;
                    }
                }
                for (std::size_t k = s; k-- > 0;) {
                    if (slots[k].old_index != npos && slots[k].old_index > 0) {
                        return gap_before(old_node, slots[k].old_index);
                    }
                }
                return typical;
            }

            /// The gap between siblings in this container: the first one between
            /// old children, else (for one child) the gap before it when that starts
            /// a new line, else a space.
            [[nodiscard]] std::string typical_gap(const SpanNode& node) const {
                if (node.children.size() > 1) {
                    return gap_before(node, 1);
                }
                if (!node.children.empty()) {
                    std::string gap = gap_before(node, 0);
                    if (gap.find('\n') != std::string::npos) {
                        return gap;
                    }
                }
                return " ";
            }

            std::string_view base_;
            std::string_view canonical_;
            Syntax syntax_;
            bool base_order_;
            std::string newline_;
            std::string unit_;
            std::string canonical_unit_;
            std::string out_;
        };

    }  // namespace

    std::optional<SpanNode> parse_spans(std::string_view text, const LayoutSyntax& syntax) {
        std::optional<SpanNode> root;
        switch (syntax.syntax) {
            case Syntax::Sexpr:
                root = sexpr_spans(text, syntax.sexpr_options, syntax.split_bars);
                break;
            case Syntax::Json:
                root = JsonSpans(text, syntax.json_comments).run();
                break;
            case Syntax::LibraryTable:
                root = library_table_spans(text);
                break;
        }
        if (root) {
            compute_hashes(*root);
        }
        return root;
    }

    std::optional<std::string> merge(std::string_view base, std::string_view canonical, const LayoutSyntax& syntax, bool base_order) {
        // The output has no byte-order mark, as every writer's output.
        if (base.starts_with(bom)) {
            base.remove_prefix(bom.size());
        }
        const auto old_root = parse_spans(base, syntax);
        const auto new_root = parse_spans(canonical, syntax);
        if (!old_root || !new_root) {
            return std::nullopt;
        }
        return Merger(base, canonical, syntax.syntax, base_order).run(*old_root, *new_root);
    }

}  // namespace kicad::detail::layout
