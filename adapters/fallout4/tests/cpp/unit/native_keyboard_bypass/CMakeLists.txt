add_executable(fallout4_native_keyboard_bypass_unit_tests
    keyboard_bypass_plan_tests.cpp
    keyboard_bypass_transaction_tests.cpp
    keyboard_bypass_test_support.hpp
    "${InputNextFallout4_SOURCE_DIR}/../common/tests/native/byte_patch_transaction_tests.cpp"
    "${InputNextFallout4_SOURCE_DIR}/../common/tests/native/module_memory_tests.cpp"
    "${InputNextFallout4_SOURCE_DIR}/../common/tests/native/pe_image_tests.cpp"
)

target_include_directories(fallout4_native_keyboard_bypass_unit_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${InputNextFallout4_SOURCE_DIR}/src"
    "${InputNextFallout4_SOURCE_DIR}/.."
)

target_link_libraries(fallout4_native_keyboard_bypass_unit_tests PRIVATE
    Catch2::Catch2WithMain
)

fallout4_enable_checks(fallout4_native_keyboard_bypass_unit_tests)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/results")
catch_discover_tests(fallout4_native_keyboard_bypass_unit_tests
    ADD_TAGS_AS_LABELS
    PROPERTIES TIMEOUT 10
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/results"
    OUTPUT_SUFFIX .txt
)
