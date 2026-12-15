# Epoch Next's Rust core and C++ glue, built early so both LibWebView (Hub) and UI can link LibDot.

import_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME dot_core FFI_HEADER DotCoreFFI.h)
test_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME dot_core)

set(SOURCES
    ../Dot.cpp
    ../LoginLink.cpp
)

ladybird_lib(LibDot dot EXPLICIT_SYMBOL_EXPORT)
target_link_libraries(LibDot PRIVATE dot_core)
if ((LINUX OR BSD) AND BUILD_SHARED_LIBS)
    target_link_options(LibDot PRIVATE LINKER:--exclude-libs=libdot_core.a)
endif()

get_target_property(_dot_core_lib dot_core IMPORTED_LOCATION)
set_property(SOURCE ../Dot.cpp ../LoginLink.cpp APPEND PROPERTY OBJECT_DEPENDS ${_dot_core_lib})
