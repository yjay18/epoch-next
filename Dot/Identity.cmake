# Dot Next's identity, in one place. Meta/CMake/cmake_options.cmake includes this last.
# The name, data folder and identifier are placeholders until the owner names the app.

set(LADYBIRD_BROWSER_NAME "Dot Next" CACHE STRING "Name of the browser built around the Ladybird engine" FORCE)
set(LADYBIRD_BUNDLE_IDENTIFIER "com.yuuv.dotnext")

# Electron Dot keeps the owner's data in folders named Dot and dot-browser. This must stay a third name.
set(DOT_DATA_DIRECTORY_NAME "DotNext")

# Nothing asks the Ladybird project for updates on our behalf.
set(LADYBIRD_ENABLE_UPDATE_CHECK OFF CACHE BOOL "Check for newer releases of Ladybird" FORCE)
set(LADYBIRD_ENABLE_SPARKLE OFF CACHE BOOL "Update the macOS app with Sparkle" FORCE)

configure_file("${CMAKE_CURRENT_LIST_DIR}/Identity.h.in" "${CMAKE_BINARY_DIR}/Dot/Identity.h" @ONLY)
