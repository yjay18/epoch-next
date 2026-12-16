# Epoch Next's Rust core and C++ glue, built early so both LibWebView (Hub) and UI can link LibEpoch.

import_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME epoch_core FFI_HEADER EpochCoreFFI.h)
test_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME epoch_core)

set(SOURCES
    ../Epoch.cpp
    ../LoginLink.cpp
    ../PasswordsStore.cpp
)

ladybird_lib(LibEpoch epoch EXPLICIT_SYMBOL_EXPORT)
target_link_libraries(LibEpoch PRIVATE epoch_core)
if ((LINUX OR BSD) AND BUILD_SHARED_LIBS)
    target_link_options(LibEpoch PRIVATE LINKER:--exclude-libs=libepoch_core.a)
endif()

get_target_property(_epoch_core_lib epoch_core IMPORTED_LOCATION)
set_property(SOURCE ../Epoch.cpp ../LoginLink.cpp ../PasswordsStore.cpp APPEND PROPERTY OBJECT_DEPENDS ${_epoch_core_lib})
