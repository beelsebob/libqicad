// Barcodes on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Item.hpp"

namespace kicad::board {

    enum class BarcodeType {
        Code39,      ///< `code39`
        Code128,     ///< `code128`
        DataMatrix,  ///< `datamatrix`
        Qr,          ///< `qr`
        MicroQr,     ///< `microqr`
    };

    /// Error correction, meaningful only for QR and Micro QR codes.
    enum class BarcodeEccLevel {
        L,  ///< `L`
        M,  ///< `M`
        Q,  ///< `Q`
        H,  ///< `H`
    };

    /// `(barcode [(locked B)] (at X Y ANGLE) (layer L) (size W H) (text S)
    /// (text_height H) (type TYPE) [(ecc_level E)] (hide B) (knockout B)
    /// [(margins X Y)] (uuid U) ...)`: an encoded mark, on a board or (in its
    /// local frame) in a footprint, its symbol rectangle of `size` centred on
    /// `at` and turned by its angle.
    struct BarcodeItem : kicad::Item {
        std::optional<bool> locked;
        std::optional<geometry::RigidTransform> at;
        std::optional<std::string> layer;
        std::optional<Vector2d> size;
        std::optional<std::string> text;
        std::optional<double> textHeight;
        std::optional<BarcodeType> type;
        std::optional<BarcodeEccLevel> eccLevel;
        std::optional<bool> hide;
        std::optional<bool> knockout;
        std::optional<Vector2d> margins;
        std::optional<Uuid> uuid;
        CustomProperties customProperties;
        Extra extra;

        /// An approximate, conservative box around the barcode: the symbol
        /// rectangle, and below it, unless hidden, a band for the text (1 mm
        /// below the symbol, `text_height` plus its pen width (an eighth of
        /// `text_height`, to the nanometre) tall, and as wide
        /// as the symbol or `text_height` plus the pen width per character,
        /// whichever is wider), widened when knocked out by the larger of
        /// `margins` and a tenth of the symbol's smaller side (rounded up to
        /// 0.1 mm), all turned with the barcode.  The text is in the stroke
        /// font, which this library does not lay out, and the encoded artwork
        /// is not generated, so this is not the exact outline.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the (turned) symbol rectangle or text band,
        /// widened as for boundingBox(): an approximation, not a test against
        /// the generated artwork.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const BarcodeItem&, const BarcodeItem&) = default;
    };

}  // namespace kicad::board
