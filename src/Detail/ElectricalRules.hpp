/// @file
/// Internal: checking a schematic hierarchy's electrical rules, from the
/// connection graph its connectivity was derived from.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"

namespace qicad::detail {

    /// What a report was made from, for Schematic::isCurrent().
    struct ErcJob {
        std::uint64_t revision = 0;
    };

    /// What checking reads, all of it safe to read from other threads.
    struct ErcInputs {
        const std::vector<SchematicPage>& pages;
        const SchematicGraph& graph;
        /// Shows the root (Environment::forSchematic), with its project.
        const Environment& environment;
        const erc::RuleSet& rules;
        /// Polled; when set, checking is abandoned (ErrorCode::DocumentChanged).
        const std::atomic<bool>* stop = nullptr;
        const erc::ProgressCallback* progress = nullptr;
    };

    /// The report on the hierarchy of `inputs.pages`, as `docs/Electrical Rule
    /// Checking.md` describes it, under `inputs.rules`.  Its `job` is left for
    /// the caller to set.
    [[nodiscard]] Result<erc::Report> checkElectricalRules(const ErcInputs& inputs);

}  // namespace qicad::detail
