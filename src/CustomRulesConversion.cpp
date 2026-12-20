/// @file
/// Design rules for older KiCad releases, as `docs/KiCad File-Format
/// Conventions.md` describes under "Custom rules in KiCad 10".  The version
/// a design-rules file declares says nothing of what its rules need, so it is
/// what is in them that decides.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

#include "Detail/Compatibility.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/ZoneIterator.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Evaluation.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"

namespace qicad::detail {

    namespace {

        Error problem(const std::string& place, const std::string& why) {
            return Error{ErrorCode::ConversionRefused, place + ": " + why};
        }

        /// `text` in lower case.
        std::string lowered(std::string_view text) {
            std::string out(text);
            for (char& ch : out) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return out;
        }

        /// Whether KiCad 10.0.0 lacks constraints of `type`.
        bool isLater(customRules::ConstraintType type) {
            using T = customRules::ConstraintType;
            return type == T::HoleAspectRatio || type == T::MicroviaStackDepth || type == T::NetChainLength || type == T::StubLength || type == T::ReturnPath;
        }

        /// The functions KiCad 10.0.0 lacks, as they are spelled (lower case).
        /// `intersectsKeepout` came in 10.0.7.
        constexpr std::array<std::string_view, 7> laterFunctions = {
            "customproperty", "hascustomproperty", "innetchain", "hasnetchain", "innetchainclass", "isstackedvia", "intersectskeepout",
        };

        /// Properties KiCad 10.0.0's items have, as they are spelled (lower case):
        /// `Type` and `Layer` on board items, `Net`, `NetName` and `NetClass` on
        /// net-bearing items, and the pad's `Pad_Number`, `Pad_Type`,
        /// `Pad_Shape`, `Hole_Size_X` and `Hole_Size_Y`.  A zone's `Name` is
        /// documented for zones only: see zoneNameReads().
        constexpr std::array<std::string_view, 10> baselineProperties = {
            "type", "layer", "net", "netname", "netclass", "pad_number", "pad_type", "pad_shape", "hole_size_x", "hole_size_y",
        };

        /// Whether every type guard on a property read names `Zone`, the type
        /// of zones and rule areas alike (conventions, "Type strings and zone
        /// receivers").
        bool establishedZone(const customRules::Condition::PropertyRead& read) {
            return !read.typeGuards.empty() &&
                   std::ranges::all_of(read.typeGuards, [](const std::string& guard) { return lowered(guard) == "zone"; });
        }

        /// Properties KiCad 10.0.0 lacks: `Scale_X`, `Scale_Y` and
        /// `Exclude_From_Simulation` require later data and rule support, and the
        /// `Origin_X`/`Origin_Y` aliases are available from 10.0.6.
        constexpr std::array<std::string_view, 5> laterProperties = {
            "scale_x", "scale_y", "exclude_from_simulation", "origin_x", "origin_y",
        };

        /// Type literals that establish a non-zone receiver: KiCad 10.0.0
        /// assigns these types only to non-zone items in the relevant consumer
        /// (conventions, "Type strings and zone receivers").  `Track` is not
        /// among them: a teardrop zone can satisfy `Type == 'Track'`, and
        /// `Type != 'Zone'` has the same limitation.
        constexpr std::array<std::string_view, 3> nonZoneTypes = {"pad", "via", "footprint"};

        /// Whether every type guard on an area call's own item names a type
        /// that establishes a non-zone receiver.
        bool establishedReceiver(const customRules::Condition::AreaCall& call) {
            if (call.typeGuards.empty()) {
                return false;
            }
            for (const std::string& guard : call.typeGuards) {
                std::string name;
                name.reserve(guard.size());
                for (const char ch : guard) {
                    name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                }
                if (std::ranges::find(nonZoneTypes, std::string_view(name)) == nonZoneTypes.end()) {
                    return false;
                }
            }
            return true;
        }

        /// Constraints whose dedicated consumer binds only non-zone items, so an
        /// area test in their expression — and in the condition of a rule every
        /// constraint of which is one of these — has no zone receiver
        /// (conventions, "Receiver domains of the dedicated checks").  The
        /// guarantee holds for the named consumer only: `solder_mask_sliver`
        /// binds no subject in its pass, `creepage`'s endpoint types and
        /// selection semantics changed, `silk_clearance` must not exclude zones
        /// on its own, and the clearance families, `connection_width` and the
        /// assertion and prohibition constraints can bind zones.
        bool zoneFreeConsumer(customRules::ConstraintType type) {
            using T = customRules::ConstraintType;
            switch (type) {
                case T::AnnularWidth:
                case T::BridgedMask:
                case T::CourtyardClearance:
                case T::DifferentialPairGap:
                case T::DifferentialPairUncoupled:
                case T::HoleSize:
                case T::HoleToHole:
                case T::Length:
                case T::Skew:
                case T::SolderMaskExpansion:
                case T::SolderPasteAbsoluteMargin:
                case T::SolderPasteRelativeMargin:
                case T::TextHeight:
                case T::LineWidth:
                case T::TrackAngle:
                case T::TrackSegmentLength:
                case T::TrackWidth:
                case T::ViaCount:
                case T::ViaDiameter:
                case T::ViaDangling:
                    return true;
                default:
                    return false;
            }
        }

        /// Why an area call whose receiver may be a zone is unverified.
        constexpr const char* zoneReceiver =
            "KiCad 10.0.0 can miss a collision a later release finds for a zone receiver, and whether the results agree for this rule is not established";

        /// Whether the area selector `selector` could pick `zone` in either
        /// release.  The documentation has the selector name an area, or match
        /// several names as a pattern; this takes the zone's UUID as well as its
        /// name, ignoring case, with `*` and `?` as wildcards.  That is at least
        /// what either release can match, so that no zone matching here is
        /// conclusive.  (A convention of this library.)
        bool mightSelect(std::string_view selector, const board::ZoneItem& zone) {
            const std::string pattern = lowered(selector);
            return customRules::wildcardMatch(pattern, lowered(zone.name)) || (zone.uuid() && customRules::wildcardMatch(pattern, lowered(zone.uuid()->str())));
        }

        /// Whether `zone` is a rule area (a keepout or an enabled placement
        /// area) rather than copper.
        bool isRuleArea(const board::ZoneItem& zone) {
            return zone.keepout.has_value() || (zone.placement && zone.placement->enabled);
        }

        /// Whether writing `footprint` in KiCad 10's board frame, as the board
        /// writer does, gives its zones the board-space outline they have now
        /// exactly: a turn by a whole number of right angles at unit scale takes
        /// points on the coordinate grid to points on it, where any other turn
        /// rounds them (conventions, "Board and footprint conversion to KiCad
        /// 10": "verify coordinates after quantization").
        bool exactFrame(const board::FootprintInstanceItem& footprint) {
            const geo::SimilarityTransform t = footprint.transform();
            return t.scale.x() == 1.0 && t.scale.y() == 1.0 && std::fmod(t.angle.degrees(), 90.0) == 0.0;
        }

        /// How messages name `zone`.
        std::string zoneName(const board::ZoneItem& zone) {
            if (!zone.name.empty()) {
                return "\"" + zone.name + "\"";
            }
            return zone.uuid() ? zone.uuid()->str() : std::string("without a name");
        }

        /// Reports into `out` what `board` says of an area call at `place` with
        /// the literal `selector`, on a receiver `established` as non-zone or
        /// not (conventions, "Custom rules in KiCad 10").  A selector that can
        /// match none of the board's zones and rule areas, its own or its
        /// footprints', leaves the call false in both releases, whatever its
        /// receiver.  Otherwise the receiver has to be established, and each
        /// match has to be a rule area whose outline the conversion keeps: one
        /// of the board's own, written as it is, or one of a footprint whose
        /// frame converts exactly (exactFrame()).  A copper zone selected as the
        /// area is not established to be tested alike.
        void settleArea(const Board& board, const std::string& selector, bool established, const std::string& place, Compatibility& out) {
            bool matched = false;
            std::vector<Error> found;
            for (auto zone = board.zones(); zone != zone.end(); ++zone) {
                if (!mightSelect(selector, *zone)) {
                    continue;
                }
                matched = true;
                if (!isRuleArea(*zone)) {
                    found.push_back(problem(place, "its area selector \"" + selector + "\" can select the copper zone " + zoneName(*zone) +
                                                       ", and whether KiCad 10 tests a copper zone as an area as it does now is not established"));
                    continue;
                }
                if (zone.footprint()) {
                    const auto* owner = qicad::getIf<board::FootprintInstanceItem>(&board.items()[zone.itemIndex()]);
                    if (!owner || !exactFrame(*owner)) {
                        found.push_back(problem(place, "its area selector \"" + selector + "\" can select the rule area " + zoneName(*zone) + " of footprint \"" +
                                                           zone.footprint()->libraryId +
                                                           "\", which is not turned by a whole number of right angles at unit scale, so the conversion to "
                                                           "KiCad 10's board frame rounds its outline"));
                    }
                }
            }
            if (!matched) {
                return;  // False in both releases.
            }
            if (!established) {
                out.unverified.push_back(problem(place, zoneReceiver));
            }
            for (auto& error : found) {
                out.unverified.push_back(std::move(error));
            }
        }

        /// Whether `rule` is plainly of text alone, which its whole condition says.
        /// Any other way of saying so is not looked for.
        bool ofTextAlone(const customRules::RuleItem& rule) {
            std::string condition;
            for (const char ch : rule.condition.value_or(std::string())) {
                if (ch != ' ' && ch != '\t') {
                    condition += ch;
                }
            }
            return condition == "A.Type=='Text'";
        }

        /// What KiCad 10 makes of the value `text` of a constraint, at `place`.
        void checkValue(const std::string& text, const std::string& place, Compatibility& out) {
            const auto info = customRules::analyzeValue(text);
            if (!info || !info->numeric) {
                out.unverified.push_back(problem(place, "its value \"" + text + "\" is not a number, and what KiCad 10 makes of it is not documented"));
            }
        }

    }  // namespace

    void checkRuleExpression(std::string_view expression, const std::string& place, bool zoneFreeReceiver, const Board* board, Compatibility& out) {
        const auto condition = customRules::Condition::compile(expression);
        if (!condition) {
            out.unverified.push_back(problem(place, "its expression cannot be read here, so what KiCad 10 makes of it is not known"));
            return;
        }
        for (const auto& name : condition->spelledFunctions()) {
            if (std::ranges::find(laterFunctions, name) != laterFunctions.end()) {
                out.refused.push_back(problem(place, "KiCad 10 has no function " + name + "()"));
            }
            // The area-test names are judged by the calls themselves below:
            // what KiCad 10 makes of a call depends on its receiver and
            // selector, not on its spelling.  Every other name is in the 10.0.0
            // baseline the conventions list.
        }
        // KiCad 10.0.0 can miss a collision a later release finds for a zone
        // receiver: the fill-versus-outline distinction applies to a zone
        // receiver only, and a guard on the call's own item or a dedicated
        // consumer that binds no zone completes the receiver check on its own.
        // What the selector matches is the board's to say (conventions, "Custom
        // rules in KiCad 10"): a literal name does not establish that it names
        // an ordinary rule area or that its matches are all board-level.  A
        // standalone rule file cannot say, so its calls stay unverified with
        // the receiver reported as verified; with the board, settleArea()
        // compares what the selector can match.  `AB` is undefined here, and a
        // selector that is not a name or pattern does not resolve at all.
        for (const auto& call : condition->areaCalls()) {
            using Receiver = customRules::Condition::AreaCall::Receiver;
            if (call.receiver == Receiver::AB) {
                // Every `AB.` function is undefined here; what KiCad 10 makes
                // of the call is not established.
                out.unverified.push_back(problem(place, "it tests the area of `AB`, and what KiCad 10 makes of that call is not established"));
                continue;
            }
            const bool established = zoneFreeReceiver || establishedReceiver(call);
            if (!call.selectorIsLiteral || call.selector.empty()) {
                out.unverified.push_back(problem(place, "its area selector does not name a single rule area, and which areas it selects is not established"));
            } else if (board) {
                settleArea(*board, call.selector, established, place, out);
            } else if (!established) {
                out.unverified.push_back(problem(place, zoneReceiver));
            } else if (call.selector.find_first_of("*?") != std::string::npos) {
                out.unverified.push_back(problem(place, "its area selector does not name a single rule area, and which areas it selects is not established"));
            } else {
                out.unverified.push_back(problem(place,
                                                 "its receiver is established as non-zone, but what the selector matches, and whether any matched area "
                                                 "belongs to a footprint, remain conditional on the board and are not established here"));
            }
        }
        for (const auto& name : condition->properties()) {
            if (name.starts_with("parent.")) {
                // Explicit parent navigation was added after the KiCad 10
                // baseline and is unsupported through 10.0.7.
                out.refused.push_back(problem(place, "KiCad 10 has no explicit parent navigation, so `" + name + "` is unsupported"));
            } else if (std::ranges::find(laterProperties, name) != laterProperties.end()) {
                out.refused.push_back(problem(place, "KiCad 10 has no `" + name + "`; it requires later data and rule support"));
            } else if (std::ranges::find(baselineProperties, name) != baselineProperties.end()) {
                // A baseline property: exact when the rest of the rule is.
            } else if (name == "name") {
                // KiCad 10.0.0 has `Name` for zones and rule areas, their
                // stored zone name (conventions, "Custom rules in KiCad 10").
                // What it reads on any other item, its own or its parent's by
                // implicit lookup, is not documented: each read has to be on an
                // item the expression establishes as a zone.
                for (const auto& read : condition->propertyReads()) {
                    if (read.name == "name" && !establishedZone(read)) {
                        out.unverified.push_back(problem(place, "it reads `name` of an item not established as a zone, and KiCad 10 documents "
                                                                "`Name` for zones and rule areas only"));
                        break;
                    }
                }
            } else {
                out.unverified.push_back(problem(place, "it reads `" + name + "`, and which item properties KiCad 10 has is not documented"));
            }
        }
    }

}  // namespace qicad::detail

namespace qicad {

    namespace {

        /// Adds to `out` the compatibility of the item `item` of a design-rules
        /// file for KiCad 10, with `board` — when the caller has one — as the
        /// design the rules belong to.
        void checkItem(const customRules::Item& item, const Board* board, Compatibility& out) {
            if (const auto* rule = qicad::getIf<customRules::RuleItem>(&item)) {
                const std::string place = "rule \"" + rule->name + "\"";
                if (rule->condition) {
                    // Each of the rule's constraints evaluates its condition
                    // against the items its own consumer binds: the condition
                    // has no zone receiver only when every one of them binds
                    // none, and a rule without constraints binds nothing here.
                    const bool zoneFree = !rule->constraints.empty() && std::ranges::all_of(rule->constraints, [](const customRules::Constraint& constraint) {
                        return detail::zoneFreeConsumer(constraint.type);
                    });
                    detail::checkRuleExpression(*rule->condition, place, zoneFree, board, out);
                }
                for (const auto& constraint : rule->constraints) {
                    const std::string type(customRules::to_string(constraint.type));
                    // Spelled as KiCad 10 has it, it is the rule KiCad 10 would read.
                    if (constraint.type == customRules::ConstraintType::LineWidth && !constraint.spelledTextThickness && !detail::ofTextAlone(*rule)) {
                        out.unverified.push_back(detail::problem(place,
                                                                 "its line_width becomes text_thickness, which KiCad 10 tests text alone against: "
                                                                 "not graphics, nor the borders of text boxes"));
                    }
                    if (detail::isLater(constraint.type)) {
                        out.refused.push_back(detail::problem(place, "KiCad 10 has no " + type + " constraint"));
                        continue;
                    }
                    if (constraint.expression) {
                        detail::checkRuleExpression(*constraint.expression, place + ", " + type, detail::zoneFreeConsumer(constraint.type), board, out);
                    }
                    for (const auto& value : {constraint.min, constraint.opt, constraint.max}) {
                        if (value) {
                            detail::checkValue(*value, place + ", " + type, out);
                        }
                    }
                    if (!constraint.extra.empty()) {
                        out.unverified.push_back(detail::problem(place + ", " + type, "it has clauses that are not known here"));
                    }
                }
                if (std::ranges::any_of(rule->extra, [](const ExtraItem& kept) { return std::holds_alternative<Unrecognized>(kept); })) {
                    out.unverified.push_back(detail::problem(place, "it has clauses that are not known here"));
                }
            } else if (const auto* unexpanded = qicad::getIf<customRules::UnexpandedRuleItem>(&item)) {
                out.unverified.push_back(Error{ErrorCode::ConversionRefused, "a rule uses the text variables " + std::to_string(unexpanded->variables.size()) +
                                                                                 " times, so what it says cannot be checked without them"});
            } else if (std::holds_alternative<Unrecognized>(item)) {
                out.unverified.push_back(Error{ErrorCode::ConversionRefused, "a form that is not known here"});
            }
        }

        /// The compatibility of `rules` for KiCad 10, with `board` — when the
        /// caller has one — as the design the rules belong to.
        Compatibility checkRulesFor(const CustomRules& rules, const Board* board) {
            Compatibility out;
            for (const auto& item : rules.items()) {
                checkItem(item, board, out);
            }
            return out;
        }

    }  // namespace

    Compatibility CustomRules::compatibility(KiCadRelease release) const {
        // Only KiCad 10's vocabulary is documented.
        switch (release) {
            case KiCadRelease::V10:
                break;
        }
        return checkRulesFor(*this, nullptr);
    }

    Compatibility CustomRules::compatibility(KiCadRelease release, const Board& board) const {
        switch (release) {
            case KiCadRelease::V10:
                break;
        }
        return checkRulesFor(*this, &board);
    }

}  // namespace qicad

namespace qicad::detail {

    CustomRules loadableRules(const CustomRules& rules, KiCadRelease release) {
        switch (release) {
            case KiCadRelease::V10:
                break;
        }
        customRules::Content content = rules.content();
        std::erase_if(content.items, [](const customRules::Item& item) {
            Compatibility found;
            checkItem(item, nullptr, found);
            return !found.refused.empty();
        });
        for (auto& item : content.items) {
            auto* rule = qicad::getIf<customRules::RuleItem>(&item);
            if (!rule) {
                continue;
            }
            for (auto& constraint : rule->constraints) {
                constraint.spelledTextThickness = constraint.type == customRules::ConstraintType::LineWidth;
                if (constraint.type != customRules::ConstraintType::TrackAngle) {
                    continue;
                }
                // Its grammar has no units for an angle, which is degrees.
                for (auto* bound : {&constraint.min, &constraint.opt, &constraint.max}) {
                    const auto info = *bound ? customRules::analyzeValue(**bound) : Result<customRules::ValueInfo>(customRules::ValueInfo{});
                    if (info && info->usesUnits && info->value) {
                        *bound = std::format("{}", *info->value);
                    }
                }
            }
        }
        return CustomRules(std::move(content));
    }

}  // namespace qicad::detail
