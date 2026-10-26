// Jobsets (.kicad_jobset): model helpers, reading, writing and validation.
#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "detail/files.hpp"
#include "detail/layout.hpp"
#include "detail/paths.hpp"
#include "detail/reader.hpp"
#include "detail/writer.hpp"
#include "kicad/io.hpp"
#include "kicad/jobset.hpp"

namespace kicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::array<std::string_view, 40> job_types = {
            // PCB checking and export
            "pcb_drc", "pcb_export_3d", "pcb_export_dxf", "pcb_export_drill", "pcb_export_gencad", "pcb_export_gerbers", "pcb_export_hpgl",
            "pcb_export_ipc2581", "pcb_export_ipcd356", "pcb_export_idf", "pcb_export_odb", "pcb_export_pdf", "pcb_export_png", "pcb_export_pos",
            "pcb_export_ps", "pcb_export_specctra_dsn", "pcb_export_stackup", "pcb_export_stats", "pcb_export_svg", "pcb_render",
            // Schematic checking and export
            "sch_erc", "sch_export_bom", "pcb_export_bom", "sch_export_netlist", "sch_export_plot_dxf", "sch_export_plot_hpgl", "sch_export_plot_pdf",
            "sch_export_plot_png", "sch_export_plot_ps", "sch_export_plot_svg",
            // Comparison and inspection
            "fp_diff", "gerber_diff", "gerber_export_png", "gerber_info", "pcb_diff", "sch_diff", "sym_diff",
            // Special operations
            "special_archive", "special_copyfiles", "special_execute"};

        constexpr std::array<std::string_view, 2> deprecated_job_types = {"pcb_export_hpgl", "sch_export_plot_hpgl"};

        constexpr std::string_view extension = ".kicad_jobset";

    }  // namespace

    // --- model ---------------------------------------------------------------------

    std::span<const std::string_view> jobset::registered_job_types() noexcept {
        return job_types;
    }

    bool jobset::is_registered_job_type(std::string_view type) noexcept {
        return std::find(job_types.begin(), job_types.end(), type) != job_types.end();
    }

    bool jobset::is_deprecated_job_type(std::string_view type) noexcept {
        return std::find(deprecated_job_types.begin(), deprecated_job_types.end(), type) != deprecated_job_types.end();
    }

    std::string_view jobset::to_string(jobset::OutputType type) noexcept {
        switch (type) {
            case jobset::OutputType::Folder:
                return "folder";
            case jobset::OutputType::Archive:
                return "archive";
        }
        return "";
    }

    const jobset::Job* Jobset::find_job(const Uuid& id) const noexcept {
        for (const auto& entry : jobs()) {
            if (const auto* job = std::get_if<jobset::Job>(&entry); job && job->id == id) {
                return job;
            }
        }
        return nullptr;
    }

    jobset::Job jobset::make_job(std::string type) {
        jobset::Job job;
        job.id = new_uuid();
        job.type = std::move(type);
        job.settings = Json{{"description", ""}};
        return job;
    }

    jobset::Output jobset::make_output(jobset::OutputType type, std::string output_path) {
        jobset::Output output;
        output.id = new_uuid();
        output.type = type;
        output.output_path = std::move(output_path);
        if (type == jobset::OutputType::Archive) {
            output.format = "zip";
        }
        return output;
    }

    std::vector<const jobset::Job*> selected_jobs(const Jobset& jobset, const jobset::Output& output) {
        std::vector<const jobset::Job*> selected;
        if (output.only.empty()) {
            for (const auto& entry : jobset.jobs()) {
                if (const auto* job = std::get_if<jobset::Job>(&entry)) {
                    selected.push_back(job);
                }
            }
            return selected;
        }
        for (const auto& id : output.only) {
            if (const jobset::Job* job = jobset.find_job(id)) {
                selected.push_back(job);
            }
        }
        return selected;
    }

    // --- reading -------------------------------------------------------------------

    namespace {

        const StringParser any_string{};
        const UuidParser any_uuid{};

        /// An absent description is the empty string.
        void read_description(ObjectReader& r, std::string& out) {
            std::optional<std::string> description;
            r.optional("description", description, any_string);
            out = description.value_or(std::string());
        }

        const auto job_record = object_of<jobset::Job>([](ObjectReader& r, jobset::Job& v) {
            r.required("id", v.id, any_uuid);
            r.required("type", v.type, any_string);
            read_description(r, v.description);
            r.required("settings", v.settings, AnyObjectParser{});
        });

        /// A job, or (leniently) the record kept verbatim when it is not one.
        struct JobEntryParser {
            std::optional<jobset::JobEntry> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (auto job = job_record(ctx, value, path)) {
                    return jobset::JobEntry{std::move(*job)};
                }
                if (ctx.failed()) {
                    return std::nullopt;
                }
                return jobset::JobEntry{jobset::KeptRecord{value}};
            }
        };

        struct OutputTypeParser {
            std::optional<jobset::OutputType> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = any_string(ctx, value, path);
                if (!text) {
                    return std::nullopt;
                }
                if (*text == "folder") {
                    return jobset::OutputType::Folder;
                }
                if (*text == "archive") {
                    return jobset::OutputType::Archive;
                }
                ctx.report(ErrorCode::InvalidValue, path,
                           "\"" + *text +
                               "\" is not an output type this library can execute (expected \"folder\" or "
                               "\"archive\")");
                return std::nullopt;
            }
        };

        /// An output, or (leniently) the record kept verbatim when it is not one of
        /// a known type with valid members.
        struct OutputEntryParser {
            std::optional<jobset::OutputEntry> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                auto output = parse(ctx, value, path);
                if (output) {
                    return jobset::OutputEntry{std::move(*output)};
                }
                if (ctx.failed()) {
                    return std::nullopt;
                }
                return jobset::OutputEntry{jobset::KeptRecord{value}};
            }

        private:
            static std::optional<jobset::Output> parse(ParseContext& ctx, const Json& value, const std::string& path) {
                if (!value.is_object()) {
                    ctx.type_mismatch(path, "an object", value);
                    return std::nullopt;
                }
                jobset::Output out;
                ObjectReader r(ctx, value, path);
                r.required("type", out.type, OutputTypeParser{});
                if (!r.valid()) {
                    return std::nullopt;  // Nothing else can be interpreted without the type.
                }
                std::optional<Uuid> id;
                r.optional("id", id, any_uuid);
                if (id) {
                    out.id = std::move(*id);
                } else if (!value.contains("id")) {
                    out.id = new_uuid();
                    out.id_allocated = true;
                } else {
                    r.invalidate();
                }
                // A wrongly typed element is not dropped: the record is kept verbatim.
                std::optional<UuidList> only;
                r.optional("only", only, array_of(any_uuid));
                if (only && only->size() == value.at("only").size()) {
                    out.only = std::move(*only);
                } else if (value.contains("only")) {
                    r.invalidate();
                }
                read_description(r, out.description);
                Json settings;
                r.required("settings", settings, AnyObjectParser{});
                if (ctx.failed() || !r.valid()) {
                    return std::nullopt;
                }
                ObjectReader s(ctx, settings, child_path(path, "settings"));
                // Optional on reading (the writer refuses a missing path, and a missing
                // format is "zip"), but a value that is not a string is not one.
                s.optional("output_path", out.output_path, any_string);
                if (out.type == jobset::OutputType::Archive) {
                    s.optional("format", out.format, any_string);
                }
                const bool rejected = (settings.contains("output_path") && !out.output_path) ||
                                      (out.type == jobset::OutputType::Archive && settings.contains("format") && !out.format);
                if (ctx.failed() || rejected) {
                    return std::nullopt;
                }
                out.settings_extra = s.finish();
                out.extra = r.finish();
                return out;
            }
        };

        /// Report every id in `ids` (with its JSON Pointer) that repeats an earlier one.
        void report_duplicates(ParseContext& ctx, const std::vector<std::pair<Uuid, std::string>>& ids, std::string_view what) {
            std::map<Uuid, std::string> seen;
            for (const auto& [id, path] : ids) {
                const auto [it, inserted] = seen.emplace(id, path);
                if (!inserted) {
                    ctx.report(ErrorCode::DuplicateEntry, path, std::string(what) + " id \"" + id.str() + "\" is already used by " + display_path(it->second));
                    if (ctx.failed()) {
                        return;
                    }
                }
            }
        }

        template <class Entry, class Record>
        std::vector<std::pair<Uuid, std::string>> ids_of(const std::vector<Entry>& entries, std::string_view array) {
            std::vector<std::pair<Uuid, std::string>> ids;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (const auto* record = std::get_if<Record>(&entries[i])) {
                    ids.emplace_back(record->id, child_path(index_path(array, i), "id"));
                }
            }
            return ids;
        }

        /// `meta`: exactly a positive integer version, which must not be newer than
        /// the supported one.
        void read_meta(ParseContext& ctx, const Json& document, Jobset& out) {
            const auto it = document.find("meta");
            if (it == document.end()) {
                ctx.report(ErrorCode::MissingRequiredField, "", "required member \"meta\" is missing");
                return;
            }
            if (!it->is_object()) {
                ctx.type_mismatch("/meta", "an object", *it);
                return;
            }
            ObjectReader m(ctx, *it, "/meta");
            m.required("version", out.version(), IntegerParser{.min = 1, .max = std::nullopt});
            if (ctx.failed()) {
                return;
            }
            if (m.valid() && out.version() > jobset::versions::current) {
                ctx.report(ErrorCode::UnsupportedVersion, "/meta/version",
                           "schema version " + std::to_string(out.version()) + " is newer than the newest supported version " +
                               std::to_string(jobset::versions::current));
            }
            out.meta_extra() = m.finish();
            out.meta_extra().erase("version");
        }

    }  // namespace

    Result<ReadResult<Jobset>> jobset_from_json(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, display_path("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        Jobset out;
        read_meta(ctx, document, out);
        ObjectReader r(ctx, document, "");
        r.required("jobs", out.jobs(), array_of(JobEntryParser{}));
        r.required("outputs", out.outputs(), array_of(OutputEntryParser{}));
        if (!ctx.failed()) {
            report_duplicates(ctx, ids_of<jobset::JobEntry, jobset::Job>(out.jobs(), "/jobs"), "job");
        }
        if (!ctx.failed()) {
            report_duplicates(ctx, ids_of<jobset::OutputEntry, jobset::Output>(out.outputs(), "/outputs"), "output");
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        out.extra() = r.finish();
        // Always written from the typed members.
        out.extra().erase("meta");
        out.extra().erase("jobs");
        out.extra().erase("outputs");
        return ReadResult<Jobset>{std::move(out), ctx.take_diagnostics()};
    }

    Result<ReadResult<Jobset>> parse_jobset(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Jobsets are plain JSON: comments are a syntax error.
        auto document = parse_json_text(text, ctx, /*allow_comments=*/false);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        auto diagnostics = ctx.take_diagnostics();
        auto result = jobset_from_json(*document, options);
        if (!result) {
            return result;
        }
        diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
        result->diagnostics = std::move(diagnostics);
        return result;
    }

    Result<Jobset> parse_jobset(std::string_view text) {
        auto result = parse_jobset(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<Jobset>> read_jobset(const std::filesystem::path& path, const ReadOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = detail::read_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_jobset(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Jobset> read_jobset(const std::filesystem::path& path) {
        auto result = read_jobset(path, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing -------------------------------------------------------------------

    namespace {

        Json settings_object(WriteContext& ctx, const std::string& path, const Json& settings) {
            if (!settings.is_object()) {
                ctx.fail(ErrorCode::TypeMismatch, path, "job settings must be a JSON object, found " + describe(settings));
                return Json::object();
            }
            return settings;
        }

        Json encode_job(WriteContext& ctx, const std::string& path, const jobset::Job& v) {
            ObjectWriter w(ctx, path, v.extra);
            w.required("id", v.id);
            w.required("type", v.type);
            w.required("description", v.description);
            w.required("settings", settings_object(ctx, child_path(path, "settings"), v.settings));
            return w.take();
        }

        Json encode_output(WriteContext& ctx, const std::string& path, const jobset::Output& v) {
            ObjectWriter settings(ctx, child_path(path, "settings"), v.settings_extra);
            settings.optional("output_path", v.output_path);
            settings.optional("format", v.format);
            ObjectWriter w(ctx, path, v.extra);
            w.required("id", v.id);
            w.required("type", std::string(to_string(v.type)));
            w.required("only", v.only);
            w.required("description", v.description);
            w.required("settings", settings.take());
            return w.take();
        }

        Result<Json> encode_jobset(const Jobset& jobset) {
            WriteContext ctx;
            ObjectWriter meta(ctx, "/meta", jobset.meta_extra());
            meta.required("version", jobset::versions::current);
            Json jobs = Json::array();
            for (std::size_t i = 0; i < jobset.jobs().size(); ++i) {
                std::visit(
                    [&](const auto& entry) {
                        using T = std::decay_t<decltype(entry)>;
                        if constexpr (std::is_same_v<T, jobset::Job>) {
                            jobs.push_back(encode_job(ctx, index_path("/jobs", i), entry));
                        } else {
                            jobs.push_back(entry.record);
                        }
                    },
                    jobset.jobs()[i]);
            }
            Json outputs = Json::array();
            for (std::size_t i = 0; i < jobset.outputs().size(); ++i) {
                std::visit(
                    [&](const auto& entry) {
                        using T = std::decay_t<decltype(entry)>;
                        if constexpr (std::is_same_v<T, jobset::Output>) {
                            outputs.push_back(encode_output(ctx, index_path("/outputs", i), entry));
                        } else {
                            outputs.push_back(entry.record);  // never rewritten canonically
                        }
                    },
                    jobset.outputs()[i]);
            }
            ObjectWriter root(ctx, "", jobset.extra());
            root.required("meta", meta.take());
            root.required("jobs", jobs);
            root.required("outputs", outputs);
            if (ctx.failed()) {
                return std::unexpected(*ctx.error());
            }
            return root.take();
        }

        std::optional<Error> version_problem(const Jobset& jobset, bool allow_downgrade) {
            if (jobset.version() > jobset::versions::current && !allow_downgrade) {
                return Error{
                    ErrorCode::UnsupportedVersion, "/meta/version: schema version " + std::to_string(jobset.version()) +
                                                       " is newer than the newest supported version " + std::to_string(jobset::versions::current) +
                                                       "; writing would discard information"};
            }
            return std::nullopt;
        }

        /// What a canonical writer refuses beyond what strict reading refuses:
        /// non-canonical (including empty) ids, an empty job type, a missing or empty
        /// output path, a format on a folder, and an id listed more than once in an
        /// output's `only`.
        std::vector<Error> canonical_problems(const Jobset& jobset) {
            std::vector<Error> problems;
            const auto check_id = [&](const Uuid& id, const std::string& path) {
                if (!id.is_canonical()) {
                    problems.push_back(Error{ErrorCode::InvalidValue, path + ": \"" + id.str() + "\" is not a canonical (lower-case 8-4-4-4-12) UUID"});
                }
            };
            for (std::size_t i = 0; i < jobset.jobs().size(); ++i) {
                if (const auto* job = std::get_if<jobset::Job>(&jobset.jobs()[i])) {
                    const std::string path = index_path("/jobs", i);
                    check_id(job->id, child_path(path, "id"));
                    if (job->type.empty()) {
                        problems.push_back(Error{ErrorCode::InvalidValue, child_path(path, "type") + ": job type is empty"});
                    }
                }
            }
            for (std::size_t i = 0; i < jobset.outputs().size(); ++i) {
                const auto* output = std::get_if<jobset::Output>(&jobset.outputs()[i]);
                if (!output) {
                    continue;
                }
                const std::string path = index_path("/outputs", i);
                check_id(output->id, child_path(path, "id"));
                const std::string settings = child_path(path, "settings");
                if (!output->output_path) {
                    problems.push_back(Error{ErrorCode::MissingRequiredField, settings + ": output_path is missing"});
                } else if (output->output_path->empty()) {
                    problems.push_back(Error{ErrorCode::InvalidValue, child_path(settings, "output_path") + ": output path is empty"});
                }
                if (output->format && output->type != jobset::OutputType::Archive) {
                    problems.push_back(Error{ErrorCode::InvalidValue, child_path(settings, "format") + ": only an archive output has a format"});
                }
                std::map<Uuid, std::size_t> seen;
                for (std::size_t k = 0; k < output->only.size(); ++k) {
                    const auto [it, inserted] = seen.emplace(output->only[k], k);
                    if (!inserted) {
                        problems.push_back(Error{
                            ErrorCode::DuplicateEntry, index_path(child_path(path, "only"), k) + ": job id \"" + output->only[k].str() +
                                                           "\" is already listed at index " + std::to_string(it->second)});
                    }
                }
            }
            return problems;
        }

    }  // namespace

    Result<Json> jobset_to_json(const Jobset& jobset, const WriteOptions& options) {
        if (auto error = check_write_options(options)) {
            return std::unexpected(*error);
        }
        if (auto error = version_problem(jobset, options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto document = encode_jobset(jobset);
        if (!document) {
            return document;
        }
        if (auto error = check_representable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = jobset_from_json(*document, ReadOptions{}); !reread) {
                return std::unexpected(reread.error());
            }
            if (auto problems = canonical_problems(jobset); !problems.empty()) {
                return std::unexpected(problems.front());
            }
        }
        return document;
    }

    Result<std::string> serialize_jobset(const Jobset& jobset, const WriteOptions& options) {
        auto document = jobset_to_json(jobset, options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return dump_document(*document, options.indent);
    }

    Result<void> write_jobset(const std::filesystem::path& path, const Jobset& jobset, const WriteOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = serialize_jobset(jobset, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existing_version = [](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = read_jobset(p, ReadOptions{.validation = Validation::Lenient});
            return existing ? std::optional(existing->value.version()) : std::nullopt;
        };
        if (auto error =
                detail::existing_version_problem(path, "jobset", "schema", jobset::versions::current, options.allow_version_downgrade, existing_version)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::json_syntax(false),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_jobset(t, o); }));
        return write_file_atomically(path, written);
    }

    std::vector<Error> validate_jobset(const Jobset& jobset) {
        std::vector<Error> problems;
        if (auto error = version_problem(jobset, false)) {
            problems.push_back(*error);
        }
        auto document = encode_jobset(jobset);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        if (auto error = check_representable(*document)) {
            problems.push_back(*error);
        }
        if (auto reread = jobset_from_json(*document, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        auto canonical = canonical_problems(jobset);
        problems.insert(problems.end(), canonical.begin(), canonical.end());
        return problems;
    }

}  // namespace kicad
