add_executable(kicad_rw_tests
    test_main.cpp
    test_project.cpp
    test_local_state.cpp
    test_validation.cpp
    test_files.cpp
    test_sexpr.cpp
    test_board.cpp
    test_footprint.cpp
    test_footprint_library.cpp
    test_library_table.cpp
    test_schematic.cpp
    test_symbol_library.cpp
    test_symbol_library_directory.cpp
    test_custom_rules.cpp
    test_worksheet.cpp
    test_jobset.cpp
    test_database_library.cpp
    test_design_block.cpp
    test_layout.cpp)

target_link_libraries(kicad_rw_tests PRIVATE kicad_rw::kicad_rw)
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(kicad_rw_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(kicad_rw_tests PRIVATE
    KICAD_RW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    $<$<BOOL:${KICAD_RW_WITH_JPEG}>:KICAD_RW_TEST_JPEG=1>)
kicad_rw_set_warnings(kicad_rw_tests)

add_test(NAME kicad_rw_tests COMMAND kicad_rw_tests)
