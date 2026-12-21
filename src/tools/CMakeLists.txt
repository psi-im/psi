unset(HEADERS)
unset(FORMS)
unset(SOURCES)
unset(UI_FORMS)
unset(EXTRA_LDFLAGS)

list(APPEND SOURCES
    # iconset
    iconset/iconset.cpp
    iconset/anim.cpp

    # advwidget
    advwidget/advwidget.cpp

    # optionstree
    optionstree/optionstree.cpp
    optionstree/optionstreemodel.cpp
    optionstree/optionstreereader.cpp
    optionstree/optionstreewriter.cpp
    optionstree/varianttree.cpp

    # psifile
    tunecontroller/filetunecontroller.cpp
    tunecontroller/pollingtunecontroller.cpp
    tunecontroller/tunecontrollermanager.cpp
    tunecontroller/plugins/psifile/psifileplugin.cpp

    emojimodel.cpp
)

list(APPEND HEADERS
    # iconset
    iconset/iconset.h

    # optionstree
    optionstree/optionstree.h
    optionstree/varianttree.h
    optionstree/optionstreemodel.h

    # advwidget
    advwidget/advwidget.h

    # tunecontroller
    tunecontroller/filetunecontroller.h
    tunecontroller/pollingtunecontroller.h
    tunecontroller/tunecontroller.h

    # psifile
    tunecontroller/tunecontrollermanager.h
    tunecontroller/plugins/psifile/psifileplugin.h

    # iconset
    iconset/anim.h

    # optionstree
    optionstree/optionstreereader.h
    optionstree/optionstreewriter.h

    # tunecontroller
    tunecontroller/tune.h
    tunecontroller/tunecontrollerinterface.h
    tunecontroller/tunecontrollerplugin.h

    emojimodel.h
)

if(USE_CRASH)
    list(APPEND HEADERS
        crash/crash.h
    )

    if(LINUX)
        list(APPEND SOURCES
            crash/crash_sigsegv.cpp
            crash/crash.cpp
        )
        list(APPEND HEADERS
            crash/crash_sigsegv.h
        )
    endif()
    if(WIN32)
        list(APPEND SOURCES
            crash/crash_dummy.cpp
        )
    endif()
endif()

include_directories(tunecontroller)

add_definitions(-DTC_PSIFILE)
include_directories(
    tunecontroller/plugins/psifile
)

if(APPLE)
    list(APPEND EXTRA_LDFLAGS "-framework CoreFoundation")
    include_directories(
        tunecontroller/plugins/itunes
        tunecontroller/plugins/mac_spotify
    )
    add_definitions(-DTC_ITUNES)
    list(APPEND SOURCES
        tunecontroller/macdnctunecontroller.cpp
        tunecontroller/plugins/itunes/itunesplugin.cpp
        tunecontroller/plugins/mac_spotify/mac_spotifyplugin.cpp
    )

    list(APPEND HEADERS
        tunecontroller/macdnctunecontroller.h
    )
elseif(WIN32)
    list(APPEND EXTRA_LDFLAGS user32)
    include_directories(
        tunecontroller/plugins/winamp
        tunecontroller/plugins/aimp
    )
    add_definitions(-DTC_WINAMP -DTC_AIMP)
    list(APPEND SOURCES
        tunecontroller/plugins/aimp/aimpplugin.cpp

        tunecontroller/aimptunecontroller.cpp
        tunecontroller/winamptunecontroller.cpp
        tunecontroller/plugins/winamp/winampplugin.cpp
    )

    list(APPEND HEADERS
        tunecontroller/aimptunecontroller.h
        tunecontroller/winamptunecontroller.h
        tunecontroller/plugins/winamp/winampplugin.h
    )
    # SMTC controller needs WinRT via WindowsSDK
    # or msys2/clang-winrt package
    if(MSVC OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        list(APPEND EXTRA_LDFLAGS windowsapp)
        add_definitions(-DTC_SMTC)
        include_directories(
            tunecontroller/plugins/smtc
        )
        list(APPEND SOURCES
            tunecontroller/plugins/smtc/smtcplugin.cpp
            tunecontroller/smtctunecontroller.cpp
        )
        list(APPEND HEADERS
            tunecontroller/smtctunecontroller.h
        )
    endif()
elseif(LINUX)
    if(USE_DBUS)
        include_directories(tunecontroller/plugins/mpris)
        add_definitions(-DTC_MPRIS)
        list(APPEND SOURCES
            tunecontroller/plugins/mpris/mprisplugin.cpp

            tunecontroller/mpristunecontroller.cpp
            tunecontroller/plugins/mpris/mprisplugin.cpp
        )

        list(APPEND HEADERS
            tunecontroller/mpristunecontroller.h
        )
    endif()
endif()

include(libpsi_tools.cmake)

add_library(tools STATIC ${SOURCES} ${HEADERS})
target_link_libraries(tools ${QT_LIBRARIES} ${iris_LIB} zip ${EXTRA_LDFLAGS})
target_include_directories(tools PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/crash
    ${CMAKE_CURRENT_SOURCE_DIR}/optionstree
    ${CMAKE_CURRENT_SOURCE_DIR}/advwidget
    ${CMAKE_CURRENT_SOURCE_DIR}/iconset
    ${CMAKE_CURRENT_SOURCE_DIR}/tunecontroller
)
if(LINUX AND USE_X11)
    target_compile_definitions(tools PRIVATE HAVE_X11)
    if(LIMIT_X11_USAGE)
        target_compile_definitions(tools PRIVATE LIMIT_X11_USAGE)
    endif()
    if(USE_XSS)
        target_compile_definitions(tools PRIVATE HAVE_XSS)
    endif()
endif()
