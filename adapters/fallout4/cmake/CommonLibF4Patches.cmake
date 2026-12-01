include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/NativeDependencies.cmake")
inputnext_native_dependency_patch_ids(fallout4 commonlibf4 _commonlibf4_patch_ids)
list(LENGTH _commonlibf4_patch_ids _commonlibf4_patch_count)
if(NOT _commonlibf4_patch_count EQUAL 2)
    message(FATAL_ERROR "The CommonLibF4 dependency must declare exactly two repository-owned amendments.")
endif()

set(INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_IDS "${_commonlibf4_patch_ids}")
foreach(_commonlibf4_patch_id IN LISTS _commonlibf4_patch_ids)
    inputnext_native_dependency_patch_metadata(
        fallout4 commonlibf4 "${_commonlibf4_patch_id}" _commonlibf4_patch)
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_ID" "${_commonlibf4_patch_ID}")
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_PATH" "${_commonlibf4_patch_PATH}")
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_INPUT_LF" "${_commonlibf4_patch_INPUT_lf}")
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_INPUT_CRLF" "${_commonlibf4_patch_INPUT_crlf}")
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_OUTPUT_LF" "${_commonlibf4_patch_OUTPUT_lf}")
    set("INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${_commonlibf4_patch_id}_OUTPUT_CRLF" "${_commonlibf4_patch_OUTPUT_crlf}")
endforeach()

function(_fallout4_patch_anchors patch_id out_original out_patched)
    if(patch_id STREQUAL "inputnext-commonlibf4-animation-manager-destructor-v1")
        set(${out_original}
            "\n\tpublic:\n\t\t// Ragdoll availability, including the keyframed bodies of an animated actor."
            PARENT_SCOPE)
        set(${out_patched}
            "\n\tpublic:\n\t\t~BSAnimationGraphManager() override;\n\n\t\t// Ragdoll availability, including the keyframed bodies of an animated actor."
            PARENT_SCOPE)
    elseif(patch_id STREQUAL "inputnext-commonlibf4-bshkb-ragdoll-member-v1")
        set(${out_original} "return interface ? interface->ragdoll.get() : nullptr;" PARENT_SCOPE)
        set(${out_patched} "return interface ? interface->m_ragdoll.get() : nullptr;" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "Unrecognized CommonLibF4 amendment id: ${patch_id}")
    endif()
endfunction()

function(_fallout4_apply_single_commonlibf4_patch source_dir patch_id out_sha256)
    set(_patch_path "${INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${patch_id}_PATH}")
    set(_input_lf "${INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${patch_id}_INPUT_LF}")
    set(_input_crlf "${INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${patch_id}_INPUT_CRLF}")
    set(_output_lf "${INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${patch_id}_OUTPUT_LF}")
    set(_output_crlf "${INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_${patch_id}_OUTPUT_CRLF}")

    set(_target_file "${source_dir}/${_patch_path}")
    if(NOT EXISTS "${_target_file}")
        message(FATAL_ERROR "The pinned CommonLibF4 file for ${patch_id} is missing: ${_target_file}")
    endif()

    file(SHA256 "${_target_file}" _raw_hash)
    if(_raw_hash STREQUAL "${_output_lf}" OR _raw_hash STREQUAL "${_output_crlf}")
        set(${out_sha256} "${_raw_hash}" PARENT_SCOPE)
        return()
    elseif(_raw_hash STREQUAL "${_input_lf}")
        set(_newline_style LF)
        set(_expected_disk_hash "${_output_lf}")
    elseif(_raw_hash STREQUAL "${_input_crlf}")
        set(_newline_style CRLF)
        set(_expected_disk_hash "${_output_crlf}")
    else()
        message(FATAL_ERROR
            "The CommonLibF4 file for ${patch_id} has an unexpected SHA256 "
            "(${_raw_hash}); refusing to modify ${_target_file}.")
    endif()

    file(READ "${_target_file}" _file_contents)
    string(REPLACE "\r\n" "\n" _normalized_contents "${_file_contents}")
    _fallout4_patch_anchors("${patch_id}" _original_anchor _patched_anchor)
    string(REPLACE "${_original_anchor}" "${_patched_anchor}" _patched_contents "${_normalized_contents}")
    if(_patched_contents STREQUAL _normalized_contents)
        message(FATAL_ERROR
            "The verified CommonLibF4 file did not contain the expected amendment anchor for ${patch_id}: ${_target_file}")
    endif()

    string(SHA256 _patched_lf_hash "${_patched_contents}")
    if(NOT _patched_lf_hash STREQUAL "${_output_lf}")
        message(FATAL_ERROR
            "The CommonLibF4 amendment ${patch_id} produced an unexpected SHA256 "
            "(${_patched_lf_hash}); refusing to modify ${_target_file}.")
    endif()

    file(CONFIGURE
        OUTPUT "${_target_file}"
        CONTENT "${_patched_contents}"
        @ONLY
        NEWLINE_STYLE "${_newline_style}"
    )
    file(SHA256 "${_target_file}" _written_hash)
    if(NOT _written_hash STREQUAL "${_expected_disk_hash}")
        message(FATAL_ERROR
            "The written CommonLibF4 amendment ${patch_id} SHA256 (${_written_hash}) "
            "did not match the expected disk SHA256 (${_expected_disk_hash}).")
    endif()
    set(${out_sha256} "${_written_hash}" PARENT_SCOPE)
endfunction()

function(fallout4_patch_commonlibf4 source_dir)
    set(_applied_hashes)
    foreach(_patch_id IN LISTS INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_IDS)
        _fallout4_apply_single_commonlibf4_patch("${source_dir}" "${_patch_id}" _applied_sha256)
        list(APPEND _applied_hashes "${_applied_sha256}")
    endforeach()
    list(JOIN _applied_hashes "," _joined_hashes)
    set(INPUTNEXT_FALLOUT4_COMMONLIBF4_PATCH_SHA256 "${_joined_hashes}" PARENT_SCOPE)
endfunction()
