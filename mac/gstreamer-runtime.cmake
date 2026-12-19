# Stage the GStreamer factories PsiMedia needs and let macdeployqt deploy
# their linked libraries together with the rest of the application.
find_package(PkgConfig REQUIRED)
pkg_get_variable(gst_prefix gstreamer-1.0 prefix)
pkg_get_variable(gst_plugin_dir gstreamer-1.0 pluginsdir)
pkg_get_variable(gst_scanner_dir gstreamer-1.0 pluginscannerdir)
pkg_get_variable(gst_bin_dir gstreamer-1.0 bindir)
pkg_get_variable(gst_lib_dir gstreamer-1.0 libdir)
# Cerbero installs the helpers under the framework prefix. Its .pc file
# need not export bindir (or an absolute scanner directory).
find_program(GST_INSPECT NAMES gst-inspect-1.0
    HINTS "${gst_bin_dir}" "${gst_prefix}/bin" "${gst_lib_dir}/../bin" NO_DEFAULT_PATH)
find_program(GST_SCANNER NAMES gst-plugin-scanner
    HINTS "${gst_scanner_dir}" "${gst_prefix}/libexec/gstreamer-1.0"
          "${gst_lib_dir}/../libexec/gstreamer-1.0" NO_DEFAULT_PATH)
if(NOT GST_INSPECT OR NOT GST_SCANNER)
    message(FATAL_ERROR "GStreamer SDK helpers not found: prefix=${gst_prefix}, libdir=${gst_lib_dir}, "
        "bindir=${gst_bin_dir}, pluginscannerdir=${gst_scanner_dir}, "
        "inspect=${GST_INSPECT}, scanner=${GST_SCANNER}")
endif()
message(STATUS "GStreamer SDK: plugins=${gst_plugin_dir}, inspect=${GST_INSPECT}, scanner=${GST_SCANNER}")

# Keep a single manifest for staging and checking the packaged runtime.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/gstreamer-elements.txt" gst_elements)
set(gst_plugins)
foreach(element IN LISTS gst_elements)
    if(element MATCHES "^#|^$")
        continue()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "GST_PLUGIN_SYSTEM_PATH_1_0=${gst_plugin_dir}" "GST_PLUGIN_PATH_1_0="
        "GST_PLUGIN_SCANNER_1_0=${GST_SCANNER}"
        "${GST_INSPECT}" "${element}"
        OUTPUT_VARIABLE info ERROR_VARIABLE error RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "GStreamer factory ${element} unavailable: ${error}")
    endif()
    string(REGEX MATCH "Filename[ \t]+([^\r\n]+)" filename "${info}")
    string(STRIP "${CMAKE_MATCH_1}" plugin)
    if(NOT EXISTS "${plugin}")
        message(FATAL_ERROR "Cannot locate GStreamer plugin for ${element}")
    endif()
    list(APPEND gst_plugins "${plugin}")
endforeach()
list(REMOVE_DUPLICATES gst_plugins)

# macdeployqt cannot resolve SDK @rpath dependencies after the original
# library search paths have been replaced by bundle paths. Seed Frameworks
# with the exact ABI names referenced by the selected SDK binaries, including
# the dependencies of those libraries. Do not copy the entire SDK.
pkg_check_modules(gst_runtime REQUIRED gstreamer-1.0 gstreamer-app-1.0
    gstreamer-base-1.0 gstreamer-audio-1.0 gstreamer-video-1.0
    gstreamer-rtp-1.0 glib-2.0 gobject-2.0 gthread-2.0)
set(gst_pending ${gst_plugins} "${GST_SCANNER}" "${GST_INSPECT}" ${gst_runtime_LINK_LIBRARIES})
set(gst_staged_names)
if(PSIMEDIA_SRTP_LIBRARY)
    list(APPEND gst_pending "${PSIMEDIA_SRTP_LIBRARY}")
    get_filename_component(srtp_lib_dir "${PSIMEDIA_SRTP_LIBRARY}" DIRECTORY)
endif()
while(gst_pending)
    list(GET gst_pending 0 binary)
    list(REMOVE_AT gst_pending 0)
    execute_process(COMMAND otool -L "${binary}" OUTPUT_VARIABLE dependencies RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Cannot inspect GStreamer dependency: ${binary}")
    endif()
    string(REPLACE "\n" ";" dependency_lines "${dependencies}")
    foreach(line IN LISTS dependency_lines)
        if(NOT line MATCHES "^[ \t]+@rpath/([^ \t/]+[.]dylib) ")
            continue()
        endif()
        set(name "${CMAKE_MATCH_1}")
        # otool -L includes LC_ID_DYLIB. The selected plugins are already
        # installed in PlugIns/gstreamer, not in the SDK's library directory.
        # Keep library IDs for the linked SDK libraries: those seed Frameworks.
        get_filename_component(binary_name "${binary}" NAME)
        if(binary IN_LIST gst_plugins AND name STREQUAL binary_name)
            continue()
        endif()
        if(name IN_LIST gst_staged_names)
            continue()
        endif()
        # Reuse the same OpenSSL as QCA and libSRTP, not the SDK's copy.
        if(name MATCHES "^lib(ssl|crypto)[.]3[.]dylib$" AND EXISTS "${qca_lib_dir}/${name}")
            set(library "${qca_lib_dir}/${name}")
        elseif(name MATCHES "^lib(ssl|crypto)[.]3[.]dylib$" AND EXISTS "${OPENSSL_ROOT_DIR}/lib/${name}")
            set(library "${OPENSSL_ROOT_DIR}/lib/${name}")
        elseif(srtp_lib_dir AND EXISTS "${srtp_lib_dir}/${name}")
            set(library "${srtp_lib_dir}/${name}")
        elseif(EXISTS "${gst_lib_dir}/${name}")
            set(library "${gst_lib_dir}/${name}")
        else()
            message(FATAL_ERROR "Unresolved GStreamer dependency ${name} in ${binary}")
        endif()
        list(APPEND gst_staged_names "${name}")
        list(APPEND gst_pending "${library}")
        # Dereference SDK symlinks but preserve the requested ABI filename.
        get_filename_component(real_library "${library}" REALPATH)
        install(FILES "${real_library}" DESTINATION "${bundle_name}/Contents/Frameworks" RENAME "${name}")
    endforeach()
endwhile()

# A dotted directory under PlugIns is treated as a nested bundle by codesign.
install(FILES ${gst_plugins} DESTINATION "${bundle_name}/Contents/PlugIns/gstreamer")
install(PROGRAMS "${GST_SCANNER}" "${GST_INSPECT}"
        DESTINATION "${bundle_name}/Contents/MacOS")
install(FILES "${CMAKE_CURRENT_LIST_DIR}/gstreamer-elements.txt"
        DESTINATION "${bundle_name}/Contents/Resources")
