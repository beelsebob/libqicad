# The tests are built optimised for size, but not in a debug build, which is
# for stepping through them.  They must not be built with other floating point
# rules than the library's (-ffast-math, /fp:fast): the linker keeps one copy of
# each inline function both use, and may keep the tests', so that the library
# tested would calculate by those rules too.
function(qicad_set_test_options target)
    if(MSVC)
        # But for speed here: the linker mostly keeps the tests' copies of the
        # geometry's templates, which /O1 makes much slower.
    else()
        target_compile_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:-Os>")
    endif()
endfunction()

add_executable(qicad_tests
    TestMain.cpp
    TestProject.cpp
    TestLocalState.cpp
    TestValidation.cpp
    TestFiles.cpp
    TestFlatSet.cpp
    TestSExpression.cpp
    TestBoard.cpp
    TestFootprint.cpp
    TestFootprintLibrary.cpp
    TestFootprintChecker.cpp
    TestLibraryTable.cpp
    TestSchematic.cpp
    TestSymbolLibrary.cpp
    TestSymbolChecker.cpp
    TestSymbolLibraryDirectory.cpp
    TestSymbolLibraries.cpp
    TestLibraryManager.cpp
    TestSymbolFilter.cpp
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
    TestTextFilter.cpp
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
    TestShared.cpp
    TestSolderReflow.cpp
    TestMatrix.cpp
    TestTransform.cpp
    TestGeometry.cpp
    TestCurves.cpp
    TestFont.cpp
    TestEnvironment.cpp
    TestAutosave.cpp
    TestProjectContext.cpp
    TestLogger.cpp
    TestBounds.cpp
    TestRevert.cpp
    TestBoardEditing.cpp
    TestCopper.cpp
    TestLayerShapes.cpp
    TestBoardLayers.cpp
    TestPlacedItems.cpp
    TestComponentProperties.cpp
    TestClearances.cpp
    TestDesignRuleConnectivity.cpp
    TestDesignRuleEdges.cpp
    TestDesignRuleFootprints.cpp
    TestDesignRuleHoles.cpp
    TestDesignRuleItems.cpp
    TestDesignRuleLengths.cpp
    TestDesignRuleMask.cpp
    TestDesignRuleReport.cpp
    TestDesignRulesJob.cpp
    TestDesignRules.cpp
    TestJobs.cpp
    TestJobTokens.cpp
    TestJobContinuations.cpp
    TestTextJob.cpp
    TestSpatialIndex.cpp
    TestQrCode.cpp
    TestDataMatrix.cpp
    TestZoneFillJob.cpp
    TestTraces.cpp
    TestTrackRouting.cpp
    TestBusRouter.cpp
    TestViaRoom.cpp
    TestViaArrays.cpp
    TestZoneCurves.cpp
    TestZoneFilling.cpp)

# Some tests work on several threads at once.
find_package(Threads REQUIRED)
target_link_libraries(qicad_tests PRIVATE qicad::qicad PkgConfig::libgit2 LibArchive::LibArchive ${QICAD_SQLITE_TARGET} Threads::Threads)
# The tests of continuations run the event loop themselves.
if(QICAD_EVENT_LOOP STREQUAL "COCOA")
    target_link_libraries(qicad_tests PRIVATE "-framework CoreFoundation")
elseif(QICAD_EVENT_LOOP STREQUAL "GLIB")
    target_link_libraries(qicad_tests PRIVATE PkgConfig::glib)
elseif(QICAD_EVENT_LOOP STREQUAL "WIN32")
    target_link_libraries(qicad_tests PRIVATE user32)
endif()
# The S-expression layer is internal; its unit tests reach it directly.
target_include_directories(qicad_tests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/Tools)
target_compile_definitions(qicad_tests PRIVATE
    QICAD_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
    QICAD_ASSEMBLY_PROFILES_SOURCE_DIR="${PROJECT_SOURCE_DIR}/Data/AssemblyProfiles"
    $<$<BOOL:${QICAD_WITH_JPEG}>:QICAD_TEST_JPEG=1>
    $<$<BOOL:${QICAD_WITH_FONTS}>:QICAD_TEST_FONTS=1>)
qicad_set_warnings(qicad_tests)
qicad_set_manifest(qicad_tests)
qicad_set_test_options(qicad_tests)

# How long unit test cases may take, in seconds: on average, and any one of
# them.  TestMain.cpp fails the run when they take longer.  The limits are for
# an optimised library, so other builds are not held to them.
target_compile_definitions(qicad_tests PRIVATE
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:QICAD_TEST_AVERAGE_SECONDS=0.2>
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:QICAD_TEST_LONGEST_SECONDS=0.5>)

add_test(NAME qicad_tests COMMAND qicad_tests)
# Run alone even under `ctest -j`: other tests beside it take its cases over
# their limits.
set_tests_properties(qicad_tests PROPERTIES RUN_SERIAL TRUE)

# The performance tests, a program and a test for each area of the code, which
# plain `ctest` leaves out: they take minutes, and nothing may run beside them.
# Run them when a change may affect speed, all or one area's:
#
#   ctest --preset performance
#   ctest --preset performance -R performance_zoneFill
#
# CTest runs a test that names configurations only when given one of them with
# -C; a multi-configuration generator needs -C for its own, so there they are
# left out with `ctest -LE performance`.
set(qicad_performance_configurations CONFIGURATIONS Performance)
get_property(qicad_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(qicad_multi_config)
    set(qicad_performance_configurations)
endif()
add_custom_target(qicad_performance)
function(qicad_add_performance_test area source)
    set(target qicad_performance_${area})
    add_executable(${target} TestMain.cpp ${source})
    target_link_libraries(${target} PRIVATE qicad::qicad)
    target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src)
    # The time limits are for an optimised library, and relaxed for one built
    # without optimisation (by a build type other than these).
    target_compile_definitions(${target} PRIVATE
        $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:QICAD_OPTIMISED_LIBRARY=1>)
    qicad_set_warnings(${target})
    qicad_set_manifest(${target})
    qicad_set_test_options(${target})
    add_dependencies(qicad_performance ${target})
    add_test(NAME performance_${area} COMMAND ${target} ${qicad_performance_configurations})
    # Run alone even under `ctest -j`: other tests beside it skew its timings.
    set_tests_properties(performance_${area} PROPERTIES LABELS performance RUN_SERIAL TRUE)
endfunction()
qicad_add_performance_test(brep TestBRepPerformance.cpp)
qicad_add_performance_test(clearances TestClearancePerformance.cpp)
qicad_add_performance_test(copper TestCopperPerformance.cpp)
qicad_add_performance_test(designRules TestDesignRulesPerformance.cpp)
qicad_add_performance_test(drawing TestDrawingPerformance.cpp)
qicad_add_performance_test(spatialIndex TestSpatialIndexPerformance.cpp)
qicad_add_performance_test(zoneFill TestZoneFillPerformance.cpp)

# Meshes every STEP file of an installed KiCad 3D model library as the glTF
# export does, reporting how many close up and how long it takes; skipped
# where there is none (select with `ctest -L kicadmodels`, skip with -LE).
add_executable(qicad_model_coverage ModelCoverage.cpp)
target_link_libraries(qicad_model_coverage PRIVATE qicad::qicad)
target_include_directories(qicad_model_coverage PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(qicad_model_coverage PRIVATE QICAD_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data")
qicad_set_warnings(qicad_model_coverage)
qicad_set_manifest(qicad_model_coverage)
add_test(NAME qicad_model_coverage COMMAND qicad_model_coverage)
set_tests_properties(qicad_model_coverage PROPERTIES LABELS kicadmodels SKIP_RETURN_CODE 77 TIMEOUT 1800)
# A prototype's demonstration (docs/SolderReflow.md): reflowed solder on a lone
# pad, a chip resistor and a pin, checked and written as a glTF scene; run by
# hand, not by ctest.
add_executable(qicad_solder_reflow SolderReflowDemo.cpp)
target_link_libraries(qicad_solder_reflow PRIVATE qicad::qicad)
target_include_directories(qicad_solder_reflow PRIVATE ${PROJECT_SOURCE_DIR}/src)
qicad_set_warnings(qicad_solder_reflow)
qicad_set_manifest(qicad_solder_reflow)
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
