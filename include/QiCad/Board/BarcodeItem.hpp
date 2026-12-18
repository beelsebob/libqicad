// Barcodes on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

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
    struct BarcodeItem : PlacedItem, ParentedItem {
    public:
        explicit BarcodeItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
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
        
        /// A copy in board coordinates with no parent(), moved and
        /// turned but keeping its size, its text height times its footprint's
        /// y scale.  (It has no text width, so text scaled unevenly keeps its
        /// proportions here.)
        [[nodiscard]] BarcodeItem toBoardSpace() const;

        friend bool operator==(const BarcodeItem&, const BarcodeItem&) = default;

    private:
        /// The box around the barcode: the symbol rectangle, and below it,
        /// unless hidden, its text's glyphs (the default stroke font,
        /// `text_height` tall and wide with a pen of an eighth of that, to
        /// the nanometre, centred across with their top 1 mm below the
        /// symbol), widened when knocked out by the larger of `margins` and a
        /// tenth of the symbol's smaller side (rounded up to 0.1 mm), all
        /// turned with the barcode.  Text that cannot be laid out is taken as
        /// a band `text_height` plus its pen tall and as wide as the symbol or
        /// `text_height` plus the pen per character, whichever is wider.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the (turned) symbol rectangle or text box,
        /// widened as for boundingBox(): boxes, not a test against the
        /// generated artwork.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
