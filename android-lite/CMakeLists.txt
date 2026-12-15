cmake_minimum_required(VERSION 3.21)
project(KodiGuiAndroid VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network)
qt_standard_project_setup()

qt_add_executable(KodiGuiAndroid MANUAL_FINALIZATION
    src/main.cpp
)

target_link_libraries(KodiGuiAndroid PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

set_target_properties(KodiGuiAndroid PROPERTIES
    OUTPUT_NAME "KodiGui"
    QT_ANDROID_PACKAGE_NAME "org.definitly486.kodigui"
    QT_ANDROID_APP_NAME "KodiGui"
    QT_ANDROID_MIN_SDK_VERSION 28
    QT_ANDROID_TARGET_SDK_VERSION 35
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
)

qt_finalize_executable(KodiGuiAndroid)
