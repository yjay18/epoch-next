# Dot's UI integration and tests. Dot/Core builds dot_core and LibDot earlier so LibWebView can link LibDot too.

target_sources(ladybird_impl PRIVATE DotPage.cpp BrowserTools.cpp FrameIcons.cpp FrameTheme.cpp)
target_compile_definitions(ladybird_impl PRIVATE DOT_SOURCE_FONTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Pages/fonts")
target_link_libraries(ladybird_impl PRIVATE LibDot)
target_sources(ladybird_impl PRIVATE ProviderUI.cpp ChatBridge.cpp ChatPage.cpp ChatDock.cpp)
target_sources(ladybird_impl PRIVATE Spaces.cpp SpacesBridge.cpp SplitView.cpp)
target_sources(ladybird_impl PRIVATE Compare.cpp CompareBridge.cpp)
target_sources(ladybird_impl PRIVATE SpeechBridge.cpp DashboardBridge.cpp)
if (APPLE)
    target_sources(ladybird_impl PRIVATE Keychain.mm Speech.mm)
    set_source_files_properties(Keychain.mm Speech.mm TARGET_DIRECTORY ladybird_impl PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(ladybird_impl PRIVATE "-framework Security" "-framework AVFoundation")
endif()
target_sources(hubservice PRIVATE ProviderRequest.cpp ProviderHub.cpp)
target_link_libraries(hubservice PRIVATE LibDot)

if (BUILD_TESTING AND APPLE)
    ladybird_test(Tests/TestDotDashboard.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotDashboard PRIVATE DashboardBridge.cpp "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotDashboard PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotDashboard PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotDashboard ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotDashboard PROPERTIES TIMEOUT 90)

    ladybird_test(Tests/TestDotCompare.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotCompare PRIVATE CompareBridge.cpp "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotCompare PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotCompare PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotCompare ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotCompare PROPERTIES TIMEOUT 90)

    ladybird_test(Tests/TestDotSpaces.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotSpaces PRIVATE SpacesBridge.cpp "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotSpaces PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotSpaces PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotSpaces ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotSpaces PROPERTIES TIMEOUT 90)

    ladybird_test(Tests/TestDotProvider.cpp Dot LIBS LibDot LibGamepad LibGfx LibHTTP LibIPC LibRequests LibURL LibWebView)
    target_sources(TestDotProvider PRIVATE ProviderRequest.cpp "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotProvider PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotProvider PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotProvider ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotProvider PROPERTIES TIMEOUT 60)

    ladybird_test(Tests/TestDotChat.cpp Dot LIBS LibDot LibFileSystem LibGamepad LibGfx LibIPC LibURL LibWebView)
    target_sources(TestDotChat PRIVATE ChatBridge.cpp "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView/HeadlessTest.cpp")
    target_include_directories(TestDotChat PRIVATE "${LADYBIRD_SOURCE_DIR}/Tests/LibWebView")
    target_compile_definitions(TestDotChat PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    add_dependencies(TestDotChat ladybird_build_resource_files ${ladybird_helper_processes})
    set_tests_properties(TestDotChat PROPERTIES TIMEOUT 130)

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
    target_sources(TestDotReading PRIVATE SpeechBridge.cpp Speech.mm)
    set_source_files_properties(Speech.mm TARGET_DIRECTORY TestDotReading PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_compile_definitions(TestDotReading PRIVATE DOT_SILENT_SPEECH_TEST)
    target_link_libraries(TestDotReading PRIVATE "-framework AVFoundation")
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
        # Exercise the actual Qt UI / Hub split, with no visible windows or owner data.
        ladybird_test(Tests/TestDotWindow.cpp Dot LIBS LibCore LibDot LibFileSystem LibGfx LibIPC LibURL LibWeb LibWebCommon LibWebView ladybird_impl Qt::Core Qt::Gui Qt::Widgets)
        ladybird_import_qt_plugin(TestDotWindow QOffscreenIntegrationPlugin)
        target_compile_definitions(TestDotWindow PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
        add_dependencies(TestDotWindow ladybird_build_resource_files ${ladybird_helper_processes})
        set_target_properties(TestDotWindow PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Window/Contents/MacOS")
        add_custom_command(TARGET TestDotWindow POST_BUILD COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE_DIR:ladybird>/../Resources" "$<TARGET_FILE_DIR:TestDotWindow>/../Resources")
        set_tests_properties(TestDotWindow PROPERTIES TIMEOUT 65)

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
            set_property(TARGET TestDotBar TestDotFrame TestDotWindow APPEND PROPERTY BUILD_RPATH "${sparkle_frameworks_directory}")
        endif()
    endif()
endif()
