// Database library descriptors (.kicad_dbl): model helpers, reading, writing
// and validation.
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

#include "detail/files.hpp"
#include "detail/layout.hpp"
#include "detail/paths.hpp"
#include "detail/reader.hpp"
#include "detail/writer.hpp"
#include "kicad/database_library.hpp"
#include "kicad/io.hpp"

namespace kicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::string_view extension = ".kicad_dbl";

        /// The version-0 field names whose columns became table properties.
        constexpr std::string_view legacy_description_field = "ki_description";
        constexpr std::string_view legacy_footprint_filters_field = "ki_fp_filters";

        /// Every table whose nonempty name repeats an earlier table's, as the JSON
        /// Pointer of its name and a message naming the earlier table.
        std::vector<std::pair<std::string, std::string>> duplicate_names(const std::vector<database_library::TableMapping>& tables) {
            std::vector<std::pair<std::string, std::string>> duplicates;
            std::map<std::string_view, std::size_t> seen;
            for (std::size_t i = 0; i < tables.size(); ++i) {
                if (tables[i].name.empty()) {
                    continue;
                }
                const auto [it, inserted] = seen.emplace(tables[i].name, i);
                if (!inserted) {
                    duplicates.emplace_back(child_path(index_path("/libraries", i), "name"),
                                            "sub-library name \"" + tables[i].name + "\" is already used by /libraries/" + std::to_string(it->second) +
                                                ", so their symbol identities are ambiguous");
                }
            }
            return duplicates;
        }

    }  // namespace

    // --- model ---------------------------------------------------------------------

    Result<std::string> database_library::Source::resolved_connection_string(const std::filesystem::path& descriptor_path) const {
        if (!descriptor_path.is_absolute()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, quoted(descriptor_path) + ": the descriptor path must be absolute to resolve ${CWD}"});
        }
        fs::path directory = descriptor_path.lexically_normal().parent_path();
        // No trailing separator, except for a root directory, which is nothing but one.
        while (directory.has_relative_path() && !directory.has_filename()) {
            directory = directory.parent_path();
        }
        constexpr std::string_view variable = "${CWD}";
        const std::string replacement = directory.string();
        std::string out;
        const std::string_view text = connection_string ? std::string_view(*connection_string) : std::string_view();
        std::size_t start = 0;
        for (std::size_t at = text.find(variable); at != std::string_view::npos; at = text.find(variable, start)) {
            out.append(text.substr(start, at - start));
            out += replacement;
            start = at + variable.size();
        }
        out.append(text.substr(start));
        return out;
    }

    bool database_library::TableMapping::applies(const database_library::FieldMapping& field) const noexcept {
        return !(field.name == "Footprint" && field.column == footprints);
    }

    const database_library::TableMapping* DatabaseLibrary::find_table(std::string_view table_name) const noexcept {
        for (const auto& table : libraries()) {
            if (table.name == table_name) {
                return &table;
            }
        }
        return nullptr;
    }

    std::vector<std::string> database_library::split_list(std::string_view value) {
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

    std::string database_library::sanitize_key(std::string_view key) {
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

    std::string database_symbol_name(const DatabaseLibrary& library, const database_library::TableMapping& table, std::string_view key) {
        if (library.globally_unique_keys().value_or(false)) {
            return database_library::sanitize_key(key);
        }
        return table.name + "/" + database_library::sanitize_key(key);
    }

    std::vector<Error> database_mapping_problems(const DatabaseLibrary& library) {
        std::vector<Error> problems;
        const auto require = [&](const std::string& value, const std::string& path, std::string_view what) {
            if (value.empty()) {
                problems.push_back(Error{ErrorCode::MissingRequiredField, path + ": " + std::string(what) + " is empty"});
            }
        };
        for (std::size_t i = 0; i < library.libraries().size(); ++i) {
            const auto& table = library.libraries()[i];
            const std::string path = index_path("/libraries", i);
            require(table.name, child_path(path, "name"), "sub-library name");
            require(table.table, child_path(path, "table"), "database table name");
            require(table.key, child_path(path, "key"), "key column");
            require(table.symbols, child_path(path, "symbols"), "symbols column");
            require(table.footprints, child_path(path, "footprints"), "footprints column");
            for (std::size_t k = 0; k < table.fields.size(); ++k) {
                const auto& field = table.fields[k];
                const std::string field_path = index_path(child_path(path, "fields"), k);
                require(field.column, child_path(field_path, "column"), "field column");
                require(field.name, child_path(field_path, "name"), "field name");
            }
        }
        for (const auto& [path, message] : duplicate_names(library.libraries())) {
            problems.push_back(Error{ErrorCode::DuplicateEntry, path + ": " + message});
        }
        return problems;
    }

    // --- reading -------------------------------------------------------------------

    namespace {

        const StringParser any_string{};
        const BoolParser boolean{};
        const IntegerParser integer{};

        /// Read an optional member into a value that keeps its default when the
        /// member is absent (or, leniently, rejected).
        template <class T, class P>
        void read_member(ObjectReader& r, std::string_view key, T& out, const P& parser) {
            std::optional<T> value;
            r.optional(key, value, parser);
            if (value) {
                out = std::move(*value);
            }
        }

        const auto source_record = object_of<database_library::Source>([](ObjectReader& r, database_library::Source& v) {
            r.optional("type", v.type, any_string);
            r.optional("dsn", v.dsn, any_string);
            r.optional("username", v.username, any_string);
            r.optional("password", v.password, any_string);
            r.optional("connection_string", v.connection_string, any_string);
            r.optional("timeout_seconds", v.timeout_seconds, integer);
        });

        const auto cache_record = object_of<database_library::Cache>([](ObjectReader& r, database_library::Cache& v) {
            r.optional("max_size", v.max_size, integer);
            r.optional("max_age", v.max_age, integer);
        });

        const auto properties_record = object_of<database_library::Properties>([](ObjectReader& r, database_library::Properties& v) {
            r.optional("description", v.description, any_string);
            r.optional("footprint_filters", v.footprint_filters, any_string);
            r.optional("keywords", v.keywords, any_string);
            r.optional("exclude_from_sim", v.exclude_from_sim, any_string);
            r.optional("exclude_from_bom", v.exclude_from_bom, any_string);
            r.optional("exclude_from_board", v.exclude_from_board, any_string);
        });

        const auto field_record = object_of<database_library::FieldMapping>([](ObjectReader& r, database_library::FieldMapping& v) {
            read_member(r, "column", v.column, any_string);
            read_member(r, "name", v.name, any_string);
            r.optional("visible_on_add", v.visible_on_add, boolean);
            r.optional("visible_in_chooser", v.visible_in_chooser, boolean);
            r.optional("show_name", v.show_name, boolean);
            r.optional("inherit_properties", v.inherit_properties, boolean);
        });

        const auto table_record = object_of<database_library::TableMapping>([](ObjectReader& r, database_library::TableMapping& v) {
            read_member(r, "name", v.name, any_string);
            read_member(r, "table", v.table, any_string);
            read_member(r, "key", v.key, any_string);
            read_member(r, "symbols", v.symbols, any_string);
            read_member(r, "footprints", v.footprints, any_string);
            r.optional("pins", v.pins, any_string);
            read_member(r, "properties", v.properties, properties_record);
            read_member(r, "fields", v.fields, array_of(field_record));
        });

        /// `meta`: a required non-negative integer version and an advisory filename.
        /// A newer version is read (its unknown material is kept like any other) and
        /// marked (is_newer_version(), and a diagnostic in lenient mode); it is the
        /// writer that refuses it.
        void read_meta(ParseContext& ctx, const Json& meta, DatabaseLibrary& out) {
            ObjectReader m(ctx, meta, "/meta");
            m.required("version", out.version(), IntegerParser{.min = 0, .max = std::nullopt});
            m.optional("filename", out.filename(), any_string);
            if (ctx.failed()) {
                return;
            }
            if (ctx.lenient() && out.is_newer_version()) {
                ctx.report(ErrorCode::UnsupportedVersion, "/meta/version",
                           "schema version " + std::to_string(out.version()) + " is newer than the newest supported version " +
                               std::to_string(database_library::versions::current));
            }
            out.meta_extra() = m.finish();
            out.meta_extra().erase("version");
        }

        /// Version 0 named the Description and footprint-filter columns with
        /// ordinary field mappings.  Each record's column is transferred to the
        /// table's properties in fields order, so the last one wins, even over a
        /// property already present.  The records remain ordinary field mappings.
        void upgrade_legacy_fields(database_library::TableMapping& table) {
            for (const auto& field : table.fields) {
                if (field.name == legacy_description_field) {
                    table.properties.description = field.column;
                } else if (field.name == legacy_footprint_filters_field) {
                    table.properties.footprint_filters = field.column;
                }
            }
        }

    }  // namespace

    Result<ReadResult<DatabaseLibrary>> database_library_from_json(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, display_path("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        DatabaseLibrary out;
        ObjectReader r(ctx, document, "");
        // The version decides how the tables are read, so meta comes first.
        Json meta = Json::object();
        r.required("meta", meta, AnyObjectParser{});
        if (r.valid()) {
            read_meta(ctx, meta, out);
        }
        r.optional("name", out.name(), any_string);
        r.optional("description", out.description(), any_string);
        read_member(r, "source", out.source(), source_record);
        read_member(r, "libraries", out.libraries(), array_of(table_record));
        read_member(r, "cache", out.cache(), cache_record);
        r.optional("globally_unique_keys", out.globally_unique_keys(), boolean);
        if (!ctx.failed()) {
            for (const auto& [path, message] : duplicate_names(out.libraries())) {
                ctx.report(ErrorCode::DuplicateEntry, path, message);
            }
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        if (out.version() == database_library::versions::legacy) {
            for (auto& table : out.libraries()) {
                upgrade_legacy_fields(table);
            }
        }
        out.extra() = r.finish();
        out.extra().erase("meta");  // Always written from the typed members.
        return ReadResult<DatabaseLibrary>{std::move(out), ctx.take_diagnostics()};
    }

    Result<ReadResult<DatabaseLibrary>> parse_database_library(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Readers accept // and /* */ comments; the writer never emits them.
        auto document = parse_json_text(text, ctx);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        auto diagnostics = ctx.take_diagnostics();
        auto result = database_library_from_json(*document, options);
        if (!result) {
            return result;
        }
        diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
        result->diagnostics = std::move(diagnostics);
        return result;
    }

    Result<DatabaseLibrary> parse_database_library(std::string_view text) {
        auto result = parse_database_library(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<DatabaseLibrary>> read_database_library(const std::filesystem::path& path, const ReadOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = detail::read_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_database_library(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<DatabaseLibrary> read_database_library(const std::filesystem::path& path) {
        auto result = read_database_library(path, ReadOptions{});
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
        void write_member(ObjectWriter& w, const Json& extra, std::string_view key, bool unset, const Json& value) {
            if (unset && extra.is_object() && extra.contains(key)) {
                return;
            }
            w.required(key, value);
        }

        Json encode_source(WriteContext& ctx, const database_library::Source& v, bool omit_password) {
            ObjectWriter w(ctx, "/source", v.extra);
            w.optional("type", v.type);
            w.optional("dsn", v.dsn);
            w.optional("username", v.username);
            w.optional("password", v.password);
            w.optional("connection_string", v.connection_string);
            w.optional("timeout_seconds", v.timeout_seconds);
            Json out = w.take();
            if (omit_password) {
                out.erase("password");
            }
            return out;
        }

        Json encode_cache(WriteContext& ctx, const database_library::Cache& v) {
            ObjectWriter w(ctx, "/cache", v.extra);
            w.optional("max_size", v.max_size);
            w.optional("max_age", v.max_age);
            return w.take();
        }

        Json encode_properties(WriteContext& ctx, const std::string& path, const database_library::Properties& v) {
            ObjectWriter w(ctx, path, v.extra);
            w.optional("description", v.description);
            w.optional("footprint_filters", v.footprint_filters);
            w.optional("keywords", v.keywords);
            w.optional("exclude_from_sim", v.exclude_from_sim);
            w.optional("exclude_from_bom", v.exclude_from_bom);
            w.optional("exclude_from_board", v.exclude_from_board);
            return w.take();
        }

        Json encode_field(WriteContext& ctx, const std::string& path, const database_library::FieldMapping& v) {
            ObjectWriter w(ctx, path, v.extra);
            write_member(w, v.extra, "column", v.column.empty(), v.column);
            write_member(w, v.extra, "name", v.name.empty(), v.name);
            w.optional("visible_on_add", v.visible_on_add);
            w.optional("visible_in_chooser", v.visible_in_chooser);
            w.optional("show_name", v.show_name);
            w.optional("inherit_properties", v.inherit_properties);
            return w.take();
        }

        Json encode_table(WriteContext& ctx, const std::string& path, const database_library::TableMapping& v) {
            ObjectWriter w(ctx, path, v.extra);
            write_member(w, v.extra, "name", v.name.empty(), v.name);
            write_member(w, v.extra, "table", v.table.empty(), v.table);
            write_member(w, v.extra, "key", v.key.empty(), v.key);
            write_member(w, v.extra, "symbols", v.symbols.empty(), v.symbols);
            write_member(w, v.extra, "footprints", v.footprints.empty(), v.footprints);
            w.optional("pins", v.pins);
            write_member(w, v.extra, "properties", v.properties == database_library::Properties{},
                         encode_properties(ctx, child_path(path, "properties"), v.properties));
            Json fields = Json::array();
            const std::string fields_path = child_path(path, "fields");
            for (std::size_t i = 0; i < v.fields.size(); ++i) {
                fields.push_back(encode_field(ctx, index_path(fields_path, i), v.fields[i]));
            }
            write_member(w, v.extra, "fields", v.fields.empty(), fields);
            return w.take();
        }

        Result<Json> encode_database_library(const DatabaseLibrary& library, bool omit_password) {
            WriteContext ctx;
            ObjectWriter meta(ctx, "/meta", library.meta_extra());
            meta.required("version", database_library::versions::current);
            meta.optional("filename", library.filename());
            Json libraries = Json::array();
            for (std::size_t i = 0; i < library.libraries().size(); ++i) {
                libraries.push_back(encode_table(ctx, index_path("/libraries", i), library.libraries()[i]));
            }
            ObjectWriter root(ctx, "", library.extra());
            root.required("meta", meta.take());
            root.optional("name", library.name());
            root.optional("description", library.description());
            write_member(root, library.extra(), "source", library.source() == database_library::Source{}, encode_source(ctx, library.source(), omit_password));
            write_member(root, library.extra(), "libraries", library.libraries().empty(), libraries);
            write_member(root, library.extra(), "cache", library.cache() == database_library::Cache{}, encode_cache(ctx, library.cache()));
            root.optional("globally_unique_keys", library.globally_unique_keys());
            if (ctx.failed()) {
                return std::unexpected(*ctx.error());
            }
            return root.take();
        }

        /// Whether any object of the descriptor holds members this library does not
        /// interpret.  Only a newer descriptor without them can be shown to lose
        /// nothing when it is rewritten as the current version.
        bool has_extension_material(const DatabaseLibrary& library) {
            const auto present = [](const Json& extra) {
                return !extra.is_null() && !extra.empty();
            };
            if (present(library.extra()) || present(library.meta_extra()) || present(library.source().extra) || present(library.cache().extra)) {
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
        std::optional<Error> version_problem(const DatabaseLibrary& library, bool allow_downgrade) {
            if (!library.is_newer_version()) {
                return std::nullopt;
            }
            const std::string declared = "/meta/version: schema version " + std::to_string(library.version()) + " is newer than the newest supported version " +
                                         std::to_string(database_library::versions::current);
            if (!allow_downgrade) {
                return Error{ErrorCode::UnsupportedVersion, declared + "; writing would discard information"};
            }
            if (has_extension_material(library)) {
                return Error{
                    ErrorCode::ConversionRefused, declared + ", and it holds members this library does not interpret, so rewriting it as version " +
                                                      std::to_string(database_library::versions::current) + " cannot be shown to be lossless"};
            }
            return std::nullopt;
        }

        /// What a canonical writer refuses beyond what strict reading refuses: a `/`
        /// in a sub-library name and a negative cache value.
        std::vector<Error> canonical_problems(const DatabaseLibrary& library) {
            std::vector<Error> problems;
            for (std::size_t i = 0; i < library.libraries().size(); ++i) {
                if (library.libraries()[i].name.find('/') != std::string::npos) {
                    problems.push_back(Error{
                        ErrorCode::InvalidValue,
                        child_path(index_path("/libraries", i), "name") + ": sub-library name \"" + library.libraries()[i].name + "\" contains \"/\""});
                }
            }
            const auto check_cache = [&](const std::optional<std::int64_t>& value, std::string_view key) {
                if (value && *value < 0) {
                    problems.push_back(Error{ErrorCode::OutOfRange, child_path("/cache", key) + ": " + std::to_string(*value) + " is negative"});
                }
            };
            check_cache(library.cache().max_size, "max_size");
            check_cache(library.cache().max_age, "max_age");
            return problems;
        }

    }  // namespace

    Result<Json> database_library_to_json(const DatabaseLibrary& library, const WriteOptions& options) {
        if (auto error = check_write_options(options)) {
            return std::unexpected(*error);
        }
        if (auto error = version_problem(library, options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto document = encode_database_library(library, options.omit_database_password);
        if (!document) {
            return document;
        }
        if (auto error = check_representable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = database_library_from_json(*document, ReadOptions{}); !reread) {
                return std::unexpected(reread.error());
            }
            if (auto problems = canonical_problems(library); !problems.empty()) {
                return std::unexpected(problems.front());
            }
        }
        return document;
    }

    Result<std::string> serialize_database_library(const DatabaseLibrary& library, const WriteOptions& options) {
        auto document = database_library_to_json(library, options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return dump_document(*document, options.indent);
    }

    Result<void> write_database_library(const std::filesystem::path& path, const DatabaseLibrary& library, const WriteOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = serialize_database_library(library, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existing_version = [](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = read_database_library(p, ReadOptions{.validation = Validation::Lenient});
            return existing ? std::optional(existing->value.version()) : std::nullopt;
        };
        if (auto error = detail::existing_version_problem(path, "database library", "schema", database_library::versions::current,
                                                          options.allow_version_downgrade, existing_version)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written = detail::layout::preserving_text(
            path, std::move(*text), options, detail::layout::json_syntax(true),
            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_database_library(t, o); }));
        return write_file_atomically(path, written);
    }

    std::vector<Error> validate_database_library(const DatabaseLibrary& library) {
        std::vector<Error> problems;
        if (auto error = version_problem(library, false)) {
            problems.push_back(*error);
        }
        auto document = encode_database_library(library, false);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        if (auto error = check_representable(*document)) {
            problems.push_back(*error);
        }
        if (auto reread = database_library_from_json(*document, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        auto canonical = canonical_problems(library);
        problems.insert(problems.end(), canonical.begin(), canonical.end());
        return problems;
    }

}  // namespace kicad
