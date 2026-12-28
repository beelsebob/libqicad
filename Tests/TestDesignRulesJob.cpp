/// @file
/// The DesignRules job checking again only what an edit affects.  What it reports must be
/// exactly what checking the whole board would.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace board = qicad::board;
    namespace drc = qicad::drc;
    namespace geo = qicad::geo;
    using board::JobKind;
    using qicad::Board;

    const char* const plainProject = R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]},
        "board": {"design_settings": {"rules": {"min_hole_to_hole": 0.25, "min_copper_edge_clearance": 0.3, "min_via_annular_width": 0.1, "min_silk_clearance": 0.1,
                                                "min_resolved_spokes": 2, "min_connection": 0.15}}}})";

    /// What a board is checked under, kept for as long as it is.
    struct Inputs {
        qicad::Project project;
        std::optional<qicad::CustomRules> rules;
        qicad::Environment environment;

        explicit Inputs(const std::string& ruleText = {}) {
            auto read = qicad::Project::parse(plainProject);
            REQUIRE_OK(read);
            project = std::move(*read);
            environment.project = &project;
            if (!ruleText.empty()) {
                auto parsed = qicad::CustomRules::parse(ruleText);
                REQUIRE_OK(parsed);
                rules.emplace(std::move(*parsed));
            }
        }

        [[nodiscard]] const qicad::CustomRules* customRules() const { return rules ? &*rules : nullptr; }
    };

    std::shared_ptr<const drc::Report> checked(Board& b) {
        auto report = b.runJob<JobKind::DesignRules>();
        REQUIRE_OK(report);
        return *report;
    }

    std::string described(const drc::Violation& violation) {
        std::string out(drc::to_string(violation.check));
        for (const auto& item : violation.items) {
            out += " " + std::to_string(item.reference.item) + (item.reference.child ? "/" + std::to_string(*item.reference.child) : "");
        }
        for (const auto& location : violation.locations) {
            out += " (" + std::to_string(location.point.x()) + ", " + std::to_string(location.point.y()) + ")" + location.layer.value_or("");
        }
        if (violation.measurement) {
            out += " " + std::to_string(violation.measurement->measured);
        }
        return out;
    }

    /// Fails unless the job's report on `b` is what a request to check all of it, with the fills
    /// the job measured, makes.
    void checkAgainstWhole(Board& b, const Inputs& inputs, const std::string& after) {
        const auto report = checked(b);
        const auto whole = b.checkDesignRulesAndWait(b.designRules(inputs.environment, inputs.customRules()), inputs.environment);
        REQUIRE_OK(whole);
        const std::vector<drc::Violation> have(report->violations.begin(), report->violations.end());
        const std::vector<drc::Violation> want(whole->violations.begin(), whole->violations.end());
        if (have != want) {
            std::string message = after + ": " + std::to_string(have.size()) + " violations, not " + std::to_string(want.size());
            const drc::ViolationOrder before;
            std::size_t told = 0;
            for (std::size_t i = 0, j = 0; (i < have.size() || j < want.size()) && told < 6;) {
                if (j == want.size() || (i < have.size() && before(have[i], want[j]))) {
                    message += "\n  only after the edit: " + described(have[i++]);
                } else if (i == have.size() || before(want[j], have[i])) {
                    message += "\n  only of the whole: " + described(want[j++]);
                } else if (!(have[i] == want[j])) {
                    message += "\n  differing: " + described(have[i++]) + "\n    from " + described(want[j++]);
                } else {
                    ++i;
                    ++j;
                    continue;
                }
                ++told;
            }
            test::fail(__FILE__, __LINE__, message);
        }
        CHECK(report->skipped == whole->skipped);
        CHECK(report->warnings == whole->warnings);
    }

    Board parsed(const std::string& text) {
        auto read = Board::parse(text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + read.error().message);
            return Board{};
        }
        return std::move(*read);
    }

    std::string text(const std::string& name) {
        std::FILE* file = std::fopen((std::filesystem::path(QICAD_TEST_DATA_DIR) / name).string().c_str(), "rb");
        REQUIRE(file != nullptr);
        std::string out;
        std::array<char, 4096> part{};
        for (std::size_t got = 0; (got = std::fread(part.data(), 1, part.size(), file)) > 0;) {
            out.append(part.data(), got);
        }
        std::fclose(file);
        return out;
    }

    /// Two layers of planes, and cells of parts, tracks and vias on them, close enough that a
    /// little moved breaks something.
    std::string busyBoard() {
        std::string out =
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (7 \"B.SilkS\" user) (1 \"F.Mask\" user) (3 "
            "\"B.Mask\" user)\n"
            "    (31 \"F.CrtYd\" user) (29 \"B.CrtYd\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (pad_to_mask_clearance 0.05) (solder_mask_min_width 0.1))\n"
            "  (gr_line (start -2 -2) (end 32 -2) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n"
            "  (gr_line (start 32 -2) (end 32 22) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n"
            "  (gr_line (start 32 22) (end -2 22) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n"
            "  (gr_line (start -2 22) (end -2 -2) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n"
            "  (zone (net \"GND\") (layer \"F.Cu\") (polygon (pts (xy -1.5 -1.5) (xy 31.5 -1.5) (xy 31.5 21.5) (xy -1.5 21.5))))\n"
            "  (zone (net \"GND\") (layer \"B.Cu\") (polygon (pts (xy -1.5 -1.5) (xy 31.5 -1.5) (xy 31.5 21.5) (xy -1.5 21.5))))\n"
            "  (zone (net \"VCC\") (layer \"F.Cu\") (priority 1) (polygon (pts (xy 8 8) (xy 22 8) (xy 22 14) (xy 8 14))))\n"
            "  (zone (net 0) (net_name \"\") (layers \"F.Cu\" \"B.Cu\") (keepout (tracks not_allowed) (vias not_allowed) (pads allowed) (copperpour allowed) "
            "(footprints allowed))\n"
            "    (polygon (pts (xy 24 1) (xy 28 1) (xy 28 4) (xy 24 4))))\n";
        for (int i = 0; i < 6; ++i) {
            const std::string x = std::to_string(5 + i % 3 * 10);
            const std::string y = std::to_string(5 + i / 3 * 10);
            const std::string signal = "S" + std::to_string(i);
            const auto at = [&](double dx, double dy) {
                return std::to_string(5 + i % 3 * 10 + dx) + " " + std::to_string(5 + i / 3 * 10 + dy);
            };
            out +=
                "  (footprint \"L:Part\" (layer \"F.Cu\") (at " + x + " " + y +
                ")\n"
                "    (property \"Reference\" \"U" +
                std::to_string(i) +
                "\" (at 0 -3) (layer \"F.SilkS\") (effects (font (size 0.8 0.8) (thickness 0.12))))\n"
                "    (fp_line (start -1 -2) (end 1 -2) (stroke (width 0.12) (type solid)) (layer \"F.SilkS\"))\n"
                "    (fp_rect (start -3.2 -2.6) (end 3.2 2.6) (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\"))\n"
                "    (pad \"1\" smd roundrect (at -2 -1) (size 1.4 0.6) (layers \"F.Cu\" \"F.Mask\") (roundrect_rratio 0.25) (net \"GND\"))\n"
                "    (pad \"2\" smd roundrect (at -2 1) (size 1.4 0.6) (layers \"F.Cu\" \"F.Mask\") (roundrect_rratio 0.25) (net \"" +
                signal +
                "\"))\n"
                "    (pad \"3\" smd rect (at 2 -1) (size 1.4 0.6) (layers \"F.Cu\" \"F.Mask\") (net \"VCC\"))\n"
                "    (pad \"4\" thru_hole circle (at 2 1) (size 1.4 1.4) (drill 0.8) (layers \"*.Cu\" \"*.Mask\") (remove_unused_layers yes) (net \"GND\")))\n";
            out += "  (segment (start " + at(-2, 1) + ") (end " + at(-4, 1) + ") (width 0.2) (layer \"F.Cu\") (net \"" + signal +
                   "\"))\n"
                   "  (via (at " +
                   at(-4, 1) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"" + signal +
                   "\"))\n"
                   "  (segment (start " +
                   at(-4, 1) + ") (end " + at(-4, 4.5) + ") (width 0.2) (layer \"B.Cu\") (net \"" + signal +
                   "\"))\n"
                   "  (segment (start " +
                   at(2, -1) + ") (end " + at(4, -1) +
                   ") (width 0.25) (layer \"F.Cu\") (net \"VCC\"))\n"
                   "  (via (at " +
                   at(4, -1) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (net \"VCC\"))\n";
        }
        return out + ")";
    }

    /// Edits `b` at random, `steps` times, checking the job's report after each; how many of
    /// them were built on the last.
    std::size_t editAtRandom(Board& b, const Inputs& inputs, unsigned seed, int steps) {
        std::mt19937 random(seed);
        const auto pick = [&](std::size_t count) {
            return static_cast<std::size_t>(random()) % count;
        };
        const auto number = [&](double low, double high) {
            return low + (high - low) * (static_cast<double>(random()) / 4294967296.0);
        };
        // Mostly a little, so that what was near still is.
        const auto shift = [&] {
            const double by = pick(4) == 0 ? 10.0 : 0.6;
            // On a grid at times, as things then meet exactly.
            const auto one = [&] {
                return pick(2) == 0 ? static_cast<double>(static_cast<int>(number(-by, by) * 10.0)) / 10.0 : number(-by, by);
            };
            const double x = one();
            return qicad::Vector2d{x, one()};
        };
        std::uint64_t made = 0;
        const auto shifted = [&](board::Item item, const qicad::Vector2d& by, bool anew) {
            qicad::visit(
                [&](auto& of) {
                    if constexpr (requires { of.setPosition(of.position()); }) {
                        auto at = of.position();
                        at.position = at.position + by;
                        of.setPosition(at);
                    }
                    if constexpr (requires { of.uuid() = std::optional<qicad::Uuid>{}; }) {
                        if (anew) {
                            std::array<char, 40> name{};
                            std::snprintf(name.data(), name.size(), "00000000-0000-4000-9000-%012llx", static_cast<unsigned long long>(++made));
                            of.uuid() = qicad::Uuid{name.data()};
                        }
                    }
                },
                item);
            return item;
        };
        std::size_t partial = 0;
        std::size_t moves = 0;
        for (int step = 0; step < steps; ++step) {
            std::string told = "seed " + std::to_string(seed) + ", step " + std::to_string(step);
            for (std::size_t edits = pick(4) == 0 ? 3 : 1; edits > 0; --edits) {
                if (b.items().empty()) {
                    (void)b.undo();
                    continue;
                }
                const std::size_t at = pick(b.items().size());
                const qicad::ItemId id = b.itemIds()[at];
                board::Item item = b.items()[at];
                const auto replace = [&](const char* what, board::Item with) {
                    told += std::string(", ") + what + " " + std::to_string(at);
                    REQUIRE_OK(b.transaction("Replace", [&](qicad::Mutable<Board>& change) { return change.replaceItem(id, std::move(with)); }));
                };
                switch (pick(12)) {
                    case 0:
                    case 1:
                    case 2:
                    case 3:
                        if (board::Item moved = shifted(item, shift(), false); !(moved == item)) {
                            ++moves;
                            replace("move", std::move(moved));
                        }
                        break;
                    case 4:
                        told += ", copy " + std::to_string(at);
                        REQUIRE_OK(b.transaction("Copy", [&](qicad::Mutable<Board>& change) { change.addItem(shifted(item, shift(), true)); }));
                        break;
                    case 5:
                        told += ", remove " + std::to_string(at);
                        REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<Board>& change) { return change.removeItem(id); }));
                        break;
                    case 6: {
                        const std::vector<qicad::NetName> nets{qicad::NetName{"GND"}, qicad::NetName{"VCC"}, qicad::NetName{"S1"}};
                        const qicad::NetName& net = nets[pick(nets.size())];
                        if (auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                            segment->net = net;
                        } else if (auto* via = qicad::getIf<board::ViaItem>(&item)) {
                            via->net = net;
                        } else if (auto* zone = qicad::getIf<board::ZoneItem>(&item); zone && !zone->keepout) {
                            zone->net = net;
                        }
                        replace("net", std::move(item));
                        break;
                    }
                    case 7:
                        if (auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                            segment->width = number(0.05, 0.8);
                        } else if (auto* via = qicad::getIf<board::ViaItem>(&item)) {
                            via->size = number(0.3, 1.2);
                        } else if (auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                            zone->priority = static_cast<std::int64_t>(pick(3));
                        }
                        replace("size", std::move(item));
                        break;
                    case 8:
                    case 9:
                        // A part of a footprint, moved or gone.
                        if (auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item); footprint && !footprint->footprint.items.empty()) {
                            auto& children = footprint->footprint.items;
                            const std::size_t child = pick(children.size());
                            if (pick(3) == 0) {
                                children.erase(children.begin() + static_cast<std::ptrdiff_t>(child));
                            } else {
                                qicad::visit(
                                    [&](auto& of) {
                                        if constexpr (requires { of.setPosition(of.position()); }) {
                                            auto place = of.position();
                                            place.position = place.position + shift();
                                            of.setPosition(place);
                                        }
                                    },
                                    children[child]);
                            }
                        }
                        replace("part of", std::move(item));
                        break;
                    case 10:
                        told += ", undo";
                        (void)b.undo();
                        break;
                    default:
                        told += ", redo";
                        (void)b.redo();
                        break;
                }
            }
            checkAgainstWhole(b, inputs, told);
            partial += qicad::detail::BoardAccess::lastCheck(b)->partial ? 1U : 0U;
        }
        CHECK(moves > 0);
        return partial;
    }

    /// Checks the board `name`, or the busy one with none, under `rules`, through random edits.
    void throughEdits(const std::string& name, const std::string& rules, unsigned seed, int steps) {
        const Inputs inputs(rules);
        Board b = parsed(name.empty() ? busyBoard() : text(name));
        b.setStandardInputs(inputs.environment, inputs.customRules());
        checkAgainstWhole(b, inputs, "at first");
        CHECK(!qicad::detail::BoardAccess::lastCheck(b)->partial);
        const std::size_t partial = editAtRandom(b, inputs, seed, steps);
        // The test is worth little if every run checked everything.
        CHECK(partial >= static_cast<std::size_t>(steps) / 3);
    }

    const char* const someRules =
        "(version 1)\n"
        "(rule \"wide\" (constraint clearance (min 0.35mm)) (condition \"A.NetName == 'VCC'\"))\n"
        "(rule \"physical\" (constraint physical_clearance (min 0.15mm)) (constraint physical_hole_clearance (min 0.3mm)) (condition \"A.Type == 'Track'\"))\n"
        "(rule \"necks\" (constraint connection_width (min 0.3mm)))\n"
        "(rule \"edge\" (constraint edge_clearance (min 0.5mm)))\n"
        "(rule \"holes\" (constraint hole_to_hole (min 0.4mm)) (constraint hole_clearance (min 0.3mm)))\n"
        "(rule \"yards\" (constraint courtyard_clearance (min 0.2mm)))\n"
        "(rule \"silk\" (constraint silk_clearance (min 0.2mm)))\n"
        "(rule \"no\" (constraint disallow via) (condition \"A.NetName == 'S1'\"))\n";

    /// A track across the zone of partsRenumbered() at `x`, cutting it in two.
    std::string cut(double x) {
        return "(segment (start " + std::to_string(x) + " -1) (end " + std::to_string(x) + " 11) (width 0.3) (layer \"F.Cu\") (net \"VCC\"))\n";
    }

    /// A zone in parts, some joined to a track and some not, that are cut and joined at one end,
    /// so that those at the other, and what is said of them, have other numbers.
    void partsRenumbered() {
        const Inputs inputs;
        std::string body =
            "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n"
            "(gr_rect (start -5 -5) (end 65 15) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "(zone (net \"GND\") (layer \"F.Cu\") (fill yes (island_removal_mode 1)) (polygon (pts (xy 0 0) (xy 60 0) (xy 60 10) (xy 0 10))))\n";
        for (const double x : {10.0, 20.0, 30.0, 40.0, 50.0}) {
            body += cut(x);
        }
        body +=
            "(segment (start 12 5) (end 14 5) (width 0.3) (layer \"F.Cu\") (net \"GND\"))\n"
            "(segment (start 42 5) (end 44 5) (width 0.3) (layer \"F.Cu\") (net \"GND\"))\n"
            "(via (at 35 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"VCC\"))\n"
            "(via (at 55 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\")))";
        Board b = parsed(body);
        b.setStandardInputs(inputs.environment, inputs.customRules());
        checkAgainstWhole(b, inputs, "at first");
        // Which part holds the track at the far end.
        const auto partThere = [&]() -> std::size_t {
            const auto fills = b.zoneFills();
            const auto* fill = fills.find(b.itemIds()[1], std::nullopt);
            REQUIRE(fill != nullptr);
            for (std::size_t part = 0; part < fill->polygons.size(); ++part) {
                if (fill->polygons[part].shape.windingAt({43.0, 5.0}) != 0) {
                    return part;
                }
            }
            return fill->polygons.size();
        };
        const std::size_t before = partThere();
        const auto change = [&](const std::string& what, const std::function<qicad::Result<void>(qicad::Mutable<Board>&)>& by) {
            REQUIRE_OK(b.transaction("Change", by));
            checkAgainstWhole(b, inputs, what);
            CHECK(qicad::detail::BoardAccess::lastCheck(b)->partial);
        };
        const Board another = parsed("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))" + cut(5) + cut(57) + ")");
        change("cut near the start", [&](qicad::Mutable<Board>& to) {
            to.addItem(another.items()[0]);
            return qicad::Result<void>{};
        });
        CHECK(partThere() != before);
        const qicad::ItemId first = b.itemIds()[2];
        change("joined near the start", [&](qicad::Mutable<Board>& to) { return to.removeItem(first); });
        const qicad::ItemId second = b.itemIds()[2];
        change("joined again", [&](qicad::Mutable<Board>& to) { return to.removeItem(second); });
        change("cut near the end", [&](qicad::Mutable<Board>& to) {
            to.addItem(another.items()[1]);
            return qicad::Result<void>{};
        });
        while (b.canUndo()) {
            (void)b.undo();
            checkAgainstWhole(b, inputs, "undone");
        }
    }

}  // namespace

TEST_CASE("design rules job: parts of a fill are told apart where cutting it elsewhere renumbers them") {
    partsRenumbered();
}

TEST_CASE("design rules job: through any edits, what it reports is what checking the whole board does, 1") {
    throughEdits("", "", 1, 8);
}

TEST_CASE("design rules job: through any edits, what it reports is what checking the whole board does, 2") {
    throughEdits("", "", 2, 8);
}

TEST_CASE("design rules job: under rules too") {
    throughEdits("", someRules, 3, 8);
}

TEST_CASE("design rules job: and on boards made for each family of checks") {
    unsigned seed = 10;
    for (const char* name :
         {"drc", "drc_connectivity", "drc_edges", "drc_footprints", "drc_holes", "drc_items", "drc_lengths", "drc_mask", "drc_outline", "mask_rules"}) {
        const std::filesystem::path rules = std::filesystem::path(QICAD_TEST_DATA_DIR) / (std::string(name) + ".kicad_dru");
        throughEdits(std::string(name) + ".kicad_pcb", std::filesystem::exists(rules) ? text(std::string(name) + ".kicad_dru") : std::string(), seed++, 6);
    }
}
