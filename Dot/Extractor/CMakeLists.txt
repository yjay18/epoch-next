# The parser is deliberately linked only into sandboxed WebContent.
import_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME dot_extractor FFI_HEADER DotExtractorFFI.h PANIC_UNWIND)
target_link_libraries(webcontentservice PRIVATE dot_extractor)
target_sources(webcontentservice PRIVATE Document.cpp)
get_target_property(_extractor dot_extractor IMPORTED_LOCATION)
set_property(SOURCE Document.cpp TARGET_DIRECTORY webcontentservice APPEND PROPERTY OBJECT_DEPENDS ${_extractor})
