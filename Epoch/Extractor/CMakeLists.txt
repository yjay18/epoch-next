# The parser is deliberately linked only into sandboxed WebContent.
import_rust_crate(MANIFEST_PATH Cargo.toml CRATE_NAME epoch_extractor FFI_HEADER EpochExtractorFFI.h PANIC_UNWIND)
target_link_libraries(webcontentservice PRIVATE epoch_extractor)
target_sources(webcontentservice PRIVATE Document.cpp)
get_target_property(_extractor epoch_extractor IMPORTED_LOCATION)
set_property(SOURCE Document.cpp TARGET_DIRECTORY webcontentservice APPEND PROPERTY OBJECT_DEPENDS ${_extractor})
