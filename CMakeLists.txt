cmake_minimum_required(VERSION 3.22.1)
project(taqsit LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TAQSIT_BUILD_TESTS "Build Taqsit domain tests" ON)
option(TAQSIT_BUILD_DESKTOP_UI "Build the Qt Widgets desktop application when Qt 5.15 is available" ON)
option(TAQSIT_BUILD_ANDROID_UI "Build the Qt Quick Android application" OFF)

if(ANDROID)
    include(FetchContent)
    FetchContent_Declare(
        taqsit_sqlite_source
        URL https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip
    )
    FetchContent_GetProperties(taqsit_sqlite_source)
    if(NOT taqsit_sqlite_source_POPULATED)
        FetchContent_Populate(taqsit_sqlite_source)
    endif()
    file(GLOB TAQSIT_SQLITE_CANDIDATES
        "${taqsit_sqlite_source_SOURCE_DIR}/sqlite-amalgamation-*/sqlite3.c")
    if(NOT TAQSIT_SQLITE_CANDIDATES)
        message(FATAL_ERROR "Could not locate sqlite3.c in the pinned SQLite amalgamation archive.")
    endif()
    list(GET TAQSIT_SQLITE_CANDIDATES 0 TAQSIT_SQLITE_SOURCE)
    get_filename_component(TAQSIT_SQLITE_INCLUDE_DIR "${TAQSIT_SQLITE_SOURCE}" DIRECTORY)
    add_library(taqsit_sqlite STATIC ${TAQSIT_SQLITE_SOURCE})
    target_include_directories(taqsit_sqlite PUBLIC ${TAQSIT_SQLITE_INCLUDE_DIR})
    target_compile_definitions(taqsit_sqlite PRIVATE SQLITE_THREADSAFE=1)
    set(TAQSIT_SQLITE_TARGET taqsit_sqlite)
else()
    find_package(SQLite3 REQUIRED)
    set(TAQSIT_SQLITE_TARGET SQLite::SQLite3)
endif()

add_library(taqsit_domain
    src/domain/date.cpp
    src/domain/installment_schedule.cpp
    src/domain/shortfall_treatment.cpp
    src/application/payment_service.cpp
    src/application/additional_payment_service.cpp
    src/application/master_data_service.cpp
    src/storage/database.cpp
)
target_include_directories(taqsit_domain PUBLIC src)
target_link_libraries(taqsit_domain PUBLIC ${TAQSIT_SQLITE_TARGET})

if(TAQSIT_BUILD_TESTS)
    enable_testing()
    add_executable(taqsit_domain_tests tests/domain_tests.cpp)
    target_link_libraries(taqsit_domain_tests PRIVATE taqsit_domain)
    add_test(NAME taqsit_domain_tests COMMAND taqsit_domain_tests)
endif()

if(TAQSIT_BUILD_DESKTOP_UI AND NOT ANDROID)
    find_package(Qt5 5.15 COMPONENTS Widgets PrintSupport QUIET)
    if(Qt5Widgets_FOUND AND Qt5PrintSupport_FOUND)
        add_executable(taqsit_desktop src/ui/main.cpp)
        target_link_libraries(taqsit_desktop PRIVATE taqsit_domain Qt5::Widgets Qt5::PrintSupport)
    else()
        message(STATUS "Qt 5.15 Widgets not found; skipping optional taqsit_desktop target")
    endif()
endif()

if(TAQSIT_BUILD_ANDROID_UI)
    if(NOT ANDROID)
        message(FATAL_ERROR "TAQSIT_BUILD_ANDROID_UI requires the Android CMake toolchain.")
    endif()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2)
    qt_standard_project_setup(REQUIRES 6.8)

    qt_add_executable(taqsit_android
        mobile/mobile_main.cpp
        mobile/mobile_backend.cpp
        mobile/mobile_backend.h
    )
    qt_add_qml_module(taqsit_android
        URI Taqsit.Mobile
        VERSION 1.0
        QML_FILES mobile/qml/Main.qml
    )
    target_include_directories(taqsit_android PRIVATE src mobile)
    target_link_libraries(taqsit_android PRIVATE
        taqsit_domain
        Qt6::Quick
        Qt6::QuickControls2
    )
    set_property(TARGET taqsit_android PROPERTY QT_ANDROID_PACKAGE_NAME "dz.taqsit.mobile")
endif()
