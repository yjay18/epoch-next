execute_process(
    COMMAND git rev-parse --verify "HEAD^{commit}"
    WORKING_DIRECTORY "${SOURCE_DIR}"
    OUTPUT_VARIABLE epoch_commit
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE epoch_git_result
)
if (NOT epoch_git_result EQUAL 0)
    set(epoch_commit "")
endif()
get_filename_component(output_dir "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_dir}")
file(WRITE "${OUTPUT_FILE}" "${epoch_commit}\n")
