cmake_minimum_required(VERSION 4.4.4)

if(NOT IS_ABSOLUTE "${package_archive}" OR NOT IS_DIRECTORY "${install_build_dir}")
    message(FATAL_ERROR "The Fallout 3 package command requires build and archive paths.")
endif()

set(product_name "Fallout 3 plugin")
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/VerifyPe32Image.cmake")
set(expected_exports "FOSEPlugin_Load;FOSEPlugin_Query")
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/VerifyWindowsDll.cmake")

get_filename_component(package_root "${package_archive}" DIRECTORY)
get_filename_component(package_name "${package_archive}" NAME)
file(MAKE_DIRECTORY "${package_root}")
file(REAL_PATH "${package_root}" package_root)
set(release_archive "${package_root}/${package_name}")
string(RANDOM LENGTH 16 package_token)
set(package_stage "${package_root}/.fallout3-package-${package_token}")
if(EXISTS "${package_stage}" OR IS_SYMLINK "${package_stage}")
    message(FATAL_ERROR "The Fallout 3 package staging path is already in use.")
endif()
file(MAKE_DIRECTORY "${package_stage}")
function(_fallout3_cleanup_stage)
    if(EXISTS "${package_stage}" OR IS_SYMLINK "${package_stage}")
        file(REAL_PATH "${package_stage}" _resolved_stage)
        if(_resolved_stage STREQUAL package_stage)
            file(REMOVE_RECURSE "${package_stage}")
        endif()
    endif()
endfunction()

if(configuration)
    set(install_configuration --config "${configuration}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${install_build_dir}"
        --prefix "${package_stage}" --component Fallout3Adapter
        ${install_configuration}
    RESULT_VARIABLE _install_result
)
if(NOT _install_result EQUAL 0)
    _fallout3_cleanup_stage()
    message(FATAL_ERROR "Installing Fallout3Adapter failed (${_install_result}).")
endif()

set(expected_dll "${image}")
set(expected_dll_entry "Data/FOSE/Plugins/InputNextFallout3.dll")
set(expected_entries
    "${expected_dll_entry}"
    "Data/FOSE/Plugins/InputNextFallout3.ini"
    "Data/FOSE/Plugins/InputNextFallout3.reference.ini"
    "LICENSE"
    "README.md"
)
set(package_archive "${package_stage}/${package_name}")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${package_archive}" --format=zip -- ${expected_entries}
    WORKING_DIRECTORY "${package_stage}"
    RESULT_VARIABLE _tar_result
)
if(NOT _tar_result EQUAL 0)
    _fallout3_cleanup_stage()
    message(FATAL_ERROR "Creating Fallout 3 archive failed (${_tar_result}).")
endif()

set(verify_directory "${package_stage}/.package-audit")
execute_process(
    COMMAND "${CMAKE_COMMAND}"
        "-Dproduct_name=${product_name}"
        "-Dpackage_archive=${package_archive}"
        "-Dverify_directory=${verify_directory}"
        "-Dexpected_entries=${expected_entries}"
        "-Dexpected_dll=${expected_dll}"
        "-Dexpected_dll_entry=${expected_dll_entry}"
        -P "${CMAKE_CURRENT_LIST_DIR}/../../../cmake/VerifyZipPackage.cmake"
    RESULT_VARIABLE _verify_result
)
if(NOT _verify_result EQUAL 0)
    _fallout3_cleanup_stage()
    message(FATAL_ERROR "Verifying Fallout 3 archive failed (${_verify_result}).")
endif()
file(RENAME "${package_archive}" "${release_archive}")

_fallout3_cleanup_stage()
