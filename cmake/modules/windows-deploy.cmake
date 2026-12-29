# SPDX-License-Identifier: GPL-2.0-or-later
# Shared by developer targets, local production builds and Windows CI.
function(psi_add_windeploy tool root deps)
    set(exe "$<TARGET_FILE:${PROJECT_NAME}>")
    set(flags "$<IF:$<CONFIG:Debug>,--debug,--release>")
    if(PSI_WINDOWS_RUNTIME_SDK)
        set(exe "${root}/$<TARGET_FILE_NAME:${PROJECT_NAME}>")
        list(APPEND flags --no-compiler-runtime --verbose 2)
        if(MSVC)
            list(APPEND flags --translationdir "${root}/translations")
        else()
            list(APPEND flags --no-angle)
        endif()
    endif()
    add_custom_target(windeploy
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${root}/qtplugins" "${root}/translations"
        COMMAND "${tool}" ${flags} --dir "${root}" --libdir "${root}"
            --plugindir "${root}/qtplugins" "${exe}"
        COMMENT "Deploying Qt runtime to ${root}" VERBATIM)
    add_dependencies(windeploy ${deps})
endfunction()

function(psi_add_sdk_deployment root deps)
    if(USE_MXE OR IRIS_BUNDLED_QCA OR NOT PSI_WINDOWS_QT_ROOT)
        message(FATAL_ERROR "Windows runtime SDK requires native Windows, shared QCA and PSI_WINDOWS_QT_ROOT")
    endif()
    set(qt "${PSI_WINDOWS_QT_ROOT}")
    set(profile "${PSI_WINDOWS_PROFILE}")
    if(NOT MSVC AND NOT profile MATCHES "^(legacy-win7|modern)$")
        message(FATAL_ERROR "Set PSI_WINDOWS_PROFILE to legacy-win7 or modern for MinGW")
    endif()
    if(MSVC)
        set(profile msvc)
        set(audit prepare_package_msvc.py)
        set(args --qt-root "${qt}")
    else()
        set(audit prepare_package.py)
        set(arch x86)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(arch x64)
        endif()
        set(args --mingw-prefix "${qt}" --arch "${arch}" --profile "${profile}")
    endif()
    find_program(WINDEPLOYQTBIN NAMES windeployqt-qt${QT_DEFAULT_MAJOR_VERSION} windeployqt
        PATHS "${qt}/bin" NO_DEFAULT_PATH)
    find_program(PSI_DEPLOY_PYTHON NAMES python python3)
    if(NOT WINDEPLOYQTBIN OR NOT PSI_DEPLOY_PYTHON)
        message(FATAL_ERROR "Windows SDK deployment requires windeployqt in ${qt}/bin and Python")
    endif()
    set(scripts "${PROJECT_SOURCE_DIR}/packaging/windows")
    add_custom_target(${deps}
        COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" "-DSDK=${PSI_WINDOWS_RUNTIME_SDK}"
            "-DPROFILE=${profile}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/windows-runtime.cmake"
        VERBATIM)
    if(PSI_WINDOWS_SRTP_DIR)
        # Use the compiler's runtime, not the older GCC shipped by GStreamer.
        set(gcc_runtime libgcc_s_seh-1.dll)
        if(arch STREQUAL "x86")
            set(gcc_runtime libgcc_s_dw2-1.dll)
        endif()
        file(GLOB srtp "${PSI_WINDOWS_SRTP_DIR}/lib/*srtp2*.dll")
        if(NOT srtp)
            message(FATAL_ERROR "Missing SRTP runtime in ${PSI_WINDOWS_SRTP_DIR}")
        endif()
        add_custom_command(TARGET ${deps} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${srtp} "${qt}/bin/libstdc++-6.dll"
                "${qt}/bin/${gcc_runtime}" "${qt}/bin/libwinpthread-1.dll" "${root}"
            COMMAND "${PSI_DEPLOY_PYTHON}" "${scripts}/prepare_package.py" --isolate-jpeg
                --root "${root}" --mingw-prefix "${qt}" VERBATIM)
    endif()
    psi_add_windeploy("${WINDEPLOYQTBIN}" "${root}" "${deps}")
    if(NOT PSI_WINDOWS_DEPENDENCY_REPORT)
        set(PSI_WINDOWS_DEPENDENCY_REPORT "${CMAKE_BINARY_DIR}/dependencies.txt")
    endif()
    add_custom_command(TARGET windeploy POST_BUILD
        COMMAND "${PSI_DEPLOY_PYTHON}" "${scripts}/${audit}" ${args}
            --root "${root}" --sdk "${PSI_WINDOWS_RUNTIME_SDK}"
            --executable "$<TARGET_FILE_NAME:${PROJECT_NAME}>" --report "${PSI_WINDOWS_DEPENDENCY_REPORT}"
        VERBATIM)
endfunction()
