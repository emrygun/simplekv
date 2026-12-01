cmake_minimum_required(VERSION 3.16)

project(simplekv
        VERSION 0.1.0
        DESCRIPTION "LSM-tree key-value store"
        LANGUAGES CXX)

# C++20: folly requires it.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(SIMPLEKV_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(simplekv_warnings INTERFACE)
target_compile_options(simplekv_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
        -Wnon-virtual-dtor -Wold-style-cast
        $<$<BOOL:${SIMPLEKV_WARNINGS_AS_ERRORS}>:-Werror>)

include(FetchContent)
FetchContent_Declare(folly
        GIT_REPOSITORY https://github.com/facebook/folly.git
        GIT_TAG v2026.10.26.00
        GIT_SHALLOW TRUE
        SYSTEM)  # treat folly headers as system headers: our strict warnings stay on our code
FetchContent_MakeAvailable(folly)

add_library(simplekv_core
        db/compaction.cpp
        db/db_compaction.cpp
        db/db_recovery.cpp
        db/db_impl.cpp
        db/db_iter.cpp
        db/worker_thread.cpp
        db/memtable.cpp
        db/memtable_manager.cpp
        db/wal.cpp

        table/block.cpp
        table/block_cache.cpp
        table/concat_iterator.cpp
        table/format.cpp
        table/merging_iterator.cpp
        table/table.cpp
        table/table_builder.cpp

        util/bloom.cpp
        util/file.cpp
        util/hash.cpp
        util/options.cpp
)
# include/ is the public API; the repo root holds the internal headers
# (db/, table/, util/), which users do not see.
target_include_directories(simplekv_core
        PUBLIC include
        PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(simplekv_core PUBLIC folly PRIVATE simplekv_warnings)

# Interactive REPL for trying the engine by hand (tools/playground.cpp).
add_executable(simplekv_playground tools/playground.cpp)
# Reaches into db/db_impl.h for the stats and compact commands.
target_include_directories(simplekv_playground PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(simplekv_playground PRIVATE simplekv_core simplekv_warnings)

# A short tour of the public API (tools/demo.cpp).
add_executable(simplekv_demo tools/demo.cpp)
target_link_libraries(simplekv_demo PRIVATE simplekv_core simplekv_warnings)

option(SIMPLEKV_BUILD_TESTS "Build the simplekv unit tests" ON)
if(SIMPLEKV_BUILD_TESTS)
    enable_testing()

    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.17.0
            GIT_SHALLOW TRUE
            SYSTEM)
    FetchContent_MakeAvailable(googletest)

    add_executable(simplekv_tests
            tests/block_test.cpp
            tests/bloom_test.cpp
            tests/coding_test.cpp
            tests/compaction_test.cpp
            tests/concat_iterator_test.cpp
            tests/db_test.cpp
            tests/dbformat_test.cpp
            tests/worker_thread_test.cpp
            tests/hash_test.cpp
            tests/memtable_manager_test.cpp
            tests/memtable_test.cpp
            tests/merging_iterator_test.cpp
            tests/options_test.cpp
            tests/sequence_test.cpp
            tests/table_test.cpp
            tests/wal_test.cpp)
    # Unit tests reach into the internal headers.
    target_include_directories(simplekv_tests PRIVATE ${PROJECT_SOURCE_DIR})
    target_link_libraries(simplekv_tests PRIVATE simplekv_core simplekv_warnings GTest::gtest_main)

    include(GoogleTest)
    gtest_discover_tests(simplekv_tests)
endif()
