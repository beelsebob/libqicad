// Board fabrication settings (`setup`) and the physical stackup.  The
// conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Drawing.hpp"

namespace qicad::board {

    /// Recognized dielectric models of a stackup section.
    enum class DielectricModel {
        Constant,          ///< `constant`
        DjordjevicSarkar,  ///< `djordjevic_sarkar`
    };

    /// The members of one stackup section: a whole copper, mask or silk layer,
    /// or one section of a dielectric (see StackupLayer::sublayers).
    /// `spec_frequency` and `dielectric_model` begin at
    /// board::versions::dielectricModels and are refused by the written format.
    struct StackupSublayer {
        std::optional<std::string> color;  ///< A colour name, or `#RRGGBBAA`.
        std::optional<double> thickness;
        /// `(thickness T locked)`: the thickness is fixed when the stackup is
        /// recalculated.
        bool thicknessLocked = false;
        std::optional<std::string> material;
        std::optional<double> epsilonR;
        std::optional<double> lossTangent;
        std::optional<double> specificationFrequency;  ///< Hz
        std::optional<DielectricModel> dielectricModel;
        Extra extra;

        friend bool operator==(const StackupSublayer&, const StackupSublayer&) = default;
    };

    /// What a conducting layer of a stackup is (see StackupLayer::conductor()).
    enum class ConductorType {
        Copper,
        SolderPaste,  ///< F.Paste or B.Paste.
    };

    /// What an insulating layer of a stackup is (see StackupLayer::insulator()).
    enum class InsulatorType {
        Core,
        Prepreg,
        SolderMask,  ///< F.Mask or B.Mask.
        Silkscreen,  ///< F.SilkS or B.SilkS.
        Other,       ///< A `dielectric ...` whose type is absent or unknown.
    };

    /// `(layer NAME (type TYPE) MEMBER... [addsublayer MEMBER...]...)` in a
    /// stackup.  NAME is a canonical board layer name, or a dielectric's name
    /// such as `dielectric 1`.  The members before the first `addsublayer` are
    /// the layer's own (its first section); each `addsublayer` atom starts a
    /// further dielectric section.
    struct StackupLayer {
        std::string name;
        /// `copper`, `core`, `prepreg`, `Top Solder Mask`, ...; kept as written.
        std::optional<std::string> type;
        StackupSublayer properties;
        std::vector<StackupSublayer> sublayers;

        /// What the layer is, if it conducts: by `name` if that is a copper,
        /// mask, paste or silkscreen layer's, else by `type`.  At most one of
        /// this and insulator() is set, and neither for a layer whose name and
        /// type do not say.
        [[nodiscard]] std::optional<ConductorType> conductor() const;
        /// What the layer is, if it insulates, told as for conductor().
        [[nodiscard]] std::optional<InsulatorType> insulator() const;
        /// Whether it is an insulating part of the board's body, which counts
        /// towards its thickness: Core, Prepreg or Other, not mask or
        /// silkscreen.
        [[nodiscard]] bool isSubstrate() const;
        /// Every section in the order stored, `properties` and then
        /// `sublayers`: at least one, and more only for a dielectric made of
        /// several.  Copies; what the file leaves out is unset in them.
        [[nodiscard]] std::vector<StackupSublayer> sections() const;

        friend bool operator==(const StackupLayer&, const StackupLayer&) = default;
    };

    /// `(edge_connector yes|no|bevelled)`
    enum class EdgeConnector {
        No,
        Yes,
        Bevelled,
    };

    /// `(stackup (layer ...)... [(copper_finish S)] [(dielectric_constraints B)]
    /// [(edge_connector E)] [(castellated_pads B)] [(edge_plating B)])`
    struct Stackup {
        std::vector<StackupLayer> layers;
        std::optional<std::string> copperFinish;
        std::optional<bool> dielectricConstraints;
        std::optional<EdgeConnector> edgeConnector;
        std::optional<bool> castellatedPads;
        std::optional<bool> edgePlating;
        Extra extra;

        friend bool operator==(const Stackup&, const Stackup&) = default;
    };

    /// `(tenting (front B) (back B))`, and the same layout for `covering` and
    /// `plugging`.  The older flat form, `(tenting [front] [back])`, is read as
    /// the sides it names set and the others clear.
    struct ViaProtection {
        std::optional<bool> front;
        std::optional<bool> back;
        Extra extra;

        friend bool operator==(const ViaProtection&, const ViaProtection&) = default;
    };

    /// `(zone_defaults (property (layer L) (hatch_position (xy X Y)))...)`: the
    /// board-wide hatch phase of each copper layer, for a zone without its
    /// own (see ZoneLayerProperties).  A record for a layer that already has
    /// one is kept in `extra`.
    struct ZoneDefaults {
        std::vector<ZoneLayerProperties> layerProperties;
        Extra extra;

        friend bool operator==(const ZoneDefaults&, const ZoneDefaults&) = default;
    };

    /// `setup`: board fabrication preferences.  The plot settings
    /// (`pcbplotparams`, output-dialog state) and any member not listed here are
    /// kept in `extra`.
    struct Setup {
        std::optional<Stackup> stackup;
        std::optional<double> padToMaskClearance;
        std::optional<double> solderMaskMinWidth;
        std::optional<double> solderMaskToCopperClearance;
        std::optional<double> padToPasteClearance;
        std::optional<double> padToPasteClearanceRatio;
        std::optional<bool> allowSoldermaskBridgesInFootprints;
        std::optional<ViaProtection> tenting;
        std::optional<ViaProtection> covering;
        std::optional<ViaProtection> plugging;
        std::optional<bool> capping;
        std::optional<bool> filling;
        std::optional<ZoneDefaults> zoneDefaults;
        std::optional<Point2d> auxiliaryAxisOrigin;
        std::optional<Point2d> gridOrigin;
        Extra extra;

        friend bool operator==(const Setup&, const Setup&) = default;
    };

}  // namespace qicad::board
