# Host build of the firmware's Core: unit tests (GoogleTest) and the
# software-in-the-loop simulator. The robot build uses Arduino CLI instead
# (see ../README.md).
cmake_minimum_required(VERSION 3.20)
project(safecracker_host LANGUAGES CXX)

# C++20, as the Improv SDK's allocation-free reply builder needs std::span.
# The robot build uses gnu++2b (the Espressif core's platform.txt).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(SC_CLANG_TIDY "Run clang-tidy on the firmware's own code" OFF)

# ArduinoJson, the same version the robot build pins in sketch.yaml. The
# single-header release is fetched once and checked against its hash.
set(SC_ARDUINOJSON_VERSION 7.4.2)
set(SC_DEPS_DIR ${CMAKE_BINARY_DIR}/deps)
if(NOT EXISTS ${SC_DEPS_DIR}/ArduinoJson.h)
  file(DOWNLOAD
    https://github.com/bblanchon/ArduinoJson/releases/download/v${SC_ARDUINOJSON_VERSION}/ArduinoJson-v${SC_ARDUINOJSON_VERSION}.h
    ${SC_DEPS_DIR}/ArduinoJson.h
    EXPECTED_HASH SHA256=a05ac98f4481d2398c103ca5ffcce8e2fcd7fa2fa1d8d9f38d5757454f448d97)
endif()

# GoogleTest: the installed package if there is one, otherwise fetched.
find_package(GTest QUIET)
if(NOT GTest_FOUND)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.15.2/googletest-1.15.2.tar.gz)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
endif()

set(SC_CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../libraries/SafecrackerCore/src)
file(GLOB SC_CORE_SOURCES CONFIGURE_DEPENDS ${SC_CORE_DIR}/sc/*.cpp)

# All warnings on, and a warning fails the build (Power of Ten, rule 10).
set(SC_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Werror)

# The Improv SDK is a library: it is built without the firmware's warning
# and analysis rules, and its header is a system header to the Core.
set(SC_IMPROV_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../libraries/Improv/src)
add_library(improv STATIC ${SC_IMPROV_DIR}/improv.cpp)
target_include_directories(improv SYSTEM PUBLIC ${SC_IMPROV_DIR})

# The Core plus the Simulation layer's handler for a failed assertion.
add_library(sc_core STATIC ${SC_CORE_SOURCES} sim/assert_host.cpp)
target_include_directories(sc_core PUBLIC ${SC_CORE_DIR})
target_include_directories(sc_core SYSTEM PUBLIC ${SC_DEPS_DIR})
target_link_libraries(sc_core PUBLIC improv)
target_compile_options(sc_core PRIVATE ${SC_WARNINGS})

add_executable(sc_simulator sim/sim_main.cpp)
target_include_directories(sc_simulator PRIVATE sim)
target_link_libraries(sc_simulator PRIVATE sc_core)
target_compile_options(sc_simulator PRIVATE ${SC_WARNINGS})

if(SC_CLANG_TIDY)
  find_program(SC_CLANG_TIDY_EXE NAMES clang-tidy REQUIRED)
  set_target_properties(sc_core sc_simulator PROPERTIES
    CXX_CLANG_TIDY "${SC_CLANG_TIDY_EXE};--warnings-as-errors=*")
endif()

enable_testing()
file(GLOB SC_TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
add_executable(sc_tests ${SC_TEST_SOURCES})
target_include_directories(sc_tests PRIVATE sim tests)
target_link_libraries(sc_tests PRIVATE sc_core GTest::gtest GTest::gtest_main)
target_compile_options(sc_tests PRIVATE ${SC_WARNINGS})
include(GoogleTest)
gtest_discover_tests(sc_tests)

# The simulator test speaks the real protocol to the simulator over TCP.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME sil_protocol
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/sil_test.py
            $<TARGET_FILE:sc_simulator>)
endif()
