add_executable(kicad_rw_tests
    testMain.cpp
    testProject.cpp
    testLocalState.cpp
    testValidation.cpp
    testFiles.cpp
    testSexpr.cpp
    testBoard.cpp
    testFootprint.cpp
    testFootprintLibrary.cpp
    testLibraryTable.cpp
    testSchematic.cpp
    testSymbolLibrary.cpp
    testSymbolLibraryDirectory.cpp
    testCustomRules.cpp
    testWorksheet.cpp
    testJobset.cpp
    testDatabaseLibrary.cpp
    testDesignBlock.cpp
    testLayout.cpp)

target_link_libraries(kicad_rw_tests PRIVATE kicad_rw::kicad_rw)
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(kicad_rw_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(kicad_rw_tests PRIVATE
    KICAD_RW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    $<$<BOOL:${KICAD_RW_WITH_JPEG}>:KICAD_RW_TEST_JPEG=1>)
kicad_rw_set_warnings(kicad_rw_tests)

add_test(NAME kicad_rw_tests COMMAND kicad_rw_tests)
