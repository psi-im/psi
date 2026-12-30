cmake_minimum_required(VERSION 3.10.0)
if(WIN32)
    include(windows-deploy)
    set(LIBS_TARGET prepare-bin-libs)
    set(DEPS_INSTALL_PREFIX ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
    if(PRODUCTION OR PSI_WINDOWS_RUNTIME_SDK)
        set(LIBS_TARGET install-deps)
        set(DEPS_INSTALL_PREFIX ${CMAKE_INSTALL_PREFIX})
    endif()
    if(PSI_WINDOWS_RUNTIME_SDK)
        psi_add_sdk_deployment("${DEPS_INSTALL_PREFIX}" "${LIBS_TARGET}")
        return()
    endif()
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(D "d")
    endif()
    set(IS_MSYS_CLANG64 FALSE)
    # Check if compiler is Clang
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Check if compiler path contains msys64/clang64 case insensetive
        if(CMAKE_CXX_COMPILER MATCHES "([Mm][Ss][Yy][Ss]64/[Cc][Ll][Aa][Nn][Gg]64)")
            message(STATUS "MSYS2 CLANG64 compiler found")
            set(IS_MSYS_CLANG64 TRUE)
        endif()
    endif()
    # find_psi_lib function
    function(find_psi_lib LIBLIST PATHES OUTPUT_PATH)
        set(_LIBS ${LIBLIST})
        set(_PATHES ${PATHES})
        set(_OUTPUT_PATH ${OUTPUT_PATH})
        set(FULL_LIBNAMES "")
        # Generate list with libnames templates
        foreach(_path ${_PATHES})
            foreach(_libname ${_LIBS})
                set(_tmpname "${_path}/${_libname}")
                string(REGEX REPLACE "/+" "/" _tmpname_fixed "${_tmpname}")
                list(APPEND FULL_LIBNAMES ${_tmpname_fixed})
            endforeach()
        endforeach()
        list(SORT FULL_LIBNAMES)
        list(REMOVE_DUPLICATES FULL_LIBNAMES)
        # Get real libraries names for each template
        foreach(_liba ${FULL_LIBNAMES})
            set(_library _library-NOTFOUND)
            # Get list of libraries
            file(GLOB _library
                LIST_DIRECTORIES false
                ${_liba}
            )
            # Add each existing library to copy target
            foreach(_fname ${_library})
                if(EXISTS "${_fname}")
                    message("library found: ${_fname}")
                    copy("${_fname}" "${_OUTPUT_PATH}" "${LIBS_TARGET}")
                endif()
            endforeach()
        endforeach()
        unset(_LIBS)
        unset(_PATHES)
        unset(_OUTPUT_PATH)
        unset(FULL_LIBNAMES)
    endfunction()
    set(SDK_PREFIX "")
    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} COMPONENTS Core)
    # Prefer the target runtime. In a cross build moc may be a host tool.
    set(qt_core Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
    if(TARGET ${qt_core})
        foreach(property IMPORTED_LOCATION_RELEASE IMPORTED_LOCATION IMPORTED_LOCATION_DEBUG)
            get_target_property(location ${qt_core} ${property})
            if(location AND location MATCHES "[.][dD][lL][lL]$")
                get_filename_component(QT_BIN_DIR "${location}" DIRECTORY)
                break()
            endif()
        endforeach()
    endif()
    if(NOT QT_BIN_DIR AND TARGET Qt${QT_DEFAULT_MAJOR_VERSION}::moc)
        get_target_property(qt_moc Qt${QT_DEFAULT_MAJOR_VERSION}::moc IMPORTED_LOCATION)
        if(qt_moc)
            get_filename_component(QT_BIN_DIR "${qt_moc}" DIRECTORY)
        endif()
    endif()
    if(NOT QT_BIN_DIR AND QT_MOC_EXECUTABLE)
        get_filename_component(QT_BIN_DIR "${QT_MOC_EXECUTABLE}" DIRECTORY)
    endif()
    if(NOT QT_BIN_DIR AND QT6_INSTALL_PREFIX)
        set(QT_BIN_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}")
    endif()
    if(NOT IS_DIRECTORY "${QT_BIN_DIR}")
        message(FATAL_ERROR "Cannot locate the Qt runtime bin directory")
    endif()
    get_filename_component(QT_DIR "${QT_BIN_DIR}" DIRECTORY)
    message(STATUS "Qt${QT_DEFAULT_MAJOR_VERSION} directory found at ${QT_DIR}")
    set(QT_PLUGINS_DIR ${QT_DIR}/plugins)
    set(QT_TRANSLATIONS_DIR ${QT_DIR}/translations)
    #Output pathes
    set(QT_PLUGINS_OUTPUT "${DEPS_INSTALL_PREFIX}/qtplugins")
    set(QT_LIBS_OUTPUT "${DEPS_INSTALL_PREFIX}/")
    if(BUILD_PSIMEDIA)
        set(PSIMEDIA_LIBS_OUTPUT "${DEPS_INSTALL_PREFIX}/")
    endif()
    set(PSI_LIBS_OUTPUT "${DEPS_INSTALL_PREFIX}/")
    set(PSIMEDIA_FOUND OFF)
    #Set paths
    list(APPEND PATHES "${QT_BIN_DIR}")
    if(USE_MXE OR IS_MSYS_CLANG64)
        foreach(prefix IN LISTS CMAKE_PREFIX_PATH)
            list(APPEND PATHES "${prefix}/bin" "${prefix}/lib" "${prefix}/lib/ossl-modules")
        endforeach()
    endif()
    if(NOT IRIS_BUNDLED_QCA)
        if(NOT "${PSI_WINDOWS_PROFILE}" MATCHES "^(|modern|legacy-win7|msvc)$")
            message(FATAL_ERROR "Unknown Windows deployment profile: ${PSI_WINDOWS_PROFILE}")
        endif()
        set(qca_profile "${PSI_WINDOWS_PROFILE}")
        if(USE_MXE AND CMAKE_SIZEOF_VOID_P EQUAL 4 AND qca_profile STREQUAL "")
            set(qca_profile legacy-win7)
            message(STATUS "QCA: defaulting to legacy-win7 for 32-bit MXE")
        endif()
        set(qca_name qca)
        set(qca_target Qca::Qca)
        if(TARGET Qca3::Qca)
            set(qca_name qca3)
            set(qca_target Qca3::Qca)
        endif()

        # A config package found via Qca3-qtN_DIR (or the environment)
        # need not be on CMAKE_PREFIX_PATH. Prefer the linked installation.
        set(qca_prefixes)
        set(qca_dll "")
        if(TARGET ${qca_target})
            string(TOUPPER "${CMAKE_BUILD_TYPE}" qca_config)
            get_target_property(qca_configs ${qca_target} IMPORTED_CONFIGURATIONS)
            set(qca_properties IMPORTED_LOCATION_${qca_config} IMPORTED_LOCATION
                IMPORTED_LOCATION_RELEASE IMPORTED_LOCATION_NOCONFIG)
            if(qca_configs)
                foreach(cfg IN LISTS qca_configs)
                    list(APPEND qca_properties IMPORTED_LOCATION_${cfg})
                endforeach()
            endif()
            list(REMOVE_DUPLICATES qca_properties)
            foreach(property IN LISTS qca_properties)
                get_target_property(qca_location ${qca_target} ${property})
                if(qca_location AND IS_ABSOLUTE "${qca_location}")
                    if(qca_location MATCHES "[.][dD][lL][lL]$")
                        set(qca_dll "${qca_location}")
                    endif()
                    get_filename_component(qca_bin "${qca_location}" DIRECTORY)
                    get_filename_component(qca_prefix "${qca_bin}" DIRECTORY)
                    list(APPEND qca_prefixes "${qca_prefix}")
                    break()
                endif()
            endforeach()
        endif()
        list(APPEND qca_prefixes ${Qca_DIR} ${QCA_DIR} ${QCA_ROOT} ${SDK_PATH} ${CMAKE_PREFIX_PATH} "${QT_DIR}")
        list(REMOVE_DUPLICATES qca_prefixes)
        set(qca_paths)
        set(qca_lib "${qca_name}-qt${QT_DEFAULT_MAJOR_VERSION}")
        string(REPLACE "qca" "Qca" qca_legacy_dir "${qca_lib}")
        foreach(prefix IN LISTS qca_prefixes)
            if(prefix)
                list(APPEND PATHES "${prefix}/bin")
                list(APPEND qca_paths "${prefix}/bin" "${prefix}/lib/${qca_lib}/crypto"
                    "${prefix}/lib/${qca_legacy_dir}/crypto" "${prefix}/plugins/${qca_lib}/crypto"
                    "${prefix}/plugins/crypto")
            endif()
        endforeach()
        if(USE_MXE OR IS_MSYS_CLANG64)
            foreach(prefix IN LISTS CMAKE_PREFIX_PATH)
                list(APPEND qca_paths "${prefix}/lib")
            endforeach()
        endif()
        list(REMOVE_DUPLICATES qca_paths)
    endif()
    if(EXISTS "${SDK_PATH}")
        list(APPEND PATHES
            "${HUNSPELL_ROOT}bin"
            "${LIBGCRYPT_ROOT}bin"
            "${LIBGPGERROR_ROOT}bin"
            "${LIBOTR_ROOT}bin"
            "${LIBTIDY_ROOT}bin"
            "${QJSON_ROOT}bin"
            "${ZLIB_ROOT}bin"
            "${SDK_PATH}openssl/bin"
            )
        if(MSVC)
            list(APPEND PATHES "${SDK_PATH}/bin")
        endif()
        if(SEPARATE_QJDNS)
            list(APPEND PATHES
                "${QJDNS_DIR}bin"
                )
        endif()
    endif()
    find_program(WINDEPLOYQTBIN NAMES windeployqt-qt${QT_DEFAULT_MAJOR_VERSION} windeployqt HINTS "${QT_BIN_DIR}")
    if(NOT USE_MXE AND WINDEPLOYQTBIN)
        psi_add_windeploy("${WINDEPLOYQTBIN}" "${DEPS_INSTALL_PREFIX}" "${LIBS_TARGET}")
    else()
        set( ICU_LIBS
            icudt*.dll
            icuin*.dll
            icuuc*.dll
        )
        find_psi_lib("${ICU_LIBS}" "${PATHES}" "${QT_LIBS_OUTPUT}/")
        unset(ICU_LIBS)
        # Qt5 / Qt6 libraries
        set(QT_LIBAS
            Qt${QT_DEFAULT_MAJOR_VERSION}Concurrent${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Core${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Gui${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Multimedia${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}MultimediaWidgets${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Network${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}OpenGL${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Positioning${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}PrintSupport${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Qml${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}QmlModels${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Quick${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Script${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Sensors${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Sql${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Svg${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Svg${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Widgets${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}Xml${D}.dll
            Qt${QT_DEFAULT_MAJOR_VERSION}XmlPatterns${D}.dll
            )
        if(${QT_DEFAULT_MAJOR_VERSION} LESS 6)
            list(APPEND QT_LIBAS Qt5WinExtras${D}.dll)
        endif()
        find_psi_lib("${QT_LIBAS}" "${QT_BIN_DIR}" "${QT_LIBS_OUTPUT}/")
        #AUDIO PLUGINS
        find_psi_lib(qtaudio_windows${D}.dll "${QT_PLUGINS_DIR}/audio" "${QT_PLUGINS_OUTPUT}/audio/")
        set(PLATFORMS_PLUGS
            qdirect2d${D}.dll
            qminimal${D}.dll
            qoffscreen${D}.dll
            qwindows${D}.dll
            )
        find_psi_lib("${PLATFORMS_PLUGS}" "${QT_PLUGINS_DIR}/platforms" "${QT_PLUGINS_OUTPUT}/platforms/")
        #PLATFORMS PLUGINS
        set(PLATFORMTHEMES_PLUGS
            qxdgdesktopportal${D}.dll
            )
        find_psi_lib("${PLATFORMTHEMES_PLUGS}" "${QT_PLUGINS_DIR}/platformthemes" "${QT_PLUGINS_OUTPUT}/platformthemes/")
        #PLATFORMTHEMES PLUGINS
        set(STYLES_PLUGS
            qwindowsvistastyle${D}.dll
            )
        find_psi_lib("${STYLES_PLUGS}" "${QT_PLUGINS_DIR}/styles" "${QT_PLUGINS_OUTPUT}/styles/")
        #STYLES PLUGINS
        set(BEARER_PLUGS
            qgenericbearer${D}.dll
            qnativewifibearer${D}.dll
            )
        find_psi_lib("${BEARER_PLUGS}" "${QT_PLUGINS_DIR}/bearer" "${QT_PLUGINS_OUTPUT}/bearer/")
        #BEARER PLUGINS
        set(GENERIC_PLUGS
            qtuiotouchplugin${D}.dll
            )
        find_psi_lib("${GENERIC_PLUGS}" "${QT_PLUGINS_DIR}/generic" "${QT_PLUGINS_OUTPUT}/generic/")
        #GENERIC PLUGINS
        set(ICONENGINES_PLUGS
            qsvgicon${D}.dll
            )
        find_psi_lib("${ICONENGINES_PLUGS}" "${QT_PLUGINS_DIR}/iconengines" "${QT_PLUGINS_OUTPUT}/iconengines/")
        #ICONENGINES PLUGINS
        set(IMAGEFORMATS_PLUGS
            qdds${D}.dll
            qgif${D}.dll
            qicns${D}.dll
            qico${D}.dll
            qjp2${D}.dll
            qjpeg${D}.dll
            qmng${D}.dll
            qsvg${D}.dll
            qtga${D}.dll
            qtiff${D}.dll
            qwbmp${D}.dll
            qwebp${D}.dll
            )
        find_psi_lib("${IMAGEFORMATS_PLUGS}" "${QT_PLUGINS_DIR}/imageformats" "${QT_PLUGINS_OUTPUT}/imageformats/")
        #IMAGEFORMATS PLUGINS
        set(MEDIASERVICE_PLUGS
            dsengine${D}.dll
            qtmedia_audioengine${D}.dll
            wmfengine${D}.dll
            )
        find_psi_lib("${MEDIASERVICE_PLUGS}" "${QT_PLUGINS_DIR}/mediaservice" "${QT_PLUGINS_OUTPUT}/mediaservice/")
        #MEDIASERVICE PLUGINS
        set(MULTIMEDIA_PLUGS
            ffmpegmediaplugin${D}.dll
            windowsmediaplugin${D}.dll
            )
        find_psi_lib("${MULTIMEDIA_PLUGS}" "${QT_PLUGINS_DIR}/multimedia" "${QT_PLUGINS_OUTPUT}/multimedia/")
        #MULTIMEDIA PLUGINS
        set(NETWORKINFORMATION_PLUGS
            qnetworklistmanager${D}.dll
            )
        find_psi_lib("${NETWORKINFORMATION_PLUGS}" "${QT_PLUGINS_DIR}/networkinformation" "${QT_PLUGINS_OUTPUT}/networkinformation/")
        #NETWORKINFORMATION PLUGINS
        set(POSITION_PLUGS
            qtposition_nmea${D}.dll
            qtposition_positionpoll${D}.dll
            qtposition_winrt${D}.dll
            )
        find_psi_lib("${POSITION_PLUGS}" "${QT_PLUGINS_DIR}/position" "${QT_PLUGINS_OUTPUT}/position/")
        #POSITION PLUGINS
        set(PLAYLISTFORMATS_PLUGS
            qtmultimedia_m3u${D}.dll
            )
        find_psi_lib("${PLAYLISTFORMATS_PLUGS}" "${QT_PLUGINS_DIR}/playlistformats" "${QT_PLUGINS_OUTPUT}/playlistformats/")
        #PLAYLISTFORMATS PLUGINS
        set(PRINTSUPPORT_PLUGS
            windowsprintersupport${D}.dll
            )
        find_psi_lib("${PRINTSUPPORT_PLUGS}" "${QT_PLUGINS_DIR}/printsupport" "${QT_PLUGINS_OUTPUT}/printsupport/")
        #PRINTSUPPORT PLUGINS
        set(SQLDRIVERS_PLUGS
            qsqlite${D}.dll
            qsqlmimer${D}.dll
            qsqlmysql${D}.dll
            qsqlodbc${D}.dll
            qsqlpsql${D}.dll
            qsqltds${D}.dll
            )
        find_psi_lib("${SQLDRIVERS_PLUGS}" "${QT_PLUGINS_DIR}/sqldrivers" "${QT_PLUGINS_OUTPUT}/sqldrivers/")
        #SQLDRIVERS PLUGINS
        set(TLS_PLUGS
            qcertonlybackend${D}.dll
            qopensslbackend${D}.dll
            qschannelbackend${D}.dll
            )
        find_psi_lib("${TLS_PLUGS}" "${QT_PLUGINS_DIR}/tls" "${QT_PLUGINS_OUTPUT}/tls/")
        #TLS PLUGINS
        if(KEYCHAIN_LIBS AND NOT BUNDLED_KEYCHAIN)
            set(KEYCHAIN_LIBS
                *qt${QT_DEFAULT_MAJOR_VERSION}keychain${D}.dll
                )
            find_psi_lib("${KEYCHAIN_LIBS}" "${PATHES}" "${QT_LIBS_OUTPUT}/")
        endif()
    endif()
    # psimedia deps
    if(BUILD_PSIMEDIA)
        set(PSIMEDIA_DEPS
            ${CMAKE_SHARED_LIBRARY_PREFIX}ffi-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}fontconfig*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gio-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}glib-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gmodule-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gmp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gnutls-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gobject-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstapp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstaudio-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstbadaudio-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstbadbase-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstbase-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstcodecparsers-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstcodecs-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstd3d11-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstd3dshader-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstdxva-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstnet-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstpbutils-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstreamer-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstriff-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstrtp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstrtsp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstsctp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstsdp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gsttag-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideo-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwebrtc-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwebrtcnice-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwinrt-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gthread-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gthread-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}harfbuzz.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}hogweed-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}idn2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}intl-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}jpeg-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}jpeg8.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}nettle-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}nice-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}ogg-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}opus-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}orc-[0-9]*-[0-9].dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}p11-kit-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}pcre2-[0-9]*-[0-9].dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}png16-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}png16.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}srtp2*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}srtp2*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}tasn1-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}unistring-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}vorbis-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}vorbisenc-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}vpx-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}webrtc-audio-processing*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}winpthread-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}x264-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}xml2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}xml2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}z-*.dll
        )
        set(GSTREAMER_PLUGINS
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstapp.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstaudioconvert.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstaudiomixer.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstaudioresample.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstcoreelements.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstd3d11.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstdirectsound.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstdirectsoundsrc.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstjpeg.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstlevel.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstmediafoundation.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstmulaw.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstogg.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstopus.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstopusparse.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstplayback.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstrtp.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstrtpmanager.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gsttypefindfunctions.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideoconvert.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideoconvertscale.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideoparsersbad.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideorate.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvideoscale.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvolume.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvorbis.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstvpx.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwasapi*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwebrtc.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwebrtcdsp.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwinks.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}gstwinscreencap.dll
        )
        set(GST_PLUGINS_PATH_PREFIX "lib")
        if(MSVC)
            set(PSIMEDIA_DEPS_DIR "${GST_SDK}/bin")
            set(GSTREAMER_PLUGINS_DIR "${GST_SDK}/${GST_PLUGINS_PATH_PREFIX}/gstreamer-1.0")
        endif()

        if(USE_MXE OR IS_MSYS_CLANG64)
            if(USE_MXE)
                set(GST_PLUGINS_PATH_PREFIX "bin")
            endif()
            set(PSIMEDIA_DEPS_DIR "${CMAKE_PREFIX_PATH}/bin")
            set(GSTREAMER_PLUGINS_DIR "${CMAKE_PREFIX_PATH}/${GST_PLUGINS_PATH_PREFIX}/gstreamer-1.0")
        endif()
        set(GST_PLUGINS_OUTPUT "${PSIMEDIA_LIBS_OUTPUT}/gstreamer-1.0/")
        find_psi_lib("${PSIMEDIA_DEPS}" "${PSIMEDIA_DEPS_DIR}" "${PSIMEDIA_LIBS_OUTPUT}/")
        # streamer plugins
        find_psi_lib("${GSTREAMER_PLUGINS}" "${GSTREAMER_PLUGINS_DIR}/" "${GST_PLUGINS_OUTPUT}")
    endif()
    list(APPEND HUNSPELL_LIBS
        ${CMAKE_SHARED_LIBRARY_PREFIX}hunspell*.dll
    )
    find_psi_lib("${HUNSPELL_LIBS}" "${PATHES}" "${PSI_LIBS_OUTPUT}")
    unset(HUNSPELL_LIBS)
    # other libs and executables
    set(LIBRARIES_LIST
        gpg.exe
        *crypto-*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}eay32.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}gcc_s_*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}omemo-c*.dll
        *ssl-*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}stdc++-*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}winpthread-*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}xslt-*.dll
        *zlib*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}zstd.dll
        legacy.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}protobuf-c${D}*.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}ssleay32.dll
        ${CMAKE_SHARED_LIBRARY_PREFIX}z${D}.dll
        )
    if(USE_MXE OR IS_MSYS_CLANG64)
        list(APPEND LIBRARIES_LIST
            ${CMAKE_SHARED_LIBRARY_PREFIX}brotlicommon.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}brotlidec.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}brotlienc.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}bz2*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}dl.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}ffi-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}freetype-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}glib-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}harfbuzz-[0-9].dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}harfbuzz-icu-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}iconv-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}intl-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}jasper*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}jpeg-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}lcms2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}lzma-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}lzo2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}minizip.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}mng-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}pcre16-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}pcre2-[0-9]*-[0-9].dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}png16-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}sharpyuv-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}sqlite3-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}ssp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}tiff-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}webp-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}webpdecoder-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}webpdemux-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}webpmux-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}xml2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}xslt-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}zstd.dll
            )
    endif()
    if(IS_MSYS_CLANG64)
        list(APPEND LIBRARIES_LIST
            ${CMAKE_SHARED_LIBRARY_PREFIX}icudt*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}icuin*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}icuuc*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}b2-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}c++.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}deflate.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}double-conversion.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}graphite2.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}jbig-*.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}Lerc.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}md4c.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}qt${QT_DEFAULT_MAJOR_VERSION}keychain${D}.dll
        )
    endif()
    if(SEPARATE_QJDNS)
        list(APPEND LIBRARIES_LIST
            ${CMAKE_SHARED_LIBRARY_PREFIX}jdns.dll
            ${CMAKE_SHARED_LIBRARY_PREFIX}qjdns.dll
            )
    endif()
    find_psi_lib("${LIBRARIES_LIST}" "${PATHES}" "${PSI_LIBS_OUTPUT}")
    if(NOT IRIS_BUNDLED_QCA)
        # Do not let another prefix overwrite the selected QCA runtime.
        if(NOT qca_dll)
            foreach(dir IN LISTS qca_paths)
                set(candidate "${dir}/${CMAKE_SHARED_LIBRARY_PREFIX}${qca_lib}${D}.dll")
                if(EXISTS "${candidate}")
                    set(qca_dll "${candidate}")
                    break()
                endif()
            endforeach()
        endif()
        if(qca_dll)
            message(STATUS "QCA runtime: ${qca_dll}")
            copy("${qca_dll}" "${PSI_LIBS_OUTPUT}/" "${LIBS_TARGET}")
        endif()
    endif()
    if (NOT IRIS_BUNDLED_USRSCTP)
        set(USRSCTP_LIB *usrsctp${D}*.dll)
        find_psi_lib("${USRSCTP_LIB}" "${PATHES}" "${PSI_LIBS_OUTPUT}/")
    endif()
    unset(LIBRARIES_LIST)
    copy("${PROJECT_SOURCE_DIR}/win32/qt.conf" "${DEPS_INSTALL_PREFIX}/" "${LIBS_TARGET}")
    if(NOT IRIS_BUNDLED_QCA)
        add_custom_command(TARGET ${LIBS_TARGET} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" "-DROOT=${DEPS_INSTALL_PREFIX}" "-DSEARCH_DIRS=${qca_paths}"
                "-DPROFILE=${qca_profile}" "-DDEBUG_SUFFIX=${D}"
                -P "${CMAKE_CURRENT_LIST_DIR}/windows-runtime.cmake"
            VERBATIM)
    endif()
endif()
