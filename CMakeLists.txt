cmake_minimum_required(VERSION 3.22)
set(CMAKE_CXX_STANDARD 20)

# For the project version, update it across the following files.
# The Python package reads project(MantisBase VERSION ...) from this file.
# A pre-release git tag vX.Y.Z-alpha.N, -beta.N, or -rc.N publishes the
# Python package as X.Y.ZaN, X.Y.ZbN, or X.Y.ZrcN. CMake stays X.Y.Z.
# CMakeLists.txt
# doc/docker.md
# docker/Dockerfile
# docker/docker-compose.yaml
project(MantisBase VERSION 0.5.0)

# Set output directories to match SOCI's
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

option(MB_SCRIPTING_ENABLED "Enable JS Scripting vis duktape" ON)
option(MB_BUILD_BINDINGS "Build Python bindings" OFF)

# Flag for building deps as shared/static libs
option(MB_SHARED_DEPS "Build MantisBase as a shared library" FALSE)
option(MB_BUILD_SHARED_LIB "Build MantisBase as a shared library" OFF) # Override static build to also have shared lib built
option(MB_ENABLE_ASAN "Enable ASAN for mantisbase build" OFF)

# Enforce PIC in all binaries
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# If we are building shared deps (dynamic linking)
if(MB_SHARED_DEPS)
    set(BUILD_SHARED_LIBS TRUE)
    set(MB_LIB_TYPE SHARED)
    set(USE_STATIC_LIBS_ONLY OFF)
    message("-- Building MantisBase dynamic libs")
else() # We are linking statically
    set(BUILD_SHARED_LIBS FALSE)
    set(MB_LIB_TYPE STATIC)
    set(USE_STATIC_LIBS_ONLY ON)

    # For static builds, embed libstdgcc and libstdc++ to avoid binary loading fails
    # due to mismatch libstd* libs.
    if(WIN32)
        if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # Fully static executables only. -static must not be a global
            # compile/link flag: it would also bake libstdc++ into
            # mantisbase-dll, while the MinGW Python extension uses the
            # shared libstdc++. Two copies segfault in `import mantisbase`.
            set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static")
            # GCC 16 + -Os references a std::string constructor that
            # libstdc++-6.dll does not export (PR 125359). Keep every MinGW
            # C++ TU off that path so loading the DLL does not fail with
            # "procedure could not be found". The flag is C++-only; zlib and
            # other C sources warn if it is passed globally.
            add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-declone-ctor-dtor>)
            message("-- Building MantisBase static libs (Windows MinGW fully static executables)")
        endif ()
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # Static libstdc++ is applied to executables only (mb_static_cxx_runtime).
        # Putting it in CMAKE_CXX_FLAGS also links it into mantisbase-dll, and
        # the Python extension then loads a second libstdc++. SOCI casts and
        # C++ exceptions across that boundary throw std::bad_cast.
        message("-- Building MantisBase static libs")
    else()
        message("-- Building MantisBase static libs (no runtime static flags for ${CMAKE_CXX_COMPILER_ID})")
    endif()
endif()

set( MB_SOURCES
        src/mantisbase.cpp
        src/core/database.cpp
        src/core/router.cpp
        src/core/route_registry.cpp
        src/core/auth.cpp

        # Logging
        src/core/logger/logger.cpp
        src/core/logger/log_database.cpp

        # Expression evaluator
        src/core/expr_evaluator.cpp

        # Utilities
        src/utils/auth_utils.cpp
        src/utils/string_utils.cpp
        src/utils/path_utils.cpp
        src/utils/date_utils.cpp
        src/utils/field_crypto.cpp
        src/utils/name_id.cpp

        include/mantisbase/core/private-impl/soci_custom_types.hpp
        include/mantisbase/config.hpp.in

        src/core/kv_store.cpp
        src/core/files.cpp
        src/core/context_store.cpp

        src/core/realtime_ws.cpp
        src/core/oauth.cpp
        src/core/api_keys.cpp
        src/core/api_key_permissions.cpp
        src/core/router_oauth.cpp
        src/core/router_api_keys.cpp
        src/core/backup.cpp
        src/core/migrations.cpp
        src/core/router_backup.cpp
        src/core/update.cpp
        src/core/router_update.cpp
        src/core/metrics.cpp
        src/utils/crypto_utils.cpp

        src/core/models/entity.cpp
        src/core/models/entity_crud.cpp
        src/core/models/entity_query.cpp
        src/core/models/list_rule.cpp
        src/core/models/entity_expand.cpp
        src/core/models/entity_batch.cpp
        src/parse_cmd.cpp

        src/core/models/validators.cpp
        src/core/middlewares.cpp

        src/core/models/entity_schema.cpp
        src/core/models/entity_schema_base_fields.cpp
        src/core/models/entity_schema_crud.cpp
        src/core/models/entity_schema_field.cpp
        src/core/models/int_precision.cpp
        src/core/models/entity_routes_handlers.cpp
        src/core/models/entity_schema_routes_handlers.cpp

        src/core/exceptions.cpp
        src/core/router_internals.cpp
        src/core/http_request.cpp
        src/core/http_response.cpp
        src/core/models/access_rules.cpp

        src/core/realtime.cpp
        src/core/realtime_session.cpp
        src/core/realtime_hub.cpp
        src/core/sse_session.cpp
        src/core/sse_mgr.cpp
        src/core/http.cpp
        src/core/types.cpp
        src/core/email.cpp
        src/core/smtp_client.cpp

        include/mantisbase/utils/snowflake.hpp
)

if(MB_SCRIPTING_ENABLED)
    list(APPEND MB_SOURCES
        src/scripting/scripting_engine.cpp
        src/scripting/hooks.cpp
        src/scripting/router_scripting.cpp
        src/scripting/bindings/app_bindings.cpp
        src/scripting/bindings/entity_bindings.cpp
        src/scripting/bindings/utils_bindings.cpp
        src/scripting/bindings/database_bindings.cpp
        src/scripting/bindings/request_bindings.cpp
        src/scripting/bindings/response_bindings.cpp
        src/scripting/bindings/router_bindings.cpp
        src/scripting/bindings/settings_bindings.cpp
        src/scripting/bindings/auth_bindings.cpp
        src/scripting/bindings/mailer_bindings.cpp
        src/scripting/bindings/middleware_bindings.cpp
        src/scripting/bindings/files_bindings.cpp
        src/scripting/bindings/logs_bindings.cpp
        src/scripting/bindings/realtime_bindings.cpp
        src/scripting/bindings/http_bindings.cpp
        src/scripting/bindings/migration_bindings.cpp
        src/scripting/http_client.cpp
        src/scripting/migration_schemas.cpp
        src/scripting/script_entity.cpp
        src/scripting/module_loader.cpp
        src/scripting/workers.cpp
    )
endif()

# Add library
add_library(mantisbase ${MB_LIB_TYPE} ${MB_SOURCES})
add_library(mb::static ALIAS mantisbase)
target_compile_definitions(mantisbase PUBLIC MANTISBASE_STATIC)

if(NOT MB_SHARED_DEPS AND MB_BUILD_SHARED_LIB)
    message("-- Building release shared library separate from runtime binary")
    add_library(mantisbase-dll SHARED ${MB_SOURCES})
    add_library(mb::shared ALIAS mantisbase-dll)
    target_compile_definitions(mantisbase-dll PRIVATE MantisBase_EXPORTS)
    set_target_properties(mantisbase-dll PROPERTIES
        OUTPUT_NAME mantisbase
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        WINDOWS_EXPORT_ALL_SYMBOLS ON
    )
    if(WIN32 AND NOT MSVC)
        # WINDOWS_EXPORT_ALL_SYMBOLS is implemented for MSVC only. MANTISBASE_API
        # is visibility("default") on MinGW, not dllexport: one dllexport makes
        # lld export only those symbols, so drogon/soci vtables the Python
        # extension imports are missing and the first use segfaults.
        # --export-all-symbols still covers GNU ld. Requires SOCI_LTO=OFF
        # (see cmake/add-soci.cmake): ld auto-export plus LTO rejects template
        # symbols ("symbol wrong type").
        target_link_options(mantisbase-dll PRIVATE "-Wl,--export-all-symbols")
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # Provide std::format / std::call_once symbols that libstdc++-6.dll
            # does not export, including __once_proxy so call_once does not
            # jump through libstdc++'s empty thread-local. See
            # src/platform/mingw_libstdcxx_compat.cpp. Leave the format
            # instantiation as a COMDAT. -fno-weak makes the libstdc++ vtables
            # this file emits strong, and they then collide with every other TU.
            target_sources(mantisbase-dll PRIVATE
                src/platform/mingw_libstdcxx_compat.cpp)
        endif()
    endif()
endif()

# Executables only. GCC has no -shared-libstdc++; the shared library keeps
# the system runtime by not passing -static-libstdc++. A private copy in
# libmantisbase.so breaks SOCI casts in the Python extension (std::bad_cast).
function(mb_static_cxx_runtime target)
    if(NOT MB_SHARED_DEPS AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT WIN32)
        target_link_options(${target} PRIVATE -static-libgcc -static-libstdc++)
    endif()
endfunction()

# Add main executable
add_executable(mantisbase_app src/main.cpp)
mb_static_cxx_runtime(mantisbase_app)

# Ensure resultant name is always `mantisbase` for the app despite targets names for consistency
set_target_properties(mantisbase_app PROPERTIES OUTPUT_NAME mantisbase)

if(MB_SCRIPTING_ENABLED)
    message("-- Enabling MantisBase Scripting via Duktape")
    target_compile_definitions(mantisbase PRIVATE MB_SCRIPTING_ENABLED=1)
    if(TARGET mantisbase-dll)
        target_compile_definitions(mantisbase-dll PRIVATE MB_SCRIPTING_ENABLED=1)
    endif()
endif (MB_SCRIPTING_ENABLED)

# ZLIB Build
include(cmake/add-zlib.cmake)

# Add UUID dep for drogon
include(cmake/add-uuid.cmake)

# Add Drogon HTTP framework
include(cmake/add-drogon.cmake)

# Add the independent FMT package
include(cmake/add-fmt.cmake)

# SPDLOG inclusion
include(cmake/add-spdlog.cmake)

# Add JSON
include(cmake/add-json.cmake)

# Add SOCI
include(cmake/add-soci.cmake)

# Add wolfssl library
include(cmake/add-wolfssl.cmake)

# Add bcrypt to the project
include(cmake/add-bcrypt.cmake)

# Add admin assets using cmrc
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/cmrc)
add_subdirectory(3rdParty/mb-admin)

# Include address sanitizer for Linux debug/releaseWithDebug builds
option(MB_BUILD_WITH_ASAN "Enable ASAN build for UNIX" ON)

# Add Address Sanitizer
include(cmake/add-asan.cmake)

# Include duktape for ECMASCRIPT scripting in Mantis
if(MB_SCRIPTING_ENABLED)
    include(cmake/add-duktape.cmake)
endif()

# Add custom script evaluator for auth expr evaluation
include (cmake/add-mbs.cmake)

# Include directories
target_include_directories(mantisbase
    PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/argparse/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/spdlog/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/jwt-cpp/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/sqids-cpp/include
    ${CMAKE_BINARY_DIR}/include
)

target_link_libraries(mantisbase_app
    PRIVATE mantisbase
)

# Check if Doxygen is installed, then build docs
option(MB_BUILD_DOCS "Build documentation if doxygen is installed" ON)
if(MB_BUILD_DOCS)
    include(cmake/add-doxygen.cmake)
endif ()

# Add SEMVER
include(cmake/add-semver.cmake)

# Add Tests
option(MB_BUILD_TESTS "Build MantisBase Tests" OFF)
if (MB_BUILD_TESTS)
    message("Enabling tests for MantisBase")
    enable_testing()
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tests)
endif ()

# Add Benchmarks (independent of tests, off by default)
option(MB_BUILD_BENCHMARKS "Build MantisBase Benchmarks" OFF)
if (MB_BUILD_BENCHMARKS)
    message("-- Enabling benchmarks for MantisBase")
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/bench)
endif ()

configure_file(
        include/mantisbase/config.hpp.in
        ${CMAKE_CURRENT_SOURCE_DIR}/include/mantisbase/config.hpp
)

configure_file(
        include/mantisbase/config.hpp.in
        ${CMAKE_CURRENT_BINARY_DIR}/include/mantisbase/config.hpp
)

# Link to libs
target_link_libraries(mantisbase
        PUBLIC
        spdlog::spdlog
)

if(WIN32)
    # ShellExecuteA() is used to open the admin setup URL on first boot.
    target_link_libraries(mantisbase PRIVATE shell32)
endif()

# Mirror compile environment from static target to shared target
if(TARGET mantisbase-dll)
    get_target_property(_mb_libs mantisbase LINK_LIBRARIES)
    get_target_property(_mb_inc mantisbase INCLUDE_DIRECTORIES)
    get_target_property(_mb_sys_inc mantisbase INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
    get_target_property(_mb_defs mantisbase COMPILE_DEFINITIONS)

    if(_mb_libs)
        target_link_libraries(mantisbase-dll PUBLIC ${_mb_libs})
    endif()
    if(_mb_inc)
        # INCLUDE_DIRECTORIES also lists SYSTEM paths. Copy those as SYSTEM so
        # vendored headers stay quiet on the shared library too.
        if(_mb_sys_inc)
            list(REMOVE_ITEM _mb_inc ${_mb_sys_inc})
            target_include_directories(mantisbase-dll SYSTEM PUBLIC ${_mb_sys_inc})
        endif()
        if(_mb_inc)
            target_include_directories(mantisbase-dll PUBLIC ${_mb_inc})
        endif()
    endif()
    if(_mb_defs)
        list(REMOVE_ITEM _mb_defs "MANTISBASE_STATIC")
        if(_mb_defs)
            target_compile_definitions(mantisbase-dll PUBLIC ${_mb_defs})
        endif()
    endif()

    # Installed so the Python binding builds can consume the shared
    # library and public headers without re-building the whole project.
    install(TARGETS mantisbase-dll
            LIBRARY DESTINATION lib
            ARCHIVE DESTINATION lib
            RUNTIME DESTINATION bin
    )
    install(DIRECTORY include/mantisbase/ DESTINATION include/mantisbase
            FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
            PATTERN "private-impl" EXCLUDE
    )
endif()

# Header install rules for the developer package (`cmake --install <build>
# --component mb-dev-headers`). Kept last so every path they reference is
# already defined above.
include(cmake/coalesce-headers.cmake)

# Python bindings (nanobind)
if(MB_BUILD_BINDINGS)
    if(NOT MB_BUILD_SHARED_LIB AND NOT MB_SHARED_DEPS)
        message(FATAL_ERROR "MB_BUILD_BINDINGS requires MB_BUILD_SHARED_LIB=ON or MB_SHARED_DEPS=ON")
    endif()
    add_subdirectory(bindings)
endif()