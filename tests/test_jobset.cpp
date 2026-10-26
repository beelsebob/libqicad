// Reading, writing and validating .kicad_jobset documents.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;
    using kicad::Json;
    using kicad::Validation;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    constexpr std::string_view job_a = "11111111-1111-4111-8111-111111111111";
    constexpr std::string_view job_b = "22222222-2222-4222-8222-222222222222";
    constexpr std::string_view output_a = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";

    /// A valid document with two jobs and one folder output, as JSON to modify.
    Json minimal() {
        return Json::parse(R"({
        "meta": {"version": 1},
        "jobs": [
            {"id": "11111111-1111-4111-8111-111111111111", "type": "pcb_drc", "description": "",
             "settings": {"description": "", "output_filename": "drc.rpt"}},
            {"id": "22222222-2222-4222-8222-222222222222", "type": "sch_erc", "description": "",
             "settings": {"description": "", "output_filename": "erc.rpt"}}
        ],
        "outputs": [
            {"id": "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa", "type": "folder", "only": [], "description": "",
             "settings": {"output_path": "out"}}
        ]
    })");
    }

    kicad::Result<kicad::Jobset> strict(const Json& document) {
        return kicad::parse_jobset(document.dump());
    }

    kicad::ReadResult<kicad::Jobset> lenient(const Json& document) {
        auto result = kicad::parse_jobset(document.dump(), kicad::ReadOptions{.validation = Validation::Lenient});
        REQUIRE_OK(result);
        return std::move(*result);
    }

    void check_refused(const Json& document, ErrorCode code, std::string_view location) {
        const auto result = strict(document);
        REQUIRE(!result);
        CHECK(result.error().code == code);
        if (!result.error().message.starts_with(location)) {
            test::fail(__FILE__, __LINE__, "unexpected location in: " + result.error().message);
        }
    }

    template <class T>
    const T& entry(const auto& entries, std::size_t index) {
        REQUIRE(index < entries.size());
        REQUIRE(std::holds_alternative<T>(entries[index]));
        return std::get<T>(entries[index]);
    }

    class TempDirectory {
    public:
        TempDirectory() {
            path_ = fs::temp_directory_path() / ("kicad_rw_jobset_test_" + std::to_string(counter()++));
            fs::remove_all(path_);
            fs::create_directories(path_);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(path_, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return path_; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path path_;
    };

}  // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("jobset: full fixture is read") {
    const auto jobset = kicad::parse_jobset(fixture("full.kicad_jobset"));
    REQUIRE_OK(jobset);
    CHECK_EQ(jobset->version(), 1);
    REQUIRE(jobset->jobs().size() == 4U);
    const auto& gerbers = entry<kicad::jobset::Job>(jobset->jobs(), 0);
    CHECK_EQ(gerbers.id, kicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01"));
    CHECK_EQ(gerbers.type, std::string("pcb_export_gerbers"));
    CHECK_EQ(gerbers.description, std::string("Fabrication Gerbers"));
    CHECK(gerbers.settings.at("precision") == 6);
    CHECK(gerbers.is_registered());
    // An absent description is empty.
    CHECK(entry<kicad::jobset::Job>(jobset->jobs(), 2).description.empty());
    // An unregistered type is kept, with its settings, but unavailable.
    const auto& future = entry<kicad::jobset::Job>(jobset->jobs(), 3);
    CHECK(!future.is_registered());
    CHECK(future.settings.at("widget_mode") == Json::array({1, 2, 3}));

    REQUIRE(jobset->outputs().size() == 2U);
    const auto& archive = entry<kicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(archive.type == kicad::jobset::OutputType::Archive);
    CHECK_EQ(archive.output_path, std::string("${PROJECTNAME}-fab.zip"));
    CHECK_EQ(archive.format, std::string("zip"));
    CHECK_EQ(archive.description, std::string("Fab package"));
    CHECK(!archive.id_allocated);
    const auto& folder = entry<kicad::jobset::Output>(jobset->outputs(), 1);
    CHECK(folder.type == kicad::jobset::OutputType::Folder);
    CHECK(folder.only.empty());
}

TEST_CASE("jobset: selection follows only") {
    const auto jobset = kicad::parse_jobset(fixture("full.kicad_jobset"));
    REQUIRE_OK(jobset);
    // A nonempty only: listed jobs in only order.
    const auto fab = kicad::selected_jobs(*jobset, entry<kicad::jobset::Output>(jobset->outputs(), 0));
    REQUIRE(fab.size() == 2U);
    CHECK_EQ(fab[0]->type, std::string("pcb_export_drill"));
    CHECK_EQ(fab[1]->type, std::string("pcb_export_gerbers"));
    // An empty only: every job in jobs order.
    const auto all = kicad::selected_jobs(*jobset, entry<kicad::jobset::Output>(jobset->outputs(), 1));
    REQUIRE(all.size() == 4U);
    CHECK_EQ(all[3]->type, std::string("future_export_widget"));

    // Unknown ids are ignored; repeated ids repeat the job.
    kicad::jobset::Output output = entry<kicad::jobset::Output>(jobset->outputs(), 1);
    output.only = {
        kicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c03"), kicad::Uuid("00000000-0000-4000-8000-000000000000"),
        kicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c03")};
    const auto repeated = kicad::selected_jobs(*jobset, output);
    REQUIRE(repeated.size() == 2U);
    CHECK(repeated[0] == repeated[1]);
}

TEST_CASE("jobset: registered job types") {
    CHECK_EQ(kicad::jobset::registered_job_types().size(), 40U);
    CHECK(kicad::jobset::is_registered_job_type("special_execute"));
    CHECK(kicad::jobset::is_registered_job_type("pcb_export_bom"));
    CHECK(!kicad::jobset::is_registered_job_type("PCB_DRC"));
    CHECK(!kicad::jobset::is_registered_job_type("pcb_"));
    CHECK(kicad::jobset::is_deprecated_job_type("pcb_export_hpgl"));
    CHECK(kicad::jobset::is_deprecated_job_type("sch_export_plot_hpgl"));
    CHECK(!kicad::jobset::is_deprecated_job_type("pcb_export_ps"));
}

TEST_CASE("jobset: header errors") {
    CHECK(!kicad::parse_jobset("[]"));
    const auto syntax = kicad::parse_jobset("{");
    REQUIRE(!syntax);
    CHECK(syntax.error().code == ErrorCode::InvalidJson);
    // Plain JSON: no comments.
    const auto comment = kicad::parse_jobset("// note\n" + minimal().dump());
    REQUIRE(!comment);
    CHECK(comment.error().code == ErrorCode::InvalidJson);

    Json doc = minimal();
    doc.erase("meta");
    check_refused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc = minimal();
    doc["meta"] = Json::object();
    check_refused(doc, ErrorCode::MissingRequiredField, "/meta");
    doc["meta"]["version"] = "1";
    check_refused(doc, ErrorCode::TypeMismatch, "/meta/version");
    doc["meta"]["version"] = 0;
    check_refused(doc, ErrorCode::OutOfRange, "/meta/version");
    doc["meta"]["version"] = 2;
    check_refused(doc, ErrorCode::UnsupportedVersion, "/meta/version");
    doc = minimal();
    doc["jobs"] = Json::object();
    check_refused(doc, ErrorCode::TypeMismatch, "/jobs");
    doc = minimal();
    doc.erase("outputs");
    check_refused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc = minimal();
    doc["outputs"].push_back(doc["outputs"][0]);
    doc["outputs"][1]["only"] = Json::array({job_a, job_a});  // repeats are accepted on reading
    check_refused(doc, ErrorCode::DuplicateEntry, "/outputs/1/id");
}

TEST_CASE("jobset: record errors") {
    Json doc = minimal();
    doc["jobs"][0].erase("type");
    check_refused(doc, ErrorCode::MissingRequiredField, "/jobs/0");
    doc = minimal();
    doc["jobs"][1].erase("id");
    check_refused(doc, ErrorCode::MissingRequiredField, "/jobs/1");
    doc = minimal();
    doc["jobs"][0]["settings"] = Json::array();
    check_refused(doc, ErrorCode::TypeMismatch, "/jobs/0/settings");
    doc = minimal();
    doc["jobs"][1]["id"] = job_a;
    check_refused(doc, ErrorCode::DuplicateEntry, "/jobs/1/id");
    doc = minimal();
    doc["outputs"][0]["type"] = "ftp";
    check_refused(doc, ErrorCode::InvalidValue, "/outputs/0/type");
    doc = minimal();
    doc["outputs"][0]["only"] = Json::array({1});
    check_refused(doc, ErrorCode::TypeMismatch, "/outputs/0/only/0");
    doc = minimal();
    doc["outputs"][0].erase("type");
    check_refused(doc, ErrorCode::MissingRequiredField, "/outputs/0");
    doc = minimal();
    doc["outputs"][0].erase("settings");
    check_refused(doc, ErrorCode::MissingRequiredField, "/outputs/0");
    doc = minimal();
    doc["outputs"][0]["settings"]["output_path"] = 3;
    check_refused(doc, ErrorCode::TypeMismatch, "/outputs/0/settings/output_path");
    doc = minimal();
    doc["outputs"][0]["type"] = "archive";
    doc["outputs"][0]["settings"]["format"] = false;
    check_refused(doc, ErrorCode::TypeMismatch, "/outputs/0/settings/format");
}

TEST_CASE("jobset: optional output members") {
    Json doc = minimal();
    // A missing only selects every job.
    doc["outputs"][0].erase("only");
    // A missing output path is accepted on reading (the writer refuses it).
    doc["outputs"][0]["settings"].erase("output_path");
    // A missing archive format is zip; any other format string is kept.
    doc["outputs"].push_back(Json{{"id", "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb"}, {"type", "archive"}, {"settings", Json{{"output_path", "a.zip"}}}});
    doc["outputs"].push_back(
        Json{{"id", "cccccccc-cccc-4ccc-8ccc-cccccccccccc"}, {"type", "archive"}, {"settings", Json{{"output_path", "b.tar"}, {"format", "tar"}}}});
    // A folder's format is not an archive format: it is an unknown member.
    doc["outputs"][0]["settings"]["format"] = "zip";
    const auto jobset = strict(doc);
    REQUIRE_OK(jobset);
    const auto& folder = entry<kicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(folder.only.empty());
    CHECK(!folder.output_path);
    CHECK(!folder.format);
    CHECK(folder.settings_extra.at("format") == "zip");
    CHECK_EQ(kicad::selected_jobs(*jobset, folder).size(), 2U);
    const auto& zip = entry<kicad::jobset::Output>(jobset->outputs(), 1);
    CHECK(!zip.format);
    CHECK_EQ(zip.archive_format(), std::string("zip"));
    CHECK_EQ(entry<kicad::jobset::Output>(jobset->outputs(), 2).archive_format(), std::string("tar"));

    // Absent members stay absent when written leniently; only and the
    // description are always written.
    const auto json = kicad::jobset_to_json(*jobset, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE_OK(json);
    CHECK(((*json)["outputs"][0]["only"] == Json::array()));
    CHECK(((*json)["outputs"][0]["settings"] == Json{{"format", "zip"}}));
    CHECK(((*json)["outputs"][1]["settings"] == Json{{"output_path", "a.zip"}}));
    CHECK(((*json)["outputs"][1]["description"] == ""));
    // Strictly, only the missing output path is refused.
    const auto problems = kicad::validate_jobset(*jobset);
    REQUIRE(problems.size() == 1U);
    CHECK(problems[0].code == ErrorCode::MissingRequiredField);
    CHECK(problems[0].message.starts_with("/outputs/0/settings"));
}

TEST_CASE("jobset: compatibility input") {
    Json doc = minimal();
    // Any id spelling, empty strings, and an only entry naming no job are
    // accepted on reading.
    doc["jobs"][0]["id"] = "job-1";
    doc["jobs"][1]["id"] = "";
    doc["jobs"][1]["type"] = "";
    doc["outputs"][0]["only"] = Json::array({"job-1", "missing", "JOB-1", "job-1"});
    // A missing output id is allocated.
    doc["outputs"][0].erase("id");
    doc["outputs"][0].erase("description");
    // Unknown members are kept.
    doc["future"] = 7;
    doc["meta"]["note"] = "x";
    doc["outputs"][0]["settings"]["mode"] = "mirror";
    const auto jobset = strict(doc);
    REQUIRE_OK(jobset);
    const auto& output = entry<kicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(output.id_allocated);
    CHECK(output.id.is_canonical());
    CHECK(output.description.empty());
    CHECK(output.settings_extra.at("mode") == "mirror");
    CHECK(jobset->extra().at("future") == 7);
    CHECK(jobset->meta_extra().at("note") == "x");
    // Ids compare byte for byte: "JOB-1" and "missing" are dangling.
    CHECK_EQ(kicad::selected_jobs(*jobset, output).size(), 2U);
    CHECK_EQ(output.only.size(), 4U);
}

TEST_CASE("jobset: lenient reading keeps what it cannot interpret") {
    Json doc = minimal();
    doc["jobs"][1].erase("id");
    doc["outputs"].push_back(
        Json{{"id", "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb"}, {"type", "cloud"}, {"only", Json::array()}, {"settings", Json{{"bucket", "b"}}}});
    doc["outputs"].push_back("not an output");
    // A wrong JSON type in a known output is not extension data: the whole
    // record is kept, not repaired.
    doc["outputs"].push_back(Json{
        {"id", "cccccccc-cccc-4ccc-8ccc-cccccccccccc"}, {"type", "folder"}, {"only", Json::array({job_a, 7})}, {"settings", Json{{"output_path", "out"}}}});
    doc["outputs"].push_back(
        Json{{"id", "dddddddd-dddd-4ddd-8ddd-dddddddddddd"}, {"type", "archive"}, {"settings", Json{{"output_path", "a.zip"}, {"format", 1}}}});
    const auto read = lenient(doc);
    CHECK_EQ(read.diagnostics.size(), 5U);
    const auto& kept_job = entry<kicad::jobset::KeptRecord>(read.value.jobs(), 1);
    CHECK(kept_job.record == doc["jobs"][1]);
    CHECK(entry<kicad::jobset::KeptRecord>(read.value.outputs(), 1).record == doc["outputs"][1]);
    CHECK(entry<kicad::jobset::KeptRecord>(read.value.outputs(), 2).record == "not an output");
    CHECK(entry<kicad::jobset::KeptRecord>(read.value.outputs(), 3).record == doc["outputs"][3]);
    CHECK(entry<kicad::jobset::KeptRecord>(read.value.outputs(), 4).record == doc["outputs"][4]);
    // Kept records are never selected.
    CHECK_EQ(kicad::selected_jobs(read.value, entry<kicad::jobset::Output>(read.value.outputs(), 0)).size(), 1U);

    // Written back verbatim leniently; refused strictly.
    const auto text = kicad::serialize_jobset(read.value, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE_OK(text);
    CHECK(Json::parse(*text) == doc);
    CHECK(!kicad::serialize_jobset(read.value));
    CHECK_EQ(kicad::validate_jobset(read.value).size(), 5U);

    // Duplicates are diagnostics.
    Json duplicates = minimal();
    duplicates["jobs"][1]["id"] = job_a;
    const auto both = lenient(duplicates);
    CHECK_EQ(both.diagnostics.size(), 1U);
    CHECK(both.diagnostics[0].code == ErrorCode::DuplicateEntry);
}

TEST_CASE("jobset: future versions are read leniently but not rewritten") {
    Json doc = minimal();
    doc["meta"]["version"] = 3;
    const auto read = lenient(doc);
    CHECK_EQ(read.value.version(), 3);
    REQUIRE(read.diagnostics.size() == 1U);
    CHECK(read.diagnostics[0].code == ErrorCode::UnsupportedVersion);
    const auto refused = kicad::serialize_jobset(read.value, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    const auto downgraded = kicad::jobset_to_json(read.value, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(downgraded);
    CHECK(downgraded->at("meta").at("version") == 1);
}

// --- writing ---------------------------------------------------------------------

TEST_CASE("jobset: round trip is lossless") {
    const std::string original = fixture("full.kicad_jobset");
    const auto first = kicad::parse_jobset(original);
    REQUIRE_OK(first);
    const auto text = kicad::serialize_jobset(*first);
    REQUIRE_OK(text);
    const auto second = kicad::parse_jobset(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // The only difference: the job without a description gains an empty one.
    Json expected = Json::parse(original);
    expected["jobs"][2]["description"] = "";
    CHECK(Json::parse(*text) == expected);
    CHECK(kicad::validate_jobset(*first).empty());
}

TEST_CASE("jobset: a new jobset is written canonically") {
    kicad::Jobset jobset = kicad::Jobset();
    kicad::jobset::Job drc = kicad::jobset::make_job("pcb_drc");
    drc.settings["output_filename"] = "drc.rpt";
    const kicad::Uuid drc_id = drc.id;
    jobset.jobs().emplace_back(std::move(drc));
    jobset.jobs().emplace_back(kicad::jobset::make_job("sch_erc"));
    kicad::jobset::Output archive = kicad::jobset::make_output(kicad::jobset::OutputType::Archive, "fab.zip");
    archive.only = {drc_id};
    jobset.outputs().emplace_back(std::move(archive));
    jobset.outputs().emplace_back(kicad::jobset::make_output(kicad::jobset::OutputType::Folder, "out"));

    const auto document = kicad::jobset_to_json(jobset);
    REQUIRE_OK(document);
    CHECK(((*document)["meta"] == Json{{"version", 1}}));
    const Json& job = (*document)["jobs"][0];
    CHECK(kicad::is_canonical_uuid(job["id"].get<std::string>()));
    CHECK(job["type"] == "pcb_drc");
    CHECK(job["description"] == "");
    CHECK((job["settings"] == Json{{"description", ""}, {"output_filename", "drc.rpt"}}));
    const Json& zip = (*document)["outputs"][0];
    CHECK(zip["type"] == "archive");
    CHECK(zip["only"] == Json::array({drc_id.str()}));
    CHECK(zip["description"] == "");
    CHECK((zip["settings"] == Json{{"output_path", "fab.zip"}, {"format", "zip"}}));
    const Json& folder = (*document)["outputs"][1];
    CHECK(folder["only"] == Json::array());
    CHECK((folder["settings"] == Json{{"output_path", "out"}}));

    const auto text = kicad::serialize_jobset(jobset);
    REQUIRE_OK(text);
    CHECK(!text->starts_with("\xEF\xBB\xBF"));
    const auto reread = kicad::parse_jobset(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == jobset);
}

TEST_CASE("jobset: strict writing refuses non-canonical material") {
    const auto base = strict(minimal());
    REQUIRE_OK(base);

    kicad::Jobset upper = *base;
    std::get<kicad::jobset::Job>(upper.jobs()[0]).id = kicad::Uuid("11111111-1111-4111-8111-11111111111A");
    const auto refused = kicad::serialize_jobset(upper);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidValue);
    CHECK(refused.error().message.starts_with("/jobs/0/id"));
    CHECK(kicad::serialize_jobset(upper, kicad::WriteOptions{.validation = Validation::Lenient}).has_value());

    kicad::Jobset repeated = *base;
    std::get<kicad::jobset::Output>(repeated.outputs()[0]).only = {kicad::Uuid(std::string(job_b)), kicad::Uuid(std::string(job_b))};
    const auto twice = kicad::serialize_jobset(repeated);
    REQUIRE(!twice);
    CHECK(twice.error().code == ErrorCode::DuplicateEntry);
    CHECK(twice.error().message.starts_with("/outputs/0/only/1"));
    CHECK_EQ(kicad::validate_jobset(repeated).size(), 1U);

    kicad::Jobset duplicate = *base;
    std::get<kicad::jobset::Job>(duplicate.jobs()[1]).id = kicad::Uuid(std::string(job_a));
    const auto same = kicad::serialize_jobset(duplicate);
    REQUIRE(!same);
    CHECK(same.error().code == ErrorCode::DuplicateEntry);

    // Empty ids, types and output paths; a format on a folder.
    kicad::Jobset empty = *base;
    std::get<kicad::jobset::Job>(empty.jobs()[0]).id = kicad::Uuid();
    std::get<kicad::jobset::Job>(empty.jobs()[1]).type.clear();
    auto& output = std::get<kicad::jobset::Output>(empty.outputs()[0]);
    output.output_path = "";
    output.format = "zip";
    const auto empties = kicad::validate_jobset(empty);
    REQUIRE(empties.size() == 4U);
    CHECK(empties[0].message.starts_with("/jobs/0/id"));
    CHECK(empties[1].message.starts_with("/jobs/1/type"));
    CHECK(empties[2].message.starts_with("/outputs/0/settings/output_path"));
    CHECK(empties[3].message.starts_with("/outputs/0/settings/format"));
    CHECK(!kicad::serialize_jobset(empty));
    CHECK(kicad::serialize_jobset(empty, kicad::WriteOptions{.validation = Validation::Lenient}).has_value());

    // Dangling selections and any archive format are written.
    kicad::Jobset dangling = *base;
    auto& archive = std::get<kicad::jobset::Output>(dangling.outputs()[0]);
    archive.type = kicad::jobset::OutputType::Archive;
    archive.format = "7z";
    archive.only = {kicad::Uuid("00000000-0000-4000-8000-000000000000")};
    const auto written = kicad::jobset_to_json(dangling);
    REQUIRE_OK(written);
    CHECK(((*written)["outputs"][0]["only"] == Json::array({"00000000-0000-4000-8000-000000000000"})));
    CHECK(((*written)["outputs"][0]["settings"]["format"] == "7z"));

    kicad::Jobset settings = *base;
    std::get<kicad::jobset::Job>(settings.jobs()[0]).settings = "none";
    const auto bad = kicad::serialize_jobset(settings, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::TypeMismatch);

    CHECK(kicad::is_canonical_uuid(output_a));
    CHECK(!kicad::is_canonical_uuid("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa"));
    CHECK(!kicad::is_canonical_uuid("aaaaaaaa_aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
}

// --- files ---------------------------------------------------------------------------------

TEST_CASE("jobset: files") {
    const TempDirectory dir;
    const auto source = kicad::read_jobset(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_jobset");
    REQUIRE_OK(source);
    const fs::path out = dir.path() / "copy.kicad_jobset";
    REQUIRE_OK(kicad::write_jobset(out, *source));
    const auto copy = kicad::read_jobset(out);
    REQUIRE_OK(copy);
    CHECK(*copy == *source);

    const auto wrong = kicad::write_jobset(dir.path() / "copy.json", *source);
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(!kicad::read_jobset(dir.path() / "missing.kicad_jobset"));

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = dir.path() / "newer.kicad_jobset";
    std::ofstream(newer) << R"({"meta": {"version": 9}, "jobs": [], "outputs": []})" << '\n';
    const auto refused = kicad::write_jobset(newer, *source);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(kicad::write_jobset(newer, *source, kicad::WriteOptions{.allow_version_downgrade = true}));
}
