include("${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/cmake/InputNextCatch2.cmake")

add_executable(fallout3_native_tests
    "${PROJECT_SOURCE_DIR}/src/native_game.cpp"
    "${PROJECT_SOURCE_DIR}/src/stealth_detection.cpp"
    "${PROJECT_SOURCE_DIR}/../fallout_gamebryo/tests/adapter_settings_tests.cpp"
    native_combat_tests.cpp
    native_event_reducer_tests.cpp
    native_frame_tests.cpp
    native_input_tests.cpp
    native_player_tests.cpp
)
target_compile_definitions(fallout3_native_tests PRIVATE
    "INPUTNEXT_FALLOUT_INI_NAME=\"InputNextFallout3\""
    "INPUTNEXT_FALLOUT_INI_DIRECTORY=\"${PROJECT_SOURCE_DIR}\"")
target_include_directories(fallout3_native_tests PRIVATE
    "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/tests"
    "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(fallout3_native_tests PRIVATE
    fallout3_capture fallout3_fose_sdk fallout_gamebryo_session Catch2::Catch2WithMain)
fallout3_enable_checks(fallout3_native_tests)
catch_discover_tests(fallout3_native_tests ADD_TAGS_AS_LABELS PROPERTIES TIMEOUT 30)

set(fallout3_fixture "${CMAKE_CURRENT_BINARY_DIR}/loader-fixture")
set(fallout3_test_sources "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/tests")
add_library(fallout3_test_runtime MODULE
    "${fallout3_test_sources}/fake_runtime.cpp"
    "${fallout3_test_sources}/fake_runtime.def"
)
set_target_properties(fallout3_test_runtime PROPERTIES
    PREFIX ""
    OUTPUT_NAME inputnext_runtime
    LIBRARY_OUTPUT_DIRECTORY "${fallout3_fixture}/runtime"
    RUNTIME_OUTPUT_DIRECTORY "${fallout3_fixture}/runtime"
)
target_compile_definitions(fallout3_test_runtime PRIVATE FAKE_RUNTIME_KIND=0 TEST_FIXTURE_ID=1)
target_include_directories(fallout3_test_runtime PRIVATE
    "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/third_party/inputnext/include"
)
fallout3_enable_checks(fallout3_test_runtime)

add_executable(fallout3_plugin_tests plugin_tests.cpp)
target_compile_definitions(fallout3_plugin_tests PRIVATE
    "INPUTNEXT_FALLOUT3_INI_DIRECTORY=\"${PROJECT_SOURCE_DIR}\"")
target_include_directories(fallout3_plugin_tests PRIVATE
    "${fallout3_test_sources}"
    "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(fallout3_plugin_tests PRIVATE fallout3_fose_sdk)
fallout3_enable_checks(fallout3_plugin_tests)
add_dependencies(fallout3_plugin_tests InputNextFallout3 fallout3_test_runtime)

foreach(mode IN ITEMS valid-runtime missing-runtime missing-ini invalid-ini unreadable-ini
    disabled-plugin invalid-audio-bank unreadable-audio-bank wrong-game-audio-bank
    disabled-audio-bank unwritable-log)
    add_test(NAME "fallout3.load.${mode}"
        COMMAND fallout3_plugin_tests
            "$<TARGET_FILE:InputNextFallout3>"
            "$<TARGET_FILE:fallout3_test_runtime>"
            "${fallout3_fixture}/${mode}"
            "${mode}"
            "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/resources/audio-haptics/skyrim-le.audiohaptics")
    set_tests_properties("fallout3.load.${mode}" PROPERTIES
        TIMEOUT 30
        LABELS "integration;fallout3;native;loader"
    )
endforeach()

set(INPUTNEXTADAPTERS_PACKAGE_PLUGIN "" CACHE FILEPATH "Extracted plugin DLL to probe")
set(_fallout3_package_plugin "$<TARGET_FILE:InputNextFallout3>")
if(INPUTNEXTADAPTERS_PACKAGE_PLUGIN)
    set(_fallout3_package_plugin "${INPUTNEXTADAPTERS_PACKAGE_PLUGIN}")
endif()
add_test(NAME fallout3_plugin_package
    COMMAND fallout3_plugin_tests
        "${_fallout3_package_plugin}"
        "$<TARGET_FILE:fallout3_test_runtime>"
        "${fallout3_fixture}/extracted-package"
        valid-runtime
        "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/resources/audio-haptics/skyrim-le.audiohaptics")
set_tests_properties(fallout3_plugin_package PROPERTIES
    TIMEOUT 30
    LABELS "integration;fallout3;native;loader;package"
)

add_test(NAME fallout3_verify_x86_image
    COMMAND "${CMAKE_COMMAND}"
        "-Dimage=$<TARGET_FILE:InputNextFallout3>"
        "-Dproduct_name=Fallout 3 plugin"
        -P "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/cmake/VerifyPe32Image.cmake"
)
set_tests_properties(fallout3_verify_x86_image PROPERTIES
    LABELS "integration;fallout3;native;image"
)

add_test(NAME fallout3_verify_exports
    COMMAND "${CMAKE_COMMAND}"
        "-Dimage=$<TARGET_FILE:InputNextFallout3>"
        "-Ddumpbin=${_fallout3_dumpbin}"
        "-Dexpected_exports=FOSEPlugin_Load,FOSEPlugin_Query"
        "-Dproduct_name=Fallout 3 plugin"
        -P "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/cmake/VerifyWindowsDll.cmake"
)
set_tests_properties(fallout3_verify_exports PROPERTIES
    LABELS "integration;fallout3;native;exports"
)

add_test(NAME fallout3_verify_package
    COMMAND "${CMAKE_COMMAND}"
        "-Dinstall_build_dir=${CMAKE_BINARY_DIR}"
        "-Dpackage_archive=${CMAKE_BINARY_DIR}/package/InputNextFallout3-${PROJECT_VERSION}-windows-x86.zip"
        "-Dimage=$<TARGET_FILE:InputNextFallout3>"
        "-Ddumpbin=${_fallout3_dumpbin}"
        "-Dconfiguration=$<CONFIG>"
        -P "${PROJECT_SOURCE_DIR}/cmake/MakePackage.cmake"
)
set_tests_properties(fallout3_verify_package PROPERTIES
    TIMEOUT 60
    LABELS "integration;fallout3;native;package"
)
