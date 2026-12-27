add_executable(fallout_gamebryo_tests
    audio_profiles_tests.cpp
    capture_tests.cpp
    combat_feedback_tests.cpp
    combat_tests.cpp
    game_sample_tests.cpp
    gait_policy_tests.cpp
    input_tests.cpp
    native_hook_patching_tests.cpp
    observation_tests.cpp
    policy_tests.cpp
    session_tests.cpp
    settings_tests.cpp
    stealth_detection_tests.cpp
    weapon_policy_tests.cpp
)
target_include_directories(fallout_gamebryo_tests PRIVATE "${InputNextAdapters_SOURCE_DIR}/tests")
target_link_libraries(fallout_gamebryo_tests PRIVATE fallout_gamebryo_session Catch2::Catch2WithMain)
inputnext_configure_target(fallout_gamebryo_tests)
catch_discover_tests(fallout_gamebryo_tests ADD_TAGS_AS_LABELS PROPERTIES TIMEOUT 30)
