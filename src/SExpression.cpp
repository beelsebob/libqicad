/// @file
/// Reading and writing S-expressions: see Detail/SExpression.hpp.
#include "Detail/SExpression.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Layout.hpp"
#include "Detail/Reader.hpp"

namespace qicad::sexpr {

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
        return add(Atom::symbol(formatNumber(value)));
    }

    List& List::integer(std::int64_t value) {
        return add(Atom::symbol(std::to_string(value)));
    }

    Position Node::position() const {
        return std::visit([](const auto& v) { return v.position; }, value);
    }

    // --- numbers -------------------------------------------------------------------

    bool isNumber(std::string_view text) noexcept {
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
            std::size_t exponentDigits = 0;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
                ++i;
                ++exponentDigits;
            }
            if (exponentDigits == 0) {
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

    std::string formatNumber(double value) {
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

    std::string formatNumber(float value) {
        if (value == 0.0f) {
            return "0";
        }
        std::array<char, 64> buffer{};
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

        bool isSeparator(char ch) noexcept {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        }

        bool isDelimiter(char ch) noexcept {
            return isSeparator(ch) || ch == '(' || ch == ')';
        }

        int hexValue(char ch) noexcept {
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

        /// Makes nodes of text.
        class Parser {
        public:
            Parser(std::string_view text, const ParseOptions& options) : _text(text), _options(options) {}

            /// Also record the span tree (for layout-preserving writing).
            void recordSpans(bool splitBars) {
                _spans = true;
                _splitBars = splitBars;
                _spanStack.emplace_back();
                _spanStack.back().kind = Kind::Container;
                _spanStack.back().key = "#document";
            }

            /// The document span tree, after a successful run().
            SpanNode takeSpans() {
                SpanNode root = std::move(_spanStack.front());
                root.begin = 0;
                root.end = root.closeBegin = _text.size();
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
                    skipSeparators();
                    if (_position >= _text.size()) {
                        break;
                    }
                    const char ch = _text[_position];
                    if (ch == '#' && _atLineStart) {
                        emit(readComment());
                        spanLeafDone();
                        continue;
                    }
                    _atLineStart = false;
                    const Position here = position();
                    if (ch == '(') {
                        const std::size_t openAt = _position;
                        ++_position;
                        ++_column;
                        spanOpen(openAt);
                        skipToHead();
                        if (_position >= _text.size()) {
                            return fail(here, "unterminated list");
                        }
                        if (_text[_position] == '(' || _text[_position] == ')' || _text[_position] == '"') {
                            if (!_options.allowHeadlessLists) {
                                return fail(position(), "a list must begin with a head atom");
                            }
                            // A list with no head: its first element is an argument.
                            List list;
                            list.position = here;
                            list.args = std::move(_pendingComments);
                            _pendingComments.clear();
                            stack.push_back(std::move(list));
                            spanHead(openAt + 1, "");
                            continue;
                        }
                        List list(readAtomText());
                        spanHead(_position, list.head);
                        list.position = here;
                        // Comments seen between "(" and the head belong to the list.
                        list.args = std::move(_pendingComments);
                        _pendingComments.clear();
                        stack.push_back(std::move(list));
                        continue;
                    }
                    if (ch == ')') {
                        if (stack.empty()) {
                            return fail(here, "unexpected \")\"");
                        }
                        spanClose(_position);
                        ++_position;
                        ++_column;
                        List done = std::move(stack.back());
                        stack.pop_back();
                        emit(Node(std::move(done)));
                        continue;
                    }
                    if (stack.empty()) {
                        return fail(here, "atoms and strings must be inside a list");
                    }
                    const std::size_t tokenAt = _position;
                    if (ch == '"') {
                        auto string = readString();
                        if (!string) {
                            return std::unexpected(string.error());
                        }
                        spanAtom(tokenAt, *string);
                        emit(Node(std::move(*string)));
                    } else {
                        Atom atom{readAtomText(), false, here};
                        spanAtom(tokenAt, atom);
                        emit(Node(std::move(atom)));
                    }
                }
                if (!stack.empty()) {
                    return fail(stack.back().position, "list \"(" + stack.back().head + "\" is not closed");
                }
                return top;
            }

        private:
            Position position() const { return Position{_line, _column}; }

            Result<std::vector<Node>> fail(Position at, std::string detail) {
                return std::unexpected(Error{ErrorCode::InvalidSyntax, location(at.line, at.column) + ": " + detail});
            }

            void advanceNewline() {
                ++_line;
                _column = 1;
                _atLineStart = true;
            }

            void skipSeparators() {
                while (_position < _text.size() && isSeparator(_text[_position])) {
                    if (_text[_position] == '\n') {
                        advanceNewline();
                    } else {
                        ++_column;
                    }
                    ++_position;
                }
            }

            // Between "(" and the head, comments are possible on their own lines.
            void skipToHead() {
                while (true) {
                    skipSeparators();
                    if (_position < _text.size() && _text[_position] == '#' && _atLineStart) {
                        _pendingComments.push_back(readComment());
                        spanLeafDone();
                        continue;
                    }
                    break;
                }
                _atLineStart = false;
            }

            Node readComment() {
                const Position here = position();
                const std::size_t hashAt = _position;
                const std::size_t start = _position + 1;
                while (_position < _text.size() && _text[_position] != '\n') {
                    ++_position;
                }
                std::size_t end = _position;
                if (end > start && _text[end - 1] == '\r') {
                    --end;
                }
                _column += _position - (start - 1);
                if (_spans) {
                    SpanNode span;
                    span.kind = Kind::Comment;
                    span.begin = hashAt;
                    span.end = end;
                    span.key = "#" + std::string(_text.substr(start, end - start));
                    span.group = "#comment";
                    _pendingLeaf = std::move(span);
                }
                return Node(Comment{std::string(_text.substr(start, end - start)), here});
            }

            // --- span recording (only when recordSpans() was called) ---------------

            void spanOpen(std::size_t at) {
                if (!_spans) {
                    return;
                }
                SpanNode span;
                span.kind = Kind::Container;
                span.begin = at;
                _spanStack.push_back(std::move(span));
            }

            void spanHead(std::size_t openEnd, std::string_view head) {
                if (!_spans) {
                    return;
                }
                auto& span = _spanStack.back();
                span.openEnd = openEnd;
                span.key = "(" + std::string(head);
                span.group = span.key;
            }

            void spanClose(std::size_t at) {
                if (!_spans) {
                    return;
                }
                SpanNode span = std::move(_spanStack.back());
                _spanStack.pop_back();
                span.closeBegin = at;
                span.end = at + 1;
                _spanStack.back().children.push_back(std::move(span));
            }

            void spanAtom(std::size_t at, const Atom& atom) {
                if (!_spans) {
                    return;
                }
                if (_splitBars && !atom.quoted && atom.value != "|" && atom.value.find('|') != std::string::npos) {
                    // As the board reader reads it: `|` and the runs between bars.
                    for (std::size_t from = 0; from < atom.value.size();) {
                        const std::size_t bar = atom.value.find('|', from);
                        const std::size_t to = bar == from ? from + 1 : std::min(bar, atom.value.size());
                        spanAtom(at + from, Atom{atom.value.substr(from, to - from), false, {}}, at + to);
                        from = to;
                    }
                    return;
                }
                spanAtom(at, atom, _position);
            }

            void spanAtom(std::size_t at, const Atom& atom, std::size_t end) {
                SpanNode span;
                span.begin = at;
                span.end = end;
                span.key = (atom.quoted ? "\"" : "") + atom.value;
                span.group = "#atom";
                if (!atom.quoted && isNumber(atom.value)) {
                    double value = 0;
                    const auto [ptr, ec] = std::from_chars(atom.value.data(), atom.value.data() + atom.value.size(), value);
                    if (ec == std::errc{} && ptr == atom.value.data() + atom.value.size()) {
                        span.number = value;  // compared by value, whatever the spelling
                        span.key = "n";
                    }
                }
                _spanStack.back().children.push_back(std::move(span));
            }

            /// A comment just read becomes a child of the innermost open list (or of
            /// the document), in text order.
            void spanLeafDone() {
                if (_spans && _pendingLeaf) {
                    _spanStack.back().children.push_back(std::move(*_pendingLeaf));
                    _pendingLeaf.reset();
                }
            }

            std::string readAtomText() {
                const std::size_t start = _position;
                while (_position < _text.size() && !isDelimiter(_text[_position])) {
                    ++_position;
                }
                _column += _position - start;
                return std::string(_text.substr(start, _position - start));
            }

            Result<Atom> readString() {
                const Position here = position();
                ++_position;  // opening quote
                ++_column;
                std::string value;
                while (true) {
                    if (_position >= _text.size()) {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(here.line, here.column) + ": unterminated string"});
                    }
                    const char ch = _text[_position];
                    if (ch == '\n' || ch == '\r') {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(_line, _column) + ": raw line break inside a quoted string"});
                    }
                    if (ch == '"') {
                        ++_position;
                        ++_column;
                        break;
                    }
                    if (ch != '\\') {
                        value.push_back(ch);
                        ++_position;
                        ++_column;
                        continue;
                    }
                    // Escape sequence.
                    const Position escapeAt = position();
                    ++_position;
                    ++_column;
                    if (_position >= _text.size()) {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, location(escapeAt.line, escapeAt.column) + ": unterminated escape"});
                    }
                    const char e = _text[_position];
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
                        ++_position;
                        ++_column;
                        continue;
                    }
                    if (e >= '0' && e <= '7') {
                        int code = 0;
                        int count = 0;
                        while (count < 3 && _position < _text.size() && _text[_position] >= '0' && _text[_position] <= '7') {
                            code = code * 8 + (_text[_position] - '0');
                            ++_position;
                            ++_column;
                            ++count;
                        }
                        if (code > 0xFF && _options.wrapOctalEscapes) {
                            code &= 0xFF;
                        }
                        if (code > 0xFF) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, location(escapeAt.line, escapeAt.column) + ": octal escape exceeds one byte"});
                        }
                        value.push_back(static_cast<char>(code));
                        continue;
                    }
                    if (e == 'x') {
                        ++_position;
                        ++_column;
                        int code = 0;
                        int count = 0;
                        while (count < 2 && _position < _text.size() && hexValue(_text[_position]) >= 0) {
                            code = code * 16 + hexValue(_text[_position]);
                            ++_position;
                            ++_column;
                            ++count;
                        }
                        if (count == 0 && _options.keepUnknownEscapes) {
                            value += "\\x";
                            continue;
                        }
                        if (count == 0) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, location(escapeAt.line, escapeAt.column) + ": \\x must be followed by a hexadecimal digit"});
                        }
                        value.push_back(static_cast<char>(code));
                        continue;
                    }
                    if (_options.keepUnknownEscapes) {
                        value.push_back('\\');  // the next character is read normally
                        continue;
                    }
                    return std::unexpected(
                        Error{ErrorCode::InvalidSyntax, location(escapeAt.line, escapeAt.column) + ": unknown escape \"\\" + std::string(1, e) + "\""});
                }
                if (_position < _text.size() && !isDelimiter(_text[_position])) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidSyntax, location(_line, _column) + ": a quoted string must be followed by a "
                                                                             "separator or parenthesis"});
                }
                return Atom{std::move(value), true, here};
            }

            std::string_view _text;
            ParseOptions _options;
            std::size_t _position = 0;
            std::size_t _line = 1;
            std::size_t _column = 1;
            bool _atLineStart = true;
            std::vector<Node> _pendingComments;
            bool _spans = false;
            bool _splitBars = false;
            std::vector<SpanNode> _spanStack;
            std::optional<SpanNode> _pendingLeaf;
        };

        /// Line and column of byte offset `offset` (for encoding errors).
        Position positionOf(std::string_view text, std::size_t offset) {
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
        std::optional<std::size_t> firstInvalidUtf8(std::string_view text) {
            if (detail::isValidUtf8(text)) {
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
                if (i + length > text.size() || !detail::isValidUtf8(text.substr(i, length))) {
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
        if (const auto bad = firstInvalidUtf8(text)) {
            const Position p = positionOf(text, *bad);
            return std::unexpected(Error{ErrorCode::InvalidEncoding, location(p.line, p.column) + ": text is not valid UTF-8"});
        }
        return Parser(text, options).run();
    }

    // --- writer --------------------------------------------------------------------

    namespace {

        bool validAtom(std::string_view text) {
            if (text.empty() || text.front() == '"') {
                return false;
            }
            for (const char ch : text) {
                if (isDelimiter(ch)) {
                    return false;
                }
            }
            return true;
        }

        void appendString(std::string& out, std::string_view value) {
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
                if (length > 1 && i + length <= value.size() && detail::isValidUtf8(value.substr(i, length))) {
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

        /// Makes text of nodes.
        class Writer {
        public:
            explicit Writer(const WriteStyle& style) : _style(style) {}

            std::optional<Error> node(const Node& n, std::size_t depth, std::string& out) {
                if (n.isComment()) {
                    return comment(n.comment(), depth, out);
                }
                if (n.isAtom()) {
                    return atom(n.atom(), out);
                }
                return list(n.list(), depth, out);
            }

            std::optional<Error> topLevel(const std::vector<Node>& nodes, std::string& out) {
                for (const auto& n : nodes) {
                    if (n.isAtom()) {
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
                    appendString(out, a.value);
                    return std::nullopt;
                }
                if (!validAtom(a.value)) {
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
                if (_style.indent > 0) {
                    out.append(depth * static_cast<std::size_t>(_style.indent), ' ');
                }
            }

            static bool containsComment(const List& l) {
                for (const auto& a : l.args) {
                    if (a.isComment() || (a.isList() && containsComment(a.list()))) {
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
                    if (auto error = a.isAtom() ? atom(a.atom(), out) : flat(a.list(), out)) {
                        return error;
                    }
                }
                out.push_back(')');
                return std::nullopt;
            }

            std::optional<Error> list(const List& l, std::size_t depth, std::string& out) {
                if (!l.head.empty() && !validAtom(l.head)) {
                    return Error{ErrorCode::InvalidValue, "\"" + l.head + "\" is not a valid list head"};
                }
                // A leaf (a list of atoms only) stays on one line when it fits, or
                // when it has a single atom; a list with child lists or comments puts
                // each child on its own line.
                const bool leaf = std::ranges::all_of(l.args, [](const Node& a) { return a.isAtom(); });
                if (leaf || (_style.indent < 0 && !containsComment(l))) {
                    std::string oneLine;
                    if (auto error = flat(l, oneLine)) {
                        return error;
                    }
                    const std::size_t lineStart = out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1;
                    if (_style.indent < 0 || l.args.size() < 2 || (out.size() - lineStart) + oneLine.size() <= _style.lineWidth) {
                        out += oneLine;
                        return std::nullopt;
                    }
                }
                out.push_back('(');
                out += l.head;
                // Positional atoms before the first child list stay on the head line.
                bool ownLines = leaf;
                for (const auto& a : l.args) {
                    if (a.isAtom()) {
                        // An unquoted atom starting with '#' never starts a line,
                        // where it would be read as a comment.
                        if (ownLines && _style.indent >= 0 && (a.atom().quoted || !a.atom().value.starts_with('#'))) {
                            newline(depth + 1, out);
                        } else if (!out.empty() && out.back() != '\n' && out.back() != ' ' && out.back() != '(') {
                            out.push_back(' ');
                        }
                        if (auto error = atom(a.atom(), out)) {
                            return error;
                        }
                        continue;
                    }
                    ownLines = true;
                    if (a.isComment()) {
                        if (auto error = comment(a.comment(), depth + 1, out)) {
                            return error;
                        }
                        continue;
                    }
                    if (_style.indent < 0) {
                        out.push_back(' ');
                    } else {
                        newline(depth + 1, out);
                    }
                    if (auto error = list(a.list(), depth + 1, out)) {
                        return error;
                    }
                }
                if (_style.indent >= 0) {
                    newline(depth, out);
                }
                out.push_back(')');
                return std::nullopt;
            }

            const WriteStyle& _style;
        };

    }  // namespace

    Result<std::string> write(const std::vector<Node>& nodes, const WriteStyle& style) {
        std::string out;
        Writer writer(style);
        if (auto error = writer.topLevel(nodes, out)) {
            return std::unexpected(*error);
        }
        return out;
    }

}  // namespace qicad::sexpr

namespace qicad::detail::layout {

    std::optional<SpanNode> sexprSpans(std::string_view text, const sexpr::ParseOptions& options, bool splitBars) {
        if (!isValidUtf8(text)) {
            return std::nullopt;
        }
        sexpr::Parser parser(text, options);
        parser.recordSpans(splitBars);
        if (!parser.run()) {
            return std::nullopt;
        }
        return parser.takeSpans();
    }

}  // namespace qicad::detail::layout
