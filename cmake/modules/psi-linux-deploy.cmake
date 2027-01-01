include(GNUInstallDirs)

# Templates relative to the plugins directory.
# Only the Qt plugins required by the application are listed here.
set(DEPLOY_QT_PLUGIN_PATTERNS
    "imageformats/libqgif.so"
    "imageformats/libqheif.so"
    "imageformats/libqicns.so"
    "imageformats/libqico.so"
    "imageformats/libqjpeg.so"
    "imageformats/libqmng.so"
    "imageformats/libqpdf.so"
    "imageformats/libqsvg.so"
    "imageformats/libqtga.so"
    "imageformats/libqtiff.so"
    "imageformats/libqwbmp.so"
    "imageformats/libqwebp.so"
    "iconengines/libqsvgicon.so"
    "multimedia/libffmpegmediaplugin.so"
    "networkinformation/libqnetworkmanager.so"
    "platforminputcontexts/libcomposeplatforminputcontextplugin.so"
    "platforms/libqwayland*.so"
    "platforms/libqxcb.so"
    "platformthemes/libqxdgdesktopportal.so"
    "platformthemes/libqgtk3.so"
    "position/libqtposition_nmea.so"
    "position/libqtposition_positionpoll.so"
    "sqldrivers/libqsqlite.so"
    "tls/libqcertonlybackend.so"
    "tls/libqopensslbackend.so"
    "xcbglintegrations/libqxcb-glx-integration.so"
    "wayland-decoration-client/libbradient.so"
    "wayland-graphics-integration-client/*.so"
    "wayland-shell-integration/libfullscreen-shell-v1.so"
    "wayland-shell-integration/libivi-shell.so"
    "wayland-shell-integration/libqt-shell.so"
    "wayland-shell-integration/libwl-shell-plugin.so"
    "wayland-shell-integration/libxdg-shell.so"
    "/usr/${CMAKE_INSTALL_LIBDIR}/qca3-qt${QT_DEFAULT_MAJOR_VERSION}/crypto/*.so"
    "/usr/lib/qca3-qt${QT_DEFAULT_MAJOR_VERSION}/crypto/*.so"
    "/usr/${CMAKE_INSTALL_LIBDIR}/ossl-modules/legacy.so"
    "/usr/${CMAKE_INSTALL_LIBDIR}/sasl2/*.so*"
)

# GStreamer plugin masks, if they are to be bundled with the AppImage.
# For example, with the standard GStreamer layout on Linux:
set(DEPLOY_GSTREAMER_PLUGIN_PATTERNS
    "gstreamer-1.0/libgstalsa.so"
    "gstreamer-1.0/libgstapp.so"
    "gstreamer-1.0/libgstaudioconvert.so"
    "gstreamer-1.0/libgstaudiomixer.so"
    "gstreamer-1.0/libgstaudioresample.so"
    "gstreamer-1.0/libgstaudiotestsrc.so"
    "gstreamer-1.0/libgstcoreelements.so"
    "gstreamer-1.0/libgstdecklink.so"
    "gstreamer-1.0/libgstjpeg.so"
    "gstreamer-1.0/libgstlibav.so"
    "gstreamer-1.0/libgstlevel.so"
    "gstreamer-1.0/libgstmulaw.so"
    "gstreamer-1.0/libgstogg.so"
    "gstreamer-1.0/libgstopus.so"
    "gstreamer-1.0/libgstossaudio.so"
    "gstreamer-1.0/libgstpipewire.so"
    "gstreamer-1.0/libgstplayback.so"
    "gstreamer-1.0/libgstpulseaudio.so"
    "gstreamer-1.0/libgstrtp.so"
    "gstreamer-1.0/libgstrtpmanager.so"
    "gstreamer-1.0/libgsttypefindfunctions.so"
    "gstreamer-1.0/libgstvideo4linux2.so"
    "gstreamer-1.0/libgstvideoconvertscale.so"
    # GStreamer < 1.22 distributes these as separate plugins.
    "gstreamer-1.0/libgstvideoconvert.so"
    "gstreamer-1.0/libgstvideoscale.so"
    "gstreamer-1.0/libgstvideoparsersbad.so"
    "gstreamer-1.0/libgstvideotestsrc.so"
    "gstreamer-1.0/libgstvideorate.so"
    "gstreamer-1.0/libgstvolume.so"
    "gstreamer-1.0/libgstvorbis.so"
    "gstreamer-1.0/libgstvpx.so"
    "gstreamer-1.0/libgstwebrtcdsp.so"
    "gstreamer-1.0/libgstximagesrc.so"
    "spa-*/audioconvert/libspa-audioconvert.so"
    "spa-*/audiomixer/libspa-audiomixer.so"
    "spa-*/support/libspa-dbus.so"
    "spa-*/support/libspa-support.so"
    "spa-*/support/libspa-journal.so"
    "pipewire-*/libpipewire-module-adapter.so"
    "pipewire-*/libpipewire-module-client-device.so"
    "pipewire-*/libpipewire-module-client-node.so"
    "pipewire-*/libpipewire-module-metadata.so"
    "pipewire-*/libpipewire-module-protocol-native.so"
    "pipewire-*/libpipewire-module-rt.so"
    "pipewire-*/libpipewire-module-session-manager.so"
    "pulseaudio/libpulsecommon-*.so"
)

set(_qmake "qmake${QT_DEFAULT_MAJOR_VERSION}")
find_program(_qmake_executable NAMES "${_qmake}" REQUIRED)

function(get_qt_path _IN_VARIABLE _OUT_VARIABLE)
    execute_process(
        COMMAND "${_qmake_executable}" -query ${_IN_VARIABLE}
        OUTPUT_VARIABLE OUT_VARIABLE
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    if(OUT_VARIABLE)
        message(STATUS "${_OUT_VARIABLE} ${OUT_VARIABLE}")
        set(${_OUT_VARIABLE} "${OUT_VARIABLE}" PARENT_SCOPE)
    endif()
endfunction()

set(PSI_APPIMAGE_GSTREAMER_SDK "" CACHE PATH "Optional staged GStreamer extra runtime SDK for AppImage")
set(PSI_APPIMAGE_QCA_PREFIX "" CACHE PATH "Optional relocatable QCA prefix for AppImage")
set(PSI_APPIMAGE_SRTP_LIBRARY "" CACHE FILEPATH "OpenSSL-backed SRTP library with its SONAME filename")
set(PSI_APPIMAGE_SRTP_SOURCES "" CACHE FILEPATH "Corresponding SRTP source archive")

function(install_appimage_runtime_deps)
    if(PSI_REQUIRE_PQOMEMO AND PQOmemo_DIR)
        get_filename_component(_pq_root "${PQOmemo_DIR}/../../.." ABSOLUTE)
        install(FILES "${_pq_root}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/${PROJECT_NAME}/pqomemo")
    endif()
    set(_output_dir "${CMAKE_CURRENT_BINARY_DIR}/psi")
    set(_app "${_output_dir}/${_CPACK_PACKAGE_NAME}")
    set(_psi_plugin_dir "${_output_dir}/plugins")
    set(_lib_dir "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")
    if(BUILD_PSIMEDIA)
        set(_psimedia_lib "${_psi_plugin_dir}/libmediaplugin.so")
        # Use the scanner from the same GStreamer installation as the plugins.
        find_package(PkgConfig REQUIRED)
        pkg_get_variable(_gst_scanner_dir gstreamer-1.0 pluginscannerdir)
        find_program(_gst_scanner NAMES gst-plugin-scanner
            HINTS "${_gst_scanner_dir}"
                  "${_lib_dir}/gstreamer1.0/gstreamer-1.0"
                  "${_lib_dir}/gstreamer-1.0"
                  "${CMAKE_INSTALL_FULL_LIBEXECDIR}/gstreamer-1.0"
            REQUIRED)
        install(PROGRAMS "${_gst_scanner}"
            DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/psi/gstreamer-1.0")
        # A client config matching the bundled PipeWire library is needed even
        # on hosts without the distro's PipeWire package or config directory.
        if(EXISTS "${_lib_dir}/gstreamer-1.0/libgstpipewire.so")
            find_file(_pipewire_client_conf NAMES client.conf
                PATHS /usr/share/pipewire /etc/pipewire NO_DEFAULT_PATH REQUIRED)
            install(FILES "${_pipewire_client_conf}"
                DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/psi/pipewire")
        endif()
    endif()
    get_qt_path(QT_INSTALL_DATA _qt_install_data)
    get_qt_path(QT_INSTALL_TRANSLATIONS _qt_translations_dir)
    get_qt_path(QT_INSTALL_LIBEXECS _qt_libexec_dir)
    get_qt_path(QT_INSTALL_BINS _qt_bins_dir)
    get_qt_path(QT_INSTALL_ARCHDATA _qt_arch_dir)

    set(_plugin_dir "${_qt_arch_dir}/plugins")

    # Pass values ​​to install(CODE) so that the code executes during installation.
    set(_deploy_code [=[
if(CMAKE_VERSION GREATER_EQUAL 4.3.0)
    if(POLICY CMP0207)
        cmake_policy(SET CMP0207 NEW)
    endif()
endif()
set(_executables "@_app@")
set(_scan_targets "${_executables}")
set(_plugin_dir "@_plugin_dir@")
set(_qt_plugin_patterns "@DEPLOY_QT_PLUGIN_PATTERNS@")
set(_gst_plugin_patterns "@DEPLOY_GSTREAMER_PLUGIN_PATTERNS@")
set(_qt_translations_dir "@_qt_translations_dir@")
set(_qt_libexec_dir "@_qt_libexec_dir@")
set(_qt_bins_dir "@_qt_bins_dir@")
set(_lib_dir "@_lib_dir@")
set(_build_psimedia @BUILD_PSIMEDIA@)
set(_gst_sdk "@PSI_APPIMAGE_GSTREAMER_SDK@")
set(_qca_prefix "@PSI_APPIMAGE_QCA_PREFIX@")
set(_qca_plugins)
set(_srtp_library "@PSI_APPIMAGE_SRTP_LIBRARY@")
set(_srtp_sources "@PSI_APPIMAGE_SRTP_SOURCES@")

set(_plugins_to_scan)

message(STATUS "CPack: get runtime dependencies")

# Add only selected Qt plugins. file(GLOB) expands wildcards,
# for example, platforms/libxcb*.so.
# except qca3 plugins path which set as full pattern
foreach(_pattern IN LISTS _qt_plugin_patterns)
    if(_qca_prefix AND _pattern MATCHES "/qca3-qt[^/]+/crypto/")
        continue()
    endif()
    if(_pattern MATCHES "^/usr/")
        file(GLOB _matches LIST_DIRECTORIES FALSE
        "${_pattern}")
    else()
        file(GLOB _matches LIST_DIRECTORIES FALSE
        "${_plugin_dir}/${_pattern}")
    endif()
    list(APPEND _plugins_to_scan ${_matches})
endforeach()

if(_qca_prefix)
    file(GLOB _qca_plugins LIST_DIRECTORIES FALSE
        "${_qca_prefix}/lib/qca3-qt@QT_DEFAULT_MAJOR_VERSION@/crypto/*.so")
    foreach(_provider IN ITEMS ossl cyrus-sasl)
        if(NOT EXISTS "${_qca_prefix}/lib/qca3-qt@QT_DEFAULT_MAJOR_VERSION@/crypto/libqca-${_provider}.so")
            message(FATAL_ERROR "Relocatable QCA provider missing: ${_provider}")
        endif()
    endforeach()
    list(APPEND _plugins_to_scan ${_qca_plugins})
endif()

# Optional media plugin.
if(_build_psimedia)
    list(APPEND _scan_targets "@_gst_scanner@")
    if(EXISTS "@_psimedia_lib@")
        list(APPEND _scan_targets @_psimedia_lib@)
    endif()

    # GStreamer plugins are searched for recursively in the application's plugin directory.
    foreach(_pattern IN LISTS _gst_plugin_patterns)
        # Prefer the pinned SDK over a distro copy of the same plugin.
        if(_gst_sdk AND _pattern STREQUAL "gstreamer-1.0/libgstwebrtcdsp.so")
            continue()
        endif()
        file(GLOB _matches LIST_DIRECTORIES FALSE
            "${_lib_dir}/${_pattern}")
        list(APPEND _plugins_to_scan ${_matches})
    endforeach()
    if(_gst_sdk)
        set(_gst_sdk_plugin "${_gst_sdk}/lib/gstreamer-1.0/libgstwebrtcdsp.so")
        if(NOT EXISTS "${_gst_sdk_plugin}")
            message(FATAL_ERROR "Missing GStreamer SDK plugin: ${_gst_sdk_plugin}")
        endif()
        list(APPEND _scan_targets "${_gst_sdk_plugin}")
    endif()
endif()

list(REMOVE_DUPLICATES _plugins_to_scan)
list(APPEND _scan_targets ${_plugins_to_scan})


# glibc and its companion DSOs form one ABI with the host's loader/libc.
# In particular libresolv references GLIBC_PRIVATE; bundling it separately
# would couple it to the build host's libc even on another glibc 2.35 system.
set(_glibc_system_libraries
    ".*/ld-linux[^/]*\\.so.*"
    ".*/lib(c|m|mvec|pthread|dl|rt|resolv|util|anl|nss_[^/]*|BrokenLocale|thread_db)\\.so.*"
)

# First, scan the application.
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${_executables}"
    RESOLVED_DEPENDENCIES_VAR _app_deps
    UNRESOLVED_DEPENDENCIES_VAR _unresolved
    POST_EXCLUDE_REGEXES ${_glibc_system_libraries}
)
list(APPEND _all_deps ${_app_deps})

# Supplement the set with executable and library targets.
# Scan each target individually: LIBRARIES is used for libraries,
# and EXECUTABLES for executables.
foreach(_target IN LISTS _scan_targets)
    if(NOT EXISTS "${_target}")
        message(FATAL_ERROR "Runtime dependency scan target does not exist: ${_target}")
    endif()

    if(_target MATCHES "\\.(so(\\.[0-9.]+)?)$")
        file(GET_RUNTIME_DEPENDENCIES
            LIBRARIES "${_target}"
            RESOLVED_DEPENDENCIES_VAR _deps
            UNRESOLVED_DEPENDENCIES_VAR _unresolved
            POST_EXCLUDE_REGEXES ${_glibc_system_libraries}
        )
    else()
        file(GET_RUNTIME_DEPENDENCIES
            EXECUTABLES "${_target}"
            RESOLVED_DEPENDENCIES_VAR _deps
            UNRESOLVED_DEPENDENCIES_VAR _unresolved
            POST_EXCLUDE_REGEXES ${_glibc_system_libraries}
        )
    endif()

    list(APPEND _all_deps ${_deps})
endforeach()

list(REMOVE_DUPLICATES _all_deps)

# It is best not to ignore unresolved dependencies: otherwise, the AppImage might
# build successfully but fail to launch on the target system.
if(_unresolved)
    message(WARNING "Unresolved runtime dependencies: ${_unresolved}")
endif()

set(_lib_dest "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_LIBDIR@")
file(MAKE_DIRECTORY "${_lib_dest}")
set(_bin_dest "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_BINDIR@")
file(MAKE_DIRECTORY "${_bin_dest}")

foreach(_dep IN LISTS _all_deps)
    if(NOT EXISTS "${_dep}")
        continue()
    endif()

    # Flatten symlink chains (including Debian's /etc/alternatives links).
    # Preserve the dependency's requested SONAME without retaining links
    # to the build host, which CPack/patchelf cannot safely process.
    file(REAL_PATH "${_dep}" _real_dep)
    get_filename_component(_dep_name "${_dep}" NAME)
    file(INSTALL DESTINATION "${_lib_dest}" TYPE FILE
        FILES "${_real_dep}" RENAME "${_dep_name}")
endforeach()

# The Iris SDK can still resolve the distro QCA while scanning its ELF
# dependencies. Always deploy the exact same-ABI relocatable QCA last.
if(_qca_prefix)
    set(_qca_soname "libqca3-qt@QT_DEFAULT_MAJOR_VERSION@.so.3")
    if(NOT EXISTS "${_qca_prefix}/lib/${_qca_soname}")
        message(FATAL_ERROR "Relocatable QCA runtime missing: ${_qca_soname}")
    endif()
    file(REAL_PATH "${_qca_prefix}/lib/${_qca_soname}" _qca_real)
    file(REMOVE "${_lib_dest}/${_qca_soname}")
    file(INSTALL DESTINATION "${_lib_dest}" TYPE FILE FILES "${_qca_real}" RENAME "${_qca_soname}")
endif()

# Deploy the staged SDK in the same relative layout used by its RPATH.
# Install after dependency discovery so the pinned private SONAME files win.
if(_build_psimedia AND _gst_sdk)
    file(GLOB _sdk_libraries LIST_DIRECTORIES FALSE "${_gst_sdk}/lib/*.so*")
    if(NOT _sdk_libraries)
        message(FATAL_ERROR "GStreamer SDK runtime libraries are missing")
    endif()
    file(INSTALL DESTINATION "${_lib_dest}" TYPE FILE FILES ${_sdk_libraries})
    file(INSTALL DESTINATION "${_lib_dest}/gstreamer-1.0" TYPE FILE FILES "${_gst_sdk_plugin}")
    file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_DATAROOTDIR@/@PROJECT_NAME@/gstreamer-extra-sdk"
        TYPE DIRECTORY FILES "${_gst_sdk}/licenses")
    file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_DATAROOTDIR@/@PROJECT_NAME@/gstreamer-extra-sdk"
        TYPE FILE FILES "${_gst_sdk}/manifest.json" "${_gst_sdk}/build-packages.txt")
endif()

# A source-built SRTP library must win even if a distro plugin resolves
# another libSRTP with the same SONAME during dependency discovery.
if(_build_psimedia AND _srtp_library)
    if(NOT EXISTS "${_srtp_library}" OR NOT EXISTS "${_srtp_sources}")
        message(FATAL_ERROR "Missing locked SRTP runtime or corresponding sources")
    endif()
    get_filename_component(_srtp_soname "${_srtp_library}" NAME)
    file(REAL_PATH "${_srtp_library}" _srtp_real)
    file(REMOVE "${_lib_dest}/${_srtp_soname}")
    file(INSTALL DESTINATION "${_lib_dest}" TYPE FILE FILES "${_srtp_real}" RENAME "${_srtp_soname}")
    file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_DATAROOTDIR@/@PROJECT_NAME@/srtp"
        TYPE FILE FILES "${_srtp_sources}")
endif()

# Install qt plugins and gstreamer plugins if BUILD_PSIMEDIA enabled
foreach(_dep_plugin IN LISTS _plugins_to_scan)
    set(_destination_prefix "${_lib_dest}/qt@QT_DEFAULT_MAJOR_VERSION@/plugins")
    file(RELATIVE_PATH _lib_relative "${_lib_dir}" "${_dep_plugin}")
    if(_dep_plugin IN_LIST _qca_plugins)
        get_filename_component(_qca_name "${_dep_plugin}" NAME)
        set(_plugin_relative "crypto/${_qca_name}")
    elseif(_lib_relative MATCHES "^(gstreamer-1[.]0|spa-[^/]+|pipewire-[^/]+|pulseaudio)/")
        file(RELATIVE_PATH _plugin_relative
            "${_lib_dir}"
            "${_dep_plugin}"
        )
        set(_destination_prefix "${_lib_dest}")
    elseif(_dep_plugin MATCHES "^/usr/lib/qca3\\.*")
        file(RELATIVE_PATH _plugin_relative
            "/usr/lib/qca3-qt@QT_DEFAULT_MAJOR_VERSION@"
            "${_dep_plugin}"
        )
    elseif(_dep_plugin MATCHES "^/usr/\\.*/|ossl\\.*|sasl2\\.*")
        file(RELATIVE_PATH _plugin_relative
            "${_lib_dir}"
            "${_dep_plugin}"
        )
        set(_destination_prefix "${_lib_dest}")
    else()
        file(RELATIVE_PATH _plugin_relative
            "${_plugin_dir}"
            "${_dep_plugin}"
        )
    endif()
    get_filename_component(_plugin_subdir "${_plugin_relative}" DIRECTORY)
    file(INSTALL DESTINATION "${_destination_prefix}/${_plugin_subdir}" TYPE FILE FILES "${_dep_plugin}")
endforeach()

# Translations are kept separate, under share/${PROJECT_NAME}.
set(_data_dest
    "${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_DATAROOTDIR@/@PROJECT_NAME@")

file(GLOB _qt_translations "${_qt_translations_dir}/qt*.qm")
if(_qt_translations)
    file(INSTALL DESTINATION "${_data_dest}/translations"
        TYPE FILE FILES ${_qt_translations})
endif()

]=])

    # Substitution of paths calculated during configuration.
    string(CONFIGURE "${_deploy_code}" _deploy_code @ONLY)
    install(CODE "${_deploy_code}")
endfunction()
