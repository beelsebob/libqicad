/// @file
/// Converting between the time of the files' clock and the system's.
#pragma once

#include <chrono>
#include <filesystem>

namespace qicad::detail {

    /// `time` by the system's clock.  The files' clock need only convert to one
    /// of the system's and UTC's, and Visual C++'s does to UTC's; libc++ has no
    /// std::chrono::clock_cast, which would do either.
    [[nodiscard]] inline auto systemTime(std::filesystem::file_time_type time) {
#if defined(_MSC_VER)
        return std::chrono::clock_cast<std::chrono::system_clock>(time);
#else
        return std::filesystem::file_time_type::clock::to_sys(time);
#endif
    }

    /// `time` by the files' clock.
    template <class Duration>
    [[nodiscard]] std::filesystem::file_time_type fileTime(std::chrono::sys_time<Duration> time) {
#if defined(_MSC_VER)
        const auto converted = std::chrono::clock_cast<std::filesystem::file_time_type::clock>(time);
#else
        const auto converted = std::filesystem::file_time_type::clock::from_sys(time);
#endif
        return std::chrono::time_point_cast<std::filesystem::file_time_type::duration>(converted);
    }

}  // namespace qicad::detail
