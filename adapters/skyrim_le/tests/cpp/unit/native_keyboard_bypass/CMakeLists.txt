add_executable(skyrim_le_native_keyboard_bypass_unit_tests
    keyboard_bypass_plan_tests.cpp
    keyboard_bypass_transaction_tests.cpp
    keyboard_bypass_memory_tests.cpp
    keyboard_bypass_test_support.hpp
    "${InputNextSkyrimLE_SOURCE_DIR}/../common/tests/native/byte_patch_transaction_tests.cpp"
    "${InputNextSkyrimLE_SOURCE_DIR}/../common/tests/native/module_memory_tests.cpp"
    "${InputNextSkyrimLE_SOURCE_DIR}/../common/tests/native/pe_image_tests.cpp"
)

target_include_directories(skyrim_le_native_keyboard_bypass_unit_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${InputNextSkyrimLE_SOURCE_DIR}/src"
    "${InputNextSkyrimLE_SOURCE_DIR}/.."
)

target_link_libraries(skyrim_le_native_keyboard_bypass_unit_tests PRIVATE
    Catch2::Catch2WithMain
)

skyrim_enable_checks(skyrim_le_native_keyboard_bypass_unit_tests)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/results")
catch_discover_tests(skyrim_le_native_keyboard_bypass_unit_tests
    ADD_TAGS_AS_LABELS
    PROPERTIES TIMEOUT 10
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/results"
    OUTPUT_SUFFIX .txt
)
