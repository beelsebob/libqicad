/// @file
/// Taking out of a finished report what other findings in it already say.  *This library's own:
/// KiCad's checks happen to find fewer of these, as it stops looking from an item at its first
/// finding, where these checks each find all they look for.  It is done once every check is done,
/// reading only what they found, so that no check depends on another's results.
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "QiCad/DesignRules.hpp"

namespace qicad {

    namespace {

        using Reference = board::ItemReference;

        /// The two items of a pair violation, in order; none for any other.
        std::optional<std::pair<Reference, Reference>> pairOf(const drc::Violation& violation) {
            if (violation.items.size() != 2) {
                return std::nullopt;
            }
            return std::minmax(violation.items[0].reference, violation.items[1].reference);
        }

        /// The layer a violation was found on, if it says.
        std::optional<std::string> layerOf(const drc::Violation& violation) {
            for (const drc::Location& location : violation.locations) {
                if (location.layer) {
                    return location.layer;
                }
            }
            return std::nullopt;
        }

        double measured(const drc::Violation& violation) {
            return violation.measurement ? violation.measurement->measured : 0.0;
        }

    }  // namespace

    void detail::withoutRepeats(drc::Report& report) {
        std::vector<drc::Violation> violations = std::move(report.violations).extract();
        std::vector<bool> dropped(violations.size(), false);

        // The items a clearance or short is between, every item of one along runs of track.
        std::map<Reference, std::set<std::size_t>> inCopper;
        for (std::size_t i = 0; i < violations.size(); ++i) {
            const drc::Check check = violations[i].check;
            if (check == drc::Check::Clearance || check == drc::Check::ShortingItems) {
                for (const drc::ViolationItem& item : violations[i].items) {
                    inCopper[item.reference].insert(i);
                }
            }
        }
        const auto saidInCopper = [&](const std::pair<Reference, Reference>& pair) {
            const auto first = inCopper.find(pair.first);
            const auto second = inCopper.find(pair.second);
            if (first == inCopper.end() || second == inCopper.end()) {
                return false;
            }
            return std::ranges::any_of(first->second, [&](std::size_t i) { return second->second.contains(i); });
        };

        // A hole clearance between items a clearance or short is between says no more.  Of what
        // is left, two holes each measured against the other's copper on one layer are one
        // finding: the less clearance is kept, the first as the report orders them where equal.
        std::map<std::tuple<Reference, Reference, std::optional<std::string>>, std::size_t> kept;
        for (std::size_t i = 0; i < violations.size(); ++i) {
            const drc::Violation& violation = violations[i];
            const auto pair = violation.check == drc::Check::HoleClearance ? pairOf(violation) : std::nullopt;
            if (!pair) {
                continue;
            }
            if (saidInCopper(*pair)) {
                dropped[i] = true;
                continue;
            }
            const auto [at, added] = kept.try_emplace({pair->first, pair->second, layerOf(violation)}, i);
            if (added) {
                continue;
            }
            if (measured(violation) < measured(violations[at->second])) {
                dropped[at->second] = true;
                at->second = i;
            } else {
                dropped[i] = true;
            }
        }

        std::vector<drc::Violation> out;
        out.reserve(violations.size());
        for (std::size_t i = 0; i < violations.size(); ++i) {
            if (!dropped[i]) {
                out.push_back(std::move(violations[i]));
            }
        }
        report.violations.insert(std::make_move_iterator(out.begin()), std::make_move_iterator(out.end()));
    }

}  // namespace qicad
