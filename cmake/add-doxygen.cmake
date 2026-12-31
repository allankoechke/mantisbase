# Add docs option, only if Doxygen is installed
find_package(Doxygen)
if(DOXYGEN_FOUND)
    include(FetchContent)
    # Keep this version in sync with website/scripts/lib/cpp.mjs.
    FetchContent_Declare(
            doxygen-awesome-css
            URL https://github.com/jothepro/doxygen-awesome-css/archive/refs/tags/v2.5.0.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(doxygen-awesome-css)

    # Save the location the files were cloned into
    # This allows us to get the path to doxygen-awesome.css
    FetchContent_GetProperties(doxygen-awesome-css SOURCE_DIR AWESOME_CSS_DIR)

    # Generate the Doxyfile
    set(DOXYFILE_IN ${CMAKE_CURRENT_SOURCE_DIR}/doc/Doxyfile.in)
    set(DOXYFILE_OUT ${CMAKE_CURRENT_BINARY_DIR}/Doxyfile)
    set(DOXY_VERSION v${PROJECT_VERSION})
    set(DOXY_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/docs)
    set(DOXY_THEME_DIR ${CMAKE_CURRENT_SOURCE_DIR}/website/doxygen)
    set(DOXY_MAINPAGE ${DOXY_THEME_DIR}/mainpage.md)
    set(DOXY_TAGFILE "")
    file(MAKE_DIRECTORY ${DOXY_OUTPUT})

    configure_file(${DOXYFILE_IN} ${DOXYFILE_OUT} @ONLY)

    add_custom_target(mantisbase-docs
            COMMAND ${DOXYGEN_EXECUTABLE} ${DOXYFILE_OUT}
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
            COMMENT "Generating C++ API documentation with Doxygen"
            VERBATIM
    )
else()
    message("-- Doxygen not installed, skipping building docs")
endif()
