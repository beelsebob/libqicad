/// @file
/// Jobsets (.kicad_jobset): model helpers, reading, writing and validation.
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

#include "Detail/Files.hpp"
#include "Detail/Layout.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Writer.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/Jobset/Entries.hpp"
#include "QiCad/Jobset/Job.hpp"
#include "QiCad/Jobset/KeptRecord.hpp"
#include "QiCad/Jobset/Output.hpp"

namespace qicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::array<std::string_view, 40> jobTypes = {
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

        constexpr std::array<std::string_view, 2> deprecatedJobTypes = {"pcb_export_hpgl", "sch_export_plot_hpgl"};

        constexpr std::string_view extension = ".kicad_jobset";

    }  // namespace

    // --- model ---------------------------------------------------------------------

    std::span<const std::string_view> jobset::registeredJobTypes() noexcept {
        return jobTypes;
    }

    bool jobset::isRegisteredJobType(std::string_view type) noexcept {
        return std::find(jobTypes.begin(), jobTypes.end(), type) != jobTypes.end();
    }

    bool jobset::isDeprecatedJobType(std::string_view type) noexcept {
        return std::find(deprecatedJobTypes.begin(), deprecatedJobTypes.end(), type) != deprecatedJobTypes.end();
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

    const jobset::Job* Jobset::findJob(const Uuid& id) const noexcept {
        for (const auto& entry : jobs()) {
            if (const auto* job = qicad::getIf<jobset::Job>(&entry); job && job->id == id) {
                return job;
            }
        }
        return nullptr;
    }

    jobset::Job jobset::makeJob(std::string type) {
        jobset::Job job;
        job.id = newUuid();
        job.type = std::move(type);
        job.settings = Json{{"description", ""}};
        return job;
    }

    jobset::Output jobset::makeOutput(jobset::OutputType type, std::string outputPath) {
        jobset::Output output;
        output.id = newUuid();
        output.type = type;
        output.outputPath = std::move(outputPath);
        if (type == jobset::OutputType::Archive) {
            output.format = "zip";
        }
        return output;
    }

    std::vector<const jobset::Job*> selectedJobs(const Jobset& jobset, const jobset::Output& output) {
        std::vector<const jobset::Job*> selected;
        if (output.only.empty()) {
            for (const auto& entry : jobset.jobs()) {
                if (const auto* job = qicad::getIf<jobset::Job>(&entry)) {
                    selected.push_back(job);
                }
            }
            return selected;
        }
        for (const auto& id : output.only) {
            if (const jobset::Job* job = jobset.findJob(id)) {
                selected.push_back(job);
            }
        }
        return selected;
    }

    // --- reading -------------------------------------------------------------------

    namespace {

        const StringParser anyString{};
        const UuidParser anyUuid{};

        /// An absent description is the empty string.
        void readDescription(ObjectReader& r, std::string& out) {
            std::optional<std::string> description;
            r.optional("description", description, anyString);
            out = description.value_or(std::string());
        }

        const auto jobRecord = objectOf<jobset::Job>([](ObjectReader& r, jobset::Job& v) {
            r.required("id", v.id, anyUuid);
            r.required("type", v.type, anyString);
            readDescription(r, v.description);
            r.required("settings", v.settings, AnyObjectParser{});
        });

        /// A job, or (leniently) the record kept verbatim when it is not one.
        struct JobEntryParser {
            std::optional<jobset::JobEntry> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (auto job = jobRecord(ctx, value, path)) {
                    return jobset::JobEntry{std::move(*job)};
                }
                if (ctx.failed()) {
                    return std::nullopt;
                }
                return jobset::JobEntry{jobset::KeptRecord{value}};
            }
        };

        /// Reads where a job's output goes: to a folder or an archive.
        struct OutputTypeParser {
            std::optional<jobset::OutputType> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = anyString(ctx, value, path);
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
                    ctx.typeMismatch(path, "an object", value);
                    return std::nullopt;
                }
                jobset::Output out;
                ObjectReader r(ctx, value, path);
                r.required("type", out.type, OutputTypeParser{});
                if (!r.valid()) {
                    return std::nullopt;  // Nothing else can be interpreted without the type.
                }
                std::optional<Uuid> id;
                r.optional("id", id, anyUuid);
                if (id) {
                    out.id = std::move(*id);
                } else if (!value.contains("id")) {
                    out.id = newUuid();
                    out.idAllocated = true;
                } else {
                    r.invalidate();
                }
                // A wrongly typed element is not dropped: the record is kept verbatim.
                std::optional<UuidList> only;
                r.optional("only", only, arrayOf(anyUuid));
                if (only && only->size() == value.at("only").size()) {
                    out.only = std::move(*only);
                } else if (value.contains("only")) {
                    r.invalidate();
                }
                readDescription(r, out.description);
                Json settings;
                r.required("settings", settings, AnyObjectParser{});
                if (ctx.failed() || !r.valid()) {
                    return std::nullopt;
                }
                ObjectReader s(ctx, settings, childPath(path, "settings"));
                // Optional on reading (the writer refuses a missing path, and a missing
                // format is "zip"), but a value that is not a string is not one.
                s.optional("output_path", out.outputPath, anyString);
                if (out.type == jobset::OutputType::Archive) {
                    s.optional("format", out.format, anyString);
                }
                const bool rejected = (settings.contains("output_path") && !out.outputPath) ||
                                      (out.type == jobset::OutputType::Archive && settings.contains("format") && !out.format);
                if (ctx.failed() || rejected) {
                    return std::nullopt;
                }
                out.settingsExtra = s.finish();
                out.extra = r.finish();
                return out;
            }
        };

        /// Report every id in `ids` (with its JSON Pointer) that repeats an earlier one.
        void reportDuplicates(ParseContext& ctx, const std::vector<std::pair<Uuid, std::string>>& ids, std::string_view what) {
            std::map<Uuid, std::string> seen;
            for (const auto& [id, path] : ids) {
                const auto [it, inserted] = seen.emplace(id, path);
                if (!inserted) {
                    ctx.report(ErrorCode::DuplicateEntry, path, std::string(what) + " id \"" + id.str() + "\" is already used by " + displayPath(it->second));
                    if (ctx.failed()) {
                        return;
                    }
                }
            }
        }

        template <class Entry, class Record>
        std::vector<std::pair<Uuid, std::string>> entryIds(const std::vector<Entry>& entries, std::string_view array) {
            std::vector<std::pair<Uuid, std::string>> ids;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (const auto* record = qicad::getIf<Record>(&entries[i])) {
                    ids.emplace_back(record->id, childPath(indexPath(array, i), "id"));
                }
            }
            return ids;
        }

        /// `meta`: exactly a positive integer version, which must not be newer than
        /// the supported one.
        void readMetadata(ParseContext& ctx, const Json& document, jobset::Content& out) {
            const auto it = document.find("meta");
            if (it == document.end()) {
                ctx.report(ErrorCode::MissingRequiredField, "", "required member \"meta\" is missing");
                return;
            }
            if (!it->is_object()) {
                ctx.typeMismatch("/meta", "an object", *it);
                return;
            }
            ObjectReader m(ctx, *it, "/meta");
            m.required("version", out.version, IntegerParser{.min = 1, .max = std::nullopt});
            if (ctx.failed()) {
                return;
            }
            if (m.valid() && out.version > jobset::versions::current) {
                ctx.report(ErrorCode::UnsupportedVersion, "/meta/version",
                           "schema version " + std::to_string(out.version) + " is newer than the newest supported version " +
                               std::to_string(jobset::versions::current));
            }
            out.metadataExtra = m.finish();
            out.metadataExtra.erase("version");
        }

    }  // namespace

    Result<ReadResult<Jobset>> Jobset::fromJson(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, displayPath("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        jobset::Content out;
        readMetadata(ctx, document, out);
        ObjectReader r(ctx, document, "");
        r.required("jobs", out.jobs, arrayOf(JobEntryParser{}));
        r.required("outputs", out.outputs, arrayOf(OutputEntryParser{}));
        if (!ctx.failed()) {
            reportDuplicates(ctx, entryIds<jobset::JobEntry, jobset::Job>(out.jobs, "/jobs"), "job");
        }
        if (!ctx.failed()) {
            reportDuplicates(ctx, entryIds<jobset::OutputEntry, jobset::Output>(out.outputs, "/outputs"), "output");
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        out.extra = r.finish();
        // Always written from the typed members.
        out.extra.erase("meta");
        out.extra.erase("jobs");
        out.extra.erase("outputs");
        return ReadResult<Jobset>{Jobset(std::move(out)), ctx.takeDiagnostics()};
    }

    Result<ReadResult<Jobset>> Jobset::parse(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Jobsets are plain JSON: comments are a syntax error.
        auto document = parseJsonText(text, ctx, /*allowComments=*/false);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        auto diagnostics = ctx.takeDiagnostics();
        auto result = Jobset::fromJson(*document, options);
        if (!result) {
            return result;
        }
        diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
        result->diagnostics = std::move(diagnostics);
        return result;
    }

    Result<Jobset> Jobset::parse(std::string_view text) {
        auto result = Jobset::parse(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<Jobset>> Jobset::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = detail::readFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = Jobset::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<Jobset> Jobset::read(const std::filesystem::path& path) {
        auto result = Jobset::read(path, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing -------------------------------------------------------------------

    namespace {

        Json settingsObject(WriteContext& ctx, const std::string& path, const Json& settings) {
            if (!settings.is_object()) {
                ctx.fail(ErrorCode::TypeMismatch, path, "job settings must be a JSON object, found " + describe(settings));
                return Json::object();
            }
            return settings;
        }

        Json encodeJob(WriteContext& ctx, const std::string& path, const jobset::Job& v) {
            ObjectWriter w(ctx, path, v.extra);
            w.required("id", v.id);
            w.required("type", v.type);
            w.required("description", v.description);
            w.required("settings", settingsObject(ctx, childPath(path, "settings"), v.settings));
            return w.take();
        }

        Json encodeOutput(WriteContext& ctx, const std::string& path, const jobset::Output& v) {
            ObjectWriter settings(ctx, childPath(path, "settings"), v.settingsExtra);
            settings.optional("output_path", v.outputPath);
            settings.optional("format", v.format);
            ObjectWriter w(ctx, path, v.extra);
            w.required("id", v.id);
            w.required("type", std::string(to_string(v.type)));
            w.required("only", v.only);
            w.required("description", v.description);
            w.required("settings", settings.take());
            return w.take();
        }

        Result<Json> encodeJobset(const Jobset& jobset) {
            WriteContext ctx;
            ObjectWriter metadata(ctx, "/meta", jobset.metadataExtra());
            metadata.required("version", jobset::versions::current);
            Json jobs = Json::array();
            for (std::size_t i = 0; i < jobset.jobs().size(); ++i) {
                qicad::visit(
                    [&](const auto& entry) {
                        using T = std::decay_t<decltype(entry)>;
                        if constexpr (std::is_same_v<T, jobset::Job>) {
                            jobs.push_back(encodeJob(ctx, indexPath("/jobs", i), entry));
                        } else {
                            jobs.push_back(entry.record);
                        }
                    },
                    jobset.jobs()[i]);
            }
            Json outputs = Json::array();
            for (std::size_t i = 0; i < jobset.outputs().size(); ++i) {
                qicad::visit(
                    [&](const auto& entry) {
                        using T = std::decay_t<decltype(entry)>;
                        if constexpr (std::is_same_v<T, jobset::Output>) {
                            outputs.push_back(encodeOutput(ctx, indexPath("/outputs", i), entry));
                        } else {
                            outputs.push_back(entry.record);  // never rewritten canonically
                        }
                    },
                    jobset.outputs()[i]);
            }
            ObjectWriter root(ctx, "", jobset.extra());
            root.required("meta", metadata.take());
            root.required("jobs", jobs);
            root.required("outputs", outputs);
            if (ctx.failed()) {
                return std::unexpected(*ctx.error());
            }
            return root.take();
        }

        std::optional<Error> versionProblem(const Jobset& jobset, bool allowDowngrade) {
            if (jobset.version() > jobset::versions::current && !allowDowngrade) {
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
        std::vector<Error> canonicalProblems(const Jobset& jobset) {
            std::vector<Error> problems;
            const auto checkId = [&](const Uuid& id, const std::string& path) {
                if (!id.isCanonical()) {
                    problems.push_back(Error{ErrorCode::InvalidValue, path + ": \"" + id.str() + "\" is not a canonical (lower-case 8-4-4-4-12) UUID"});
                }
            };
            for (std::size_t i = 0; i < jobset.jobs().size(); ++i) {
                if (const auto* job = qicad::getIf<jobset::Job>(&jobset.jobs()[i])) {
                    const std::string path = indexPath("/jobs", i);
                    checkId(job->id, childPath(path, "id"));
                    if (job->type.empty()) {
                        problems.push_back(Error{ErrorCode::InvalidValue, childPath(path, "type") + ": job type is empty"});
                    }
                }
            }
            for (std::size_t i = 0; i < jobset.outputs().size(); ++i) {
                const auto* output = qicad::getIf<jobset::Output>(&jobset.outputs()[i]);
                if (!output) {
                    continue;
                }
                const std::string path = indexPath("/outputs", i);
                checkId(output->id, childPath(path, "id"));
                const std::string settings = childPath(path, "settings");
                if (!output->outputPath) {
                    problems.push_back(Error{ErrorCode::MissingRequiredField, settings + ": output_path is missing"});
                } else if (output->outputPath->empty()) {
                    problems.push_back(Error{ErrorCode::InvalidValue, childPath(settings, "output_path") + ": output path is empty"});
                }
                if (output->format && output->type != jobset::OutputType::Archive) {
                    problems.push_back(Error{ErrorCode::InvalidValue, childPath(settings, "format") + ": only an archive output has a format"});
                }
                std::map<Uuid, std::size_t> seen;
                for (std::size_t k = 0; k < output->only.size(); ++k) {
                    const auto [it, inserted] = seen.emplace(output->only[k], k);
                    if (!inserted) {
                        problems.push_back(Error{
                            ErrorCode::DuplicateEntry, indexPath(childPath(path, "only"), k) + ": job id \"" + output->only[k].str() +
                                                           "\" is already listed at index " + std::to_string(it->second)});
                    }
                }
            }
            return problems;
        }

    }  // namespace

    Result<Json> Jobset::toJson(const WriteOptions& options) const {
        const auto& jobset = *this;
        if (auto error = checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        if (auto error = versionProblem(jobset, options.allowVersionDowngrade)) {
            return std::unexpected(*error);
        }
        auto document = encodeJobset(jobset);
        if (!document) {
            return document;
        }
        if (auto error = checkRepresentable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = Jobset::fromJson(*document, ReadOptions{}); !reread) {
                return std::unexpected(reread.error());
            }
            if (auto problems = canonicalProblems(jobset); !problems.empty()) {
                return std::unexpected(problems.front());
            }
        }
        return document;
    }

    Result<std::string> Jobset::serialize(const WriteOptions& options) const {
        const auto& jobset = *this;
        auto document = jobset.toJson(options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return dumpDocument(*document, options.indent);
    }

    Result<void> Jobset::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& jobset = *this;
        if (path.extension() != extension) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""});
        }
        auto text = jobset.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existingVersion = [](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = Jobset::read(p, ReadOptions{.validation = Validation::Lenient});
            return existing ? std::optional(existing->value.version()) : std::nullopt;
        };
        if (auto error = detail::existingVersionProblem(path, "jobset", "schema", jobset::versions::current, options.allowVersionDowngrade, existingVersion)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::jsonSyntax(false),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Jobset::parse(t, o); }));
        auto saved = writeFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    std::vector<Error> Jobset::validate() const {
        const auto& jobset = *this;
        std::vector<Error> problems;
        if (auto error = versionProblem(jobset, false)) {
            problems.push_back(*error);
        }
        auto document = encodeJobset(jobset);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        if (auto error = checkRepresentable(*document)) {
            problems.push_back(*error);
        }
        if (auto reread = Jobset::fromJson(*document, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        auto canonical = canonicalProblems(jobset);
        problems.insert(problems.end(), canonical.begin(), canonical.end());
        return problems;
    }

}  // namespace qicad
