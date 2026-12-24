# Versioned updater is intentionally enabled only for the official modern
# x64 package; Qt5/Windows 7 must never receive its payload.
option(PSI_WINDOWS_AUTO_UPDATE "Build the official Windows x64 updater" OFF)
set(PSI_INSTALL_ID "" CACHE STRING "Exact immutable release tag, empty for build-only CI")
if(NOT PSI_WINDOWS_AUTO_UPDATE)
    return()
endif()
if(NOT WIN32 OR NOT MSVC OR NOT QT_DEFAULT_MAJOR_VERSION EQUAL 6 OR ENABLE_PORTABLE
   OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The Psi updater requires the modern Windows x64 MSVC Qt6 profile")
endif()
set(PSI_UPDATE_CHECKS_COMPILED 1)
set(_channel stable)
if(PSI_PLUS)
    set(_channel nightly)
    string(REGEX MATCH "[^-]+$" _revision "${PSI_INSTALL_ID}")
    string(LENGTH "${_revision}" _length)
    if(NOT PSI_INSTALL_ID MATCHES "^[1-9][0-9]*-[0-9a-f]+$" OR NOT _length EQUAL 40)
        message(FATAL_ERROR "Expected nightly commit count and full Git revision")
    endif()
elseif(PSI_INSTALL_ID)
    psi_validate_release_version("${PSI_INSTALL_ID}")
    if(NOT PSI_INSTALL_ID STREQUAL APP_VERSION)
        message(FATAL_ERROR "The update identity must match the package release version")
    endif()
endif()
set(_default "https://github.com/psi-im/psi/releases/download/updates-${_channel}/windows-x64.json")
set(PSI_UPDATE_MANIFEST_URL "${_default}" CACHE STRING "HTTPS channel update pointer")
set(PSI_UPDATE_VERIFY_KEY_FILE "" CACHE FILEPATH "Pinned RSA PEM key for a custom update source")
if(NOT PSI_UPDATE_MANIFEST_URL MATCHES "^https://[^/ \t\r\n?#@]+/[^ \t\r\n?#]*$")
    message(FATAL_ERROR "Expected an absolute HTTPS update URL")
endif()
if(NOT PSI_UPDATE_VERIFY_KEY_FILE)
    if(NOT PSI_UPDATE_MANIFEST_URL STREQUAL _default)
        message(FATAL_ERROR "Custom update sources require a pinned verification key")
    endif()
    set(PSI_UPDATE_VERIFY_KEY_FILE "${PROJECT_SOURCE_DIR}/packaging/windows/keys/update-public.pem")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PSI_UPDATE_VERIFY_KEY_FILE}")
file(READ "${PSI_UPDATE_VERIFY_KEY_FILE}" PSI_UPDATE_PUBLIC_KEY_PEM)
if(NOT PSI_UPDATE_PUBLIC_KEY_PEM MATCHES "-----BEGIN PUBLIC KEY-----"
   OR PSI_UPDATE_PUBLIC_KEY_PEM MATCHES "PRIVATE KEY")
    message(FATAL_ERROR "Expected an RSA PEM public key")
endif()
set(PSI_UPDATE_SIGNATURE_REQUIRED 1)

configure_file(update/UpdateTrustConfig.h.in UpdateTrustConfig.h @ONLY)
configure_file(update/win/LauncherVersion.h.in LauncherVersion.h @ONLY)
set(PSI_LAUNCHER_ICON "${PROJECT_SOURCE_DIR}/win32/app.ico")
if(PSI_PLUS)
    set(PSI_LAUNCHER_ICON "${PROJECT_SOURCE_DIR}/win32/app-plus.ico")
endif()
configure_file(update/win/launcher.rc.in psi-launcher.rc @ONLY)

add_executable(PsiLauncher WIN32 update/win/launcher.cpp "${CMAKE_CURRENT_BINARY_DIR}/psi-launcher.rc")
add_executable(PsiUpdater WIN32 update/win/updater.cpp)
foreach(target IN ITEMS PsiLauncher PsiUpdater)
    # No Qt or app-local MSVC DLL dependency at the stable install root.
    set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # The application-wide MSVC flags select mainCRTStartup for Psi.
    # These native GUI executables use wWinMain instead.
    set_property(TARGET ${target} APPEND_STRING PROPERTY LINK_FLAGS " /ENTRY:wWinMainCRTStartup")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
target_link_libraries(PsiLauncher PRIVATE shell32 ole32 propsys uuid user32)
target_link_libraries(PsiUpdater PRIVATE shell32 user32)
target_compile_definitions(${PROJECT_NAME} PRIVATE PSI_WINDOWS_AUTO_UPDATE)
if(PSI_PLUS)
    foreach(target IN ITEMS PsiLauncher PsiUpdater ${PROJECT_NAME})
        target_compile_definitions(${target} PRIVATE PSI_NIGHTLY_UPDATE)
    endforeach()
endif()
target_compile_definitions(options PRIVATE PSI_WINDOWS_AUTO_UPDATE)
find_package(ZLIB REQUIRED)
target_include_directories(${PROJECT_NAME} PRIVATE ${ZLIB_INCLUDE_DIRS})
target_sources(${PROJECT_NAME} PRIVATE
    update/WindowsUpdateController.cpp update/WindowsUpdateController.h
    update/WindowsZipInstaller.cpp update/UpdateTrustPolicy.cpp
    update/SidebarUpdateBanner.cpp update/SidebarUpdateBanner.h)
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(${PROJECT_NAME} shell32 ole32 propsys uuid zip ZLIB::ZLIB)
install(TARGETS PsiLauncher PsiUpdater RUNTIME DESTINATION "${CMAKE_INSTALL_PREFIX}")

# Standalone synthetic test native runtime; never installed or shipped.
add_executable(PsiUpdateProbe WIN32 EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/tests/windows-update/probe.cpp")
set_target_properties(PsiUpdateProbe PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET PsiUpdateProbe APPEND_STRING PROPERTY LINK_FLAGS " /ENTRY:wWinMainCRTStartup")
target_link_libraries(PsiUpdateProbe PRIVATE shell32 ole32 propsys uuid user32)
add_executable(PsiUpdateArchiveTest EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/tests/windows-update/archive_test.cpp" update/WindowsZipInstaller.cpp)
target_include_directories(PsiUpdateArchiveTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" ${ZLIB_INCLUDE_DIRS})
target_link_libraries(PsiUpdateArchiveTest Qt6::Core zip ZLIB::ZLIB)
if(PSI_PLUS)
    target_compile_definitions(PsiUpdateArchiveTest PRIVATE PSI_NIGHTLY_UPDATE)
endif()

# Compile the same production controller, trust verifier and archive installer
# against test-only trust configuration (never installed or linked into Psi).
add_executable(PsiSignedUpdateProbe EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/tests/windows-update/signed_probe.cpp"
    update/WindowsUpdateController.cpp update/WindowsUpdateController.h
    update/WindowsZipInstaller.cpp update/UpdateTrustPolicy.cpp)
target_include_directories(PsiSignedUpdateProbe BEFORE PRIVATE
    "${PROJECT_SOURCE_DIR}/tests/windows-update/signed-config")
target_include_directories(PsiSignedUpdateProbe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" ${ZLIB_INCLUDE_DIRS})
target_link_libraries(PsiSignedUpdateProbe Qt6::Core Qt6::Network zip ZLIB::ZLIB shell32 ole32 propsys uuid user32)
psi_link_qca(PsiSignedUpdateProbe)

find_package(Qt6 REQUIRED COMPONENTS Test)
add_executable(PsiUpdateBannerTest EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/tests/windows-update/banner_test.cpp"
    update/SidebarUpdateBanner.cpp update/SidebarUpdateBanner.h)
target_link_libraries(PsiUpdateBannerTest Qt6::Widgets Qt6::Test)
