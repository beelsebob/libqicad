/// @file
/// A sorted set held in one array, for the reports of checks.
#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <utility>
#include <vector>

namespace qicad {

    /// Distinct values in order, in one array, so that they can be reached by
    /// position too.  What is needed of C++23's std::flat_set, which not every
    /// standard library has yet (Visual Studio 2022's has not), under the same names.
    ///
    /// `Compare` orders the values; of those it holds equivalent, the first
    /// inserted is kept.  Inserting moves what comes after, and invalidates
    /// iterators; insert many at once as a range.
    template <class T, class Compare = std::less<T>>
    class FlatSet {
    public:
        using key_type = T;
        using value_type = T;
        using key_compare = Compare;
        using container_type = std::vector<T>;
        using size_type = std::size_t;
        using difference_type = std::ptrdiff_t;
        using reference = const T&;
        using const_reference = const T&;
        using const_iterator = typename std::vector<T>::const_iterator;
        using iterator = const_iterator;  ///< Values cannot be changed in place.

        /// No values.
        FlatSet() = default;

        /// `values`, in any order.
        FlatSet(std::initializer_list<T> values) { insert(values.begin(), values.end()); }

        /// The values in `[first, last)`, in any order.
        template <std::input_iterator It>
        FlatSet(It first, It last) {
            insert(std::move(first), std::move(last));
        }

        [[nodiscard]] const_iterator begin() const noexcept { return _values.begin(); }
        [[nodiscard]] const_iterator end() const noexcept { return _values.end(); }

        /// Whether it holds no values.
        [[nodiscard]] bool empty() const noexcept { return _values.empty(); }

        /// How many values it holds.
        [[nodiscard]] std::size_t size() const noexcept { return _values.size(); }

        /// The first value not before `value`.
        [[nodiscard]] const_iterator lower_bound(const T& value) const { return std::lower_bound(_values.begin(), _values.end(), value, _before); }

        /// The value equivalent to `value`, or end().
        [[nodiscard]] const_iterator find(const T& value) const {
            const auto at = lower_bound(value);
            return at != end() && !_before(value, *at) ? at : end();
        }

        /// Whether it holds a value equivalent to `value`.
        [[nodiscard]] bool contains(const T& value) const { return find(value) != end(); }

        /// Adds `value`, unless it holds an equivalent one.  Where that or
        /// `value` now is, and whether it was added.
        std::pair<iterator, bool> insert(T value) {
            const auto at = lower_bound(value);
            if (at != end() && !_before(value, *at)) {
                return {at, false};
            }
            return {_values.insert(at, std::move(value)), true};
        }

        /// Adds the values in `[first, last)`, in any order, that it holds no
        /// equivalent of.
        template <std::input_iterator It>
        void insert(It first, It last) {
            const auto had = static_cast<std::ptrdiff_t>(_values.size());
            for (; first != last; ++first) {
                _values.push_back(*first);
            }
            const auto added = _values.begin() + had;
            std::stable_sort(added, _values.end(), _before);
            std::inplace_merge(_values.begin(), added, _values.end(), _before);
            // In order, so one is equivalent to the last unless that is before it.
            _values.erase(std::unique(_values.begin(), _values.end(), [this](const T& a, const T& b) { return !_before(a, b); }), _values.end());
        }

        /// Takes out every value.
        void clear() noexcept { _values.clear(); }

        /// Its values, in order, leaving it empty.
        [[nodiscard]] std::vector<T> extract() && { return std::exchange(_values, {}); }

        /// Equal when they hold equal values.
        [[nodiscard]] friend bool operator==(const FlatSet& a, const FlatSet& b) { return a._values == b._values; }

    private:
        std::vector<T> _values;
        Compare _before{};
    };

}  // namespace qicad
