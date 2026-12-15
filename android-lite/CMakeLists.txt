cmake_minimum_required(VERSION 3.21)
project(KodiGuiAndroid VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)

# Build a self-contained SSH stack for Android. libssh2 uses mbedTLS so the
# APK does not depend on OpenSSL binaries installed on the device.
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
FetchContent_Declare(mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG v3.6.2
    GIT_SHALLOW TRUE
    GIT_SUBMODULES_RECURSE TRUE
)
FetchContent_MakeAvailable(mbedtls)

# Expose the in-tree mbedTLS static crypto target to libssh2's FindMbedTLS module.
set(MBEDTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include")
set(MBEDCRYPTO_LIBRARY mbedcrypto)
set(MBEDTLS_VERSION "3.6.2")

# libssh2 exports its static target; include the static crypto dependency in
# the same export set so CMake can generate libssh2-targets.cmake.

set(CRYPTO_BACKEND "mbedTLS" CACHE STRING "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(LIBSSH2_USE_PKGCONFIG OFF CACHE BOOL "" FORCE)
set(LIBSSH2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(ENABLE_ZLIB_COMPRESSION OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libssh2
    GIT_REPOSITORY https://github.com/libssh2/libssh2.git
    GIT_TAG libssh2-1.11.1
    GIT_SHALLOW TRUE
)
# Disable libssh2 package exports: this is an in-tree static dependency.
FetchContent_GetProperties(libssh2)
if(NOT libssh2_POPULATED)
    FetchContent_Populate(libssh2)
endif()
set(_libssh2_cmake "${libssh2_SOURCE_DIR}/src/CMakeLists.txt")
file(READ "${_libssh2_cmake}" _libssh2_cmake_text)
string(REGEX REPLACE
    "install\\(EXPORT[^)]*\\)[^\n]*\n"
    ""
    _libssh2_cmake_text "${_libssh2_cmake_text}")
string(REGEX REPLACE
    "export\\(TARGETS[^)]*\\)[^\n]*\n"
    ""
    _libssh2_cmake_text "${_libssh2_cmake_text}")
string(REGEX REPLACE
    "export\\(PACKAGE[^)]*\\)[^\n]*\n"
    ""
    _libssh2_cmake_text "${_libssh2_cmake_text}")
file(WRITE "${_libssh2_cmake}" "${_libssh2_cmake_text}")
add_subdirectory("${libssh2_SOURCE_DIR}" "${libssh2_BINARY_DIR}")

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network)
qt_policy(SET QTP0002 NEW)
qt_standard_project_setup()

qt_add_executable(KodiGuiAndroid MANUAL_FINALIZATION
    src/main.cpp
)

target_link_libraries(KodiGuiAndroid PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    libssh2_static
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
