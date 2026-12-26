add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/duktape)

target_compile_options(duktape PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-w>              # suppress all warnings for GCC/Clang
        $<$<CXX_COMPILER_ID:MSVC>:/w>                   # suppress all warnings for MSVC
)

# Link to libs
target_link_libraries(mantisbase
        PUBLIC duktape
)

# Include directories. SYSTEM keeps dukglue/duktape header warnings
# (-Wreturn-type around duk_error) out of MantisBase translation units.
target_include_directories(mantisbase
        SYSTEM PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/duktape
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/dukglue/include
)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/dukglue/include)