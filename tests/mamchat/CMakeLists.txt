cmake_minimum_required(VERSION 3.16)
project(psi_mam_native_widgets LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
enable_testing()
set(QT_DEFAULT_MAJOR_VERSION 6 CACHE STRING "Qt major version")
find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Core Concurrent Widgets Test Multimedia Network Sql Svg Xml)
set(PSI_WIDGETS ${CMAKE_CURRENT_LIST_DIR}/../../src/widgets)

add_executable(mam_contact_settings_test ContactSettingsTest.cpp ../../src/contactsettings.cpp)
target_include_directories(mam_contact_settings_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_contact_settings_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Concurrent Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
add_test(NAME mam_contact_settings COMMAND mam_contact_settings_test)

add_executable(mam_roster_csv_test RosterCsvTest.cpp ../../src/contactmanager/rostercsv.cpp)
target_include_directories(mam_roster_csv_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_roster_csv_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_roster_csv COMMAND mam_roster_csv_test)

add_executable(mam_contact_manager_test ContactManagerViewTest.cpp
    ../../src/contactmanager/contactmanagerview.cpp ../../src/contactmanager/contactmanagerview.h)
target_include_directories(mam_contact_manager_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_contact_manager_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_contact_manager COMMAND mam_contact_manager_test)

add_executable(mam_color_scheme_editor_test ColorSchemeEditorTest.cpp
    ../../src/options/colorschemeeditor.cpp ../../src/options/colorschemeeditor.h)
target_include_directories(mam_color_scheme_editor_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_color_scheme_editor_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_color_scheme_editor COMMAND mam_color_scheme_editor_test)

add_executable(mam_image_grid_layout_test ImageGridLayoutTest.cpp
    ${PSI_WIDGETS}/ImageGridLayout.cpp ${PSI_WIDGETS}/ImageGridLayout.h)
target_include_directories(mam_image_grid_layout_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_image_grid_layout_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_image_grid_layout COMMAND mam_image_grid_layout_test)

if(NOT TARGET qsourcehighlite)
    include(${CMAKE_CURRENT_LIST_DIR}/../../3rdparty/qsourcehighlite.cmake)
endif()
set(LONG_LIST_CORE_SOURCES
    ${PSI_WIDGETS}/../long-list/LongListCore.cpp
    ${PSI_WIDGETS}/../long-list/LongListCore.h
    ${PSI_WIDGETS}/../long-list/ScrollMomentum.h)
add_executable(mam_long_list_core_test LongListCoreTest.cpp ${LONG_LIST_CORE_SOURCES})
target_include_directories(mam_long_list_core_test PRIVATE ${PSI_WIDGETS}/..)
target_link_libraries(mam_long_list_core_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_long_list_core COMMAND mam_long_list_core_test)

add_executable(mam_long_list_test LongListWidgetTest.cpp ${LONG_LIST_CORE_SOURCES}
    ${PSI_WIDGETS}/LongListWidget.cpp ${PSI_WIDGETS}/LongListWidgetLayout.cpp ${PSI_WIDGETS}/LongListWidget.h)
target_include_directories(mam_long_list_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_long_list_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_long_list COMMAND mam_long_list_test)

add_executable(mam_overlay_scrollbar_test OverlayScrollBarManagerTest.cpp
    ${PSI_WIDGETS}/OverlayScrollBarManager.cpp ${PSI_WIDGETS}/OverlayScrollBarManager.h)
target_include_directories(mam_overlay_scrollbar_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_overlay_scrollbar_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_overlay_scrollbar COMMAND mam_overlay_scrollbar_test)

# Tests the actual PsiApplication event bridge, including Qt's theme-change
# ordering and coalesced notification to palette-dependent widgets.
# macOS PsiApplication additionally links CocoaTrayClick; the existing widget
# regression CI runs this Qt-only fixture on Linux.
if(NOT APPLE)
    add_executable(mam_psi_application_palette_test PsiApplicationPaletteTest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../../src/psiapplication.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../../src/psiapplication.h)
    target_include_directories(mam_psi_application_palette_test PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../../src)
    target_link_libraries(mam_psi_application_palette_test PRIVATE
        Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME mam_psi_application_palette COMMAND mam_psi_application_palette_test)
endif()

add_executable(mam_thin_splitter_test ThinSplitterTest.cpp
    ${PSI_WIDGETS}/ThinSplitter.cpp ${PSI_WIDGETS}/ThinSplitter.h)
target_include_directories(mam_thin_splitter_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_thin_splitter_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_thin_splitter COMMAND mam_thin_splitter_test)

add_executable(mam_identity_test MamIdentityTest.cpp)
target_include_directories(mam_identity_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_identity_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_identity COMMAND mam_identity_test)

# OOB/SIMS media classification is shared by live and MAM message rendering.
add_executable(mam_oob_media_policy_test ../filesharing/oobmedia.cpp)
target_include_directories(mam_oob_media_policy_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_oob_media_policy_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_oob_media_policy COMMAND mam_oob_media_policy_test)

add_executable(mam_history_source_policy_test MamHistorySourcePolicyTest.cpp)
target_include_directories(mam_history_source_policy_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_history_source_policy_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_history_source_policy COMMAND mam_history_source_policy_test)

add_executable(mam_archive_peer_policy_test MamArchivePeerPolicyTest.cpp)
target_include_directories(mam_archive_peer_policy_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_archive_peer_policy_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_archive_peer_policy COMMAND mam_archive_peer_policy_test)

# Standalone emoji presentation and conservative classic-emoticon matching.
add_executable(mam_emoji_support_test EmojiSupportTest.cpp ../../iconsets.qrc
    ${PSI_WIDGETS}/emojiregistry.cpp ${PSI_WIDGETS}/emojiregistry.h
    ${PSI_WIDGETS}/EmojiSupport.cpp ${PSI_WIDGETS}/EmojiSupport.h
    ${PSI_WIDGETS}/psirichtext.cpp
    ${PSI_WIDGETS}/iconselect.cpp ${PSI_WIDGETS}/iconselect.h
    ${PSI_WIDGETS}/actionlineedit.cpp ${PSI_WIDGETS}/actionlineedit.h
    ../../src/tools/iconset/iconset.cpp ../../src/tools/iconset/iconset.h
    ../../src/tools/iconset/anim.cpp ../../src/tools/iconset/anim.h
    ../../3rdparty/qite/libqite/qiteanimation.cpp
    ../../src/svgiconengine.cpp ../../src/svgiconengine.h)
target_compile_definitions(mam_emoji_support_test PRIVATE NO_ICONSET_SOUND NO_ICONSET_ZIP)
target_include_directories(mam_emoji_support_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../../src/tools/iconset
    ${CMAKE_CURRENT_LIST_DIR}/mock
    ${CMAKE_CURRENT_LIST_DIR}/../../src
    ${CMAKE_CURRENT_LIST_DIR}/../../3rdparty/qite/libqite)
target_link_libraries(mam_emoji_support_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Svg Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
add_test(NAME mam_emoji_support COMMAND mam_emoji_support_test)

# Actual MamChatWidget/LongListWidget implementation, backed by a small
# MessageView test double so no PsiAccount or application singleton is needed.
# PsiTextView, PsiRichText and qite are real, including media parsers/players.
# Test doubles supply deterministic icon assets and the account/storage boundary.
set(NATIVE_CHAT_THEME_SOURCES
    ${PSI_WIDGETS}/NativeChatThemeRegistry.cpp ${PSI_WIDGETS}/NativeChatThemeRegistry.h
    ${PSI_WIDGETS}/nativechat/DescriptionRenderer.cpp
    ${PSI_WIDGETS}/nativechat/themes/BuiltinThemes.cpp ${PSI_WIDGETS}/nativechat/themes/BuiltinThemes.h
    ${PSI_WIDGETS}/nativechat/themes/Modern.cpp
    ${PSI_WIDGETS}/nativechat/themes/Classic.cpp
    ${PSI_WIDGETS}/nativechat/themes/Bubble.cpp
    ${PSI_WIDGETS}/nativechat/themes/ThemeLayoutHelpers.h)
add_executable(mam_chat_widget_test MamChatWidgetTest.cpp ../../psi.qrc ${LONG_LIST_CORE_SOURCES}
    ${PSI_WIDGETS}/emojiregistry.cpp ${PSI_WIDGETS}/emojiregistry.h
    ${PSI_WIDGETS}/EmojiSupport.cpp ${PSI_WIDGETS}/EmojiSupport.h
    ${PSI_WIDGETS}/MamChatWidget.cpp ${PSI_WIDGETS}/MamChatWidget.h
    ${NATIVE_CHAT_THEME_SOURCES}
    ${PSI_WIDGETS}/MediaViewer.cpp ${PSI_WIDGETS}/MediaViewer.h
    ${PSI_WIDGETS}/MamHistorySource.cpp ${PSI_WIDGETS}/MamHistorySource.h
    ${PSI_WIDGETS}/ChatMessageBody.cpp ${PSI_WIDGETS}/ChatMessageBody.h
    ${PSI_WIDGETS}/ChatMessageText.cpp ${PSI_WIDGETS}/ChatMessageText.h
    ${PSI_WIDGETS}/ImageGridLayout.cpp ${PSI_WIDGETS}/ImageGridLayout.h
    ${PSI_WIDGETS}/CodeBlockWidget.cpp ${PSI_WIDGETS}/CodeBlockWidget.h
    ${PSI_WIDGETS}/OverlayScrollBarManager.cpp ${PSI_WIDGETS}/OverlayScrollBarManager.h
    ${PSI_WIDGETS}/MessagePreview.cpp ${PSI_WIDGETS}/MessagePreview.h
    ${PSI_WIDGETS}/LinkButton.cpp ${PSI_WIDGETS}/LinkButton.h
    ${PSI_WIDGETS}/psirichtext.cpp
    ${PSI_WIDGETS}/psicodehighlight.cpp
    ${PSI_WIDGETS}/psitextview.cpp ${PSI_WIDGETS}/psitextview.h
    ${PSI_WIDGETS}/urlobject.h mock/urlobject.cpp
    mock/iconset.h
    mock/filesharingmanager.h mock/filesharingdownloader.h
    ../../3rdparty/qite/libqite/qiteanimation.cpp
    ../../3rdparty/qite/libqite/qite.cpp
    ../../3rdparty/qite/libqite/qitemedia.cpp
    ../../3rdparty/qite/libqite/qiteaudio.cpp
    ../../3rdparty/qite/libqite/qitevideo.cpp
    ../../3rdparty/qite/libqite/qitevideoframe.cpp
    ${PSI_WIDGETS}/LongListWidget.cpp ${PSI_WIDGETS}/LongListWidgetLayout.cpp ${PSI_WIDGETS}/LongListWidget.h)
target_include_directories(mam_chat_widget_test BEFORE PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/mock
    ${CMAKE_CURRENT_LIST_DIR}/../../src
    ${CMAKE_CURRENT_LIST_DIR}/../../3rdparty/qite/libqite)
target_link_libraries(mam_chat_widget_test PRIVATE qsourcehighlite
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Multimedia Qt${QT_DEFAULT_MAJOR_VERSION}::Network Qt${QT_DEFAULT_MAJOR_VERSION}::Svg)
add_test(NAME mam_chat_widget COMMAND mam_chat_widget_test)

add_executable(image_viewer_test MediaViewerTest.cpp
    ${PSI_WIDGETS}/MediaViewer.cpp ${PSI_WIDGETS}/MediaViewer.h)
target_include_directories(image_viewer_test BEFORE PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/mock
    ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(image_viewer_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME image_viewer COMMAND image_viewer_test)

add_executable(mam_native_theme_test NativeChatThemeTest.cpp ${NATIVE_CHAT_THEME_SOURCES})
target_include_directories(mam_native_theme_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_native_theme_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_native_theme COMMAND mam_native_theme_test)

add_executable(mam_sparse_history_source_test MamSparseHistorySourceTest.cpp
    ${PSI_WIDGETS}/MamHistorySource.cpp ${PSI_WIDGETS}/MamHistorySource.h)
target_include_directories(mam_sparse_history_source_test BEFORE PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/mock ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_sparse_history_source_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_sparse_history_source COMMAND mam_sparse_history_source_test)

# The XEP-0393 parser is intentionally Qt-only and shared by all Psi views.
add_executable(mam_message_styling_test MessageStylingTest.cpp)
target_include_directories(mam_message_styling_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_message_styling_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_message_styling COMMAND mam_message_styling_test)

# Reuse MatterLeast's native tray badge painter on Qt 5 and Qt 6.
add_executable(mam_tray_badge_test TrayBadgePainterTest.cpp
    ../../src/TrayBadgePainter.cpp ../../src/TrayBadgePainter.h ../../src/TrayBadgePolicy.h)
target_include_directories(mam_tray_badge_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_tray_badge_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_tray_badge COMMAND mam_tray_badge_test)

add_executable(mam_tray_action_test TrayActionTest.cpp)
target_include_directories(mam_tray_action_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_tray_action_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_tray_action COMMAND mam_tray_action_test)

add_executable(mam_roster_account_layout_test RosterAccountLayoutTest.cpp)
target_include_directories(mam_roster_account_layout_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_roster_account_layout_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_roster_account_layout COMMAND mam_roster_account_layout_test)

add_executable(mam_chat_toolbar_icons_test ChatToolbarIconsTest.cpp)
target_include_directories(mam_chat_toolbar_icons_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_chat_toolbar_icons_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_chat_toolbar_icons COMMAND mam_chat_toolbar_icons_test)
set_tests_properties(mam_chat_toolbar_icons PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=2.5")

# Exercise the actual multi-row tab close buttons, including stale clicks
# arriving while their removed page awaits deferred deletion.
add_executable(mam_tab_close_test TabCloseTest.cpp
    ${PSI_WIDGETS}/tabbar.cpp ${PSI_WIDGETS}/tabbar.h)
target_include_directories(mam_tab_close_test BEFORE PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/mock
    ${CMAKE_CURRENT_LIST_DIR}/../../src
    ${PSI_WIDGETS})
target_link_libraries(mam_tab_close_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_tab_close COMMAND mam_tab_close_test)
set_tests_properties(mam_tab_close PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=1.5")

# Ordinary commits run on the worker. Verify WAL/FULL durability and
# automatic checkpointing without a separate checkpoint connection.
add_executable(mam_history_sqlite_policy_test HistorySqlitePolicyTest.cpp
    ../../src/historysqlitepolicy.h)
target_include_directories(mam_history_sqlite_policy_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_history_sqlite_policy_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_history_sqlite_policy COMMAND mam_history_sqlite_policy_test)

# Native EDBHandle get/find and legacy local pages must execute SQLite on a
# worker thread and return only value records to GUI-side event reconstruction.
add_executable(mam_history_sql_read_test HistorySqlReadWorkerTest.cpp
    ../../src/historysqlreadworker.cpp ../../src/historysqlreadworker.h ../../src/historymediaqueries.cpp
    ../../src/historyarchive.cpp ../../src/historylocaldeletion.cpp ../../src/historymessagestate.cpp)
target_include_directories(mam_history_sql_read_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(mam_history_sql_read_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME mam_history_sql_read COMMAND mam_history_sql_read_test)

add_executable(roster_header_test RosterHeaderTest.cpp roster/psioptions.h
    ../../src/rosteravatarframe.cpp ../../src/rosteravatarframe.h ../../src/rosteravatarframe.ui)
set_target_properties(roster_header_test PROPERTIES AUTOUIC ON)
target_include_directories(roster_header_test BEFORE PRIVATE roster ../../src)
target_link_libraries(roster_header_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME roster_header COMMAND roster_header_test)

add_executable(composer_text_edit_test ComposerTextEditTest.cpp)
target_include_directories(composer_text_edit_test PRIVATE ../../src)
target_link_libraries(composer_text_edit_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME composer_text_edit COMMAND composer_text_edit_test)
