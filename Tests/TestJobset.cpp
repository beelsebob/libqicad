/// @file
/// Reading, writing and validating .kicad_jobset documents.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/Jobset/Job.hpp"
#include "QiCad/Jobset/KeptRecord.hpp"
#include "QiCad/Jobset/Output.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::Json;
    using qicad::Validation;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    constexpr std::string_view jobA = "11111111-1111-4111-8111-111111111111";
    constexpr std::string_view jobB = "22222222-2222-4222-8222-222222222222";
    constexpr std::string_view outputA = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";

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

    qicad::Result<qicad::Jobset> strict(const Json& document) {
        return qicad::Jobset::parse(document.dump());
    }

    qicad::ReadResult<qicad::Jobset> lenient(const Json& document) {
        auto result = qicad::Jobset::parse(document.dump(), qicad::ReadOptions{.validation = Validation::Lenient});
        REQUIRE_OK(result);
        return std::move(*result);
    }

    void checkRefused(const Json& document, ErrorCode code, std::string_view location) {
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
        REQUIRE(qicad::holdsAlternative<T>(entries[index]));
        return qicad::get<T>(entries[index]);
    }

    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("qicad_jobset_test_" + std::to_string(counter()++));
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _path;
    };

}  // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("jobset: full fixture is read") {
    const auto jobset = qicad::Jobset::parse(fixture("full.kicad_jobset"));
    REQUIRE_OK(jobset);
    CHECK_EQ(jobset->version(), 1);
    REQUIRE(jobset->jobs().size() == 4U);
    const auto& gerbers = entry<qicad::jobset::Job>(jobset->jobs(), 0);
    CHECK_EQ(gerbers.id, qicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01"));
    CHECK_EQ(gerbers.type, std::string("pcb_export_gerbers"));
    CHECK_EQ(gerbers.description, std::string("Fabrication Gerbers"));
    CHECK(gerbers.settings.at("precision") == 6);
    CHECK(gerbers.isRegistered());
    // An absent description is empty.
    CHECK(entry<qicad::jobset::Job>(jobset->jobs(), 2).description.empty());
    // An unregistered type is kept, with its settings, but unavailable.
    const auto& future = entry<qicad::jobset::Job>(jobset->jobs(), 3);
    CHECK(!future.isRegistered());
    CHECK(future.settings.at("widget_mode") == Json::array({1, 2, 3}));

    REQUIRE(jobset->outputs().size() == 2U);
    const auto& archive = entry<qicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(archive.type == qicad::jobset::OutputType::Archive);
    CHECK_EQ(archive.outputPath, std::string("${PROJECTNAME}-fab.zip"));
    CHECK_EQ(archive.format, std::string("zip"));
    CHECK_EQ(archive.description, std::string("Fab package"));
    CHECK(!archive.idAllocated);
    const auto& folder = entry<qicad::jobset::Output>(jobset->outputs(), 1);
    CHECK(folder.type == qicad::jobset::OutputType::Folder);
    CHECK(folder.only.empty());
}

TEST_CASE("jobset: selection follows only") {
    const auto jobset = qicad::Jobset::parse(fixture("full.kicad_jobset"));
    REQUIRE_OK(jobset);
    // A nonempty only: listed jobs in only order.
    const auto fabrication = qicad::selectedJobs(*jobset, entry<qicad::jobset::Output>(jobset->outputs(), 0));
    REQUIRE(fabrication.size() == 2U);
    CHECK_EQ(fabrication[0]->type, std::string("pcb_export_drill"));
    CHECK_EQ(fabrication[1]->type, std::string("pcb_export_gerbers"));
    // An empty only: every job in jobs order.
    const auto all = qicad::selectedJobs(*jobset, entry<qicad::jobset::Output>(jobset->outputs(), 1));
    REQUIRE(all.size() == 4U);
    CHECK_EQ(all[3]->type, std::string("future_export_widget"));

    // Unknown ids are ignored; repeated ids repeat the job.
    qicad::jobset::Output output = entry<qicad::jobset::Output>(jobset->outputs(), 1);
    output.only = {
        qicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c03"), qicad::Uuid("00000000-0000-4000-8000-000000000000"),
        qicad::Uuid("3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c03")};
    const auto repeated = qicad::selectedJobs(*jobset, output);
    REQUIRE(repeated.size() == 2U);
    CHECK(repeated[0] == repeated[1]);
}

TEST_CASE("jobset: registered job types") {
    CHECK_EQ(qicad::jobset::registeredJobTypes().size(), 34U);
    CHECK(qicad::jobset::isRegisteredJobType("pcb_export_hyperlynx"));
    // Registered before, and no longer.
    for (const char* former : {"fp_diff", "gerber_diff", "gerber_export_png", "gerber_info", "pcb_diff", "sch_diff", "sym_diff"}) {
        CHECK(!qicad::jobset::isRegisteredJobType(former));
    }
    CHECK(qicad::jobset::isRegisteredJobType("special_execute"));
    CHECK(qicad::jobset::isRegisteredJobType("pcb_export_bom"));
    CHECK(!qicad::jobset::isRegisteredJobType("PCB_DRC"));
    CHECK(!qicad::jobset::isRegisteredJobType("pcb_"));
    CHECK(qicad::jobset::isDeprecatedJobType("pcb_export_hpgl"));
    CHECK(qicad::jobset::isDeprecatedJobType("sch_export_plot_hpgl"));
    CHECK(!qicad::jobset::isDeprecatedJobType("pcb_export_ps"));
}

TEST_CASE("jobset: header errors") {
    CHECK(!qicad::Jobset::parse("[]"));
    const auto syntax = qicad::Jobset::parse("{");
    REQUIRE(!syntax);
    CHECK(syntax.error().code == ErrorCode::InvalidJson);
    // Plain JSON: no comments.
    const auto comment = qicad::Jobset::parse("// note\n" + minimal().dump());
    REQUIRE(!comment);
    CHECK(comment.error().code == ErrorCode::InvalidJson);

    Json doc = minimal();
    doc.erase("meta");
    checkRefused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc = minimal();
    doc["meta"] = Json::object();
    checkRefused(doc, ErrorCode::MissingRequiredField, "/meta");
    doc["meta"]["version"] = "1";
    checkRefused(doc, ErrorCode::TypeMismatch, "/meta/version");
    doc["meta"]["version"] = 0;
    checkRefused(doc, ErrorCode::OutOfRange, "/meta/version");
    doc["meta"]["version"] = 2;
    checkRefused(doc, ErrorCode::UnsupportedVersion, "/meta/version");
    doc = minimal();
    doc["jobs"] = Json::object();
    checkRefused(doc, ErrorCode::TypeMismatch, "/jobs");
    doc = minimal();
    doc.erase("outputs");
    checkRefused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc = minimal();
    doc["outputs"].push_back(doc["outputs"][0]);
    doc["outputs"][1]["only"] = Json::array({jobA, jobA});  // repeats are accepted on reading
    checkRefused(doc, ErrorCode::DuplicateEntry, "/outputs/1/id");
}

TEST_CASE("jobset: record errors") {
    Json doc = minimal();
    doc["jobs"][0].erase("type");
    checkRefused(doc, ErrorCode::MissingRequiredField, "/jobs/0");
    doc = minimal();
    doc["jobs"][1].erase("id");
    checkRefused(doc, ErrorCode::MissingRequiredField, "/jobs/1");
    doc = minimal();
    doc["jobs"][0]["settings"] = Json::array();
    checkRefused(doc, ErrorCode::TypeMismatch, "/jobs/0/settings");
    doc = minimal();
    doc["jobs"][1]["id"] = jobA;
    checkRefused(doc, ErrorCode::DuplicateEntry, "/jobs/1/id");
    doc = minimal();
    doc["outputs"][0]["type"] = "ftp";
    checkRefused(doc, ErrorCode::InvalidValue, "/outputs/0/type");
    doc = minimal();
    doc["outputs"][0]["only"] = Json::array({1});
    checkRefused(doc, ErrorCode::TypeMismatch, "/outputs/0/only/0");
    doc = minimal();
    doc["outputs"][0].erase("type");
    checkRefused(doc, ErrorCode::MissingRequiredField, "/outputs/0");
    doc = minimal();
    doc["outputs"][0].erase("settings");
    checkRefused(doc, ErrorCode::MissingRequiredField, "/outputs/0");
    doc = minimal();
    doc["outputs"][0]["settings"]["output_path"] = 3;
    checkRefused(doc, ErrorCode::TypeMismatch, "/outputs/0/settings/output_path");
    doc = minimal();
    doc["outputs"][0]["type"] = "archive";
    doc["outputs"][0]["settings"]["format"] = false;
    checkRefused(doc, ErrorCode::TypeMismatch, "/outputs/0/settings/format");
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
    const auto& folder = entry<qicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(folder.only.empty());
    CHECK(!folder.outputPath);
    CHECK(!folder.format);
    CHECK(folder.settingsExtra.at("format") == "zip");
    CHECK_EQ(qicad::selectedJobs(*jobset, folder).size(), 2U);
    const auto& zip = entry<qicad::jobset::Output>(jobset->outputs(), 1);
    CHECK(!zip.format);
    CHECK_EQ(zip.archiveFormat(), std::string("zip"));
    CHECK_EQ(entry<qicad::jobset::Output>(jobset->outputs(), 2).archiveFormat(), std::string("tar"));

    // Absent members stay absent when written leniently; only and the
    // description are always written.
    const auto json = jobset->toJson(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE_OK(json);
    CHECK(((*json)["outputs"][0]["only"] == Json::array()));
    CHECK(((*json)["outputs"][0]["settings"] == Json{{"format", "zip"}}));
    CHECK(((*json)["outputs"][1]["settings"] == Json{{"output_path", "a.zip"}}));
    CHECK(((*json)["outputs"][1]["description"] == ""));
    // Strictly, only the missing output path is refused.
    const auto problems = jobset->validate();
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
    const auto& output = entry<qicad::jobset::Output>(jobset->outputs(), 0);
    CHECK(output.idAllocated);
    CHECK(output.id.isCanonical());
    CHECK(output.description.empty());
    CHECK(output.settingsExtra.at("mode") == "mirror");
    CHECK(jobset->extra().at("future") == 7);
    CHECK(jobset->metadataExtra().at("note") == "x");
    // Ids compare byte for byte: "JOB-1" and "missing" are dangling.
    CHECK_EQ(qicad::selectedJobs(*jobset, output).size(), 2U);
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
    doc["outputs"].push_back(
        Json{{"id", "cccccccc-cccc-4ccc-8ccc-cccccccccccc"}, {"type", "folder"}, {"only", Json::array({jobA, 7})}, {"settings", Json{{"output_path", "out"}}}});
    doc["outputs"].push_back(
        Json{{"id", "dddddddd-dddd-4ddd-8ddd-dddddddddddd"}, {"type", "archive"}, {"settings", Json{{"output_path", "a.zip"}, {"format", 1}}}});
    const auto read = lenient(doc);
    CHECK_EQ(read.diagnostics.size(), 5U);
    const auto& keptJob = entry<qicad::jobset::KeptRecord>(read.value.jobs(), 1);
    CHECK(keptJob.record == doc["jobs"][1]);
    CHECK(entry<qicad::jobset::KeptRecord>(read.value.outputs(), 1).record == doc["outputs"][1]);
    CHECK(entry<qicad::jobset::KeptRecord>(read.value.outputs(), 2).record == "not an output");
    CHECK(entry<qicad::jobset::KeptRecord>(read.value.outputs(), 3).record == doc["outputs"][3]);
    CHECK(entry<qicad::jobset::KeptRecord>(read.value.outputs(), 4).record == doc["outputs"][4]);
    // Kept records are never selected.
    CHECK_EQ(qicad::selectedJobs(read.value, entry<qicad::jobset::Output>(read.value.outputs(), 0)).size(), 1U);

    // Written back verbatim leniently; refused strictly.
    const auto text = read.value.serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE_OK(text);
    CHECK(Json::parse(*text) == doc);
    CHECK(!read.value.serialize());
    CHECK_EQ(read.value.validate().size(), 5U);

    // Duplicates are diagnostics.
    Json duplicates = minimal();
    duplicates["jobs"][1]["id"] = jobA;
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
    const auto refused = read.value.serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    const auto downgraded = read.value.toJson(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(downgraded);
    CHECK(downgraded->at("meta").at("version") == 1);
}

// --- writing ---------------------------------------------------------------------

TEST_CASE("jobset: round trip is lossless") {
    const std::string original = fixture("full.kicad_jobset");
    const auto first = qicad::Jobset::parse(original);
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = qicad::Jobset::parse(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // The only difference: the job without a description gains an empty one.
    Json expected = Json::parse(original);
    expected["jobs"][2]["description"] = "";
    CHECK(Json::parse(*text) == expected);
    CHECK(first->validate().empty());
}

TEST_CASE("jobset: a new jobset is written canonically") {
    qicad::Jobset jobset = qicad::Jobset();
    qicad::jobset::Job drc = qicad::jobset::makeJob("pcb_drc");
    drc.settings["output_filename"] = "drc.rpt";
    const qicad::Uuid drcId = drc.id;
    REQUIRE_OK(jobset.transaction("Edit", [&](auto& m) { m.addJob(std::move(drc)); }));
    REQUIRE_OK(jobset.transaction("Edit", [&](auto& m) { m.addJob(qicad::jobset::makeJob("sch_erc")); }));
    qicad::jobset::Output archive = qicad::jobset::makeOutput(qicad::jobset::OutputType::Archive, "fab.zip");
    archive.only = {drcId};
    REQUIRE_OK(jobset.transaction("Edit", [&](auto& m) { m.addOutput(std::move(archive)); }));
    REQUIRE_OK(jobset.transaction("Edit", [&](auto& m) { m.addOutput(qicad::jobset::makeOutput(qicad::jobset::OutputType::Folder, "out")); }));

    const auto document = jobset.toJson();
    REQUIRE_OK(document);
    CHECK(((*document)["meta"] == Json{{"version", 1}}));
    const Json& job = (*document)["jobs"][0];
    CHECK(qicad::isCanonicalUuid(job["id"].get<std::string>()));
    CHECK(job["type"] == "pcb_drc");
    CHECK(job["description"] == "");
    CHECK((job["settings"] == Json{{"description", ""}, {"output_filename", "drc.rpt"}}));
    const Json& zip = (*document)["outputs"][0];
    CHECK(zip["type"] == "archive");
    CHECK(zip["only"] == Json::array({drcId.str()}));
    CHECK(zip["description"] == "");
    CHECK((zip["settings"] == Json{{"output_path", "fab.zip"}, {"format", "zip"}}));
    const Json& folder = (*document)["outputs"][1];
    CHECK(folder["only"] == Json::array());
    CHECK((folder["settings"] == Json{{"output_path", "out"}}));

    const auto text = jobset.serialize();
    REQUIRE_OK(text);
    CHECK(!text->starts_with("\xEF\xBB\xBF"));
    const auto reread = qicad::Jobset::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == jobset);
}

TEST_CASE("jobset: strict writing refuses non-canonical material") {
    const auto base = strict(minimal());
    REQUIRE_OK(base);

    qicad::Jobset upper{*base};
    {
        auto changed = upper.jobs()[0];
        qicad::get<qicad::jobset::Job>(changed).id = qicad::Uuid("11111111-1111-4111-8111-11111111111A");
        REQUIRE_OK(upper.transaction("Edit", [&](auto& m) { return m.replaceJob(upper.jobIds()[0], changed); }));
    }
    const auto refused = upper.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidValue);
    CHECK(refused.error().message.starts_with("/jobs/0/id"));
    CHECK(upper.serialize(qicad::WriteOptions{.validation = Validation::Lenient}).has_value());

    qicad::Jobset repeated{*base};
    {
        auto changed = repeated.outputs()[0];
        qicad::get<qicad::jobset::Output>(changed).only = {qicad::Uuid(std::string(jobB)), qicad::Uuid(std::string(jobB))};
        REQUIRE_OK(repeated.transaction("Edit", [&](auto& m) { return m.replaceOutput(repeated.outputIds()[0], changed); }));
    }
    const auto twice = repeated.serialize();
    REQUIRE(!twice);
    CHECK(twice.error().code == ErrorCode::DuplicateEntry);
    CHECK(twice.error().message.starts_with("/outputs/0/only/1"));
    CHECK_EQ(repeated.validate().size(), 1U);

    qicad::Jobset duplicate{*base};
    {
        auto changed = duplicate.jobs()[1];
        qicad::get<qicad::jobset::Job>(changed).id = qicad::Uuid(std::string(jobA));
        REQUIRE_OK(duplicate.transaction("Edit", [&](auto& m) { return m.replaceJob(duplicate.jobIds()[1], changed); }));
    }
    const auto same = duplicate.serialize();
    REQUIRE(!same);
    CHECK(same.error().code == ErrorCode::DuplicateEntry);

    // Empty ids, types and output paths; a format on a folder.
    qicad::Jobset empty{*base};
    {
        auto changed = empty.jobs()[0];
        qicad::get<qicad::jobset::Job>(changed).id = qicad::Uuid();
        REQUIRE_OK(empty.transaction("Edit", [&](auto& m) { return m.replaceJob(empty.jobIds()[0], changed); }));
    }
    {
        auto changed = empty.jobs()[1];
        qicad::get<qicad::jobset::Job>(changed).type.clear();
        REQUIRE_OK(empty.transaction("Edit", [&](auto& m) { return m.replaceJob(empty.jobIds()[1], changed); }));
    }
    {
        auto changed = empty.outputs()[0];
        auto& output = qicad::get<qicad::jobset::Output>(changed);
        output.outputPath = "";
        output.format = "zip";
        REQUIRE_OK(empty.transaction("Edit", [&](auto& m) { return m.replaceOutput(empty.outputIds()[0], changed); }));
    }
    const auto empties = empty.validate();
    REQUIRE(empties.size() == 4U);
    CHECK(empties[0].message.starts_with("/jobs/0/id"));
    CHECK(empties[1].message.starts_with("/jobs/1/type"));
    CHECK(empties[2].message.starts_with("/outputs/0/settings/output_path"));
    CHECK(empties[3].message.starts_with("/outputs/0/settings/format"));
    CHECK(!empty.serialize());
    CHECK(empty.serialize(qicad::WriteOptions{.validation = Validation::Lenient}).has_value());

    // Dangling selections and any archive format are written.
    qicad::Jobset dangling{*base};
    {
        auto changed = dangling.outputs()[0];
        auto& archive = qicad::get<qicad::jobset::Output>(changed);
        archive.type = qicad::jobset::OutputType::Archive;
        archive.format = "7z";
        archive.only = {qicad::Uuid("00000000-0000-4000-8000-000000000000")};
        REQUIRE_OK(dangling.transaction("Edit", [&](auto& m) { return m.replaceOutput(dangling.outputIds()[0], changed); }));
    }
    const auto written = dangling.toJson();
    REQUIRE_OK(written);
    CHECK(((*written)["outputs"][0]["only"] == Json::array({"00000000-0000-4000-8000-000000000000"})));
    CHECK(((*written)["outputs"][0]["settings"]["format"] == "7z"));

    qicad::Jobset settings{*base};
    {
        auto changed = settings.jobs()[0];
        qicad::get<qicad::jobset::Job>(changed).settings = "none";
        REQUIRE_OK(settings.transaction("Edit", [&](auto& m) { return m.replaceJob(settings.jobIds()[0], changed); }));
    }
    const auto bad = settings.serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::TypeMismatch);

    CHECK(qicad::isCanonicalUuid(outputA));
    CHECK(!qicad::isCanonicalUuid("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa"));
    CHECK(!qicad::isCanonicalUuid("aaaaaaaa_aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
}

// --- files ---------------------------------------------------------------------------------

TEST_CASE("jobset: files") {
    const TempDirectory directory;
    const auto source = qicad::Jobset::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_jobset");
    REQUIRE_OK(source);
    const fs::path out = directory.path() / "copy.kicad_jobset";
    REQUIRE_OK(source->write(out));
    const auto copy = qicad::Jobset::read(out);
    REQUIRE_OK(copy);
    CHECK(*copy == *source);

    const auto wrong = source->write(directory.path() / "copy.json");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(!qicad::Jobset::read(directory.path() / "missing.kicad_jobset"));

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = directory.path() / "newer.kicad_jobset";
    std::ofstream(newer) << R"({"meta": {"version": 9}, "jobs": [], "outputs": []})" << '\n';
    const auto refused = source->write(newer);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(source->write(newer, qicad::WriteOptions{.allowVersionDowngrade = true}));
}

TEST_CASE("jobset: KiCad 10 has no HyperLynx export") {
    const auto jobset = qicad::Jobset::parse(
        R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01", "type": "pcb_export_hyperlynx", "settings": {"description": ""}}], "outputs": []})");
    REQUIRE_OK(jobset);
    const auto found = jobset->compatibility(qicad::KiCadRelease::V10);
    REQUIRE(found.refused.size() == 1U);
    CHECK(found.refused[0].message.find("HyperLynx") != std::string::npos);
}

TEST_CASE("jobset: no KiCad 10 runs comparisons and inspections") {
    for (const std::string type : {"fp_diff", "gerber_diff", "gerber_export_png", "gerber_info", "pcb_diff", "sch_diff", "sym_diff"}) {
        const auto jobset = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01", "type": ")" + type +
                                                 R"(", "settings": {"description": "", "other": 1}}], "outputs": []})");
        REQUIRE_OK(jobset);
        const auto found = jobset->compatibility(qicad::KiCadRelease::V10);
        REQUIRE(found.refused.size() == 1U);
        CHECK(found.refused[0].message.find(type) != std::string::npos);
        CHECK(std::get<qicad::jobset::Job>(jobset->jobs().front()).settings["other"] == 1);
    }
}
