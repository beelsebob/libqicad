/// @file
/// Checking footprints: the cases of `docs/Footprint Checker.md`, and what it says besides.
#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintChecker.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::CheckerRelease;
    using qicad::Footprint;
    using qicad::Severity;
    using qicad::footprintChecker::Finding;
    using qicad::footprintChecker::Options;
    using qicad::footprintChecker::Problem;
    using qicad::footprintChecker::Report;

    const Options kiCad11{.release = CheckerRelease::KiCad11};

    std::string rectangle(std::string_view layer, double x0, double y0, double x1, double y1, bool filled = false) {
        return std::format("(fp_rect (start {} {}) (end {} {}) (stroke (width 0.05) (type solid)) (fill {}) (layer \"{}\"))\n", x0, y0, x1, y1, filled ? "yes" : "no", layer);
    }

    std::string line(std::string_view layer, double x0, double y0, double x1, double y1) {
        return std::format("(fp_line (start {} {}) (end {} {}) (stroke (width 0.1) (type solid)) (layer \"{}\"))\n", x0, y0, x1, y1, layer);
    }

    const std::string courtyard = rectangle("F.CrtYd", -20, -20, 20, 20);

    /// A square millimetre of surface pad.
    std::string smd(std::string_view number, double x, double y, std::string_view layers = R"("F.Cu" "F.Mask" "F.Paste")", std::string_view more = "") {
        return std::format("(pad \"{}\" smd rect (at {} {}) (size 1 1) (layers {}) {})\n", number, x, y, layers, more);
    }

    std::string through(std::string_view number, double x, double y, double drill = 0.8, std::string_view more = "") {
        return std::format("(pad \"{}\" thru_hole circle (at {} {}) (size 1.6 1.6) (drill {}) (layers \"*.Cu\" \"*.Mask\") {})\n", number, x, y, drill, more);
    }

    /// A footprint of the format that has non-component pads, which is newer than the newest read
    /// strictly.
    Footprint newerFootprint(std::string_view items) {
        auto out = Footprint::parse(std::format("(footprint \"X\" (version 20261031) (generator \"test\") (layer \"F.Cu\")\n{})", items),
                                    qicad::ReadOptions{.validation = qicad::Validation::Lenient});
        REQUIRE_OK(out);
        return std::move(out->value);
    }

    Footprint footprint(std::string_view items) {
        auto out = Footprint::parse(std::format("(footprint \"X\" (version 20260206) (generator \"test\") (layer \"F.Cu\")\n{})", items));
        REQUIRE_OK(out);
        return std::move(*out);
    }

    Report checked(std::string_view items, const Options& options = {}) {
        Report out = qicad::footprintChecker::check(footprint(items).content(), qicad::Environment{}, options);
        CHECK(out.warnings.empty());
        return out;
    }

    std::vector<Problem> problems(std::string_view items, const Options& options = {}) {
        std::vector<Problem> out;
        for (const Finding& finding : checked(items, options).findings) {
            out.push_back(finding.problem);
        }
        return out;
    }

    using Problems = std::vector<Problem>;

    /// What is found of one pad written as `pad`, with a courtyard.
    Problems padProblems(std::string_view pad, const Options& options = {}) { return problems(courtyard + std::string(pad), options); }

    bool near(const qicad::Point2d& a, double x, double y) { return std::abs(a.x() - x) < 1e-6 && std::abs(a.y() - y) < 1e-6; }

}  // namespace

TEST_CASE("footprintChecker: courtyards (cases 1 to 3)") {
    CHECK(problems(rectangle("B.CrtYd", 0, 0, 1, 1) + rectangle("B.CrtYd", 3, 0, 4, 1)).empty());

    const Report missing = checked(smd("1", 0, 0));
    REQUIRE(missing.findings.size() == 1);
    CHECK(missing.findings.front().problem == Problem::MissingCourtyard);
    CHECK(missing.findings.front().severity == Severity::Error);
    CHECK(near(missing.findings.front().position, 0, 0));
    CHECK(checked("", {.onBoard = true}).findings.front().severity == Severity::Warning);
    CHECK(problems("(attr allow_missing_courtyard)").empty());

    // A gap of 0.1 mm at a corner, with nothing wrong at the front.
    const std::string gap = line("B.CrtYd", 0, 0, 5, 0) + line("B.CrtYd", 5, 0, 5, 5) + line("B.CrtYd", 5, 5, 0, 5) + line("B.CrtYd", 0, 5, 0, 0.1);
    const Report open = checked(courtyard + gap);
    REQUIRE(open.findings.size() == 1);
    CHECK(open.findings.front().problem == Problem::OpenCourtyard);
    CHECK(open.findings.front().layer == "B.CrtYd");
    CHECK(near(open.findings.front().position, 0, 0.05));
    // And alone, it leaves no courtyard either; saying there need be none clears only that.
    CHECK(problems(gap) == (Problems{Problem::OpenCourtyard, Problem::MissingCourtyard}));
    CHECK(problems("(attr allow_missing_courtyard)" + gap) == Problems{Problem::OpenCourtyard});
    // 0.02 mm is joined.
    CHECK(problems(line("B.CrtYd", 0, 0, 5, 0) + line("B.CrtYd", 5, 0, 5, 5) + line("B.CrtYd", 5, 5, 0, 5) + line("B.CrtYd", 0, 5, 0, 0.015)).empty());

    const Problems bow = problems(courtyard + line("B.CrtYd", 0, 0, 5, 5) + line("B.CrtYd", 5, 5, 5, 0) + line("B.CrtYd", 5, 0, 0, 5) + line("B.CrtYd", 0, 5, 0, 0));
    CHECK(bow == Problems{Problem::CrossingCourtyard});
}

TEST_CASE("footprintChecker: mounting type (case 4)") {
    const std::string both = courtyard + smd("1", -5, 0);
    const Report found = checked("(attr smd)" + both + through("2", 5, 0));
    REQUIRE(found.findings.size() == 1);
    CHECK(found.findings.front().problem == Problem::WrongMountingType);
    CHECK(found.findings.front().severity == Severity::Warning);
    CHECK(problems("(attr smd)" + both + through("2", 5, 0, 0.8, "(property pad_prop_mechanical)")).empty());
    CHECK(problems("(attr through_hole)" + both + through("2", 5, 0)).empty());
    CHECK(problems("(attr through_hole)" + both) == Problems{Problem::WrongMountingType});
    CHECK(problems(both + through("2", 5, 0)).empty());
}

TEST_CASE("footprintChecker: pads that touch (cases 5 and 12)") {
    const Report found = checked(courtyard + smd("1", 0, 0) + smd("2", 0.5, 0));
    REQUIRE(found.findings.size() == 1);
    CHECK(found.findings.front().problem == Problem::PadsTouch);
    CHECK(found.findings.front().items == (std::vector<std::size_t>{1, 2}));
    CHECK(found.findings.front().layer == "F.Cu");
    CHECK(problems(courtyard + smd("1", 0, 0) + smd("1", 0.5, 0)).empty());
    CHECK(problems(courtyard + smd("", 0, 0) + smd("", 0.5, 0)) == Problems{Problem::PadsTouch});
    CHECK(problems(courtyard + smd("1", 0, 0) + smd("2", 1.5, 0)).empty());
    CHECK(problems(courtyard + smd("1", 0, 0) + smd("2", 0.5, 0, "\"B.Cu\"")).empty());
    // Once for a pad that is the same on every layer.
    CHECK(problems(courtyard + through("1", 0, 0) + through("2", 1.5, 0)) == Problems{Problem::PadsTouch});
    // Near each other only by their boxes: circles at a diagonal.
    CHECK(problems(courtyard + through("1", 0, 0) + through("2", 1.2, 1.2)).empty());
}

TEST_CASE("footprintChecker: holes of two pads (case 6)") {
    CHECK(problems(courtyard + through("1", 0, 0) + through("1", 0, 0)) == Problems{Problem::HolesCoLocated});
    // The order of unequal holes matters, and so does the first alone.
    CHECK(problems(courtyard + through("1", 0, 0, 1.0) + through("1", 0.4, 0, 0.5)) == Problems{Problem::HoleCentreInHole});
    CHECK(problems(courtyard + through("1", 0.4, 0, 0.5) + through("1", 0, 0, 1.0)).empty());
    CHECK(problems(courtyard + through("1", 0, 0, 1.0) + through("1", 0.75, 0, 1.0)).empty());
    CHECK(problems(courtyard + through("1", 0, 0, 1.0) + through("1", 0.5, 0, 1.0)).empty());
}

TEST_CASE("footprintChecker: the layers of surface pads (cases 7 and 13)") {
    const std::string wrong = smd("1", 0, 0, R"("F.Cu" "B.Mask" "B.Paste")");
    CHECK(padProblems(wrong) == Problems{Problem::WrongSideMask});
    CHECK(padProblems(wrong, kiCad11) == (Problems{Problem::WrongSideMask, Problem::WrongSidePaste}));
    const std::string connector = R"((pad "1" connect rect (at 0 0) (size 1 1) (layers "F.Cu" "B.Mask" "B.Paste")))";
    CHECK_EQ(padProblems(connector).size(), 2u);
    CHECK_EQ(padProblems(connector, kiCad11).size(), 3u);

    const std::string inner = smd("1", 0, 0, R"("F.Cu" "In1.Cu")");
    CHECK(padProblems(inner).empty());
    CHECK(padProblems(inner, kiCad11) == Problems{Problem::SeveralCopperLayers});
    const std::string outer = smd("1", 0, 0, R"("F.Cu" "B.Cu")");
    CHECK(padProblems(outer) == Problems{Problem::BothOuterCopperLayers});
    CHECK(padProblems(outer, kiCad11) == Problems{Problem::SeveralCopperLayers});
    CHECK(padProblems(smd("1", 0, 0, "\"In1.Cu\"")) == Problems{Problem::OnlyInnerCopper});
    CHECK(padProblems(smd("1", 0, 0, "\"In1.Cu\""), kiCad11) == Problems{Problem::OnlyInnerCopper});
    CHECK(padProblems(smd("", 0, 0, "\"F.Paste\""), kiCad11).empty());
    CHECK(padProblems(smd("", 0, 0, "\"F.Paste\"")).empty());
}

TEST_CASE("footprintChecker: the shapes and sizes of pads") {
    const auto pad = [](std::string_view shape, std::string_view size, std::string_view more = "") {
        return std::format("(pad \"1\" smd {} (at 0 0) (size {}) (layers \"F.Cu\") {})", shape, size, more);
    };
    CHECK(std::ranges::contains(padProblems(pad("rect", "0 1")), Problem::NoSize));
    CHECK(std::ranges::contains(padProblems(pad("rect", "1 0")), Problem::NoSize));
    CHECK(!std::ranges::contains(padProblems(pad("circle", "1 0")), Problem::NoSize));
    CHECK(padProblems(pad("trapezoid", "1 2", "(rect_delta 0 1)")).empty());
    CHECK(padProblems(pad("trapezoid", "1 2", "(rect_delta 0 1.1)")) == Problems{Problem::ExcessiveTrapezoidDelta});
    CHECK(padProblems(pad("roundrect", "1 1", "(roundrect_rratio 0.5)")).empty());

    const auto custom = [&](std::string_view primitives) {
        return pad("custom", "0.5 0.5", std::format("(options (clearance outline) (anchor rect)) (primitives {})", primitives));
    };
    const std::string joined = "(gr_poly (pts (xy 0 0) (xy 2 0) (xy 2 1) (xy 0 1)) (width 0) (fill yes))";
    const std::string apart = "(gr_poly (pts (xy 3 0) (xy 4 0) (xy 4 1) (xy 3 1)) (width 0) (fill yes))";
    CHECK(padProblems(custom(joined)).empty());
    CHECK(padProblems(custom(joined + apart)) == Problems{Problem::SeparateCustomShapes});
    // A ring has an inside, but one outside.
    CHECK(padProblems(custom("(gr_circle (center 0 0) (end 2 0) (width 0.2) (fill no)) (gr_line (start 0 0) (end 2 0) (width 0.2))")).empty());
}

TEST_CASE("footprintChecker: a pad's ratios are not percentages") {
    const auto ratio = [](double radius, double chamfer) {
        Footprint made = footprint(courtyard + R"((pad "1" smd roundrect (at 0 0) (size 1 1) (layers "F.Cu") (roundrect_rratio 0.25) (chamfer_ratio 0.1) (chamfer top_left)))");
        qicad::board::FootprintContent content = made.content();
        auto& pad = qicad::get<qicad::board::PadItem>(content.items.back());
        pad.roundrectRratio = radius;
        pad.chamferRatio = chamfer;
        Problems out;
        for (const Finding& finding : qicad::footprintChecker::check(content, qicad::Environment{}).findings) {
            out.push_back(finding.problem);
        }
        return out;
    };
    CHECK(ratio(0.5, 0.0).empty());
    CHECK(std::ranges::contains(ratio(51.0, 0.0), Problem::ExcessiveRadius));
    CHECK(std::ranges::contains(ratio(0.25, 51.0), Problem::ExcessiveChamfer));
    CHECK(std::ranges::contains(ratio(-0.1, 0.1), Problem::NegativeRatio));
    CHECK(std::ranges::contains(ratio(0.1, -0.1), Problem::NegativeRatio));
}

TEST_CASE("footprintChecker: the holes of pads") {
    const auto pad = [](std::string_view type, std::string_view drill, std::string_view layers = "\"*.Cu\"") {
        return std::format("(pad \"1\" {} circle (at 0 0) (size 1 1) {} (layers {}))", type, drill, layers);
    };
    CHECK(padProblems(pad("thru_hole", "(drill 0.6)")).empty());
    CHECK(padProblems(pad("thru_hole", "")) == Problems{Problem::NoHole});
    CHECK(padProblems(pad("np_thru_hole", "")) == Problems{Problem::NoHole});
    CHECK(padProblems(pad("thru_hole", "(drill 0.000004)")) == Problems{Problem::DrillTooSmall});
    CHECK(padProblems(pad("thru_hole", "(drill 0.000005)")).empty());
    CHECK(padProblems(pad("thru_hole", "(drill 1)")) == Problems{Problem::HoleLeavesNoCopper});
    CHECK(padProblems(pad("thru_hole", "(drill 2)")) == Problems{Problem::HoleLeavesNoCopper});
    // Some copper is left.
    CHECK(padProblems(pad("thru_hole", "(drill 1 (offset 0.3 0))")).empty());
    // A hole with no plating may take all its pad, but is in it.
    CHECK(padProblems(pad("np_thru_hole", "(drill 1)")).empty());
    CHECK(padProblems(pad("np_thru_hole", "(drill 1 (offset 0.6 0))")) == Problems{Problem::HoleOutsidePad});
    CHECK(padProblems(pad("np_thru_hole", "(drill 1 (offset 0.4 0))")).empty());
    CHECK(padProblems(pad("smd", "(drill 0.5)", "\"F.Cu\"")) == Problems{Problem::DrillOnSurfacePad});
    CHECK(padProblems(pad("thru_hole", "(drill 0.5)", "\"In1.Cu\"")) == Problems{Problem::HoleWithoutOuterCopper});
    CHECK(padProblems(pad("np_thru_hole", "(drill 0.5)", "\"*.Mask\"")).empty());
}

TEST_CASE("footprintChecker: what pads' fabrication properties need") {
    const auto property = [](std::string_view type, std::string_view drill, std::string_view name) {
        return padProblems(std::format("(pad \"1\" {} circle (at 0 0) (size 1 1) {} (property {}) (layers {}))", type, drill, name, type == "smd" ? "\"F.Cu\"" : "\"*.Cu\""));
    };
    const Problems wrong{Problem::PropertyDoesNotFit};
    for (const std::string_view name : {"pad_prop_fiducial_glob", "pad_prop_fiducial_loc", "pad_prop_testpoint", "pad_prop_heatsink"}) {
        CHECK(property("smd", "", name).empty());
        CHECK(property("np_thru_hole", "(drill 0.5)", name) == wrong);
    }
    for (const std::string_view name : {"pad_prop_castellated", "pad_prop_mechanical", "pad_prop_pressfit"}) {
        CHECK(property("thru_hole", "(drill 0.5)", name).empty());
        CHECK(property("smd", "", name) == wrong);
    }
    CHECK(property("thru_hole", "(drill oval 0.5 0.6)", "pad_prop_pressfit") == wrong);
    CHECK(property("smd", "", "pad_prop_bga").empty());
    CHECK(property("thru_hole", "(drill 0.5)", "pad_prop_bga") == wrong);
}

TEST_CASE("footprintChecker: pads' clearance and margins") {
    const auto margins = [](std::string_view size, std::string_view more) {
        return padProblems(std::format("(pad \"1\" smd rect (at 0 0 30) (size {}) (layers \"F.Cu\") {})", size, more));
    };
    CHECK(margins("1 1", "(clearance -0.1)") == Problems{Problem::NegativeClearance});
    CHECK(margins("1 2", "(solder_mask_margin -1)").empty());
    CHECK(margins("1 2", "(solder_mask_margin -1.1)") == Problems{Problem::MaskMarginTooNegative});
    // The margin counts once, and the ratio of the whole: 1 - 0.75 - 0.25 is nothing.
    CHECK(margins("1 2", "(solder_paste_margin -0.75) (solder_paste_margin_ratio -0.25)") == Problems{Problem::NoPasteLeft});
    CHECK(margins("1 2", "(solder_paste_margin -0.749) (solder_paste_margin_ratio -0.25)").empty());

    // A custom pad's, across it in its own axes: 2 mm by 1 mm, turned.
    const auto custom = [&](std::string_view more) {
        return padProblems(std::format("(pad \"1\" smd custom (at 0 0 45) (size 0.5 0.5) (layers \"F.Cu\") {} (options (clearance outline) (anchor rect)) "
                                       "(primitives (gr_poly (pts (xy -1 -0.5) (xy 1 -0.5) (xy 1 0.5) (xy -1 0.5)) (width 0) (fill yes))))",
                                       more));
    };
    CHECK(custom("(solder_paste_margin -0.999)").empty());
    CHECK(custom("(solder_paste_margin -1)") == Problems{Problem::NoPasteLeft});
    CHECK(custom("(solder_mask_margin -1)").empty());
    CHECK(custom("(solder_mask_margin -1.01)") == Problems{Problem::MaskMarginTooNegative});
}

TEST_CASE("footprintChecker: a padstack's layers are each checked") {
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 1) (layers \"*.Cu\") (padstack (mode front_inner_back) "
                            "(layer \"Inner\" (shape circle) (size 0.8 0.8)) (layer \"B.Cu\" (shape circle) (size 0.9 0.9))))\n";
    const Report found = checked(courtyard + pad);
    REQUIRE(found.findings.size() == 2);
    CHECK(found.findings[0].problem == Problem::HoleLeavesNoCopper);
    CHECK(found.findings[0].layer == "Inner");
    CHECK(found.findings[1].layer == "B.Cu");
    // It meets another at the front, by the front's definition, and nowhere else.
    const Report touching = checked(courtyard + pad + "(pad \"2\" thru_hole circle (at 1.4 0) (size 1 1) (drill 0.5) (layers \"*.Cu\"))");
    REQUIRE(touching.findings.size() == 3);
    CHECK(touching.findings[2].problem == Problem::PadsTouch);
    CHECK(touching.findings[2].layer == "F.Cu");
}

TEST_CASE("footprintChecker: what net ties say (cases 8, 9 and 15)") {
    const std::string apart = smd("1", -5, 0) + smd("2", 0, 0) + smd("3", 5, 0) + smd("4", 10, 0);
    const std::string twice = "(net_tie_pad_groups \"1,2\" \"2,3\")" + courtyard;
    CHECK(problems(twice + apart).empty());
    const Report several = checked(twice + apart, kiCad11);
    REQUIRE(several.findings.size() == 1);
    CHECK(several.findings.front().problem == Problem::PadInSeveralNetTies);
    CHECK_EQ(several.findings.front().number, "2");
    // The last group to name 2 says what it may touch.
    CHECK(problems(twice + smd("1", -5, 0) + smd("2", 0, 0) + smd("3", 0.5, 0)).empty());
    CHECK(problems(twice + smd("1", -0.5, 0) + smd("2", 0, 0) + smd("3", 5, 0)) == Problems{Problem::PadsTouch});

    const Report unknown = checked("(net_tie_pad_groups \"1,2\")" + courtyard + smd("1", 5, 5));
    REQUIRE(unknown.findings.size() == 1);
    CHECK(unknown.findings.front().problem == Problem::UnknownNetTiePad);
    CHECK_EQ(unknown.findings.front().number, "2");
    CHECK(near(unknown.findings.front().position, 0, 0));

    CHECK(problems("(net_tie_pad_groups \"1,1,2\" \"3,4\")" + courtyard + apart, kiCad11).empty());

    using Numbers = std::vector<std::string>;
    CHECK(qicad::footprintChecker::netTiePads(R"(A\,1, B)") == (Numbers{"A,1", "B"}));
    CHECK(qicad::footprintChecker::netTiePads(R"( 1 ,, 2 3 ,\ 4\ )") == (Numbers{"1", "2 3", " 4 "}));
    CHECK(qicad::footprintChecker::netTiePads(" , ").empty());
}

TEST_CASE("footprintChecker: copper that joins pads of a net tie (cases 10 and 16)") {
    const std::string copper = rectangle("F.Cu", -6, -0.2, 6, 0.2, true);
    const std::string pads = smd("1", -5, 0) + smd("2", 0, 0) + smd("3", 5, 0);
    const Report bridge = checked("(net_tie_pad_groups \"1,2\")" + courtyard + pads + copper);
    REQUIRE(bridge.findings.size() == 1);
    const Finding& finding = bridge.findings.front();
    CHECK(finding.problem == Problem::CopperBridgesPads);
    CHECK(finding.items == (std::vector<std::size_t>{1, 3, 4}));
    // On the copper's outline, nearest the middle of the two.
    CHECK(near(finding.position, 0, 0.225) || near(finding.position, 0, -0.225));
    CHECK(problems("(net_tie_pad_groups \"1,2,3\")" + courtyard + pads + copper).empty());
    // Without a net tie, only pads that touch each other are looked at.
    CHECK(problems(courtyard + pads + copper).empty());
    // Two apart that touch join as one does.
    CHECK(problems("(net_tie_pad_groups \"1,2\")" + courtyard + pads + line("F.Cu", -5, 0, 1, 3) + line("F.Cu", 1, 3, 5, 0)) == Problems{Problem::CopperBridgesPads});
    // On the other side of the board.
    CHECK(problems("(net_tie_pad_groups \"1,2\")" + courtyard + pads + rectangle("B.Cu", -6, -0.2, 6, 0.2, true)).empty());

    const std::string inner = "(net_tie_pad_groups \"1,2\") (stackup (layer \"F.Cu\") (layer \"In1.Cu\") (layer \"In2.Cu\") (layer \"B.Cu\"))" + courtyard + through("1", -5, 0) +
                              through("2", 0, 10) + through("3", 5, 0) + rectangle("In2.Cu", -5, -0.2, 5, 0.2, true);
    CHECK(problems(inner).empty());
    const Report newer = checked(inner, kiCad11);
    REQUIRE(newer.findings.size() == 1);
    CHECK(newer.findings.front().problem == Problem::CopperBridgesPads);
    CHECK(newer.findings.front().layer == "In2.Cu");
}

TEST_CASE("footprintChecker: non-component pads (case 14)") {
    const auto found = [](std::string_view layers, std::string_view stackup = "", std::string_view more = "") {
        Problems out;
        const Footprint made = newerFootprint(std::format("{}{}(pad \"1\" non_component rect (at 0 0) (size 1 1) (layers {}) {})", stackup, courtyard, layers, more));
        for (const Finding& finding : qicad::footprintChecker::check(made.content(), qicad::Environment{}, kiCad11).findings) {
            out.push_back(finding.problem);
        }
        return out;
    };
    const std::string stackup = "(stackup (layer \"F.Cu\") (layer \"In1.Cu\") (layer \"In2.Cu\") (layer \"B.Cu\"))";
    CHECK(found(R"("In1.Cu" "F.Mask")") == (Problems{Problem::InnerPadWithMaskOrPaste, Problem::InnerPadWithoutStackup}));
    CHECK(found(R"("In1.Cu" "F.Mask")", stackup) == Problems{Problem::InnerPadWithMaskOrPaste});
    CHECK(found("\"In1.Cu\"", stackup).empty());
    CHECK(found(R"("F.Mask" "B.Paste")") == Problems{Problem::NonComponentPadWithoutCopper});
    CHECK(found(R"("F.Cu" "F.Mask")").empty());
    CHECK(found(R"("F.Cu" "In1.Cu")", stackup) == Problems{Problem::SeveralCopperLayers});
    CHECK(found(R"("F.Cu" "B.Mask" "B.Paste")") == (Problems{Problem::WrongSideMask, Problem::WrongSidePaste}));
    // Its hole is none once read, but one made otherwise is wrong.
    CHECK(found("\"F.Cu\"", "", "(drill 0.5)").empty());
    qicad::board::FootprintContent drilled = newerFootprint(courtyard + "(pad \"1\" non_component rect (at 0 0) (size 1 1) (layers \"F.Cu\"))").content();
    qicad::get<qicad::board::PadItem>(drilled.items.back()).drill.emplace().diameter = 0.5;
    const Report report = qicad::footprintChecker::check(drilled, qicad::Environment{}, kiCad11);
    REQUIRE(report.findings.size() == 1);
    CHECK(report.findings.front().problem == Problem::DrillOnSurfacePad);
}

TEST_CASE("footprintChecker: pads that only touch (case 17)") {
    const auto round = [](std::string_view number, double x, double y = 0) { return std::format("(pad \"{}\" smd circle (at {} {}) (size 1 1) (layers \"F.Cu\"))", number, x, y); };
    const auto square = [](std::string_view number, double x, double y = 0) { return std::format("(pad \"{}\" smd rect (at {} {}) (size 1 1) (layers \"F.Cu\"))", number, x, y); };
    const Problems touch{Problem::PadsTouch};
    CHECK(problems(courtyard + round("1", 0) + round("2", 1)).empty());
    CHECK(problems(courtyard + round("1", 0) + round("2", 0.999)) == touch);
    CHECK(problems(courtyard + round("1", 0) + round("2", 0.999999)) == touch);
    CHECK(problems(courtyard + round("1", 7.3, 2.1) + round("2", 7.9, 2.9)).empty());
    CHECK(problems(courtyard + round("1", 7.3, 2.1) + round("2", 7.9, 2.899999)) == touch);
    CHECK(problems(courtyard + square("1", 0) + square("2", 1)) == touch);
    CHECK(problems(courtyard + square("1", 0) + square("2", 1, 1)) == touch);
    CHECK(problems(courtyard + square("1", 0) + square("2", 0.999)) == touch);
    CHECK(problems(courtyard + square("1", 0) + square("2", 1.000001)).empty());
    CHECK(problems(courtyard + square("1", 0) + round("2", 1)).empty());
    CHECK(problems(courtyard + square("1", 0) + round("2", 0.999999)) == touch);
    // One over the other, or inside it.
    CHECK(problems(courtyard + round("1", 0) + round("2", 0)) == touch);
    CHECK(problems(courtyard + square("1", 0) + "(pad \"2\" smd circle (at 0.1 0) (size 0.2 0.2) (layers \"F.Cu\"))") == touch);
}

TEST_CASE("footprintChecker: copper that only touches pads of a net tie") {
    // A square-cornered bridge from one pad's edge to the other's: its edges are at -4 and 4.
    const std::string bridge = "(fp_poly (pts (xy -4 -0.2) (xy 4 -0.2) (xy 4 0.2) (xy -4 0.2)) (stroke (width 0) (type solid)) (fill yes) (layer \"F.Cu\"))";
    const auto tie = [&](std::string_view shape) {
        const auto pad = [&](std::string_view number, double x) { return std::format("(pad \"{}\" smd {} (at {} 0) (size 1 1) (layers \"F.Cu\"))", number, shape, x); };
        return problems("(net_tie_pad_groups \"1,2\")" + courtyard + pad("1", -4.5) + pad("2", 10) + pad("3", 4.5) + bridge);
    };
    CHECK(tie("rect") == Problems{Problem::CopperBridgesPads});
    CHECK(tie("circle").empty());
}

TEST_CASE("footprintChecker: the mask's expansion (case 18)") {
    const auto silk = [](std::string_view margin, const Options& options, std::string_view before = "", double at = 0.6) {
        return problems(std::format("{}{}(pad \"1\" smd circle (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\") {}){}", before, courtyard, margin, line("F.SilkS", at, -3, at, 3)), options);
    };
    const Problems over{Problem::SilkscreenOverMaskOpening};
    CHECK(silk("(solder_mask_margin 0.1)", {}).empty());
    CHECK(silk("(solder_mask_margin 0.1)", kiCad11) == over);
    CHECK(silk("(solder_mask_margin 0)", kiCad11).empty());
    // The pad's, then the footprint's, then the board's, and never together.
    const Options expanded{.release = CheckerRelease::KiCad11, .maskExpansion = 0.1};
    CHECK(silk("", expanded) == over);
    CHECK(silk("", {.maskExpansion = 0.1}).empty());
    CHECK(silk("", expanded, "(solder_mask_margin 0)").empty());
    CHECK(silk("", kiCad11, "(solder_mask_margin 0.1)") == over);
    CHECK(silk("(solder_mask_margin 0)", expanded, "(solder_mask_margin 0.1)").empty());
    // Just touching a round opening is not over it.
    CHECK(silk("", {}, "", 0.55).empty());
    CHECK(silk("", {}, "", 0.549999) == over);
    // Drawn in.
    CHECK(silk("", {}, "", 0.5) == over);
    CHECK(silk("(solder_mask_margin -0.1)", kiCad11, "", 0.5).empty());
    // A pad with no copper is the opening it says.
    CHECK(problems(courtyard + "(pad \"\" smd circle (at 0 0) (size 1 1) (layers \"F.Mask\") (solder_mask_margin 0.1))" + line("F.SilkS", 0.6, -3, 0.6, 3), kiCad11).empty());

    // A copper line the mask is open over, 0.2 mm wide.
    const auto exposed = [](std::string_view margin, const Options& options, double at) {
        return problems(std::format("{}(fp_line (start -3 0) (end 3 0) (stroke (width 0.2) (type solid)) (layers \"F.Cu\" \"F.Mask\") {}){}", courtyard, margin, line("F.SilkS", -3, at, 3, at)),
                        options);
    };
    CHECK(exposed("", {}, 0.1) == over);
    CHECK(exposed("", {}, 0.2).empty());
    CHECK(exposed("(solder_mask_margin 0.1)", {}, 0.2).empty());
    CHECK(exposed("(solder_mask_margin 0.1)", kiCad11, 0.2) == over);
    CHECK(exposed("", expanded, 0.2) == over);
    CHECK(exposed("(solder_mask_margin -0.05)", kiCad11, 0.12).empty());
    // It shrinks to no width, and no further.
    CHECK(exposed("(solder_mask_margin -1)", kiCad11, 0.0) == over);
    CHECK(exposed("(solder_mask_margin -1)", kiCad11, 0.06).empty());
}

TEST_CASE("footprintChecker: zones in a net tie (case 19)") {
    const auto tie = [](std::string_view fill) {
        return problems(std::format("(net_tie_pad_groups \"1,2\"){}{}{}{}{}(zone (layer \"F.Cu\") (hatch edge 0.5) (connect_pads (clearance 0)) (min_thickness 0.2) "
                                    "(fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5)) (polygon (pts (xy -8 -2) (xy 8 -2) (xy 8 2) (xy -8 2))) {})",
                                    courtyard, smd("9", -5, 0), smd("9", 5, 0), smd("1", -5, 10), smd("2", 5, 10), fill));
    };
    CHECK(tie("").empty());
    CHECK(tie("(filled_polygon (layer \"F.Cu\") (pts (xy -7 -1) (xy 7 -1) (xy 7 1) (xy -7 1)))") == Problems{Problem::CopperBridgesPads});
    CHECK(tie("(filled_polygon (layer \"F.Cu\") (pts (xy -7 -1) (xy -3 -1) (xy -3 1) (xy -7 1)))").empty());
}

TEST_CASE("footprintChecker: holes with no plating, and padstacks (cases 20 and 21)") {
    const std::string hole = "(pad \"\" np_thru_hole circle (at 0.6 0) (size 1 1) (drill 1) (layers \"F.Cu\" \"*.Mask\"))";
    CHECK(problems(courtyard + smd("1", 0, 0) + hole) == Problems{Problem::PadsTouch});
    const std::string stack = "(pad \"1\" thru_hole circle (at 0 0) (size 1.4 1.4) (drill 0.8) (layers \"*.Cu\") (padstack (mode front_inner_back) "
                              "(layer \"Inner\" (shape circle) (size 0.6 0.6)) (layer \"B.Cu\" (shape circle) (size 0.6 0.6))))";
    CHECK(problems(courtyard + stack) == (Problems{Problem::HoleLeavesNoCopper, Problem::HoleLeavesNoCopper}));
}

TEST_CASE("footprintChecker: a table is all it encloses") {
    const std::string table = "(table (column_count 2) (layer \"F.SilkS\") (border (external no) (header no) (stroke (width 0.1) (type solid))) "
                              "(separators (rows no) (cols no) (stroke (width 0.1) (type solid))) (column_widths 4 4) (row_heights 4) (cells "
                              "(table_cell \"\" (start -4 -2) (end 0 2) (layer \"F.SilkS\") (effects (font (size 1 1)))) "
                              "(table_cell \"\" (start 0 -2) (end 4 2) (layer \"F.SilkS\") (effects (font (size 1 1))))))";
    CHECK(problems(courtyard + table + smd("1", 2, 0)) == Problems{Problem::SilkscreenOverMaskOpening});
    CHECK(problems(courtyard + table + smd("1", 5, 0)).empty());
}

TEST_CASE("footprintChecker: silkscreen over the mask's openings (case 11)") {
    const std::string mask = courtyard + rectangle("F.Mask", -1, -1, 1, 1, true);
    const Report found = checked(mask + line("F.SilkS", -3, 0, 3, 0));
    REQUIRE(found.findings.size() == 1);
    CHECK(found.findings.front().problem == Problem::SilkscreenOverMaskOpening);
    CHECK(found.findings.front().items == (std::vector<std::size_t>{2, 1}));
    CHECK(problems(mask + line("B.SilkS", -3, 0, 3, 0)).empty());
    CHECK(problems(mask + line("F.SilkS", -3, 2, 3, 2)).empty());
    // A pad the mask is open over, but not one it covers.
    CHECK(problems(courtyard + smd("1", 0, 0) + line("F.SilkS", -3, 0, 3, 0)) == Problems{Problem::SilkscreenOverMaskOpening});
    CHECK(problems(courtyard + smd("1", 0, 0, "\"F.Cu\"") + line("F.SilkS", -3, 0, 3, 0)).empty());
    CHECK(problems(courtyard + smd("", 0, 0, "\"F.Mask\"") + line("F.SilkS", -3, 0, 3, 0)) == Problems{Problem::SilkscreenOverMaskOpening});
    // Fields are left out.
    CHECK(problems(mask + "(property \"Reference\" \"REF**\" (at 0 0 0) (layer \"F.SilkS\") (effects (font (size 1 1) (thickness 0.15))))").empty());
}

TEST_CASE("footprintChecker: what is found is described and encoded") {
    const Footprint made = footprint(smd("1", 0, 0) + smd("2", 0.5, 0));
    const Report report = qicad::footprintChecker::check(made.content(), qicad::Environment{}, {.severities = {{qicad::drc::Check::MissingCourtyard, Severity::Ignore}}});
    REQUIRE(report.findings.size() == 2);
    CHECK(report.findings[0].severity == Severity::Ignore);
    CHECK_EQ(describe(report.findings[1], made.content()), "pad 1 and pad 2 touch on F.Cu");
    const qicad::Json encoded = encode(report, made.content());
    CHECK_EQ(encoded["findings"][0]["check"], "missing_courtyard");
    CHECK_EQ(encoded["findings"][1]["check"], "shorting_items");
    CHECK_EQ(encoded["findings"][1]["severity"], "error");
    CHECK_EQ(encoded["findings"][1]["items"][1]["description"], "pad 2");
    CHECK_EQ(encoded["findings"][1]["layer"], "F.Cu");
}
