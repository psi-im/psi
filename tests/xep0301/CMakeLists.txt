if(TARGET iris)
    set(RTT_IRIS_TARGET iris)
elseif(TARGET Iris::Iris)
    set(RTT_IRIS_TARGET Iris::Iris)
else()
    return()
endif()

find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Widgets Concurrent Sql)
add_executable(rtt_widget_test widgettest.cpp ../../src/rtt/rttcontroller.cpp
    ../../src/contactsettings.cpp ../../src/contactsettings.h)
set_target_properties(rtt_widget_test PROPERTIES AUTOMOC ON)
target_include_directories(rtt_widget_test PRIVATE ../../src)
target_compile_options(rtt_widget_test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/EHsc>)
target_link_libraries(rtt_widget_test PRIVATE ${RTT_IRIS_TARGET} Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets
    Qt${QT_DEFAULT_MAJOR_VERSION}::Concurrent Qt${QT_DEFAULT_MAJOR_VERSION}::Sql)
add_test(NAME rtt_widget COMMAND rtt_widget_test)
set_tests_properties(rtt_widget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

option(RTT_BUILD_INTEROP_DRIVER "Build the development driver for the StanzaJS interoperability test" OFF)
if(RTT_BUILD_INTEROP_DRIVER AND TARGET iris)
    find_package(Qt${QT_DEFAULT_MAJOR_VERSION} REQUIRED COMPONENTS Xml)
    add_executable(rtt_interop_driver interopdriver.cpp ../../src/rtt/rttcontroller.cpp)
    set_property(TARGET rtt_interop_driver PROPERTY CXX_STANDARD 20)
    target_include_directories(rtt_interop_driver PRIVATE ../../src)
    target_link_libraries(rtt_interop_driver PRIVATE iris Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets
        Qt${QT_DEFAULT_MAJOR_VERSION}::Xml)
endif()
