cmake_minimum_required(VERSION 3.16)
project(gsb_tracer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(GSB_BUILD_SERVER "Build the HTTP/JSON server" ON)
option(GSB_BUILD_TESTS "Build the regression tests" ON)

add_library(gsb_tracer STATIC
  solver/src/gsb_tracer.cpp
)
target_include_directories(gsb_tracer PUBLIC solver/include)

add_executable(gsb_cli solver/examples/gsb_cli.cpp)
target_link_libraries(gsb_cli PRIVATE gsb_tracer)

if(GSB_BUILD_TESTS)
  enable_testing()
  add_executable(gsb_tests solver/tests/gsb_tests.cpp)
  target_link_libraries(gsb_tests PRIVATE gsb_tracer)
  add_test(NAME gsb_tests COMMAND gsb_tests)
endif()

if(GSB_BUILD_SERVER)
  find_package(Threads REQUIRED)
  add_executable(gsb_server server/gsb_server.cpp)
  target_link_libraries(gsb_server PRIVATE gsb_tracer Threads::Threads)
endif()

install(TARGETS gsb_tracer gsb_cli RUNTIME DESTINATION bin
        ARCHIVE DESTINATION lib)
install(DIRECTORY solver/include/ DESTINATION include)
