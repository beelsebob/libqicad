cmake_minimum_required(VERSION 3.25)

project(kicad_rw
    VERSION 0.1.0
    DESCRIPTION "Clean-room C++23 library for reading and writing KiCad project files"
    LANGUAGES CXX)

option(KICAD_RW_BUILD_TESTS "Build the kicad_rw unit tests" ${PROJECT_IS_TOP_LEVEL})
option(KICAD_RW_BUILD_TOOLS "Build the kicad_rw command-line tool" ${PROJECT_IS_TOP_LEVEL})
option(KICAD_RW_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(KICAD_RW_FETCH_JSON "Download nlohmann_json if it is not installed" ON)
option(KICAD_RW_WITH_JPEG "Read JPEG image resolution with libjpeg (schematic image-scale upgrades)" ON)

# --- dependencies -------------------------------------------------------------

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
    if(NOT KICAD_RW_FETCH_JSON)
        message(FATAL_ERROR "nlohmann_json >= 3.11 not found and KICAD_RW_FETCH_JSON is OFF")
    endif()
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    set(JSON_Install ON CACHE INTERNAL "")
    FetchContent_MakeAvailable(nlohmann_json)
endif()

# Image resolution for upgrading old schematic image scales.
find_package(PNG REQUIRED)
if(KICAD_RW_WITH_JPEG)
    find_package(JPEG REQUIRED)
endif()

# --- library ------------------------------------------------------------------

add_library(kicad_rw
    src/board_reader.cpp
    src/board_writer.cpp
    src/custom_rules_diagnostics.cpp
    src/custom_rules_reader.cpp
    src/custom_rules_writer.cpp
    src/database_library.cpp
    src/design_block.cpp
    src/drc_expression.cpp
    src/footprint_library.cpp
    src/library_table.cpp
    src/detail/files.cpp
    src/detail/image_resolution.cpp
    src/detail/layout.cpp
    src/detail/reader.cpp
    src/detail/unicode.cpp
    src/detail/writer.cpp
    src/io.cpp
    src/jobset.cpp
    src/local_state_reader.cpp
    src/local_state_writer.cpp
    src/project_reader.cpp
    src/project_writer.cpp
    src/schematic_reader.cpp
    src/schematic_writer.cpp
    src/sexpr.cpp
    src/symbol_library_directory.cpp
    src/uuid.cpp
    src/worksheet.cpp)
add_library(kicad_rw::kicad_rw ALIAS kicad_rw)

target_compile_features(kicad_rw PUBLIC cxx_std_23)
set_target_properties(kicad_rw PROPERTIES
    CXX_EXTENSIONS OFF
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})

target_include_directories(kicad_rw
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(kicad_rw PUBLIC nlohmann_json::nlohmann_json PRIVATE PNG::PNG)
target_compile_definitions(kicad_rw PRIVATE KICAD_RW_VERSION="${PROJECT_VERSION}")
if(KICAD_RW_WITH_JPEG)
    target_link_libraries(kicad_rw PRIVATE JPEG::JPEG)
    target_compile_definitions(kicad_rw PRIVATE KICAD_RW_WITH_JPEG=1)
endif()

function(kicad_rw_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
        if(KICAD_RW_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                 -Wsign-conversion -Wnon-virtual-dtor)
        if(KICAD_RW_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

kicad_rw_set_warnings(kicad_rw)

# --- install ------------------------------------------------------------------

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS kicad_rw EXPORT kicad_rwTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/kicad DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(EXPORT kicad_rwTargets
    NAMESPACE kicad_rw::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/kicad_rw)

configure_package_config_file(cmake/kicad_rwConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/kicad_rwConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/kicad_rw)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/kicad_rwConfigVersion.cmake
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/kicad_rwConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/kicad_rwConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/kicad_rw)

# --- tool and tests -----------------------------------------------------------

if(KICAD_RW_BUILD_TOOLS)
    add_executable(kicad_rw_tool tools/kicad_rw_tool.cpp)
    target_link_libraries(kicad_rw_tool PRIVATE kicad_rw::kicad_rw)
    kicad_rw_set_warnings(kicad_rw_tool)

    add_executable(kicad_show tools/kicad_show.cpp)
    target_link_libraries(kicad_show PRIVATE kicad_rw::kicad_rw)
    kicad_rw_set_warnings(kicad_show)
    install(TARGETS kicad_show kicad_rw_tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(KICAD_RW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
    if(KICAD_RW_BUILD_TOOLS)
        set(fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_pro)
        add_test(NAME kicad_show_text COMMAND kicad_show ${fixture})
        set_tests_properties(kicad_show_text PROPERTIES PASS_REGULAR_EXPRESSION "Net class \"Default\"")
        add_test(NAME kicad_show_json COMMAND kicad_show --json ${fixture})
        set_tests_properties(kicad_show_json PROPERTIES PASS_REGULAR_EXPRESSION "\"net_settings\"")
        set(board_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_pcb)
        add_test(NAME kicad_show_board COMMAND kicad_show ${board_fixture})
        set_tests_properties(kicad_show_board PROPERTIES PASS_REGULAR_EXPRESSION "Pad \"2\" \\(thru_hole circle\\)")
        add_test(NAME kicad_show_board_normalized COMMAND kicad_show --normalized ${board_fixture})
        set_tests_properties(kicad_show_board_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(kicad_pcb")
        add_test(NAME kicad_rw_tool_board COMMAND kicad_rw_tool validate ${board_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/legacy.kicad_pcb)
        set(footprint_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_mod)
        add_test(NAME kicad_show_footprint COMMAND kicad_show ${footprint_fixture})
        set_tests_properties(kicad_show_footprint PROPERTIES PASS_REGULAR_EXPRESSION "Pad \"9\" \\(thru_hole circle\\)")
        add_test(NAME kicad_show_footprint_normalized COMMAND kicad_show --normalized ${footprint_fixture})
        set_tests_properties(kicad_show_footprint_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 20260206\\)")
        add_test(NAME kicad_rw_tool_footprint COMMAND kicad_rw_tool validate ${footprint_fixture})
        set(schematic_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_sch)
        add_test(NAME kicad_show_schematic COMMAND kicad_show ${schematic_fixture})
        set_tests_properties(kicad_show_schematic PROPERTIES PASS_REGULAR_EXPRESSION "Library symbol \"Device:R\"")
        add_test(NAME kicad_rw_tool_schematic COMMAND kicad_rw_tool validate ${schematic_fixture})
        set(symbol_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_sym)
        add_test(NAME kicad_show_symbol_library COMMAND kicad_show ${symbol_fixture})
        set_tests_properties(kicad_show_symbol_library PROPERTIES PASS_REGULAR_EXPRESSION "Library symbol \"R_Small\"")
        add_test(NAME kicad_show_symbol_library_normalized COMMAND kicad_show --normalized ${symbol_fixture})
        set_tests_properties(kicad_show_symbol_library_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 20261015\\)")
        add_test(NAME kicad_rw_tool_symbol_library COMMAND kicad_rw_tool validate ${symbol_fixture})
        set(symbol_directory_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_symdir)
        add_test(NAME kicad_show_symbol_library_directory COMMAND kicad_show ${symbol_directory_fixture})
        set_tests_properties(kicad_show_symbol_library_directory PROPERTIES PASS_REGULAR_EXPRESSION
                             "4 symbol\\(s\\) in 3 member\\(s\\)")
        add_test(NAME kicad_show_symbol_library_directory_normalized COMMAND kicad_show --normalized
                 ${symbol_directory_fixture})
        set_tests_properties(kicad_show_symbol_library_directory_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "==> R_Small.kicad_sym <==")
        add_test(NAME kicad_rw_tool_symbol_library_directory COMMAND kicad_rw_tool validate ${symbol_directory_fixture})
        set_tests_properties(kicad_rw_tool_symbol_library_directory PROPERTIES PASS_REGULAR_EXPRESSION
                             "4 symbol\\(s\\) in 3 member\\(s\\)")
        set(rules_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_dru)
        add_test(NAME kicad_show_custom_rules COMMAND kicad_show ${rules_fixture})
        set_tests_properties(kicad_show_custom_rules PROPERTIES PASS_REGULAR_EXPRESSION "Rule \"HV\"")
        add_test(NAME kicad_show_custom_rules_normalized COMMAND kicad_show --normalized ${rules_fixture})
        set_tests_properties(kicad_show_custom_rules_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 2\\)")
        add_test(NAME kicad_rw_tool_custom_rules COMMAND kicad_rw_tool validate ${rules_fixture})
        set(fp_table_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/fp-lib-table)
        add_test(NAME kicad_show_fp_lib_table COMMAND kicad_show ${fp_table_fixture})
        set_tests_properties(kicad_show_fp_lib_table PROPERTIES PASS_REGULAR_EXPRESSION
                             "type: \"Table\" \\(nested table\\)")
        add_test(NAME kicad_show_fp_lib_table_normalized COMMAND kicad_show --normalized ${fp_table_fixture})
        set_tests_properties(kicad_show_fp_lib_table_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\(name \"Connectors\"\\)\n +\\(type \"KiCad\"\\)")
        set(sym_table_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/sym-lib-table)
        add_test(NAME kicad_rw_tool_lib_tables COMMAND kicad_rw_tool validate ${fp_table_fixture} ${sym_table_fixture})
        add_test(NAME kicad_show_sym_lib_table COMMAND kicad_show ${sym_table_fixture})
        set_tests_properties(kicad_show_sym_lib_table PROPERTIES PASS_REGULAR_EXPRESSION "Library \"Unpacked\"")
        set(worksheet_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_wks)
        add_test(NAME kicad_show_worksheet COMMAND kicad_show ${worksheet_fixture})
        set_tests_properties(kicad_show_worksheet PROPERTIES PASS_REGULAR_EXPRESSION "Polygon with 2 contour\\(s\\)")
        add_test(NAME kicad_show_worksheet_normalized COMMAND kicad_show --normalized
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/legacy.kicad_wks)
        set_tests_properties(kicad_show_worksheet_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\(version 20231118\\)")
        add_test(NAME kicad_rw_tool_worksheet COMMAND kicad_rw_tool validate ${worksheet_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/legacy.kicad_wks)
        set(jobset_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_jobset)
        add_test(NAME kicad_show_jobset COMMAND kicad_show ${jobset_fixture})
        set_tests_properties(kicad_show_jobset PROPERTIES PASS_REGULAR_EXPRESSION
                             "runs: pcb_export_drill, pcb_export_gerbers")
        add_test(NAME kicad_show_jobset_normalized COMMAND kicad_show --normalized ${jobset_fixture})
        set_tests_properties(kicad_show_jobset_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\"format\": \"zip\"")
        add_test(NAME kicad_rw_tool_jobset COMMAND kicad_rw_tool validate ${jobset_fixture})
        set(dbl_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_dbl)
        add_test(NAME kicad_show_database_library COMMAND kicad_show ${dbl_fixture})
        set_tests_properties(kicad_show_database_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "Field \"Footprint\" from column \"Footprints\" \\(ignored")
        add_test(NAME kicad_show_database_library_normalized COMMAND kicad_show --normalized ${dbl_fixture})
        set_tests_properties(kicad_show_database_library_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"timeout_seconds\": 5")
        add_test(NAME kicad_rw_tool_database_library COMMAND kicad_rw_tool validate ${dbl_fixture})
        set(block_library_fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_blocks)
        add_test(NAME kicad_show_design_block_library COMMAND kicad_show ${block_library_fixture})
        set_tests_properties(kicad_show_design_block_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"Alpha\" = \"listed after Author\"")
        add_test(NAME kicad_show_design_block_normalized COMMAND kicad_show --normalized
                 ${block_library_fixture}/Divider.kicad_block)
        set_tests_properties(kicad_show_design_block_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "==> Divider.kicad_block/Divider.json <==")
        add_test(NAME kicad_rw_tool_design_block_library COMMAND kicad_rw_tool validate ${block_library_fixture}
                 ${block_library_fixture}/Header_Pins.kicad_block)
        set_tests_properties(kicad_rw_tool_design_block_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "OK \\(2 design block\\(s\\)\\)")
        add_test(NAME kicad_show_wrong_type COMMAND kicad_show ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/full.kicad_prl)
        set_tests_properties(kicad_show_wrong_type PROPERTIES WILL_FAIL TRUE)
    endif()
endif()
