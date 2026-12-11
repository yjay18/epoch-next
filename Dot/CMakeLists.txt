# Dot's UI integration and tests. Dot/Core builds dot_core and LibDot earlier so LibWebView can link LibDot too.

target_sources(ladybird_impl PRIVATE DotPage.cpp BrowserTools.cpp FrameIcons.cpp FrameTheme.cpp)
target_compile_definitions(ladybird_impl PRIVATE DOT_SOURCE_FONTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Pages/fonts")
target_link_libraries(ladybird_impl PRIVATE LibDot)

if (BUILD_TESTING AND APPLE)
    # A windowless test of about:dot, on the harness of Ladybird's own windowless tests.
    ladybird_test(Tests/TestDotPage.cpp Dot LIBS LibDot LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotPage PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotPage ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotPage PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestDotBridge.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotBridge PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotBridge PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotBridge PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotBridge ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotBridge PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestDotNotes.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotNotes PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotNotes PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotNotes PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotNotes ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotNotes PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestDotReading.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotReading PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotReading PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotReading PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotReading ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotReading PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestDotDraw.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotDraw PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotDraw PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotDraw PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotDraw ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotDraw PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestDotSettingsPage.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotSettingsPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotSettingsPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotSettingsPage PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotSettingsPage ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotSettingsPage PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestNewTabPage.cpp Dot LIBS LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestNewTabPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestNewTabPage PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestNewTabPage PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestNewTabPage ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestNewTabPage PROPERTIES TIMEOUT 120)

    ladybird_test(Tests/TestHomeDesigns.cpp Dot LIBS LibDot LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestHomeDesigns PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestHomeDesigns PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestHomeDesigns PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestHomeDesigns ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestHomeDesigns PROPERTIES TIMEOUT 120)

    if (Qt6_FOUND)
        ladybird_test(Tests/TestDotBar.cpp Dot
            CUSTOM_MAIN "$<TARGET_OBJECTS:QtTestMain>"
            LIBS LibCore LibDot LibFileSystem LibGfx LibIPC LibURL LibWeb LibWebCommon LibWebView ladybird_impl Qt::Core Qt::Gui Qt::Widgets
        )
        ladybird_import_qt_plugin(TestDotBar QOffscreenIntegrationPlugin)

        ladybird_test(Tests/TestDotFrame.cpp Dot
            CUSTOM_MAIN "$<TARGET_OBJECTS:QtTestMain>"
            LIBS LibCore LibDot LibFileSystem LibGfx LibIPC LibURL LibWeb LibWebCommon LibWebView ladybird_impl Qt::Core Qt::Gui Qt::Widgets
        )
        ladybird_import_qt_plugin(TestDotFrame QOffscreenIntegrationPlugin)

        # Like TestUIQt (Tests/UI/Qt/CMakeLists.txt): Sparkle comes in through ladybird_impl, and the tests run from the
        # build directory, not the app bundle, so they find it where vcpkg installed it.
        if (APPLE AND LADYBIRD_ENABLE_SPARKLE)
            find_package(unofficial-sparkle CONFIG REQUIRED)
            get_target_property(sparkle_framework unofficial::sparkle::Sparkle IMPORTED_LOCATION)
            get_filename_component(sparkle_frameworks_directory "${sparkle_framework}" DIRECTORY)
            set_property(TARGET TestDotBar TestDotFrame APPEND PROPERTY BUILD_RPATH "${sparkle_frameworks_directory}")
        endif()
    endif()
endif()
