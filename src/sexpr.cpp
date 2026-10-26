#include "detail/sexpr.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "detail/layout.hpp"
#include "detail/reader.hpp"

namespace kicad::sexpr {

    // --- model helpers -------------------------------------------------------------

    List& List::add(Node node) {
        args.push_back(std::move(node));
        return *this;
    }

    List& List::symbol(std::string text) {
        return add(Atom::symbol(std::move(text)));
    }

    List& List::string(std::string text) {
        return add(Atom::string(std::move(text)));
    }

    List& List::number(double value) {
        return add(Atom::symbol(format_number(value)));
    }

    List& List::integer(std::int64_t value) {
        return add(Atom::symbol(std::to_string(value)));
    }

    Position Node::position() const {
        return std::visit([](const auto& v) { return v.position; }, value);
    }

    // --- numbers -------------------------------------------------------------------

    bool is_number(std::string_view text) noexcept {
        std::size_t i = 0;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
            ++i;
        }
        std::size_t digits = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            ++i;
            ++digits;
        }
        if (i < text.size() && text[i] == '.') {
            ++i;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
                ++i;
                ++digits;
            }
        }
        if (digits == 0) {
            return false;
        }
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
            ++i;
            if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
                ++i;
            }
            std::size_t exponent_digits = 0;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
                ++i;
                ++exponent_digits;
            }
            if (exponent_digits == 0) {
                return false;
            }
        }
        return i == text.size();
    }

    bool is_integer(std::string_view text) noexcept {
        std::size_t i = 0;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
            ++i;
        }
        if (i == text.size()) {
            return false;
        }
        for (; i < text.size(); ++i) {
            if (text[i] < '0' || text[i] > '9') {
                return false;
            }
        }
        return true;
    }

    std::string format_number(double value) {
        if (value == 0.0) {
            return "0";  // also normalises negative zero
        }
        std::array<char, 400> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed);
        if (result.ec != std::errc{}) {
            return "0";
        }
        return {buffer.data(), result.ptr};
    }

    // --- parser --------------------------------------------------------------------

    namespace {

        std::string location(std::size_t line, std::size_t column) {
            return "line " + std::to_string(line) + ", column " + std::to_string(column);
        }

        bool is_separator(char ch) noexcept {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        }

        bool is_delimiter(char ch) noexcept {
            return is_separator(ch) || ch == '(' || ch == ')';
        }

        int hex_value(char ch) noexcept {
            if (ch >= '0' && ch <= '9') {
                return ch - '0';
            }
            if (ch >= 'a' && ch <= 'f') {
                return ch - 'a' + 10;
            }
            if (ch >= 'A' && ch <= 'F') {
                return ch - 'A' + 10;
            }
            return -1;
        }

        using detail::layout::Kind;
        using detail::layout::SpanNode;

        class Parser {
        public:
            Parser(std::string_view text, const ParseOptions& options) : text_(text), options_(options) {}

            /// Also record the span tree (for layout-preserving writing).
            void record_spans(bool split_bars) {
                spans_ = true;
                split_bars_ = split_bars;
                span_stack_.emplace_back();
                span_stack_.back().kind = Kind::Container;
                span_stack_.back().key = "#document";
            }

            /// The document span tree, after a successful run().
            SpanNode take_spans() {
                SpanNode root = std::move(span_stack_.front());
                root.begin = 0;
                root.end = root.close_begin = text_.size();
                return root;
            }

            Result<std::vector<Node>> run() {
                std::vector<Node> top;
                // Stack of open lists; `top` collects completed top-level nodes.
                std::vector<List> stack;
                const auto emit = [&](Node node) {
                    if (stack.empty()) {
                        top.push_back(std::move(node));
                    } else {
                        stack.back().args.push_back(std::move(node));
                    }
                };

                while (true) {
                    skip_separators();
                    if (pos_ >= text_.size()) {
                        break;
                    }
                    const char ch = text_[pos_];
                    if (ch == '#' && at_line_start_) {
                        emit(read_comment());
                        span_leaf_done();
                        continue;
                    }
                    at_line_start_ = false;
                    const Position here = position();
                    if (ch == '(') {
                        const std::size_t open_at = pos_;
                        ++pos_;
                        ++column_;
                        span_open(open_at);
                        skip_to_head();
                        if (pos_ >= text_.size()) {
                            return fail(here, "unterminated list");
                        }
                        if (text_[pos_] == '(' || text_[pos_] == ')' || text_[pos_] == '"') {
                            if (!options_.allow_headless_lists) {
                                return fail(position(), "a list must begin with a head atom");
                            }
                            // A list with no head: its first element is an argument.
                            List list;
                            list.position = here;
                            list.args = std::move(pending_comments_);
                            pending_comments_.clear();
                            stack.push_back(std::move(list));
                            span_head(open_at + 1, "");
                            continue;
                        }
                        List list(read_atom_text());
                        span_head(pos_, list.head);
                        list.position = here;
                        // Comments seen between "(" and the head belong to the list.
                        list.args = std::move(pending_comments_);
                        pending_comments_.clear();
                        stack.push_back(std::move(list));
                        continue;
                    }
                    if (ch == ')') {
                        if (stack.empty()) {
                            return fail(here, "unexpected \")\"");
                        }
                        span_close(pos_);
                        ++pos_;
                        ++column_;
                        List done = std::move(stack.back());
                        stack.pop_back();
                        emit(Node(std::move(done)));
                        continue;
                    }
                    if (stack.empty()) {
                        return fail(here, "atoms and strings must be inside a list");
                    }
                    const std::size_t token_at = pos_;
                    if (ch == '"') {
                        auto string = read_string();
                        if (!string) {
                            return std::unexpected(string.error());
                        }
                        span_atom(token_at, *string);
                        emit(Node(std::move(*string)));
                    } else {
                        Atom atom{read_atom_text(), false, here};
                        span_atom(token_at, atom);
                        emit(Node(std::move(atom)));
                    }
                }
                if (!stack.empty()) {
                    return fail(stack.back().position, "list \"(" + stack.back().head + "\" is not closed");
                }
                return top;
            }

        private:
            Position position() const { return Position{line_, column_}; }

            Result<std::vector<Node>> fail(Position at, std::string detail) {
                return std::unexpected(Error{ErrorCode::InvalidSyntax, location(at.line, at.column) + ": " + detail});
            }

            void advance_newline() {
                ++line_;
                column_ = 1;
                at_line_start_ = true;
            }

            void skip_separators() {
                while (pos_ < text_.size() && is_separator(text_[pos_])) {
                    if (text_[pos_] == '\n') {
                        advance_newline();
                    } else {
                        ++column_;
                    }
                    ++pos_;
                }
            }

            // Between "(" and the head, comments are possible on their own lines.
            void skip_to_head() {
                while (true) {
                    skip_separators();
                    if (pos_ < text_.size() && text_[pos_] == '#' && at_line_start_) {
                        pending_comments_.push_back(read_comment());
                        span_leaf_done();
                        continue;
                    }
                    break;
                }
                at_line_start_ = false;
            }

            Node read_comment() {
                const Position here = position();
                const std::size_t hash_at = pos_;
                const std::size_t start = pos_ + 1;
                while (pos_ < text_.size() && text_[pos_] != '\n') {
                    ++pos_;
                }
                std::size_t end = pos_;
                if (end > start && text_[end - 1] == '\r') {
                    --end;
                }
                column_ += pos_ - (start - 1);
                if (spans_) {
                    SpanNode span;
                    span.kind = Kind::Comment;
                    span.begin = hash_at;
                    span.end = end;
                    span.key = "#" + std::string(text_.substr(start, end - start));
                    span.group = "#comment";
                    pending_leaf_ = std::move(span);
                }
                return Node(Comment{std::string(text_.substr(start, end - start)), here});
            }

            // --- span recording (only when record_spans() was called) ---------------

            void span_open(std::size_t at) {
                if (!spans_) {
                    return;
                }
                SpanNode span;
                span.kind = Kind::Container;
                span.begin = at;
                span_stack_.push_back(std::move(span));
            }

            void span_head(std::size_t open_end, std::string_view head) {
                if (!spans_) {
                    return;
                }
                auto& span = span_stack_.back();
                span.open_end = open_end;
                span.key = "(" + std::string(head);
                span.group = span.key;
            }

            void span_close(std::size_t at) {
                if (!spans_) {
                    return;
                }
                SpanNode span = std::move(span_stack_.back());
                span_stack_.pop_back();
                span.close_begin = at;
                span.end = at + 1;
                span_stack_.back().children.push_back(std::move(span));
            }

            void span_atom(std::size_t at, const Atom& atom) {
                if (!spans_) {
                    return;
                }
                if (split_bars_ && !atom.quoted && atom.value != "|" && atom.value.find('|') != std::string::npos) {
                    // As the board reader reads it: `|` and the runs between bars.
                    for (std::size_t from = 0; from < atom.value.size();) {
                        const std::size_t bar = atom.value.find('|', from);
                        const std::size_t to = bar == from ? from + 1 : std::min(bar, atom.value.size());
                        span_atom(at + from, Atom{atom.value.substr(from, to - from), false, {}}, at + to);
                        from = to;
                    }
                    return;
                }
                span_atom(at, atom, pos_);
            }

            void span_atom(std::size_t at, const Atom& atom, std::size_t end) {
                SpanNode span;
                span.begin = at;
                span.end = end;
                span.key = (atom.quoted ? "\"" : "") + atom.value;
                span.group = "#atom";
                if (!atom.quoted && is_number(atom.value)) {
                    double value = 0;
                    const auto [ptr, ec] = std::from_chars(atom.value.data(), atom.value.data() + atom.value.size(), value);
                    if (ec == std::errc{} && ptr == atom.value.data() + atom.value.size()) {
                        span.number = value;  // compared by value, whatever the spelling
                        span.key = "n";
                    }
                }
                span_stack_.back().children.push_back(std::move(span));
            }

            /// A comment just read becomes a child of the innermost open list (or of
            /// the document), in text order.
            void span_leaf_done() {
                if (spans_ && pending_leaf_) {
                    span_stack_.back().children.push_back(std::move(*pending_leaf_));
                    pending_leaf_.reset();
                }
            }

            std::string read_atom_text() {
                const std::size_t start = pos_;
                while (pos_ < text_.size() && !is_delimiter(text_[pos_])) {
                    ++pos_;
                }
                column_ += pos_ - start;
                return std::string(text_.substr(start, pos_ - start));
            }

            Result<Atom> read_string() {
                const Position here = position();
                ++pos_;  // opening quote
                ++column_;
                std::string value;
                while (true) {
                    if (pos_ >= text_.size()) {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(here.line, here.column) + ": unterminated string"});
                    }
                    const char ch = text_[pos_];
                    if (ch == '\n' || ch == '\r') {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(line_, column_) + ": raw line break inside a quoted string"});
                    }
                    if (ch == '"') {
                        ++pos_;
                        ++column_;
                        break;
                    }
                    if (ch != '\\') {
                        value.push_back(ch);
                        ++pos_;
                        ++column_;
                        continue;
                    }
                    // Escape sequence.
                    const Position escape_at = position();
                    ++pos_;
                    ++column_;
                    if (pos_ >= text_.size()) {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(escape_at.line, escape_at.column) + ": unterminated escape"});
                    }
                    const char e = text_[pos_];
                    char decoded = 0;
                    bool simple = true;
                    switch (e) {
                        case '"':
                            decoded = '"';
                            break;
                        case '\\':
                            decoded = '\\';
                            break;
                        case 'a':
                            decoded = '\a';
                            break;
                        case 'b':
                            decoded = '\b';
                            break;
                        case 'f':
                            decoded = '\f';
                            break;
                        case 'n':
                            decoded = '\n';
                            break;
                        case 'r':
                            decoded = '\r';
                            break;
                        case 't':
                            decoded = '\t';
                            break;
                        case 'v':
                            decoded = '\v';
                            break;
                        default:
                            simple = false;
                            break;
                    }
                    if (simple) {
                        value.push_back(decoded);
                        ++pos_;
                        ++column_;
                        continue;
                    }
                    if (e >= '0' && e <= '7') {
                        int code = 0;
                        int count = 0;
                        while (count < 3 && pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '7') {
                            code = code * 8 + (text_[pos_] - '0');
                            ++pos_;
                            ++column_;
                            ++count;
                        }
                        if (code > 0xFF && options_.wrap_octal_escapes) {
                            code &= 0xFF;
                        }
                        if (code > 0xFF) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, location(escape_at.line, escape_at.column) + ": octal escape exceeds one byte"});
                        }
                        value.push_back(static_cast<char>(code));
                        continue;
                    }
                    if (e == 'x') {
                        ++pos_;
                        ++column_;
                        int code = 0;
                        int count = 0;
                        while (count < 2 && pos_ < text_.size() && hex_value(text_[pos_]) >= 0) {
                            code = code * 16 + hex_value(text_[pos_]);
                            ++pos_;
                            ++column_;
                            ++count;
                        }
                        if (count == 0 && options_.keep_unknown_escapes) {
                            value += "\\x";
                            continue;
                        }
                        if (count == 0) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, location(escape_at.line, escape_at.column) + ": \\x must be followed by a hexadecimal digit"});
                        }
                        value.push_back(static_cast<char>(code));
                        continue;
                    }
                    if (options_.keep_unknown_escapes) {
                        value.push_back('\\');  // the next character is read normally
                        continue;
                    }
                    return std::unexpected(
                        Error{ErrorCode::InvalidSyntax, location(escape_at.line, escape_at.column) + ": unknown escape \"\\" + std::string(1, e) + "\""});
                }
                if (pos_ < text_.size() && !is_delimiter(text_[pos_])) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidSyntax, location(line_, column_) + ": a quoted string must be followed by a "
                                                                             "separator or parenthesis"});
                }
                return Atom{std::move(value), true, here};
            }

            std::string_view text_;
            ParseOptions options_;
            std::size_t pos_ = 0;
            std::size_t line_ = 1;
            std::size_t column_ = 1;
            bool at_line_start_ = true;
            std::vector<Node> pending_comments_;
            bool spans_ = false;
            bool split_bars_ = false;
            std::vector<SpanNode> span_stack_;
            std::optional<SpanNode> pending_leaf_;
        };

        /// Line and column of byte offset `offset` (for encoding errors).
        Position position_of(std::string_view text, std::size_t offset) {
            Position p{1, 1};
            for (std::size_t i = 0; i < offset && i < text.size(); ++i) {
                if (text[i] == '\n') {
                    ++p.line;
                    p.column = 1;
                } else {
                    ++p.column;
                }
            }
            return p;
        }

        /// Byte offset of the first invalid UTF-8 sequence, if any.
        std::optional<std::size_t> first_invalid_utf8(std::string_view text) {
            if (detail::is_valid_utf8(text)) {
                return std::nullopt;
            }
            // Narrow down by validating growing prefixes at character boundaries.
            std::size_t good = 0;
            std::size_t i = 0;
            while (i < text.size()) {
                std::size_t length = 1;
                const auto lead = static_cast<unsigned char>(text[i]);
                if (lead >= 0xF0) {
                    length = 4;
                } else if (lead >= 0xE0) {
                    length = 3;
                } else if (lead >= 0xC0) {
                    length = 2;
                }
                if (i + length > text.size() || !detail::is_valid_utf8(text.substr(i, length))) {
                    return i;
                }
                i += length;
                good = i;
            }
            return good;
        }

    }  // namespace

    Result<std::vector<Node>> parse(std::string_view text) {
        return parse(text, ParseOptions{});
    }

    Result<std::vector<Node>> parse(std::string_view text, const ParseOptions& options) {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);  // UTF-8 byte-order mark
        }
        if (const auto bad = first_invalid_utf8(text)) {
            const Position p = position_of(text, *bad);
            return std::unexpected(Error{ErrorCode::InvalidEncoding, location(p.line, p.column) + ": text is not valid UTF-8"});
        }
        return Parser(text, options).run();
    }

    // --- writer --------------------------------------------------------------------

    namespace {

        bool valid_atom(std::string_view text) {
            if (text.empty() || text.front() == '"') {
                return false;
            }
            for (const char ch : text) {
                if (is_delimiter(ch)) {
                    return false;
                }
            }
            return true;
        }

        void append_string(std::string& out, std::string_view value) {
            out.push_back('"');
            std::size_t i = 0;
            while (i < value.size()) {
                const char ch = value[i];
                switch (ch) {
                    case '"':
                        out += "\\\"";
                        ++i;
                        continue;
                    case '\\':
                        out += "\\\\";
                        ++i;
                        continue;
                    case '\n':
                        out += "\\n";
                        ++i;
                        continue;
                    case '\r':
                        out += "\\r";
                        ++i;
                        continue;
                    default:
                        break;
                }
                const auto lead = static_cast<unsigned char>(ch);
                if (lead < 0x80) {
                    out.push_back(ch);
                    ++i;
                    continue;
                }
                // Copy a valid UTF-8 sequence as is; escape bytes that are not part
                // of one so that the document stays valid UTF-8.
                std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                if (length > 1 && i + length <= value.size() && detail::is_valid_utf8(value.substr(i, length))) {
                    out.append(value.substr(i, length));
                    i += length;
                    continue;
                }
                static constexpr std::string_view digits = "0123456789abcdef";
                out += "\\x";
                out.push_back(digits[lead >> 4U]);
                out.push_back(digits[lead & 0x0FU]);
                ++i;
            }
            out.push_back('"');
        }

        class Writer {
        public:
            explicit Writer(const WriteStyle& style) : style_(style) {}

            std::optional<Error> node(const Node& n, std::size_t depth, std::string& out) {
                if (n.is_comment()) {
                    return comment(n.comment(), depth, out);
                }
                if (n.is_atom()) {
                    return atom(n.atom(), out);
                }
                return list(n.list(), depth, out);
            }

            std::optional<Error> top_level(const std::vector<Node>& nodes, std::string& out) {
                for (const auto& n : nodes) {
                    if (n.is_atom()) {
                        return Error{ErrorCode::InvalidSyntax, "a top-level node must be a list or comment"};
                    }
                    if (auto error = node(n, 0, out)) {
                        return error;
                    }
                    if (out.empty() || out.back() != '\n') {
                        out.push_back('\n');
                    }
                }
                return std::nullopt;
            }

        private:
            std::optional<Error> atom(const Atom& a, std::string& out) {
                if (a.quoted) {
                    append_string(out, a.value);
                    return std::nullopt;
                }
                if (!valid_atom(a.value)) {
                    return Error{
                        ErrorCode::InvalidValue, "\"" + a.value +
                                                     "\" cannot be written as an unquoted atom (empty, starts with a quote, "
                                                     "or contains a space or parenthesis)"};
                }
                out += a.value;
                return std::nullopt;
            }

            std::optional<Error> comment(const Comment& c, std::size_t depth, std::string& out) {
                if (c.text.find_first_of("\r\n") != std::string::npos) {
                    return Error{ErrorCode::InvalidValue, "a comment cannot contain a line break"};
                }
                newline(depth, out);
                out.push_back('#');
                out += c.text;
                // A comment runs to the end of its line, so force a line break.
                newline(depth, out);
                return std::nullopt;
            }

            void newline(std::size_t depth, std::string& out) const {
                // Avoid blank lines when two line breaks would be adjacent.
                while (!out.empty() && out.back() == ' ') {
                    out.pop_back();
                }
                if (!out.empty() && out.back() != '\n') {
                    out.push_back('\n');
                }
                if (style_.indent > 0) {
                    out.append(depth * static_cast<std::size_t>(style_.indent), ' ');
                }
            }

            static bool contains_comment(const List& l) {
                for (const auto& a : l.args) {
                    if (a.is_comment() || (a.is_list() && contains_comment(a.list()))) {
                        return true;
                    }
                }
                return false;
            }

            std::optional<Error> flat(const List& l, std::string& out) {
                out.push_back('(');
                out += l.head;
                for (const auto& a : l.args) {
                    if (out.back() != '(') {
                        out.push_back(' ');
                    }
                    if (auto error = a.is_atom() ? atom(a.atom(), out) : flat(a.list(), out)) {
                        return error;
                    }
                }
                out.push_back(')');
                return std::nullopt;
            }

            std::optional<Error> list(const List& l, std::size_t depth, std::string& out) {
                if (!l.head.empty() && !valid_atom(l.head)) {
                    return Error{ErrorCode::InvalidValue, "\"" + l.head + "\" is not a valid list head"};
                }
                // A leaf (a list of atoms only) stays on one line when it fits, or
                // when it has a single atom; a list with child lists or comments puts
                // each child on its own line.
                const bool leaf = std::ranges::all_of(l.args, [](const Node& a) { return a.is_atom(); });
                if (leaf || (style_.indent < 0 && !contains_comment(l))) {
                    std::string one_line;
                    if (auto error = flat(l, one_line)) {
                        return error;
                    }
                    const std::size_t line_start = out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1;
                    if (style_.indent < 0 || l.args.size() < 2 || (out.size() - line_start) + one_line.size() <= style_.line_width) {
                        out += one_line;
                        return std::nullopt;
                    }
                }
                out.push_back('(');
                out += l.head;
                // Positional atoms before the first child list stay on the head line.
                bool own_lines = leaf;
                for (const auto& a : l.args) {
                    if (a.is_atom()) {
                        // An unquoted atom starting with '#' never starts a line,
                        // where it would be read as a comment.
                        if (own_lines && style_.indent >= 0 && (a.atom().quoted || !a.atom().value.starts_with('#'))) {
                            newline(depth + 1, out);
                        } else if (!out.empty() && out.back() != '\n' && out.back() != ' ' && out.back() != '(') {
                            out.push_back(' ');
                        }
                        if (auto error = atom(a.atom(), out)) {
                            return error;
                        }
                        continue;
                    }
                    own_lines = true;
                    if (a.is_comment()) {
                        if (auto error = comment(a.comment(), depth + 1, out)) {
                            return error;
                        }
                        continue;
                    }
                    if (style_.indent < 0) {
                        out.push_back(' ');
                    } else {
                        newline(depth + 1, out);
                    }
                    if (auto error = list(a.list(), depth + 1, out)) {
                        return error;
                    }
                }
                if (style_.indent >= 0) {
                    newline(depth, out);
                }
                out.push_back(')');
                return std::nullopt;
            }

            const WriteStyle& style_;
        };

    }  // namespace

    Result<std::string> write(const std::vector<Node>& nodes, const WriteStyle& style) {
        std::string out;
        Writer writer(style);
        if (auto error = writer.top_level(nodes, out)) {
            return std::unexpected(*error);
        }
        return out;
    }

}  // namespace kicad::sexpr

namespace kicad::detail::layout {

    std::optional<SpanNode> sexpr_spans(std::string_view text, const sexpr::ParseOptions& options, bool split_bars) {
        if (!is_valid_utf8(text)) {
            return std::nullopt;
        }
        sexpr::Parser parser(text, options);
        parser.record_spans(split_bars);
        if (!parser.run()) {
            return std::nullopt;
        }
        return parser.take_spans();
    }

}  // namespace kicad::detail::layout
