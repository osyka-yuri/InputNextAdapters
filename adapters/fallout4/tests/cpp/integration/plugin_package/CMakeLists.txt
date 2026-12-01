enable_language(RC)

file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/probe_metadata.hpp"
    CONTENT
"#pragma once

#include <cstdint>
#include <string_view>

namespace fallout4_package_probe_metadata {
inline constexpr std::string_view plugin_name{\"${COMMONLIB_PLUGIN_NAME}\"};
inline constexpr std::uint16_t plugin_version_major = ${COMMONLIB_PLUGIN_VERSION_MAJOR}U;
inline constexpr std::uint16_t plugin_version_minor = ${COMMONLIB_PLUGIN_VERSION_MINOR}U;
inline constexpr std::uint16_t plugin_version_patch = ${COMMONLIB_PLUGIN_VERSION_PATCH}U;
} // namespace fallout4_package_probe_metadata
"
)

add_executable(fallout4_plugin_package_probe
    documents_isolation.cpp
    f4se_host_stub.cpp
    plugin_module.cpp
    plugin_package_probe.cpp
)
target_include_directories(fallout4_plugin_package_probe PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${InputNextFallout4_SOURCE_DIR}/.."
)
target_link_libraries(fallout4_plugin_package_probe PRIVATE Shell32 Ole32)
fallout4_enable_checks(fallout4_plugin_package_probe)
add_dependencies(fallout4_plugin_package_probe InputNextFallout4)
add_test(NAME fallout4_plugin_package
    COMMAND fallout4_plugin_package_probe "${_fallout4_package_probe_plugin}"
)
set_tests_properties(fallout4_plugin_package PROPERTIES
    TIMEOUT 30
    LABELS "integration;fallout4;package"
)

add_executable(fallout4_address_library_v0_probe
    address_library_v0_probe.cpp
    v0_probe_version.rc
)
target_include_directories(fallout4_address_library_v0_probe PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.."
)
target_link_libraries(fallout4_address_library_v0_probe PRIVATE commonlib-shared::commonlib-shared)
set_target_properties(fallout4_address_library_v0_probe PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/v0_probe_host/$<CONFIG>/Data/F4SE/Plugins"
)
fallout4_enable_checks(fallout4_address_library_v0_probe)
add_test(NAME fallout4_address_library_v0_probe
    COMMAND fallout4_address_library_v0_probe
)
set_tests_properties(fallout4_address_library_v0_probe PROPERTIES
    TIMEOUT 30
    LABELS "integration;fallout4"
)
