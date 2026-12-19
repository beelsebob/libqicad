/// @file
/// Whether a schematic's cached symbol matches its library's, as
/// `docs/Electrical Rule Checking.md` (Symbol library parity) describes the
/// comparison lib_symbol_mismatch makes.
#pragma once

#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    /// `definition` with its fields as its format defines them
    /// (Symbol File Format, Fields and ordinary properties): each of the five
    /// mandatory fields there once, named as the standard spells it (a
    /// property naming one in any case is it, a later one replacing an
    /// earlier), one it lacks added before its other fields with the
    /// defaults (empty, at (0, 0, 0), 1.27 mm, Footprint, Datasheet and
    /// Description hidden); and a legacy `ki_description` folded into the
    /// description in file order, giving it only its text (a field with the
    /// defaults when there is none yet).  Everything else is left as it is.
    [[nodiscard]] Symbol withEffectiveFields(const Symbol& definition);

    /// Whether `cached`, a definition cached in a schematic, matches `library`,
    /// the flattened definition its library holds now, under `options` (each
    /// switch at its default when unset).
    ///
    /// Compared: the power kind, unit count, footprint filters, keywords, pin
    /// maps, footprint associations, pin-name offset, unit lock (`ki_locked`),
    /// unit display names and body styles; the shapes (not text or text
    /// boxes), their strokes' widths 0 without a stroke and 0.1524 mm for one
    /// without a width, sorted and without
    /// repeats, their coordinates and stroke widths to two schematic units
    /// (0.0002 mm) and their angles to two tenths of a degree; the pins, each
    /// matched by number in a compatible unit and style, both ways, but not by
    /// name; and the fields (withEffectiveFields()), by name; footprint
    /// filters with their brace escapes decoded.  The switches add the pin and field
    /// visibilities, the alternate functions, the field texts, positions and
    /// styles, and the assembly flags; `extra_fields` a field `library` has and
    /// `cached` lacks, and `missing_fields` the reverse, as KiCad has them.
    /// UUIDs, library identities, the jumper flag and `exclude_from_sim` are not
    /// compared, nor are units' and styles' numbers once shapes and pins are
    /// paired.
    [[nodiscard]] bool matchesLibrary(const Symbol& library, const Symbol& cached, const project::SymbolComparison& options);

}  // namespace qicad::detail
