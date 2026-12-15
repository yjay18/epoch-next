# Epoch Next's identity, in one place. Meta/CMake/cmake_options.cmake includes this last.

set(LADYBIRD_BROWSER_NAME "Epoch Next" CACHE STRING "Name of the browser built around the Ladybird engine" FORCE)
set(LADYBIRD_BUNDLE_IDENTIFIER "com.yuuv.epochnext")

# Releases bump this. The update feed is compared against it, and a version makes this a release build.
set(EPOCH_VERSION "0.3.0")
set(LADYBIRD_VERSION "${EPOCH_VERSION}" CACHE STRING "Version of a release, such as 2026.46.0" FORCE)
set(LADYBIRD_BROWSER_VERSION "${EPOCH_VERSION}")

# Epoch Browser keeps the owner's data in folders named Epoch Browser and epoch-browser. This must stay a third name.
set(EPOCH_DATA_DIRECTORY_NAME "EpochNext")

# Updates come from Epoch Next's own feed (LibWebView's UpdateCheck reads EPOCH_RELEASES_FEED_URL), signed with
# the maintainer's Sparkle EdDSA private key, kept outside the repository. The update check and Sparkle are on by default.
set(EPOCH_FEED_URL "https://github.com/yjay18/epoch-next/releases/latest/download")
string(REPLACE "/latest/download" "/download" EPOCH_RELEASE_ASSETS_URL "${EPOCH_FEED_URL}")
set(LADYBIRD_SPARKLE_FEED_URL "${EPOCH_FEED_URL}/appcast.xml" CACHE STRING "The appcast that Sparkle finds updates in" FORCE)
set(LADYBIRD_SPARKLE_PUBLIC_KEY "9yNbVFCR1N/uEwCv+fLFJ8m0PwRigWg8HZ3MMkWIn44=" CACHE STRING "The public EdDSA key, in base64, that the appcast and its updates are signed with" FORCE)

# Crash and site reports go to the early-access site, which emails them to the owner.
set(EPOCH_REPORTS_ENDPOINT "https://epochbrowser.vercel.app")

configure_file("${CMAKE_CURRENT_LIST_DIR}/Identity.h.in" "${CMAKE_BINARY_DIR}/Epoch/Identity.h" @ONLY)
