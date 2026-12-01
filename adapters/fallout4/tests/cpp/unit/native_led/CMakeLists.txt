add_executable(fallout4_native_led_unit_tests
    optional_id_map_tests.cpp
    radiation_cache_tests.cpp
    radiation_factory_test_support.cpp
    radiation_factory_tests.cpp
    stealth_semantics_tests.cpp
    "${InputNextFallout4_SOURCE_DIR}/src/native/radiation_factory.cpp"
)

target_include_directories(fallout4_native_led_unit_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${InputNextFallout4_SOURCE_DIR}/src"
    "${InputNextFallout4_SOURCE_DIR}/.."
)

target_link_libraries(fallout4_native_led_unit_tests PRIVATE
    Catch2::Catch2WithMain
)

fallout4_enable_checks(fallout4_native_led_unit_tests)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/results")
catch_discover_tests(fallout4_native_led_unit_tests
    ADD_TAGS_AS_LABELS
    PROPERTIES TIMEOUT 10
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/results"
    OUTPUT_SUFFIX .txt
)
