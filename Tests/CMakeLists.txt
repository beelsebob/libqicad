# The tests are built optimised for size, with fast floating point.
function(qicad_set_test_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /O1 /fp:fast)
    else()
        target_compile_options(${target} PRIVATE -Os -ffast-math)
    endif()
endfunction()

# These check that infinities and NaNs are refused, or found where they
# could be, which fast math would assume never happen.
if(NOT MSVC)
    set_source_files_properties(TestBoard.cpp TestGeometry.cpp TestGltf.cpp TestSpatialIndex.cpp TestValidation.cpp PROPERTIES COMPILE_OPTIONS -fno-finite-math-only)
endif()

add_executable(qicad_tests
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
    TestSchematicAnnotation.cpp
    TestSchematicPageNumbers.cpp
    TestSymbolModification.cpp
    TestModification.cpp
    TestFootprintModification.cpp
    TestItemModification.cpp
    TestSynchronization.cpp
    TestSettings.cpp
    TestSettingsMenu.cpp
    TestFootprintAssigner.cpp
    ${PROJECT_SOURCE_DIR}/Tools/SettingsMenu.cpp
    ${PROJECT_SOURCE_DIR}/Tools/Terminal.cpp
    ${PROJECT_SOURCE_DIR}/Tools/FootprintAssigner.cpp
    TestDowngrade.cpp
    TestSchematicUpgrade.cpp
    TestSettingsConversion.cpp
    TestTopLevelSheets.cpp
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
    TestAssembly.cpp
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
target_link_libraries(qicad_tests PRIVATE qicad::qicad PkgConfig::libgit2 LibArchive::LibArchive Threads::Threads)
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(qicad_tests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/Tools)
target_compile_definitions(qicad_tests PRIVATE
    QICAD_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
    QICAD_ASSEMBLY_PROFILES_SOURCE_DIR="${PROJECT_SOURCE_DIR}/Data/AssemblyProfiles"
    $<$<BOOL:${QICAD_WITH_JPEG}>:QICAD_TEST_JPEG=1>
    $<$<BOOL:${QICAD_WITH_FONTS}>:QICAD_TEST_FONTS=1>)
qicad_set_warnings(qicad_tests)
qicad_set_test_options(qicad_tests)

add_test(NAME qicad_tests COMMAND qicad_tests)

# Timed apart from the unit tests, whose run time they would swamp; skip them
# with `ctest -LE performance`.
add_executable(qicad_performance
    TestMain.cpp
    TestBRepPerformance.cpp
    TestCopperPerformance.cpp
    TestClearancePerformance.cpp
    TestDesignRulesPerformance.cpp
    TestSpatialIndexPerformance.cpp
    TestZoneFillPerformance.cpp
    TestDrawingPerformance.cpp)

target_link_libraries(qicad_performance PRIVATE qicad::qicad)
target_include_directories(qicad_performance PRIVATE ${PROJECT_SOURCE_DIR}/src)
# The time limits are for an optimised library, and relaxed for one built
# without optimisation (by a build type other than these).
target_compile_definitions(qicad_performance PRIVATE
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:QICAD_OPTIMISED_LIBRARY=1>)
qicad_set_warnings(qicad_performance)
qicad_set_test_options(qicad_performance)

add_test(NAME qicad_performance COMMAND qicad_performance)
# Run alone even under `ctest -j`: other tests beside it skew its timings.
set_tests_properties(qicad_performance PROPERTIES LABELS performance RUN_SERIAL TRUE)

# Meshes every STEP file of an installed KiCad 3D model library as the glTF
# export does, reporting how many close up and how long it takes; skipped
# where there is none (select with `ctest -L kicadmodels`, skip with -LE).
add_executable(qicad_model_coverage ModelCoverage.cpp)
target_link_libraries(qicad_model_coverage PRIVATE qicad::qicad)
target_include_directories(qicad_model_coverage PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(qicad_model_coverage PRIVATE QICAD_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data")
qicad_set_warnings(qicad_model_coverage)
add_test(NAME qicad_model_coverage COMMAND qicad_model_coverage)
set_tests_properties(qicad_model_coverage PROPERTIES LABELS kicadmodels SKIP_RETURN_CODE 77 TIMEOUT 1800)
# A prototype's demonstration (docs/SolderReflow.md): reflowed solder on a lone
# pad, a chip resistor and a pin, checked and written as a glTF scene; run by
# hand, not by ctest.
add_executable(qicad_solder_reflow SolderReflowDemo.cpp)
target_link_libraries(qicad_solder_reflow PRIVATE qicad::qicad)
target_include_directories(qicad_solder_reflow PRIVATE ${PROJECT_SOURCE_DIR}/src)
qicad_set_warnings(qicad_solder_reflow)
# Reading back what drawn PDFs say, as a viewer finds it, and comparing a
# viewer's paint of them with the library's own, with PDFium where its
# submodules are checked out (ThirdParty/PdfiumBuild).  The library itself does
# not use it.
add_subdirectory(${PROJECT_SOURCE_DIR}/ThirdParty/PdfiumBuild ${CMAKE_CURRENT_BINARY_DIR}/pdfium)
if(TARGET qicad_pdfium)
    target_sources(qicad_tests PRIVATE PdfReading.cpp)
    target_link_libraries(qicad_tests PRIVATE qicad_pdfium)
    target_compile_definitions(qicad_tests PRIVATE QICAD_WITH_PDFIUM=1)
endif()
