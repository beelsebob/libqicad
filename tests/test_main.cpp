#include <cstdlib>
#include <exception>
#include <iostream>
#include <span>
#include <string_view>

#include "test_framework.hpp"

int main(int argc, char* argv[]) {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));
    const std::string_view filter = args.size() > 1 ? std::string_view(args[1]) : std::string_view();

    int run = 0;
    int failed_cases = 0;
    for (const auto& c : test::registry()) {
        if (!filter.empty() && c.name.find(filter) == std::string::npos) {
            continue;
        }
        ++run;
        const int before = test::failures();
        try {
            c.body();
        } catch (const test::Abort&) {
            // Already reported.
        } catch (const std::exception& e) {
            test::fail(c.name, 0, std::string("unexpected exception: ") + e.what());
        }
        const bool ok = test::failures() == before;
        if (!ok) {
            ++failed_cases;
        }
        std::cout << (ok ? "[ PASS ] " : "[ FAIL ] ") << c.name << '\n';
    }
    std::cout << '\n' << run - failed_cases << "/" << run << " test cases passed\n";
    return failed_cases == 0 && run > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
