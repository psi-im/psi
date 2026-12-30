add_executable(avcallpolicy_test
    policy.cpp
)

target_include_directories(avcallpolicy_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/..
    ${PROJECT_SOURCE_DIR}/iris/include
)

target_link_libraries(avcallpolicy_test PRIVATE
    ${iris_LIB}
    Qt${QT_DEFAULT_MAJOR_VERSION}::Core
)

add_test(NAME avcallpolicy_test COMMAND avcallpolicy_test)

add_executable(avcallincomingcontent_test incomingcontent.cpp)
target_include_directories(avcallincomingcontent_test PRIVATE ${PROJECT_SOURCE_DIR}/iris/include)
target_link_libraries(avcallincomingcontent_test PRIVATE ${iris_LIB} Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
add_test(NAME avcallincomingcontent_test COMMAND avcallincomingcontent_test)
set_tests_properties(avcallincomingcontent_test PROPERTIES TIMEOUT 10)

add_executable(avcallaudiodirection_test
    audiodirection.cpp
    ../avcallaudiodirection.cpp
    ../avcallaudiodirection.h
)
target_include_directories(avcallaudiodirection_test PRIVATE ${PROJECT_SOURCE_DIR}/iris/include)
target_link_libraries(avcallaudiodirection_test PRIVATE ${iris_LIB} Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
add_test(NAME avcallaudiodirection_test COMMAND avcallaudiodirection_test)
set_tests_properties(avcallaudiodirection_test PROPERTIES TIMEOUT 10)

find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Test Widgets)
add_executable(avcallstage_test stage.cpp ../callstage.cpp ../callstage.h)
target_link_libraries(avcallstage_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Test Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
add_test(NAME avcallstage_test COMMAND avcallstage_test)
set_tests_properties(avcallstage_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 10)

add_executable(avcall_screenshare_test screenshare.cpp ../callview.cpp ../callview.h ../callstage.cpp ../callstage.h)
target_include_directories(avcall_screenshare_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(avcall_screenshare_test PRIVATE psimedia Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
add_test(NAME avcall_screenshare_test COMMAND avcall_screenshare_test)
set_tests_properties(avcall_screenshare_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)

add_subdirectory(${PROJECT_SOURCE_DIR}/tests/avcall/crypto-capabilities
    ${CMAKE_CURRENT_BINARY_DIR}/crypto-capabilities)

add_executable(avcall_screenpicker_test screenpicker.cpp ../screensharecapture.cpp ../screensharecapture.h)
target_include_directories(avcall_screenpicker_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/.. ${PROJECT_SOURCE_DIR}/plugins/include)
target_link_libraries(avcall_screenpicker_test PRIVATE psimedia Qt${QT_DEFAULT_MAJOR_VERSION}::Test
    Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
set_target_properties(avcall_screenpicker_test PROPERTIES AUTOMOC ON)
add_test(NAME avcall_screenpicker COMMAND avcall_screenpicker_test)
set_tests_properties(avcall_screenpicker PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)

add_executable(avcall_devicepairing_test devicepairing.cpp)
target_link_libraries(avcall_devicepairing_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
add_test(NAME avcall_devicepairing_test COMMAND avcall_devicepairing_test)

add_executable(avcall_mediaruntime_test mediaruntime.cpp)
target_link_libraries(avcall_mediaruntime_test PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Core)
add_test(NAME avcall_mediaruntime_test COMMAND avcall_mediaruntime_test)
