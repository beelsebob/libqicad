/// @file
/// Runs the test cases, all or those whose names contain the argument, printing
/// each as it starts and how long it took, then the slowest.
///
/// Built with QICAD_TEST_LONGEST_SECONDS and QICAD_TEST_AVERAGE_SECONDS, it also
/// fails when any one case takes longer than the first, or a whole run's cases
/// longer than the second on average.
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <format>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "TestFramework.hpp"

namespace {

#if defined(QICAD_TEST_LONGEST_SECONDS) && defined(QICAD_TEST_AVERAGE_SECONDS)
    constexpr double longestAllowed = QICAD_TEST_LONGEST_SECONDS;
    constexpr double averageAllowed = QICAD_TEST_AVERAGE_SECONDS;
#else
    // No limits.
    constexpr double longestAllowed = 0;
    constexpr double averageAllowed = 0;
#endif

    // How many times a case that takes too long is run in all, the shortest
    // counting, so that other work on the machine does not fail it.
    constexpr int attempts = 3;

    // How many of the slowest cases are listed.
    constexpr std::size_t slowestListed = 10;

    // Runs a case, reporting any failure, and returns how long it took in
    // seconds.
    double timed(const test::Case& c) {
        const auto start = std::chrono::steady_clock::now();
        try {
            c.body();
        } catch (const test::Abort&) {
            // Already reported.
        } catch (const std::exception& e) {
            test::fail(c.name, 0, std::string("unexpected exception: ") + e.what());
        }
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }

}  // namespace

int main(int argc, char* argv[]) {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));
    const std::string_view filter = args.size() > 1 ? std::string_view(args[1]) : std::string_view();

    std::vector<const test::Case*> cases;
    for (const auto& c : test::registry()) {
        if (filter.empty() || c.name.find(filter) != std::string::npos) {
            cases.push_back(&c);
        }
    }

    std::size_t failedCases = 0;
    double total = 0;
    std::vector<std::pair<double, std::string_view>> times;
    for (const test::Case* c : cases) {
        std::cout << std::format("[{}/{}] {}\n", times.size() + 1, cases.size(), c->name) << std::flush;
        const int before = test::failures();
        double seconds = timed(*c);
        for (int run = 1; longestAllowed > 0 && run < attempts && seconds > longestAllowed && test::failures() == before; ++run) {
            seconds = std::min(seconds, timed(*c));
        }
        if (longestAllowed > 0 && seconds > longestAllowed && test::failures() == before) {
            test::fail(c->name, 0, std::format("took {:.3f} s, longer than the {} s a case may take", seconds, longestAllowed));
        }
        const bool ok = test::failures() == before;
        if (!ok) {
            ++failedCases;
        }
        total += seconds;
        times.emplace_back(seconds, c->name);
        std::cout << std::format("{} {} ({:.3f} s)\n", ok ? "[ PASS ]" : "[ FAIL ]", c->name, seconds) << std::flush;
    }

    std::ranges::stable_sort(times, std::ranges::greater{}, &std::pair<double, std::string_view>::first);
    std::cout << "\nslowest:\n";
    for (std::size_t i = 0; i < std::min(slowestListed, times.size()); ++i) {
        std::cout << std::format("    {:.3f} s  {}\n", times[i].first, times[i].second);
    }
    const double average = cases.empty() ? 0 : total / static_cast<double>(cases.size());
    std::cout << std::format("\n{}/{} test cases passed, in {:.1f} s, {:.3f} s on average\n", cases.size() - failedCases, cases.size(), total, average);

    bool ok = failedCases == 0 && !cases.empty();
    // A few cases picked out by name say nothing of the average.
    if (averageAllowed > 0 && filter.empty() && average > averageAllowed) {
        std::cerr << std::format("the cases took {:.3f} s on average, longer than the {} s allowed\n", average, averageAllowed);
        ok = false;
    }
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
