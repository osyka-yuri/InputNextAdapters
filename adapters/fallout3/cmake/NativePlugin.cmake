include_guard(GLOBAL)

if(NOT TARGET fallout_gamebryo_policy)
    set(INPUTNEXT_FALLOUT_GAMEBRYO_BUILD_TESTS "${INPUTNEXT_FALLOUT3_BUILD_TESTS}")
    add_subdirectory("${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/adapters/fallout_gamebryo" fallout_gamebryo)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/FoseSdk.cmake")

add_library(fallout3_capture STATIC
    src/event_reducer.cpp
    src/native_combat.cpp
    src/native_player.cpp
    src/runtime_image.cpp
)
target_include_directories(fallout3_capture PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(fallout3_capture PUBLIC fallout_gamebryo_policy PRIVATE fallout3_fose_sdk)
fallout3_enable_checks(fallout3_capture PRODUCTION)

add_library(InputNextFallout3 SHARED
    src/InputNextFallout3.def
    src/diagnostics.cpp
    src/native_events.cpp
    src/native_game.cpp
    src/native_hooks.cpp
    src/native_state.cpp
    src/plugin.cpp
    src/stealth_detection.cpp
)

target_include_directories(InputNextFallout3 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(InputNextFallout3 PRIVATE
    fallout_gamebryo_session fallout3_capture fallout3_fose_sdk)
set_target_properties(InputNextFallout3 PROPERTIES
    OUTPUT_NAME "InputNextFallout3"
    PREFIX ""
    SUFFIX ".dll"
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
)
fallout3_enable_checks(InputNextFallout3 PRODUCTION)

get_filename_component(_fallout3_compiler_directory "${CMAKE_CXX_COMPILER}" DIRECTORY)
find_program(_fallout3_dumpbin NAMES dumpbin.exe dumpbin
    HINTS "${_fallout3_compiler_directory}" REQUIRED)

if(INPUTNEXTADAPTERS_PRODUCTION
        AND NOT INPUTNEXTADAPTERS_ENABLE_ASAN
        AND NOT INPUTNEXTADAPTERS_ENABLE_MSVC_ANALYZE)
    install(FILES "$<TARGET_PDB_FILE:InputNextFallout3>"
        DESTINATION symbols
        COMPONENT Fallout3Symbols
    )
endif()

install(TARGETS InputNextFallout3
    RUNTIME DESTINATION "Data/FOSE/Plugins"
    COMPONENT Fallout3Adapter
)
install(FILES InputNextFallout3.ini InputNextFallout3.reference.ini
    DESTINATION "Data/FOSE/Plugins"
    COMPONENT Fallout3Adapter
)
install(FILES README.md "${INPUTNEXT_FALLOUT3_REPOSITORY_ROOT}/LICENSE"
    DESTINATION .
    COMPONENT Fallout3Adapter
)

set(_fallout3_package_root "${CMAKE_CURRENT_BINARY_DIR}/package")
set(_fallout3_package_archive
    "${_fallout3_package_root}/InputNextFallout3-${PROJECT_VERSION}-windows-x86.zip")
add_custom_target(fallout3_package
    COMMAND "${CMAKE_COMMAND}"
        "-Dinstall_build_dir=${CMAKE_BINARY_DIR}"
        "-Dpackage_archive=${_fallout3_package_archive}"
        "-Dimage=$<TARGET_FILE:InputNextFallout3>"
        "-Ddumpbin=${_fallout3_dumpbin}"
        "-Dconfiguration=$<CONFIG>"
        -P "${CMAKE_CURRENT_LIST_DIR}/MakePackage.cmake"
    DEPENDS InputNextFallout3
    COMMENT "Packing the Fallout 3 FOSE plugin"
    VERBATIM
)
