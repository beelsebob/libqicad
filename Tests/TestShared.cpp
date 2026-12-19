/// @file
/// Values shared by their copies until one is changed, and the stylesheet that
/// an Environment's copies share.
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Shared.hpp"
#include "QiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

using qicad::Environment;
using qicad::Shared;
using qicad::Stylesheet;

namespace {

    /// Counts how often one is copied.
    struct Counted {
        int value = 0;
        int* copies = nullptr;

        Counted() = default;
        Counted(int held, int* count) : value(held), copies(count) {}
        Counted(const Counted& other) : value(other.value), copies(other.copies) {
            if (copies) {
                ++*copies;
            }
        }
        Counted& operator=(const Counted&) = delete;
        ~Counted() = default;
    };

}  // namespace

TEST_CASE("Shared: copies share the value until one is edited") {
    int copies = 0;
    Shared<Counted> a{Counted(1, &copies)};
    copies = 0;
    Shared<Counted> b = a;
    const Shared<Counted> c = b;
    CHECK_EQ(copies, 0);
    CHECK(&*a == &*b);
    CHECK(&*a == &*c);

    b.edit().value = 2;
    CHECK_EQ(copies, 1);
    CHECK_EQ(a->value, 1);
    CHECK_EQ(b->value, 2);
    CHECK_EQ(c->value, 1);

    // `b` has its own now, so editing it again copies nothing.
    b.edit().value = 3;
    CHECK_EQ(copies, 1);
    // `a` still shares with `c`.
    a.edit().value = 4;
    CHECK_EQ(copies, 2);
    CHECK_EQ(c->value, 1);
}

TEST_CASE("Shared: the only one left holding a value edits it in place") {
    int copies = 0;
    Shared<Counted> a{Counted(1, &copies)};
    copies = 0;
    { const Shared<Counted> gone = a; }
    const Counted* before = &*a;
    a.edit().value = 2;
    CHECK(&*a == before);
    CHECK_EQ(copies, 0);
}

TEST_CASE("Shared: a moved-from one keeps its value, and assigning to itself is harmless") {
    Shared<std::string> a{std::string("text")};
    const Shared<std::string> b = std::move(a);
    CHECK_EQ(*a, std::string("text"));  // NOLINT(bugprone-use-after-move)
    const Shared<std::string>& same = a;
    a = same;
    CHECK_EQ(*a, std::string("text"));
    a = std::string("other");
    CHECK_EQ(*a, std::string("other"));
    CHECK_EQ(*b, std::string("text"));
}

TEST_CASE("Shared: equality compares the values") {
    Shared<std::string> a{std::string("text")};
    const Shared<std::string> copy = a;
    const Shared<std::string> apart{std::string("text")};
    CHECK(a == copy);
    CHECK(a == apart);
    a.edit() += "s";
    CHECK(!(a == copy));
}

TEST_CASE("Environment: copies share the stylesheet until one changes it") {
    Environment original;
    // Every environment not given a stylesheet shares the default one.
    CHECK(&*original.stylesheet == &*Environment{}.stylesheet);
    CHECK(*original.stylesheet == Stylesheet{});

    original.stylesheet.edit().materials.pasteMargin = 0.01;
    Environment copy = original;
    CHECK(&*copy.stylesheet == &*original.stylesheet);
    CHECK(&*original.withTextScope({{"NAME", "value"}}).stylesheet == &*original.stylesheet);

    copy.stylesheet.edit().materials.pasteMargin = 0.02;
    CHECK(original.stylesheet->materials.pasteMargin == 0.01);
    CHECK(copy.stylesheet->materials.pasteMargin == 0.02);

    Environment other = original;
    original.stylesheet.edit().materials.pasteMargin = 0.03;
    CHECK(other.stylesheet->materials.pasteMargin == 0.01);
    CHECK(original.stylesheet->materials.pasteMargin == 0.03);
    // The default is as it was.
    CHECK(*Environment{}.stylesheet == Stylesheet{});
}

TEST_CASE("Environment: threads read and edit copies sharing one stylesheet") {
    Environment environment;
    environment.stylesheet.edit().materials.pasteMargin = 1.0;
    const Stylesheet before = *environment.stylesheet;
    std::vector<char> right(8, 0);
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < right.size(); ++i) {
        // Each thread has a copy of its own, and half of them edit copies of it.
        threads.emplace_back([&right, &before, i, own = environment] {
            bool good = true;
            for (int round = 0; round < 50; ++round) {
                Environment copy = own;
                if (i % 2) {
                    copy.stylesheet.edit().materials.pasteMargin = round;
                    good = good && copy.stylesheet->materials.pasteMargin == round;
                }
                good = good && *own.stylesheet == before;
            }
            right[i] = good;
        });
    }
    // This thread's is edited once the others may be done with it, or not.
    environment.stylesheet.edit().materials.pasteMargin = 2.0;
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const char good : right) {
        CHECK(good != 0);
    }
    CHECK(environment.stylesheet->materials.pasteMargin == 2.0);
}
