cmake_minimum_required(VERSION 3.16)
project(taqsit LANGUAGES CXX)

find_package(SQLite3 REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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
target_link_libraries(taqsit_domain PUBLIC SQLite::SQLite3)

option(TAQSIT_BUILD_TESTS "Build Taqsit domain tests" ON)
if(TAQSIT_BUILD_TESTS)
    enable_testing()
    add_executable(taqsit_domain_tests tests/domain_tests.cpp)
    target_link_libraries(taqsit_domain_tests PRIVATE taqsit_domain)
    add_test(NAME taqsit_domain_tests COMMAND taqsit_domain_tests)
endif()

option(TAQSIT_BUILD_DESKTOP_UI "Build the Qt Widgets desktop application when Qt 5.15 is available" ON)
if(TAQSIT_BUILD_DESKTOP_UI)
    if(WIN32)
        enable_language(RC)
    endif()
    find_package(Qt5 5.15 COMPONENTS Widgets PrintSupport QUIET)
    if(Qt5Widgets_FOUND AND Qt5PrintSupport_FOUND)
        add_executable(taqsit_desktop src/ui/main.cpp)
        target_link_libraries(taqsit_desktop PRIVATE taqsit_domain Qt5::Widgets Qt5::PrintSupport)
        if(WIN32)
            target_sources(taqsit_desktop PRIVATE assets/taqsit.rc)
            add_custom_command(TARGET taqsit_desktop POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:taqsit_desktop>/assets"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_SOURCE_DIR}/assets/taqsit.ico"
                    "$<TARGET_FILE_DIR:taqsit_desktop>/assets/taqsit.ico"
            )
        endif()
    else()
        message(STATUS "Qt 5.15 Widgets not found; skipping optional taqsit_desktop target")
    endif()
endif()
