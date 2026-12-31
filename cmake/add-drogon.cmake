if(WIN32)
    add_definitions(-D_WIN32_WINNT=0x0A00)
endif()

# Build jsoncpp from source (required by Drogon)
set(JSONCPP_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_POST_BUILD_UNITTEST OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_CMAKE_PACKAGE OFF CACHE BOOL "" FORCE)
set(BUILD_OBJECT_LIBS OFF CACHE BOOL "" FORCE)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/jsoncpp)
target_include_directories(mantisbase
        PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/jsoncpp/include
)

set(JSONCPP_INCLUDE_DIRS
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/jsoncpp/include
        CACHE PATH "" FORCE)

set(JSONCPP_LIBRARIES
        jsoncpp_static
        CACHE STRING "" FORCE)

# Put our FindJsoncpp.cmake shim on the module path so Drogon uses the
# FetchContent-built jsoncpp instead of searching system paths.
# list(INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_LIST_DIR}")

# Disable all non-core Drogon features
set(BUILD_CTL OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_ORM OFF CACHE BOOL "" FORCE)
set(BUILD_BROTLI OFF CACHE BOOL "" FORCE)
set(BUILD_YAML_CONFIG OFF CACHE BOOL "" FORCE)
set(BUILD_DOC OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# Disable TLS in Trantor (wolfSSL handles JWT signing separately)
set(TRANTOR_USE_TLS "none" CACHE STRING "" FORCE)

# Use std::filesystem (C++20 is set project-wide)
set(HAS_STD_FILESYSTEM_PATH ON CACHE BOOL "" FORCE)

# Add drogon sub dir
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/drogon)

# Trantor publishes _WIN32_WINNT=0x0601 on MinGW. Combined with the 0x0A00
# define above, every dependent TU warns about a macro redefinition. Keep the
# Windows 10 value and drop trantor's older one without editing 3rdParty.
if(WIN32 AND TARGET trantor)
    foreach(_mb_winnt_prop COMPILE_DEFINITIONS INTERFACE_COMPILE_DEFINITIONS)
        get_target_property(_mb_winnt_defs trantor ${_mb_winnt_prop})
        if(_mb_winnt_defs)
            set(_mb_winnt_kept "")
            foreach(_mb_winnt_def IN LISTS _mb_winnt_defs)
                if(NOT _mb_winnt_def MATCHES "(^|-D)_WIN32_WINNT=")
                    list(APPEND _mb_winnt_kept "${_mb_winnt_def}")
                endif()
            endforeach()
            set_property(TARGET trantor PROPERTY ${_mb_winnt_prop} ${_mb_winnt_kept})
        endif()
    endforeach()
endif()

# Fix for macOS BYTE_ORDER detection on sha1.cc compilation
if(APPLE)
    if(TARGET trantor)
        target_compile_definitions(trantor PRIVATE
                BYTE_ORDER=1234
                LITTLE_ENDIAN=1234
                BIG_ENDIAN=4321
        )
    endif()
endif()


# Drogon's install(EXPORT "DrogonTargets") requires all linked targets to be
# in an export set. Add jsoncpp_static so cmake generate doesn't fail.
install(TARGETS jsoncpp_static EXPORT DrogonTargets
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
)

target_link_libraries(mantisbase PUBLIC Drogon::Drogon)

if(WIN32)
    target_link_libraries(mantisbase PUBLIC ws2_32 rpcrt4 iphlpapi crypt32)
endif()