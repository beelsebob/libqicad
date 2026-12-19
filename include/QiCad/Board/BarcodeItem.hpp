/// @file
/// Barcodes on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// The code a barcode is drawn in.
    enum class BarcodeType {
        Code39,      ///< Code 39, a linear code.
        Code128,     ///< Code 128, a linear code.
        DataMatrix,  ///< A Data Matrix.
        Qr,          ///< A QR code.
        MicroQr,     ///< A Micro QR code.
    };

    /// Error correction, meaningful only for QR and Micro QR codes.
    enum class BarcodeEccLevel {
        L,  ///< Low: about 7% of it may be damaged.
        M,  ///< Medium: about 15% of it may be damaged.
        Q,  ///< Quartile: about 25% of it may be damaged.
        H,  ///< High: about 30% of it may be damaged.
    };

    /// `(barcode [(locked B)] (at X Y ANGLE) (layer L) (size W H) (text S)
    /// (text_height H) (type TYPE) [(ecc_level E)] (hide B) (knockout B)
    /// [(margins X Y)] (uuid U) ...)`: an encoded mark, on a board or (in its
    /// local frame) in a footprint, its symbol rectangle of `size` centred on
    /// `at` and turned by its angle.
    struct BarcodeItem : PlacedItem, ParentedItem {
    public:
        /// A barcode centred on `position`, on `layer`.
        explicit BarcodeItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        Vector2d size;                                  ///< The width and height of its symbol.
        std::optional<std::string> text;                ///< The text it encodes.
        std::optional<double> textHeight;               ///< The height of the text shown beside it.
        BarcodeType type = BarcodeType::Qr;             ///< The code it is drawn in.
        BarcodeEccLevel eccLevel = BarcodeEccLevel::L;  ///< How much error correction it has, for a QR or Micro QR code.
        std::optional<bool> hide;                       ///< Whether it is hidden.
        std::optional<bool> knockout;                   ///< Whether it is cut out of a filled rectangle, rather than drawn.
        std::optional<Vector2d> margins;                ///< The margins of its knockout, across and down.
        CustomProperties customProperties;              ///< Its `custom_property` records.
        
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
