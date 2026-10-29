add_executable(kicad_rw_tests
    TestMain.cpp
    TestProject.cpp
    TestLocalState.cpp
    TestValidation.cpp
    TestFiles.cpp
    TestSExpression.cpp
    TestBoard.cpp
    TestFootprint.cpp
    TestFootprintLibrary.cpp
    TestLibraryTable.cpp
    TestSchematic.cpp
    TestSymbolLibrary.cpp
    TestSymbolLibraryDirectory.cpp
    TestCustomRules.cpp
    TestWorksheet.cpp
    TestJobset.cpp
    TestDatabaseLibrary.cpp
    TestDesignBlock.cpp
    TestLayout.cpp
    TestAngle.cpp
    TestVector.cpp
    TestMatrix.cpp
    TestTransform.cpp
    TestGeometry.cpp
    TestCurves.cpp
    TestFont.cpp
    TestEnvironment.cpp
    TestBounds.cpp
    TestRevert.cpp
    TestBoardEditing.cpp
    TestZoneFilling.cpp)

target_link_libraries(kicad_rw_tests PRIVATE kicad_rw::kicad_rw)
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(kicad_rw_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(kicad_rw_tests PRIVATE
    KICAD_RW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
    $<$<BOOL:${KICAD_RW_WITH_JPEG}>:KICAD_RW_TEST_JPEG=1>
    $<$<BOOL:${KICAD_RW_WITH_FONTS}>:KICAD_RW_TEST_FONTS=1>)
kicad_rw_set_warnings(kicad_rw_tests)

add_test(NAME kicad_rw_tests COMMAND kicad_rw_tests)
