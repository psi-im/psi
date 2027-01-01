cmake_minimum_required(VERSION 3.10)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(psi_filesharing_regressions LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(QT_DEFAULT_MAJOR_VERSION 6 CACHE STRING "Qt major version")
    enable_testing()
endif()
find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Core Test Sql)
find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Gui Multimedia)
add_executable(filesharing_video_thumbnail_test videothumbnail.cpp ../../src/videothumbnailgenerator.cpp)
set_target_properties(filesharing_video_thumbnail_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_video_thumbnail_test PRIVATE ../../src)
target_link_libraries(filesharing_video_thumbnail_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Gui Qt${QT_DEFAULT_MAJOR_VERSION}::Multimedia)
add_test(NAME filesharing_video_thumbnail COMMAND filesharing_video_thumbnail_test)
set_tests_properties(filesharing_video_thumbnail PROPERTIES TIMEOUT 15)
add_executable(filesharing_oob_media_policy_test oobmedia.cpp)
set_target_properties(filesharing_oob_media_policy_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_oob_media_policy_test PRIVATE ../../src)
target_link_libraries(filesharing_oob_media_policy_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_oob_media_policy COMMAND filesharing_oob_media_policy_test)
add_executable(filesharing_download_policy_test downloadpolicy.cpp)
set_target_properties(filesharing_download_policy_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_download_policy_test PRIVATE ../../src)
target_link_libraries(filesharing_download_policy_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_download_policy COMMAND filesharing_download_policy_test)
add_executable(filesharing_memory_cache_test memorycache.cpp)
set_target_properties(filesharing_memory_cache_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_memory_cache_test PRIVATE ../../src)
target_link_libraries(filesharing_memory_cache_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_memory_cache COMMAND filesharing_memory_cache_test)
add_executable(filesharing_file_store_test filestore.cpp rangedatabase.cpp ../../src/filedatabase.cpp ../../src/mediachunkstore.cpp)
set_target_properties(filesharing_file_store_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_file_store_test PRIVATE ../../src)
target_link_libraries(filesharing_file_store_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
add_test(NAME filesharing_file_store COMMAND filesharing_file_store_test)
set_tests_properties(filesharing_file_store PROPERTIES TIMEOUT 30)
add_executable(filesharing_http_test httpranges.cpp ../../src/httputil.cpp)
set_target_properties(filesharing_http_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_http_test PRIVATE ../../src)
target_link_libraries(filesharing_http_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_http COMMAND filesharing_http_test)
set_tests_properties(filesharing_http PROPERTIES TIMEOUT 20)
add_executable(filesharing_chunk_scheduler_test chunkscheduler.cpp ../../src/mediachunkscheduler.cpp ../../src/mediachunkcallback.cpp)
set_target_properties(filesharing_chunk_scheduler_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_chunk_scheduler_test PRIVATE ../../src)
target_link_libraries(filesharing_chunk_scheduler_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_chunk_scheduler COMMAND filesharing_chunk_scheduler_test)
set_tests_properties(filesharing_chunk_scheduler PROPERTIES TIMEOUT 30)
add_executable(filesharing_chunk_cache_test chunkcache.cpp rangedatabase.cpp ../../src/filedatabase.cpp ../../src/mediachunkcallback.cpp ../../src/mediachunkcache.cpp ../../src/mediachunkstore.cpp ../../src/mediachunkscheduler.cpp)
set_target_properties(filesharing_chunk_cache_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_chunk_cache_test PRIVATE ../../src)
target_link_libraries(filesharing_chunk_cache_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
add_test(NAME filesharing_chunk_cache COMMAND filesharing_chunk_cache_test)
set_tests_properties(filesharing_chunk_cache PROPERTIES TIMEOUT 30)
add_executable(filesharing_file_reader_test filereader.cpp rangedatabase.cpp
    ../../src/filereader.cpp ../../src/filedownload.cpp ../../src/filedatabase.cpp
    ../../src/mediachunkcallback.cpp ../../src/mediachunkcache.cpp ../../src/mediachunkstore.cpp
    ../../src/mediachunkscheduler.cpp)
set_target_properties(filesharing_file_reader_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_file_reader_test PRIVATE ../../src)
target_link_libraries(filesharing_file_reader_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Gui)
add_test(NAME filesharing_file_reader COMMAND filesharing_file_reader_test)
set_tests_properties(filesharing_file_reader PROPERTIES TIMEOUT 45)
find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Widgets)
if(QT_DEFAULT_MAJOR_VERSION EQUAL 6)
    find_package(Qt6 REQUIRED COMPONENTS Multimedia Network)
    add_executable(filesharing_media_device_test mediadevice.cpp rangedatabase.cpp ../../src/httputil.cpp
        ../../src/filereader.cpp ../../src/filedownload.cpp ../../src/filedatabase.cpp
        ../../src/mediachunkcallback.cpp ../../src/mediachunkcache.cpp ../../src/mediachunkstore.cpp
        ../../src/mediachunkscheduler.cpp)
    set_target_properties(filesharing_media_device_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_media_device_test PRIVATE ../../src)
    target_compile_definitions(filesharing_media_device_test PRIVATE
        PSI_MEDIA_DEVICE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/qite/tests/data/test.webm")
    target_link_libraries(filesharing_media_device_test PRIVATE Qt6::Test Qt6::Sql Qt6::Widgets Qt6::Multimedia Qt6::Network)
    add_test(NAME filesharing_media_device COMMAND filesharing_media_device_test)
    set_tests_properties(filesharing_media_device PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
add_executable(filesharing_media_save_test mediasave.cpp rangedatabase.cpp ../../src/filesharingmediasave.cpp
    ../../src/filereader.cpp ../../src/filedownload.cpp ../../src/filedatabase.cpp
    ../../src/mediachunkcallback.cpp ../../src/mediachunkcache.cpp ../../src/mediachunkstore.cpp
    ../../src/mediachunkscheduler.cpp
    ../../3rdparty/qite/libqite/qitemedia.cpp)
set_target_properties(filesharing_media_save_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_media_save_test PRIVATE ../../src ../../3rdparty/qite/libqite)
target_link_libraries(filesharing_media_save_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
add_test(NAME filesharing_media_save COMMAND filesharing_media_save_test)
set_tests_properties(filesharing_media_save PROPERTIES TIMEOUT 20)
add_executable(filesharing_external_player_test externalplayer.cpp ../../src/desktoputil.cpp)
set_target_properties(filesharing_external_player_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_external_player_test PRIVATE ../../src)
target_link_libraries(filesharing_external_player_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
if(WIN32)
    target_link_libraries(filesharing_external_player_test PRIVATE shell32)
endif()
add_test(NAME filesharing_external_player COMMAND filesharing_external_player_test)
set_tests_properties(filesharing_external_player PROPERTIES TIMEOUT 20 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(filesharing_chunk_transfer_test chunktransfer.cpp ../../src/mediachunktransfer.cpp)
set_target_properties(filesharing_chunk_transfer_test PROPERTIES AUTOMOC ON)
target_include_directories(filesharing_chunk_transfer_test PRIVATE ../../src)
target_link_libraries(filesharing_chunk_transfer_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
add_test(NAME filesharing_chunk_transfer COMMAND filesharing_chunk_transfer_test)
set_tests_properties(filesharing_chunk_transfer PROPERTIES TIMEOUT 20)

# This integration test inspects private ICE state and reuses Iris's source-only
# loopback fixture. An installed SDK may also export a target named iris, but
# does not provide these implementation headers or test sources.
if(BUNDLED_IRIS AND TARGET iris)
    add_executable(filesharing_jingle_session_test jinglesession.cpp ../../src/filesharingjinglesession.cpp)
    set_target_properties(filesharing_jingle_session_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_jingle_session_test PRIVATE ../../src
        "${PROJECT_SOURCE_DIR}/iris/src/xmpp/xmpp-im"
        "${PROJECT_SOURCE_DIR}/iris/tests/jingle")
    target_link_libraries(filesharing_jingle_session_test PRIVATE iris Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
    add_test(NAME filesharing_jingle_session COMMAND filesharing_jingle_session_test)
    set_tests_properties(filesharing_jingle_session PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
elseif(TARGET iris)
    message(STATUS "Skipping source-only shared-media Jingle integration test with external Iris SDK")
endif()

# Uses only public Iris APIs, including when linked against the external SDK.
if(TARGET iris)
    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Concurrent)
    add_executable(filesharing_hash_job_test hashjob.cpp ../../src/filesharingfilejob.cpp)
    set_target_properties(filesharing_hash_job_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_hash_job_test PRIVATE ../../src)
    target_link_libraries(filesharing_hash_job_test
        iris Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Concurrent)
    if(NOT TARGET Qca3::Qca AND NOT TARGET Qca::Qca)
        find_package(Qca REQUIRED)
    endif()
    psi_link_qca(filesharing_hash_job_test)
    add_test(NAME filesharing_hash_job COMMAND filesharing_hash_job_test)
    set_tests_properties(filesharing_hash_job PROPERTIES TIMEOUT 45)

    add_executable(filesharing_message_file_shares_test messagefileshares.cpp
        ../../src/messagefileshares.cpp)
    set_target_properties(filesharing_message_file_shares_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_message_file_shares_test PRIVATE ../../src)
    target_link_libraries(filesharing_message_file_shares_test PRIVATE
        iris Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
    add_test(NAME filesharing_message_file_shares COMMAND filesharing_message_file_shares_test)
    set_tests_properties(filesharing_message_file_shares PROPERTIES TIMEOUT 20)

    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Sql)
    add_executable(filesharing_sims_history_test simshistory.cpp
        ../../src/historymessageextras.cpp ../../src/messagefileshares.cpp
        ../../src/historyarchive.cpp ../../src/historylocaldeletion.cpp ../../src/historymessagestate.cpp)
    set_target_properties(filesharing_sims_history_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_sims_history_test PRIVATE ../../src)
    target_link_libraries(filesharing_sims_history_test PRIVATE iris
        Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
    add_test(NAME filesharing_sims_history COMMAND filesharing_sims_history_test)
    set_tests_properties(filesharing_sims_history PROPERTIES TIMEOUT 30)

    add_executable(filesharing_publications_test publications.cpp ../../src/chatmedia.cpp ../../src/chatmedia.h ../../src/filesharingcatalog.cpp
        ../../src/filesharingpublicationsync.cpp ../../src/filedatabase.cpp ../../src/historymediarefs.cpp
        ../../src/historymediaqueries.cpp ../../src/historysqlreadworker.cpp ../../src/historysqlreadworker.h
        ../../src/historymessageextras.cpp ../../src/messagefileshares.cpp
        ../../src/historyarchive.cpp ../../src/historylocaldeletion.cpp ../../src/historymessagestate.cpp)
    set_target_properties(filesharing_publications_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_publications_test PRIVATE ../../src)
    target_link_libraries(filesharing_publications_test PRIVATE iris
        Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
    add_test(NAME filesharing_publications COMMAND filesharing_publications_test)
    set_tests_properties(filesharing_publications PROPERTIES TIMEOUT 30)

    add_executable(filesharing_responder_test responder.cpp ../../src/filesharingresponder.cpp
        ../../src/filesharingjinglesession.cpp ../../src/filesharingcatalog.cpp ../../src/filedatabase.cpp
        ../../src/messagefileshares.cpp)
    set_target_properties(filesharing_responder_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_responder_test PRIVATE ../../src)
    target_link_libraries(filesharing_responder_test PRIVATE iris
        Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
    add_test(NAME filesharing_responder COMMAND filesharing_responder_test)
    set_tests_properties(filesharing_responder PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Gui Xml)
    add_executable(filesharing_bob_cache_test bobcache.cpp ../../src/bobfilecache.cpp ../../src/filecache.cpp ../../src/mediachunkstore.cpp
        ../../src/filedatabase.cpp
        ../../src/tools/optionstree/optionstree.cpp ../../src/tools/optionstree/optionstreereader.cpp
        ../../src/tools/optionstree/optionstreewriter.cpp ../../src/tools/optionstree/varianttree.cpp
        ../../src/tools/atomicxmlfile/atomicxmlfile.cpp)
    set_target_properties(filesharing_bob_cache_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_bob_cache_test PRIVATE ../../src ../../src/tools ../../src/tools/optionstree)
    target_link_libraries(filesharing_bob_cache_test PRIVATE iris Qt${QT_DEFAULT_MAJOR_VERSION}::Test
        Qt${QT_DEFAULT_MAJOR_VERSION}::Gui Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
    add_test(NAME filesharing_bob_cache COMMAND filesharing_bob_cache_test)
    set_tests_properties(filesharing_bob_cache PROPERTIES TIMEOUT 30)

    add_executable(filesharing_file_cache_test filecache.cpp ../../src/filecache.cpp ../../src/filedatabase.cpp ../../src/mediachunkstore.cpp
        ../../src/tools/optionstree/optionstree.cpp ../../src/tools/optionstree/optionstreereader.cpp
        ../../src/tools/optionstree/optionstreewriter.cpp ../../src/tools/optionstree/varianttree.cpp
        ../../src/tools/atomicxmlfile/atomicxmlfile.cpp)
    set_target_properties(filesharing_file_cache_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_file_cache_test PRIVATE ../../src ../../src/tools ../../src/tools/optionstree)
    target_link_libraries(filesharing_file_cache_test PRIVATE iris Qt${QT_DEFAULT_MAJOR_VERSION}::Test
        Qt${QT_DEFAULT_MAJOR_VERSION}::Gui Qt${QT_DEFAULT_MAJOR_VERSION}::Sql Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
    add_test(NAME filesharing_file_cache COMMAND filesharing_file_cache_test)
    set_tests_properties(filesharing_file_cache PROPERTIES TIMEOUT 30)
endif()

if(TARGET iris)
    add_executable(filesharing_publication_test publication.cpp ../../src/filesharingpublication.cpp
        ../../src/filesharingfilejob.cpp ../../src/filesharingresponder.cpp)
    set_target_properties(filesharing_publication_test PROPERTIES AUTOMOC ON)
    target_include_directories(filesharing_publication_test PRIVATE ../../src)
    target_link_libraries(filesharing_publication_test PRIVATE iris Qt${QT_DEFAULT_MAJOR_VERSION}::Test
        Qt${QT_DEFAULT_MAJOR_VERSION}::Concurrent)
    add_test(NAME filesharing_publication COMMAND filesharing_publication_test)
    set_tests_properties(filesharing_publication PROPERTIES TIMEOUT 20)
endif()
