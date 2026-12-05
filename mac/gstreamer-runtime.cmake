# Stage the GStreamer factories PsiMedia needs and let macdeployqt deploy
# their linked libraries together with the rest of the application.
find_package(PkgConfig REQUIRED)
pkg_get_variable(gst_plugin_dir gstreamer-1.0 pluginsdir)
pkg_get_variable(gst_scanner_dir gstreamer-1.0 pluginscannerdir)
pkg_get_variable(gst_bin_dir gstreamer-1.0 bindir)
pkg_get_variable(gst_lib_dir gstreamer-1.0 libdir)
find_program(GST_INSPECT NAMES gst-inspect-1.0 PATHS "${gst_bin_dir}" NO_DEFAULT_PATH)
if(NOT GST_INSPECT OR NOT EXISTS "${gst_scanner_dir}/gst-plugin-scanner")
    message(FATAL_ERROR "GStreamer SDK is missing gst-inspect or gst-plugin-scanner")
endif()

# Keep a single manifest for staging and checking the packaged runtime.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/gstreamer-elements.txt" gst_elements)
set(gst_plugins)
foreach(element IN LISTS gst_elements)
    if(element MATCHES "^#|^$")
        continue()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "GST_PLUGIN_SYSTEM_PATH_1_0=${gst_plugin_dir}" "GST_PLUGIN_PATH_1_0="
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
install(PROGRAMS "${gst_scanner_dir}/gst-plugin-scanner" "${GST_INSPECT}"
        DESTINATION "${bundle_name}/Contents/MacOS")
install(FILES "${CMAKE_CURRENT_LIST_DIR}/gstreamer-elements.txt"
        DESTINATION "${bundle_name}/Contents/Resources")
