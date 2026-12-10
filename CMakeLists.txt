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
