cmake_minimum_required(VERSION 3.10)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(psi_account_regressions LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(QT_DEFAULT_MAJOR_VERSION 6 CACHE STRING "Qt major version")
    enable_testing()
endif()
find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Core Test)
add_executable(desktop_sound_theme_test desktopsoundtheme.cpp)
set_target_properties(desktop_sound_theme_test PROPERTIES AUTOMOC ON)
target_include_directories(desktop_sound_theme_test PRIVATE ../../src)
target_link_libraries(desktop_sound_theme_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME desktop_sound_theme COMMAND desktop_sound_theme_test)

add_executable(account_connection_guard_test connectionguard.cpp)
set_target_properties(account_connection_guard_test PROPERTIES AUTOMOC ON)
target_include_directories(account_connection_guard_test PRIVATE ../../src)
target_link_libraries(account_connection_guard_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME account_connection_guard COMMAND account_connection_guard_test)

add_executable(console_output_test consoleoutput.cpp ../../src/consoleoutput.cpp ../../src/consoleoutput.h)
set_target_properties(console_output_test PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_include_directories(console_output_test PRIVATE ../../src)
target_link_libraries(console_output_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME console_output COMMAND console_output_test)
set_tests_properties(console_output PROPERTIES TIMEOUT 40)

add_executable(account_avatar_blob_inflight_test avatarblobinflighttest.cpp)
set_target_properties(account_avatar_blob_inflight_test PROPERTIES AUTOMOC ON)
target_include_directories(account_avatar_blob_inflight_test PRIVATE ../../src)
target_link_libraries(account_avatar_blob_inflight_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME account_avatar_blob_inflight COMMAND account_avatar_blob_inflight_test)
set_tests_properties(account_avatar_blob_inflight PROPERTIES TIMEOUT 10)

add_executable(account_avatar_negative_policy_test avatarnegativepolicytest.cpp)
set_target_properties(account_avatar_negative_policy_test PROPERTIES AUTOMOC ON)
target_include_directories(account_avatar_negative_policy_test PRIVATE ../../src)
target_link_libraries(account_avatar_negative_policy_test PRIVATE
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME account_avatar_negative_policy COMMAND account_avatar_negative_policy_test)
set_tests_properties(account_avatar_negative_policy PROPERTIES TIMEOUT 10)

set_tests_properties(account_connection_guard PROPERTIES TIMEOUT 10)

if(TARGET iris)
    set(ACCOUNT_IRIS_TARGET iris)
elseif(TARGET Iris::Iris)
    set(ACCOUNT_IRIS_TARGET Iris::Iris)
endif()
if(ACCOUNT_IRIS_TARGET)
    add_executable(account_message_receipt_test messagereceipt.cpp ../../src/accountincomingmessage.cpp
        ../../src/conferencebookmark.cpp ../../src/mucmanager.cpp)
    set_target_properties(account_message_receipt_test PROPERTIES AUTOMOC ON)
    target_include_directories(account_message_receipt_test PRIVATE ../../src ../../plugins/include)
    target_link_libraries(account_message_receipt_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_message_receipt COMMAND account_message_receipt_test)
    set_tests_properties(account_message_receipt PROPERTIES TIMEOUT 15)

    # Bundled static Iris archives reference each other (irisnet's DTLS uses
    # XMPP::Hash). A consumer needing only Jid pulls too little from libiris on
    # the first pass, so list libiris again after libirisnet.
    set(ACCOUNT_IRIS_STATIC_CYCLE)
    if(TARGET iris AND TARGET irisnet)
        set(ACCOUNT_IRIS_STATIC_CYCLE $<TARGET_FILE:irisnet> $<TARGET_FILE:iris>)
    endif()

    if(PSI_ENABLE_PQOMEMO)
        add_executable(account_pqomemo_test pqomemo.cpp ../../src/pqomemovault.cpp)
        set_target_properties(account_pqomemo_test PROPERTIES AUTOMOC ON)
        target_include_directories(account_pqomemo_test PRIVATE ../../src)
        target_link_libraries(account_pqomemo_test PRIVATE ${ACCOUNT_IRIS_TARGET}
            ${ACCOUNT_IRIS_STATIC_CYCLE} OpenSSL::Crypto Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
        add_test(NAME account_pqomemo COMMAND account_pqomemo_test)
    endif()

    add_executable(muc_room_address_test mucroomaddress.cpp)
    set_target_properties(muc_room_address_test PROPERTIES AUTOMOC ON)
    target_include_directories(muc_room_address_test PRIVATE ../../src)
    target_link_libraries(muc_room_address_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME muc_room_address COMMAND muc_room_address_test)

    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Widgets)
    add_executable(muc_invite_test mucinvite.cpp)
    set_target_properties(muc_invite_test PROPERTIES AUTOMOC ON)
    target_include_directories(muc_invite_test PRIVATE ../../src)
    target_link_libraries(muc_invite_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
    add_test(NAME muc_invite COMMAND muc_invite_test)
    set_tests_properties(muc_invite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    if(IRIS_ENABLE_OMEMO)
        find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Sql)
        add_executable(account_omemo_cleanup_test omemopepcleanup.cpp)
        target_compile_definitions(account_omemo_cleanup_test PRIVATE IRIS_ENABLE_OMEMO)
        set_target_properties(account_omemo_cleanup_test PROPERTIES AUTOMOC ON)
        target_include_directories(account_omemo_cleanup_test PRIVATE ../../src)
        target_link_libraries(account_omemo_cleanup_test PRIVATE ${ACCOUNT_IRIS_TARGET}
            ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
        add_test(NAME account_omemo_cleanup COMMAND account_omemo_cleanup_test)
        set_tests_properties(account_omemo_cleanup PROPERTIES TIMEOUT 20)

        add_executable(account_omemo_storage_test omemostoragetest.cpp
            ../../src/omemodevicedecision.cpp ../../src/psiomemostorage.cpp)
        target_compile_definitions(account_omemo_storage_test PRIVATE IRIS_ENABLE_OMEMO)
        set_target_properties(account_omemo_storage_test PROPERTIES AUTOMOC ON)
        target_include_directories(account_omemo_storage_test PRIVATE ../../src)
        target_link_libraries(account_omemo_storage_test PRIVATE ${ACCOUNT_IRIS_TARGET}
            ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
        add_test(NAME account_omemo_storage COMMAND account_omemo_storage_test)
        set_tests_properties(account_omemo_storage PROPERTIES TIMEOUT 15)

        # Reuse Iris's network-free PEP fixture when its sources are available.
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../iris/tests/jingle/omemoelement.cpp")
            add_executable(account_omemo_exchange_test omemostorageexchange.cpp ../../src/psiomemostorage.cpp)
            target_compile_definitions(account_omemo_exchange_test PRIVATE IRIS_ENABLE_OMEMO)
            target_include_directories(account_omemo_exchange_test PRIVATE ../../src)
            target_link_libraries(account_omemo_exchange_test ${ACCOUNT_IRIS_TARGET}
                ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
            if(TARGET iris)
                include(PsiQCA)
                if(NOT TARGET Qca3::Qca AND NOT TARGET Qca::Qca)
                    find_package(Qca REQUIRED)
                endif()
                psi_link_qca(account_omemo_exchange_test)
            endif()
            add_test(NAME account_omemo_exchange COMMAND account_omemo_exchange_test)
            set_tests_properties(account_omemo_exchange PROPERTIES TIMEOUT 30)
        endif()
    endif()

    # Disk-cache reader uses real Iris modern and legacy vCard parsers.
    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Xml)
    add_executable(account_chat_message_content_test chatmessagecontenttest.cpp)
    set_target_properties(account_chat_message_content_test PROPERTIES AUTOMOC ON)
    target_include_directories(account_chat_message_content_test PRIVATE ../../src)
    target_link_libraries(account_chat_message_content_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_chat_message_content COMMAND account_chat_message_content_test)
    set_tests_properties(account_chat_message_content PROPERTIES TIMEOUT 15)

    add_executable(account_caps_identity_test clientidentity.cpp)
    set_target_properties(account_caps_identity_test PROPERTIES AUTOMOC ON)
    target_include_directories(account_caps_identity_test PRIVATE ../../src)
    target_link_libraries(account_caps_identity_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_caps_identity COMMAND account_caps_identity_test)
    set_tests_properties(account_caps_identity PROPERTIES TIMEOUT 20)

    add_executable(account_caps_disk_cache_test capsdiskcachetest.cpp ../../src/psicapsregsitry.cpp)
    set_target_properties(account_caps_disk_cache_test PROPERTIES AUTOMOC ON)
    target_include_directories(account_caps_disk_cache_test PRIVATE ../../src)
    target_link_libraries(account_caps_disk_cache_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_caps_disk_cache COMMAND account_caps_disk_cache_test)
    set_tests_properties(account_caps_disk_cache PROPERTIES TIMEOUT 20)

    add_executable(account_vcard_disk_cache_test vcarddiskcachetest.cpp ../../src/vcardfactory_data.cpp)
    set_target_properties(account_vcard_disk_cache_test PROPERTIES AUTOMOC ON CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_include_directories(account_vcard_disk_cache_test PRIVATE ../../src)
    target_link_libraries(account_vcard_disk_cache_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_vcard_disk_cache COMMAND account_vcard_disk_cache_test)
    set_tests_properties(account_vcard_disk_cache PROPERTIES TIMEOUT 15)

    add_executable(account_vcard_request_merge_test vcardrequestmergetest.cpp ../../src/vcardfactory_data.cpp)
    set_target_properties(account_vcard_request_merge_test PROPERTIES AUTOMOC ON CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_include_directories(account_vcard_request_merge_test PRIVATE ../../src)
    target_link_libraries(account_vcard_request_merge_test PRIVATE ${ACCOUNT_IRIS_TARGET}
        ${ACCOUNT_IRIS_STATIC_CYCLE} Qt${QT_DEFAULT_MAJOR_VERSION}::Xml Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME account_vcard_request_merge COMMAND account_vcard_request_merge_test)
    set_tests_properties(account_vcard_request_merge PROPERTIES TIMEOUT 15)

endif()

find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Gui Xml)
add_executable(options_search_test optionssearchtest.cpp
    ../../src/tools/optionstree/optionstree.cpp ../../src/tools/optionstree/optionstreemodel.cpp
    ../../src/tools/optionstree/optionstreereader.cpp ../../src/tools/optionstree/optionstreewriter.cpp
    ../../src/tools/optionstree/varianttree.cpp ../../src/tools/atomicxmlfile/atomicxmlfile.cpp)
set_target_properties(options_search_test PROPERTIES AUTOMOC ON)
target_include_directories(options_search_test PRIVATE ../../src/tools ../../src/tools/optionstree)
target_link_libraries(options_search_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Gui Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
add_test(NAME options_search COMMAND options_search_test)

add_executable(roster_toolbar_test rostertoolbartest.cpp)
set_target_properties(roster_toolbar_test PROPERTIES AUTOMOC ON)
target_include_directories(roster_toolbar_test PRIVATE ../../src)
target_link_libraries(roster_toolbar_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
add_test(NAME roster_toolbar COMMAND roster_toolbar_test)

add_executable(diagnostic_log_test diagnosticlog.cpp ../../src/diagnosticlog.cpp)
set_target_properties(diagnostic_log_test PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_include_directories(diagnostic_log_test PRIVATE ../../src)
target_link_libraries(diagnostic_log_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME console_output_diagnostic_log COMMAND diagnostic_log_test)

if(TARGET ${PROJECT_NAME})
    option(PSI_ENABLE_ACCOUNT_RECOVERY_TESTS "Run PsiAccount against local Prosody 13" OFF)
    if(PSI_ENABLE_ACCOUNT_RECOVERY_TESTS)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        foreach(scenario IN ITEMS automatic explicit revoked disabled custom legacy reconnect)
            add_test(NAME account_recovery_${scenario}
                COMMAND ${Python3_EXECUTABLE} -B
                    "${CMAKE_CURRENT_SOURCE_DIR}/../../qa/integration/account-recovery/run.py"
                    --psi $<TARGET_FILE:${PROJECT_NAME}> --case ${scenario})
            set_tests_properties(account_recovery_${scenario} PROPERTIES TIMEOUT 90 LABELS "integration")
        endforeach()
    endif()
endif()
