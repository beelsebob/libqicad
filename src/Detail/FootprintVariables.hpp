/// @file
/// Internal: the text variables a board footprint supplies to text in it
/// (see the PCB format's footprint-context text variables).
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"

namespace qicad::detail {

    /// What a footprint supplies to text drawn in it, as the PCB format
    /// lists it.
    struct FootprintValues {
        /// Its tokens: its fields by name (with the overrides of the
        /// environment's variant), `REFERENCE`, `VALUE`, `LAYER`,
        /// `FOOTPRINT_LIBRARY`, `FOOTPRINT_NAME`, its attributes'
        /// strings, and the pad lookups by exact pad number.
        StringMap variables;
        /// Its display properties, for `PROPERTY.NAME`, by lowered name,
        /// less `Component Class`.
        StringMap properties;
        /// Its `Component Class`, which reads the footprint, board and
        /// environment it was made from: valid while they are.
        std::function<std::optional<std::string>()> componentClass;
    };

    /// The fields of `footprint` as stored, with the overrides of `variant`.
    [[nodiscard]] StringMap storedFields(const board::FootprintInstanceItem& footprint, const std::optional<std::string>& variant);

    /// What `footprint`, one of `board`'s, supplies to text in it, its
    /// fields shown in their own context.
    [[nodiscard]] FootprintValues footprintValues(const board::FootprintInstanceItem& footprint, const Board& board, const Environment& environment);

    /// The value `values` gives `name`: a token, or a display property as
    /// `PROPERTY.NAME`; none when they give it none.
    [[nodiscard]] std::optional<std::string> footprintValue(const FootprintValues& values, const std::string& name);

    /// `text` as `environment.board` shows it, `local` searched first; as
    /// stored without a board.
    [[nodiscard]] std::string shownText(const std::string& text, const Environment& environment, const StringMap& local);

    /// `environment` for the text of `footprint`, with the values it
    /// supplies searched first (see footprintValues()); none, `environment`
    /// standing as it is, when `environment.board` is not set.
    [[nodiscard]] std::optional<Environment> footprintScope(const board::FootprintInstanceItem& footprint, const Environment& environment);

    /// The box of a footprint's text or field, in the footprint's frame, under the
    /// environment the footprint scopes (see footprintScope()): none when it is
    /// hidden, and a none within when it could not be measured.
    [[nodiscard]] std::optional<std::optional<geo::Box2d>> footprintTextBox(const board::TextAttributes& attributes, const geo::RigidTransform& position,
                                                                            const board::FootprintInstanceItem& footprint, const Environment& environment);

    /// `environment` with `local`, then `values` (its properties as
    /// `PROPERTY.NAME`, `NAME` matched without regard to case and with spaces
    /// for its underscores), searched first.
    [[nodiscard]] Environment inFootprintScope(const Environment& environment, std::shared_ptr<const FootprintValues> values, const StringMap& local = {});

}  // namespace qicad::detail
