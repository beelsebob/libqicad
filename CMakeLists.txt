cmake_minimum_required(VERSION 3.25)

# --- conda --------------------------------------------------------------------

# CMake searches the prefix above every bin directory on PATH, so an active
# conda environment lends its own harfbuzz, nlohmann_json and install_name_tool.
# Its include directory then also carries its own ICU headers, which shadow
# the ICU the library links against, and the link fails with missing
# versioned symbols (u_strToUpper_78 and so on).  Leave conda prefixes out of
# the search unless asked for.  Set before project() so that the toolchain
# programs it looks up are not taken from conda either.
option(QICAD_USE_CONDA "Let dependencies be found in conda environments on PATH" OFF)
if(NOT QICAD_USE_CONDA)
    set(qicad_conda_prefixes)
    foreach(var CONDA_PREFIX CONDA_PREFIX_1)
        if(DEFINED ENV{${var}})
            list(APPEND qicad_conda_prefixes "$ENV{${var}}")
        endif()
    endforeach()
    if(DEFINED ENV{CONDA_EXE})
        set(qicad_conda_exe "$ENV{CONDA_EXE}")
        cmake_path(GET qicad_conda_exe PARENT_PATH qicad_conda_bin)
        cmake_path(GET qicad_conda_bin PARENT_PATH qicad_conda_root)
        list(APPEND qicad_conda_prefixes "${qicad_conda_root}")
    endif()
    # Any other environment on PATH: a bin directory beside conda-meta.
    set(qicad_path "$ENV{PATH}")
    if(NOT WIN32)
        string(REPLACE ":" ";" qicad_path "${qicad_path}")
    endif()
    foreach(dir IN LISTS qicad_path)
        cmake_path(GET dir PARENT_PATH qicad_parent)
        if(qicad_parent AND IS_DIRECTORY "${qicad_parent}/conda-meta")
            list(APPEND qicad_conda_prefixes "${qicad_parent}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES qicad_conda_prefixes)
    if(qicad_conda_prefixes)
        # Prefixes for packages and libraries; their program directories,
        # which find_program takes straight from PATH, for programs.
        list(APPEND CMAKE_IGNORE_PREFIX_PATH ${qicad_conda_prefixes})
        foreach(prefix IN LISTS qicad_conda_prefixes)
            list(APPEND CMAKE_IGNORE_PATH
                "${prefix}/bin" "${prefix}/Library/bin" "${prefix}/Scripts")
        endforeach()
        list(JOIN qicad_conda_prefixes ", " qicad_conda_list)
        message(STATUS "qicad: not searching conda prefixes ${qicad_conda_list} "
            "(set QICAD_USE_CONDA=ON to use them)")
    endif()
endif()

project(qicad
    VERSION 0.1.0
    DESCRIPTION "Clean-room C++23 library for reading and writing KiCad project files"
    LANGUAGES CXX)

# --- build type ---------------------------------------------------------------

# With no build type the library would be compiled without optimisation, which
# is neither what is shipped nor convenient to debug, and takes the tests
# several times as long.
get_property(qicad_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(PROJECT_IS_TOP_LEVEL AND NOT qicad_multi_config AND NOT CMAKE_BUILD_TYPE)
    message(STATUS "qicad: no build type given, so building Release")
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel" FORCE)
endif()

# --- Homebrew upgrades --------------------------------------------------------

# Homebrew's pkg-config files name a package's versioned keg
# (/opt/homebrew/Cellar/NAME/VERSION), which `brew upgrade` deletes, and
# pkg_check_modules() keeps what it found in the cache.  Forget a module whose
# library is gone, so that configuring again finds the new one.
get_cmake_property(qicad_cached CACHE_VARIABLES)
foreach(qicad_checked IN LISTS qicad_cached)
    if(qicad_checked MATCHES "^__pkg_config_checked_(.+)$")
        set(qicad_module "${CMAKE_MATCH_1}")
        set(qicad_stale FALSE)
        set(qicad_found)
        foreach(qicad_variable IN LISTS qicad_cached)
            string(FIND "${qicad_variable}" "pkgcfg_lib_${qicad_module}_" qicad_at)
            if(qicad_at EQUAL 0)
                list(APPEND qicad_found "${qicad_variable}")
                if(NOT EXISTS "$CACHE{${qicad_variable}}")
                    set(qicad_stale TRUE)
                endif()
            endif()
        endforeach()
        if(qicad_stale)
            message(STATUS "qicad: ${qicad_module}'s library has gone (a Homebrew upgrade?), so it is looked for again")
            unset(${qicad_checked} CACHE)
            foreach(qicad_variable IN LISTS qicad_found)
                unset(${qicad_variable} CACHE)
            endforeach()
        endif()
    endif()
endforeach()

# Links an imported target through Homebrew's stable /opt/homebrew/opt/NAME
# rather than the versioned keg pkg-config names, so that a build keeps
# linking after `brew upgrade` without configuring again.
function(qicad_stable_homebrew_paths target)
    foreach(property INTERFACE_LINK_LIBRARIES INTERFACE_INCLUDE_DIRECTORIES INTERFACE_LINK_DIRECTORIES)
        get_target_property(values ${target} ${property})
        if(NOT values)
            continue()
        endif()
        set(stable)
        foreach(value IN LISTS values)
            # The match is read in an if() of its own: within one, ${...}
            # is expanded before the match is made.
            if(value MATCHES "^(.*)/Cellar/([^/]+)/[^/]+(/.*)?$")
                set(opt "${CMAKE_MATCH_1}/opt/${CMAKE_MATCH_2}")
                if(EXISTS "${opt}")
                    set(value "${opt}${CMAKE_MATCH_3}")
                endif()
            endif()
            list(APPEND stable "${value}")
        endforeach()
        set_target_properties(${target} PROPERTIES ${property} "${stable}")
    endforeach()
endfunction()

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
option(QICAD_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(QICAD_FETCH_JSON "Download nlohmann_json if it is not installed" ON)
option(QICAD_WITH_JPEG "Read JPEG image resolution with libjpeg (schematic image-scale upgrades)" ON)
option(QICAD_WITH_FONTS "Measure outline-font text with FreeType, HarfBuzz and Fontconfig" ON)

# What calls the continuations given to startJob() (QiCad/EventLoop.hpp).  The
# system's own where it has one; elsewhere there is none to assume.
if(APPLE)
    set(qicad_default_event_loop COCOA)
elseif(WIN32)
    set(qicad_default_event_loop WIN32)
else()
    set(qicad_default_event_loop NONE)
endif()
set(QICAD_EVENT_LOOP ${qicad_default_event_loop} CACHE STRING
    "The event loop that calls startJob()'s continuations: NONE, COCOA, WIN32 or GLIB")
set_property(CACHE QICAD_EVENT_LOOP PROPERTY STRINGS NONE COCOA WIN32 GLIB)
if(NOT QICAD_EVENT_LOOP MATCHES "^(NONE|COCOA|WIN32|GLIB)$")
    message(FATAL_ERROR "qicad: QICAD_EVENT_LOOP is ${QICAD_EVENT_LOOP}, not NONE, COCOA, WIN32 or GLIB")
elseif(QICAD_EVENT_LOOP STREQUAL "COCOA" AND NOT APPLE)
    message(FATAL_ERROR "qicad: QICAD_EVENT_LOOP=COCOA needs an Apple system")
elseif(QICAD_EVENT_LOOP STREQUAL "WIN32" AND NOT WIN32)
    message(FATAL_ERROR "qicad: QICAD_EVENT_LOOP=WIN32 needs Windows")
endif()

# --- dependencies -------------------------------------------------------------

# vcpkg's own pkg-config, when it is installed: Windows has no other.
if(WIN32 AND VCPKG_INSTALLED_DIR AND NOT PKG_CONFIG_EXECUTABLE)
    foreach(triplet ${VCPKG_HOST_TRIPLET} ${VCPKG_TARGET_TRIPLET})
        set(qicad_pkgconf "${VCPKG_INSTALLED_DIR}/${triplet}/tools/pkgconf/pkgconf.exe")
        if(EXISTS "${qicad_pkgconf}")
            set(PKG_CONFIG_EXECUTABLE "${qicad_pkgconf}" CACHE FILEPATH "pkg-config executable")
            break()
        endif()
    endforeach()
endif()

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
        qicad_stable_homebrew_paths(PkgConfig::harfbuzz)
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
qicad_stable_homebrew_paths(PkgConfig::libgit2)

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

# The symbol index (SymbolLibrary::generateSymbolIndex): SQLite, which macOS
# and most Linux distributions ship.
find_package(SQLite3 REQUIRED)
# CMake 4.1 renamed the target.
if(TARGET SQLite3::SQLite3)
    set(QICAD_SQLITE_TARGET SQLite3::SQLite3)
else()
    set(QICAD_SQLITE_TARGET SQLite::SQLite3)
endif()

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
    src/BoardKeptRules.cpp
    src/BoardItemRules.cpp
    src/BoardPadRules.cpp
    src/BoardPhysicalRules.cpp
    src/BoardDrawing.cpp
    src/BoardDrill.cpp
    src/BoardGerber.cpp
    src/BoardLayerShapes.cpp
    src/BoardLayers.cpp
    src/BoardAllItems.cpp
    src/BoardSpace.cpp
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
    src/BoardObstacles.cpp
    src/BoardPdf.cpp
    src/BoardPng.cpp
    src/BoardPostScript.cpp
    src/BoardQueries.cpp
    src/BoardReader.cpp
    src/BoardSilkscreenRules.cpp
    src/BoardSpatialIndex.cpp
    src/BoardSettings.cpp
    src/BoardStandaloneRules.cpp
    src/BoardSvg.cpp
    src/BoardText.cpp
    src/BoardTraces.cpp
    src/BoardWriter.cpp
    src/BusEditing.cpp
    src/BusGroups.cpp
    src/BusPath.cpp
    src/BusVias.cpp
    src/Bounds.cpp
    src/Calculator.cpp
    src/Repository.cpp
    src/ComponentClasses.cpp
    src/CustomRulesConversion.cpp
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
    src/ComponentProperties.cpp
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
    src/BoardAssembly.cpp
    src/FootprintPadIterator.cpp
    src/LibraryTable.cpp
    src/LibraryInstall.cpp
    src/LibraryManager.cpp
    src/LibraryPaths.cpp
    src/SymbolFilter.cpp
    src/SymbolIndex.cpp
    src/SymbolLibraries.cpp
    src/SymbolParity.cpp
    src/Detail/BoardImages.cpp
    src/Detail/Colours.cpp
    src/Detail/EmbeddedData.cpp
    src/Detail/QiCadMetadata.cpp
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
    src/Detail/EventLoop.cpp
    src/Detail/EventLoopCocoa.cpp
    src/Detail/EventLoopGlib.cpp
    src/Detail/EventLoopWin32.cpp
    src/Detail/ThreadPool.cpp
    src/Detail/Unicode.cpp
    src/Detail/Writer.cpp
    src/IO.cpp
    src/Jobset.cpp
    src/LocalStateReader.cpp
    src/LocalStateWriter.cpp
    src/Modification.cpp
    src/FootprintModification.cpp
    src/FootprintChildModification.cpp
    src/SchematicFieldModification.cpp
    src/BoardSchematicUpdate.cpp
    src/FootprintPlacement.cpp
    src/SchematicBoardUpdate.cpp
    src/BoardItemModification.cpp
    src/TextFilter.cpp
    src/ProjectReader.cpp
    src/ProjectWriter.cpp
    src/QrCode.cpp
    src/Autosave.cpp
    src/ProjectContext.cpp
    src/ProjectSheets.cpp
    src/SchematicAnnotation.cpp
    src/SchematicPageNumbers.cpp
    src/SchematicEditing.cpp
    src/SymbolModification.cpp
    src/SchematicItemModification.cpp
    src/SchematicHierarchy.cpp
    src/SchematicJobs.cpp
    src/SchematicNetlist.cpp
    src/NetlistWriters.cpp
    src/SpiceModels.cpp
    src/SpiceNetlist.cpp
    src/SpiceExpansion.cpp
    src/FootprintChecker.cpp
    src/SchematicQueries.cpp
    src/SchematicReader.cpp
    src/SchematicSettings.cpp
    src/SchematicText.cpp
    src/SchematicConversion.cpp
    src/SchematicUpgrade.cpp
    src/SchematicWriter.cpp
    src/Scene3d.cpp
    src/SettingLabels.cpp
    src/Settings.cpp
    src/SettingsConversion.cpp
    src/SExpression.cpp
    src/Unrecognized.cpp
    src/SymbolChecker.cpp
    src/SymbolLibraryDirectory.cpp
    src/TrackBus.cpp
    src/TrackRouting.cpp
    src/UUID.cpp
    src/ViaRoom.cpp
    src/WireField.cpp
    src/WireRouter.cpp
    src/Worksheet.cpp
    src/WorksheetDrawing.cpp
    src/ZoneFilling.cpp
    src/ZoneIterator.cpp)

# Routing is done as a pointer moves, which unoptimised it is far too slow for:
# a debug build has it optimised all the same.
if(NOT MSVC)
    set_source_files_properties(src/BusEditing.cpp src/BusGroups.cpp src/BusPath.cpp src/BusVias.cpp src/TrackBus.cpp src/TrackRouting.cpp src/ViaRoom.cpp src/WireField.cpp src/WireRouter.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

# The fonts compiled into the library: FontR4, the default, and Inductance.
if(QICAD_WITH_FONTS)
    foreach(qicad_font IN ITEMS FontR4:fontR4 Inductance:inductanceFont)
        string(REPLACE ":" ";" qicad_font "${qicad_font}")
        list(GET qicad_font 0 qicad_font_file)
        list(GET qicad_font 1 qicad_font_symbol)
        set(qicad_font_input ${CMAKE_CURRENT_SOURCE_DIR}/src/Fonts/${qicad_font_file}.otf)
        set(qicad_font_source ${CMAKE_CURRENT_BINARY_DIR}/EmbeddedFont${qicad_font_file}.cpp)
        add_custom_command(OUTPUT ${qicad_font_source}
            COMMAND ${CMAKE_COMMAND} -DINPUT=${qicad_font_input} -DOUTPUT=${qicad_font_source} -DSYMBOL=${qicad_font_symbol}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
            DEPENDS ${qicad_font_input} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
            VERBATIM)
        target_sources(qicad PRIVATE ${qicad_font_source})
    endforeach()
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

target_link_libraries(qicad PUBLIC nlohmann_json::nlohmann_json PRIVATE PNG::PNG ZLIB::ZLIB ICU::uc PkgConfig::libgit2 CURL::libcurl LibArchive::LibArchive ${QICAD_SQLITE_TARGET} Threads::Threads)
if(APPLE)
    # The application's bundle identifier (LibraryManager::processIdentifier).
    target_link_libraries(qicad PRIVATE "-framework CoreFoundation")
endif()
target_compile_definitions(qicad PRIVATE QICAD_VERSION="${PROJECT_VERSION}")
# Public, as what the headers declare depends on it.
target_compile_definitions(qicad PUBLIC QICAD_EVENT_LOOP=QICAD_EVENT_LOOP_${QICAD_EVENT_LOOP})
if(QICAD_EVENT_LOOP STREQUAL "GLIB")
    pkg_check_modules(glib REQUIRED IMPORTED_TARGET glib-2.0>=2.32)
    qicad_stable_homebrew_paths(PkgConfig::glib)
    target_link_libraries(qicad PRIVATE PkgConfig::glib)
elseif(QICAD_EVENT_LOOP STREQUAL "WIN32")
    target_link_libraries(qicad PRIVATE user32)
endif()
if(QICAD_WITH_JPEG)
    target_link_libraries(qicad PRIVATE JPEG::JPEG)
    target_compile_definitions(qicad PRIVATE QICAD_WITH_JPEG=1)
endif()
if(QICAD_WITH_FONTS)
    target_link_libraries(qicad PRIVATE Freetype::Freetype Fontconfig::Fontconfig ${QICAD_HARFBUZZ_TARGET})
    target_compile_definitions(qicad PRIVATE QICAD_WITH_FONTS=1)
endif()

# GCC fuses a multiplication and an addition even across statements, where the
# processor can (every ARM one), so that the same calculation made in two
# places can differ in its last bit, and points that should be equal are not.
# Only within an expression, as Clang does.  Public, as much of the geometry is
# templates, compiled into what uses it.
target_compile_options(qicad PUBLIC $<$<CXX_COMPILER_ID:GNU>:-ffp-contract=on>)
# Visual C++ does so only when asked; without it, iterations such as those for
# reflowed solder are much slower on ARM64.
target_compile_options(qicad PUBLIC $<$<CXX_COMPILER_ID:MSVC>:/fp:contract>)

function(qicad_set_warnings target)
    if(MSVC)
        # The source is UTF-8.  C4611 warns of every setjmp in C++; libpng and
        # libjpeg need it.  C4459 warns of a local variable with the name of
        # anything global, and C4127 of constants in templates' conditions.
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /wd4611 /wd4459 /wd4127)
        target_compile_definitions(${target} PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
        if(QICAD_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                 -Wsign-conversion -Wnon-virtual-dtor)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # GCC's -Wmissing-field-initializers, unlike Clang's, objects to
            # designated initializers that leave members to their defaults.
            # Its notes on how GCC 10.1 changed the passing of arguments on
            # ARM (-Wpsabi) matter only when linking with code from an older
            # compiler.
            target_compile_options(${target} PRIVATE -Wno-missing-field-initializers -Wno-psabi)
        endif()
        if(QICAD_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
            if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
                # What these say depends on what the optimiser inlined, and so
                # on GCC's version, and is often mistaken: worth reading, but
                # not worth failing a build.
                target_compile_options(${target} PRIVATE
                    -Wno-error=array-bounds -Wno-error=dangling-pointer -Wno-error=maybe-uninitialized
                    -Wno-error=restrict -Wno-error=stringop-overflow -Wno-error=stringop-overread)
            endif()
        endif()
    endif()
endfunction()

qicad_set_warnings(qicad)

# A program that gives the library paths as text, as these do, needs the process's
# code page to be UTF-8 on Windows, where only its manifest can make it so.
function(qicad_set_manifest target)
    if(MSVC)
        target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/Tools/Windows.manifest)
    endif()
endfunction()

# --- install ------------------------------------------------------------------

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS qicad EXPORT qicadTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/QiCad DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE ACKNOWLEDGEMENTS DESTINATION ${CMAKE_INSTALL_DOCDIR})

# The vendors' assembly profiles (docs/Assembly Profile Format.md), in the
# architecture-independent data directory beside the libraries' prefix; the
# library looks them up there by name.
set(QICAD_ASSEMBLY_PROFILES_DIR ${CMAKE_INSTALL_DATADIR}/qicad/AssemblyProfiles)
install(DIRECTORY Data/AssemblyProfiles/ DESTINATION ${QICAD_ASSEMBLY_PROFILES_DIR} FILES_MATCHING PATTERN "*.json")
target_compile_definitions(qicad PRIVATE QICAD_ASSEMBLY_PROFILES_DIR="${CMAKE_INSTALL_FULL_DATADIR}/qicad/AssemblyProfiles")
install(EXPORT qicadTargets
    NAMESPACE qicad::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad)

configure_package_config_file(cmake/qicadConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad
    PATH_VARS QICAD_ASSEMBLY_PROFILES_DIR)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/qicadConfigVersion.cmake
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/qicadConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qicad)

# --- documentation ------------------------------------------------------------

# The `docs` target, when Doxygen is installed.
if(PROJECT_IS_TOP_LEVEL)
    include(cmake/Documentation.cmake)
endif()

# --- tool and tests -----------------------------------------------------------

if(QICAD_BUILD_TOOLS)
    # The command-line tool, qicad (its target named apart from the library's).
    add_executable(qicad_tool Tools/QiCadTool.cpp Tools/SettingsMenu.cpp Tools/Terminal.cpp Tools/FootprintAssigner.cpp)
    set_target_properties(qicad_tool PROPERTIES OUTPUT_NAME qicad)
    if(MSVC)
        # It has more sections than an object file may usually have.
        set_source_files_properties(Tools/QiCadTool.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
    endif()
    target_link_libraries(qicad_tool PRIVATE qicad::qicad)
    qicad_set_warnings(qicad_tool)
    qicad_set_manifest(qicad_tool)

    add_executable(kicad_show Tools/KiCadShow.cpp)
    target_link_libraries(kicad_show PRIVATE qicad::qicad)
    qicad_set_warnings(kicad_show)
    qicad_set_manifest(kicad_show)

    # The logger is internal; the tools reach it directly.
    target_include_directories(qicad_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_include_directories(kicad_show PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(WIN32)
        # With the DLLs they need, which Windows looks for beside them, but for
        # its own.
        if(POLICY CMP0207)
            cmake_policy(SET CMP0207 NEW)  # Paths are matched with forward slashes.
        endif()
        install(TARGETS kicad_show qicad_tool
            RUNTIME_DEPENDENCY_SET qicad_dependencies
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(RUNTIME_DEPENDENCY_SET qicad_dependencies
            PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
            POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]"
            DIRECTORIES $<TARGET_FILE_DIR:qicad_tool>
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    else()
        install(TARGETS kicad_show qicad_tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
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
        # Assembly files: a profile by path, and by name from QICAD_ASSEMBLY_PROFILES.
        set(assembly_profiles ${CMAKE_CURRENT_SOURCE_DIR}/Data/AssemblyProfiles)
        add_test(NAME qicad_tool_export_bom COMMAND qicad_tool exportBom --profile ${assembly_profiles}/pcbway.json ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/assembly)
        set_tests_properties(qicad_tool_export_bom PROPERTIES PASS_REGULAR_EXPRESSION "full-bom\\.csv \\(PCBWay\\)")
        add_test(NAME qicad_tool_export_placement COMMAND qicad_tool exportPlacement --profile jlcpcb ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/assembly)
        set_tests_properties(qicad_tool_export_placement PROPERTIES PASS_REGULAR_EXPRESSION "full-cpl\\.csv \\(JLCPCB\\)"
                             ENVIRONMENT "QICAD_ASSEMBLY_PROFILES=${assembly_profiles}")
        add_test(NAME qicad_tool_export_placement_unknown COMMAND qicad_tool exportPlacement --profile nobody ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/assembly)
        set_tests_properties(qicad_tool_export_placement_unknown PROPERTIES PASS_REGULAR_EXPRESSION "no assembly profile named \"nobody\" \\(there are bittele, [^\n]*seeedFusion\\)"
                             ENVIRONMENT "QICAD_ASSEMBLY_PROFILES=${assembly_profiles}")
        add_test(NAME qicad_tool_export_bom_no_profile COMMAND qicad_tool exportBom ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/assembly)
        set_tests_properties(qicad_tool_export_bom_no_profile PROPERTIES PASS_REGULAR_EXPRESSION "--profile is required")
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
        # The custom rules beside a board set its mask's and paste's openings: a
        # 1 × 2 mm pad's opening 0.23 mm wider each side, its aperture 0.17 narrower.
        set(mask_rules_board ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/mask_rules.kicad_pcb)
        set(mask_rules_out ${CMAKE_CURRENT_BINARY_DIR}/mask_rules)
        add_test(NAME qicad_tool_export_gerbers_rules COMMAND qicad_tool exportGerbers ${mask_rules_board} ${mask_rules_out})
        add_test(NAME qicad_tool_export_gerbers_rules_mask COMMAND ${CMAKE_COMMAND} -E cat ${mask_rules_out}/mask_rules-F_Mask.gts)
        set_tests_properties(qicad_tool_export_gerbers_rules_mask PROPERTIES PASS_REGULAR_EXPRESSION "X927000Y-1100000D01")
        add_test(NAME qicad_tool_export_gerbers_rules_paste COMMAND ${CMAKE_COMMAND} -E cat ${mask_rules_out}/mask_rules-F_Paste.gtp)
        set_tests_properties(qicad_tool_export_gerbers_rules_paste PROPERTIES PASS_REGULAR_EXPRESSION "R,0\\.66X1\\.66")
        set_tests_properties(qicad_tool_export_gerbers_rules PROPERTIES FIXTURES_SETUP gerbers_rules)
        set_tests_properties(qicad_tool_export_gerbers_rules_mask qicad_tool_export_gerbers_rules_paste PROPERTIES FIXTURES_REQUIRED gerbers_rules)
        add_test(NAME qicad_tool_export_step_rules COMMAND qicad_tool exportStep --board-only ${mask_rules_board} ${CMAKE_CURRENT_BINARY_DIR}/mask_rules.step)
        set_tests_properties(qicad_tool_export_step_rules PROPERTIES FIXTURES_SETUP step_rules)
        add_test(NAME qicad_tool_export_step_rules_written COMMAND ${CMAKE_COMMAND} -E cat ${CMAKE_CURRENT_BINARY_DIR}/mask_rules.step)
        set_tests_properties(qicad_tool_export_step_rules_written PROPERTIES FIXTURES_REQUIRED step_rules PASS_REGULAR_EXPRESSION
                             "\\(9\\.27,-11\\.,.*\\(9\\.670*[0-9]?,")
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
            # `dense` has vias, tracks, zones and pads of one net crossing at odd angles
            # on every layer, a via close beside a backdrill, and silkscreen digits whose
            # strokes' offsets stop.  Keep the boards small:
            # FreeCAD's booleans take minutes over a few thousand faces.
            foreach(board twoLayer backdrills stackedVias dense countersinks edgeLands)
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
                    # FreeCAD's booleans run on several cores, so fewer at once under `ctest -j`.
                    set_tests_properties(freecad_check_${name} PROPERTIES LABELS freecad FIXTURES_REQUIRED freecad_${name}
                                         PASS_REGULAR_EXPRESSION "RESULT pass" TIMEOUT 1800 PROCESSORS 2)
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
        add_test(NAME qicad_tool_export_pdf_no_rats_nest COMMAND qicad_tool exportPdf --no-rats-nest ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/copper_no_rats_nest.pdf)
        set_tests_properties(qicad_tool_export_pdf_no_rats_nest PROPERTIES PASS_REGULAR_EXPRESSION "\\(2 page\\(s\\)\\)")
        add_test(NAME qicad_tool_export_pdf_timing COMMAND qicad_tool --timing exportPdf --refill-zones ${board_fixture}
                 ${CMAKE_CURRENT_BINARY_DIR}/copper_timing.pdf)
        set_tests_properties(qicad_tool_export_pdf_timing PROPERTIES PASS_REGULAR_EXPRESSION
                             "Z INFO  \\[timing\\] +[0-9]+\\.[0-9] ms  fill zones")
        add_test(NAME qicad_tool_timing_validate COMMAND qicad_tool --timing validate ${board_fixture})
        set_tests_properties(qicad_tool_timing_validate PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[timing\\] +[0-9]+\\.[0-9] ms  read .*\\[timing\\] +[0-9]+\\.[0-9] ms  total")
        # Being the tool's option, it is no command's: after one it is not an option.
        add_test(NAME qicad_tool_timing_after_command COMMAND qicad_tool validate --timing ${board_fixture})
        set_tests_properties(qicad_tool_timing_after_command PROPERTIES PASS_REGULAR_EXPRESSION "--timing goes before the command")
        add_test(NAME qicad_tool_timing_after_export COMMAND qicad_tool exportPdf --timing ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/copper_timing.pdf)
        set_tests_properties(qicad_tool_timing_after_export PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad ... exportPdf \\[OPTIONS\\] ")
        add_test(NAME qicad_tool_timing_alone COMMAND qicad_tool --timing)
        set_tests_properties(qicad_tool_timing_alone PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad \\[OPTIONS\\] COMMAND")
        # `roundtrip` is not listed, but says what it takes when misused.
        add_test(NAME qicad_tool_roundtrip_hidden COMMAND qicad_tool)
        set_tests_properties(qicad_tool_roundtrip_hidden PROPERTIES PASS_REGULAR_EXPRESSION "  -T, --timing  .*\n  annotate  .*\n  validate  " FAIL_REGULAR_EXPRESSION "roundtrip")
        add_test(NAME qicad_tool_roundtrip_usage COMMAND qicad_tool roundtrip)
        set_tests_properties(qicad_tool_roundtrip_usage PROPERTIES PASS_REGULAR_EXPRESSION "^usage: qicad ... roundtrip INPUT OUTPUT\n$")
        # Help is for the asking, so on success, by its own exit status; not for a command there is not.
        add_test(NAME qicad_tool_help COMMAND qicad_tool --help)
        add_test(NAME qicad_tool_help_command COMMAND qicad_tool exportGltf --help)
        add_test(NAME qicad_tool_help_short COMMAND qicad_tool validate -h)
        add_test(NAME qicad_tool_help_mark COMMAND qicad_tool -?)
        add_test(NAME qicad_tool_help_command_mark COMMAND qicad_tool validate -?)
        add_test(NAME qicad_tool_help_unknown COMMAND qicad_tool nothing --help)
        set_tests_properties(qicad_tool_help_unknown PROPERTIES WILL_FAIL TRUE)
        add_test(NAME qicad_tool_help_text COMMAND qicad_tool annotate -h)
        set_tests_properties(qicad_tool_help_text PROPERTIES PASS_REGULAR_EXPRESSION "^usage: qicad ... annotate \\[OPTIONS\\] .*\n\noptions:\n  -a, --after N  .*\n      --sheet PATH  " FAIL_REGULAR_EXPRESSION "exportPdf")
        # --verbose is the tool's, as --timing is: no command's, and no command's options are the tool's.
        add_test(NAME qicad_tool_verbose_after_command COMMAND qicad_tool updateBoard -rv ${board_fixture})
        set_tests_properties(qicad_tool_verbose_after_command PROPERTIES PASS_REGULAR_EXPRESSION "qicad updateBoard: --verbose goes before the command\nusage: qicad")
        add_test(NAME qicad_tool_option_before_command COMMAND qicad_tool -vz validate ${board_fixture})
        set_tests_properties(qicad_tool_option_before_command PROPERTIES PASS_REGULAR_EXPRESSION "qicad: --refill-zones is not an option that goes before the command\nusage: qicad")
        # Which checks did not run is logged under --verbose, and only then.
        foreach(kind board schematic)
            if(kind STREQUAL "board")
                set(verbose_input ${board_fixture})
                set(verbose_logger drc)
            else()
                set(verbose_input ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation/demo.kicad_sch)
                set(verbose_logger erc)
            endif()
            add_test(NAME qicad_tool_verbose_check_${kind} COMMAND qicad_tool -v check ${verbose_input})
            set_tests_properties(qicad_tool_verbose_check_${kind} PROPERTIES PASS_REGULAR_EXPRESSION "DEBUG \\[${verbose_logger}\\] +[^\n]*: not run: ")
            add_test(NAME qicad_tool_quiet_check_${kind} COMMAND qicad_tool check ${verbose_input})
            set_tests_properties(qicad_tool_quiet_check_${kind} PROPERTIES PASS_REGULAR_EXPRESSION "checks run" FAIL_REGULAR_EXPRESSION "not run: ")
        endforeach()
        # So are --lenient and --dry-run, which a command that cannot keep to it refuses.
        add_test(NAME qicad_tool_lenient_after_command COMMAND qicad_tool validate ${board_fixture} --lenient)
        set_tests_properties(qicad_tool_lenient_after_command PROPERTIES PASS_REGULAR_EXPRESSION "qicad validate: --lenient goes before the command\nusage: qicad")
        add_test(NAME qicad_tool_dry_run_after_command COMMAND qicad_tool annotate -n ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation/demo.kicad_sch)
        set_tests_properties(qicad_tool_dry_run_after_command PROPERTIES PASS_REGULAR_EXPRESSION "qicad annotate: --dry-run goes before the command\nusage: qicad")
        add_test(NAME qicad_tool_dry_run_export COMMAND qicad_tool -n exportPdf ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/dry_run.pdf)
        set_tests_properties(qicad_tool_dry_run_export PROPERTIES PASS_REGULAR_EXPRESSION "qicad exportPdf: this command has no dry run")
        add_test(NAME qicad_tool_dry_run_interact COMMAND qicad_tool -n boardSetting interact ${board_fixture})
        set_tests_properties(qicad_tool_dry_run_interact PROPERTIES PASS_REGULAR_EXPRESSION "interact has no dry run")
        # One-letter options: shared ones, a command's own, and the tool's.
        add_test(NAME qicad_tool_short_timing COMMAND qicad_tool -lT exportPdf -zc ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/copper_short.pdf)
        set_tests_properties(qicad_tool_short_timing PROPERTIES PASS_REGULAR_EXPRESSION "\\[timing\\] +[0-9]+\\.[0-9] ms  fill zones")
        add_test(NAME qicad_tool_short_values COMMAND qicad_tool exportDrill -u furlongs ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/drill)
        set_tests_properties(qicad_tool_short_values PROPERTIES PASS_REGULAR_EXPRESSION "-f, --format FORMAT .*-R, --report-path FILE .*-u, --units mm.in ")
        # Together, the last with a value; a value is not run on, but for -D, whose must be.
        add_test(NAME qicad_tool_short_together COMMAND qicad_tool exportDrill -myu furlongs ${board_fixture} ${CMAKE_CURRENT_BINARY_DIR}/drill)
        set_tests_properties(qicad_tool_short_together PROPERTIES PASS_REGULAR_EXPRESSION "^usage: qicad")
        add_test(NAME qicad_tool_short_together_value COMMAND qicad_tool check -ak 9 ${board_fixture})
        set_tests_properties(qicad_tool_short_together_value PROPERTIES PASS_REGULAR_EXPRESSION "--kicad takes 10 or 11, not 9\n")
        add_test(NAME qicad_tool_short_together_unknown COMMAND qicad_tool check -ab ${board_fixture})
        set_tests_properties(qicad_tool_short_together_unknown PROPERTIES PASS_REGULAR_EXPRESSION "check: -b \\(in -ab\\) is not an option of this command\n")
        add_test(NAME qicad_tool_short_run_on COMMAND qicad_tool check -pfull.kicad_pro ${board_fixture})
        set_tests_properties(qicad_tool_short_run_on PROPERTIES PASS_REGULAR_EXPRESSION "check: -p \\(in -pfull.kicad_pro\\) takes its value as the next argument")
        add_test(NAME qicad_tool_short_var COMMAND qicad_tool check -D=x ${board_fixture})
        set_tests_properties(qicad_tool_short_var PROPERTIES PASS_REGULAR_EXPRESSION "--var takes NAME=VALUE, not =x\n")
        add_test(NAME qicad_tool_short_var_models COMMAND qicad_tool exportStep -HDFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/Models
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Step/throughHole.kicad_pcb ${CMAKE_CURRENT_BINARY_DIR}/short_var.step)
        set_tests_properties(qicad_tool_short_var_models PROPERTIES PASS_REGULAR_EXPRESSION "-> .*short_var\\.step"
                             FAIL_REGULAR_EXPRESSION "was not found")
        add_test(NAME qicad_tool_short_var_apart COMMAND qicad_tool check -D NAME=x ${board_fixture})
        set_tests_properties(qicad_tool_short_var_apart PROPERTIES PASS_REGULAR_EXPRESSION "check: -D takes NAME=VALUE straight after it: -DNAME=VALUE\n")
        add_test(NAME qicad_tool_short_to COMMAND qicad_tool -n downgrade -ft 9 ${board_fixture})
        set_tests_properties(qicad_tool_short_to PROPERTIES PASS_REGULAR_EXPRESSION "--to takes a KiCad major version .*, not 9\n")
        add_test(NAME qicad_tool_short_quirk COMMAND qicad_tool check -q nonsense ${board_fixture})
        set_tests_properties(qicad_tool_short_quirk PROPERTIES PASS_REGULAR_EXPRESSION "nonsense is not one of KiCad's quirks\n")
        # An option's value is taken as it is, even when it looks like an option.
        add_test(NAME qicad_tool_short_as_value COMMAND qicad_tool check -k -n ${board_fixture})
        set_tests_properties(qicad_tool_short_as_value PROPERTIES PASS_REGULAR_EXPRESSION "--kicad takes 10 or 11, not -n\n")
        # No command takes -b yet: it is kept for a board.
        add_test(NAME qicad_tool_short_unknown COMMAND qicad_tool check -b ${board_fixture})
        set_tests_properties(qicad_tool_short_unknown PROPERTIES PASS_REGULAR_EXPRESSION "qicad check: -b is not an option of this command\nusage: qicad")
        add_test(NAME qicad_tool_short_not_here COMMAND qicad_tool check -s style.json ${board_fixture})
        set_tests_properties(qicad_tool_short_not_here PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad check: --stylesheet is not an option of this command\nusage: qicad")
        add_test(NAME qicad_tool_short_gltf_usage COMMAND qicad_tool exportGltf)
        set_tests_properties(qicad_tool_short_gltf_usage PROPERTIES PASS_REGULAR_EXPRESSION "-B, --board-only .*-e, --max-error MM .*-s, --stylesheet FILE .*-DNAME=VALUE, --var NAME=VALUE ")
        # `annotate` writes in place, so it has a copy of its fixture, made afresh each time.
        set(annotation_fixture ${CMAKE_CURRENT_BINARY_DIR}/annotation)
        add_test(NAME qicad_tool_annotate_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation
                 ${annotation_fixture})
        set_tests_properties(qicad_tool_annotate_copy PROPERTIES FIXTURES_SETUP annotation)
        add_test(NAME qicad_tool_annotate_dry_run COMMAND qicad_tool --dry-run annotate ${annotation_fixture}/demo.kicad_sch)
        # The project's R1, R2 and R5 were given before, and it does not reuse them.
        add_test(NAME qicad_tool_annotate COMMAND qicad_tool annotate ${annotation_fixture}/demo.kicad_sch)
        # Only once everything is written, its history included, is there nothing to do.
        add_test(NAME qicad_tool_annotate_again COMMAND qicad_tool annotate ${annotation_fixture}/demo.kicad_sch)
        add_test(NAME qicad_tool_annotate_clear COMMAND qicad_tool annotate --clear --sheet /Right/ ${annotation_fixture}/demo.kicad_sch)
        # U1 and U2 are not given again either, though no symbol has U2 now.
        add_test(NAME qicad_tool_annotate_after_clear COMMAND qicad_tool annotate ${annotation_fixture}/demo.kicad_sch)
        add_test(NAME qicad_tool_annotate_reset COMMAND qicad_tool annotate --reset --reuse --sort y --numbering sheet-x100
                 ${annotation_fixture}/demo.kicad_sch)
        set(annotated_root "demo.kicad_sch: \\(50.80, 50.80\\) on /: R. -> R3\n")
        set(annotated_left "demo.kicad_sch: \\(25.40, 25.40\\) on /Left/: R. -> R4\ndemo.kicad_sch: \\(50.80, 25.40\\) on /Left/: U.A -> U1A\ndemo.kicad_sch: \\(50.80, 50.80\\) on /Left/: U.B -> U1B\n")
        set(annotated_right "demo.kicad_sch: \\(25.40, 25.40\\) on /Right/: R. -> R6\ndemo.kicad_sch: \\(50.80, 25.40\\) on /Right/: U.A -> U2A\ndemo.kicad_sch: \\(50.80, 50.80\\) on /Right/: U.B -> U2B\n")
        set_tests_properties(qicad_tool_annotate_dry_run PROPERTIES PASS_REGULAR_EXPRESSION
                             "${annotated_root}${annotated_left}${annotated_right}demo.kicad_sch: 7 reference\\(s\\) changed, 0 problem\\(s\\). dry run, nothing written")
        set_tests_properties(qicad_tool_annotate PROPERTIES DEPENDS qicad_tool_annotate_dry_run PASS_REGULAR_EXPRESSION
                             "${annotated_root}${annotated_left}${annotated_right}demo.kicad_sch: 7 reference\\(s\\) changed, 0 problem\\(s\\). 3 file\\(s\\) written")
        set_tests_properties(qicad_tool_annotate_again PROPERTIES DEPENDS qicad_tool_annotate PASS_REGULAR_EXPRESSION
                             "demo.kicad_sch: 0 reference\\(s\\) changed, 0 problem\\(s\\). 0 file\\(s\\) written")
        set_tests_properties(qicad_tool_annotate_clear PROPERTIES DEPENDS qicad_tool_annotate_again PASS_REGULAR_EXPRESSION
                             "on /Right/: R6 -> R.\n.*on /Right/: U2A -> U.A\n.*demo.kicad_sch: 3 reference\\(s\\) changed, 0 problem\\(s\\). 1 file\\(s\\) written")
        set_tests_properties(qicad_tool_annotate_after_clear PROPERTIES DEPENDS qicad_tool_annotate_clear PASS_REGULAR_EXPRESSION
                             "on /Right/: R. -> R7\n.*on /Right/: U.A -> U3A\n.*on /Right/: U.B -> U3B\n.*3 reference\\(s\\) changed, 0 problem\\(s\\). 2 file\\(s\\) written")
        set_tests_properties(qicad_tool_annotate_reset PROPERTIES DEPENDS qicad_tool_annotate_after_clear PASS_REGULAR_EXPRESSION
                             "on /: R3 -> R102\n.*on /: R5 -> R101\n.*on /Right/: U3B -> U301B\n.*8 reference\\(s\\) changed")
        # A project of two top-level sheets, Logic's files in a directory of their own: the
        # same by the project, or by a sheet that no project is the namesake of.
        set(annotated_pair "on /Power/: R. -> R2\n.*on /Logic/: R. -> R4\n.*on /Logic/Timing/: R. -> R3\n.*3 reference\\(s\\) changed, 0 problem\\(s\\)")
        add_test(NAME qicad_tool_annotate_project COMMAND qicad_tool --dry-run annotate ${annotation_fixture}/TopLevel/pair.kicad_pro)
        add_test(NAME qicad_tool_annotate_top_level COMMAND qicad_tool annotate ${annotation_fixture}/TopLevel/power.kicad_sch)
        add_test(NAME qicad_tool_annotate_other_top_level COMMAND qicad_tool annotate --clear --sheet /Logic/ --no-recurse
                 --project ${annotation_fixture}/TopLevel/pair.kicad_pro ${annotation_fixture}/TopLevel/logic/logic.kicad_sch)
        set_tests_properties(qicad_tool_annotate_project PROPERTIES PASS_REGULAR_EXPRESSION "${annotated_pair}. dry run")
        set_tests_properties(qicad_tool_annotate_top_level PROPERTIES DEPENDS qicad_tool_annotate_project PASS_REGULAR_EXPRESSION
                             "${annotated_pair}. 4 file\\(s\\) written")
        set_tests_properties(qicad_tool_annotate_other_top_level PROPERTIES DEPENDS qicad_tool_annotate_top_level PASS_REGULAR_EXPRESSION
                             "on /Logic/: R1 -> R.\n.*on /Logic/: R4 -> R.\n.*2 reference\\(s\\) changed, 0 problem\\(s\\). 1 file\\(s\\) written")
        add_test(NAME qicad_tool_annotate_two_projects COMMAND qicad_tool --dry-run annotate --project ${annotation_fixture}/demo.kicad_pro
                 ${annotation_fixture}/TopLevel/pair.kicad_pro)
        set_tests_properties(qicad_tool_annotate_two_projects PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad annotate: give one project, not both .*pair.kicad_pro and .*demo.kicad_pro\nusage: qicad")
        # `--project` is enough to say which project, if it is all there is to.
        add_test(NAME qicad_tool_annotate_project_option COMMAND qicad_tool --dry-run annotate --project ${annotation_fixture}/TopLevel/pair.kicad_pro
                 --sort y)
        set_tests_properties(qicad_tool_annotate_project_option PROPERTIES DEPENDS qicad_tool_annotate_other_top_level PASS_REGULAR_EXPRESSION
                             "pair.kicad_pro: .* on /Logic/: R. -> R.*pair.kicad_pro: 2 reference\\(s\\) changed, 0 problem\\(s\\). dry run")
        add_test(NAME qicad_tool_annotate_nothing COMMAND qicad_tool --dry-run annotate --sort y)
        set_tests_properties(qicad_tool_annotate_nothing PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad annotate: give a schematic or a project\nusage: qicad ... annotate ")
        add_test(NAME qicad_tool_annotate_bad_sort COMMAND qicad_tool annotate --sort z ${annotation_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_annotate_bad_sort PROPERTIES PASS_REGULAR_EXPRESSION "qicad annotate: --sort takes x or y, not z\n")
        # What cannot be done: exit status 2, and nothing is written.
        add_test(NAME qicad_tool_annotate_no_sheet COMMAND qicad_tool --dry-run annotate --sheet /Middle/ ${annotation_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_annotate_no_sheet PROPERTIES PASS_REGULAR_EXPRESSION "there is no sheet /Middle/")
        add_test(NAME qicad_tool_annotate_regroup_alone COMMAND qicad_tool --dry-run annotate --regroup ${annotation_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_annotate_regroup_alone PROPERTIES PASS_REGULAR_EXPRESSION "qicad annotate: --regroup needs --reset\nusage: qicad")
        set_tests_properties(qicad_tool_annotate_dry_run qicad_tool_annotate qicad_tool_annotate_again qicad_tool_annotate_clear
                             qicad_tool_annotate_after_clear qicad_tool_annotate_reset qicad_tool_annotate_no_sheet
                             qicad_tool_annotate_regroup_alone qicad_tool_annotate_project qicad_tool_annotate_top_level
                             qicad_tool_annotate_other_top_level qicad_tool_annotate_two_projects
                             qicad_tool_annotate_project_option qicad_tool_annotate_bad_sort
                             PROPERTIES FIXTURES_REQUIRED annotation RESOURCE_LOCK annotation)
        # `renumberPages` has a copy of its own: Logic has no page number, and Timing has Power's.
        set(pages_fixture ${CMAKE_CURRENT_BINARY_DIR}/pages_fixture)
        add_test(NAME qicad_tool_renumber_pages_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation
                 ${pages_fixture})
        set_tests_properties(qicad_tool_renumber_pages_copy PROPERTIES FIXTURES_SETUP pages)
        set(renumbered_pair "/Logic/: no page -> 3\n[a-z]+.kicad_[a-z]+: /Logic/Timing/: page 1 -> 2\n[a-z]+.kicad_[a-z]+: 2 page number\\(s\\) changed")
        add_test(NAME qicad_tool_renumber_pages_dry_run COMMAND qicad_tool --dry-run renumberPages --project ${pages_fixture}/TopLevel/pair.kicad_pro)
        set_tests_properties(qicad_tool_renumber_pages_dry_run PROPERTIES PASS_REGULAR_EXPRESSION "${renumbered_pair}. dry run, nothing written")
        # By one of its sheets, though the file that changes is the other's.
        add_test(NAME qicad_tool_renumber_pages COMMAND qicad_tool renumberPages ${pages_fixture}/TopLevel/power.kicad_sch)
        set_tests_properties(qicad_tool_renumber_pages PROPERTIES DEPENDS qicad_tool_renumber_pages_dry_run PASS_REGULAR_EXPRESSION
                             "${renumbered_pair}. 1 file\\(s\\) written")
        add_test(NAME qicad_tool_renumber_pages_again COMMAND qicad_tool renumberPages --project ${pages_fixture}/TopLevel/pair.kicad_pro
                 ${pages_fixture}/TopLevel/logic/logic.kicad_sch)
        set_tests_properties(qicad_tool_renumber_pages_again PROPERTIES DEPENDS qicad_tool_renumber_pages PASS_REGULAR_EXPRESSION
                             "logic.kicad_sch: 0 page number\\(s\\) changed. 0 file\\(s\\) written")
        add_test(NAME qicad_tool_renumber_pages_usage COMMAND qicad_tool renumberPages --sheet /Logic/ ${pages_fixture}/TopLevel/pair.kicad_pro)
        set_tests_properties(qicad_tool_renumber_pages_usage PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad renumberPages: --sheet is not an option of this command\nusage: qicad")
        set_tests_properties(qicad_tool_renumber_pages_dry_run qicad_tool_renumber_pages qicad_tool_renumber_pages_again
                             qicad_tool_renumber_pages_usage PROPERTIES FIXTURES_REQUIRED pages RESOURCE_LOCK pages)
        # `modifyItems` has a copy of its own: of demo's two 10k resistors, R? is chosen.
        set(symbols_fixture ${CMAKE_CURRENT_BINARY_DIR}/symbols_fixture)
        add_test(NAME qicad_tool_modify_items_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation
                 ${symbols_fixture})
        set_tests_properties(qicad_tool_modify_items_copy PROPERTIES FIXTURES_SETUP symbols)
        set(modify_predicate "$(Value) == '10k' && $(Reference) ~~ 'R.*' && $(Reference) != 'R5'")
        set(modify_transform "[Value = '4k7', Modification Count = 1 if $(Modification Count) == '' else number($(Modification Count)) + 1]")
        set(modified_first "demo.kicad_sch: R\\? on /: Value: '10k' -> '4k7'\n.*demo.kicad_sch: R\\? on /: Modification Count: \\(none\\) -> '1'\n.*1 item\\(s\\) matched, 1 changed")
        add_test(NAME qicad_tool_modify_items_dry_run COMMAND qicad_tool --dry-run modifyItems "${modify_predicate}" "${modify_transform}"
                 ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_dry_run PROPERTIES PASS_REGULAR_EXPRESSION "${modified_first}. dry run, nothing written")
        add_test(NAME qicad_tool_modify_items COMMAND qicad_tool modifyItems "${modify_predicate}" "${modify_transform}" ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items PROPERTIES DEPENDS qicad_tool_modify_items_dry_run PASS_REGULAR_EXPRESSION
                             "${modified_first}. 1 file\\(s\\) written")
        # Its value is no longer 10k, so it is chosen by its reference, and counted
        # on; with --recursive, so is the R? on the sheet it places twice, changed for
        # the first time and told by its first use.
        add_test(NAME qicad_tool_modify_items_again COMMAND qicad_tool modifyItems --recursive "$(Reference) == 'R?'" "${modify_transform}"
                 ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_again PROPERTIES DEPENDS qicad_tool_modify_items PASS_REGULAR_EXPRESSION
                             "demo.kicad_sch: R\\? on /: Modification Count: '1' -> '2'\n.*channel.kicad_sch: R\\? on /Left/: Value: '1k' -> '4k7'\n.*channel.kicad_sch: R\\? on /Left/: Modification Count: \\(none\\) -> '1'\n.*2 item\\(s\\) matched, 2 changed. 2 file\\(s\\) written")
        # A sheet named alone is found in the project beside it, and its symbols
        # read on each use: the sheet name a field holds is each use's own.
        add_test(NAME qicad_tool_modify_items_note COMMAND qicad_tool modifyItems "$(Reference) == 'R?'" "Note = '\${SHEETNAME}'"
                 ${symbols_fixture}/channel.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_note PROPERTIES DEPENDS qicad_tool_modify_items_again PASS_REGULAR_EXPRESSION
                             "channel.kicad_sch: a sheet of .*demo.kicad_pro\n.*channel.kicad_sch: R\\? on /Left/: Note: \\(none\\) -> '\\$.SHEETNAME.'\n.*1 item\\(s\\) matched, 1 changed. 1 file\\(s\\) written")
        add_test(NAME qicad_tool_modify_items_per_use COMMAND qicad_tool modifyItems "$(Note) === '\${SHEETNAME}'"
                 "Reference = 'R' ++ $(Note) ++ 1" ${symbols_fixture}/channel.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_per_use PROPERTIES DEPENDS qicad_tool_modify_items_note PASS_REGULAR_EXPRESSION
                             "channel.kicad_sch: R\\? on /Left/: Reference: 'R\\?' -> 'RLeft1'\n.*channel.kicad_sch: R\\? on /Right/: Reference: 'R\\?' -> 'RRight1'\n.*1 item\\(s\\) matched, 1 changed. 1 file\\(s\\) written")
        add_test(NAME qicad_tool_modify_items_per_use_written COMMAND ${CMAKE_COMMAND} -E cat ${symbols_fixture}/channel.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_per_use_written PROPERTIES DEPENDS qicad_tool_modify_items_per_use PASS_REGULAR_EXPRESSION
                             "\\(property \"Reference\" \"RLeft1\".*\\(reference \"RLeft1\"\\).*\\(reference \"RRight1\"\\)")
        # A field is one for every use, so cannot be given each use's sheet name.
        add_test(NAME qicad_tool_modify_items_shared COMMAND qicad_tool --dry-run modifyItems "$(Note) ~~ '.+'" "Value = $(Note)"
                 ${symbols_fixture}/channel.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_shared PROPERTIES DEPENDS qicad_tool_modify_items_per_use PASS_REGULAR_EXPRESSION
                             "RLeft1: Value would be 'Left' on /Left/ and 'Right' on /Right/, but it is one field, shared by every use of the sheet\n.*nothing written, as not every file could be changed")
        add_test(NAME qicad_tool_modify_items_project COMMAND qicad_tool --dry-run modifyItems --whole-project "$(Value) ~~ '\\d+k\\d*'" "Value = 'x'"
                 ${symbols_fixture}/demo.kicad_pro)
        set_tests_properties(qicad_tool_modify_items_project PROPERTIES DEPENDS qicad_tool_modify_items_shared PASS_REGULAR_EXPRESSION
                             "3 item\\(s\\) matched, 3 changed. dry run, nothing written")
        # Library symbols chosen by a predicate, from a file and a directory library,
        # read, and through an index kept in the build directory.
        set(filter_libraries ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_symdir)
        add_test(NAME qicad_tool_filter_symbols COMMAND qicad_tool filterSymbols "@power || $(Value) ~~ 'R.*' && @pinCount == 2" ${filter_libraries})
        set_tests_properties(qicad_tool_filter_symbols PROPERTIES PASS_REGULAR_EXPRESSION
                             "^full:GND\nfull:R\nfull:R_Small\nfull:VCC_LOCAL\nfull:GND\n")
        add_test(NAME qicad_tool_filter_symbols_index COMMAND qicad_tool filterSymbols --json --index ${CMAKE_CURRENT_BINARY_DIR}/filter_index.sqlite
                 "@extends != null" ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym)
        set_tests_properties(qicad_tool_filter_symbols_index PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"library\": \"full\",\n *\"name\": \"R_Small\",\n *\"path\": \"[^\"]*full\\.kicad_sym\"\n *}\n]")
        add_test(NAME qicad_tool_filter_symbols_none COMMAND qicad_tool filterSymbols "@name == 'nothing'" ${filter_libraries})
        set_tests_properties(qicad_tool_filter_symbols_none PROPERTIES WILL_FAIL TRUE)
        add_test(NAME qicad_tool_filter_symbols_unknown COMMAND qicad_tool filterSymbols "@layer == 'F.Cu'" ${filter_libraries})
        set_tests_properties(qicad_tool_filter_symbols_unknown PROPERTIES PASS_REGULAR_EXPRESSION "there is no attribute @layer")
        add_test(NAME qicad_tool_filter_symbols_not_a_number COMMAND qicad_tool filterSymbols --no-index "number($(Reference)) > 1" ${filter_libraries})
        set_tests_properties(qicad_tool_filter_symbols_not_a_number PROPERTIES PASS_REGULAR_EXPRESSION
                             "full:GND: number reads SI or RKM notation, and '#PWR' is not a number")
        # A value that cannot be worked out on one symbol, so nothing is written.
        add_test(NAME qicad_tool_modify_items_not_a_number COMMAND qicad_tool modifyItems "$(Value) == '10k'" "Value = 1 / (number($(Value)) - 10000)"
                 ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_not_a_number PROPERTIES DEPENDS qicad_tool_modify_items_project PASS_REGULAR_EXPRESSION
                             "R5 on /: setting Value: 1 / 0 divides by zero\n.*nothing written, as not every file could be changed")
        # Values read in SI notation, worked on, and written in RKM and SI notation
        # with the unit a resistor's value has.
        add_test(NAME qicad_tool_modify_items_si COMMAND qicad_tool --dry-run modifyItems --whole-project "$(Reference) ~~ 'R.*'"
                 "[Value = rkm(number($(Value)) * 2, inferredUnit('Value')), Note = siString(number($(Value)), inferredUnit()) if $(Value) == 10000 else 'small']"
                 ${symbols_fixture}/demo.kicad_pro)
        set_tests_properties(qicad_tool_modify_items_si PROPERTIES DEPENDS qicad_tool_modify_items_not_a_number PASS_REGULAR_EXPRESSION
                             "R\\? on /: Value: '4k7' -> '9k4'\n.*R\\? on /: Note: \\(none\\) -> 'small'\n.*R5 on /: Value: '10k' -> '20k'\n.*R5 on /: Note: \\(none\\) -> '10kΩ'\n.*channel.kicad_sch: RLeft1 on /Left/: Value: '4k7' -> '9k4'\n.*3 item\\(s\\) matched, 3 changed. dry run, nothing written")
        add_test(NAME qicad_tool_modify_items_usage COMMAND qicad_tool modifyItems "$(Value) = '10k'" "${modify_transform}" ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_usage PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad modifyItems: the predicate at column 10: expected an operator or the end \\(== compares. = sets a field, in a transform\\), found =\nusage: qicad")
        # A field's value is written $(...), and the predicate is true or false.
        add_test(NAME qicad_tool_modify_items_types COMMAND qicad_tool modifyItems "number($(Value))" "${modify_transform}"
                 ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_types PROPERTIES PASS_REGULAR_EXPRESSION
                             "the predicate at column 1: a predicate must be true or false, but number.\\$.Value.. is a number")
        add_test(NAME qicad_tool_modify_items_bare COMMAND qicad_tool modifyItems "Value == '10k'" "${modify_transform}" ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_bare PROPERTIES PASS_REGULAR_EXPRESSION
                             "the predicate at column 1: Value is not a value: a field's value is written .\\(Value\\), and text is quoted")
        add_test(NAME qicad_tool_modify_items_scopes COMMAND qicad_tool modifyItems --recursive --whole-project "$(Value) == '10k'" "${modify_transform}"
                 ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_scopes PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad modifyItems: give only one of --recursive and --whole-project\nusage: qicad")
        # Attributes, read and set: the symbol moved, and left out of the BoM.
        add_test(NAME qicad_tool_modify_items_attributes COMMAND qicad_tool --dry-run modifyItems "$(Reference) == 'R5' && !@excludeFromBoM"
                 "[@excludeFromBoM = true, @positionX = @positionX + 10]" ${symbols_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_attributes PROPERTIES DEPENDS qicad_tool_modify_items_si PASS_REGULAR_EXPRESSION
                             "R5 on /: @positionX: '25.4' -> '35.4'\n.*R5 on /: @excludeFromBoM: 'false' -> 'true'\n.*1 item\\(s\\) matched, 1 changed. dry run, nothing written")
        set_tests_properties(qicad_tool_modify_items_dry_run qicad_tool_modify_items qicad_tool_modify_items_again qicad_tool_modify_items_note
                             qicad_tool_modify_items_per_use qicad_tool_modify_items_per_use_written qicad_tool_modify_items_shared
                             qicad_tool_modify_items_project qicad_tool_modify_items_not_a_number qicad_tool_modify_items_si
                             qicad_tool_modify_items_usage qicad_tool_modify_items_attributes
                             qicad_tool_modify_items_types qicad_tool_modify_items_bare qicad_tool_modify_items_scopes
                             PROPERTIES FIXTURES_REQUIRED symbols RESOURCE_LOCK symbols)
        # `updateBoard` and `updateSchematic` have a project of their own: R1 goes
        # on its empty board from the project's library, its value is changed on
        # the board, and comes back to the schematic.
        set(sync_fixture ${CMAKE_CURRENT_BINARY_DIR}/sync_fixture)
        add_test(NAME qicad_tool_sync_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Synchronization
                 ${sync_fixture})
        set_tests_properties(qicad_tool_sync_copy PROPERTIES FIXTURES_SETUP sync)
        set(sync_added "demo.kicad_pcb: add R1: @footprint: \\(none\\) -> 'Lib:R_0402'\n.*1 change\\(s\\), 1 footprint\\(s\\) added, 0 warning\\(s\\)")
        add_test(NAME qicad_tool_update_board_dry_run COMMAND qicad_tool --dry-run --verbose updateBoard ${sync_fixture}/demo.kicad_pcb)
        set_tests_properties(qicad_tool_update_board_dry_run PROPERTIES PASS_REGULAR_EXPRESSION "${sync_added}. dry run, nothing written")
        add_test(NAME qicad_tool_update_board COMMAND qicad_tool -v updateBoard ${sync_fixture}/demo.kicad_pcb)
        set_tests_properties(qicad_tool_update_board PROPERTIES DEPENDS qicad_tool_update_board_dry_run PASS_REGULAR_EXPRESSION
                             "${sync_added}. 1 file\\(s\\) written")
        add_test(NAME qicad_tool_update_board_again COMMAND qicad_tool updateBoard ${sync_fixture}/demo.kicad_sch ${sync_fixture}/demo.kicad_pcb)
        # The project alone is enough: its board is its namesake.
        add_test(NAME qicad_tool_update_board_project COMMAND qicad_tool --dry-run updateBoard ${sync_fixture}/demo.kicad_pro)
        set_tests_properties(qicad_tool_update_board_project PROPERTIES DEPENDS qicad_tool_update_board_again PASS_REGULAR_EXPRESSION
                             "0 change\\(s\\), 0 footprint\\(s\\) added, 0 warning\\(s\\). dry run, nothing written")
        set_tests_properties(qicad_tool_update_board_again PROPERTIES DEPENDS qicad_tool_update_board PASS_REGULAR_EXPRESSION
                             "0 change\\(s\\), 0 footprint\\(s\\) added, 0 warning\\(s\\). 0 file\\(s\\) written")
        add_test(NAME qicad_tool_update_board_value COMMAND qicad_tool modifyItems "$(Reference) == 'R1'" "Value = '2k2'" ${sync_fixture}/demo.kicad_pcb)
        set_tests_properties(qicad_tool_update_board_value PROPERTIES DEPENDS qicad_tool_update_board_project PASS_REGULAR_EXPRESSION
                             "1 item\\(s\\) matched, 1 changed. 1 file\\(s\\) written")
        add_test(NAME qicad_tool_update_schematic_dry_run COMMAND qicad_tool --dry-run -v updateSchematic ${sync_fixture}/demo.kicad_pcb)
        set_tests_properties(qicad_tool_update_schematic_dry_run PROPERTIES DEPENDS qicad_tool_update_board_value PASS_REGULAR_EXPRESSION
                             "demo.kicad_sch: change R1: Value: '1k' -> '2k2'\n.*1 change\\(s\\), 0 warning\\(s\\). dry run, nothing written")
        add_test(NAME qicad_tool_update_schematic COMMAND qicad_tool updateSchematic --no-values ${sync_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_update_schematic PROPERTIES DEPENDS qicad_tool_update_schematic_dry_run PASS_REGULAR_EXPRESSION
                             "0 change\\(s\\), 0 warning\\(s\\). 0 file\\(s\\) written")
        add_test(NAME qicad_tool_update_schematic_values COMMAND qicad_tool -Tv updateSchematic ${sync_fixture}/demo.kicad_sch ${sync_fixture}/demo.kicad_pcb)
        set_tests_properties(qicad_tool_update_schematic_values PROPERTIES DEPENDS qicad_tool_update_schematic PASS_REGULAR_EXPRESSION
                             "demo.kicad_sch: change R1: Value: '1k' -> '2k2'\n.*1 change\\(s\\), 0 warning\\(s\\). 1 file\\(s\\) written")
        add_test(NAME qicad_tool_update_schematic_usage COMMAND qicad_tool updateSchematic ${sync_fixture}/demo.kicad_pcb ${sync_fixture}/other.kicad_pcb)
        set_tests_properties(qicad_tool_update_schematic_usage PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad updateSchematic: give one project or schematic and one board, not .*other.kicad_pcb as well\nusage: qicad")
        set_tests_properties(qicad_tool_update_board_dry_run qicad_tool_update_board qicad_tool_update_board_again qicad_tool_update_board_project
                             qicad_tool_update_board_value
                             qicad_tool_update_schematic_dry_run qicad_tool_update_schematic qicad_tool_update_schematic_values
                             qicad_tool_update_schematic_usage PROPERTIES FIXTURES_REQUIRED sync RESOURCE_LOCK sync)
        # Items other than symbols and footprints, by @type; a predicate reading
        # an attribute chooses only items that have it (the arc graphic, the circle
        # and the track arc have a radius); and the files given all of one kind.
        add_test(NAME qicad_tool_modify_items_board COMMAND qicad_tool --dry-run modifyItems "@type == 'Segment'" "@lineWidth = 0.4321" ${board_fixture})
        set_tests_properties(qicad_tool_modify_items_board PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_pcb: Segment [^\n]*: @lineWidth: '[0-9.]+' -> '0.4321'\n.*1 item\\(s\\) matched, 1 changed. dry run, nothing written")
        add_test(NAME qicad_tool_modify_items_lacked COMMAND qicad_tool --dry-run modifyItems "@radius > 0" "@locked = true" ${board_fixture})
        set_tests_properties(qicad_tool_modify_items_lacked PROPERTIES PASS_REGULAR_EXPRESSION "3 item\\(s\\) matched")
        add_test(NAME qicad_tool_modify_items_mixed COMMAND qicad_tool modifyItems "@locked" "@locked = false" ${board_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation/demo.kicad_sch)
        set_tests_properties(qicad_tool_modify_items_mixed PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad modifyItems: give only schematics \\(or projects\\), or only boards\nusage: qicad")
        add_test(NAME qicad_tool_modify_items_board_scope COMMAND qicad_tool modifyItems --recursive "@locked" "@locked = false" ${board_fixture})
        set_tests_properties(qicad_tool_modify_items_board_scope PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad modifyItems: --recursive is for schematics\nusage: qicad")
        # `boardSetting` and `schematicSetting` on copies of their own: the board's
        # settings and its project's, and a sheet below the top-level one, whose
        # project is found from the hierarchy.
        set(settings_fixture ${CMAKE_CURRENT_BINARY_DIR}/settings_fixture)
        add_test(NAME qicad_tool_settings_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation ${settings_fixture})
        add_test(NAME qicad_tool_settings_copy_board COMMAND ${CMAKE_COMMAND} -E copy ${board_fixture}
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_pro ${settings_fixture})
        set_tests_properties(qicad_tool_settings_copy_board PROPERTIES DEPENDS qicad_tool_settings_copy)
        set_tests_properties(qicad_tool_settings_copy qicad_tool_settings_copy_board PROPERTIES FIXTURES_SETUP settings)
        add_test(NAME qicad_tool_board_setting_ls COMMAND qicad_tool boardSetting ls ${settings_fixture}/full.kicad_pcb board.design_settings.rules)
        set_tests_properties(qicad_tool_board_setting_ls PROPERTIES PASS_REGULAR_EXPRESSION
                             "^min_clearance +0.0 mm\n(.*\n)?min_hole_clearance +0.25 mm \\(default\\)\n")
        add_test(NAME qicad_tool_board_setting_ls_top COMMAND qicad_tool boardSetting ls ${settings_fixture}/full.kicad_pcb)
        set_tests_properties(qicad_tool_board_setting_ls_top PROPERTIES PASS_REGULAR_EXPRESSION
                             "^general +\\(1 setting\\)\npaper +\"A4\"\ntitle_block +\\(13 settings\\)\nsetup +\\([0-9]+ settings\\)\nlayers +\\([0-9]+ settings\\)\nproperty +\\(1 setting\\)\ntext_variables +\\(2 settings\\)\n")
        add_test(NAME qicad_tool_board_setting_layer COMMAND qicad_tool boardSetting ls ${settings_fixture}/full.kicad_pcb layers.F.Cu)
        set_tests_properties(qicad_tool_board_setting_layer PROPERTIES PASS_REGULAR_EXPRESSION "^type +\"signal\"\nname +\\(unset\\)\nhidden +false \\(default\\)\n$")
        add_test(NAME qicad_tool_board_setting_layer_type COMMAND qicad_tool --dry-run boardSetting set ${settings_fixture}/full.kicad_pcb layers.B.Cu.type power)
        set_tests_properties(qicad_tool_board_setting_layer_type PROPERTIES PASS_REGULAR_EXPRESSION "layers.B.Cu.type: \"signal\" -> \"power\"")
        # What follows the setting's name is its value, whatever it looks like.
        add_test(NAME qicad_tool_board_setting_short COMMAND qicad_tool -n boardSetting set ${settings_fixture}/full.kicad_pcb layers.B.Cu.type power)
        set_tests_properties(qicad_tool_board_setting_short PROPERTIES PASS_REGULAR_EXPRESSION "layers.B.Cu.type: \"signal\" -> \"power\".*dry run")
        add_test(NAME qicad_tool_board_setting_short_value COMMAND qicad_tool -n boardSetting set ${settings_fixture}/full.kicad_pcb title_block.rev -n)
        set_tests_properties(qicad_tool_board_setting_short_value PROPERTIES PASS_REGULAR_EXPRESSION "title_block.rev: .* -> \"-n\".*dry run")
        set_tests_properties(qicad_tool_board_setting_short qicad_tool_board_setting_short_value PROPERTIES FIXTURES_REQUIRED settings
                             RESOURCE_LOCK settings)
        add_test(NAME qicad_tool_board_setting_interact_usage COMMAND qicad_tool boardSetting interact ${settings_fixture}/full.kicad_pcb extra)
        set_tests_properties(qicad_tool_board_setting_interact_usage PROPERTIES PASS_REGULAR_EXPRESSION "interact takes a file")
        add_test(NAME qicad_tool_assign_footprints_usage COMMAND qicad_tool assignFootprints ${settings_fixture}/full.kicad_sch extra.kicad_sch)
        set_tests_properties(qicad_tool_assign_footprints_usage PROPERTIES PASS_REGULAR_EXPRESSION "give one project or schematic")
        add_test(NAME qicad_tool_assign_footprints_file COMMAND qicad_tool assignFootprints ${settings_fixture}/full.kicad_pcb)
        set_tests_properties(qicad_tool_assign_footprints_file PROPERTIES PASS_REGULAR_EXPRESSION "is not a .kicad_sch or .kicad_pro file")
        add_test(NAME qicad_tool_board_setting_get COMMAND qicad_tool boardSetting get ${settings_fixture}/full.kicad_pcb setup.stackup.copper_finish)
        set_tests_properties(qicad_tool_board_setting_get PROPERTIES PASS_REGULAR_EXPRESSION "^ENIG\n$")
        add_test(NAME qicad_tool_board_setting_set_board COMMAND qicad_tool boardSetting set ${settings_fixture}/full.kicad_pcb setup.pad_to_mask_clearance 0.05)
        set_tests_properties(qicad_tool_board_setting_set_board PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_pcb: setup.pad_to_mask_clearance: 0.0 -> 0.05\n1 file\\(s\\) written")
        add_test(NAME qicad_tool_board_setting_set_project COMMAND qicad_tool boardSetting set ${settings_fixture}/full.kicad_pcb
                 board.design_settings.rules.min_clearance 0.15)
        set_tests_properties(qicad_tool_board_setting_set_project PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_pro: board.design_settings.rules.min_clearance: 0.0 -> 0.15\n1 file\\(s\\) written")
        add_test(NAME qicad_tool_board_setting_read_back COMMAND qicad_tool boardSetting ls --set ${settings_fixture}/full.kicad_pcb setup.pad_to_mask_clearance)
        set_tests_properties(qicad_tool_board_setting_read_back PROPERTIES DEPENDS "qicad_tool_board_setting_set_board;qicad_tool_board_setting_set_project"
                             PASS_REGULAR_EXPRESSION "^setup.pad_to_mask_clearance  0.05 mm\n$")
        add_test(NAME qicad_tool_board_setting_wrong_type COMMAND qicad_tool boardSetting set ${settings_fixture}/full.kicad_pcb setup.capping maybe)
        set_tests_properties(qicad_tool_board_setting_wrong_type PROPERTIES PASS_REGULAR_EXPRESSION "setup.capping: 'maybe' is not true or false")
        add_test(NAME qicad_tool_board_setting_unknown COMMAND qicad_tool boardSetting get ${settings_fixture}/full.kicad_pcb schematic.connection_grid_size)
        set_tests_properties(qicad_tool_board_setting_unknown PROPERTIES PASS_REGULAR_EXPRESSION "there is no setting named 'schematic.connection_grid_size'")
        add_test(NAME qicad_tool_schematic_setting_sheet COMMAND qicad_tool --dry-run schematicSetting set ${settings_fixture}/channel.kicad_sch
                 schematic.connection_grid_size 25)
        set_tests_properties(qicad_tool_schematic_setting_sheet PROPERTIES PASS_REGULAR_EXPRESSION
                             "demo.kicad_pro: schematic.connection_grid_size: \\(none\\) -> 25.0\ndry run, nothing written")
        add_test(NAME qicad_tool_schematic_setting_title COMMAND qicad_tool schematicSetting set ${settings_fixture}/demo.kicad_sch title_block.rev B)
        set_tests_properties(qicad_tool_schematic_setting_title PROPERTIES PASS_REGULAR_EXPRESSION "demo.kicad_sch: title_block.rev: .* -> \"B\"\n1 file\\(s\\) written")
        add_test(NAME qicad_tool_schematic_setting_usage COMMAND qicad_tool schematicSetting list ${settings_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_schematic_setting_usage PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad schematicSetting: list is not ls, get, set, unset or interact\nusage: qicad")
        set_tests_properties(qicad_tool_board_setting_ls qicad_tool_board_setting_ls_top qicad_tool_board_setting_layer qicad_tool_board_setting_layer_type qicad_tool_board_setting_interact_usage qicad_tool_board_setting_get qicad_tool_board_setting_set_board qicad_tool_board_setting_set_project
                             qicad_tool_board_setting_read_back qicad_tool_board_setting_wrong_type qicad_tool_board_setting_unknown
                             qicad_tool_schematic_setting_sheet qicad_tool_schematic_setting_title qicad_tool_schematic_setting_usage
                             PROPERTIES FIXTURES_REQUIRED settings RESOURCE_LOCK settings)
        set_tests_properties(qicad_tool_board_setting_ls PROPERTIES DEPENDS qicad_tool_settings_copy_board)
        set_tests_properties(qicad_tool_board_setting_set_project PROPERTIES DEPENDS qicad_tool_board_setting_ls)
        # A schematic changed in place keeps its KiCad major version: KiCad 10's is
        # written in KiCad 10's format with a warning, one older than KiCad 10's is
        # not written, and a newer one is written in the current format.
        set(in_place_fixture ${CMAKE_CURRENT_BINARY_DIR}/in_place)
        add_test(NAME qicad_tool_in_place_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/InPlace ${in_place_fixture})
        set_tests_properties(qicad_tool_in_place_copy PROPERTIES FIXTURES_SETUP in_place)
        add_test(NAME qicad_tool_in_place_ten_dry_run COMMAND qicad_tool --dry-run annotate ${in_place_fixture}/ten.kicad_sch)
        set_tests_properties(qicad_tool_in_place_ten_dry_run PROPERTIES PASS_REGULAR_EXPRESSION
                             "ten.kicad_sch: would be written in KiCad 10's format, version 20260306, which is out of date \\(the latest is 20261130\\): `qicad upgrade` is recommended")
        add_test(NAME qicad_tool_in_place_ten COMMAND qicad_tool annotate ${in_place_fixture}/ten.kicad_sch)
        set_tests_properties(qicad_tool_in_place_ten PROPERTIES DEPENDS qicad_tool_in_place_ten_dry_run PASS_REGULAR_EXPRESSION
                             "ten.kicad_sch: 1 reference\\(s\\) changed, 0 problem\\(s\\). 1 file\\(s\\) written")
        add_test(NAME qicad_tool_in_place_ten_written COMMAND ${CMAKE_COMMAND} -E cat ${in_place_fixture}/ten.kicad_sch)
        set_tests_properties(qicad_tool_in_place_ten_written PROPERTIES DEPENDS qicad_tool_in_place_ten PASS_REGULAR_EXPRESSION
                             "\\(version 20260306\\).*\\(reference \"R1\"\\)" FAIL_REGULAR_EXPRESSION "20261130")
        add_test(NAME qicad_tool_in_place_nine COMMAND qicad_tool annotate ${in_place_fixture}/nine.kicad_sch)
        set_tests_properties(qicad_tool_in_place_nine PROPERTIES PASS_REGULAR_EXPRESSION
                             "nine.kicad_sch: format version 20251024 is older than KiCad 10's, 20260306, the oldest written here: `qicad upgrade` it first"
                             FAIL_REGULAR_EXPRESSION "-> R1|file\\(s\\) written")
        add_test(NAME qicad_tool_in_place_nine_unwritten COMMAND ${CMAKE_COMMAND} -E cat ${in_place_fixture}/nine.kicad_sch)
        set_tests_properties(qicad_tool_in_place_nine_unwritten PROPERTIES DEPENDS qicad_tool_in_place_nine PASS_REGULAR_EXPRESSION
                             "\\(version 20251024\\)" FAIL_REGULAR_EXPRESSION "R1")
        add_test(NAME qicad_tool_in_place_eleven COMMAND qicad_tool annotate ${in_place_fixture}/eleven.kicad_sch)
        set_tests_properties(qicad_tool_in_place_eleven PROPERTIES PASS_REGULAR_EXPRESSION
                             "eleven.kicad_sch: converted from format version 20260701 to 20261130" FAIL_REGULAR_EXPRESSION "is recommended")
        set_tests_properties(qicad_tool_in_place_ten_dry_run qicad_tool_in_place_ten qicad_tool_in_place_ten_written qicad_tool_in_place_nine
                             qicad_tool_in_place_nine_unwritten qicad_tool_in_place_eleven PROPERTIES FIXTURES_REQUIRED in_place RESOURCE_LOCK in_place)
        # `upgrade` has a copy too, of files of every format that has older versions.
        set(upgrade_source ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Upgrade)
        set(upgrade_fixture ${CMAKE_CURRENT_BINARY_DIR}/upgrade_fixture)
        # The root writes channel.kicad_sch too, with the references it holds for it.
        set(upgrade_files ${upgrade_fixture}/demo.kicad_sch ${upgrade_fixture}/Old.kicad_symdir
            ${upgrade_fixture}/Old.pretty ${upgrade_fixture}/Old.kicad_block ${upgrade_fixture}/old.kicad_dbl ${upgrade_fixture}/legacy.kicad_wks
            ${upgrade_fixture}/drc.kicad_dru)
        add_test(NAME qicad_tool_upgrade_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${upgrade_source} ${upgrade_fixture})
        add_test(NAME qicad_tool_upgrade_copy_others COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_wks
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc.kicad_dru ${upgrade_fixture})
        set_tests_properties(qicad_tool_upgrade_copy PROPERTIES FIXTURES_SETUP upgrade)
        set_tests_properties(qicad_tool_upgrade_copy_others PROPERTIES FIXTURES_SETUP upgrade DEPENDS qicad_tool_upgrade_copy)
        set(upgraded_files "demo.kicad_sch: 20211123 -> 20261130\n.*channel.kicad_sch: 20211123 -> 20261130\n.*R.kicad_sym: 20211014 -> 20261130\n.*R_Small.kicad_sym: 20211014 -> 20261130\n.*Footprint.kicad_mod: 20211014 -> 20260206\n.*Module.kicad_mod: no version -> 20260206\n.*Old.kicad_pcb: 20221018 -> 20260206\n.*old.kicad_dbl: 0 -> 1\n.*legacy.kicad_wks: 0 -> 20231118\n.*drc.kicad_dru: 1 -> 2\n")
        add_test(NAME qicad_tool_upgrade_dry_run COMMAND qicad_tool --dry-run upgrade ${upgrade_files})
        set_tests_properties(qicad_tool_upgrade_dry_run PROPERTIES PASS_REGULAR_EXPRESSION
                             "${upgraded_files}10 file\\(s\\) to upgrade, 1 up to date. dry run, nothing written")
        # Only once everything is written, and can be read again, is there nothing to do.
        add_test(NAME qicad_tool_upgrade COMMAND qicad_tool upgrade ${upgrade_files})
        set_tests_properties(qicad_tool_upgrade PROPERTIES DEPENDS qicad_tool_upgrade_dry_run PASS_REGULAR_EXPRESSION
                             "${upgraded_files}10 file\\(s\\) upgraded, 1 up to date\n")
        add_test(NAME qicad_tool_upgrade_again COMMAND qicad_tool upgrade ${upgrade_files})
        set_tests_properties(qicad_tool_upgrade_again PROPERTIES DEPENDS qicad_tool_upgrade PASS_REGULAR_EXPRESSION
                             "0 file\\(s\\) upgraded, 10 up to date\n")
        add_test(NAME qicad_tool_upgrade_validate COMMAND qicad_tool validate ${upgrade_files})
        set_tests_properties(qicad_tool_upgrade_validate PROPERTIES DEPENDS qicad_tool_upgrade)
        # The root's records are those of the symbols and sheets they are for now, in their files, under the project beside it.
        add_test(NAME qicad_tool_upgrade_instances COMMAND kicad_show --normalized ${upgrade_fixture}/demo.kicad_sch)
        set_tests_properties(qicad_tool_upgrade_instances PROPERTIES DEPENDS qicad_tool_upgrade PASS_REGULAR_EXPRESSION
                             "version 20261130.*\\(body_style 1\\).*\\(project \"demo\".*\\(reference \"R7\"\\).*\\(project \"demo\".*\\(page \"2\"\\)"
                             FAIL_REGULAR_EXPRESSION "symbol_instances|R8")
        add_test(NAME qicad_tool_upgrade_instances_moved COMMAND kicad_show --normalized ${upgrade_fixture}/channel.kicad_sch)
        set_tests_properties(qicad_tool_upgrade_instances_moved PROPERTIES DEPENDS qicad_tool_upgrade PASS_REGULAR_EXPRESSION
                             "version 20261130.*\\(property \"Value\" \"1k\".*\\(project \"demo\"[ \n]*\\(path \"/a0000000-0000-4000-8000-000000000001/a0000000-0000-4000-8000-00000000000a\"[ \n]*\\(reference \"R8\"\\)")
        # A file newer than is written is left alone, settings in an older schema are converted, and those without one refused.
        add_test(NAME qicad_tool_upgrade_newer COMMAND qicad_tool upgrade ${upgrade_fixture}/later.kicad_pcb)
        set_tests_properties(qicad_tool_upgrade_newer PROPERTIES PASS_REGULAR_EXPRESSION "0 file\\(s\\) upgraded, 0 up to date, 1 newer\n")
        add_test(NAME qicad_tool_upgrade_newer_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files ${upgrade_source}/later.kicad_pcb
                 ${upgrade_fixture}/later.kicad_pcb)
        set_tests_properties(qicad_tool_upgrade_newer_unchanged PROPERTIES DEPENDS qicad_tool_upgrade_newer)
        add_test(NAME qicad_tool_upgrade_settings COMMAND qicad_tool upgrade ${upgrade_fixture}/old.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_settings PROPERTIES PASS_REGULAR_EXPRESSION
                             "old.kicad_pro: net_settings 3 -> 5\n1 file\\(s\\) upgraded, 0 up to date\n")
        add_test(NAME qicad_tool_upgrade_settings_again COMMAND qicad_tool upgrade ${upgrade_fixture}/old.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_settings_again PROPERTIES DEPENDS qicad_tool_upgrade_settings PASS_REGULAR_EXPRESSION
                             "0 file\\(s\\) upgraded, 1 up to date\n")
        # A schematic settings group in an older schema is converted on its own.
        add_test(NAME qicad_tool_upgrade_schematic_settings COMMAND qicad_tool upgrade ${upgrade_fixture}/schematic0.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_schematic_settings PROPERTIES PASS_REGULAR_EXPRESSION
                             "schematic0.kicad_pro: schematic 0 -> 1\n1 file\\(s\\) upgraded, 0 up to date\n")
        add_test(NAME qicad_tool_upgrade_schematic_settings_written COMMAND ${CMAKE_COMMAND} -E cat ${upgrade_fixture}/schematic0.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_schematic_settings_written PROPERTIES DEPENDS qicad_tool_upgrade_schematic_settings
                             PASS_REGULAR_EXPRESSION "\"label_size_ratio\": 0.15")
        add_test(NAME qicad_tool_upgrade_settings_unversioned COMMAND qicad_tool upgrade ${upgrade_fixture}/unversioned.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_settings_unversioned PROPERTIES PASS_REGULAR_EXPRESSION
                             "unversioned.kicad_pro: it does not say which version its schema has, so it cannot be upgraded")
        add_test(NAME qicad_tool_upgrade_settings_status COMMAND qicad_tool upgrade ${upgrade_fixture}/unversioned.kicad_pro)
        set_tests_properties(qicad_tool_upgrade_settings_status PROPERTIES WILL_FAIL TRUE)
        # A library is upgraded whole or not at all.
        add_test(NAME qicad_tool_upgrade_broken COMMAND qicad_tool upgrade ${upgrade_fixture}/Broken.pretty)
        set_tests_properties(qicad_tool_upgrade_broken PROPERTIES PASS_REGULAR_EXPRESSION "Broken.pretty: none of its files were upgraded")
        add_test(NAME qicad_tool_upgrade_broken_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files ${upgrade_source}/Broken.pretty/Footprint.kicad_mod
                 ${upgrade_fixture}/Broken.pretty/Footprint.kicad_mod)
        set_tests_properties(qicad_tool_upgrade_broken_unchanged PROPERTIES DEPENDS qicad_tool_upgrade_broken)
        add_test(NAME qicad_tool_upgrade_directory COMMAND qicad_tool upgrade ${upgrade_fixture})
        set_tests_properties(qicad_tool_upgrade_directory PROPERTIES PASS_REGULAR_EXPRESSION "not a library or a design block: name the files in it to upgrade")
        add_test(NAME qicad_tool_upgrade_nothing COMMAND qicad_tool --dry-run upgrade)
        set_tests_properties(qicad_tool_upgrade_nothing PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad upgrade: give the files or directories to upgrade\nusage: qicad ... upgrade ")
        set_tests_properties(qicad_tool_upgrade_copy qicad_tool_upgrade_copy_others PROPERTIES RESOURCE_LOCK upgrade)
        set_tests_properties(qicad_tool_upgrade_dry_run qicad_tool_upgrade qicad_tool_upgrade_again qicad_tool_upgrade_validate
                             qicad_tool_upgrade_instances qicad_tool_upgrade_instances_moved qicad_tool_upgrade_newer
                             qicad_tool_upgrade_newer_unchanged qicad_tool_upgrade_settings qicad_tool_upgrade_settings_again
                             qicad_tool_upgrade_schematic_settings qicad_tool_upgrade_schematic_settings_written
                             qicad_tool_upgrade_settings_unversioned qicad_tool_upgrade_settings_status qicad_tool_upgrade_broken qicad_tool_upgrade_broken_unchanged
                             qicad_tool_upgrade_directory PROPERTIES FIXTURES_REQUIRED upgrade RESOURCE_LOCK upgrade)
        # `downgrade` writes each file that KiCad 10 cannot read in the newest one it can:
        # the newer fixtures' versions become its targets, the older board is left alone,
        # and what KiCad 10 has no place for is refused, with the reason, and left as it was.
        set(downgrade_source ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Downgrade)
        set(downgrade_fixture ${CMAKE_CURRENT_BINARY_DIR}/downgrade_fixture)
        set(downgrade_new ${downgrade_fixture}/new.kicad_pcb ${downgrade_fixture}/new.kicad_pro
                         ${downgrade_fixture}/new.kicad_prl ${downgrade_fixture}/new.kicad_sch ${downgrade_fixture}/new.kicad_sym)
        set(downgraded_files "new.kicad_pcb: 20261018 -> 20260206\n.*new.kicad_pro: 4 -> 3\n.*new.kicad_prl: 7 -> 5\n.*new.kicad_sch: 20261130 -> 20260306\n.*new.kicad_sym: 20261130 -> 20251024\n")
        add_test(NAME qicad_tool_downgrade_copy COMMAND ${CMAKE_COMMAND} -E copy_directory ${downgrade_source} ${downgrade_fixture})
        set_tests_properties(qicad_tool_downgrade_copy PROPERTIES FIXTURES_SETUP downgrade RESOURCE_LOCK downgrade)
        add_test(NAME qicad_tool_downgrade_dry_run COMMAND qicad_tool --dry-run downgrade --to 10 ${downgrade_new})
        set_tests_properties(qicad_tool_downgrade_dry_run PROPERTIES FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "${downgraded_files}5 file\\(s\\) to downgrade, 0 readable by KiCad 10; dry run, nothing written")
        add_test(NAME qicad_tool_downgrade COMMAND qicad_tool downgrade --to 10 ${downgrade_new} ${downgrade_fixture}/old.kicad_pcb)
        set_tests_properties(qicad_tool_downgrade PROPERTIES DEPENDS qicad_tool_downgrade_dry_run FIXTURES_REQUIRED downgrade
                             RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "${downgraded_files}5 file\\(s\\) downgraded, 1 readable by KiCad 10\n")
        add_test(NAME qicad_tool_downgrade_again COMMAND qicad_tool downgrade --to 10 ${downgrade_new} ${downgrade_fixture}/old.kicad_pcb)
        set_tests_properties(qicad_tool_downgrade_again PROPERTIES DEPENDS qicad_tool_downgrade FIXTURES_REQUIRED downgrade
                             RESOURCE_LOCK downgrade PASS_REGULAR_EXPRESSION "0 file\\(s\\) downgraded, 6 readable by KiCad 10\n")
        add_test(NAME qicad_tool_downgrade_validate COMMAND qicad_tool validate ${downgrade_new} ${downgrade_fixture}/old.kicad_pcb)
        set_tests_properties(qicad_tool_downgrade_validate PROPERTIES DEPENDS qicad_tool_downgrade FIXTURES_REQUIRED downgrade
                             RESOURCE_LOCK downgrade)
        # What KiCad 10 has no place for is refused with the reason, and nothing of the file is written.
        add_test(NAME qicad_tool_downgrade_refused COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/refused.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_refused PROPERTIES FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "refused.kicad_sch: net_chain \"C\": KiCad 10 has no net chains")
        add_test(NAME qicad_tool_downgrade_refused_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${downgrade_source}/refused.kicad_sch ${downgrade_fixture}/refused.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_refused_unchanged PROPERTIES DEPENDS qicad_tool_downgrade_refused
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade)
        # A compatible rule file is written with the version KiCad 10 uses.  A rule
        # property beyond the documented baseline, an effective lock (a known loss)
        # and a project whose root version is missing or 0 (unverified settings)
        # are refused exactly, or written or passed through with a warning when
        # lenient.
        add_test(NAME qicad_tool_downgrade_rules COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/rules.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_rules PROPERTIES DEPENDS qicad_tool_downgrade_refused FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "rules.kicad_dru: 2 -> 1\n1 file\\(s\\) downgraded, 0 readable by KiCad 10\n")
        add_test(NAME qicad_tool_downgrade_unverified_rules COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/unverified.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_unverified_rules PROPERTIES DEPENDS qicad_tool_downgrade_rules FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "rule \"Ref\": it reads `reference`, and which item properties KiCad 10 has is not documented \\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_unverified_rules_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/unverified.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_unverified_rules_lenient PROPERTIES DEPENDS qicad_tool_downgrade_unverified_rules
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "rule \"Ref\": it reads `reference`, and which item properties KiCad 10 has is not documented; written all the same")
        add_test(NAME qicad_tool_downgrade_locked COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/locked.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_locked PROPERTIES DEPENDS qicad_tool_downgrade_unverified_rules_lenient
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "known loss of editing behavior \\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_locked_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/locked.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_locked_lenient PROPERTIES DEPENDS qicad_tool_downgrade_locked
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "locked.kicad_sch: 20261130 -> 20260306\n")
        add_test(NAME qicad_tool_downgrade_unversioned COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/unversioned.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_unversioned PROPERTIES DEPENDS qicad_tool_downgrade_locked_lenient
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "whether every setting is applied is not established \\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_unversioned_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/unversioned.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_unversioned_lenient PROPERTIES DEPENDS qicad_tool_downgrade_unversioned
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "0 file\\(s\\) downgraded, 1 readable by KiCad 10\n")
        # A file already at the target's schemas is still checked member by
        # member: the known loss fails an exact run, and a permissive one
        # passes the file through unchanged with the warning.
        add_test(NAME qicad_tool_downgrade_at_target COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/at_target.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_at_target PROPERTIES DEPENDS qicad_tool_downgrade_unversioned_lenient FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "td_enabled.*known loss \\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_at_target_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/at_target.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_at_target_lenient PROPERTIES DEPENDS qicad_tool_downgrade_at_target FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "known loss; written all the same")
        add_test(NAME qicad_tool_downgrade_at_target_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${downgrade_source}/at_target.kicad_pro ${downgrade_fixture}/at_target.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_at_target_unchanged PROPERTIES DEPENDS qicad_tool_downgrade_at_target_lenient
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade)
        # Jobsets are checked member by member even at the target's schema: the
        # saved variant selection of an IPC-2581 job is a known loss, and a
        # permissive run passes the file through unchanged with the warning.
        add_test(NAME qicad_tool_downgrade_at_target_jobset COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/at_target.kicad_jobset)
        set_tests_properties(qicad_tool_downgrade_at_target_jobset PROPERTIES DEPENDS qicad_tool_downgrade_at_target_unchanged FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "variant.*known loss \\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_at_target_jobset_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/at_target.kicad_jobset)
        set_tests_properties(qicad_tool_downgrade_at_target_jobset_lenient PROPERTIES DEPENDS qicad_tool_downgrade_at_target_jobset
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "known loss; written all the same")
        add_test(NAME qicad_tool_downgrade_at_target_jobset_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${downgrade_source}/at_target.kicad_jobset ${downgrade_fixture}/at_target.kicad_jobset)
        set_tests_properties(qicad_tool_downgrade_at_target_jobset_unchanged PROPERTIES DEPENDS qicad_tool_downgrade_at_target_jobset_lenient
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade)
        # A member this library does not interpret is kept as opaque data with
        # no established effect: an exact run refuses it, and a permissive one
        # passes the file through unchanged with the warning.
        add_test(NAME qicad_tool_downgrade_unknown_member COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/unknown.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_unknown_member PROPERTIES DEPENDS qicad_tool_downgrade_at_target_jobset_unchanged FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "does not interpret.*\\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_unknown_member_lenient COMMAND qicad_tool --lenient downgrade --to 10 ${downgrade_fixture}/unknown.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_unknown_member_lenient PROPERTIES DEPENDS qicad_tool_downgrade_unknown_member FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "does not interpret.*; written all the same")
        add_test(NAME qicad_tool_downgrade_unknown_member_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${downgrade_source}/unknown.kicad_pro ${downgrade_fixture}/unknown.kicad_pro)
        set_tests_properties(qicad_tool_downgrade_unknown_member_unchanged PROPERTIES DEPENDS qicad_tool_downgrade_unknown_member_lenient
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade)
        # An area check stands on its board: without the project's board the
        # guarded call stays conditional and the exact run fails; with
        # `--project` its selector matches only a rule area of the board's own,
        # and the file converts.  A board where it can select a copper zone
        # leaves the call unverified, and a project whose board is not there
        # fails the run.
        add_test(NAME qicad_tool_downgrade_area_unsettled COMMAND qicad_tool downgrade --to 10 ${downgrade_fixture}/area.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_area_unsettled PROPERTIES DEPENDS qicad_tool_downgrade_unknown_member_unchanged FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "conditional on the board.*\\(--lenient writes it all the same\\)")
        add_test(NAME qicad_tool_downgrade_area_unsettled_unchanged COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${downgrade_source}/area.kicad_dru ${downgrade_fixture}/area.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_area_unsettled_unchanged PROPERTIES DEPENDS qicad_tool_downgrade_area_unsettled
                             FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade)
        add_test(NAME qicad_tool_downgrade_area_project COMMAND qicad_tool downgrade --to 10 --project ${downgrade_fixture}/area.kicad_pro
                 ${downgrade_fixture}/area.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_area_project PROPERTIES DEPENDS qicad_tool_downgrade_area_unsettled_unchanged FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "area.kicad_dru: 2 -> 1\n1 file\\(s\\) downgraded, 0 readable by KiCad 10\n")
        add_test(NAME qicad_tool_downgrade_area_copper COMMAND qicad_tool downgrade --to 10 --project ${downgrade_fixture}/copper.kicad_pro
                 ${downgrade_fixture}/area.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_area_copper PROPERTIES DEPENDS qicad_tool_downgrade_area_project FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade PASS_REGULAR_EXPRESSION
                             "rule \"Pads\": its area selector \"K\" can select the copper zone \"K\".*1 failed")
        add_test(NAME qicad_tool_downgrade_area_no_board COMMAND qicad_tool downgrade --to 10 --project ${downgrade_fixture}/unknown.kicad_pro
                 ${downgrade_fixture}/area.kicad_dru)
        set_tests_properties(qicad_tool_downgrade_area_no_board PROPERTIES DEPENDS qicad_tool_downgrade_area_copper FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade PASS_REGULAR_EXPRESSION "unknown.kicad_pcb")
        # `--force` writes the file whatever the checks find, each finding said
        # in a warning, without what KiCad 10 cannot read: the net chain is left
        # out.  A dry run says the warning without writing; the real run
        # converts the file.
        add_test(NAME qicad_tool_downgrade_forced_dry_run COMMAND qicad_tool --dry-run downgrade --to 10 --force ${downgrade_fixture}/forced.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_forced_dry_run PROPERTIES DEPENDS qicad_tool_downgrade_unknown_member_unchanged FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "no net chains. --force writes the file all the same")
        add_test(NAME qicad_tool_downgrade_forced COMMAND qicad_tool downgrade --to 10 --force ${downgrade_fixture}/forced.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_forced PROPERTIES DEPENDS qicad_tool_downgrade_forced_dry_run FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade
                             PASS_REGULAR_EXPRESSION "forced.kicad_sch: 20261130 -> 20260306\n1 file\\(s\\) downgraded, 0 readable by KiCad 10\n")
        add_test(NAME qicad_tool_downgrade_forced_written COMMAND ${CMAKE_COMMAND} -E cat ${downgrade_fixture}/forced.kicad_sch)
        set_tests_properties(qicad_tool_downgrade_forced_written PROPERTIES DEPENDS qicad_tool_downgrade_forced FIXTURES_REQUIRED
                             downgrade RESOURCE_LOCK downgrade PASS_REGULAR_EXPRESSION "\\(version 20260306\\).*\\(text \"Bold\""
                             FAIL_REGULAR_EXPRESSION "net_chain|locked")
        # --to takes a major version this library writes for, and 10 is the only one.
        add_test(NAME qicad_tool_downgrade_bad_release COMMAND qicad_tool downgrade --to 9 ${downgrade_fixture}/new.kicad_pcb)
        set_tests_properties(qicad_tool_downgrade_bad_release PROPERTIES FIXTURES_REQUIRED downgrade RESOURCE_LOCK downgrade
                             WILL_FAIL TRUE)
        add_test(NAME qicad_tool_check_symbols COMMAND qicad_tool check --colour never ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym)
        set_tests_properties(qicad_tool_check_symbols PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_sym: warning: R_Small: the reference is empty\n.*full.kicad_sym: warning: VCC_LOCAL: a power symbol should have one pin, not 0\n4 symbol.s. checked: 0 error.s., 2 warning.s., 1 for information")
        add_test(NAME qicad_tool_check_symbols_json COMMAND qicad_tool check --kicad 11 --json ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_symdir)
        set_tests_properties(qicad_tool_check_symbols_json PROPERTIES PASS_REGULAR_EXPRESSION "\"check\": \"power_pins\"")
        add_test(NAME qicad_tool_check_symbols_missing COMMAND qicad_tool check ${CMAKE_CURRENT_BINARY_DIR}/no-such.kicad_sym)
        set_tests_properties(qicad_tool_check_symbols_missing PROPERTIES WILL_FAIL TRUE)
        set(checked_footprints ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Checked.pretty)
        add_test(NAME qicad_tool_check_footprints COMMAND qicad_tool check --colour never ${checked_footprints})
        set_tests_properties(qicad_tool_check_footprints PROPERTIES PASS_REGULAR_EXPRESSION
                             "Checked.pretty: error: Touching: \\(0.00, -0.50\\) pad 1 and pad 2 touch on F.Cu\n.*2 footprint.s. checked: 1 error.s., 0 warning.s.")
        add_test(NAME qicad_tool_check_footprints_fails COMMAND qicad_tool check ${checked_footprints})
        set_tests_properties(qicad_tool_check_footprints_fails PROPERTIES WILL_FAIL TRUE)
        add_test(NAME qicad_tool_check_footprints_clean COMMAND qicad_tool check --kicad 11 ${checked_footprints}/Clean.kicad_mod)
        add_test(NAME qicad_tool_check_footprints_bad_release COMMAND qicad_tool check --kicad 9 ${checked_footprints})
        set_tests_properties(qicad_tool_check_footprints_bad_release PROPERTIES PASS_REGULAR_EXPRESSION "--kicad takes 10 or 11, not 9")
        # A symbol by its name, and by its file, which extends one in another of its directory.
        add_test(NAME qicad_tool_check_symbol COMMAND qicad_tool check --colour never --symbol R_Small ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym)
        set_tests_properties(qicad_tool_check_symbol PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_sym: warning: R_Small: the reference is empty\n1 symbol.s. checked: 0 error.s., 1 warning.s.\n")
        add_test(NAME qicad_tool_check_symbol_file COMMAND qicad_tool check --colour never
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_symdir/R_Small.kicad_sym)
        set_tests_properties(qicad_tool_check_symbol_file PROPERTIES PASS_REGULAR_EXPRESSION
                             "R_Small.kicad_sym: warning: R_Small: the reference is empty\n1 symbol.s. checked: 0 error.s., 1 warning.s.\n")
        add_test(NAME qicad_tool_check_symbol_unknown COMMAND qicad_tool check --symbol Nowhere ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym)
        set_tests_properties(qicad_tool_check_symbol_unknown PROPERTIES PASS_REGULAR_EXPRESSION "it has no symbol named Nowhere")
        # A project: its schematic, its board, and what each uses.  R3 is on the back, R2 turned, and R5's footprint not on the board.
        set(checked_project ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/CheckedProject/used.kicad_pro)
        # One report, of the errors of all of it, then the warnings, then one summary.
        add_test(NAME qicad_tool_check_project COMMAND qicad_tool check --colour never ${checked_project})
        set_tests_properties(qicad_tool_check_project PROPERTIES PASS_REGULAR_EXPRESSION
                             "^used.kicad_pro: error: [^\n]*: Pin not connected: pin 1 of R1\n.*\nused.kicad_pcb: error: Checked:Touching .R1, R2, R3 and 1 more.: .0.00, -0.50. pad 1 and pad 2 touch on F.Cu\n\nused.kicad_pcb: error: Invalid board outline:\n.*\n\nused.kicad_pro: warning: .*\nused.kicad_sch: warning: L:R: the reference is empty\n\nused.kicad_pcb: warning: Text not mirrored[^\n]*\n[^\n]*\n\nused.kicad_pro: 10 error.s., 4 warning.s., 0 ignored, 0 excluded. [0-9]+ of [0-9]+ rule checks run, and 1 symbol.s. and 2 footprint.s. checked. measured the zone fills stored in the board\n$")
        add_test(NAME qicad_tool_check_project_json COMMAND qicad_tool check --json ${checked_project})
        set_tests_properties(qicad_tool_check_project_json PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n  \"checked\": {.*\n  \"complete\": true,\n  \"issues\": .*\"found_in\": \"schematic\".*\"found_in\": \"board\".*\"references\": \\[[^]]*\"R4\"[^]]*\\].*\"found_in\": \"symbol\".*\n  \"project\": .*\n  \"totals\": {\n    \"errors\": 10,")
        add_test(NAME qicad_tool_check_project_without_libraries COMMAND qicad_tool check --no-libraries ${checked_project})
        set_tests_properties(qicad_tool_check_project_without_libraries PROPERTIES PASS_REGULAR_EXPRESSION " and 1 symbol.s. and 1 footprint.s. checked")
        # Several files at once, of different kinds.
        add_test(NAME qicad_tool_check_several COMMAND qicad_tool check --colour never ${checked_footprints}
                 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sym ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_clean.kicad_pcb)
        set_tests_properties(qicad_tool_check_several PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc_clean.kicad_pcb: 0 error.*\n4 symbol.s. checked: .*\n2 footprint.s. checked: 1 error")
        add_test(NAME qicad_tool_check_unknown_kind COMMAND qicad_tool check ${CMAKE_CURRENT_SOURCE_DIR}/README.md)
        set_tests_properties(qicad_tool_check_unknown_kind PROPERTIES PASS_REGULAR_EXPRESSION
                             "README.md is not a schematic, board, symbol, footprint, library or project\nusage: qicad")
        add_test(NAME qicad_tool_check_useless_option COMMAND qicad_tool check --grid 1 ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_clean.kicad_pcb)
        set_tests_properties(qicad_tool_check_useless_option PROPERTIES PASS_REGULAR_EXPRESSION "--grid does nothing for what is to be checked")
        add_test(NAME qicad_tool_check_project_rpt COMMAND qicad_tool check --rpt ${checked_project})
        set_tests_properties(qicad_tool_check_project_rpt PROPERTIES PASS_REGULAR_EXPRESSION "--rpt writes a report on one schematic or board")
        set_tests_properties(qicad_tool_check_project qicad_tool_check_project_json qicad_tool_check_project_without_libraries
                             PROPERTIES ENVIRONMENT "KICAD_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/no-kicad-settings")
        set(erc_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/full.kicad_sch)
        add_test(NAME qicad_tool_erc COMMAND qicad_tool check --colour never ${erc_fixture})
        set_tests_properties(qicad_tool_erc PROPERTIES
                             PASS_REGULAR_EXPRESSION "full.kicad_sch: error: \\(103.81, 60.00\\) on /: Pin not connected: pin 1 \\(~\\) of R1.*8 error\\(s\\), 8 warning\\(s\\), 1 ignored, 0 excluded. 61 of [0-9]+ checks run")
        # The fixture's project table names its own library, whose R differs from the copy in the schematic.
        # All of a project's top-level sheets, from its file or from one of them.
        set(top_level_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/Annotation/TopLevel)
        set(checked_pair "on /Power/: Symbol not annotated: symbol R.\n.*on /Logic/Timing/: Pin not connected: pin 1 of R.\n.*on /Logic/: Pin not connected: pin 1 of R1\n.*: 5 error\\(s\\), 0 warning\\(s\\)")
        add_test(NAME qicad_tool_erc_project COMMAND qicad_tool check --colour never --no-libraries ${top_level_fixture}/pair.kicad_pro)
        add_test(NAME qicad_tool_erc_top_level COMMAND qicad_tool check --colour never --no-libraries ${top_level_fixture}/power.kicad_sch)
        add_test(NAME qicad_tool_erc_other_top_level COMMAND qicad_tool check --colour never --no-libraries
                 --project ${top_level_fixture}/pair.kicad_pro ${top_level_fixture}/logic/logic.kicad_sch)
        add_test(NAME qicad_tool_erc_project_option COMMAND qicad_tool check --colour never --no-libraries --project ${top_level_fixture}/pair.kicad_pro)
        set_tests_properties(qicad_tool_erc_project qicad_tool_erc_top_level qicad_tool_erc_other_top_level qicad_tool_erc_project_option
                             PROPERTIES PASS_REGULAR_EXPRESSION "${checked_pair}")
        add_test(NAME qicad_tool_erc_project_rpt_json COMMAND qicad_tool check --rpt-json --no-libraries ${top_level_fixture}/power.kicad_sch)
        set_tests_properties(qicad_tool_erc_project_rpt_json PROPERTIES PASS_REGULAR_EXPRESSION
                             "\"source\": \"power.kicad_sch\",.*\"path\": \"/Power/\",.*\"path\": \"/Logic/\",.*\"path\": \"/Logic/Timing/\",")
        add_test(NAME qicad_tool_export_pdf_top_level COMMAND qicad_tool exportPdf ${top_level_fixture}/power.kicad_sch
                 ${CMAKE_CURRENT_BINARY_DIR}/top_level_sheets.pdf)
        set_tests_properties(qicad_tool_export_pdf_top_level PROPERTIES PASS_REGULAR_EXPRESSION
                             "power.kicad_sch: a top-level sheet of .*pair.kicad_pro\n.*power.kicad_sch -> .*top_level_sheets.pdf")
        add_test(NAME qicad_tool_erc_library_mismatch COMMAND qicad_tool check --colour never ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_mismatch PROPERTIES PASS_REGULAR_EXPRESSION
                             "full.kicad_sch: warning: \\(100.00, 60.00\\) on /: Symbol differs from its library's \\(\"R\" in library \"Device\"\\): symbol R1\n")
        add_test(NAME qicad_tool_erc_library_mismatch_rpt COMMAND qicad_tool check --rpt ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_mismatch_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\[lib_symbol_mismatch\\]: Symbol 'R' doesn't match copy in library 'Device'\n    . warning\n    @\\(100\\.00 mm, 60\\.00 mm\\): Symbol R1 \\[R\\]\n")
        # `--var` wins over the project's directory, so the library is not found.
        add_test(NAME qicad_tool_erc_library_unreadable COMMAND qicad_tool check --colour never --var KIPRJMOD=${CMAKE_CURRENT_BINARY_DIR}/no-such-project ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_unreadable PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: \\(100.00, 60.00\\) on /: Symbol's library or symbol not found \\(\"R\" in library \"Device\": the library \"Device\" could not be read: .*8 error\\(s\\), 8 warning\\(s\\), 1 ignored, 0 excluded. 61 of")
        add_test(NAME qicad_tool_erc_library_unreadable_rpt COMMAND qicad_tool check --rpt --var KIPRJMOD=/no-such-project ${erc_fixture})
        set_tests_properties(qicad_tool_erc_library_unreadable_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\[lib_symbol_issues\\]: The symbol library 'Device' was not found at '/no-such-project/full.kicad_sym'\n    . warning\n")
        add_test(NAME qicad_tool_erc_no_libraries COMMAND qicad_tool check --colour never --no-libraries ${erc_fixture})
        set_tests_properties(qicad_tool_erc_no_libraries PROPERTIES PASS_REGULAR_EXPRESSION
                             "8 error\\(s\\), 7 warning\\(s\\), 1 ignored, 0 excluded. 54 of [0-9]+ checks run")
        add_test(NAME qicad_tool_erc_bad_var COMMAND qicad_tool check --var NOVALUE ${erc_fixture})
        set_tests_properties(qicad_tool_erc_bad_var PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_erc_json COMMAND qicad_tool check --json ${erc_fixture})
        set_tests_properties(qicad_tool_erc_json PROPERTIES PASS_REGULAR_EXPRESSION "\"check\": \"pin_not_connected\"")
        # `;` would split a pattern, so `.` stands for it.  The read's warnings come first.
        add_test(NAME qicad_tool_erc_rpt COMMAND qicad_tool check --rpt ${erc_fixture})
        set_tests_properties(qicad_tool_erc_rpt PROPERTIES PASS_REGULAR_EXPRESSION
                             "\nERC report \\([0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:[0-9][0-9]:[0-9][0-9], Encoding UTF8\\)\nReport includes: Errors, Warnings\n\n\\*\\*\\*\\*\\* Sheet /\n\\[pin_not_connected\\]: Pin not connected\n    . error\n    @\\(103\\.81 mm, 60\\.00 mm\\): Symbol R1 Pin 1 \\[~, Passive, Line\\]\n.*\n \\*\\* ERC messages: 16  Errors 8  Warnings 8\n\n \\*\\* Ignored checks:\n    - Four or more connections at one point\n")
        add_test(NAME qicad_tool_erc_rpt_json COMMAND qicad_tool check --rpt-json --units mils ${erc_fixture})
        set_tests_properties(qicad_tool_erc_rpt_json PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n{\n    \"\\$schema\": \"https://schemas.kicad.org/erc.v1.json\",\n    \"source\": \"full.kicad_sch\",.*\"coordinate_units\": \"mils\",.*\"type\": \"pin_not_connected\",.*\"ignored_checks\": \\[")
        add_test(NAME qicad_tool_erc_two_formats COMMAND qicad_tool check --rpt --rpt-json ${erc_fixture})
        set_tests_properties(qicad_tool_erc_two_formats PROPERTIES PASS_REGULAR_EXPRESSION
                             "qicad check: give only one of --json, --rpt and --rpt-json\nusage: qicad")
        # The project's fp-lib-table has Local, with R_0603, and not Elsewhere.
        add_test(NAME qicad_tool_erc_footprints COMMAND qicad_tool check --rpt ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/erc_footprints/footprints.kicad_sch)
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
        set_tests_properties(qicad_tool_install_library_usage PROPERTIES PASS_REGULAR_EXPRESSION "installLibrary \\[OPTIONS\\] URL\n.*-t, --to DIRECTORY ")
        set(drc_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc.kicad_pcb)
        set(drc_clean_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_clean.kicad_pcb)
        string(ASCII 27 esc)
        add_test(NAME qicad_tool_drc COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc PROPERTIES
                             PASS_REGULAR_EXPRESSION "28 error\\(s\\), 31 warning\\(s\\), 1 ignored, 1 excluded. 61 of [0-9]+ checks run. measured the zone fills"
                             FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_groups COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_groups PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: error: Clearance violations in GND and VCC:\n    \\(  0\\.00,   0\\.10\\) GND track and VCC track on F\\.Cu\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n                     Required by net class Default\n    \\(  0\\.00,  80\\.10\\) GND track and VCC track on F\\.Cu\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n                     Required by net class Default\n\n")
        add_test(NAME qicad_tool_drc_group_names COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_group_names PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violations in /USB/Port 1/\\{D\\+, D-\\}:\n    \\(  0\\.00, 100\\.10\\) D\\+ track and D- track on F\\.Cu")
        add_test(NAME qicad_tool_drc_single COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_single PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: error: Short in GND and SIG:\n    \\( 39\\.50,  -0\\.10\\) GND pad 1 of R1 and SIG track on F\\.Cu\n\n")
        add_test(NAME qicad_tool_drc_tight COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_tight PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violation in TIGHT1 and TIGHT2:\n    \\(  0\\.00, 140\\.10\\) TIGHT1 track and TIGHT2 track on F\\.Cu\n                     \\(clearance: 0\\.195mm, required: 0\\.2mm\\)\n")
        add_test(NAME qicad_tool_drc_bracketed_slash COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_bracketed_slash PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Clearance violation in /MCU/~\\{PSU/En\\} and GND:\n    \\(  0\\.00, 124\\.10\\) ~\\{PSU/En\\} track and GND track on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_line_order COMMAND qicad_tool check ${drc_fixture})
        set_tests_properties(qicad_tool_drc_line_order PROPERTIES PASS_REGULAR_EXPRESSION
                             "Clearance violations in ORDER1 and ORDER2:\n    \\( 20\\.00, 152\\.10\\) [^\n]* on F\\.Cu\n.*\\( 20\\.00, 154\\.10\\) [^\n]* on F\\.Cu\n.*\\( 30\\.00, 150\\.10\\) [^\n]* on F\\.Cu\n.*\\(  5\\.00, 150\\.10\\) [^\n]* on B\\.Cu\n")
        set(drc_holes_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_holes.kicad_pcb)
        add_test(NAME qicad_tool_drc_holes COMMAND qicad_tool check ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_holes PROPERTIES PASS_REGULAR_EXPRESSION
                             "11 error\\(s\\), 12 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_hole_clearance COMMAND qicad_tool check ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_hole_clearance PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Hole clearance violation in GND and VCC:\n    \\( 0\\.00,  0\\.15\\) GND via hole and VCC track on In1\\.Cu\n +\\(clearance: 0\\.1mm, required: 0\\.25mm\\)\n +Required by the default\n")
        add_test(NAME qicad_tool_drc_hole_figures COMMAND qicad_tool check ${drc_holes_fixture})
        set_tests_properties(qicad_tool_drc_hole_figures PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Hole aspect ratio too high in GND:\n    \\( 0\\.00, 30\\.00\\) GND via hole\n +\\(measured: 10\\.67, at most: 8\\)\n")
        set(drc_edges_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_edges.kicad_pcb)
        add_test(NAME qicad_tool_drc_edges COMMAND qicad_tool check ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_edges PROPERTIES PASS_REGULAR_EXPRESSION
                             "3 error\\(s\\), 3 warning\\(s\\), 1 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_edge_clearance COMMAND qicad_tool check ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_edge_clearance PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Board edge clearance violation in GND:\n    \\( 5\\.00,  0\\.00\\) board edge and GND track on F\\.Cu\n +\\(clearance: 0\\.3mm, required: 0\\.5mm\\)\n +Required by the default\n")
        add_test(NAME qicad_tool_drc_physical COMMAND qicad_tool check ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_physical PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Physical clearance violation in \\(no net\\):\n    \\(10\\.00, 10\\.10\\) graphic and graphic on F\\.Silkscreen\n +\\(clearance: 0\\.1mm, required: 0\\.3mm\\)\n +Required by rule \"silk apart\"\n")
        add_test(NAME qicad_tool_drc_outside COMMAND qicad_tool check ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_outside PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Copper outside the board in VCC:\n    \\( 5\\.00, -5\\.00\\) VCC track on \"Bottom Copper\"\n")
        add_test(NAME qicad_tool_drc_text_on_edge COMMAND qicad_tool check ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_text_on_edge PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Text on the board edge layer:\n    \\(20\\.00, 30\\.00\\) text \"rev A\" on Edge\\.Cuts\n")
        set(drc_items_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_items.kicad_pcb)
        add_test(NAME qicad_tool_drc_items COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_items PROPERTIES PASS_REGULAR_EXPRESSION
                             "8 error\\(s\\), 9 warning\\(s\\), 1 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_track_angle COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_track_angle PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Track angle out of range in GND:\n    \\(25\\.00,  5\\.00\\) GND track and GND track on F\\.Cu\n +\\(measured: 90°, required: 135°\\)\n +Required by rule \"gentle\"\n")
        add_test(NAME qicad_tool_drc_keepout COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_keepout PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Item not allowed in GND:\n    \\(19\\.70, 20\\.00\\) zone no copper and GND via on F\\.Cu\n +\\(via not allowed\\)\n")
        add_test(NAME qicad_tool_drc_assertion COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_assertion PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Assertion failed:\n    \\(10\\.00, 34\\.00\\) footprint J1 on F\\.Cu\n +\\(A\\.Reference == 'U1'\\)\n")
        add_test(NAME qicad_tool_drc_dangling COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_dangling PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Dangling via in VCC:\n    \\(10\\.00, 20\\.00\\) VCC via\n")
        add_test(NAME qicad_tool_drc_connection COMMAND qicad_tool check ${drc_items_fixture})
        set_tests_properties(qicad_tool_drc_connection PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Connection too narrow in VCC:\n    \\( 8\\.00, 33\\.90\\) VCC zone on F\\.Cu\n +\\(measured: 0\\.2mm, required: 0\\.3mm\\)\n")
        set(drc_connectivity_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_connectivity.kicad_pcb)
        add_test(NAME qicad_tool_drc_connectivity COMMAND qicad_tool check ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_connectivity PROPERTIES PASS_REGULAR_EXPRESSION
                             "3 error\\(s\\), 2 warning\\(s\\), 2 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_unconnected COMMAND qicad_tool check ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_unconnected PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Missing connections in GND:\n    \\(10\\.00, 10\\.00\\) GND pad 1 of R1 and GND zone\n    \\(40\\.00, 10\\.00\\) GND pad 1 of R2 and GND zone\n")
        add_test(NAME qicad_tool_drc_starved COMMAND qicad_tool check ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_starved PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Starved thermal relief in GND:\n    \\(10\\.00, 10\\.00\\) GND zone and GND pad 1 of R1 on F\\.Cu\n +\\(measured: 1, required: 2\\)\n")
        add_test(NAME qicad_tool_drc_isolated COMMAND qicad_tool check ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_isolated PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Isolated copper in GND:\n    \\(25\\.00,  0\\.00\\) GND zone on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_dangling_track COMMAND qicad_tool check ${drc_connectivity_fixture})
        set_tests_properties(qicad_tool_drc_dangling_track PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Dangling track in GND:\n    \\(45\\.00, 10\\.00\\) GND end of track on F\\.Cu\n")
        set(drc_footprints_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_footprints.kicad_pcb)
        add_test(NAME qicad_tool_drc_footprints COMMAND qicad_tool check ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_footprints PROPERTIES PASS_REGULAR_EXPRESSION
                             "2 error\\(s\\), 2 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_courtyards COMMAND qicad_tool check ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_courtyards PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Overlapping courtyards:\n    \\(11\\.80,  9\\.00\\) footprint R1 and footprint J1 on F\\.CrtYd\n\n.*error: Plated hole in a courtyard:\n    \\(11\\.30, 10\\.00\\) hole of pad 1 of J2 and footprint R1 on F\\.CrtYd\n")
        add_test(NAME qicad_tool_drc_silkscreen COMMAND qicad_tool check ${drc_footprints_fixture})
        set_tests_properties(qicad_tool_drc_silkscreen PROPERTIES PASS_REGULAR_EXPRESSION
                             "warning: Silkscreen clipped by solder mask:\n    \\( 8\\.94, 10\\.00\\) graphic of R1 and GND pad 1 of R1 on F\\.SilkS\n\ndrc_footprints\\.kicad_pcb: warning: Silkscreen too near the board edge:\n    \\(30\\.00,  4\\.37\\) board edge and text \"EDGE\" on F\\.SilkS\n")
        set(drc_mask_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_mask.kicad_pcb)
        add_test(NAME qicad_tool_drc_mask COMMAND qicad_tool check ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_mask PROPERTIES PASS_REGULAR_EXPRESSION
                             "2 error\\(s\\), 0 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_mask_bridge COMMAND qicad_tool check ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_mask_bridge PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Solder mask bridges in GND and VCC:\n    \\(10\\.00,  9\\.50\\) GND pad 1 of C1 and VCC pad 2 of C1 on F\\.Mask\n    \\(20\\.00,  9\\.50\\) GND pad 1 of C2 and VCC pad 2 of C2 on F\\.Mask\n\n")
        set(drc_lengths_fixture ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_lengths.kicad_pcb)
        add_test(NAME qicad_tool_drc_lengths COMMAND qicad_tool check ${drc_lengths_fixture})
        set_tests_properties(qicad_tool_drc_lengths PROPERTIES PASS_REGULAR_EXPRESSION
                             "5 error\\(s\\), 0 warning\\(s\\), 0 ignored, 0 excluded. 61 of [0-9]+ checks run")
        add_test(NAME qicad_tool_drc_pairs COMMAND qicad_tool check ${drc_lengths_fixture})
        set_tests_properties(qicad_tool_drc_pairs PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: diff pair gap out of range in /USB/\\{D\\+, D-\\}:\n    \\(32\\.50,  9\\.85\\) D\\+ track and D- track on F\\.Cu\n                   \\(measured: 2\\.2mm, at most: 0\\.25mm\\)\n.*error: diff pair uncoupled length too long in /USB/\\{D\\+, D-\\}:\n    \\( 5\\.00,  9\\.85\\) D\\+ track, D\\+ track, D- track, D- track and D- track\n                   \\(measured: 7\\.83mm, at most: 4mm\\)\n")
        add_test(NAME qicad_tool_drc_no_outline COMMAND qicad_tool check ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/legacy.kicad_pcb)
        set_tests_properties(qicad_tool_drc_no_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Invalid board outline:\n    \\( 5\\.94, 10\\.44\\) the board on Edge\\.Cuts\n")
        add_test(NAME qicad_tool_drc_outline COMMAND qicad_tool check ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_outline.kicad_pcb)
        set_tests_properties(qicad_tool_drc_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "error: Invalid board outline:\n    \\(0\\.00,  0\\.00\\) board edge and board edge on Edge\\.Cuts\n +\\(not a closed shape\\)\n\n.*1 error\\(s\\), 1 warning\\(s\\)")
        add_test(NAME qicad_tool_drc_colour_never COMMAND qicad_tool check --colour never ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_never PROPERTIES PASS_REGULAR_EXPRESSION "28 error" FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_colour_unknown COMMAND qicad_tool check --colour sometimes ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_unknown PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_drc_colour_full COMMAND qicad_tool check --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_full PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             "${esc}\\[1;31merror${esc}\\[0m: Clearance violations in ${esc}\\[1;38;2;255;255;255;48;2;0;120;200mGND${esc}\\[0m and ${esc}\\[1;38;2;255;255;255;48;2;200;0;0mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_layer COMMAND qicad_tool check --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_layer PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             " on ${esc}\\[1;38;2;0;0;0;48;2;230;70;60mF\\.Cu${esc}\\[0m\n")
        add_test(NAME qicad_tool_drc_colour_layer_name COMMAND qicad_tool check --colour always ${drc_edges_fixture})
        set_tests_properties(qicad_tool_drc_colour_layer_name PROPERTIES ENVIRONMENT "COLORTERM=truecolor" PASS_REGULAR_EXPRESSION
                             " on ${esc}\\[1;38;2;0;0;0;48;2;240;240;220mF\\.Silkscreen${esc}\\[0m\n")
        add_test(NAME qicad_tool_drc_colour_palette COMMAND qicad_tool check --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_palette PROPERTIES ENVIRONMENT "TERM=xterm-256color" ENVIRONMENT_MODIFICATION "COLORTERM=unset:" PASS_REGULAR_EXPRESSION
                             "in ${esc}\\[1;38;5;16;48;5;32mGND${esc}\\[0m and ${esc}\\[1;38;5;231;48;5;160mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_basic COMMAND qicad_tool check --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_basic PROPERTIES ENVIRONMENT "TERM=xterm" ENVIRONMENT_MODIFICATION "COLORTERM=unset:" PASS_REGULAR_EXPRESSION
                             "in ${esc}\\[1;30;46mGND${esc}\\[0m and ${esc}\\[1;97;41mVCC${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_colour_warning COMMAND qicad_tool check --colour always ${drc_fixture})
        set_tests_properties(qicad_tool_drc_colour_warning PROPERTIES PASS_REGULAR_EXPRESSION
                             "${esc}\\[1;33mwarning${esc}\\[0m: Clearance violation in ${esc}\\[1mWIDE1${esc}\\[0m and ${esc}\\[1mWIDE2${esc}\\[0m:\n")
        add_test(NAME qicad_tool_drc_all COMMAND qicad_tool check --all ${drc_fixture})
        set_tests_properties(qicad_tool_drc_all PROPERTIES PASS_REGULAR_EXPRESSION
                             "drc\\.kicad_pcb: excluded: Clearance violation in GND and NEAR:\n    \\(  0\\.00,  40\\.10\\) GND track and NEAR track on F\\.Cu \\(excluded: reviewed\\)\n                     \\(clearance: 0\\.1mm, required: 0\\.2mm\\)\n.*not run: creepage \\(needs_generated_data\\)")
        add_test(NAME qicad_tool_drc_json COMMAND qicad_tool check --json ${drc_fixture})
        set_tests_properties(qicad_tool_drc_json PROPERTIES PASS_REGULAR_EXPRESSION "\"error_type\": \"DRCET_SHORTING_ITEMS\"")
        # `;` would split a pattern, so `.` stands for it.
        add_test(NAME qicad_tool_drc_rpt COMMAND qicad_tool check --rpt ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt PROPERTIES
                             PASS_REGULAR_EXPRESSION "^\\*\\* Drc report for drc\\.kicad_pcb \\*\\*\n\\*\\* Created on [0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:[0-9][0-9]:[0-9][0-9] \\*\\*\n\\*\\* Report includes: Errors, Warnings \\*\\*\n\n\\*\\* Found 44 DRC violations \\*\\*\n\\[clearance\\]: Clearance violation \\(netclass 'Default' clearance 0\\.2000 mm. actual 0\\.1000 mm\\)\n    Rule: netclass 'Default'. error\n    @\\(0\\.0000 mm, 0\\.0000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n    @\\(0\\.0000 mm, 0\\.3000 mm\\): Track \\[VCC\\] on F\\.Cu, length 10\\.0000 mm\n.*\n\\[shorting_items\\]: Items shorting two nets \\(nets GND and SIG\\)\n    Local override. error\n    @\\(40\\.0000 mm, 0\\.0000 mm\\): Pad 1 \\[GND\\] of R1 on F\\.Cu\n    @\\(35\\.0000 mm, 0\\.0000 mm\\): Track \\[SIG\\] on F\\.Cu, length 10\\.0000 mm\n"
                             FAIL_REGULAR_EXPRESSION "${esc}")
        add_test(NAME qicad_tool_drc_rpt_end COMMAND qicad_tool check --rpt ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_end PROPERTIES PASS_REGULAR_EXPRESSION
                             "\n\\*\\* Found 15 unconnected pads \\*\\*\n\\[unconnected_items\\]: .*\\[unconnected_items\\]: Missing connection between items\n    Local override. error\n    @\\(0\\.0000 mm, 40\\.3000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n    @\\(0\\.0000 mm, 80\\.0000 mm\\): Track \\[GND\\] on F\\.Cu, length 10\\.0000 mm\n\n\\*\\* Found 0 Footprint errors \\*\\*\n\n\\*\\* Ignored checks \\*\\*\n    - Footprint has no courtyard defined\n    - Track endpoint not centered on via\n    - Tuning profile track geometries\n    - Footprint doesn't match symbol's footprint filters\n    - Footprint component type doesn't match footprint pads\n\n\\*\\* End of Report \\*\\*\n$")
        add_test(NAME qicad_tool_drc_rpt_all COMMAND qicad_tool check --rpt --all ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_all PROPERTIES PASS_REGULAR_EXPRESSION
                             "Report includes: Errors, Warnings, Ignored, Exclusions \\*\\*\n\n\\*\\* Found 46 DRC violations \\*\\*\n.*\\[missing_courtyard\\]: Footprint has no courtyard defined\n    Local override. ignore\n.*\\[clearance\\]: Clearance violation \\(netclass 'Default' clearance 0\\.2000 mm. actual 0\\.1000 mm\\)\n    Rule: netclass 'Default'. excluded \\(reviewed\\)\n    @\\(0\\.0000 mm, 40\\.0000 mm\\): Track \\[NEAR\\]")
        add_test(NAME qicad_tool_drc_rpt_outline COMMAND qicad_tool check --rpt ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/drc_outline.kicad_pcb)
        set_tests_properties(qicad_tool_drc_rpt_outline PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[invalid_outline\\]: Board has malformed outline \\(not a closed shape\\)\n    Local override. error\n    @\\(0\\.0000 mm, 0\\.0000 mm\\): Segment on Edge\\.Cuts\n")
        add_test(NAME qicad_tool_drc_rpt_mask COMMAND qicad_tool check --rpt ${drc_mask_fixture})
        set_tests_properties(qicad_tool_drc_rpt_mask PROPERTIES PASS_REGULAR_EXPRESSION
                             "\\[solder_mask_bridge\\]: Front solder mask aperture bridges items with different nets\n    Rule: board setup solder mask min width. error\n    @\\(9\\.4000 mm, 10\\.0000 mm\\): Pad 1 \\[GND\\] of C1 on F\\.Cu\n")
        add_test(NAME qicad_tool_drc_rpt_or_json COMMAND qicad_tool check --rpt --json ${drc_fixture})
        set_tests_properties(qicad_tool_drc_rpt_or_json PROPERTIES PASS_REGULAR_EXPRESSION "usage: qicad")
        add_test(NAME qicad_tool_drc_refill COMMAND qicad_tool check --refill-zones ${drc_clean_fixture})
        set_tests_properties(qicad_tool_drc_refill PROPERTIES PASS_REGULAR_EXPRESSION "0 error\\(s\\).*filled the zones first")
        add_test(NAME qicad_tool_drc_named_files COMMAND qicad_tool check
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
        set_tests_properties(kicad_show_symbol_library_normalized PROPERTIES PASS_REGULAR_EXPRESSION "\\(version 20261130\\)")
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
