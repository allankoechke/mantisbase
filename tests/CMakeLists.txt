# Try to find GTest first
find_package(GTest QUIET)

if (NOT GTest_FOUND)
    # If not found, fetch it using FetchContent
    include(FetchContent)

    FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.14.0  # Use latest stable version
    )

    # For Windows: Prevent overriding the parent project's compiler/linker settings
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

    # Don't build gmock/gtest apps
    set(BUILD_GMOCK ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

    FetchContent_MakeAvailable(googletest)
endif ()

# Combined tests
file(GLOB TEST_FILES
        main.cpp
        unit/test_database.cpp
        unit/test_backup.cpp
        unit/test_update.cpp
        unit/test_metrics.cpp
        unit/test_models.cpp
        unit/test_entity_create.cpp
        unit/test_entity_script_apis.cpp
        unit/test_expr_eval.cpp
        unit/test_jwt.cpp
        unit/test_access_rules.cpp
        unit/test_context_store.cpp
        unit/test_entity_schema_field.cpp
        unit/test_sensitive_fields.cpp
        unit/test_files_security.cpp
        unit/test_ip_validation.cpp
        unit/test_oauth.cpp
        unit/test_api_keys.cpp
        unit/test_validators.cpp
        unit/test_date_utils.cpp
        unit/test_http_request.cpp
        unit/test_snowflake.cpp
        unit/test_name_ids.cpp
        unit/test_realtime_session.cpp
        unit/test_sse_session.cpp
        unit/test_realtime_hub.cpp
        unit/test_change_log.cpp
        unit/test_email.cpp
        integration/test_integration_crud.cpp
        integration/test_integration_expand.cpp
        integration/test_integration_query.cpp
        integration/test_integration_dates.cpp
        integration/test_integration_row_rules.cpp
        integration/test_integration_batch.cpp
        integration/test_integration_files.cpp
        integration/test_integration_schema.cpp
        integration/test_integration_health.cpp
        integration/test_integration_auth.cpp
        integration/test_integration_auth_extended.cpp
        integration/test_integration_api_key_permissions.cpp
        integration/test_integration_middlewares.cpp
        integration/test_integration_sse.cpp
        integration/test_integration_ws.cpp
        integration/test_integration_channels.cpp
        integration/test_integration_multi_instance.cpp
        integration/test_integration_settings.cpp
        integration/test_integration_logs.cpp
        integration/test_integration_backup.cpp
        integration/test_integration_update.cpp
        integration/test_integration_metrics.cpp
        integration/test_integration_scripting.cpp
        integration/test_integration_redirect.cpp
        integration/test_integration_migrations.cpp
        integration/test_integration_dashboard.cpp
        integration/test_integration_oauth.cpp
        integration/test_integration_rate_limit.cpp
)

add_executable(mantisbase_tests ${TEST_FILES})
mb_static_cxx_runtime(mantisbase_tests)

if (MB_ENABLE_ASAN AND (CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo"))
    message("Enabling Address Sanitizer")
    include(../cmake/asan.cmake)
    set(ENABLE_ASAN ON)
    enable_asan_for_target(mantisbase_tests)
endif ()

target_compile_definitions(mantisbase_tests PRIVATE
        TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

if(MB_SCRIPTING_ENABLED)
    target_compile_definitions(mantisbase_tests PRIVATE MB_SCRIPTING_ENABLED=1)
endif()

if (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(mantisbase_tests PRIVATE
            -Wa,-mbig-obj
    )
endif ()

target_link_libraries(mantisbase_tests PRIVATE
        mantisbase
        GTest::gtest
        GTest::gtest_main
        GTest::gmock_main
)

target_include_directories(mantisbase_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../3rdParty/drogon/lib/src
        ${CMAKE_CURRENT_SOURCE_DIR}/../3rdParty/zlib
        ${CMAKE_BINARY_DIR}/3rdParty/zlib
)

include(GoogleTest)
add_test(NAME all_mantisbase_tests COMMAND mantisbase_tests)
set_tests_properties(all_mantisbase_tests PROPERTIES
        ENVIRONMENT "MB_JWT_SECRET=mantisbase-test-jwt-secret-do-not-use-in-production;MB_FIELD_ENCRYPTION_KEY=mantisbase-test-field-encryption-key-32b;MB_DISABLE_RATE_LIMIT=1;MB_DISABLE_ADMIN_ON_FIRST_BOOT=1"
)
