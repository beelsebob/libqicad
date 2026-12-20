/// @file
/// Database library descriptors (.kicad_dbl): model helpers, reading, writing
/// and validation.
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Files.hpp"
#include "Detail/Layout.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Writer.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DatabaseLibrary/Connection.hpp"
#include "QiCad/DatabaseLibrary/TableMapping.hpp"

namespace qicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::string_view extension = ".kicad_dbl";

        /// The version-0 field names whose columns became table properties.
        constexpr std::string_view legacyDescriptionField = "ki_description";
        constexpr std::string_view legacyFootprintFiltersField = "ki_fp_filters";

        /// Every table whose nonempty name repeats an earlier table's, as the JSON
        /// Pointer of its name and a message naming the earlier table.
        std::vector<std::pair<std::string, std::string>> duplicateNames(const std::vector<databaseLibrary::TableMapping>& tables) {
            std::vector<std::pair<std::string, std::string>> duplicates;
            std::map<std::string_view, std::size_t> seen;
            for (std::size_t i = 0; i < tables.size(); ++i) {
                if (tables[i].name.empty()) {
                    continue;
                }
                const auto [it, inserted] = seen.emplace(tables[i].name, i);
                if (!inserted) {
                    duplicates.emplace_back(childPath(indexPath("/libraries", i), "name"),
                                            "sub-library name \"" + tables[i].name + "\" is already used by /libraries/" + std::to_string(it->second) +
                                                ", so their symbol identities are ambiguous");
                }
            }
            return duplicates;
        }

        /// `text` with every `${CWD}` replaced by the directory of the descriptor at `descriptorPath`.
        Result<std::string> inDirectoryOf(const fs::path& descriptorPath, std::string_view text) {
            if (!descriptorPath.is_absolute()) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, quoted(descriptorPath) + ": the descriptor path must be absolute to resolve ${CWD}"});
            }
            fs::path directory = descriptorPath.lexically_normal().parent_path();
            // No trailing separator, except for a root directory, which is nothing but one.
            while (directory.has_relative_path() && !directory.has_filename()) {
                directory = directory.parent_path();
            }
            constexpr std::string_view variable = "${CWD}";
            const std::string replacement = directory.string();
            std::string out;
            std::size_t start = 0;
            for (std::size_t at = text.find(variable); at != std::string_view::npos; at = text.find(variable, start)) {
                out.append(text.substr(start, at - start));
                out += replacement;
                start = at + variable.size();
            }
            out.append(text.substr(start));
            return out;
        }

    }  // namespace

    // --- model ---------------------------------------------------------------------

    Result<std::string> databaseLibrary::Source::resolvedConnectionString(const std::filesystem::path& descriptorPath) const {
        return inDirectoryOf(descriptorPath, connectionString ? std::string_view(*connectionString) : std::string_view());
    }

    Result<std::filesystem::path> databaseLibrary::Source::resolvedPath(const std::filesystem::path& descriptorPath) const {
        if (!isFile()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "a source of type \"" + typeOrDefault() + "\" is not a database file"});
        }
        if (!path || path->empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the source gives no path to its database file"});
        }
        auto resolved = inDirectoryOf(descriptorPath, *path);
        if (!resolved) {
            return std::unexpected(std::move(resolved.error()));
        }
        return std::filesystem::path(*resolved);
    }

    std::optional<databaseLibrary::SourceType> databaseLibrary::Source::knownType() const noexcept {
        if (!type || *type == "odbc") {
            return SourceType::Odbc;
        }
        if (*type == "sqlite") {
            return SourceType::Sqlite;
        }
        if (*type == "access") {
            return SourceType::Access;
        }
        return std::nullopt;
    }

    bool databaseLibrary::TableMapping::applies(const databaseLibrary::FieldMapping& field) const noexcept {
        return !(field.name == "Footprint" && field.column == footprints);
    }

    const databaseLibrary::TableMapping* DatabaseLibrary::findTable(std::string_view tableName) const noexcept {
        for (const auto& table : libraries()) {
            if (table.name == tableName) {
                return &table;
            }
        }
        return nullptr;
    }

    std::vector<std::string> databaseLibrary::splitList(std::string_view value) {
        std::vector<std::string> items;
        std::size_t start = 0;
        while (start <= value.size()) {
            const std::size_t end = std::min(value.find_first_of(";\t\r\n", start), value.size());
            if (end > start) {
                items.emplace_back(value.substr(start, end - start));
            }
            start = end + 1;
        }
        return items;
    }

    std::string databaseLibrary::sanitizeKey(std::string_view key) {
        std::string out(key);
        for (char& ch : out) {
            switch (ch) {
                case '<':
                case '>':
                case '"':
                case '\\':
                case ':':
                case '\t':
                case '\n':
                case '\r':
                    ch = '_';
                    break;
                default:
                    break;
            }
        }
        return out;
    }

    std::string databaseSymbolName(const DatabaseLibrary& library, const databaseLibrary::TableMapping& table, std::string_view key) {
        if (library.globallyUniqueKeys().value_or(false)) {
            return databaseLibrary::sanitizeKey(key);
        }
        return table.name + "/" + databaseLibrary::sanitizeKey(key);
    }

    std::vector<Error> databaseMappingProblems(const DatabaseLibrary& library) {
        std::vector<Error> problems;
        const auto require = [&](const std::string& value, const std::string& path, std::string_view what) {
            if (value.empty()) {
                problems.push_back(Error{ErrorCode::MissingRequiredField, path + ": " + std::string(what) + " is empty"});
            }
        };
        for (std::size_t i = 0; i < library.libraries().size(); ++i) {
            const auto& table = library.libraries()[i];
            const std::string path = indexPath("/libraries", i);
            require(table.name, childPath(path, "name"), "sub-library name");
            require(table.table, childPath(path, "table"), "database table name");
            require(table.key, childPath(path, "key"), "key column");
            require(table.symbols, childPath(path, "symbols"), "symbols column");
            require(table.footprints, childPath(path, "footprints"), "footprints column");
            for (std::size_t k = 0; k < table.fields.size(); ++k) {
                const auto& field = table.fields[k];
                const std::string fieldPath = indexPath(childPath(path, "fields"), k);
                require(field.column, childPath(fieldPath, "column"), "field column");
                require(field.name, childPath(fieldPath, "name"), "field name");
            }
        }
        for (const auto& [path, message] : duplicateNames(library.libraries())) {
            problems.push_back(Error{ErrorCode::DuplicateEntry, path + ": " + message});
        }
        return problems;
    }

    // --- reading -------------------------------------------------------------------

    namespace {

        const StringParser anyString{};
        const BoolParser boolean{};
        const IntegerParser integer{};

        /// Read an optional member into a value that keeps its default when the
        /// member is absent (or, leniently, rejected).
        template <class T, class P>
        void readMember(ObjectReader& r, std::string_view key, T& out, const P& parser) {
            std::optional<T> value;
            r.optional(key, value, parser);
            if (value) {
                out = std::move(*value);
            }
        }

        const auto sourceRecord = objectOf<databaseLibrary::Source>([](ObjectReader& r, databaseLibrary::Source& v) {
            r.optional("type", v.type, anyString);
            r.optional("path", v.path, anyString);
            r.optional("dsn", v.dsn, anyString);
            r.optional("username", v.username, anyString);
            r.optional("password", v.password, anyString);
            r.optional("connection_string", v.connectionString, anyString);
            r.optional("timeout_seconds", v.timeoutSeconds, integer);
        });

        const auto cacheRecord = objectOf<databaseLibrary::Cache>([](ObjectReader& r, databaseLibrary::Cache& v) {
            r.optional("max_size", v.maxSize, integer);
            r.optional("max_age", v.maxAge, integer);
        });

        const auto propertiesRecord = objectOf<databaseLibrary::Properties>([](ObjectReader& r, databaseLibrary::Properties& v) {
            r.optional("description", v.description, anyString);
            r.optional("footprint_filters", v.footprintFilters, anyString);
            r.optional("keywords", v.keywords, anyString);
            r.optional("exclude_from_sim", v.excludeFromSimulation, anyString);
            r.optional("exclude_from_bom", v.excludeFromBom, anyString);
            r.optional("exclude_from_board", v.excludeFromBoard, anyString);
        });

        const auto fieldRecord = objectOf<databaseLibrary::FieldMapping>([](ObjectReader& r, databaseLibrary::FieldMapping& v) {
            readMember(r, "column", v.column, anyString);
            readMember(r, "name", v.name, anyString);
            r.optional("visible_on_add", v.visibleOnAdd, boolean);
            r.optional("visible_in_chooser", v.visibleInChooser, boolean);
            r.optional("show_name", v.showName, boolean);
            r.optional("inherit_properties", v.inheritProperties, boolean);
        });

        const auto tableRecord = objectOf<databaseLibrary::TableMapping>([](ObjectReader& r, databaseLibrary::TableMapping& v) {
            readMember(r, "name", v.name, anyString);
            readMember(r, "table", v.table, anyString);
            readMember(r, "key", v.key, anyString);
            readMember(r, "symbols", v.symbols, anyString);
            readMember(r, "footprints", v.footprints, anyString);
            r.optional("pins", v.pins, anyString);
            readMember(r, "properties", v.properties, propertiesRecord);
            readMember(r, "fields", v.fields, arrayOf(fieldRecord));
        });

        /// `meta`: a required non-negative integer version and an advisory filename.
        /// A newer version is read (its unknown material is kept like any other) and
        /// marked (isNewerVersion(), and a diagnostic in lenient mode); it is the
        /// writer that refuses it.
        void readMetadata(ParseContext& ctx, const Json& metadata, databaseLibrary::Content& out) {
            ObjectReader m(ctx, metadata, "/meta");
            m.required("version", out.version, IntegerParser{.min = 0, .max = std::nullopt});
            m.optional("filename", out.filename, anyString);
            if (ctx.failed()) {
                return;
            }
            if (ctx.lenient() && out.version > databaseLibrary::versions::current) {
                ctx.report(ErrorCode::UnsupportedVersion, "/meta/version",
                           "schema version " + std::to_string(out.version) + " is newer than the newest supported version " +
                               std::to_string(databaseLibrary::versions::current));
            }
            out.metadataExtra = m.finish();
            out.metadataExtra.erase("version");
        }

        /// Version 0 named the Description and footprint-filter columns with
        /// ordinary field mappings.  Each record's column is transferred to the
        /// table's properties in fields order, so the last one wins, even over a
        /// property already present.  The records remain ordinary field mappings.
        void upgradeLegacyFields(databaseLibrary::TableMapping& table) {
            for (const auto& field : table.fields) {
                if (field.name == legacyDescriptionField) {
                    table.properties.description = field.column;
                } else if (field.name == legacyFootprintFiltersField) {
                    table.properties.footprintFilters = field.column;
                }
            }
        }

    }  // namespace

    Result<ReadResult<DatabaseLibrary>> DatabaseLibrary::fromJson(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, displayPath("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        databaseLibrary::Content out;
        ObjectReader r(ctx, document, "");
        // The version decides how the tables are read, so meta comes first.
        Json metadata = Json::object();
        r.required("meta", metadata, AnyObjectParser{});
        if (r.valid()) {
            readMetadata(ctx, metadata, out);
        }
        r.optional("name", out.name, anyString);
        r.optional("description", out.description, anyString);
        readMember(r, "source", out.source, sourceRecord);
        readMember(r, "libraries", out.libraries, arrayOf(tableRecord));
        readMember(r, "cache", out.cache, cacheRecord);
        r.optional("globally_unique_keys", out.globallyUniqueKeys, boolean);
        if (!ctx.failed()) {
            for (const auto& [path, message] : duplicateNames(out.libraries)) {
                ctx.report(ErrorCode::DuplicateEntry, path, message);
            }
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        if (out.version == databaseLibrary::versions::legacy) {
            for (auto& table : out.libraries) {
                upgradeLegacyFields(table);
            }
        }
        out.extra = r.finish();
        out.extra.erase("meta");  // Always written from the typed members.
        return ReadResult<DatabaseLibrary>{DatabaseLibrary(std::move(out)), ctx.takeDiagnostics()};
    }

    Result<ReadResult<DatabaseLibrary>> DatabaseLibrary::parse(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Readers accept C++ comments, of a line or a block; the writer never emits them.
        auto document = parseJsonText(text, ctx);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        auto diagnostics = ctx.takeDiagnostics();
        auto result = DatabaseLibrary::fromJson(*document, options);
        if (!result) {
            return result;
        }
        diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
        result->diagnostics = std::move(diagnostics);
        return result;
    }

    Result<DatabaseLibrary> DatabaseLibrary::parse(std::string_view text) {
        auto result = DatabaseLibrary::parse(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<DatabaseLibrary>> DatabaseLibrary::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = detail::readFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = DatabaseLibrary::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<DatabaseLibrary> DatabaseLibrary::read(const std::filesystem::path& path) {
        auto result = DatabaseLibrary::read(path, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing -------------------------------------------------------------------

    namespace {

        /// Write `key` unless the typed value is still unset and `extra` holds a
        /// member of that name (one lenient reading rejected), which then survives
        /// verbatim for strict validation to report.
        void writeMember(ObjectWriter& w, const Json& extra, std::string_view key, bool unset, const Json& value) {
            if (unset && extra.is_object() && extra.contains(key)) {
                return;
            }
            w.required(key, value);
        }

        Json encodeSource(WriteContext& ctx, const databaseLibrary::Source& v, bool omitPassword) {
            ObjectWriter w(ctx, "/source", v.extra);
            w.optional("type", v.type);
            w.optional("path", v.path);
            w.optional("dsn", v.dsn);
            w.optional("username", v.username);
            w.optional("password", v.password);
            w.optional("connection_string", v.connectionString);
            w.optional("timeout_seconds", v.timeoutSeconds);
            Json out = w.take();
            if (omitPassword) {
                out.erase("password");
            }
            return out;
        }

        Json encodeCache(WriteContext& ctx, const databaseLibrary::Cache& v) {
            ObjectWriter w(ctx, "/cache", v.extra);
            w.optional("max_size", v.maxSize);
            w.optional("max_age", v.maxAge);
            return w.take();
        }

        Json encodeProperties(WriteContext& ctx, const std::string& path, const databaseLibrary::Properties& v) {
            ObjectWriter w(ctx, path, v.extra);
            w.optional("description", v.description);
            w.optional("footprint_filters", v.footprintFilters);
            w.optional("keywords", v.keywords);
            w.optional("exclude_from_sim", v.excludeFromSimulation);
            w.optional("exclude_from_bom", v.excludeFromBom);
            w.optional("exclude_from_board", v.excludeFromBoard);
            return w.take();
        }

        Json encodeField(WriteContext& ctx, const std::string& path, const databaseLibrary::FieldMapping& v) {
            ObjectWriter w(ctx, path, v.extra);
            writeMember(w, v.extra, "column", v.column.empty(), v.column);
            writeMember(w, v.extra, "name", v.name.empty(), v.name);
            w.optional("visible_on_add", v.visibleOnAdd);
            w.optional("visible_in_chooser", v.visibleInChooser);
            w.optional("show_name", v.showName);
            w.optional("inherit_properties", v.inheritProperties);
            return w.take();
        }

        Json encodeTable(WriteContext& ctx, const std::string& path, const databaseLibrary::TableMapping& v) {
            ObjectWriter w(ctx, path, v.extra);
            writeMember(w, v.extra, "name", v.name.empty(), v.name);
            writeMember(w, v.extra, "table", v.table.empty(), v.table);
            writeMember(w, v.extra, "key", v.key.empty(), v.key);
            writeMember(w, v.extra, "symbols", v.symbols.empty(), v.symbols);
            writeMember(w, v.extra, "footprints", v.footprints.empty(), v.footprints);
            w.optional("pins", v.pins);
            writeMember(w, v.extra, "properties", v.properties == databaseLibrary::Properties{},
                        encodeProperties(ctx, childPath(path, "properties"), v.properties));
            Json fields = Json::array();
            const std::string fieldsPath = childPath(path, "fields");
            for (std::size_t i = 0; i < v.fields.size(); ++i) {
                fields.push_back(encodeField(ctx, indexPath(fieldsPath, i), v.fields[i]));
            }
            writeMember(w, v.extra, "fields", v.fields.empty(), fields);
            return w.take();
        }

        Result<Json> encodeDatabaseLibrary(const DatabaseLibrary& library, bool omitPassword) {
            WriteContext ctx;
            ObjectWriter metadata(ctx, "/meta", library.metadataExtra());
            metadata.required("version", databaseLibrary::versions::current);
            metadata.optional("filename", library.filename());
            Json libraries = Json::array();
            for (std::size_t i = 0; i < library.libraries().size(); ++i) {
                libraries.push_back(encodeTable(ctx, indexPath("/libraries", i), library.libraries()[i]));
            }
            ObjectWriter root(ctx, "", library.extra());
            root.required("meta", metadata.take());
            root.optional("name", library.name());
            root.optional("description", library.description());
            writeMember(root, library.extra(), "source", library.source() == databaseLibrary::Source{}, encodeSource(ctx, library.source(), omitPassword));
            writeMember(root, library.extra(), "libraries", library.libraries().empty(), libraries);
            writeMember(root, library.extra(), "cache", library.cache() == databaseLibrary::Cache{}, encodeCache(ctx, library.cache()));
            root.optional("globally_unique_keys", library.globallyUniqueKeys());
            if (ctx.failed()) {
                return std::unexpected(*ctx.error());
            }
            return root.take();
        }

        /// Whether any object of the descriptor holds members this library does not
        /// interpret.  Only a newer descriptor without them can be shown to lose
        /// nothing when it is rewritten as the current version.
        bool hasExtensionMaterial(const DatabaseLibrary& library) {
            const auto present = [](const Json& extra) {
                return !extra.is_null() && !extra.empty();
            };
            if (present(library.extra()) || present(library.metadataExtra()) || present(library.source().extra) || present(library.cache().extra)) {
                return true;
            }
            for (const auto& table : library.libraries()) {
                if (present(table.extra) || present(table.properties.extra)) {
                    return true;
                }
                for (const auto& field : table.fields) {
                    if (present(field.extra)) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// A newer descriptor is rewritten as the current version only when the
        /// caller allows the downgrade and nothing would be reinterpreted.
        std::optional<Error> versionProblem(const DatabaseLibrary& library, bool allowDowngrade) {
            if (!library.isNewerVersion()) {
                return std::nullopt;
            }
            const std::string declared = "/meta/version: schema version " + std::to_string(library.version()) + " is newer than the newest supported version " +
                                         std::to_string(databaseLibrary::versions::current);
            if (!allowDowngrade) {
                return Error{ErrorCode::UnsupportedVersion, declared + "; writing would discard information"};
            }
            if (hasExtensionMaterial(library)) {
                return Error{
                    ErrorCode::ConversionRefused, declared + ", and it holds members this library does not interpret, so rewriting it as version " +
                                                      std::to_string(databaseLibrary::versions::current) + " cannot be shown to be lossless"};
            }
            return std::nullopt;
        }

        /// What a canonical writer refuses beyond what strict reading refuses: a `/`
        /// in a sub-library name and a negative cache value.
        std::vector<Error> canonicalProblems(const DatabaseLibrary& library) {
            std::vector<Error> problems;
            for (std::size_t i = 0; i < library.libraries().size(); ++i) {
                if (library.libraries()[i].name.find('/') != std::string::npos) {
                    problems.push_back(Error{
                        ErrorCode::InvalidValue,
                        childPath(indexPath("/libraries", i), "name") + ": sub-library name \"" + library.libraries()[i].name + "\" contains \"/\""});
                }
            }
            const auto checkCache = [&](const std::optional<std::int64_t>& value, std::string_view key) {
                if (value && *value < 0) {
                    problems.push_back(Error{ErrorCode::OutOfRange, childPath("/cache", key) + ": " + std::to_string(*value) + " is negative"});
                }
            };
            checkCache(library.cache().maxSize, "max_size");
            checkCache(library.cache().maxAge, "max_age");
            return problems;
        }

    }  // namespace

    Result<Json> DatabaseLibrary::toJson(const WriteOptions& options) const {
        const auto& library = *this;
        if (auto error = checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        if (auto error = versionProblem(library, options.allowVersionDowngrade)) {
            return std::unexpected(*error);
        }
        auto document = encodeDatabaseLibrary(library, options.omitDatabasePassword);
        if (!document) {
            return document;
        }
        if (auto error = checkRepresentable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = DatabaseLibrary::fromJson(*document, ReadOptions{}); !reread) {
                return std::unexpected(reread.error());
            }
            if (auto problems = canonicalProblems(library); !problems.empty()) {
                return std::unexpected(problems.front());
            }
        }
        return document;
    }

    Result<std::string> DatabaseLibrary::serialize(const WriteOptions& options) const {
        const auto& library = *this;
        auto document = library.toJson(options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return dumpDocument(*document, options.indent);
    }

    Result<void> DatabaseLibrary::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& library = *this;
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = library.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existingVersion = [](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = DatabaseLibrary::read(p, ReadOptions{.validation = Validation::Lenient});
            return existing ? std::optional(existing->value.version()) : std::nullopt;
        };
        if (auto error = detail::existingVersionProblem(path, "database library", "schema", databaseLibrary::versions::current, options.allowVersionDowngrade,
                                                        existingVersion)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written = detail::layout::preservingText(
            path, std::move(*text), options, detail::layout::jsonSyntax(true),
            detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return DatabaseLibrary::parse(t, o); }));
        auto saved = writeFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    std::vector<Error> DatabaseLibrary::validate() const {
        const auto& library = *this;
        std::vector<Error> problems;
        if (auto error = versionProblem(library, false)) {
            problems.push_back(*error);
        }
        auto document = encodeDatabaseLibrary(library, false);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        if (auto error = checkRepresentable(*document)) {
            problems.push_back(*error);
        }
        if (auto reread = DatabaseLibrary::fromJson(*document, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        auto canonical = canonicalProblems(library);
        problems.insert(problems.end(), canonical.begin(), canonical.end());
        return problems;
    }

}  // namespace qicad
