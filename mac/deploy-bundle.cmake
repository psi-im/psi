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
    list(APPEND deploy_options "-libpath=${qca_lib_dir}")
elseif(HOMEBREW AND NOT IRIS_BUNDLED_QCA)
    install(DIRECTORY "${HOMEBREW}/opt/qca/lib/Qt${QT_DEFAULT_MAJOR_VERSION}/plugins/crypto"
            DESTINATION "${bundle_name}/Contents/PlugIns")
endif()
if(BUILD_PSIMEDIA AND NOT ONLY_BINARY)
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
              # Psi only uses SQLite.
              file(GLOB drivers \"\${bundle}/Contents/PlugIns/sqldrivers/*.dylib\")
              foreach(driver IN LISTS drivers)
                  if(NOT driver MATCHES \"/libqsqlite[.]dylib$\")
                      file(REMOVE \"\${driver}\")
                  endif()
              endforeach()
              execute_process(COMMAND codesign --force --sign - \"\${bundle}\"
                              RESULT_VARIABLE sign_result)
              if(NOT sign_result STREQUAL \"0\")
                  message(FATAL_ERROR \"Bundle signing failed: \${sign_result}\")
              endif()")
