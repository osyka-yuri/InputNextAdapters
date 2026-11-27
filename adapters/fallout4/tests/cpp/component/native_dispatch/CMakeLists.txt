add_executable(fallout4_native_dispatch_component_tests
    execution_tests.cpp
    install_tests.cpp
    layout_tests.cpp
    support.cpp
    "${InputNextFallout4_SOURCE_DIR}/tests/cpp/component/native_ui_capture/ui_capture_test.cpp"
    "${InputNextFallout4_SOURCE_DIR}/src/native/dispatch.cpp"
    "${InputNextFallout4_SOURCE_DIR}/src/native/bindings.cpp"
    "${InputNextFallout4_SOURCE_DIR}/src/native/ui_capture.cpp"
)

target_include_directories(fallout4_native_dispatch_component_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${InputNextFallout4_SOURCE_DIR}/tests"
    "${InputNextFallout4_SOURCE_DIR}/src"
    "${InputNextFallout4_SOURCE_DIR}/.."
)

target_link_libraries(fallout4_native_dispatch_component_tests PRIVATE
    Catch2::Catch2WithMain
    fallout4_policy
    Fallout4::CommonLibF4
)

fallout4_enable_checks(fallout4_native_dispatch_component_tests)
target_precompile_headers(fallout4_native_dispatch_component_tests PRIVATE <F4SE/Impl/PCH.h>)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/results")
catch_discover_tests(fallout4_native_dispatch_component_tests
    ADD_TAGS_AS_LABELS
    PROPERTIES TIMEOUT 10
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/results"
    OUTPUT_SUFFIX .txt
)
