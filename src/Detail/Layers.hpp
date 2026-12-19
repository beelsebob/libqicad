/// @file
/// What the layer names of pads, zones and the like stand for.
#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::detail {

    /// Whether `listed`, a name in an item's list of layers, takes the layer with the canonical
    /// name `layer`: it is that name, or a wildcard matching it, `*.Cu` every layer ending in
    /// `.Cu` and `F&B.Cu` F.Cu and B.Cu, and so for other endings.
    [[nodiscard]] inline bool takesLayer(std::string_view listed, std::string_view layer) {
        if (listed == layer) {
            return true;
        }
        if (listed.starts_with("*.")) {
            return layer.ends_with(listed.substr(1));
        }
        return listed.starts_with("F&B.") && (layer.starts_with("F.") || layer.starts_with("B.")) && layer.substr(1) == listed.substr(3);
    }

    /// Whether any of `listed` takes `layer`.
    [[nodiscard]] inline bool takesLayer(const StringList& listed, std::string_view layer) {
        return std::ranges::any_of(listed, [&](const std::string& name) { return takesLayer(name, layer); });
    }

    /// Calls `visit` with each layer that `listed` stands for on a board whose layers are named
    /// `layers`.  Only `*.` depends on the board: a layer's own name stands for itself, and
    /// `F&B.` for both sides, whether or not the board has them.
    template <class F>
    void forEachLayerTaken(const std::string& listed, const std::vector<std::string>& layers, F&& visit) {
        if (listed.starts_with("*.")) {
            for (const std::string& layer : layers) {
                if (takesLayer(listed, layer)) {
                    visit(layer);
                }
            }
        } else if (listed.starts_with("F&B.")) {
            const std::string suffix = listed.substr(3);
            visit("F" + suffix);
            visit("B" + suffix);
        } else if (!listed.empty()) {
            visit(listed);
        }
    }

}  // namespace qicad::detail
