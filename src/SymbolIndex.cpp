/// @file
/// The SQLite symbol index: see SymbolLibrary::generateSymbolIndex and
/// SymbolLibrary::filterAll.
///
/// Its tables (format 2):
///
///  * `meta (key, value)`: `format` (`1`), `valid` (`1`, or `0` once
///    LibraryManager::install marks it invalid) and `generator`;
///  * `searchPaths (position, path)`: the manager's search paths, in order;
///  * `libraries (id, name, path, directory, modified, size)`: each symbol
///    library, in manager order, with the stamp it had (a directory library's
///    modification time is the latest of it and its members', and its size the
///    number of its members);
///  * `symbols (id, library, name, extends, power, pinCount)`: each library's
///    symbols in name order;
///  * `pins (symbol, number, name)`, in file order, and `fields (symbol, name,
///    value)`, the first of each name: what predicates read of them, from
///    their effective definitions.
///
/// A search translates what it can of its predicate to SQL, and leaves the
/// rest to `qicad_matches(N, id, library, name, extends, power, pinCount)`, a
/// function it registers for the query, which works out the N-th part left
/// over on what the index holds of the symbol.  A conjunction that is not all
/// SQL goes to it whole, with those of its operands before the first that is
/// not as SQL beside it (which the predicate would have worked out first in
/// any case): so the query gives what evaluating the predicate gives, and
/// fails on the symbols it fails on.
#include <sqlite3.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Paths.hpp"
#include "Detail/SymbolIndex.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/SymbolLibrary/Filter.hpp"

namespace fs = std::filesystem;

namespace qicad::detail {

    namespace {

        constexpr std::string_view indexFormat = "2";

        /// An open database, closed when it goes.
        class Database {
        public:
            Database() = default;
            Database(const Database&) = delete;
            Database& operator=(const Database&) = delete;
            ~Database() {
                if (_db != nullptr) {
                    sqlite3_close_v2(_db);
                }
            }

            /// Opens `path` with `flags`; false when it cannot be.
            bool open(const fs::path& path, int flags) {
                if (sqlite3_open_v2(toUtf8(path).c_str(), &_db, flags, nullptr) != SQLITE_OK) {
                    return false;
                }
                sqlite3_busy_timeout(_db, 2000);
                return true;
            }

            [[nodiscard]] sqlite3* get() const noexcept { return _db; }

            /// Runs `sql`, which takes no parameters; false on failure.
            bool run(const char* sql) const { return sqlite3_exec(_db, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }

            [[nodiscard]] std::string message() const { return _db != nullptr ? sqlite3_errmsg(_db) : "out of memory"; }

        private:
            sqlite3* _db = nullptr;
        };

        /// A prepared statement, finalised when it goes.
        class Statement {
        public:
            Statement(const Database& db, std::string_view sql) {
                if (sqlite3_prepare_v2(db.get(), sql.data(), static_cast<int>(sql.size()), &_statement, nullptr) != SQLITE_OK) {
                    _statement = nullptr;
                }
            }
            Statement(const Statement&) = delete;
            Statement& operator=(const Statement&) = delete;
            ~Statement() { sqlite3_finalize(_statement); }

            [[nodiscard]] bool ok() const noexcept { return _statement != nullptr; }

            void bind(int at, std::string_view text) { sqlite3_bind_text(_statement, at, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT); }
            void bind(int at, std::int64_t value) { sqlite3_bind_int64(_statement, at, value); }
            void bindNull(int at) { sqlite3_bind_null(_statement, at); }

            /// Steps once: SQLITE_ROW, SQLITE_DONE or an error.
            int step() { return sqlite3_step(_statement); }

            /// Ready to run again, unbound.
            void reset() {
                sqlite3_reset(_statement);
                sqlite3_clear_bindings(_statement);
            }

            /// Runs it once more, as bound, and resets it; false on failure.
            bool runAndReset() {
                const int result = sqlite3_step(_statement);
                sqlite3_reset(_statement);
                sqlite3_clear_bindings(_statement);
                return result == SQLITE_DONE;
            }

            [[nodiscard]] std::string text(int column) const {
                const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(_statement, column));
                return data == nullptr ? std::string() : std::string(data, static_cast<std::size_t>(sqlite3_column_bytes(_statement, column)));
            }

            [[nodiscard]] std::int64_t integer(int column) const { return sqlite3_column_int64(_statement, column); }

        private:
            sqlite3_stmt* _statement = nullptr;
        };

        /// A library's stamp: its modification time and size (for a directory,
        /// the latest time of it and its members, and how many members it has).
        std::pair<std::int64_t, std::int64_t> stamp(const fs::path& path, bool directory) {
            std::error_code error;
            const auto time = [&](const fs::path& of) -> std::int64_t {
                std::error_code ec;
                const auto when = fs::last_write_time(of, ec);
                return ec ? 0 : static_cast<std::int64_t>(when.time_since_epoch().count());
            };
            std::int64_t modified = time(path);
            if (!directory) {
                const auto size = fs::file_size(path, error);
                return {modified, error ? -1 : static_cast<std::int64_t>(size)};
            }
            std::int64_t members = 0;
            for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
                ++members;
                // Asked of the path: NTFS listings can give stale times.
                modified = std::max(modified, time(it->path()));
            }
            return {modified, error ? -1 : members};
        }

        /// Whether the open index applies to `libraries`.
        bool applies(const Database& db, const LibraryManager& libraries) {
            {
                Statement meta(db, "SELECT key, value FROM meta");
                if (!meta.ok()) {
                    return false;
                }
                bool format = false;
                bool valid = false;
                while (meta.step() == SQLITE_ROW) {
                    const std::string key = meta.text(0);
                    if (key == "format") {
                        format = meta.text(1) == indexFormat;
                    } else if (key == "valid") {
                        valid = meta.text(1) == "1";
                    }
                }
                if (!format || !valid) {
                    return false;
                }
            }
            {
                Statement paths(db, "SELECT path FROM searchPaths ORDER BY position");
                if (!paths.ok()) {
                    return false;
                }
                std::size_t i = 0;
                const auto& searched = libraries.searchPaths();
                for (; paths.step() == SQLITE_ROW; ++i) {
                    if (i >= searched.size() || paths.text(0) != toUtf8(searched[i])) {
                        return false;
                    }
                }
                if (i != searched.size()) {
                    return false;
                }
            }
            Statement stored(db, "SELECT path, directory, modified, size FROM libraries ORDER BY id");
            if (!stored.ok()) {
                return false;
            }
            const auto found = libraries.symbolLibraries();
            std::size_t i = 0;
            for (; stored.step() == SQLITE_ROW; ++i) {
                if (i >= found.size() || stored.text(0) != toUtf8(found[i].path()) || (stored.integer(1) != 0) != found[i].isDirectory()) {
                    return false;
                }
                if (stamp(found[i].path(), found[i].isDirectory()) != std::pair{stored.integer(2), stored.integer(3)}) {
                    return false;
                }
            }
            return i == found.size();
        }

        using modification::AttributeValueExpression;
        using modification::ConstantExpression;
        using modification::Expression;
        using modification::FieldValueExpression;
        using modification::FunctionApplicationExpression;
        using modification::Value;

        /// The arguments `qicad_matches` takes after its first.
        constexpr std::string_view evaluatedColumns = "s.id, l.name, s.name, s.extends, s.power, s.pinCount";

        /// Translates predicates as the top of this file says.
        class Translator {
        public:
            TranslatedPredicate out;

            /// `expression` as SQL, calling the evaluator for what it must.
            std::string any(const Expression& expression) {
                if (auto sql = pure(expression)) {
                    return *sql;
                }
                // The operands of a conjunction worked out before the first that is not SQL.
                std::vector<std::string> before;
                if (const auto* application = applicationOf(expression, "&&")) {
                    for (const auto& operand : application->arguments) {
                        auto sql = pure(operand);
                        if (!sql) {
                            break;
                        }
                        before.push_back(std::move(*sql));
                    }
                }
                std::string call = std::format("qicad_matches({}, {})", out.evaluated.size(), evaluatedColumns);
                out.evaluated.push_back(expression);
                if (before.empty()) {
                    return call;
                }
                before.push_back(std::move(call));
                return "(" + joined(before, " AND ") + ")";
            }

        private:
            using Bindings = std::vector<std::variant<std::string, std::int64_t>>;

            static std::string joined(const std::vector<std::string>& parts, std::string_view separator) {
                std::string text;
                for (const auto& part : parts) {
                    if (!text.empty()) {
                        text += separator;
                    }
                    text += part;
                }
                return text;
            }

            static const FunctionApplicationExpression* applicationOf(const Expression& expression, std::string_view function = {}) {
                const auto* application = qicad::getIf<Indirect<FunctionApplicationExpression>>(&expression);
                if (application == nullptr || (!function.empty() && (*application)->function != function)) {
                    return nullptr;
                }
                return &**application;
            }

            static const Value* constantOf(const Expression& expression) {
                const auto* constant = qicad::getIf<ConstantExpression>(&expression);
                return constant != nullptr ? &constant->value : nullptr;
            }

            static const std::string* textConstant(const Expression& expression) {
                const auto* value = constantOf(expression);
                return value != nullptr ? std::get_if<std::string>(value) : nullptr;
            }

            /// A whole number, exactly, as SQL compares the pin count with.
            static std::optional<std::int64_t> wholeConstant(const Expression& expression) {
                const auto* value = constantOf(expression);
                const auto* number = value != nullptr ? std::get_if<modification::Number>(value) : nullptr;
                if (number == nullptr || !std::isfinite(number->value) || number->value != std::floor(number->value) || std::abs(number->value) > 9.0e15) {
                    return std::nullopt;
                }
                return static_cast<std::int64_t>(number->value);
            }

            /// The attribute `expression` reads of the symbol itself, if it reads one.
            static const std::string* attributeOf(const Expression& expression) {
                const auto* attribute = qicad::getIf<AttributeValueExpression>(&expression);
                return attribute != nullptr && attribute->through.empty() ? &attribute->attribute : nullptr;
            }

            /// The field `expression` reads of the symbol itself, if it reads one.
            static const std::string* fieldOf(const Expression& expression) {
                const auto* field = qicad::getIf<FieldValueExpression>(&expression);
                return field != nullptr && field->through.empty() ? &field->field : nullptr;
            }

            std::string bound(std::string sql, std::initializer_list<std::variant<std::string, std::int64_t>> values) {
                out.bindings.insert(out.bindings.end(), values.begin(), values.end());
                return sql;
            }

            /// `expression` as SQL that is 0 or 1 (never NULL), if it is simple enough.
            std::optional<std::string> pure(const Expression& expression) {
                const std::size_t had = out.bindings.size();
                auto sql = attempt(expression);
                if (!sql) {
                    out.bindings.resize(had);
                }
                return sql;
            }

            std::optional<std::string> attempt(const Expression& expression) {
                if (const auto* value = constantOf(expression)) {
                    if (const auto* truth = std::get_if<bool>(value)) {
                        return *truth ? "1" : "0";
                    }
                    return std::nullopt;
                }
                if (const auto* attribute = attributeOf(expression); attribute != nullptr && *attribute == "power") {
                    return "(s.power = 1)";
                }
                const auto* application = applicationOf(expression);
                if (application == nullptr) {
                    return std::nullopt;
                }
                const std::string& function = application->function;
                const auto& arguments = application->arguments;
                if (function == "&&" || function == "||") {
                    if (arguments.empty()) {
                        return function == "&&" ? "1" : "0";
                    }
                    std::vector<std::string> parts;
                    for (const auto& operand : arguments) {
                        auto sql = pure(operand);
                        if (!sql) {
                            return std::nullopt;
                        }
                        parts.push_back(std::move(*sql));
                    }
                    return "(" + joined(parts, function == "&&" ? " AND " : " OR ") + ")";
                }
                if (function == "!" && arguments.size() == 1) {
                    auto sql = pure(arguments.front());
                    return sql ? std::optional("(NOT " + *sql + ")") : std::nullopt;
                }
                if (arguments.size() != 2) {
                    return std::nullopt;
                }
                if (function == "==" || function == "!=" || function == "===" || function == "!==") {
                    const bool negated = function == "!=" || function == "!==";
                    auto sql = equality(arguments[0], arguments[1]);
                    if (!sql) {
                        sql = equality(arguments[1], arguments[0]);
                    }
                    return sql && negated ? std::optional("(NOT " + *sql + ")") : sql;
                }
                if (function == "<" || function == "<=" || function == ">" || function == ">=") {
                    const auto* left = attributeOf(arguments[0]);
                    const auto* right = attributeOf(arguments[1]);
                    if (left != nullptr && *left == "pinCount") {
                        if (const auto count = wholeConstant(arguments[1])) {
                            return bound("(s.pinCount " + function + " ?)", {*count});
                        }
                    }
                    if (right != nullptr && *right == "pinCount") {
                        if (const auto count = wholeConstant(arguments[0])) {
                            return bound("(? " + function + " s.pinCount)", {*count});
                        }
                    }
                    return std::nullopt;
                }
                if (function == "contains") {
                    const auto* attribute = attributeOf(arguments[0]);
                    const auto* text = textConstant(arguments[1]);
                    if (attribute != nullptr && text != nullptr && (*attribute == "pinNames" || *attribute == "pinNumbers")) {
                        const std::string column = *attribute == "pinNames" ? "name" : "number";
                        return bound("(s.id IN (SELECT symbol FROM pins WHERE " + column + " = ?))", {*text});
                    }
                }
                return std::nullopt;
            }

            /// `value == constant` as SQL, if simple enough.
            std::optional<std::string> equality(const Expression& value, const Expression& constant) {
                const Value* wanted = constantOf(constant);
                if (wanted == nullptr) {
                    return std::nullopt;
                }
                const auto* text = std::get_if<std::string>(wanted);
                if (const auto* field = fieldOf(value)) {
                    if (text == nullptr) {
                        return std::nullopt;
                    }
                    // A field the symbol does not have reads as the empty string.
                    if (text->empty()) {
                        return bound("(s.id NOT IN (SELECT symbol FROM fields WHERE name = ? AND value <> ''))", {*field});
                    }
                    return bound("(s.id IN (SELECT symbol FROM fields WHERE name = ? AND value = ?))", {*field, *text});
                }
                if (const auto* attribute = attributeOf(value)) {
                    if (text != nullptr && *attribute == "library") {
                        return bound("(l.name = ?)", {*text});
                    }
                    if (text != nullptr && *attribute == "name") {
                        return bound("(s.name = ?)", {*text});
                    }
                    if (text != nullptr && *attribute == "symbol") {
                        return bound("((l.name || ':' || s.name) = ?)", {*text});
                    }
                    if (*attribute == "extends") {
                        if (std::holds_alternative<modification::NullValue>(*wanted)) {
                            return "(s.extends IS NULL)";
                        }
                        if (text != nullptr) {
                            return bound("(s.extends IS NOT NULL AND s.extends = ?)", {*text});
                        }
                    }
                    if (*attribute == "power") {
                        if (const auto* truth = std::get_if<bool>(wanted)) {
                            return *truth ? "(s.power = 1)" : "(s.power = 0)";
                        }
                    }
                    if (*attribute == "pinCount") {
                        if (const auto count = wholeConstant(constant)) {
                            return bound("(s.pinCount = ?)", {*count});
                        }
                    }
                    return std::nullopt;
                }
                if (const auto* call = applicationOf(value, "pinName"); call != nullptr && call->arguments.size() == 1 && text != nullptr) {
                    std::optional<std::string> number;
                    if (const auto* written = textConstant(call->arguments.front())) {
                        number = *written;
                    } else if (const auto whole = wholeConstant(call->arguments.front())) {
                        number = std::to_string(*whole);
                    }
                    if (number) {
                        return bound("(COALESCE((SELECT name FROM pins WHERE symbol = s.id AND number = ? ORDER BY rowid LIMIT 1), '') = ?)",
                                     {*number, *text});
                    }
                }
                return std::nullopt;
            }
        };

        /// What `qicad_matches` works with during one query.
        struct Evaluation {
            const Database* db = nullptr;
            std::vector<modification::Test> tests;
            std::unique_ptr<Statement> pins;
            std::unique_ptr<Statement> fields;
            std::int64_t loaded = -1;
            SymbolFacts facts;
            /// The failure of the first symbol (by its place in the index) a test failed on.
            std::optional<std::pair<std::int64_t, Error>> failure;
            std::optional<Error> broken;

            /// Reads symbol `id`'s pins and fields, unless they are what was read last.
            bool load(std::int64_t id) {
                if (id == loaded) {
                    return true;
                }
                facts.pins.clear();
                facts.fields.clear();
                pins->bind(1, id);
                while (pins->step() == SQLITE_ROW) {
                    facts.pins.emplace_back(pins->text(0), pins->text(1));
                }
                pins->reset();
                fields->bind(1, id);
                while (fields->step() == SQLITE_ROW) {
                    facts.fields.emplace_back(fields->text(0), fields->text(1));
                }
                fields->reset();
                loaded = id;
                return true;
            }
        };

        void matchesFunction(sqlite3_context* context, int count, sqlite3_value** arguments) {
            auto& evaluation = *static_cast<Evaluation*>(sqlite3_user_data(context));
            const auto text = [&](int at) {
                const auto* data = reinterpret_cast<const char*>(sqlite3_value_text(arguments[at]));
                return data == nullptr ? std::string() : std::string(data, static_cast<std::size_t>(sqlite3_value_bytes(arguments[at])));
            };
            const auto which = count == 7 ? sqlite3_value_int64(arguments[0]) : -1;
            if (which < 0 || static_cast<std::size_t>(which) >= evaluation.tests.size()) {
                sqlite3_result_error(context, "qicad_matches: no such test", -1);
                return;
            }
            const std::int64_t id = sqlite3_value_int64(arguments[1]);
            evaluation.load(id);
            evaluation.facts.library = text(2);
            evaluation.facts.name = text(3);
            evaluation.facts.extends = sqlite3_value_type(arguments[4]) == SQLITE_NULL ? std::nullopt : std::optional(text(4));
            evaluation.facts.power = sqlite3_value_int64(arguments[5]) != 0;
            evaluation.facts.pinCount = sqlite3_value_int64(arguments[6]);
            auto passed = passes(evaluation.tests[static_cast<std::size_t>(which)], evaluation.facts);
            if (!passed) {
                // Kept, so that the search fails on the first symbol a test fails on, as reading would.
                if (!evaluation.failure || id < evaluation.failure->first) {
                    evaluation.failure = std::pair{id, std::move(passed.error())};
                }
                sqlite3_result_int(context, 0);
                return;
            }
            sqlite3_result_int(context, *passed ? 1 : 0);
        }

        Error ioError(const fs::path& path, std::string_view what, const Database& db) {
            return Error{ErrorCode::IoError, "the symbol index " + quoted(path) + " could not be " + std::string(what) + ": " + db.message()};
        }

        constexpr const char* schema = R"sql(
            CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
            CREATE TABLE searchPaths (position INTEGER PRIMARY KEY, path TEXT NOT NULL);
            CREATE TABLE libraries (id INTEGER PRIMARY KEY, name TEXT NOT NULL, path TEXT NOT NULL,
                                    directory INTEGER NOT NULL, modified INTEGER NOT NULL, size INTEGER NOT NULL);
            CREATE TABLE symbols (id INTEGER PRIMARY KEY, library INTEGER NOT NULL REFERENCES libraries (id),
                                  name TEXT NOT NULL, extends TEXT, power INTEGER NOT NULL, pinCount INTEGER NOT NULL);
            CREATE TABLE pins (symbol INTEGER NOT NULL REFERENCES symbols (id), number TEXT NOT NULL, name TEXT NOT NULL);
            CREATE TABLE fields (symbol INTEGER NOT NULL REFERENCES symbols (id), name TEXT NOT NULL, value TEXT NOT NULL);
        )sql";

        constexpr const char* indexes = R"sql(
            CREATE INDEX symbolsByName ON symbols (name);
            CREATE INDEX symbolsByPinCount ON symbols (pinCount);
            CREATE INDEX symbolsByLibrary ON symbols (library);
            CREATE INDEX librariesByName ON libraries (name);
            CREATE INDEX pinsBySymbol ON pins (symbol, number, name);
            CREATE INDEX pinsByName ON pins (name);
            CREATE INDEX fieldsBySymbol ON fields (symbol, name, value);
            CREATE INDEX fieldsByValue ON fields (name, value);
        )sql";

    }  // namespace

    TranslatedPredicate translatePredicate(const modification::Predicate& predicate) {
        Translator translator;
        translator.out.sql = translator.any(predicate);
        return std::move(translator.out);
    }

    std::optional<Result<std::vector<symbolLibrary::FoundSymbol>>> searchSymbolIndex(const fs::path& index, const modification::Predicate& predicate,
                                                                                    const LibraryManager& libraries) {
        std::error_code error;
        if (!fs::is_regular_file(index, error)) {
            return std::nullopt;
        }
        Database db;
        if (!db.open(index, SQLITE_OPEN_READONLY) || !applies(db, libraries)) {
            return std::nullopt;
        }
        const TranslatedPredicate translated = translatePredicate(predicate);
        Evaluation evaluation;
        evaluation.db = &db;
        for (const auto& part : translated.evaluated) {
            auto test = modification::compile(part, symbolLibrary::filterLanguage());
            if (!test) {
                return std::unexpected(std::move(test.error()));
            }
            evaluation.tests.push_back(std::move(*test));
        }
        evaluation.pins = std::make_unique<Statement>(db, "SELECT number, name FROM pins WHERE symbol = ? ORDER BY rowid");
        evaluation.fields = std::make_unique<Statement>(db, "SELECT name, value FROM fields WHERE symbol = ? ORDER BY rowid");
        if (!evaluation.pins->ok() || !evaluation.fields->ok() ||
            sqlite3_create_function_v2(db.get(), "qicad_matches", 7, SQLITE_UTF8, &evaluation, matchesFunction, nullptr, nullptr, nullptr) != SQLITE_OK) {
            return std::nullopt;
        }
        const std::string sql = "SELECT l.name, l.path, s.name FROM symbols s JOIN libraries l ON l.id = s.library WHERE " + translated.sql + " ORDER BY s.id";
        Statement query(db, sql);
        if (!query.ok()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < translated.bindings.size(); ++i) {
            std::visit([&](const auto& value) { query.bind(static_cast<int>(i + 1), value); }, translated.bindings[i]);
        }
        std::vector<symbolLibrary::FoundSymbol> out;
        int result = SQLITE_ROW;
        while ((result = query.step()) == SQLITE_ROW) {
            out.push_back({query.text(0), fromUtf8(query.text(1)), query.text(2)});
        }
        if (evaluation.failure) {
            return std::unexpected(std::move(evaluation.failure->second));
        }
        if (result != SQLITE_DONE) {
            return std::nullopt;
        }
        return out;
    }

    Result<void> writeSymbolIndex(const fs::path& index, const LibraryManager& libraries) {
        std::error_code error;
        if (index.has_parent_path()) {
            fs::create_directories(index.parent_path(), error);
            if (error) {
                return std::unexpected(Error{ErrorCode::IoError, "the directory " + quoted(index.parent_path()) + " could not be made: " + error.message()});
            }
        }
        // Stamped before reading, so that a library changed while it is read
        // makes the index stale rather than wrong.
        const auto found = libraries.symbolLibraries();
        std::vector<std::pair<std::int64_t, std::int64_t>> stamps;
        for (const auto& library : found) {
            stamps.push_back(stamp(library.path(), library.isDirectory()));
        }
        const auto facts = librarySymbolFacts(libraries);

        std::random_device random;
        const fs::path partial = index.parent_path() / (index.filename().string() + ".partial-" + std::to_string(random()));
        const auto discard = [&] {
            std::error_code ignored;
            fs::remove(partial, ignored);
        };
        {
            Database db;
            if (!db.open(partial, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE)) {
                auto failure = ioError(partial, "created", db);
                discard();
                return std::unexpected(std::move(failure));
            }
            // A new file, renamed into place once whole: no journal is needed.
            const bool made = db.run("PRAGMA journal_mode = OFF; PRAGMA synchronous = OFF;") && db.run(schema) && db.run("BEGIN");
            Statement meta(db, "INSERT INTO meta (key, value) VALUES (?, ?)");
            Statement path(db, "INSERT INTO searchPaths (position, path) VALUES (?, ?)");
            Statement library(db, "INSERT INTO libraries (id, name, path, directory, modified, size) VALUES (?, ?, ?, ?, ?, ?)");
            Statement symbol(db, "INSERT INTO symbols (id, library, name, extends, power, pinCount) VALUES (?, ?, ?, ?, ?, ?)");
            Statement pin(db, "INSERT INTO pins (symbol, number, name) VALUES (?, ?, ?)");
            Statement field(db, "INSERT INTO fields (symbol, name, value) VALUES (?, ?, ?)");
            bool ok = made && meta.ok() && path.ok() && library.ok() && symbol.ok() && pin.ok() && field.ok();
            for (const auto& [key, value] : {std::pair<std::string_view, std::string_view>{"format", indexFormat}, {"valid", "1"}, {"generator", "libqicad " QICAD_VERSION}}) {
                meta.bind(1, key);
                meta.bind(2, value);
                ok = ok && meta.runAndReset();
            }
            const auto& searched = libraries.searchPaths();
            for (std::size_t i = 0; ok && i < searched.size(); ++i) {
                path.bind(1, static_cast<std::int64_t>(i));
                path.bind(2, toUtf8(searched[i]));
                ok = path.runAndReset();
            }
            std::int64_t symbolId = 0;
            for (std::size_t i = 0; ok && i < found.size(); ++i) {
                const auto libraryId = static_cast<std::int64_t>(i + 1);
                library.bind(1, libraryId);
                library.bind(2, found[i].name());
                library.bind(3, toUtf8(found[i].path()));
                library.bind(4, std::int64_t{found[i].isDirectory() ? 1 : 0});
                library.bind(5, stamps[i].first);
                library.bind(6, stamps[i].second);
                ok = library.runAndReset();
                for (const auto& each : facts[i]) {
                    if (!ok) {
                        break;
                    }
                    ++symbolId;
                    symbol.bind(1, symbolId);
                    symbol.bind(2, libraryId);
                    symbol.bind(3, each.name);
                    if (each.extends) {
                        symbol.bind(4, *each.extends);
                    } else {
                        symbol.bindNull(4);
                    }
                    symbol.bind(5, std::int64_t{each.power ? 1 : 0});
                    symbol.bind(6, each.pinCount);
                    ok = symbol.runAndReset();
                    for (const auto& [number, name] : each.pins) {
                        pin.bind(1, symbolId);
                        pin.bind(2, number);
                        pin.bind(3, name);
                        ok = ok && pin.runAndReset();
                    }
                    for (const auto& [name, value] : each.fields) {
                        field.bind(1, symbolId);
                        field.bind(2, name);
                        field.bind(3, value);
                        ok = ok && field.runAndReset();
                    }
                }
            }
            ok = ok && db.run(indexes) && db.run("COMMIT");
            if (!ok) {
                auto failure = ioError(partial, "written", db);
                discard();
                return std::unexpected(std::move(failure));
            }
        }
        fs::rename(partial, index, error);
        if (error) {
            discard();
            return std::unexpected(Error{ErrorCode::IoError, "the symbol index " + quoted(index) + " could not be put in place: " + error.message()});
        }
        return {};
    }

    void invalidateSymbolIndex(const fs::path& index) {
        std::error_code error;
        if (!fs::exists(index, error)) {
            return;
        }
        {
            Database db;
            if (db.open(index, SQLITE_OPEN_READWRITE) && db.run("UPDATE meta SET value = '0' WHERE key = 'valid'")) {
                return;
            }
        }
        // What cannot be marked must not be believed.
        fs::remove(index, error);
    }

}  // namespace qicad::detail
