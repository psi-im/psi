# Install all code in its final bundle location before deploying or signing.
if(PSI_PLUS)
    set(bundle_name "Psi+.app")
else()
    set(bundle_name "Psi.app")
endif()

set(deploy_options -verbose=2)
if(NOT IRIS_BUNDLED_QCA AND TARGET Qca3::Qca)
    # The released QCA3 SDK installs crypto providers alongside its library.
    get_filename_component(qca_lib_dir "${Qca3-qt6_DIR}/../.." ABSOLUTE)
    set(qca_crypto_dir "${qca_lib_dir}/qca3-qt6/crypto")
    if(NOT EXISTS "${qca_crypto_dir}/libqca-ossl.dylib")
        message(FATAL_ERROR "QCA3 crypto providers not found in ${qca_crypto_dir}")
    endif()
    # macdeployqt resolves @rpath against the installed app's Frameworks
    # directory. Stage the core and its ABI-version symlink before deployment.
    file(GLOB qca_libraries "${qca_lib_dir}/libqca3-qt6*.dylib")
    if(NOT qca_libraries)
        message(FATAL_ERROR "Shared QCA3 library not found in ${qca_lib_dir}")
    endif()
    install(FILES ${qca_libraries} DESTINATION "${bundle_name}/Contents/Frameworks")
    install(DIRECTORY "${qca_crypto_dir}/" DESTINATION "${bundle_name}/Contents/PlugIns/crypto"
            FILES_MATCHING PATTERN "*.dylib")
    # QCA and QtNetwork use the same OpenSSL runtime, also used by libSRTP.
    # Keep local builds with a system-installed QCA SDK supported.
    if(EXISTS "${qca_lib_dir}/../QT-SDK-VERSION.txt")
        foreach(crypto_library libssl.3.dylib libcrypto.3.dylib)
            if(NOT EXISTS "${qca_lib_dir}/${crypto_library}")
                message(FATAL_ERROR "Shared OpenSSL missing from QCA SDK: ${crypto_library}")
            endif()
            install(FILES "${qca_lib_dir}/${crypto_library}" DESTINATION "${bundle_name}/Contents/Frameworks")
        endforeach()
        install(FILES "${qca_lib_dir}/../share/licenses/qca3/openssl/OpenSSL-LICENSE.txt"
                DESTINATION "${bundle_name}/Contents/Resources/licenses")
    endif()
    list(APPEND deploy_options "-libpath=${qca_lib_dir}"
        "-executable=\${bundle}/Contents/PlugIns/crypto/libqca-ossl.dylib")
elseif(HOMEBREW AND NOT IRIS_BUNDLED_QCA)
    install(DIRECTORY "${HOMEBREW}/opt/qca/lib/Qt${QT_DEFAULT_MAJOR_VERSION}/plugins/crypto"
            DESTINATION "${bundle_name}/Contents/PlugIns")
endif()
# The Linux packaging driver handles GStreamer selection, dependency rewriting
# and signing after installation. macdeployqt and gst-inspect are target tools.
if(CMAKE_CROSSCOMPILING AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()
set(deploy_gstreamer_helpers OFF)
if(BUILD_PSIMEDIA AND NOT ONLY_BINARY)
    set(deploy_gstreamer_helpers ON)
    include("${CMAKE_CURRENT_LIST_DIR}/gstreamer-runtime.cmake")
    # These helpers need their own executable-relative Frameworks path.
    list(APPEND deploy_options
        "-libpath=${gst_lib_dir}"
        "-executable=\${bundle}/Contents/MacOS/gst-plugin-scanner"
        "-executable=\${bundle}/Contents/MacOS/gst-inspect-1.0")
endif()
string(REPLACE ";" "\" \"" deploy_arguments "${deploy_options}")
install(CODE "set(bundle \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${bundle_name}\")
              execute_process(COMMAND \"${MACDEPLOYQT}\" \"\${bundle}\" \"${deploy_arguments}\"
                              RESULT_VARIABLE deploy_result)
              if(NOT deploy_result STREQUAL \"0\")
                  message(FATAL_ERROR \"macdeployqt failed: \${deploy_result}\")
              endif()
              # macdeployqt may leave the original LC_RPATH in non-Qt helpers
              # when their @rpath libraries are already staged in Frameworks.
              if(\"${deploy_gstreamer_helpers}\" STREQUAL \"ON\")
                  foreach(helper gst-inspect-1.0 gst-plugin-scanner)
                      set(binary \"\${bundle}/Contents/MacOS/\${helper}\")
                      execute_process(COMMAND otool -l \"\${binary}\"
                                      OUTPUT_VARIABLE load_commands RESULT_VARIABLE inspect_result)
                      if(NOT inspect_result STREQUAL \"0\")
                          message(FATAL_ERROR \"Cannot inspect \${binary}: \${inspect_result}\")
                      endif()
                      string(FIND \"\${load_commands}\" \"path @executable_path/../Frameworks (offset\" rpath_position)
                      if(rpath_position EQUAL -1)
                          execute_process(COMMAND install_name_tool -add_rpath
                                          \"@executable_path/../Frameworks\" \"\${binary}\"
                                          RESULT_VARIABLE rpath_result)
                          if(NOT rpath_result STREQUAL \"0\")
                              message(FATAL_ERROR \"Cannot relocate \${binary}: \${rpath_result}\")
                          endif()
                          execute_process(COMMAND codesign --force --sign - \"\${binary}\"
                                          RESULT_VARIABLE helper_sign_result)
                          if(NOT helper_sign_result STREQUAL \"0\")
                              message(FATAL_ERROR \"Cannot sign \${binary}: \${helper_sign_result}\")
                          endif()
                      endif()
                  endforeach()
              endif()
              # Psi only uses SQLite.
              file(GLOB drivers \"\${bundle}/Contents/PlugIns/sqldrivers/*.dylib\")
              foreach(driver IN LISTS drivers)
                  if(NOT driver MATCHES \"/libqsqlite[.]dylib$\")
                      file(REMOVE \"\${driver}\")
                  endif()
              endforeach()
              # macdeployqt does not necessarily sign pre-staged dylibs.
              # Intel SDK binaries may have no signature at all; sign the
              # actual library files after relocation, before the outer app.
              file(GLOB qca_binaries \"\${bundle}/Contents/Frameworks/libqca3-qt6*.dylib\"\n                        \"\${bundle}/Contents/Frameworks/libssl.3.dylib\"\n                        \"\${bundle}/Contents/Frameworks/libcrypto.3.dylib\")
              foreach(binary IN LISTS qca_binaries)
                  if(NOT IS_SYMLINK \"\${binary}\")
                      execute_process(COMMAND codesign --force --sign - \"\${binary}\"
                                      RESULT_VARIABLE qca_sign_result)
                      if(NOT qca_sign_result STREQUAL \"0\")
                          message(FATAL_ERROR \"Cannot sign \${binary}: \${qca_sign_result}\")
                      endif()
                  endif()
              endforeach()
              execute_process(COMMAND codesign --force --sign - \"\${bundle}\"
                              RESULT_VARIABLE sign_result)
              if(NOT sign_result STREQUAL \"0\")
                  message(FATAL_ERROR \"Bundle signing failed: \${sign_result}\")
              endif()")
