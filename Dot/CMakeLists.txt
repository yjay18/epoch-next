# Dot's code beside Ladybird's. The root CMakeLists.txt adds this folder after UI/, whose program it joins.

import_rust_crate(MANIFEST_PATH Core/Cargo.toml CRATE_NAME dot_core FFI_HEADER DotCoreFFI.h)

add_library(LibDot STATIC Dot.cpp)
target_link_libraries(LibDot PRIVATE AK LibCore dot_core)

target_sources(ladybird_impl PRIVATE DotPage.cpp)
target_link_libraries(ladybird_impl PRIVATE LibDot)

if (BUILD_TESTING AND APPLE)
    # A windowless test of about:dot, on the harness of Ladybird's own windowless tests.
    ladybird_test(Tests/TestDotPage.cpp Dot LIBS LibDot LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotPage PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotPage ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotPage PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestNewTabPage.cpp Dot LIBS LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestNewTabPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestNewTabPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestNewTabPage PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestNewTabPage ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestNewTabPage PROPERTIES TIMEOUT 120)
endif()
