# The native Windows updater is built independently in psi-windows-update.cmake.
# This target is exclusively for the optional macOS Sparkle integration.
add_library(AutoUpdater STATIC
    AutoUpdater.h
    AutoUpdater.cpp
    SparkleAutoUpdater.h
    SparkleAutoUpdater.mm
)
target_include_directories(AutoUpdater PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(AutoUpdater ${QT_LIBRARIES} ${SPARKLE_LIBRARY})
