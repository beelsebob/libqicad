# The `docs` target: the reference documentation, made by Doxygen from the
# comments in the source.  It makes two, side by side: docs/api, the public API,
# and docs/project, the whole project.  Their settings are in docs/doxygen.
# Doxygen is not needed for anything else, so without it there is no target.
find_program(QICAD_DOXYGEN NAMES doxygen DOC "Doxygen, which makes the reference documentation (the docs target)")
if(QICAD_DOXYGEN)
    # Doxygen makes the last directory of a path only, and each reference afresh:
    # what is left of an older one would still be found by its search.
    add_custom_target(docs
        COMMAND ${CMAKE_COMMAND} -E rm -rf docs/api docs/project
        COMMAND ${CMAKE_COMMAND} -E env QICAD_VERSION=${PROJECT_VERSION} ${QICAD_DOXYGEN} docs/doxygen/PublicAPI.doxyfile
        COMMAND ${CMAKE_COMMAND} -E env QICAD_VERSION=${PROJECT_VERSION} ${QICAD_DOXYGEN} docs/doxygen/WholeProject.doxyfile
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Making the reference documentation in docs/api and docs/project"
        VERBATIM)
endif()
