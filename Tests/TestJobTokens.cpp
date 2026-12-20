/// @file
/// Asking for a job's result by the token starting it gave: waiting, checking and
/// running at once, what each kind gives, and whose tokens are whose.
#include <chrono>
#include <concepts>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::ErrorCode;
    using qicad::Result;
    using qicad::board::JobKind;
    using SchematicJobKind = qicad::schematic::JobKind;

    // Each kind gives what it makes.
    static_assert(std::same_as<qicad::board::JobOutcome<JobKind::TextSubstitution>, Result<void>>);
    static_assert(std::same_as<qicad::board::JobOutcome<JobKind::DesignRules>, Result<std::shared_ptr<const qicad::drc::Report>>>);
    static_assert(std::same_as<qicad::schematic::JobOutcome<SchematicJobKind::Connectivity>, Result<std::shared_ptr<const qicad::schematic::Connectivity>>>);
    // One kind's token is no other's.
    static_assert(!std::convertible_to<qicad::board::JobToken<JobKind::ZoneFill>, qicad::board::JobToken<JobKind::DesignRules>>);

    /// Two tracks too close together, of different nets, over a zone.
    qicad::Board board(const std::string& more = "") {
        auto parsed = qicad::Board::parse(R"((kicad_pcb (version 20260206)
            (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (25 "Edge.Cuts" user))
            (net 0 "") (net 1 "GND") (net 2 "VCC")
            (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
            (segment (start 5 15.55) (end 25 15.55) (width 0.5) (layer "F.Cu") (net "GND"))
            (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29)))))" +
                                          more + ")");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    void addTrack(qicad::Board& b, double y) {
        qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{5, y}}, "F.Cu"};
        segment.end = qicad::Vector2d{20, 0};
        segment.width = 0.2;
        segment.net = qicad::NetName{"VCC"};
        REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(segment); }));
    }

    /// What `token`'s job gives, checked for until it has finished.
    template <class Document, class Token>
    auto polled(Document& document, const Token& token) {
        for (int i = 0; i < 30000; ++i) {
            if (auto found = document.checkForJob(token)) {
                return *found;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        throw std::logic_error("the job did not finish");
    }

}  // namespace

TEST_CASE("job tokens: running a job gives its result, which is in the board") {
    auto b = board();
    const auto report = b.runJob<JobKind::DesignRules>();
    REQUIRE_OK(report);
    REQUIRE(*report != nullptr);
    CHECK(*report == b.designRuleReport());
    CHECK(!(*report)->violations.empty());
    CHECK(b.isCurrent(**report));
    // Again, there is nothing to do.
    CHECK(b.runJob<JobKind::DesignRules>().value() == *report);
}

TEST_CASE("job tokens: every kind gives its own") {
    auto b = board();
    CHECK(b.runJob<JobKind::Snapshot>().has_value());
    CHECK(b.runJob<JobKind::TextSubstitution>().has_value());
    const auto index = b.runJob<JobKind::SpatialIndex>();
    CHECK(index.value() == b.spatialIndex());
    CHECK(b.runJob<JobKind::Clearances>().value() != nullptr);
    const auto fills = b.runJob<JobKind::ZoneFill>();
    REQUIRE_OK(fills);
    CHECK((*fills)->size() == 1);
    CHECK(**fills == b.zoneFills());
}

TEST_CASE("job tokens: waiting for one job is enough for it and those it needs") {
    auto b = board();
    const auto rules = b.startJob<JobKind::DesignRules>();
    const auto index = b.startJob<JobKind::SpatialIndex>();
    const auto found = b.waitForJob(index);
    REQUIRE_OK(found);
    CHECK(*found == b.spatialIndex());
    CHECK(b.jobCurrent(JobKind::TextSubstitution));
    // The other is still asked for.
    const auto report = b.waitForJob(rules);
    REQUIRE_OK(report);
    CHECK(*report == b.designRuleReport());
    CHECK(!b.jobsPending());
}

TEST_CASE("job tokens: a job and all it needs run to the end with nothing asked of the board") {
    auto b = board();
    std::mutex mutex;
    std::condition_variable changed;
    int finished = 0;
    b.setJobsReadyHandler([&] {
        const std::scoped_lock lock(mutex);
        ++finished;
        changed.notify_all();
    });
    const auto token = b.startJob<JobKind::DesignRules>();
    {
        // Text, index, clearances, fills, and then the rules.
        std::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds(60), [&] { return finished == 5; }));
    }
    // Nothing is in the board until it is asked, and then the first time.
    CHECK(b.designRuleReport() == nullptr);
    const auto report = b.checkForJob(token);
    REQUIRE(report.has_value());
    REQUIRE_OK(*report);
    CHECK(**report == b.designRuleReport());
    CHECK(!b.jobsPending());
}

TEST_CASE("job tokens: an edit before the result is asked for has the job run again") {
    auto b = board();
    const auto token = b.startJob<JobKind::DesignRules>();
    addTrack(b, 5);
    const auto first = b.waitForJob(token);
    REQUIRE_OK(first);
    CHECK(b.isCurrent(**first));

    // So does one after, by the same token; the result given stands.
    const auto violations = (*first)->violations;
    addTrack(b, 25);
    CHECK(!b.isCurrent(**first));
    const auto second = polled(b, token);
    REQUIRE_OK(second);
    CHECK(*second != *first);
    CHECK(b.isCurrent(**second));
    CHECK((*first)->violations == violations);
}

TEST_CASE("job tokens: a failure is given, of the job or of one it needs") {
    auto b = board(R"((gr_text "${WHAT}" (at 10 40) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15)))))");
    qicad::Environment environment;
    environment.textResolvers.emplace_back([](std::string_view) -> std::optional<std::string> { throw std::runtime_error("no such luck"); });
    b.setStandardInputs(environment, nullptr);
    const auto text = b.runJob<JobKind::TextSubstitution>();
    REQUIRE(!text.has_value());
    CHECK(text.error().message == "no such luck");
    const auto token = b.startJob<JobKind::DesignRules>();
    const auto report = polled(b, token);
    REQUIRE(!report.has_value());
    CHECK(report.error().message == "no such luck");
}

TEST_CASE("job tokens: one is good for its own board, moved or not, and no other") {
    auto from = board();
    const auto token = from.startJob<JobKind::SpatialIndex>();
    qicad::Board copy{from};
    auto other = board();
    const auto others = other.startJob<JobKind::SpatialIndex>();
    const auto refused = [](const auto& outcome) {
        return !outcome.has_value() && outcome.error().code == ErrorCode::InvalidArgument;
    };
    CHECK(refused(copy.waitForJob(token)));
    CHECK(refused(other.waitForJob(token)));
    CHECK(refused(from.waitForJob(others)));
    CHECK(refused(from.waitForJob(qicad::board::JobToken<JobKind::SpatialIndex>{})));
    // A board with no jobs at all, and checking.
    auto idle = board();
    const auto checked = idle.checkForJob(token);
    REQUIRE(checked.has_value());
    CHECK(refused(*checked));

    qicad::Board moved = std::move(from);
    const auto index = moved.waitForJob(token);
    REQUIRE_OK(index);
    CHECK(*index == moved.spatialIndex());
}

TEST_CASE("job tokens: a result outlives its board") {
    std::shared_ptr<const qicad::drc::Report> report;
    std::shared_ptr<const qicad::board::ZoneFills> fills;
    {
        auto b = board();
        report = b.runJob<JobKind::DesignRules>().value();
        fills = b.runJob<JobKind::ZoneFill>().value();
    }
    CHECK(!report->violations.empty());
    CHECK(fills->size() == 1);
}

TEST_CASE("job tokens: a schematic's jobs give theirs") {
    auto parsed = qicad::Schematic::parse(R"((kicad_sch (version 20260306) (generator "test") (uuid "11111111-1111-4111-8111-111111111111") (paper "A4")
        (wire (pts (xy 0 0) (xy 20 0)) (stroke (width 0) (type default)) (uuid "22222222-2222-4222-8222-222222222222"))
        (label "A" (at 0 0 0) (effects (font (size 1.27 1.27))) (uuid "33333333-3333-4333-8333-333333333333"))))");
    REQUIRE_OK(parsed);
    qicad::Schematic& root = *parsed;
    const auto token = root.startJob<SchematicJobKind::ElectricalRules>();
    CHECK(root.runJob<SchematicJobKind::Snapshot>().has_value());
    const auto nets = root.runJob<SchematicJobKind::Connectivity>();
    REQUIRE_OK(nets);
    CHECK(*nets == root.connectivity());
    CHECK((*nets)->net("/A") != nullptr);
    const auto report = polled(root, token);
    REQUIRE_OK(report);
    CHECK(*report == root.electricalRuleReport());

    const qicad::ItemId label = root.itemIds()[1];
    REQUIRE_OK(root.transaction("Remove", [&](auto& change) { REQUIRE_OK(change.removeItem(label)); }));
    const auto again = root.waitForJob(token);
    REQUIRE_OK(again);
    CHECK(root.isCurrent(**again));
    CHECK((*nets)->net("/A") != nullptr);
}
