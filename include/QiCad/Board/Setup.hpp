/// @file
/// Board fabrication settings (`setup`) and the physical stackup.  The
/// conventions of Board.hpp apply.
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
        std::optional<double> thickness;   ///< How thick it is, in mm.
        /// `(thickness T locked)`: the thickness is fixed when the stackup is
        /// recalculated.
        bool thicknessLocked = false;
        std::optional<std::string> material;             ///< The name of what it is made of.
        std::optional<double> epsilonR;                  ///< Its relative permittivity.
        std::optional<double> lossTangent;               ///< Its loss tangent.
        std::optional<double> specificationFrequency;    ///< Hz
        std::optional<DielectricModel> dielectricModel;  ///< How its permittivity varies with frequency.
        Extra extra;                                     ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const StackupSublayer&, const StackupSublayer&) = default;
    };

    /// What a conducting layer of a stackup is (see StackupLayer::conductor()).
    enum class ConductorType {
        Copper,       ///< A copper layer.
        SolderPaste,  ///< F.Paste or B.Paste.
    };

    /// What an insulating layer of a stackup is (see StackupLayer::insulator()).
    enum class InsulatorType {
        Core,        ///< A cured board the copper is laid on.
        Prepreg,     ///< What glues cores and copper together.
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
        std::string name;  ///< A board layer's canonical name, or a dielectric's own.
        /// `copper`, `core`, `prepreg`, `Top Solder Mask`, ...; kept as written.
        std::optional<std::string> type;
        StackupSublayer properties;              ///< Its own members: its first section.
        std::vector<StackupSublayer> sublayers;  ///< The dielectric sections after the first.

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
        No,        ///< The board has none.
        Yes,       ///< The board has one.
        Bevelled,  ///< The board has one, its edge bevelled.
    };

    /// `(stackup (layer ...)... [(copper_finish S)] [(dielectric_constraints B)]
    /// [(edge_connector E)] [(castellated_pads B)] [(edge_plating B)])`
    struct Stackup {
        std::vector<StackupLayer> layers;            ///< Its layers, from the front to the back.
        std::optional<std::string> copperFinish;     ///< The finish of its exposed copper, such as `ENIG`.
        std::optional<bool> dielectricConstraints;   ///< Its `dielectric_constraints` flag.
        std::optional<EdgeConnector> edgeConnector;  ///< Whether it has an edge connector, and of which kind.
        std::optional<bool> castellatedPads;         ///< Whether it has castellated pads.
        std::optional<bool> edgePlating;             ///< Whether its edge is plated.
        Extra extra;                                 ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Stackup&, const Stackup&) = default;
    };

    /// `(tenting (front B) (back B))`, and the same layout for `covering` and
    /// `plugging`.  The older flat form, `(tenting [front] [back])`, is read as
    /// the sides it names set and the others clear.
    struct ViaProtection {
        std::optional<bool> front;  ///< Whether it is done on the front.
        std::optional<bool> back;   ///< Whether it is done on the back.
        Extra extra;                ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ViaProtection&, const ViaProtection&) = default;
    };

    /// `(zone_defaults (property (layer L) (hatch_position (xy X Y)))...)`: the
    /// board-wide hatch phase of each copper layer, for a zone without its
    /// own (see ZoneLayerProperties).  A record for a layer that already has
    /// one is kept in `extra`.
    struct ZoneDefaults {
        std::vector<ZoneLayerProperties> layerProperties;  ///< The hatch phase of each layer that has one.
        Extra extra;                                       ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneDefaults&, const ZoneDefaults&) = default;
    };

    /// The `(tolerance ...)` list of a drill symbol profile, from
    /// board::versions::drillTolerances: how far a drill may run over and under
    /// its nominal diameter, in mm.  Entries are in file order, and the last one
    /// for a class or for an exact diameter and class is the one that resolves.
    /// Backdrills take no tolerance from it.  The written format has no place
    /// for it, and refuses one.
    struct DrillTolerances {
        /// How far a hole may run over (`plus`) and under (`minus`) nominal, both
        /// magnitudes, in mm; an explicit zero is a meaningful zero.
        struct Deviation {
            double plus = 0.0;
            double minus = 0.0;

            friend bool operator==(const Deviation&, const Deviation&) = default;
        };

        /// One entry: the default of a class, or the exact override of a diameter
        /// within it (`diameter` absent for the former), which replaces the class
        /// default and any earlier entry for the same key.
        struct Entry {
            bool plated = true;  ///< Whether the entry is for plated drills.
            std::optional<double> diameter;
            Deviation deviation;

            friend bool operator==(const Entry&, const Entry&) = default;
        };

        std::vector<Entry> entries;  ///< In file order, defaults and overrides alike.
        Extra extra;                 ///< What else it holds: comments, and members this library does not type.

        /// The deviation a drill of this class and nominal diameter takes: the
        /// last entry for its diameter and class, else the last entry for its
        /// class, else none, its tolerance being unspecified.
        [[nodiscard]] const Deviation* resolve(bool plated, double diameter) const {
            const Deviation* classDefault = nullptr;
            const Deviation* override = nullptr;
            for (const auto& entry : entries) {
                if (entry.plated != plated) {
                    continue;
                }
                if (entry.diameter) {
                    if (*entry.diameter == diameter) {
                        override = &entry.deviation;
                    }
                } else {
                    classDefault = &entry.deviation;
                }
            }
            return override ? override : classDefault;
        }

        friend bool operator==(const DrillTolerances&, const DrillTolerances&) = default;
    };

    /// `setup`: board fabrication preferences.  The plot settings
    /// (`pcbplotparams`, output-dialog state) and any member not listed here are
    /// kept in `extra`.
    struct Setup {
        std::optional<Stackup> stackup;                          ///< The layers it is made of.
        std::optional<double> padToMaskClearance;                ///< How much larger than a pad its mask opening is, on every side, in mm.
        std::optional<double> solderMaskMinWidth;                ///< The narrowest strip of mask left between two openings, in mm.
        std::optional<double> solderMaskToCopperClearance;       ///< The least distance from a mask opening to other copper, in mm.
        std::optional<double> padToPasteClearance;               ///< How much larger than a pad its paste is, on every side, in mm.
        std::optional<double> padToPasteClearanceRatio;          ///< As `padToPasteClearance`, but as a part of the pad's size.
        std::optional<bool> allowSoldermaskBridgesInFootprints;  ///< Whether mask bridges between the pads of one footprint are allowed.
        std::optional<ViaProtection> tenting;                    ///< Whether vias are tented, by default.
        std::optional<ViaProtection> covering;                   ///< Whether vias are covered, by default.
        std::optional<ViaProtection> plugging;                   ///< Whether vias are plugged, by default.
        std::optional<bool> capping;                             ///< Whether vias are capped, by default.
        std::optional<bool> filling;                             ///< Whether vias are filled, by default.
        std::optional<ZoneDefaults> zoneDefaults;                ///< What a zone takes when it has none of its own.
        std::optional<Point2d> auxiliaryAxisOrigin;              ///< The origin of drill and placement files.
        std::optional<Point2d> gridOrigin;                       ///< The origin of the grid.
        /// The tolerance list of the `drill_symbol_profile` record, taken out of
        /// it when it is well formed; the record itself is kept in `extra`.
        std::optional<DrillTolerances> drillTolerances;
        Extra extra;                                             ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Setup&, const Setup&) = default;
    };

}  // namespace qicad::board
