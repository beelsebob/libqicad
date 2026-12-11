# The tests are built optimised for size, with fast floating point.
function(kicad_rw_set_test_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /O1 /fp:fast)
    else()
        target_compile_options(${target} PRIVATE -Os -ffast-math)
    endif()
endfunction()

# These check that infinities and NaNs are refused, or found where they
# could be, which fast math would assume never happen.
if(NOT MSVC)
    set_source_files_properties(TestBoard.cpp TestGeometry.cpp TestSpatialIndex.cpp TestValidation.cpp PROPERTIES COMPILE_OPTIONS -fno-finite-math-only)
endif()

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
    TestSymbolLibraries.cpp
    TestLibraryManager.cpp
    TestCustomRules.cpp
    TestWorksheet.cpp
    TestWorksheetDrawing.cpp
    TestDrawing.cpp
    TestDrawingRaster.cpp
    TestStyledStrokes.cpp
    TestSchematicDrawing.cpp
    TestSchematicConnectivity.cpp
    TestNetlist.cpp
    TestSpiceNetlist.cpp
    TestElectricalRules.cpp
    TestSchematicText.cpp
    TestJobset.cpp
    TestDatabaseLibrary.cpp
    TestDesignBlock.cpp
    TestLayout.cpp
    TestAngle.cpp
    TestVector.cpp
    TestStylesheet.cpp
    TestBoardPdf.cpp
    TestBoardPng.cpp
    TestBoardPostScript.cpp
    TestBoardSvg.cpp
    TestFabrication.cpp
    TestStep.cpp
    TestGltf.cpp
    TestSolderReflow.cpp
    TestMatrix.cpp
    TestTransform.cpp
    TestGeometry.cpp
    TestCurves.cpp
    TestFont.cpp
    TestEnvironment.cpp
    TestLogger.cpp
    TestBounds.cpp
    TestRevert.cpp
    TestBoardEditing.cpp
    TestCopper.cpp
    TestClearances.cpp
    TestDesignRuleConnectivity.cpp
    TestDesignRuleEdges.cpp
    TestDesignRuleFootprints.cpp
    TestDesignRuleHoles.cpp
    TestDesignRuleItems.cpp
    TestDesignRuleLengths.cpp
    TestDesignRuleMask.cpp
    TestDesignRuleReport.cpp
    TestDesignRules.cpp
    TestJobs.cpp
    TestTextJob.cpp
    TestSpatialIndex.cpp
    TestQrCode.cpp
    TestDataMatrix.cpp
    TestZoneFillJob.cpp
    TestZoneFilling.cpp)

# A font test draws on several threads at once.
find_package(Threads REQUIRED)
target_link_libraries(kicad_rw_tests PRIVATE kicad_rw::kicad_rw PkgConfig::libgit2 LibArchive::LibArchive Threads::Threads)
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(kicad_rw_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(kicad_rw_tests PRIVATE
    KICAD_RW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
    $<$<BOOL:${KICAD_RW_WITH_JPEG}>:KICAD_RW_TEST_JPEG=1>
    $<$<BOOL:${KICAD_RW_WITH_FONTS}>:KICAD_RW_TEST_FONTS=1>)
kicad_rw_set_warnings(kicad_rw_tests)
kicad_rw_set_test_options(kicad_rw_tests)

add_test(NAME kicad_rw_tests COMMAND kicad_rw_tests)

# Timed apart from the unit tests, whose run time they would swamp; skip them
# with `ctest -LE performance`.
add_executable(kicad_rw_performance
    TestMain.cpp
    TestBRepPerformance.cpp
    TestCopperPerformance.cpp
    TestClearancePerformance.cpp
    TestDesignRulesPerformance.cpp
    TestSpatialIndexPerformance.cpp
    TestZoneFillPerformance.cpp
    TestDrawingPerformance.cpp)

target_link_libraries(kicad_rw_performance PRIVATE kicad_rw::kicad_rw)
target_include_directories(kicad_rw_performance PRIVATE ${PROJECT_SOURCE_DIR}/src)
# The time limits are for an optimised library, and relaxed for one built
# without optimisation (by a build type other than these).
target_compile_definitions(kicad_rw_performance PRIVATE
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:KICAD_RW_OPTIMISED_LIBRARY=1>)
kicad_rw_set_warnings(kicad_rw_performance)
kicad_rw_set_test_options(kicad_rw_performance)

add_test(NAME kicad_rw_performance COMMAND kicad_rw_performance)
set_tests_properties(kicad_rw_performance PROPERTIES LABELS performance)

# Meshes every STEP file of an installed KiCad 3D model library as the glTF
# export does, reporting how many close up and how long it takes; skipped
# where there is none (select with `ctest -L kicadmodels`, skip with -LE).
add_executable(kicad_rw_model_coverage ModelCoverage.cpp)
target_link_libraries(kicad_rw_model_coverage PRIVATE kicad_rw::kicad_rw)
target_include_directories(kicad_rw_model_coverage PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(kicad_rw_model_coverage PRIVATE KICAD_RW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data")
kicad_rw_set_warnings(kicad_rw_model_coverage)
add_test(NAME kicad_rw_model_coverage COMMAND kicad_rw_model_coverage)
set_tests_properties(kicad_rw_model_coverage PROPERTIES LABELS kicadmodels SKIP_RETURN_CODE 77 TIMEOUT 1800)
# A prototype's demonstration (docs/SolderReflow.md): reflowed solder on a lone
# pad, a chip resistor and a pin, checked and written as a glTF scene; run by
# hand, not by ctest.
add_executable(kicad_rw_solder_reflow SolderReflowDemo.cpp)
target_link_libraries(kicad_rw_solder_reflow PRIVATE kicad_rw::kicad_rw)
target_include_directories(kicad_rw_solder_reflow PRIVATE ${PROJECT_SOURCE_DIR}/src)
kicad_rw_set_warnings(kicad_rw_solder_reflow)
# Reading back what drawn PDFs say, as a viewer finds it, and comparing a
# viewer's paint of them with the library's own, with PDFium where its
# submodules are checked out (ThirdParty/PdfiumBuild).  The library itself does
# not use it.
add_subdirectory(${PROJECT_SOURCE_DIR}/ThirdParty/PdfiumBuild ${CMAKE_CURRENT_BINARY_DIR}/pdfium)
if(TARGET kicad_rw_pdfium)
    target_sources(kicad_rw_tests PRIVATE PdfReading.cpp)
    target_link_libraries(kicad_rw_tests PRIVATE kicad_rw_pdfium)
    target_compile_definitions(kicad_rw_tests PRIVATE KICAD_RW_WITH_PDFIUM=1)
endif()
