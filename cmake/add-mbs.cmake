add_library(mbs STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/text.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/lexer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/builtins.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/evaluator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/script.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/sql.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src/check.cpp
)

target_compile_features(mbs PUBLIC cxx_std_17)

target_include_directories(mbs
        PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/json/single_include
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/include
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src
)

target_include_directories(mantisbase
        PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/include
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdParty/mbs/src
)

target_link_libraries(mantisbase PUBLIC mbs)
