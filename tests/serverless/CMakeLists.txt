find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Widgets Test)
add_library(serverless_ui_probe MODULE gui_driver.cpp)
set_target_properties(serverless_ui_probe PROPERTIES AUTOMOC ON
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/styles"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/styles")
target_link_libraries(serverless_ui_probe PRIVATE Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets Qt${QT_DEFAULT_MAJOR_VERSION}::Test)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(serverless_ui_peer peer.cpp)
target_link_libraries(serverless_ui_peer PRIVATE ${iris_LIB})
add_test(NAME serverless_ui COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/smoke.py
    $<TARGET_FILE:${PROJECT_NAME}> ${CMAKE_CURRENT_BINARY_DIR} $<TARGET_FILE:serverless_ui_peer>)
set_tests_properties(serverless_ui PROPERTIES TIMEOUT 100)

add_test(NAME serverless_ui_local_deletion COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/smoke.py
    $<TARGET_FILE:${PROJECT_NAME}> ${CMAKE_CURRENT_BINARY_DIR} $<TARGET_FILE:serverless_ui_peer>)
set_tests_properties(serverless_ui_local_deletion PROPERTIES TIMEOUT 140 ENVIRONMENT "PSI_UI_DELETE_TEST=1")

set(PSI_TEST_OTR_SOURCE "" CACHE PATH "Path to otrplugin sources for the serverless OTR UI test")
if(PSI_TEST_OTR_SOURCE AND IRIS_ENABLE_OMEMO)
    if(NOT TARGET otrplugin)
        add_subdirectory("${PSI_TEST_OTR_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/otrplugin" EXCLUDE_FROM_ALL)
    endif()
    target_sources(serverless_ui_peer PRIVATE otrpeer.cpp)
    target_compile_definitions(serverless_ui_peer PRIVATE PSI_SERVERLESS_OTR_TEST)
    target_link_libraries(serverless_ui_peer PRIVATE QcaOtr::QcaOtr)
    add_dependencies(serverless_ui_peer otrplugin)
    foreach(test IN ITEMS serverless_ui_otr serverless_ui_otr_incoming)
        add_test(NAME ${test} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/smoke.py
            $<TARGET_FILE:${PROJECT_NAME}> ${CMAKE_CURRENT_BINARY_DIR} $<TARGET_FILE:serverless_ui_peer>
            $<TARGET_FILE:otrplugin>)
        set_tests_properties(${test} PROPERTIES TIMEOUT 100)
    endforeach()
    set_tests_properties(serverless_ui_otr_incoming PROPERTIES ENVIRONMENT "PSI_UI_OTR_INCOMING_TEST=1")
endif()
