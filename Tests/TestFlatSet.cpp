/// @file
/// The sorted set that reports hold what they found in.
#include "QiCad/FlatSet.hpp"

#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "TestFramework.hpp"

using qicad::FlatSet;

namespace {

    /// Ordered by `key` alone, as violations are by what identifies them.
    struct Entry {
        int key = 0;
        std::string note;

        friend bool operator==(const Entry&, const Entry&) = default;
    };

    struct ByKey {
        bool operator()(const Entry& a, const Entry& b) const { return a.key < b.key; }
    };

    using Entries = FlatSet<Entry, ByKey>;

    std::vector<int> valuesOf(const FlatSet<int>& set) {
        return {set.begin(), set.end()};
    }

}  // namespace

TEST_CASE("flat set: values are held once, in order") {
    FlatSet<int> set{5, 1, 3, 1, 5};
    CHECK((valuesOf(set) == std::vector{1, 3, 5}));
    const auto [at, added] = set.insert(4);
    CHECK(added);
    CHECK(*at == 4);
    const auto [there, again] = set.insert(3);
    CHECK(!again);
    CHECK(there - set.begin() == 1);
    CHECK((valuesOf(set) == std::vector{1, 3, 4, 5}));
    CHECK(set.size() == 4);
    CHECK(set.contains(4));
    CHECK(!set.contains(2));
    CHECK(set.find(2) == set.end());
    CHECK(set.find(6) == set.end());
    CHECK(set.begin()[2] == 4);
    CHECK((set == FlatSet<int>{5, 4, 3, 1}));
    CHECK(!(set == FlatSet<int>{5, 4, 3}));
    set.clear();
    CHECK(set.empty());
    CHECK(!set.contains(1));
}

TEST_CASE("flat set: a range is merged, the first of equivalent values kept") {
    Entries set{{2, "held"}, {8, "held"}};
    std::vector<Entry> more{{9, "first"}, {2, "late"}, {5, "first"}, {9, "second"}, {1, "first"}, {5, "second"}};
    set.insert(std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    const std::vector<Entry> expected{{1, "first"}, {2, "held"}, {5, "first"}, {8, "held"}, {9, "first"}};
    CHECK((std::vector<Entry>(set.begin(), set.end()) == expected));
    CHECK(!set.insert({8, "late"}).second);

    // Nothing, and everything again, change nothing.
    set.insert(more.end(), more.end());
    set.insert(expected.begin(), expected.end());
    CHECK((std::vector<Entry>(set.begin(), set.end()) == expected));

    const std::vector<Entry> taken = std::move(set).extract();
    CHECK((taken == expected));
    CHECK((Entries(taken.rbegin(), taken.rend()) == Entries(taken.begin(), taken.end())));
}
