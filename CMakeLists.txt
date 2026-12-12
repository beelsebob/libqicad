cmake_minimum_required(VERSION 3.25)

project(qicad
    VERSION 0.1.0
    DESCRIPTION "Clean-room C++23 library for reading and writing KiCad project files"
    LANGUAGES CXX)

# --- build parallelism --------------------------------------------------------

# Each translation unit can take ~2 GB to compile, so on machines with many
# cores but little memory "-j<cores>" runs out of memory. With Ninja, cap the
# number of concurrent compiles and links by both cores and physical memory,
# whatever -j value is passed.
set(QICAD_MEMORY_PER_JOB_MB 2048 CACHE STRING
    "Memory to budget for each concurrent compile or link job (Ninja only)")
if(PROJECT_IS_TOP_LEVEL AND CMAKE_GENERATOR MATCHES "Ninja" AND NOT DEFINED CMAKE_JOB_POOL_COMPILE)
    cmake_host_system_information(RESULT qicad_cores QUERY NUMBER_OF_LOGICAL_CORES)
    cmake_host_system_information(RESULT qicad_memory_mb QUERY TOTAL_PHYSICAL_MEMORY)
    math(EXPR qicad_jobs "${qicad_memory_mb} / ${QICAD_MEMORY_PER_JOB_MB}")
    if(qicad_jobs GREATER qicad_cores)
        set(qicad_jobs ${qicad_cores})
    endif()
    if(qicad_jobs LESS 1)
        set(qicad_jobs 1)
    endif()
    message(STATUS "qicad: at most ${qicad_jobs} concurrent compile/link jobs "
        "(${qicad_cores} cores, ${qicad_memory_mb} MB memory)")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS qicad_jobs=${qicad_jobs})
    set(CMAKE_JOB_POOL_COMPILE qicad_jobs)
    set(CMAKE_JOB_POOL_LINK qicad_jobs)
endif()

option(QICAD_BUILD_TESTS "Build the qicad unit tests" ${PROJECT_IS_TOP_LEVEL})
option(QICAD_BUILD_TOOLS "Build the qicad command-line tool" ${PROJECT_IS_TOP_LEVEL})
option(QICAD_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(QICAD_FETCH_JSON "Download nlohmann_json if it is not installed" ON)
option(QICAD_WITH_JPEG "Read JPEG image resolution with libjpeg (schematic image-scale upgrades)" ON)
option(QICAD_WITH_FONTS "Measure outline-font text with FreeType, HarfBuzz and Fontconfig" ON)

# --- dependencies -------------------------------------------------------------

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
    if(NOT QICAD_FETCH_JSON)
        message(FATAL_ERROR "nlohmann_json >= 3.11 not found and QICAD_FETCH_JSON is OFF")
    endif()
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    set(JSON_Install ON CACHE INTERNAL "")
    FetchContent_MakeAvailable(nlohmann_json)
endif()

# Zone filling runs on a worker thread.
find_package(Threads REQUIRED)

# Image resolution for upgrading old schematic image scales.
find_package(PNG REQUIRED)
# Compressed STEP (stpz).
find_package(ZLIB REQUIRED)
if(QICAD_WITH_JPEG)
    find_package(JPEG REQUIRED)
endif()

# Finding outline fonts and measuring text in them.
if(QICAD_WITH_FONTS)
    find_package(Freetype REQUIRED)
    find_package(Fontconfig REQUIRED)
    find_package(harfbuzz CONFIG QUIET)
    if(TARGET harfbuzz::harfbuzz)
        set(QICAD_HARFBUZZ_TARGET harfbuzz::harfbuzz)
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(harfbuzz REQUIRED IMPORTED_TARGET harfbuzz)
        set(QICAD_HARFBUZZ_TARGET PkgConfig::harfbuzz)
    endif()
endif()

# Unicode case mapping in rendered-text arithmetic.  Homebrew keeps its ICU
# out of the default search paths.
if(APPLE AND NOT ICU_ROOT AND NOT DEFINED ENV{ICU_ROOT})
    foreach(prefix /opt/homebrew/opt/icu4c /usr/local/opt/icu4c)
        if(EXISTS ${prefix}/include/unicode/ustring.h)
            set(ICU_ROOT ${prefix})
            break()
        endif()
    endforeach()
endif()
find_package(ICU REQUIRED COMPONENTS uc)

# Repository information for rendered-text version-control functions.
find_package(PkgConfig REQUIRED)
pkg_check_modules(libgit2 REQUIRED IMPORTED_TARGET libgit2>=1.5)

# Installing libraries (LibraryManager::install): downloads, and unpacking
# archives.  Homebrew keeps its libarchive out of the default search paths
# (macOS's own has no headers).
find_package(CURL REQUIRED)
if(APPLE AND NOT LibArchive_ROOT AND NOT DEFINED ENV{LibArchive_ROOT})
    foreach(prefix /opt/homebrew/opt/libarchive /usr/local/opt/libarchive)
        if(EXISTS ${prefix}/include/archive.h)
            set(LibArchive_ROOT ${prefix})
            break()
        endif()
    endforeach()
endif()
find_package(LibArchive 3.3 REQUIRED)

# --- library ------------------------------------------------------------------

add_library(qicad
    src/BoardClearanceStretches.cpp
    src/BoardClearances.cpp
    src/BoardConnectivityRules.cpp
    src/BoardCopper.cpp
    src/BoardCourtyardRules.cpp
    src/BoardDesignRules.cpp
    src/BoardEdgeRules.cpp
    src/BoardSliverRules.cpp
    src/BoardHoleRules.cpp
    src/BoardItemRules.cpp
    src/BoardPadRules.cpp
    src/BoardPhysicalRules.cpp
    src/BoardDrawing.cpp
    src/BoardDrill.cpp
    src/BoardGerber.cpp
    src/BoardStep.cpp
    src/BoardStepModels.cpp
    src/Excellon.cpp
    src/Gerber.cpp
    src/Drawing.cpp
    src/DrawingRaster.cpp
    src/SchematicConnectivity.cpp
    src/SchematicElectricalRules.cpp
    src/SchematicDrawing.cpp
    src/SchematicPainter.cpp
    src/SchematicPdf.cpp
    src/BoardEditing.cpp
    src/BoardJobs.cpp
    src/BoardLengthRules.cpp
    src/BoardMaskRules.cpp
    src/BoardPdf.cpp
    src/BoardPng.cpp
    src/BoardPostScript.cpp
    src/BoardQueries.cpp
    src/BoardReader.cpp
    src/BoardSilkscreenRules.cpp
    src/BoardSpatialIndex.cpp
    src/BoardStandaloneRules.cpp
    src/BoardSvg.cpp
    src/BoardText.cpp
    src/BoardWriter.cpp
    src/Bounds.cpp
    src/Calculator.cpp
    src/Repository.cpp
    src/ComponentClasses.cpp
    src/CustomRulesDiagnostics.cpp
    src/CustomRulesReader.cpp
    src/CustomRulesWriter.cpp
    src/DatabaseLibrary.cpp
    src/DataMatrix.cpp
    src/DesignBlock.cpp
    src/DRCExpression.cpp
    src/DesignRuleReport.cpp
    src/DesignRules.cpp
    src/ElectricalRules.cpp
    src/DesignRuleRepeats.cpp
    src/Environment.cpp
    src/TextVariables.cpp
    src/Font.cpp
    src/Stylesheet.cpp
    src/StylesheetIO.cpp
    src/SvgGlyphs.cpp
    src/FootprintLibraries.cpp
    src/FootprintLibrary.cpp
    src/FootprintTextVariables.cpp
    src/FootprintPadIterator.cpp
    src/LibraryTable.cpp
    src/LibraryInstall.cpp
    src/LibraryManager.cpp
    src/LibraryPaths.cpp
    src/SymbolLibraries.cpp
    src/SymbolParity.cpp
    src/Detail/Colours.cpp
    src/Detail/EmbeddedData.cpp
    src/Detail/Files.cpp
    src/Detail/ImageMean.cpp
    src/Detail/ImageResolution.cpp
    src/Detail/Layout.cpp
    src/Detail/Logger.cpp
    src/Detail/Reader.cpp
    src/Detail/Gltf.cpp
    src/Detail/Icosphere.cpp
    src/Detail/ModelMaterials.cpp
    src/Detail/SurfaceTextures.cpp
    src/Detail/Step.cpp
    src/Detail/StepCuts.cpp
    src/Detail/StepFusion.cpp
    src/Detail/Triangulation.cpp
    src/Detail/StepSource.cpp
    src/Detail/StepGeometry.cpp
    src/Detail/StepEvaluation.cpp
    src/Detail/StepMeshing.cpp
    src/Detail/SolderJoints.cpp
    src/Detail/SolderReflow.cpp
    src/Detail/ThreadPool.cpp
    src/Detail/Unicode.cpp
    src/Detail/Writer.cpp
    src/IO.cpp
    src/Jobset.cpp
    src/LocalStateReader.cpp
    src/LocalStateWriter.cpp
    src/ProjectReader.cpp
    src/ProjectWriter.cpp
    src/QrCode.cpp
    src/SchematicEditing.cpp
    src/SchematicHierarchy.cpp
    src/SchematicJobs.cpp
    src/SchematicNetlist.cpp
    src/NetlistWriters.cpp
    src/SpiceModels.cpp
    src/SpiceNetlist.cpp
    src/SchematicQueries.cpp
    src/SchematicReader.cpp
    src/SchematicText.cpp
    src/SchematicWriter.cpp
    src/SExpression.cpp
    src/Unrecognized.cpp
    src/SymbolLibraryDirectory.cpp
    src/UUID.cpp
    src/Worksheet.cpp
    src/WorksheetDrawing.cpp
    src/ZoneFilling.cpp
    src/ZoneIterator.cpp)

# The default board font, compiled into the library.
if(QICAD_WITH_FONTS)
    set(QICAD_DEFAULT_FONT ${CMAKE_CURRENT_SOURCE_DIR}/src/Fonts/Inductance.otf)
    set(QICAD_DEFAULT_FONT_SOURCE ${CMAKE_CURRENT_BINARY_DIR}/DefaultFont.cpp)
    add_custom_command(OUTPUT ${QICAD_DEFAULT_FONT_SOURCE}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${QICAD_DEFAULT_FONT} -DOUTPUT=${QICAD_DEFAULT_FONT_SOURCE} -DSYMBOL=defaultFont
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
        DEPENDS ${QICAD_DEFAULT_FONT} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
        VERBATIM)
    target_sources(qicad PRIVATE ${QICAD_DEFAULT_FONT_SOURCE})
endif()
add_library(qicad::qicad ALIAS qicad)

target_compile_features(qicad PUBLIC cxx_std_23)
set_target_properties(qicad PROPERTIES
    CXX_EXTENSIONS OFF
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})

target_include_directories(qicad
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(qicad PUBLIC nlohmann_json::nlohmann_json PRIVATE PNG::PNG ZLIB::ZLIB ICU::uc PkgConfig::libgit2 CURL::libcurl LibArchive::LibArchive Threads::Threads)
if(APPLE)
    # The application's bundle identifier (LibraryManager::processIdentifier).
    target_link_libraries(qicad PRIVATE "-framework CoreFoundation")
endif()
target_compile_definitions(qicad PRIVATE QICAD_VERSION="${PROJECT_VERSION}")
if(QICAD_WITH_JPEG)
    target_link_libraries(qicad PRIVATE JPEG::JPEG)
    target_compile_definitions(qicad PRIVATE QICAD_WITH_JPEG=1)
endif()
if(QICAD_WITH_FONTS)
    target_link_libraries(qicad PRIVATE Freetype::Freetype Fontconfig::Fontconfig ${QICAD_HARFBUZZ_TARGET})
    target_compile_definitions(qicad PRIVATE QICAD_WITH_FONTS=1)
endif()

function(qicad_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
        if(QICAD_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                 -Wsign-conversion -Wnon-virtual-dtor)
        if(QICAD_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

qicad_set_warnings(qicad)

# --- install ------------------------------------------------------------------

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS qicad EXPORT qicadTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/QiCad DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE ACKNOWLEDGEMENTS DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(EXPORT qicadTargets
    NAMESPACE qicad::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad)

configure_package_config_file(cmake/qicadConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/qicadConfigVersion.cmake
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad)

# --- tool and tests -----------------------------------------------------------

if(QICAD_BUILD_TOOLS)
    # The command-line tool, qicad (its target named apart from the library's).
    add_executable(qicad_tool Tools/QiCadTool.cpp)
    set_target_properties(qicad_tool PROPERTIES OUTPUT_NAME qicad)
    target_link_libraries(qicad_tool PRIVATE qicad::qicad)
    qicad_set_warnings(qicad_tool)

    add_executable(kicad_show Tools/KiCadShow.cpp)
    target_link_libraries(kicad_show PRIVATE qicad::qicad)
    qicad_set_warnings(kicad_show)

    # The logger is internal; the tools reach it directly.
    target_include_directories(qicad_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_include_directories(kicad_show PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    install(TARGETS kicad_show qicad_tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(QICAD_BUILD_TESTS)
    enable_testing()
    add_subdirectory(Tests)
    if(QICAD_BUILD_TOOLS)
        set(fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_pro)
        add_test(NAME kicad_show_text COMMAND kicad_show ${fixture})
        set_tests_properties(kicad_show_text PROPERTIES PASS_REGULAR_EXPRESSION "Net class \"Default\"")
        add_test(NAME kicad_show_json COMMAND kicad_show --json ${fixture})
        set_tests_properties(kicad_show_json PROPERTIES PASS_REGULAR_EXPRESSION "\"net_settings\"")
        set(board_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_pcb)
        add_test(NAME kicad_show_board COMMAND kicad_show ${board_fixture})
        set_tests_properties(kicad_show_board PROPERTIES PASS_REGULAR_EXPRESSION "Pad \"2\" \\(thru_hole circle\\)")
        add_test(NAME kicad_show_board_normalized COMMAND kicad_show --normalized ${board_fixture})
        set_tests_properties(kicad_show_board_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(kicad_pcb")
        add_test(NAME qicad_tool_board COMMAND qicad_tool validate ${board_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_pcb)
        # `upgrade` writes each file back in place at the latest version of its
        # format: the legacy board (20221018) is converted and its version
        # stamped with the current one, 20260206 (board::versions::current).
        add_test(NAME qicad_tool_upgrade_copy COMMAND ${CMAKE_COMMAND} -E copy_if_different
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_pcb ${CMAKE_CURRENT_BINARY_DIR}/upgrade.kicad_pcb)
        set_tests_properties(qicad_tool_upgrade_copy PROPERTIES FIXTURES_SETUP qicad_upgrade)
        add_test(NAME qicad_tool_upgrade COMMAND qicad_tool upgrade ${CMAKE_CURRENT_BINARY_DIR}/upgrade.kicad_pcb)
        set_tests_properties(qicad_tool_upgrade PROPERTIES FIXTURES_REQUIRED qicad_upgrade FIXTURES_SETUP qicad_upgrade_done
                             PASS_REGULAR_EXPRESSION "upgrade\\.kicad_pcb: upgraded")
        add_test(NAME qicad_tool_upgrade_shown COMMAND kicad_show ${CMAKE_CURRENT_BINARY_DIR}/upgrade.kicad_pcb)
        set_tests_properties(qicad_tool_upgrade_shown PROPERTIES FIXTURES_REQUIRED "qicad_upgrade;qicad_upgrade_done"
                             PASS_REGULAR_EXPRESSION "format version: 20260206" FAIL_REGULAR_EXPRESSION "20221018")
        add_test(NAME qicad_tool_export_pdf COMMAND qicad_tool exportPdf ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/copper.pdf)
        add_test(NAME qicad_tool_export_gerbers COMMAND qicad_tool exportGerbers --layers "*.Cu,Edge.Cuts" ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/gerbers)
        set_tests_properties(qicad_tool_export_gerbers PROPERTIES PASS_REGULAR_EXPRESSION "-F_Cu\\.gtl.*-job\\.gbrjob.*\\(4 file\\(s\\)\\)")
        add_test(NAME qicad_tool_export_drill COMMAND qicad_tool exportDrill --separate-th --report ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/drill)
        set_tests_properties(qicad_tool_export_drill PROPERTIES PASS_REGULAR_EXPRESSION "-PTH\\.drl.*-NPTH\\.drl.*-drill\\.rpt")
        add_test(NAME qicad_tool_export_drill_bad_units COMMAND qicad_tool exportDrill --units furlongs ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/drill)
        set_tests_properties(qicad_tool_export_drill_bad_units PROPERTIES WILL_FAIL TRUE)
        add_test(NAME qicad_tool_export_step COMMAND qicad_tool exportStep --no-zones --no-inner-copper --no-finish --no-solder
                 --no-cut-vias-in-body --no-fill-all-vias --fuse-shapes --user-origin 10x5mm ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/board.stpz)
        set_tests_properties(qicad_tool_export_step PROPERTIES PASS_REGULAR_EXPRESSION "-> .*board\\.stpz")
        add_test(NAME qicad_tool_export_step_bad_origin COMMAND qicad_tool exportStep --user-origin 10by5 ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/board.step)
        set_tests_properties(qicad_tool_export_step_bad_origin PROPERTIES WILL_FAIL TRUE)
        add_test(NAME qicad_tool_export_gltf COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 --max-error 0.005 --no-fuse-shapes ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/board.glb)
        set_tests_properties(qicad_tool_export_gltf PROPERTIES PASS_REGULAR_EXPRESSION "-> .*board\\.glb")
        add_test(NAME qicad_tool_export_gltf_json COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/board.gltf)
        set_tests_properties(qicad_tool_export_gltf_json PROPERTIES PASS_REGULAR_EXPRESSION "-> .*board\\.gltf")
        # glTF takes footprint models' options as STEP does, warning alike.
        add_test(NAME qicad_tool_export_gltf_models COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 --subst-models --var KICAD_3DMODEL_DIR=/nowhere
                 ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/board_models.glb)
        set_tests_properties(qicad_tool_export_gltf_models PROPERTIES PASS_REGULAR_EXPRESSION
                             "R1: the 3D model .*R_0603\\.wrl was not found.*-> .*board_models\\.glb")
        add_test(NAME qicad_tool_export_gltf_board_only COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 --board-only --no-dnp --no-unspecified
                 --component-filter "R*, U1" ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/board_only.glb)
        set_tests_properties(qicad_tool_export_gltf_board_only PROPERTIES PASS_REGULAR_EXPRESSION "-> .*board_only\\.glb"
                             FAIL_REGULAR_EXPRESSION "3D model")
        add_test(NAME qicad_tool_export_gltf_bad_error COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 --max-error 0 ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/board_bad.glb)
        set_tests_properties(qicad_tool_export_gltf_bad_error PROPERTIES WILL_FAIL TRUE)
        # Through-hole solder melted onto the fixture's pins, the pin that stops
        # short inside its hole told of.
        add_test(NAME qicad_tool_export_gltf_through_hole COMMAND qicad_tool exportGltf --image-cache ${CMAKE_CURRENT_BINARY_DIR}/textures
                 --solder-through-hole --max-error 0.005
                 --var FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/Models ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/throughHole.kicad_pcb
                 ${CMAKE_CURRENT_BINARY_DIR}/through_hole.glb)
        set_tests_properties(qicad_tool_export_gltf_through_hole PROPERTIES PASS_REGULAR_EXPRESSION
                             "J4: the solder on pad 1 is left as printed: its pin ends inside its hole.*-> .*through_hole\\.glb")
        add_test(NAME qicad_tool_export_step_models COMMAND qicad_tool exportStep --subst-models --var KICAD_3DMODEL_DIR=/nowhere
                 ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/board_models.step)
        set_tests_properties(qicad_tool_export_step_models PROPERTIES PASS_REGULAR_EXPRESSION
                             "R1: the 3D model .*R_0603\\.wrl was not found.*-> .*board_models\\.step")
        add_test(NAME qicad_tool_export_step_board_only COMMAND qicad_tool exportStep --board-only --no-dnp --no-unspecified --no-fuse-shapes
                 --component-filter "R*, U1" ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/board_only.step)
        set_tests_properties(qicad_tool_export_step_board_only PROPERTIES PASS_REGULAR_EXPRESSION "-> .*board_only\\.step"
                             FAIL_REGULAR_EXPRESSION "3D model")
        add_test(NAME qicad_tool_export_step_bad_var COMMAND qicad_tool exportStep --var NOEQUALS ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/board_bad_var.step)
        set_tests_properties(qicad_tool_export_step_bad_var PROPERTIES WILL_FAIL TRUE)
        # STEP exports checked in FreeCAD (Tests/FreeCAD/checkStep.py), when it is
        # installed: each board fused and unfused, and the two compared.  Labelled
        # `freecad`, as they take minutes; `ctest -LE freecad` leaves them out.
        find_program(QICAD_FREECADCMD NAMES freecadcmd FreeCADCmd PATHS /Applications/FreeCAD.app/Contents/Resources/bin
                     DOC "FreeCAD's command-line program, for checking STEP exports")
        if(QICAD_FREECADCMD)
            set(step_everything --no-components)
            foreach(board twoLayer backdrills stackedVias random countersinks edgeLands)
                foreach(variant raised flat)
                    set(name ${board}_${variant})
                    # Raised pads and open vias; or flat pads and every via filled.
                    set(extra --no-fill-all-vias)
                    if(variant STREQUAL "flat")
                        set(extra --no-extra-pad-thickness)
                    endif()
                    set(source ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/${board}.kicad_pcb)
                    set(out ${CMAKE_CURRENT_BINARY_DIR}/freecad/${name})
                    add_test(NAME freecad_export_${name} COMMAND qicad_tool exportStep ${step_everything} ${extra} ${source} ${out}_fused.step)
                    add_test(NAME freecad_export_${name}_unfused COMMAND qicad_tool exportStep ${step_everything} ${extra} --no-fuse-shapes
                             ${source} ${out}_unfused.step)
                    add_test(NAME freecad_check_${name} COMMAND ${CMAKE_COMMAND} -E env FUSED=${out}_fused.step UNFUSED=${out}_unfused.step
                             ${QICAD_FREECADCMD} ${CMAKE_CURRENT_SOURCE_DIR}/Tests/FreeCAD/checkStep.py)
                    set_tests_properties(freecad_export_${name} freecad_export_${name}_unfused PROPERTIES LABELS freecad
                                         FIXTURES_SETUP freecad_${name})
                    set_tests_properties(freecad_check_${name} PROPERTIES LABELS freecad FIXTURES_REQUIRED freecad_${name}
                                         PASS_REGULAR_EXPRESSION "RESULT pass" TIMEOUT 1800)
                endforeach()
            endforeach()
            file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/freecad)
            # The countersinks against OpenCASCADE's own cones (Tests/FreeCAD/checkCuts.py):
            # the board exported (above, fused and unfused), and exported with its
            # countersinks taken out, all three setting up freecad_countersinks_<variant>.  Each
            # countersink's face, radius, slope, where it stops, side and axis, in the
            # model: the fixture's stackup puts F.Cu's face at 1.435 and B.Cu's at -0.035,
            # and In1.Cu's face 0.2 in from the front, In2.Cu's 0.2 from the back.
            file(READ ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/countersinks.kicad_pcb countersunk)
            string(REGEX REPLACE "\\((front|back)_post_machining countersink( \\([a-z]+ [0-9.]+\\))*\\)" "" uncountersunk "${countersunk}")
            file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/freecad/uncountersunk.kicad_pcb "${uncountersunk}")
            set(cones "1.435,0.4,1,1.235,1,10,-10|1.435,0.4,1,1.035,1,5,-5|-0.035,0.45,1.7320508075688772,0.065,0,5,-5|1.435,0.4,1,1.135,1,0.35,-12")
            string(APPEND cones "|1.435,0.7,1,1.235,1,12,-15|1.435,0.6,1,1.235,1,20,-10|1.435,0.6,1,1.235,1,23,-10|-0.035,0.8,1,0.765,0,20,-15|-0.035,1,1,0.965,0,8,-19.6|1.435,1,1,0.435,1,12,-19.6")
            foreach(variant raised flat)
                set(extra --no-fill-all-vias)
                if(variant STREQUAL "flat")
                    set(extra --no-extra-pad-thickness)
                endif()
                set(out ${CMAKE_CURRENT_BINARY_DIR}/freecad/countersinks_${variant})
                add_test(NAME freecad_export_countersinks_${variant}_uncut COMMAND qicad_tool exportStep ${step_everything} ${extra} --no-fuse-shapes
                         ${CMAKE_CURRENT_BINARY_DIR}/freecad/uncountersunk.kicad_pcb ${out}_uncut.step)
                set_tests_properties(freecad_export_countersinks_${variant}_uncut PROPERTIES LABELS freecad FIXTURES_SETUP freecad_countersinks_${variant})
                foreach(fusion fused unfused)
                    add_test(NAME freecad_cuts_countersinks_${variant}_${fusion} COMMAND ${CMAKE_COMMAND} -E env CUT=${out}_${fusion}.step UNCUT=${out}_uncut.step
                             CONES=${cones} ${QICAD_FREECADCMD} ${CMAKE_CURRENT_SOURCE_DIR}/Tests/FreeCAD/checkCuts.py)
                    set_tests_properties(freecad_cuts_countersinks_${variant}_${fusion} PROPERTIES LABELS freecad FIXTURES_REQUIRED freecad_countersinks_${variant}
                                         PASS_REGULAR_EXPRESSION "RESULT pass" TIMEOUT 1800)
                endforeach()
            endforeach()
        endif()
        set_tests_properties(qicad_tool_export_pdf PROPERTIES PASS_REGULAR_EXPRESSION "\\(2 page\\(s\\)\\)")
        add_test(NAME qicad_tool_export_pdf_colours COMMAND qicad_tool exportPdf --net-colours ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/copper_colours.pdf)
        set_tests_properties(qicad_tool_export_pdf_colours PROPERTIES PASS_REGULAR_EXPRESSION "\\(2 page\\(s\\)\\)")
        add_test(NAME qicad_tool_export_pdf_timing COMMAND qicad_tool --timing exportPdf --refill-zones ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/copper_timing.pdf)
        set_tests_properties(qicad_tool_export_pdf_timing PROPERTIES PASS_REGULAR_EXPRESSION
                             "Z INFO  \\[timing\\] +[0-9]+\\.[0-9] ms  fill zones")
        add_test(NAME qicad_tool_timing_validate COMMAND qicad_tool --timing validate ${board_fixture})
        set_tests_properties(qicad_tool_timing_validate PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[timing\\] +[0-9]+\\.[0-9] ms  read .*\\[timing\\] +[0-9]+\\.[0-9] ms  total")
        # Being the tool's option, it is no command's: after one it is not an option.
        add_test(NAME qicad_tool_timing_after_command COMMAND qicad_tool validate --timing ${board_fixture})
        set_tests_properties(qicad_tool_timing_after_command PROPERTIES PASS_REGULAR_EXPRESSION "--timing: not a ")
        add_test(NAME qicad_tool_timing_after_export COMMAND qicad_tool exportPdf --timing ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/copper_timing.pdf)
        set_tests_properties(qicad_tool_timing_after_export PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad \\[--timing\\] COMMAND")
        add_test(NAME qicad_tool_timing_alone COMMAND qicad_tool --timing)
        set_tests_properties(qicad_tool_timing_alone PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad \\[--timing\\] COMMAND")
        set(erc_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sch)
        add_test(NAME qicad_tool_erc COMMAND qicad_tool erc --colour never ${erc_fixture})
        set_tests_properties(qicad_tool_erc PROPERTIES
                             PASS_REGULAR_EXPRESSION "full.kicad_sch: error: \\(103.81, 60.00\\) on /: Pin not connected: pin 1 \\(~\\) of R1.*8 error\\(s\\), 8 warning\\(s\\), 1 ignored, 0 excluded. 59 of [0-9]+ checks run")
        # The fixture's project table names its own library, whose R differs from the copy in the schematic.
        add_test(NAME qicad_tool_erc_library_mismatch COMMAND qicad_tool erc --colour never ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_mismatch PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_sch: warning: \\(100.00, 60.00\\) on /: Symbol differs from its library's \\(\"R\" in library \"Device\"\\): symbol R1\n")
        add_test(NAME qicad_tool_erc_library_mismatch_rpt COMMAND qicad_tool erc --rpt ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_mismatch_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\[lib_symbol_mismatch\\]: Symbol 'R' doesn't match copy in library 'Device'\n    . warning\n    @\\(100\\.00 mm, 60\\.00 mm\\): Symbol R1 \\[R\\]\n")
        # `--var` wins over the project's directory, so the library is not found.
        add_test(NAME qicad_tool_erc_library_unreadable COMMAND qicad_tool erc --colour never --var KIPRJMOD=${CMAKE_CURRENT_BINARY_DIR}/no-such-project ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_unreadable PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: \\(100.00, 60.00\\) on /: Symbol's library or symbol not found \\(\"R\" in library \"Device\": the library \"Device\" could not be read: .*8 error\\(s\\), 8 warning\\(s\\), 1 ignored, 0 excluded. 59 of")
        add_test(NAME qicad_tool_erc_library_unreadable_rpt COMMAND qicad_tool erc --rpt --var KIPRJMOD=/no-such-project ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_unreadable_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\[lib_symbol_issues\\]: The symbol library 'Device' was not found at '/no-such-project/full.kicad_sym'\n    . warning\n")
        add_test(NAME qicad_tool_erc_no_libraries COMMAND qicad_tool erc --colour never --no-libraries ${erc_fixture})
        set_tests_properties(qicad_tool_erc_no_libraries PROPERTIES PASS_REGULAR_EXPRESSION
                             "8 error\\(s\\), 7 warning\\(s\\), 1 ignored, 0 excluded. 52 of [0-9]+ checks run")
        add_test(NAME qicad_tool_erc_bad_var COMMAND qicad_tool erc --var NOVALUE ${erc_fixture})
        set_tests_properties(qicad_tool_erc_bad_var PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_erc_json COMMAND qicad_tool erc --json ${erc_fixture})
        set_tests_properties(qicad_tool_erc_json PROPERTIES PASS_REGULAR_EXPRESSION "\"check\": \"pin_not_connected\"")
        # `;` would split a pattern, so `.` stands for it.  The read's warnings come first.
        add_test(NAME qicad_tool_erc_rpt COMMAND qicad_tool erc --rpt ${erc_fixture})
        set_tests_properties(qicad_tool_erc_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\nERC report \\([0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:[0-9][0-9]:[0-9][0-9], Encoding UTF8\\)\nReport includes: Errors, Warnings\n\n\\*\\*\\*\\*\\* Sheet /\n\\[pin_not_connected\\]: Pin not connected\n    . error\n    @\\(103\\.81 mm, 60\\.00 mm\\): Symbol R1 Pin 1 \\[~, Passive, Line\\]\n.*\n \\*\\* ERC messages: 16  Errors 8  Warnings 8\n\n \\*\\* Ignored checks:\n    - Four or more connections at one point\n")
        add_test(NAME qicad_tool_erc_rpt_json COMMAND qicad_tool erc --rpt-json --units mils ${erc_fixture})
        set_tests_properties(qicad_tool_erc_rpt_json PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n{\n    \"\\$schema\": \"https://schemas.kicad.org/erc.v1.json\",\n    \"source\": \"full.kicad_sch\",.*\"coordinate_units\": \"mils\",.*\"type\": \"pin_not_connected\",.*\"ignored_checks\": \\[")
        add_test(NAME qicad_tool_erc_two_formats COMMAND qicad_tool erc --rpt --rpt-json ${erc_fixture})
        set_tests_properties(qicad_tool_erc_two_formats PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        # The project's fp-lib-table has Local, with R_0603, and not Elsewhere.
        add_test(NAME qicad_tool_erc_footprints COMMAND qicad_tool erc --rpt ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/erc_footprints/footprints.kicad_sch)
        set_tests_properties(qicad_tool_erc_footprints PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\*\\*\\*\\*\\* Sheet /\n\\[footprint_link_issues\\]: The current configuration does not include the footprint library 'Elsewhere'\n    . warning\n    @\\(76\\.20 mm, 50\\.80 mm\\): Symbol R2 \\[R\\]\n\n \\*\\* ERC messages: 1  Errors 0  Warnings 1\n")
        # Never the settings of whoever runs the tests: a settings directory with nothing in it.
        set_tests_properties(qicad_tool_erc_footprints qicad_tool_erc qicad_tool_erc_json qicad_tool_erc_rpt qicad_tool_erc_rpt_json
                             qicad_tool_erc_two_formats qicad_tool_erc_library_mismatch qicad_tool_erc_library_mismatch_rpt
                             qicad_tool_erc_library_unreadable qicad_tool_erc_library_unreadable_rpt qicad_tool_erc_no_libraries
                             qicad_tool_erc_bad_var
                             PROPERTIES ENVIRONMENT "KICAD_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/no-kicad-settings")
        # installLibrary refuses what it cannot install before fetching anything,
        # in libqicad's directory for the user unless told otherwise.
        add_test(NAME qicad_tool_install_library_refused
                 COMMAND qicad_tool installLibrary --to ${CMAKE_CURRENT_BINARY_DIR}/never-installed file:///nowhere/Libraries.zip)
        set_tests_properties(qicad_tool_install_library_refused PROPERTIES PASS_REGULAR_EXPRESSION
                             "installing file:///nowhere/Libraries.zip in [^\n]*never-installed\n.*InvalidArgument")
        add_test(NAME qicad_tool_install_library_default COMMAND qicad_tool installLibrary file:///nowhere/Libraries.tar.gz)
        set_tests_properties(qicad_tool_install_library_default PROPERTIES PASS_REGULAR_EXPRESSION
                             "installing file:///nowhere/Libraries.tar.gz in [^\n]*libqicad.Libraries\n"
                             ENVIRONMENT "HOME=${CMAKE_CURRENT_BINARY_DIR}/install-home;XDG_DATA_HOME=;LOCALAPPDATA=${CMAKE_CURRENT_BINARY_DIR}/install-home")
        add_test(NAME qicad_tool_install_library_usage COMMAND qicad_tool installLibrary --to somewhere)
        set_tests_properties(qicad_tool_install_library_usage PROPERTIES PASS_REGULAR_EXPRESSION "installLibrary \\[--to DIRECTORY\\] URL")
        set(drc_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc.kicad_pcb)
        set(drc_clean_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_clean.kicad_pcb)
        string(ASCII 27 esc)
        add_test(NAME qicad_tool_drc COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc PROPERTIES
                             PASS_REGULAR_EXPRESSION "28 error\\(s\\), 31 warning\\(s\\), 1 ignored, 1 excluded. 61 of [0-9]+ checks run. measured the zone fills"
                             FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_groups COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_groups PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: error: Clearance violations in GND and VCC:\n    \\(  0\\.00,   0\\.10\\) GND track and VCC track on F\\.Cu\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n                     Required by net class Default\n    \\(  0\\.00,  80\\.10\\) GND track and VCC track on F\\.Cu\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n                     Required by net class Default\n\n")
        add_test(NAME qicad_tool_drc_group_names COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_group_names PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violations in /USB/Port 1/\\{D\\+, D-\\}:\n    \\(  0\\.00, 100\\.10\\) D\\+ track and D- track on F\\.Cu")
        add_test(NAME qicad_tool_drc_single COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_single PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: error: Short in GND and SIG:\n    \\( 39\\.50,  -0\\.10\\) GND pad 1 of R1 and SIG track on F\\.Cu\n\n")
        add_test(NAME qicad_tool_drc_tight COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_tight PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violation in TIGHT1 and TIGHT2:\n    \\(  0\\.00, 140\\.10\\) TIGHT1 track and TIGHT2 track on F\\.Cu\n                     \\(clearance: 0\\.195mm, required: 0\\.2mm\\)\n")
        add_test(NAME qicad_tool_drc_bracketed_slash COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_bracketed_slash PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violation in /MCU/~\\{PSU/En\\} and GND:\n    \\(  0\\.00, 124\\.10\\) ~\\{PSU/En\\} track and GND track on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_line_order COMMAND qicad_tool drc ${drc_fixture})
        set_tests_properties(qicad_tool_drc_line_order PROPERTIES PASS_REGULAR_EXPRESSION
                             "Clearance violations in ORDER1 and ORDER2:\n    \\( 20\\.00, 152\\.10\\) [^\n]* on F\\.Cu\n.*\\( 20\\.00, 154\\.10\\) [^\n]* on F\\.Cu\n.*\\( 30\\.00, 150\\.10\\) [^\n]* on F\\.Cu\n.*\\(  5\\.00, 150\\.10\\) [^\n]* on B\\.Cu\n")
        set(drc_holes_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_holes.kicad_pcb)
        add_test(NAME qicad_tool_drc_holes COMMAND qicad_tool drc ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_holes PROPERTIES PASS_REGULAR_EXPRESSION
                             "11 error\\(s\\), 12 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_hole_clearance COMMAND qicad_tool drc ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_hole_clearance PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Hole clearance violation in GND and VCC:\n    \\( 0\\.00,  0\\.15\\) GND via hole and VCC track on In1\\.Cu\n +\\(clearance: 0\\.1mm, required: 0\\.25mm\\)\n +Required by the default\n")
        add_test(NAME qicad_tool_drc_hole_figures COMMAND qicad_tool drc ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_hole_figures PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Hole aspect ratio too high in GND:\n    \\( 0\\.00, 30\\.00\\) GND via hole\n +\\(measured: 10\\.67, at most: 8\\)\n")
        set(drc_edges_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_edges.kicad_pcb)
        add_test(NAME qicad_tool_drc_edges COMMAND qicad_tool drc ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_edges PROPERTIES PASS_REGULAR_EXPRESSION
                             "3 error\\(s\\), 3 warning\\(s\\), 1 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_edge_clearance COMMAND qicad_tool drc ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_edge_clearance PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Board edge clearance violation in GND:\n    \\( 5\\.00,  0\\.00\\) board edge and GND track on F\\.Cu\n +\\(clearance: 0\\.3mm, required: 0\\.5mm\\)\n +Required by the default\n")
        add_test(NAME qicad_tool_drc_physical COMMAND qicad_tool drc ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_physical PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Physical clearance violation in \\(no net\\):\n    \\(10\\.00, 10\\.10\\) graphic and graphic on F\\.Silkscreen\n +\\(clearance: 0\\.1mm, required: 0\\.3mm\\)\n +Required by rule \"silk apart\"\n")
        add_test(NAME qicad_tool_drc_outside COMMAND qicad_tool drc ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_outside PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Copper outside the board in VCC:\n    \\( 5\\.00, -5\\.00\\) VCC track on \"Bottom Copper\"\n")
        add_test(NAME qicad_tool_drc_text_on_edge COMMAND qicad_tool drc ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_text_on_edge PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Text on the board edge layer:\n    \\(20\\.00, 30\\.00\\) text \"rev A\" on Edge\\.Cuts\n")
        set(drc_items_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_items.kicad_pcb)
        add_test(NAME qicad_tool_drc_items COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_items PROPERTIES PASS_REGULAR_EXPRESSION
                             "8 error\\(s\\), 8 warning\\(s\\), 1 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_track_angle COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_track_angle PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Track angle out of range in GND:\n    \\(25\\.00,  5\\.00\\) GND track and GND track on F\\.Cu\n +\\(measured: 90°, required: 135°\\)\n +Required by rule \"gentle\"\n")
        add_test(NAME qicad_tool_drc_keepout COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_keepout PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Item not allowed in GND:\n    \\(19\\.70, 20\\.00\\) zone no copper and GND via on F\\.Cu\n +\\(via not allowed\\)\n")
        add_test(NAME qicad_tool_drc_assertion COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_assertion PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Assertion failed:\n    \\(10\\.00, 34\\.00\\) footprint J1 on F\\.Cu\n +\\(A\\.Reference == 'U1'\\)\n")
        add_test(NAME qicad_tool_drc_dangling COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_dangling PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Dangling via in VCC:\n    \\(10\\.00, 20\\.00\\) VCC via\n")
        add_test(NAME qicad_tool_drc_connection COMMAND qicad_tool drc ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_connection PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Connection too narrow in VCC:\n    \\( 8\\.00, 33\\.90\\) VCC zone on F\\.Cu\n +\\(measured: 0\\.2mm, required: 0\\.3mm\\)\n")
        set(drc_connectivity_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_connectivity.kicad_pcb)
        add_test(NAME qicad_tool_drc_connectivity COMMAND qicad_tool drc ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_connectivity PROPERTIES PASS_REGULAR_EXPRESSION
                             "3 error\\(s\\), 2 warning\\(s\\), 2 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_unconnected COMMAND qicad_tool drc ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_unconnected PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Missing connections in GND:\n    \\(10\\.00, 10\\.00\\) GND pad 1 of R1 and GND zone\n    \\(40\\.00, 10\\.00\\) GND pad 1 of R2 and GND zone\n")
        add_test(NAME qicad_tool_drc_starved COMMAND qicad_tool drc ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_starved PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Starved thermal relief in GND:\n    \\(10\\.00, 10\\.00\\) GND zone and GND pad 1 of R1 on F\\.Cu\n +\\(measured: 1, required: 2\\)\n")
        add_test(NAME qicad_tool_drc_isolated COMMAND qicad_tool drc ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_isolated PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Isolated copper in GND:\n    \\(25\\.00,  0\\.00\\) GND zone on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_dangling_track COMMAND qicad_tool drc ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_dangling_track PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Dangling track in GND:\n    \\(45\\.00, 10\\.00\\) GND end of track on F\\.Cu\n")
        set(drc_footprints_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_footprints.kicad_pcb)
        add_test(NAME qicad_tool_drc_footprints COMMAND qicad_tool drc ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_footprints PROPERTIES PASS_REGULAR_EXPRESSION
                             "2 error\\(s\\), 2 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_courtyards COMMAND qicad_tool drc ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_courtyards PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Overlapping courtyards:\n    \\(11\\.80,  9\\.00\\) footprint R1 and footprint J1 on F\\.CrtYd\n\n.*error: Plated hole in a courtyard:\n    \\(11\\.30, 10\\.00\\) hole of pad 1 of J2 and footprint R1 on F\\.CrtYd\n")
        add_test(NAME qicad_tool_drc_silkscreen COMMAND qicad_tool drc ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_silkscreen PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Silkscreen clipped by solder mask:\n    \\( 8\\.94, 10\\.00\\) graphic of R1 and GND pad 1 of R1 on F\\.SilkS\n\ndrc_footprints\\.kicad_pcb: warning: Silkscreen too near the board edge:\n    \\(30\\.00,  4\\.62\\) board edge and text \"EDGE\" on F\\.SilkS\n")
        set(drc_mask_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_mask.kicad_pcb)
        add_test(NAME qicad_tool_drc_mask COMMAND qicad_tool drc ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_mask PROPERTIES PASS_REGULAR_EXPRESSION
                             "2 error\\(s\\), 0 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_mask_bridge COMMAND qicad_tool drc ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_mask_bridge PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Solder mask bridges in GND and VCC:\n    \\(10\\.00,  9\\.50\\) GND pad 1 of C1 and VCC pad 2 of C1 on F\\.Mask\n    \\(20\\.00,  9\\.50\\) GND pad 1 of C2 and VCC pad 2 of C2 on F\\.Mask\n\n")
        set(drc_lengths_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_lengths.kicad_pcb)
        add_test(NAME qicad_tool_drc_lengths COMMAND qicad_tool drc ${drc_lengths_fixture})
        set_tests_properties(qicad_tool_drc_lengths PROPERTIES PASS_REGULAR_EXPRESSION
                             "5 error\\(s\\), 0 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_pairs COMMAND qicad_tool drc ${drc_lengths_fixture})
        set_tests_properties(qicad_tool_drc_pairs PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: diff pair gap out of range in /USB/\\{D\\+, D-\\}:\n    \\(32\\.50,  9\\.85\\) D\\+ track and D- track on F\\.Cu\n                   \\(measured: 2\\.2mm, at most: 0\\.25mm\\)\n.*error: diff pair uncoupled length too long in /USB/\\{D\\+, D-\\}:\n    \\( 5\\.00,  9\\.85\\) D\\+ track, D\\+ track, D- track, D- track and D- track\n                   \\(measured: 7\\.83mm, at most: 4mm\\)\n")
        add_test(NAME qicad_tool_drc_no_outline COMMAND qicad_tool drc ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_pcb)
        set_tests_properties(qicad_tool_drc_no_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Invalid board outline:\n    \\( 5\\.94, 10\\.44\\) the board on Edge\\.Cuts\n")
        add_test(NAME qicad_tool_drc_outline COMMAND qicad_tool drc ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_outline.kicad_pcb)
        set_tests_properties(qicad_tool_drc_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Invalid board outline:\n    \\(0\\.00,  0\\.00\\) board edge and board edge on Edge\\.Cuts\n +\\(not a closed shape\\)\n\n.*1 error\\(s\\), 1 warning\\(s\\)")
        add_test(NAME qicad_tool_drc_colour_never COMMAND qicad_tool drc --colour never ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_never PROPERTIES PASS_REGULAR_EXPRESSION "28 error" FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_colour_unknown COMMAND qicad_tool drc --colour sometimes ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_unknown PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_drc_colour_full COMMAND qicad_tool drc --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_full PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             "${esc}\\[1;31merror${esc}\\[0m: Clearance violations in ${esc}\\[1;38;2;255;255;255;48;2;0;120;200mGND${esc}\\[0m and ${esc}\\[1;38;2;255;255;255;48;2;200;0;0mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_layer COMMAND qicad_tool drc --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_layer PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             " on ${esc}\\[1;38;2;0;0;0;48;2;230;70;60mF\\.Cu${esc}\\[0m\n")
        add_test(NAME qicad_tool_drc_colour_layer_name COMMAND qicad_tool drc --colour always ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_colour_layer_name PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             " on ${esc}\\[1;38;2;0;0;0;48;2;240;240;220mF\\.Silkscreen${esc}\\[0m\n")
        add_test(NAME qicad_tool_drc_colour_palette COMMAND qicad_tool drc --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_palette PROPERTIES ENVIRONMENT "TERM=xterm-256color" ENVIRONMENT_MODIFICATION "COLORTERM=unset:" PASS_REGULAR_EXPRESSION
                             "in ${esc}\\[1;38;5;16;48;5;32mGND${esc}\\[0m and ${esc}\\[1;38;5;231;48;5;160mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_basic COMMAND qicad_tool drc --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_basic PROPERTIES ENVIRONMENT "TERM=xterm" ENVIRONMENT_MODIFICATION "COLORTERM=unset:" PASS_REGULAR_EXPRESSION
                             "in ${esc}\\[1;30;46mGND${esc}\\[0m and ${esc}\\[1;97;41mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_warning COMMAND qicad_tool drc --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_warning PROPERTIES PASS_REGULAR_EXPRESSION
                             "${esc}\\[1;33mwarning${esc}\\[0m: Clearance violation in ${esc}\\[1mWIDE1${esc}\\[0m and ${esc}\\[1mWIDE2${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_all COMMAND qicad_tool drc --all ${drc_fixture})
        set_tests_properties(qicad_tool_drc_all PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: excluded: Clearance violation in GND and NEAR:\n    \\(  0\\.00,  40\\.10\\) GND track and NEAR track on F\\.Cu \\(excluded: reviewed\\)\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n.*not run: creepage \\(needs_generated_data\\)")
        add_test(NAME qicad_tool_drc_json COMMAND qicad_tool drc --json ${drc_fixture})
        set_tests_properties(qicad_tool_drc_json PROPERTIES PASS_REGULAR_EXPRESSION "\"error_type\": \"DRCET_SHORTING_ITEMS\"")
        # `;` would split a pattern, so `.` stands for it.
        add_test(NAME qicad_tool_drc_rpt COMMAND qicad_tool drc --rpt ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt PROPERTIES
                             PASS_REGULAR_EXPRESSION "^\\*\\* Drc report for drc\\.kicad_pcb \\*\\*\n\\*\\* Created on [0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:[0-9][0-9]:[0-9][0-9] \\*\\*\n\\*\\* Report includes: Errors, Warnings \\*\\*\n\n\\*\\* Found 44 DRC violations \\*\\*\n\\[clearance\\]: Clearance violation \\(netclass 'Default' clearance 0\\.2000 mm. actual 0\\.1000 mm\\)\n    Rule: netclass 'Default'. error\n    @\\(0\\.0000 mm, 0\\.0000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n    @\\(0\\.0000 mm, 0\\.3000 mm\\): Track \\[VCC\\] on F\\.Cu, length 10\\.0000 mm\n.*\n\\[shorting_items\\]: Items shorting two nets \\(nets GND and SIG\\)\n    Local override. error\n    @\\(40\\.0000 mm, 0\\.0000 mm\\): Pad 1 \\[GND\\] of R1 on F\\.Cu\n    @\\(35\\.0000 mm, 0\\.0000 mm\\): Track \\[SIG\\] on F\\.Cu, length 10\\.0000 mm\n"
                             FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_rpt_end COMMAND qicad_tool drc --rpt ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_end PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\*\\* Found 15 unconnected pads \\*\\*\n\\[unconnected_items\\]: .*\\[unconnected_items\\]: Missing connection between items\n    Local override. error\n    @\\(0\\.0000 mm, 40\\.3000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n    @\\(0\\.0000 mm, 80\\.0000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n\n\\*\\* Found 0 Footprint errors \\*\\*\n\n\\*\\* Ignored checks \\*\\*\n    - Footprint has no courtyard defined\n    - Track endpoint not centered on via\n    - Tuning profile track geometries\n    - Footprint doesn't match symbol's footprint filters\n    - Footprint component type doesn't match footprint pads\n\n\\*\\* End of Report \\*\\*\n$")
        add_test(NAME qicad_tool_drc_rpt_all COMMAND qicad_tool drc --rpt --all ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_all PROPERTIES PASS_REGULAR_EXPRESSION
                             "Report includes: Errors, Warnings, Ignored, Exclusions \\*\\*\n\n\\*\\* Found 46 DRC violations \\*\\*\n.*\\[missing_courtyard\\]: Footprint has no courtyard defined\n    Local override. ignore\n.*\\[clearance\\]: Clearance violation \\(netclass 'Default' clearance 0\\.2000 mm. actual 0\\.1000 mm\\)\n    Rule: netclass 'Default'. excluded \\(reviewed\\)\n    @\\(0\\.0000 mm, 40\\.0000 mm\\): Track \\[NEAR\\]")
        add_test(NAME qicad_tool_drc_rpt_outline COMMAND qicad_tool drc --rpt ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_outline.kicad_pcb)
        set_tests_properties(qicad_tool_drc_rpt_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[invalid_outline\\]: Board has malformed outline \\(not a closed shape\\)\n    Local override. error\n    @\\(0\\.0000 mm, 0\\.0000 mm\\): Segment on Edge\\.Cuts\n")
        add_test(NAME qicad_tool_drc_rpt_mask COMMAND qicad_tool drc --rpt ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_rpt_mask PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[solder_mask_bridge\\]: Front solder mask aperture bridges items with different nets\n    Rule: board setup solder mask min width. error\n    @\\(9\\.4000 mm, 10\\.0000 mm\\): Pad 1 \\[GND\\] of C1 on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_rpt_or_json COMMAND qicad_tool drc --rpt --json ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_or_json PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_drc_refill COMMAND qicad_tool drc --refill-zones ${drc_clean_fixture})
        set_tests_properties(qicad_tool_drc_refill PROPERTIES PASS_REGULAR_EXPRESSION "0 error\\(s\\).*filled the zones first")
        add_test(NAME qicad_tool_drc_named_files COMMAND qicad_tool drc
                 --project ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc.kicad_pro
                 --rules ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc.kicad_dru ${drc_clean_fixture})
        set_tests_properties(qicad_tool_drc_named_files PROPERTIES PASS_REGULAR_EXPRESSION "0 error\\(s\\)")
        foreach(case "clean;${drc_clean_fixture};0" "errors;${drc_fixture};1" "unreadable;no_such_board.kicad_pcb;2")
            list(GET case 0 name)
            list(GET case 1 board)
            list(GET case 2 status)
            add_test(NAME qicad_tool_drc_status_${name}
                     COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:qicad_tool> -DBOARD=${board} -DEXPECTED=${status}
                             -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ExpectExitStatus.cmake)
            # A report file fails a board as the listing does.
            add_test(NAME qicad_tool_drc_rpt_status_${name}
                     COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:qicad_tool> -DOPTIONS=--rpt -DBOARD=${board} -DEXPECTED=${status}
                             -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ExpectExitStatus.cmake)
        endforeach()
        add_test(NAME qicad_tool_export_png COMMAND qicad_tool exportPng --page 1 --dpi 50 ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/copper.png)
        set_tests_properties(qicad_tool_export_png PROPERTIES PASS_REGULAR_EXPRESSION "\\(page 1 of 2 at 50 dpi\\)")
        set(footprint_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_mod)
        add_test(NAME kicad_show_footprint COMMAND kicad_show ${footprint_fixture})
        set_tests_properties(kicad_show_footprint PROPERTIES PASS_REGULAR_EXPRESSION "Pad \"9\" \\(thru_hole circle\\)")
        add_test(NAME kicad_show_footprint_normalized COMMAND kicad_show --normalized ${footprint_fixture})
        set_tests_properties(kicad_show_footprint_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 20260206\\)")
        add_test(NAME qicad_tool_footprint COMMAND qicad_tool validate ${footprint_fixture})
        set(schematic_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sch)
        add_test(NAME kicad_show_schematic COMMAND kicad_show ${schematic_fixture})
        set_tests_properties(kicad_show_schematic PROPERTIES PASS_REGULAR_EXPRESSION "Library symbol \"Device:R\"")
        add_test(NAME qicad_tool_schematic COMMAND qicad_tool validate ${schematic_fixture})
        set(symbol_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym)
        add_test(NAME kicad_show_symbol_library COMMAND kicad_show ${symbol_fixture})
        set_tests_properties(kicad_show_symbol_library PROPERTIES PASS_REGULAR_EXPRESSION "Library symbol \"R_Small\"")
        add_test(NAME kicad_show_symbol_library_normalized COMMAND kicad_show --normalized ${symbol_fixture})
        set_tests_properties(kicad_show_symbol_library_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 20261015\\)")
        add_test(NAME qicad_tool_symbol_library COMMAND qicad_tool validate ${symbol_fixture})
        set(symbol_directory_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_symdir)
        add_test(NAME kicad_show_symbol_library_directory COMMAND kicad_show ${symbol_directory_fixture})
        set_tests_properties(kicad_show_symbol_library_directory PROPERTIES PASS_REGULAR_EXPRESSION
                             "4 symbol\\(s\\) in 3 member\\(s\\)")
        add_test(NAME kicad_show_symbol_library_directory_normalized COMMAND kicad_show --normalized
                 ${symbol_directory_fixture})
        set_tests_properties(kicad_show_symbol_library_directory_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "==> R_Small.kicad_sym <==")
        add_test(NAME qicad_tool_symbol_library_directory COMMAND qicad_tool validate ${symbol_directory_fixture})
        set_tests_properties(qicad_tool_symbol_library_directory PROPERTIES PASS_REGULAR_EXPRESSION
                             "4 symbol\\(s\\) in 3 member\\(s\\)")
        set(rules_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_dru)
        add_test(NAME kicad_show_custom_rules COMMAND kicad_show ${rules_fixture})
        set_tests_properties(kicad_show_custom_rules PROPERTIES PASS_REGULAR_EXPRESSION "Rule \"HV\"")
        add_test(NAME kicad_show_custom_rules_normalized COMMAND kicad_show --normalized ${rules_fixture})
        set_tests_properties(kicad_show_custom_rules_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 2\\)")
        add_test(NAME qicad_tool_custom_rules COMMAND qicad_tool validate ${rules_fixture})
        set(fp_table_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/fp-lib-table)
        add_test(NAME kicad_show_fp_lib_table COMMAND kicad_show ${fp_table_fixture})
        set_tests_properties(kicad_show_fp_lib_table PROPERTIES PASS_REGULAR_EXPRESSION
                             "type: \"Table\" \\(nested table\\)")
        add_test(NAME kicad_show_fp_lib_table_normalized COMMAND kicad_show --normalized ${fp_table_fixture})
        set_tests_properties(kicad_show_fp_lib_table_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\(name \"Connectors\"\\)\n +\\(type \"KiCad\"\\)")
        set(sym_table_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/sym-lib-table)
        add_test(NAME qicad_tool_lib_tables COMMAND qicad_tool validate ${fp_table_fixture} ${sym_table_fixture})
        add_test(NAME kicad_show_sym_lib_table COMMAND kicad_show ${sym_table_fixture})
        set_tests_properties(kicad_show_sym_lib_table PROPERTIES PASS_REGULAR_EXPRESSION "Library \"Unpacked\"")
        set(worksheet_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_wks)
        add_test(NAME kicad_show_worksheet COMMAND kicad_show ${worksheet_fixture})
        set_tests_properties(kicad_show_worksheet PROPERTIES PASS_REGULAR_EXPRESSION "Polygon with 2 contour\\(s\\)")
        add_test(NAME kicad_show_worksheet_normalized COMMAND kicad_show --normalized
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_wks)
        set_tests_properties(kicad_show_worksheet_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\(version 20231118\\)")
        add_test(NAME qicad_tool_worksheet COMMAND qicad_tool validate ${worksheet_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_wks)
        set(jobset_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_jobset)
        add_test(NAME kicad_show_jobset COMMAND kicad_show ${jobset_fixture})
        set_tests_properties(kicad_show_jobset PROPERTIES PASS_REGULAR_EXPRESSION
                             "runs: pcb_export_drill, pcb_export_gerbers")
        add_test(NAME kicad_show_jobset_normalized COMMAND kicad_show --normalized ${jobset_fixture})
        set_tests_properties(kicad_show_jobset_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\"format\": \"zip\"")
        add_test(NAME qicad_tool_jobset COMMAND qicad_tool validate ${jobset_fixture})
        set(dbl_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_dbl)
        add_test(NAME kicad_show_database_library COMMAND kicad_show ${dbl_fixture})
        set_tests_properties(kicad_show_database_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "Field \"Footprint\" from column \"Footprints\" \\(ignored")
        add_test(NAME kicad_show_database_library_normalized COMMAND kicad_show --normalized ${dbl_fixture})
        set_tests_properties(kicad_show_database_library_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"timeout_seconds\": 5")
        add_test(NAME qicad_tool_database_library COMMAND qicad_tool validate ${dbl_fixture})
        set(block_library_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_blocks)
        add_test(NAME kicad_show_design_block_library COMMAND kicad_show ${block_library_fixture})
        set_tests_properties(kicad_show_design_block_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"Alpha\" = \"listed after Author\"")
        add_test(NAME kicad_show_design_block_normalized COMMAND kicad_show --normalized
                 ${block_library_fixture}/Divider.kicad_block)
        set_tests_properties(kicad_show_design_block_normalized PROPERTIES PASS_REGULAR_EXPRESSION
                             "==> Divider.kicad_block/Divider.json <==")
        add_test(NAME qicad_tool_design_block_library COMMAND qicad_tool validate ${block_library_fixture}
                 ${block_library_fixture}/Header_Pins.kicad_block)
        set_tests_properties(qicad_tool_design_block_library PROPERTIES PASS_REGULAR_EXPRESSION
                             "OK \\(2 design block\\(s\\)\\)")
        add_test(NAME kicad_show_wrong_type COMMAND kicad_show ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_prl)
        set_tests_properties(kicad_show_wrong_type PROPERTIES WILL_FAIL TRUE)
    endif()
endif()
