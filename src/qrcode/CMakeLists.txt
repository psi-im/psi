add_library(psi_qrcode STATIC qrcode.cpp ../../3rdparty/qrcodegen/qrcodegen.cpp)
target_include_directories(psi_qrcode PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
                                      PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/qrcodegen")
target_link_libraries(psi_qrcode PUBLIC Qt${QT_DEFAULT_MAJOR_VERSION}::Gui)

add_library(psi_qr_dialog STATIC qrcodedialog.cpp)
target_link_libraries(psi_qr_dialog PUBLIC psi_qrcode Qt${QT_DEFAULT_MAJOR_VERSION}::Widgets)
