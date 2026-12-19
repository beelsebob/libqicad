/// @file
/// Library tables (`fp-lib-table`, `sym-lib-table`): reading, writing,
/// options strings, URI variables and the combination of global and project
/// tables.
///
/// The table grammar has its own lexical rules, different from the other
/// S-expression formats: a quoted string may hold raw line breaks, only
/// `\n`, `\r`, `\\` and `\"` are escapes (any other backslash stays literal, with the
/// character after it), and there are no comments.  It therefore has a small
/// lexer of its own rather than using sexpr::parse.
#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/DocumentAccess.hpp"
#include "Detail/Files.hpp"
#include "Detail/Layout.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LibraryTable/Options.hpp"
#include "QiCad/LibraryTable/Resolution.hpp"
#include "QiCad/LibraryTable/Row.hpp"
#include "QiCad/LibraryTable/Variables.hpp"

namespace qicad {

    namespace {

        namespace fs = std::filesystem;
        using detail::fromUtf8;
        using detail::quoted;
        using detail::quotedName;
        using detail::toGenericUtf8;

        bool equalsAsciiCaseInsensitive(std::string_view a, std::string_view b) noexcept {
            const auto lower = [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            };
            return a.size() == b.size() && std::ranges::equal(a, b, [&](char x, char y) { return lower(x) == lower(y); });
        }

        bool isAsciiWhitespace(char c) noexcept {
            return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
        }

    }  // namespace

    // --- kinds, backends, nicknames -------------------------------------------------

    std::string_view libraryTable::rootRecord(libraryTable::Kind kind) noexcept {
        return kind == libraryTable::Kind::Footprint ? "fp_lib_table" : "sym_lib_table";
    }

    std::string_view libraryTable::fileName(libraryTable::Kind kind) noexcept {
        return kind == libraryTable::Kind::Footprint ? "fp-lib-table" : "sym-lib-table";
    }

    std::optional<libraryTable::Kind> libraryTable::kindOf(const std::filesystem::path& path) {
        const auto name = path.filename();
        for (const auto kind : {libraryTable::Kind::Footprint, libraryTable::Kind::Symbol}) {
            if (name == libraryTable::fileName(kind)) {
                return kind;
            }
        }
        return std::nullopt;
    }

    libraryTable::Backend libraryTable::backend(libraryTable::Kind kind, std::string_view type) noexcept {
        const auto matches = [&](std::string_view name) {
            return kind == libraryTable::Kind::Footprint ? equalsAsciiCaseInsensitive(type, name) : type == name;
        };
        if (matches("KiCad")) {
            return libraryTable::Backend::KiCad;
        }
        if (matches("Table")) {
            return libraryTable::Backend::Table;
        }
        return libraryTable::Backend::Other;
    }

    std::string libraryTable::canonicalType(libraryTable::Kind kind, std::string_view type) {
        switch (libraryTable::backend(kind, type)) {
            case libraryTable::Backend::KiCad:
                return "KiCad";
            case libraryTable::Backend::Table:
                return "Table";
            case libraryTable::Backend::Other:
                break;
        }
        return std::string(type);
    }

    bool libraryTable::isCanonicalNickname(std::string_view nickname) noexcept {
        return !nickname.empty() && nickname.find(':') == std::string_view::npos;
    }

    LibraryTable::LibraryTable(libraryTable::Kind kind) : Document(libraryTable::Content{.kind = kind, .version = libraryTable::versions::current}) {}

    const libraryTable::Row* LibraryTable::find(std::string_view nickname) const {
        const auto it = std::ranges::find_if(rows().rbegin(), rows().rend(), [&](const libraryTable::Row& row) { return row.name == nickname; });
        return it == rows().rend() ? nullptr : &*it;
    }

    libraryTable::Row* LibraryTable::find(std::string_view nickname) {
        return const_cast<libraryTable::Row*>(std::as_const(*this).find(nickname));
    }

    const libraryTable::ResolvedLibrary* libraryTable::ResolvedLibraries::find(std::string_view nickname) const {
        const auto it = std::ranges::find_if(libraries, [&](const libraryTable::ResolvedLibrary& library) { return library.nickname() == nickname; });
        return it == libraries.end() ? nullptr : &*it;
    }

    // --- options strings ----------------------------------------------------------------

    std::map<std::string, std::string> libraryTable::parseOptions(std::string_view text) {
        std::map<std::string, std::string> options;
        std::string segment;
        const auto finishSegment = [&] {
            std::string_view s = segment;
            while (!s.empty() && isAsciiWhitespace(s.front())) {
                s.remove_prefix(1);
            }
            if (!s.empty()) {
                const auto equals = s.find('=');
                const auto name = s.substr(0, equals);
                options.insert_or_assign(std::string(name), equals == std::string_view::npos ? std::string() : std::string(s.substr(equals + 1)));
            }
            segment.clear();
        };
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '|') {
                segment += '|';
                ++i;
            } else if (text[i] == '|') {
                finishSegment();
            } else {
                segment += text[i];
            }
        }
        finishSegment();
        return options;
    }

    Result<std::string> libraryTable::formatOptions(const std::map<std::string, std::string>& options) {
        const auto escape = [](std::string_view s) {
            std::string out;
            for (const char c : s) {
                if (c == '|') {
                    out += '\\';
                }
                out += c;
            }
            return out;
        };
        std::string text;
        std::size_t index = 0;
        for (const auto& [name, value] : options) {
            if (name.empty() || isAsciiWhitespace(name.front()) || name.find('=') != std::string::npos) {
                return std::unexpected(Error{
                    ErrorCode::InvalidValue, "option name " + quotedName(name) + " cannot be written: it is empty, starts with whitespace or contains '='"});
            }
            if (++index < options.size() && (name.ends_with('\\') || value.ends_with('\\'))) {
                return std::unexpected(Error{
                    ErrorCode::InvalidValue, "option " + quotedName(name) +
                                                 " cannot be written: its name or value ends in a backslash and another "
                                                 "option follows"});
            }
            std::string entry = escape(name);
            if (!value.empty()) {
                entry += '=' + escape(value);
            }
            if (!text.empty()) {
                text += '|';
            }
            text += entry;
        }
        return text;
    }

    // --- variables ------------------------------------------------------------------------

    libraryTable::ExpandedUri libraryTable::expandUri(std::string_view uri, const std::map<std::string, std::string>& variables, bool useEnvironment,
                                                      const FallbackName& fallback) {
        const auto valueOf = [&](const std::string& name) -> std::optional<std::string> {
            if (const auto it = variables.find(name); it != variables.end()) {
                return it->second;
            }
            if (const char* value = useEnvironment ? std::getenv(name.c_str()) : nullptr) {
                return std::string(value);
            }
            return std::nullopt;
        };
        libraryTable::ExpandedUri out;
        std::size_t i = 0;
        while (i < uri.size()) {
            if (uri[i] == '$' && i + 1 < uri.size() && (uri[i + 1] == '{' || uri[i + 1] == '(')) {
                const char close = uri[i + 1] == '{' ? '}' : ')';
                const auto end = uri.find(close, i + 2);
                if (end != std::string_view::npos && end > i + 2) {
                    const std::string name(uri.substr(i + 2, end - i - 2));
                    std::optional<std::string> value = valueOf(name);
                    if (!value && fallback) {
                        if (const auto other = fallback(name); other && *other != name) {
                            value = valueOf(*other);
                        }
                    }
                    if (value) {
                        out.text += *value;
                    } else {
                        out.text += uri.substr(i, end + 1 - i);
                        if (std::ranges::find(out.unresolved, name) == out.unresolved.end()) {
                            out.unresolved.push_back(name);
                        }
                    }
                    i = end + 1;
                    continue;
                }
            }
            out.text += uri[i];
            ++i;
        }
        return out;
    }

    // --- reading ----------------------------------------------------------------------------

    namespace {

        /// A place in the text.
        struct Position {
            std::size_t line = 1;
            std::size_t column = 1;
        };

        std::string location(Position p) {
            return "line " + std::to_string(p.line) + ", column " + std::to_string(p.column);
        }

        Error syntaxError(Position p, std::string_view detail) {
            return Error{ErrorCode::InvalidSyntax, location(p) + ": " + std::string(detail)};
        }

        /// A parenthesis or an atom of the text.
        struct Token {
            /// What a Token is.
            enum class Kind {
                Open,
                Close,
                Atom,
                End
            };
            Kind kind = Kind::End;
            std::string text;  ///< decoded text of an atom
            bool quoted = false;
            Position position{};
            /// The token's bytes: [begin, end).
            std::size_t begin = 0;
            std::size_t end = 0;
        };

        /// Takes the text apart into tokens.
        class Lexer {
        public:
            explicit Lexer(std::string_view text) : _text(text) {}

            Result<Token> next() {
                while (_i < _text.size() && isSpace(_text[_i])) {
                    advance();
                }
                Token token;
                token.position = _position;
                token.begin = _i;
                auto done = nextToken(token);
                if (done) {
                    done->end = _i;
                }
                return done;
            }

        private:
            Result<Token> nextToken(Token& token) {
                if (_i == _text.size()) {
                    return token;
                }
                const char c = _text[_i];
                if (c == '(' || c == ')') {
                    token.kind = c == '(' ? Token::Kind::Open : Token::Kind::Close;
                    advance();
                    return token;
                }
                token.kind = Token::Kind::Atom;
                if (c != '"') {
                    while (_i < _text.size() && !isSpace(_text[_i]) && _text[_i] != '(' && _text[_i] != ')') {
                        token.text += _text[_i];
                        advance();
                    }
                    return token;
                }
                token.quoted = true;
                advance();
                while (true) {
                    if (_i == _text.size()) {
                        return std::unexpected(syntaxError(token.position, "unterminated quoted string"));
                    }
                    const char d = _text[_i];
                    advance();
                    if (d == '"') {
                        return token;
                    }
                    if (d != '\\' || _i == _text.size()) {
                        token.text += d;
                        continue;
                    }
                    switch (_text[_i]) {
                        case 'n':
                            token.text += '\n';
                            break;
                        case 'r':
                            token.text += '\r';
                            break;
                        case '\\':
                            token.text += '\\';
                            break;
                        case '"':
                            token.text += '"';
                            break;
                        default:
                            token.text += '\\';
                            continue;  // the next character is read normally
                    }
                    advance();
                }
            }

            static bool isSpace(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

            void advance() {
                if (_text[_i] == '\n') {
                    ++_position.line;
                    _position.column = 1;
                } else {
                    ++_position.column;
                }
                ++_i;
            }

            std::string_view _text;
            std::size_t _i = 0;
            Position _position{};
        };

        /// Position of the first byte that is not part of a valid UTF-8 sequence.
        Position invalidUtf8Position(std::string_view text) {
            Position p;
            std::size_t i = 0;
            while (i < text.size()) {
                const auto lead = static_cast<unsigned char>(text[i]);
                const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                if (i + length > text.size() || !detail::isValidUtf8(text.substr(i, length))) {
                    break;
                }
                if (text[i] == '\n') {
                    ++p.line;
                    p.column = 1;
                } else {
                    ++p.column;
                }
                i += length;
            }
            return p;
        }

        std::optional<std::int64_t> parseVersion(std::string_view text) {
            if (text.starts_with('+')) {
                text.remove_prefix(1);
                if (text.starts_with('-')) {
                    return std::nullopt;
                }
            }
            std::int64_t value = 0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
            if (r.ec != std::errc{} || r.ptr != text.data() + text.size() || text.empty()) {
                return std::nullopt;
            }
            return value;
        }

        /// Makes a library table of its text.
        class TableParser {
        public:
            TableParser(std::string_view text, libraryTable::Kind kind) : _lexer(text), _kind(kind) {}

            /// The table, with each row's position.
            Result<std::pair<libraryTable::Content, std::vector<Position>>> run() {
                libraryTable::Content table;
                table.kind = _kind;
                std::vector<Position> positions;
                auto open = expectOpen("the table must begin with (" + std::string(libraryTable::rootRecord(_kind)));
                if (!open) {
                    return std::unexpected(open.error());
                }
                auto root = keyword("the table's root record");
                if (!root) {
                    return std::unexpected(root.error());
                }
                if (root->text != libraryTable::rootRecord(_kind)) {
                    const auto other = _kind == libraryTable::Kind::Footprint ? libraryTable::Kind::Symbol : libraryTable::Kind::Footprint;
                    if (root->text == libraryTable::rootRecord(other)) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidValue, location(root->position) + ": this is a " + kindName(other) + " library table (" + root->text +
                                                         "), not a " + kindName(_kind) + " library table (" + std::string(libraryTable::rootRecord(_kind)) +
                                                         ")"});
                    }
                    return std::unexpected(syntaxError(
                        root->position, "the root record must be " + std::string(libraryTable::rootRecord(_kind)) + ", not " + quotedName(root->text)));
                }
                bool versionSeen = false;
                while (true) {
                    auto token = _lexer.next();
                    if (!token) {
                        return std::unexpected(token.error());
                    }
                    if (token->kind == Token::Kind::Close) {
                        break;
                    }
                    if (token->kind != Token::Kind::Open) {
                        return std::unexpected(unexpected(*token, "a (version ...) or (lib ...) list"));
                    }
                    auto head = keyword("a list name");
                    if (!head) {
                        return std::unexpected(head.error());
                    }
                    if (head->text == "version") {
                        if (versionSeen || !table.rows.empty()) {
                            return std::unexpected(
                                syntaxError(head->position, versionSeen ? "the version is given more than once" : "the version must precede the rows"));
                        }
                        versionSeen = true;
                        auto value = singleValue("version");
                        if (!value) {
                            return std::unexpected(value.error());
                        }
                        table.version = parseVersion(*value);
                    } else if (head->text == "lib") {
                        positions.push_back(token->position);
                        auto row = parseRow(token->position);
                        if (!row) {
                            return std::unexpected(row.error());
                        }
                        table.rows.push_back(std::move(*row));
                    } else {
                        return std::unexpected(syntaxError(head->position, "unknown table member (" + head->text + " ...)"));
                    }
                }
                auto end = _lexer.next();
                if (!end) {
                    return std::unexpected(end.error());
                }
                if (end->kind != Token::Kind::End) {
                    return std::unexpected(syntaxError(end->position, "unexpected text after the table"));
                }
                return std::pair{std::move(table), std::move(positions)};
            }

        private:
            static std::string kindName(libraryTable::Kind kind) { return kind == libraryTable::Kind::Footprint ? "footprint" : "symbol"; }

            static Error unexpected(const Token& token, std::string_view wanted) {
                std::string found;
                switch (token.kind) {
                    case Token::Kind::Open:
                        found = "'('";
                        break;
                    case Token::Kind::Close:
                        found = "')'";
                        break;
                    case Token::Kind::Atom:
                        found = quotedName(token.text);
                        break;
                    case Token::Kind::End:
                        found = "the end of the text";
                        break;
                }
                return syntaxError(token.position, "expected " + std::string(wanted) + ", found " + found);
            }

            Result<void> expectOpen(std::string_view wanted) {
                auto token = _lexer.next();
                if (!token) {
                    return std::unexpected(token.error());
                }
                if (token->kind != Token::Kind::Open) {
                    return std::unexpected(unexpected(*token, wanted));
                }
                return {};
            }

            Result<void> expectClose(std::string_view what) {
                auto token = _lexer.next();
                if (!token) {
                    return std::unexpected(token.error());
                }
                if (token->kind != Token::Kind::Close) {
                    return std::unexpected(unexpected(*token, "')' to end " + std::string(what)));
                }
                return {};
            }

            /// An unquoted atom naming a list.
            Result<Token> keyword(std::string_view what) {
                auto token = _lexer.next();
                if (!token) {
                    return std::unexpected(token.error());
                }
                if (token->kind != Token::Kind::Atom || token->quoted) {
                    return std::unexpected(unexpected(*token, what));
                }
                return token;
            }

            /// The one atom of `(head VALUE)`, after the head, and the closing parenthesis.
            Result<std::string> singleValue(std::string_view head) {
                auto token = _lexer.next();
                if (!token) {
                    return std::unexpected(token.error());
                }
                if (token->kind != Token::Kind::Atom) {
                    return std::unexpected(unexpected(*token, "the value of (" + std::string(head) + " ...)"));
                }
                if (auto close = expectClose("(" + std::string(head) + " ...)"); !close) {
                    return std::unexpected(close.error());
                }
                return std::move(token->text);
            }

            Result<libraryTable::Row> parseRow(Position start) {
                libraryTable::Row row;
                bool empty = true;
                while (true) {
                    auto token = _lexer.next();
                    if (!token) {
                        return std::unexpected(token.error());
                    }
                    if (token->kind == Token::Kind::Close) {
                        break;
                    }
                    if (token->kind != Token::Kind::Open) {
                        return std::unexpected(unexpected(*token, "a row member list"));
                    }
                    empty = false;
                    auto head = keyword("a row member name");
                    if (!head) {
                        return std::unexpected(head.error());
                    }
                    const std::string& name = head->text;
                    if (name == "hidden" || name == "disabled") {
                        if (auto close = expectClose("(" + name + ")"); !close) {
                            return std::unexpected(close.error());
                        }
                        (name == "hidden" ? row.hidden : row.disabled) = true;
                        continue;
                    }
                    if (name != "name" && name != "type" && name != "uri" && name != "options" && name != "descr") {
                        return std::unexpected(syntaxError(head->position, "unknown row member (" + name + " ...)"));
                    }
                    auto value = singleValue(name);
                    if (!value) {
                        return std::unexpected(value.error());
                    }
                    // A repeated property replaces the earlier one.
                    if (name == "name") {
                        row.name = std::move(*value);
                    } else if (name == "type") {
                        row.type = std::move(*value);
                    } else if (name == "uri") {
                        row.uri = std::move(*value);
                    } else if (name == "options") {
                        row.options = std::move(*value);
                    } else {
                        row.description = std::move(*value);
                    }
                }
                if (empty) {
                    return std::unexpected(syntaxError(start, "a (lib) row must have at least one member"));
                }
                return row;
            }

            Lexer _lexer;
            libraryTable::Kind _kind;
        };

        std::string rowLabel(const LibraryTable& table, std::size_t index) {
            std::string label = std::string(libraryTable::rootRecord(table.kind())) + "/lib[" + std::to_string(index) + "]";
            if (table.rows()[index].name) {
                label += " (" + quotedName(*table.rows()[index].name) + ")";
            }
            return label;
        }

        /// Problems with required properties and duplicate nicknames, located by
        /// `where(index)`.
        template <class Where>
        std::vector<Error> rowProblems(const LibraryTable& table, Where where) {
            std::vector<Error> problems;
            std::map<std::string, std::size_t, std::less<>> seen;
            for (std::size_t i = 0; i < table.rows().size(); ++i) {
                const auto& row = table.rows()[i];
                for (const auto& [value, property] : {std::pair{&row.name, "name"}, std::pair{&row.type, "type"}, std::pair{&row.uri, "uri"}}) {
                    if (!*value) {
                        problems.push_back(Error{ErrorCode::MissingRequiredField, where(i) + ": the row has no (" + std::string(property) + " ...)"});
                    }
                }
                if (!row.name) {
                    continue;
                }
                if (const auto [it, inserted] = seen.try_emplace(*row.name, i); !inserted) {
                    problems.push_back(Error{
                        ErrorCode::DuplicateEntry, where(i) + ": library nickname " + quotedName(*row.name) + " is already defined by " + where(it->second)});
                }
            }
            return problems;
        }

    }  // namespace

    Result<ReadResult<LibraryTable>> LibraryTable::parse(std::string_view text, libraryTable::Kind kind, const ReadOptions& options) {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);  // UTF-8 byte-order mark
        }
        if (!detail::isValidUtf8(text)) {
            return std::unexpected(Error{ErrorCode::InvalidEncoding, location(invalidUtf8Position(text)) + ": text is not valid UTF-8"});
        }
        auto parsed = TableParser(text, kind).run();
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        auto& [content, positions] = *parsed;
        LibraryTable table(std::move(content));
        auto problems = rowProblems(table, [&](std::size_t i) { return location(positions[i]); });
        if (!problems.empty() && options.validation == Validation::Strict) {
            return std::unexpected(std::move(problems.front()));
        }
        return ReadResult<LibraryTable>{std::move(table), std::move(problems)};
    }

    Result<LibraryTable> LibraryTable::parse(std::string_view text, libraryTable::Kind kind) {
        auto result = LibraryTable::parse(text, kind, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<LibraryTable>> LibraryTable::read(const std::filesystem::path& path, libraryTable::Kind kind, const ReadOptions& options) {
        auto text = detail::readFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = LibraryTable::parse(*text, kind, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<LibraryTable> LibraryTable::read(const std::filesystem::path& path, libraryTable::Kind kind) {
        auto result = LibraryTable::read(path, kind, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing ----------------------------------------------------------------------------

    namespace {

        std::string quote(std::string_view text) {
            std::string out = "\"";
            for (const char c : text) {
                switch (c) {
                    case '\\':
                        out += "\\\\";
                        break;
                    case '"':
                        out += "\\\"";
                        break;
                    case '\n':
                        out += "\\n";
                        break;
                    case '\r':
                        out += "\\r";
                        break;
                    default:
                        out += c;
                        break;
                }
            }
            out += '"';
            return out;
        }

        std::optional<Error> versionProblem(const LibraryTable& table, bool allowDowngrade) {
            if (table.version() && *table.version() > libraryTable::versions::current && !allowDowngrade) {
                return Error{
                    ErrorCode::UnsupportedVersion, std::string(libraryTable::rootRecord(table.kind())) + "/version: version " +
                                                       std::to_string(*table.version()) + " is newer than the newest supported version " +
                                                       std::to_string(libraryTable::versions::current) + "; writing would discard information"};
            }
            return std::nullopt;
        }

        std::vector<Error> strictProblems(const LibraryTable& table) {
            auto problems = rowProblems(table, [&](std::size_t i) { return rowLabel(table, i); });
            for (std::size_t i = 0; i < table.rows().size(); ++i) {
                const auto& name = table.rows()[i].name;
                if (name && !libraryTable::isCanonicalNickname(*name)) {
                    problems.push_back(Error{
                        ErrorCode::InvalidValue, rowLabel(table, i) + ": a library nickname must be nonempty and must not "
                                                                      "contain ':'"});
                }
            }
            return problems;
        }

        std::optional<Error> encodingProblem(const LibraryTable& table) {
            for (std::size_t i = 0; i < table.rows().size(); ++i) {
                const auto& row = table.rows()[i];
                for (const auto* value : {&row.name, &row.type, &row.uri}) {
                    if (*value && !detail::isValidUtf8(**value)) {
                        return Error{ErrorCode::InvalidEncoding, rowLabel(table, i) + ": text is not valid UTF-8"};
                    }
                }
                if (!detail::isValidUtf8(row.options) || !detail::isValidUtf8(row.description)) {
                    return Error{ErrorCode::InvalidEncoding, rowLabel(table, i) + ": text is not valid UTF-8"};
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Result<std::string> LibraryTable::serialize(const WriteOptions& options) const {
        const auto& table = *this;
        if (auto error = versionProblem(table, options.allowVersionDowngrade)) {
            return std::unexpected(*error);
        }
        if (auto error = encodingProblem(table)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            if (auto problems = strictProblems(table); !problems.empty()) {
                return std::unexpected(std::move(problems.front()));
            }
        }
        std::string text = "(" + std::string(libraryTable::rootRecord(table.kind())) + "\n";
        text += "  (version " + std::to_string(libraryTable::versions::current) + ")\n";
        // One row member per line, so that an edit to a row changes only its line.
        for (const auto& row : table.rows()) {
            text += "  (lib\n";
            if (row.name) {
                text += "    (name " + quote(*row.name) + ")\n";
            }
            if (row.type) {
                text += "    (type " + quote(libraryTable::canonicalType(table.kind(), *row.type)) + ")\n";
            }
            if (row.uri) {
                std::string uri = *row.uri;
                std::ranges::replace(uri, '\\', '/');
                text += "    (uri " + quote(uri) + ")\n";
            }
            text += "    (options " + quote(row.options) + ")\n";
            text += "    (descr " + quote(row.description) + ")\n";
            if (row.disabled) {
                text += "    (disabled)\n";
            }
            if (row.hidden) {
                text += "    (hidden)\n";
            }
            text += "  )\n";
        }
        text += ")\n";
        return text;
    }

    Result<void> LibraryTable::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& table = *this;
        auto text = table.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existingVersion = [&table](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = LibraryTable::read(p, table.kind(), ReadOptions{.validation = Validation::Lenient});
            return existing ? existing->value.version() : std::nullopt;
        };
        if (auto error = detail::existingVersionProblem(path, "library table", "format", libraryTable::versions::current, options.allowVersionDowngrade,
                                                        existingVersion)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written = detail::layout::preservingText(
            path, std::move(*text), options, detail::layout::libraryTableSyntax(),
            detail::layout::lenientReader([kind = table.kind()](std::string_view t, const ReadOptions& o) { return LibraryTable::parse(t, kind, o); }));
        auto saved = detail::writeFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    std::vector<Error> LibraryTable::validate() const {
        const auto& table = *this;
        std::vector<Error> problems;
        if (auto error = versionProblem(table, false)) {
            problems.push_back(*error);
        }
        if (auto error = encodingProblem(table)) {
            problems.push_back(*error);
        }
        auto rows = strictProblems(table);
        problems.insert(problems.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
        return problems;
    }

    // --- resolution ----------------------------------------------------------------------------

    namespace {

        /// The libraries of one scope, in first-appearance order.
        struct ScopeLibraries {
            std::vector<libraryTable::ResolvedLibrary> libraries;
            std::map<std::string, std::size_t, std::less<>> index;
        };

        /// Resolves the rows of tables, those of nested tables included.
        class Resolver {
        public:
            Resolver(libraryTable::Kind kind, const libraryTable::ResolveOptions& options, std::map<std::string, std::string> variables)
                : _kind(kind), _options(options), _variables(std::move(variables)) {}

            std::vector<Error> takeDiagnostics() { return std::move(_diagnostics); }

            /// Add the libraries of the table at `path`, and of the tables it
            /// includes, to `out`.
            std::optional<Error> load(const fs::path& path, libraryTable::Scope scope, bool hidden, ScopeLibraries& out) {
                std::error_code ec;
                fs::path identity = fs::weakly_canonical(path, ec);
                if (ec) {
                    identity = fs::absolute(path, ec);
                }
                if (std::ranges::find(_stack, identity) != _stack.end()) {
                    std::string cycle;
                    for (auto it = std::ranges::find(_stack, identity); it != _stack.end(); ++it) {
                        cycle += quoted(*it) + " -> ";
                    }
                    return problem(Error{ErrorCode::InvalidValue, "nested library tables form a cycle: " + cycle + quoted(identity)});
                }
                auto table = LibraryTable::read(path, _kind, ReadOptions{.validation = _options.validation});
                if (!table) {
                    return problem(table.error());
                }
                for (auto& diagnostic : table->diagnostics) {
                    _diagnostics.push_back(Error{diagnostic.code, quoted(path) + ": " + diagnostic.message});
                }
                _stack.push_back(identity);
                auto result = addRows(path, table->value, scope, hidden, out);
                _stack.pop_back();
                return result;
            }

        private:
            std::optional<Error> problem(Error error) {
                if (_options.validation == Validation::Strict) {
                    return error;
                }
                _diagnostics.push_back(std::move(error));
                return std::nullopt;
            }

            std::optional<Error> addRows(const fs::path& path, const LibraryTable& table, libraryTable::Scope scope, bool hidden, ScopeLibraries& out) {
                for (const auto& row : table.rows()) {
                    // A row without these was reported when the table was read.
                    if (!row.name || !row.type || !row.uri) {
                        continue;
                    }
                    auto uri = libraryTable::expandUri(*row.uri, _variables, _options.useEnvironment, _options.fallbackName);
                    const auto backend = libraryTable::backend(_kind, *row.type);
                    if (backend == libraryTable::Backend::Table) {
                        if (row.disabled) {
                            continue;
                        }
                        if (!uri.unresolved.empty()) {
                            if (auto error = problem(Error{
                                    ErrorCode::InvalidValue, quoted(path) + ": nested table " + quotedName(*row.name) + ": URI " + quotedName(*row.uri) +
                                                                 " uses undefined variable " + quotedName(uri.unresolved.front())})) {
                                return error;
                            }
                            continue;
                        }
                        fs::path nested = fromUtf8(uri.text);
                        if (nested.is_relative()) {
                            nested = path.parent_path() / nested;
                        }
                        if (auto error = load(nested, scope, hidden || row.hidden, out)) {
                            return error;
                        }
                        continue;
                    }
                    libraryTable::ResolvedLibrary library{
                        .row = row,
                        .uri = std::move(uri),
                        .scope = scope,
                        .table = path,
                        .hidden = hidden || row.hidden,
                        .availability = libraryTable::Availability::Available};
                    if (row.disabled) {
                        library.availability = libraryTable::Availability::Disabled;
                    } else if (backend != libraryTable::Backend::KiCad) {
                        library.availability = libraryTable::Availability::UnsupportedType;
                    } else if (!library.uri.unresolved.empty()) {
                        library.availability = libraryTable::Availability::UnresolvedVariable;
                    }
                    if (const auto it = out.index.find(*row.name); it != out.index.end()) {
                        auto& earlier = out.libraries[it->second];
                        if (auto error = problem(Error{
                                ErrorCode::DuplicateEntry, quoted(path) + ": library nickname " + quotedName(*row.name) + " is already defined in " +
                                                               quoted(earlier.table) + "; the later definition is used"})) {
                            return error;
                        }
                        earlier = std::move(library);
                        continue;
                    }
                    out.index.emplace(*row.name, out.libraries.size());
                    out.libraries.push_back(std::move(library));
                }
                return std::nullopt;
            }

            libraryTable::Kind _kind;
            const libraryTable::ResolveOptions& _options;
            std::map<std::string, std::string> _variables;
            std::vector<fs::path> _stack;
            std::vector<Error> _diagnostics;
        };

    }  // namespace

    Result<ReadResult<libraryTable::ResolvedLibraries>> LibraryTable::resolve(libraryTable::Kind kind, const std::optional<std::filesystem::path>& globalTable,
                                                                              const std::optional<std::filesystem::path>& projectTable,
                                                                              const libraryTable::ResolveOptions& options) {
        auto variables = options.variables;
        if (projectTable && !variables.contains("KIPRJMOD")) {
            std::error_code ec;
            const auto directory = fs::absolute(projectTable->parent_path(), ec);
            variables.emplace("KIPRJMOD", toGenericUtf8(ec ? projectTable->parent_path() : directory));
        }
        Resolver resolver(kind, options, std::move(variables));
        ScopeLibraries global;
        ScopeLibraries project;
        if (globalTable) {
            if (auto error = resolver.load(*globalTable, libraryTable::Scope::Global, false, global)) {
                return std::unexpected(*error);
            }
        }
        if (projectTable) {
            if (auto error = resolver.load(*projectTable, libraryTable::Scope::Project, false, project)) {
                return std::unexpected(*error);
            }
        }
        // A project library masks the global one with its nickname, in place.
        libraryTable::ResolvedLibraries result{std::move(global.libraries)};
        for (auto& library : project.libraries) {
            if (const auto it = global.index.find(library.nickname()); it != global.index.end()) {
                result.libraries[it->second] = std::move(library);
            } else {
                result.libraries.push_back(std::move(library));
            }
        }
        return ReadResult<libraryTable::ResolvedLibraries>{std::move(result), resolver.takeDiagnostics()};
    }

}  // namespace qicad

namespace qicad::detail::layout {

    std::optional<SpanNode> libraryTableSpans(std::string_view text) {
        if (!isValidUtf8(text)) {
            return std::nullopt;
        }
        Lexer lexer(text);
        std::vector<SpanNode> stack(1);
        stack.back().kind = Kind::Container;
        stack.back().key = "#document";
        bool expectHead = false;
        while (true) {
            auto token = lexer.next();
            if (!token) {
                return std::nullopt;
            }
            if (token->kind == Token::Kind::End) {
                break;
            }
            if (token->kind == Token::Kind::Open) {
                SpanNode list;
                list.kind = Kind::Container;
                list.begin = token->begin;
                list.openEnd = token->end;
                list.key = list.group = "(";
                stack.push_back(std::move(list));
                expectHead = true;
                continue;
            }
            const bool head = std::exchange(expectHead, false);
            if (token->kind == Token::Kind::Close) {
                if (stack.size() < 2) {
                    return std::nullopt;
                }
                SpanNode done = std::move(stack.back());
                stack.pop_back();
                done.closeBegin = token->begin;
                done.end = token->end;
                stack.back().children.push_back(std::move(done));
                continue;
            }
            if (stack.size() < 2) {
                return std::nullopt;  // an atom outside the table
            }
            if (head && !token->quoted) {
                stack.back().openEnd = token->end;
                stack.back().key = stack.back().group = "(" + token->text;
                continue;
            }
            SpanNode atom;
            atom.begin = token->begin;
            atom.end = token->end;
            atom.key = (token->quoted ? "\"" : "") + token->text;
            atom.group = "#atom";
            double value = 0;
            if (!token->quoted && sexpr::isNumber(token->text)) {
                const auto [ptr, ec] = std::from_chars(token->text.data(), token->text.data() + token->text.size(), value);
                if (ec == std::errc{} && ptr == token->text.data() + token->text.size()) {
                    atom.number = value;  // compared by value, whatever the spelling
                    atom.key = "n";
                }
            }
            stack.back().children.push_back(std::move(atom));
        }
        if (stack.size() != 1) {
            return std::nullopt;
        }
        stack.front().end = stack.front().closeBegin = text.size();
        return std::move(stack.front());
    }

}  // namespace qicad::detail::layout
