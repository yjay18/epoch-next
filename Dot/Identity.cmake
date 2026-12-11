# Dot Next's identity, in one place. Meta/CMake/cmake_options.cmake includes this last.

set(LADYBIRD_BROWSER_NAME "Dot Next" CACHE STRING "Name of the browser built around the Ladybird engine" FORCE)
set(LADYBIRD_BUNDLE_IDENTIFIER "com.yuuv.dotnext")

# Releases bump this. The update feed is compared against it, and a version makes this a release build.
set(DOT_VERSION "0.1.0")
set(LADYBIRD_VERSION "${DOT_VERSION}" CACHE STRING "Version of a release, such as 2026.46.0" FORCE)
set(LADYBIRD_BROWSER_VERSION "${DOT_VERSION}")

# Electron Dot keeps the owner's data in folders named Dot and dot-browser. This must stay a third name.
set(DOT_DATA_DIRECTORY_NAME "DotNext")

# Updates come from Dot's own feed, signed with the maintainer's Sparkle EdDSA private key, kept outside the repository.
# The update check stays off until LibWebView's UpdateCheck reads DOT_RELEASES_FEED_URL instead of Ladybird's feed;
# then drop these two lines and reconfigure with -DLADYBIRD_ENABLE_UPDATE_CHECK=ON -DLADYBIRD_ENABLE_SPARKLE=ON.
set(LADYBIRD_ENABLE_UPDATE_CHECK OFF CACHE BOOL "Check for newer releases of Ladybird" FORCE)
set(LADYBIRD_ENABLE_SPARKLE OFF CACHE BOOL "Update the macOS app with Sparkle" FORCE)
set(DOT_FEED_URL "https://gn1p7zk1z7tjoz14.public.blob.vercel-storage.com/next-b019707b28bd")
set(LADYBIRD_SPARKLE_FEED_URL "${DOT_FEED_URL}/macos/appcast.xml" CACHE STRING "The appcast that Sparkle finds updates in" FORCE)
set(LADYBIRD_SPARKLE_PUBLIC_KEY "9yNbVFCR1N/uEwCv+fLFJ8m0PwRigWg8HZ3MMkWIn44=" CACHE STRING "The public EdDSA key, in base64, that the appcast and its updates are signed with" FORCE)

# Crash and site reports go to the early-access site, which emails them to the owner.
set(DOT_REPORTS_ENDPOINT "https://dotbrowser.vercel.app")

configure_file("${CMAKE_CURRENT_LIST_DIR}/Identity.h.in" "${CMAKE_BINARY_DIR}/Dot/Identity.h" @ONLY)
