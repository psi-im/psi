cmake_minimum_required(VERSION 3.12)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "")
endif()

if("${QT_DEFAULT_MAJOR_VERSION}" STREQUAL "")
    set(QT_DEFAULT_MAJOR_VERSION 6)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules" )

include(policyRules NO_POLICY_SCOPE)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
if(POLICY CMP0082)
    cmake_policy(SET CMP0082 NEW)
endif()

# Psi or Psi+ detection
option(PSI_PLUS "Build Psi+ client instead of Psi" OFF)
if(PSI_PLUS)
    add_definitions(-DPSI_PLUS)
    project(psi-plus)
    message(STATUS "===Building Psi+===")
else()
    project(psi)
    message(STATUS "===Building Psi===")
endif()

include(CTest)
include(psi-cmake-functions)

# Define LINUX on Linux like and BSD as WIN32 on Windows and APPLE on macOS
if(UNIX AND (NOT (APPLE OR HAIKU) AND NOT CYGWIN))
    set(LINUX ON)
endif()

# Check for submodules
set(SBM_LIST
    ${PROJECT_SOURCE_DIR}/3rdparty/http-parser/http_parser.h
    ${PROJECT_SOURCE_DIR}/3rdparty/qhttp/qhttp.pro
    ${PROJECT_SOURCE_DIR}/3rdparty/qite/qite.pro
)
foreach(submodule ${SBM_LIST})
    if(NOT EXISTS "${submodule}")
        message(FATAL_ERROR "Psi ${submodule} submodule not found.\nPlease run:\n====\ncd ${PROJECT_SOURCE_DIR}\ngit submodule update --init --recursive\n====\nbefore run cmake again")
    endif()
endforeach()

# Detect MXE cross-compilation
check_MXE(DEFAULT_USE_MXE)

# QCA is shared with dynamically loaded plugins (OTR), which cannot use a
# copy bundled into Psi. Bundle it only on request (BUNDLED_IRIS_ALL) and on
# platforms whose packaging still embeds QCA (macOS, MXE).
set( DEFAULT_BUNDLED_QCA OFF )
if (APPLE OR DEFAULT_USE_MXE OR BUNDLED_IRIS_ALL)
    set( DEFAULT_BUNDLED_QCA ON )
endif()

set( DEFAULT_BUNDLED_USRSCTP OFF )
if (APPLE OR ((MSVC OR DEFAULT_USE_MXE) OR BUNDLED_IRIS_ALL))
    set( DEFAULT_BUNDLED_USRSCTP ON )
endif()

set( DEFAULT_BUNDLED_OMEMO_C OFF )
if (APPLE OR ((MSVC OR DEFAULT_USE_MXE) OR BUNDLED_IRIS_ALL))
    set( DEFAULT_BUNDLED_OMEMO_C ON )
endif()

# Common options
option( PRODUCTION "Build production version" OFF )
option( BUILD_PSIMEDIA "Build the PsiMedia provider plugin" OFF )
option( ENABLE_PLUGINS "Legacy switch: build all official plugins when BUILD_PLUGINS is AUTO" OFF )
set(BUILD_PLUGINS "AUTO" CACHE STRING "Official plugins: AUTO (legacy switch), NONE, ALL, or a semicolon-separated list")
option( PSI_FETCH_MISSING_SOURCES "Fetch requested Plugins/PsiMedia sources if absent" ON )
option( ENABLE_AVCALL "Enable native secure audio/video calls" ON )
option( ENABLE_AVATAR_CACHE_BENCHMARK "Compile opt-in real AvatarCache microbenchmark" OFF )
if(ENABLE_AVATAR_CACHE_BENCHMARK)
    add_definitions(-DPSI_AVATAR_CACHE_BENCHMARK)
endif()
option( USE_HUNSPELL "Build psi with hunspell spellcheck" ON )
option( USE_ENCHANT "Build psi with enchant spellcheck" OFF )
option( USE_ASPELL "Build psi with aspell spellcheck" OFF )
option( USE_CCACHE "Use ccache utility if found" ON )
option( USE_CRASH "Enable builtin sigsegv handling" OFF )
option( USE_KEYCHAIN "Enable QtKeychain support" ON )
option( USE_QT6 "Enable Qt6 support" ON )
option( ONLY_BINARY "Build and install only binary file" OFF )
option( ONLY_PLUGINS "Build psi plugins only" OFF )
option( INSTALL_EXTRA_FILES "Install extra runtime data: sounds, iconsets, certificates, client_icons.txt, skins, translations and documentation" ON )
option( INSTALL_PLUGINS_SDK "Install sdk files to build plugins outside of project" OFF )
option( PLUGINS_NO_DEBUG "Add -DPLUGINS_NO_DEBUG definition" OFF )
# Developers options
option( DEV_MODE "Enable prepare-bin-libs target for MS Windows only. Set PSI_DATADIR and PSI_LIBDIR to CMAKE_RUNTIME_OUTPUT_DIRECTORY to debug plugins for Linux only" OFF )
option( PSI_ENABLE_SERVERLESS_UI_TEST "Test the real serverless settings/roster on isolated Linux loopback profiles" OFF )
option( PSI_RC_MUC_RUNTIME_TEST "Enable integration-only MUC recovery and memory diagnostics" OFF )
if(PSI_RC_MUC_RUNTIME_TEST)
    # Directory compile definitions reach both the C++ compiler and Qt moc.
    add_definitions(-DPSI_RC_MUC_RUNTIME_TEST)
endif()
# Iris options
option( BUNDLED_IRIS "Build iris library bundled" ON )
option( BUNDLED_IRIS_ALL "Build bundled iris library with bundled QCA and bundled USRSCTP" OFF )
# note Blake2b is needed only with Qt5. Qt6 has its own implementation
option( IRIS_BUNDLED_QCA "Adds: DTLS, Blake2b (needed with Qt5) and other useful for XMPP crypto-stuff" ${DEFAULT_BUNDLED_QCA} )
option( IRIS_BUNDLED_USRSCTP "Compile compatible usrsctp lib when system one is not available or uncompatible (required for p2p file transfer)" ${DEFAULT_BUNDLED_USRSCTP} )
option( IRIS_ENABLE_JDNS "Build JDNS into bundled iris to find XMPP servers through SOCKS5 and HTTP proxies" ON )
option( ENABLE_OMEMO "Enable built-in OMEMO support through Iris" ON )
set(IRIS_ENABLE_OMEMO ${ENABLE_OMEMO} CACHE BOOL "Enable Iris OMEMO support" FORCE)
option(IRIS_BUNDLED_OMEMO_C "Build libomemo-c and protobuf-c when OMEMO is enabled"  ${DEFAULT_BUNDLED_OMEMO_C})
option( BUNDLED_KEYCHAIN "Build QtKeychain library bundled" OFF )
option( USE_TASKBARNOTIFIER "Use taskbar notifications for incoming events" ON )
option( USE_CPACK "Enable CPACK package generation" OFF )

if (UNIX AND "${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
    option( ENABLE_ASAN "Enable compilation with address sanitizer" OFF )
endif()

# Cross-compilation and native builds for MS Windows
option( ENABLE_PORTABLE "Create portable version of Psi+ for MS Windows" OFF )
option( USE_MXE "Use MXE (cross-compilation build environment for MS Windows)" ${DEFAULT_USE_MXE} )

# Other systems
if(LINUX)
    option( USE_DBUS "Enable DBUS support" ON )
    option( USE_X11 "Enable X11 features support" ON )
    option( USE_XSS "Enable Xscreensaver support" ON )
    option( LIMIT_X11_USAGE "Disable usage of X11 features which may crash program" OFF )
elseif(APPLE)
    option( USE_SPARKLE "Use Sparkle for APPLE builds" OFF )
    option( USE_GROWL "Use growl for macOS builds" OFF )
    option( USE_MAC_DOC "Use macOS dock" OFF )
endif()

if( USE_HUNSPELL AND (USE_ENCHANT AND USE_ASPELL) )
    message(FATAL_ERROR "Flags USE_HUNSPELL, USE_ASPELL and USE_ENCHANT cannot be enabled at the same time.\nPlease enable only one of them")
elseif( USE_HUNSPELL AND USE_ASPELL )
    message(FATAL_ERROR "Both flags USE_HUNSPELL and USE_ASPELL cannot be enabled at the same time.\nPlease enable only one of them")
elseif( USE_ASPELL AND USE_ENCHANT )
    message(FATAL_ERROR "Both flags USE_ASPELL and USE_ENCHANT cannot be enabled at the same time.\nPlease enable only one of them")
elseif( USE_HUNSPELL AND USE_ENCHANT )
    message(FATAL_ERROR "Both flags USE_HUNSPELL and USE_ENCHANT cannot be enabled at the same time.\nPlease enable only one of them")
endif()

if( ONLY_BINARY AND INSTALL_EXTRA_FILES )
    message(FATAL_ERROR "Both flags ONLY_BINARY and INSTALL_EXTRA_FILES cannot be enabled at the same time.\nPlease enable only one of them")
endif()

set( GLOBAL_DEPENDS_DEBUG_MODE ON )

if(USE_QT6)
    set(QT_DEFAULT_MAJOR_VERSION 6)
else()
    set(QT_DEFAULT_MAJOR_VERSION 5)
endif()

message(STATUS "System name - ${CMAKE_SYSTEM_NAME}")

if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug" OR ("${CMAKE_BUILD_TYPE}" STREQUAL "RelWithDebInfo"))
    set(ISDEBUG ON CACHE INTERNAL "Debug on RelWithDebInfo build type enabled")
    option(PLUGIN_INSTALL_PATH_DEBUG "Add -DPLUGIN_INSTALL_PATH_DEBUG definition" OFF)
    option(CHATVIEW_CORRECTION_DEBUG "Add -DCORRECTION_DEBUG definition" OFF)
    if(PLUGIN_INSTALL_PATH_DEBUG)
        add_definitions(-DPLUGIN_INSTALL_PATH_DEBUG)
    endif()
    if(WIN32)
        option( NO_DEBUG_OPTIMIZATION "Disable optimization for debug builds" OFF )
    endif()
endif()

if(PLUGINS_NO_DEBUG)
    add_definitions(-DPLUGINS_NO_DEBUG)
endif()

# The plugin loader/API is part of Psi regardless of which optional plugins
# are built here. Keep ENABLE_PLUGINS as a compatibility switch for old builds.
set(_psi_plugin_selection "${BUILD_PLUGINS}")
if(_psi_plugin_selection STREQUAL "AUTO")
    if(ENABLE_PLUGINS OR ONLY_PLUGINS)
        set(_psi_plugin_selection ALL)
    else()
        set(_psi_plugin_selection NONE)
    endif()
endif()
if(_psi_plugin_selection STREQUAL "")
    set(_psi_plugin_selection NONE)
endif()
set(ENABLE_PLUGINS OFF)
if(NOT _psi_plugin_selection STREQUAL "NONE" OR BUILD_PSIMEDIA)
    set(ENABLE_PLUGINS ON)
endif()
if(ONLY_PLUGINS AND NOT ENABLE_PLUGINS)
    message(FATAL_ERROR "ONLY_PLUGINS requires BUILD_PLUGINS or BUILD_PSIMEDIA")
endif()

if(BUILD_PSIMEDIA)
    # Enable both languages in the common parent of the media targets.
    # Otherwise CMake treats existing Objective-C (.m) sources as Objective-C++.
    if(APPLE)
        enable_language(OBJC OBJCXX)
    endif()
    if(PSI_PLUS)
        option(USE_PSI "Build the Psi media plugin rather than Psi+" OFF)
    else()
        option(USE_PSI "Build the Psi media plugin rather than Psi+" ON)
    endif()
    option(BUILD_DEMO "Build PsiMedia demo" OFF)
endif()

# For GNU/Linux and *BSD systems:
if(UNIX AND (NOT (APPLE OR HAIKU) AND NOT CYGWIN))
    if(USE_X11)
        message(STATUS "X11 features support - ENABLED")
        if(LIMIT_X11_USAGE)
            message(STATUS "Unsafe X11 features support - DISABLED")
            set(USE_XSS OFF)
            message(STATUS "Xscreensaver support - DISABLED")
        endif()
        if(USE_XSS)
            message(STATUS "Xscreensaver support - ENABLED")
        endif()
    endif()
    if(USE_DBUS)
        message(STATUS "DBus support - ENABLED")
    endif()
endif()

# Detect *BSD systems
STRING (REGEX MATCH "BSD" PROJECT_OS_BSD ${CMAKE_SYSTEM_NAME})
if(PROJECT_OS_BSD)
    message(STATUS "BSD-like system detected")
    add_definitions(-DIOAPI_NO_64)
endif()

# Detect NetBSD and handle library path accordingly
STRING (REGEX MATCH "NetBSD" PROJECT_OS_NETBSD ${CMAKE_SYSTEM_NAME})
if(PROJECT_OS_NETBSD)
    message(STATUS "NetBSD detected")
    set(CMAKE_C_FLAGS "-Wl,-rpath,/usr/X11R7/lib -Wl,-rpath,/usr/pkg/lib -Wl,-rpath,/usr/pkg/qt${QT_DEFAULT_MAJOR_VERSION}/lib")
    set(CMAKE_CXX_FLAGS "-Wl,-rpath,/usr/X11R7/lib -Wl,-rpath,/usr/pkg/lib -Wl,-rpath,/usr/pkg/qt${QT_DEFAULT_MAJOR_VERSION}/lib")
endif()

# Qt dependencies make building very slow
# Track only .h and .hpp files
include_regular_expression("^.*\\.h$|^.*\\.hpp$")

# Put executable in build root dir
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/psi" )

# Set CXX and C Flags
if(APPLE)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-overloaded-virtual")
elseif(WIN32)
    include(win32_definitions)
endif()

if(ENABLE_ASAN)
    set (CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -fno-omit-frame-pointer -fsanitize=address")
    set (CMAKE_LINKER_FLAGS_DEBUG "${CMAKE_LINKER_FLAGS_DEBUG} -fno-omit-frame-pointer -fsanitize=address")
endif()

if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
    message(STATUS "CXX debug flags: ${CMAKE_CXX_FLAGS_DEBUG}")
    message(STATUS "C debug flags: ${CMAKE_C_FLAGS_DEBUG}")
elseif("${CMAKE_BUILD_TYPE}" STREQUAL "RelWithDebInfo")
    message(STATUS "CXX debug flags: ${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
    message(STATUS "C debug flags: ${CMAKE_C_FLAGS_RELWITHDEBINFO}")
else()
    message(STATUS "CXX flags: ${CMAKE_CXX_FLAGS}")
    message(STATUS "C flags: ${CMAKE_C_FLAGS}")
endif()

if(NOT WIN32 AND ENABLE_PORTABLE)
    message(WARNING "Portable version creation possible only for Windows OS")
    set(ENABLE_PORTABLE OFF)
elseif(WIN32 AND ENABLE_PORTABLE)
    message(STATUS "Portable version - ENABLED")
endif()

if( PRODUCTION )
    message(STATUS "Production version - ENABLED")
endif()

if( DEV_MODE OR ENABLE_PORTABLE )
    message(STATUS "prepare-bin-libs target - ENABLED")
endif()

if (BUNDLED_IRIS_ALL)
    message(STATUS "BUNDLED_IRIS_ALL - ENABLED")
    if(NOT BUNDLED_IRIS)
        set(BUNDLED_IRIS ON)
    endif()
    if(NOT IRIS_BUNDLED_QCA)
        set(IRIS_BUNDLED_QCA ON)
    endif()
    if(NOT IRIS_BUNDLED_USRSCTP)
        set(IRIS_BUNDLED_USRSCTP ON)
    endif()
    if(NOT IRIS_BUNDLED_OMEMO_C)
        set(IRIS_BUNDLED_OMEMO_C ON)
    endif()
endif()

if(BUNDLED_IRIS)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/iris/CMakeLists.txt")
        message(FATAL_ERROR "Bundled Iris requested, but the iris submodule is not initialized. Run git submodule update --init iris")
    endif()
elseif(NOT LINUX)
    message(FATAL_ERROR "Using a system Iris is currently supported only on Linux")
else()
    message(STATUS "Iris source - SYSTEM")
endif()

if(ENABLE_AVCALL)
    add_compile_definitions(PSI_ENABLE_AVCALL)
endif()

if(IRIS_BUNDLED_QCA)
    add_definitions(-DQCA_STATIC)
endif()

if(USE_CCACHE)
    # Configure CCache if available
    find_program(CCACHE_PATH ccache DOC "Path to ccache")
    if(CCACHE_PATH)
        message(STATUS "Found ccache at ${CCACHE_PATH}")
        if(MSVC AND (CMAKE_VERSION VERSION_GREATER "3.13.0"))
            set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
            set(CMAKE_VS_GLOBALS
                "TrackFileAccess=false"
                "UseMultiToolTask=true"
                "DebugInformationFormat=OldStyle"
            )
        endif()
        set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE ${CCACHE_PATH})
        set_property(GLOBAL PROPERTY RULE_LAUNCH_LINK ${CCACHE_PATH})
    endif()
endif()

option(PSI_REQUIRE_PQOMEMO "Fail configuration unless Psi can use PQ-OMEMO" OFF)
if(NOT ONLY_PLUGINS)
    if(PSI_REQUIRE_PQOMEMO AND BUNDLED_IRIS)
        set(IRIS_ENABLE_PQOMEMO ON CACHE BOOL "Build the Iris PQ-OMEMO method" FORCE)
    endif()
    add_subdirectory( 3rdparty )
    if(BUNDLED_IRIS)
        set(IRIS_ENABLE_INSTALL OFF CACHE BOOL "Install iris headers" FORCE)
        set(IRIS_VERSION "1.0.0" CACHE STRING "Bundled iris version" FORCE)
        add_subdirectory(iris)
        set(iris_LIB iris)
    else()
        # The API floor lives in the same lock CI uses (as Iris does for QCA);
        # parse it with a regex to stay compatible with old CMake.
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dependencies.lock.json" _psi_dependency_lock)
        string(REGEX MATCH "\"iris\"[ \t\r\n]*:[ \t\r\n]*\\{[^}]*\\}" _psi_iris_entry "${_psi_dependency_lock}")
        string(REGEX MATCH "\"minimum_version\"[ \t\r\n]*:[ \t\r\n]*\"([^\"]*)\"" _psi_iris_min_match "${_psi_iris_entry}")
        set(PSI_IRIS_MIN_VERSION "${CMAKE_MATCH_1}")
        if(NOT PSI_IRIS_MIN_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
            message(FATAL_ERROR "dependencies.lock.json: Iris minimum_version must be a numeric X.Y.Z string")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/dependencies.lock.json")
        find_package(Iris ${PSI_IRIS_MIN_VERSION} CONFIG REQUIRED)
        include(CheckCXXSourceCompiles)
        set(_psi_saved_required_libraries "${CMAKE_REQUIRED_LIBRARIES}")
        set(CMAKE_REQUIRED_LIBRARIES Iris::Iris)
        unset(PSI_IRIS_HAS_LINKLOCAL_API CACHE)
        check_cxx_source_compiles("#include <iris/xmpp_linklocalservice.h>\nint main() { return XMPP::LinkLocalService::isSupported() ? 0 : 1; }"
            PSI_IRIS_HAS_LINKLOCAL_API)
        set(CMAKE_REQUIRED_LIBRARIES "${_psi_saved_required_libraries}")
        if(NOT PSI_IRIS_HAS_LINKLOCAL_API)
            message(FATAL_ERROR "System Iris lacks the link-local account API. Use BUNDLED_IRIS=ON or install the matching Iris revision.")
        endif()
        set(CMAKE_REQUIRED_LIBRARIES Iris::Iris)
        unset(PSI_IRIS_HAS_DETACHED_MAM_API CACHE)
        check_cxx_source_compiles("#include <iris/xmpp_mamtask.h>\nint main() { XMPP::MAMTask task(nullptr); task.getBeforePage({}, {}, {}, {}, 1); task.getAfterPage({}, {}, {}, {}, 1); return task.nextCursor().size(); }"
            PSI_IRIS_HAS_DETACHED_MAM_API)
        unset(PSI_IRIS_HAS_VCARD_PEP_API CACHE)
        check_cxx_source_compiles([=[
            #include <iris/xmpp_tasks.h>
            #include <iris/xmpp_pubsub.h>
            int main() {
                XMPP::JT_VCard card(nullptr);
                card.edit([](const QDomElement &xml) { return XMPP::VCard::withPhoto(xml, {}); });
                XMPP::PubSubManager pubsub(nullptr);
                pubsub.publishAvatar(XMPP::AvatarPublication {});
                return 0;
            }
        ]=] PSI_IRIS_HAS_VCARD_PEP_API)
        set(CMAKE_REQUIRED_LIBRARIES "${_psi_saved_required_libraries}")
        if(NOT PSI_IRIS_HAS_VCARD_PEP_API)
            message(FATAL_ERROR "System Iris lacks vCard editing or PEP avatar publication. Use BUNDLED_IRIS=ON or install the matching Iris revision.")
        endif()
        if(NOT PSI_IRIS_HAS_DETACHED_MAM_API)
            message(FATAL_ERROR "System Iris lacks the detached MAM page API. Use BUNDLED_IRIS=ON or install the matching Iris revision.")
        endif()
        if(DEFINED Iris_QT_MAJOR_VERSION AND NOT Iris_QT_MAJOR_VERSION EQUAL QT_DEFAULT_MAJOR_VERSION)
            message(FATAL_ERROR "System Iris uses Qt${Iris_QT_MAJOR_VERSION}, but Psi is configured for Qt${QT_DEFAULT_MAJOR_VERSION}")
        endif()
        message(STATUS "System Iris version - ${Iris_VERSION}")
        set(iris_LIB Iris::Iris)
    endif()
    get_target_property(_iris_features Iris::Iris INTERFACE_COMPILE_DEFINITIONS)
    if(ENABLE_OMEMO AND "IRIS_ENABLE_PQOMEMO=1" IN_LIST _iris_features)
        find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
        set(PSI_ENABLE_PQOMEMO ON)
        add_compile_definitions(PSI_ENABLE_PQOMEMO)
        message(STATUS "Psi: PQ-OMEMO enabled")
    elseif(PSI_REQUIRE_PQOMEMO)
        message(FATAL_ERROR "PQ-OMEMO required. Enable OMEMO and use a PQ-enabled Iris SDK.")
    endif()
    add_subdirectory(src)
endif()
if(ENABLE_PLUGINS)
    if(APPLE AND NOT ONLY_PLUGINS AND NOT ONLY_BINARY)
        if(PSI_PLUS)
            set(PLUGINS_INSTALL_PATH "Psi+.app/Contents/PlugIns/psi")
        else()
            set(PLUGINS_INSTALL_PATH "Psi.app/Contents/PlugIns/psi")
        endif()
    endif()
    include(psi-plugin-sources)
    psi_add_selected_plugins("${_psi_plugin_selection}")
endif()
if(APPLE AND NOT ONLY_PLUGINS)
    # Deployment must run after the application and all plugin install rules.
    include("${PROJECT_SOURCE_DIR}/mac/deploy-bundle.cmake")
endif()
if(USE_CPACK)
    include(psi-cpack)
endif()

if(BUILD_TESTING)
    if(PSI_ENABLE_SERVERLESS_UI_TEST)
        if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ONLY_PLUGINS)
            message(FATAL_ERROR "The serverless application UI test requires a Linux Psi build")
        endif()
        add_subdirectory(tests/serverless)
    endif()
    if(WIN32)
        add_subdirectory(tests/crypto)
    endif()
    if(NOT ONLY_PLUGINS)
        add_subdirectory(tests/disco)
        add_subdirectory(tests/qrcode)
    endif()
    add_subdirectory(tests/mamhistory)
    add_subdirectory(tests/account)
    if(NOT ONLY_PLUGINS)
        add_subdirectory(tests/xep0301)
    endif()
    add_subdirectory(tests/filesharing)
    if(NOT ONLY_PLUGINS)
        add_subdirectory(3rdparty/qite/tests)
        if(QT_DEFAULT_MAJOR_VERSION EQUAL 6 AND UNIX AND NOT APPLE)
            add_test(NAME qite_video_resume COMMAND qite_video_test resumeExpiredStream)
            set_tests_properties(qite_video_resume PROPERTIES TIMEOUT 30
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QITE_TEST_PLAYBACK=1")
        endif()
    endif()
endif()
