/// @file
/// A tree of axis-aligned boxes, for finding those that overlap a region
/// without looking at the rest, templated like Box.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <functional>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Parallel.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional boxes it is built from, each known by its index
    /// in that list, arranged so that those overlapping a region are found
    /// in time growing as the logarithm of how many there are, plus how
    /// many are found.  Boxes overlap when they share a point, so boxes that
    /// only touch overlap.  A box with a NaN coordinate could be anywhere, so
    /// is taken to overlap every region.  The tree does not change once
    /// built: build another when the boxes do.
    template <std::size_t N, std::floating_point T>
        requires(N >= 1)
    class BoxTree {
    public:
        using value_type = T;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        /// The tree of no boxes.
        BoxTree() = default;

        /// A tree of `boxes`, each known by its index there.
        explicit BoxTree(std::span<const Box<N, T>> boxes) {
            std::vector<Entry> entries;
            entries.reserve(boxes.size());
            for (std::size_t i = 0; i < boxes.size(); ++i) {
                if (unplaced(boxes[i])) {
                    _anywhere.push_back(i);
                    continue;
                }
                Entry entry{{boxes[i].min(), boxes[i].max()}, {}, i};
                for (std::size_t k = 0; k < N; ++k) {
                    entry.middle[k] = middle(entry.box, k);
                }
                entries.push_back(entry);
            }
            if (!entries.empty()) {
                _nodes.resize(nodeCounts(entries.size()).first);
                build(entries, 0, entries.size(), 0);
            }
            _boxes.reserve(entries.size());
            _indices.reserve(entries.size());
            for (const Entry& entry : entries) {
                _boxes.push_back(entry.box);
                _indices.push_back(entry.index);
            }
        }

        /// The number of boxes.
        [[nodiscard]] std::size_t size() const noexcept { return _indices.size() + _anywhere.size(); }

        /// Whether it holds no boxes.
        [[nodiscard]] bool empty() const noexcept { return size() == 0; }

        /// Whether `predicate`, called with the index of each box overlapping
        /// `region` in turn, in no particular order, returns true for one.  It
        /// is not called again once it has.
        template <class Predicate>
        [[nodiscard]] bool anyOverlapping(const Box<N, T>& region, Predicate&& predicate) const {
            for (const std::size_t i : _anywhere) {
                if (std::invoke(predicate, i)) {
                    return true;
                }
            }
            if (_nodes.empty()) {
                return false;
            }
            const Box<N, T> bounds{region.min(), region.max()};
            // Depth first, the left child of each node following it.  A
            // node's sibling waits on the stack for each level above it, and
            // the tree is balanced, so it is never deeper than this.
            std::array<std::size_t, std::numeric_limits<std::size_t>::digits> stack;
            std::size_t depth = 0;
            stack[depth++] = 0;
            while (depth > 0) {
                const std::size_t at = stack[--depth];
                const Node& node = _nodes[at];
                if (!overlap(node.box, bounds)) {
                    continue;
                }
                if (node.right == 0) {
                    for (std::size_t k = node.begin; k < node.end; ++k) {
                        if (overlap(_boxes[k], bounds) && std::invoke(predicate, _indices[k])) {
                            return true;
                        }
                    }
                    continue;
                }
                stack[depth++] = node.right;
                stack[depth++] = at + 1;
            }
            return false;
        }

        /// The indices of the boxes overlapping `region`, in increasing order.
        [[nodiscard]] std::vector<std::size_t> overlapping(const Box<N, T>& region) const {
            std::vector<std::size_t> out;
            (void)anyOverlapping(region, [&](std::size_t i) {
                out.push_back(i);
                return false;
            });
            std::ranges::sort(out);
            return out;
        }

    private:
        /// The most boxes a leaf holds.
        static constexpr std::size_t leafSize = 8;

        /// A box around the boxes `begin` to `end` in tree order: a leaf
        /// holding them, or, with `right` set, a node whose children split
        /// them, the left child following it and the right at `right`.
        struct Node {
            Box<N, T> box;
            std::size_t begin = 0;
            std::size_t end = 0;
            std::size_t right = 0;
        };

        [[nodiscard]] static bool unplaced(const Box<N, T>& box) noexcept {
            for (std::size_t i = 0; i < N; ++i) {
                if (std::isnan(box.start[i]) || std::isnan(box.end[i])) {
                    return true;
                }
            }
            return false;
        }

        /// Whether the ordered boxes `a` and `b` share a point.
        [[nodiscard]] static bool overlap(const Box<N, T>& a, const Box<N, T>& b) noexcept {
            for (std::size_t i = 0; i < N; ++i) {
                if (a.end[i] < b.start[i] || b.end[i] < a.start[i]) {
                    return false;
                }
            }
            return true;
        }

        /// Twice the centre of the ordered `box` along `axis`, finite even
        /// for a box reaching to infinity.
        [[nodiscard]] static T middle(const Box<N, T>& box, std::size_t axis) noexcept {
            constexpr T largest = std::numeric_limits<T>::max();
            return std::clamp(box.start[axis], -largest, largest) / 2 + std::clamp(box.end[axis], -largest, largest) / 2;
        }

        /// A box, ordered, with its middle along each axis and its index.
        struct Entry {
            Box<N, T> box;
            Vector<N, T> middle;
            std::size_t index;
        };

        /// How many nodes hold `count` boxes and `count` + 1, as build() splits them: a leaf
        /// for up to leafSize, else a node and those for each half, the smaller first.
        [[nodiscard]] static std::pair<std::size_t, std::size_t> nodeCounts(std::size_t count) noexcept {
            if (count < leafSize) {
                return {1, 1};
            }
            if (count == leafSize) {
                // One more is split into two leaves.
                return {1, 3};
            }
            // Halves of m and m + 1 boxes, as count and count + 1 are made of.
            const std::size_t m = count / 2;
            const auto [whole, more] = nodeCounts(m);
            if (count % 2 == 0) {
                return {1 + 2 * whole, 1 + whole + more};
            }
            return {1 + whole + more, 1 + 2 * more};
        }

        /// How many boxes are worth building a node's two halves at once.
        static constexpr std::size_t parallelSize = 4096;

        /// Makes the node at `at` hold `entries[begin]` to `entries[end]`,
        /// splitting them in half across the axis along which their middles
        /// spread widest until few enough are left for a leaf: its left
        /// child follows it, and its right follows all the nodes of the left.
        /// The halves of many boxes are built at once.
        void build(std::vector<Entry>& entries, std::size_t begin, std::size_t end, std::size_t at) {
            Box<N, T> box = entries[begin].box;
            Vector<N, T> low = entries[begin].middle;
            Vector<N, T> high = low;
            for (std::size_t k = begin + 1; k < end; ++k) {
                const Entry& entry = entries[k];
                for (std::size_t i = 0; i < N; ++i) {
                    box.start[i] = std::min(box.start[i], entry.box.start[i]);
                    box.end[i] = std::max(box.end[i], entry.box.end[i]);
                    low[i] = std::min(low[i], entry.middle[i]);
                    high[i] = std::max(high[i], entry.middle[i]);
                }
            }
            if (end - begin <= leafSize) {
                _nodes[at] = {box, begin, end, 0};
                return;
            }
            std::size_t axis = 0;
            for (std::size_t i = 1; i < N; ++i) {
                if (high[i] - low[i] > high[axis] - low[axis]) {
                    axis = i;
                }
            }
            const std::size_t half = begin + (end - begin) / 2;
            const auto first = entries.begin();
            std::nth_element(first + static_cast<std::ptrdiff_t>(begin), first + static_cast<std::ptrdiff_t>(half), first + static_cast<std::ptrdiff_t>(end),
                             [axis](const Entry& a, const Entry& b) { return a.middle[axis] < b.middle[axis]; });
            const std::size_t right = at + 1 + nodeCounts(half - begin).first;
            _nodes[at] = {box, begin, end, right};
            if (end - begin >= parallelSize) {
                forEachIndex(2, [&](std::size_t side) { side == 0 ? build(entries, begin, half, at + 1) : build(entries, half, end, right); });
            } else {
                build(entries, begin, half, at + 1);
                build(entries, half, end, right);
            }
        }

        std::vector<Node> _nodes;
        /// The boxes, ordered, in tree order.
        std::vector<Box<N, T>> _boxes;
        /// The index each of `_boxes` was given by.
        std::vector<std::size_t> _indices;
        /// The indices of the boxes with a NaN coordinate.
        std::vector<std::size_t> _anywhere;
    };

    /// A BoxTree of floats, in 2 dimensions.
    using BoxTree2f = BoxTree<2, float>;
    /// A BoxTree of doubles, in 2 dimensions.
    using BoxTree2d = BoxTree<2, double>;
    /// A BoxTree of floats, in 3 dimensions.
    using BoxTree3f = BoxTree<3, float>;
    /// A BoxTree of doubles, in 3 dimensions.
    using BoxTree3d = BoxTree<3, double>;

}  // namespace qicad::geo
