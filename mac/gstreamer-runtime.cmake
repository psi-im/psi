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
install(FILES ${gst_plugins} DESTINATION "${bundle_name}/Contents/PlugIns/gstreamer-1.0")
install(PROGRAMS "${GST_SCANNER}" "${GST_INSPECT}"
        DESTINATION "${bundle_name}/Contents/MacOS")
install(FILES "${CMAKE_CURRENT_LIST_DIR}/gstreamer-elements.txt"
        DESTINATION "${bundle_name}/Contents/Resources")
