// Barcodes on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    enum class BarcodeType {
        Code39,
        Code128,
        DataMatrix,
        Qr,
        MicroQr,
    };

    /// Error correction, meaningful only for QR and Micro QR codes.
    enum class BarcodeEccLevel {
        L,
        M,
        Q,
        H,
    };

    /// `(barcode [(locked B)] (at X Y ANGLE) (layer L) (size W H) (text S)
    /// (text_height H) (type TYPE) [(ecc_level E)] (hide B) (knockout B)
    /// [(margins X Y)] (uuid U) ...)`: an encoded mark, on a board or (in its
    /// local frame) in a footprint, its symbol rectangle of `size` centred on
    /// `at` and turned by its angle.
    struct BarcodeItem : PlacedItem {
    public:
        explicit BarcodeItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        Vector2d size;
        std::optional<std::string> text;
        std::optional<double> textHeight;
        BarcodeType type = BarcodeType::Qr;
        BarcodeEccLevel eccLevel = BarcodeEccLevel::L;
        std::optional<bool> hide;
        std::optional<bool> knockout;
        std::optional<Vector2d> margins;
        CustomProperties customProperties;
        
        friend bool operator==(const BarcodeItem&, const BarcodeItem&) = default;

    private:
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
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the (turned) symbol rectangle or text band,
        /// widened as for boundingBox(): an approximation, not a test against
        /// the generated artwork.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
