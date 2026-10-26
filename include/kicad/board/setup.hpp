// Board fabrication settings (`setup`) and the physical stackup.  The
// conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/drawing.hpp"

namespace kicad::board {

    /// Recognized dielectric models of a stackup section.
    enum class DielectricModel {
        Constant,          ///< `constant`
        DjordjevicSarkar,  ///< `djordjevic_sarkar`
    };

    /// The members of one stackup section: a whole copper, mask or silk layer,
    /// or one section of a dielectric (see StackupLayer::sublayers).
    /// `spec_frequency` and `dielectric_model` begin at
    /// board::versions::dielectric_models and are refused by the written format.
    struct StackupSublayer {
        std::optional<std::string> color;  ///< A colour name, or `#RRGGBBAA`.
        std::optional<double> thickness;
        /// `(thickness T locked)`: the thickness is fixed when the stackup is
        /// recalculated.
        bool thickness_locked = false;
        std::optional<std::string> material;
        std::optional<double> epsilon_r;
        std::optional<double> loss_tangent;
        std::optional<double> spec_frequency;  ///< Hz
        std::optional<DielectricModel> dielectric_model;
        Extra extra;

        friend bool operator==(const StackupSublayer&, const StackupSublayer&) = default;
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
        std::optional<std::string> copper_finish;
        std::optional<bool> dielectric_constraints;
        std::optional<EdgeConnector> edge_connector;
        std::optional<bool> castellated_pads;
        std::optional<bool> edge_plating;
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

    /// `setup`: board fabrication preferences.  The plot settings
    /// (`pcbplotparams`, output-dialog state) and any member not listed here are
    /// kept in `extra`.
    struct Setup {
        std::optional<Stackup> stackup;
        std::optional<double> pad_to_mask_clearance;
        std::optional<double> solder_mask_min_width;
        std::optional<double> pad_to_paste_clearance;
        std::optional<double> pad_to_paste_clearance_ratio;
        std::optional<bool> allow_soldermask_bridges_in_footprints;
        std::optional<ViaProtection> tenting;
        std::optional<ViaProtection> covering;
        std::optional<ViaProtection> plugging;
        std::optional<bool> capping;
        std::optional<bool> filling;
        std::optional<Point> aux_axis_origin;
        std::optional<Point> grid_origin;
        Extra extra;

        friend bool operator==(const Setup&, const Setup&) = default;
    };

}  // namespace kicad::board
