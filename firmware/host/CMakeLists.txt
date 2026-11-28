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

option(SAFECRACKER_CLANG_TIDY "Run clang-tidy on the firmware's own code" OFF)

# ArduinoJson, the same version the robot build pins in sketch.yaml. The
# single-header release is fetched once and checked against its hash.
set(SAFECRACKER_ARDUINOJSON_VERSION 7.4.2)
set(SAFECRACKER_DEPS_DIR ${CMAKE_BINARY_DIR}/deps)
if(NOT EXISTS ${SAFECRACKER_DEPS_DIR}/ArduinoJson.h)
  file(DOWNLOAD
    https://github.com/bblanchon/ArduinoJson/releases/download/v${SAFECRACKER_ARDUINOJSON_VERSION}/ArduinoJson-v${SAFECRACKER_ARDUINOJSON_VERSION}.h
    ${SAFECRACKER_DEPS_DIR}/ArduinoJson.h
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

set(SAFECRACKER_CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../libraries/SafecrackerCore/src)
file(GLOB SAFECRACKER_CORE_SOURCES CONFIGURE_DEPENDS ${SAFECRACKER_CORE_DIR}/safecracker/*.cpp)

# All warnings on, and a warning fails the build (Power of Ten, rule 10).
set(SAFECRACKER_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Werror)

# The Improv SDK is a library: it is built without the firmware's warning
# and analysis rules, and its header is a system header to the Core.
set(SAFECRACKER_IMPROV_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../libraries/Improv/src)
add_library(improv STATIC ${SAFECRACKER_IMPROV_DIR}/improv.cpp)
target_include_directories(improv SYSTEM PUBLIC ${SAFECRACKER_IMPROV_DIR})

# The Core plus the Simulation layer's handler for a failed assertion.
add_library(safecracker_core STATIC ${SAFECRACKER_CORE_SOURCES} sim/assert_host.cpp)
target_include_directories(safecracker_core PUBLIC ${SAFECRACKER_CORE_DIR})
target_include_directories(safecracker_core SYSTEM PUBLIC ${SAFECRACKER_DEPS_DIR})
target_link_libraries(safecracker_core PUBLIC improv)
target_compile_options(safecracker_core PRIVATE ${SAFECRACKER_WARNINGS})

# Device drivers: plain C++ behind a transport interface each, so that the
# same code runs on the robot and against a simulated device here. The
# library is empty until the first driver is written.
set(SAFECRACKER_DEVICES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../libraries/SafecrackerDevices/src)
file(GLOB SAFECRACKER_DEVICE_SOURCES CONFIGURE_DEPENDS ${SAFECRACKER_DEVICES_DIR}/safecracker/devices/*.cpp)
if(SAFECRACKER_DEVICE_SOURCES)
  add_library(safecracker_devices STATIC ${SAFECRACKER_DEVICE_SOURCES})
  target_include_directories(safecracker_devices PUBLIC ${SAFECRACKER_DEVICES_DIR})
  target_link_libraries(safecracker_devices PUBLIC safecracker_core)
  target_compile_options(safecracker_devices PRIVATE ${SAFECRACKER_WARNINGS})
else()
  add_library(safecracker_devices INTERFACE)
  target_include_directories(safecracker_devices INTERFACE ${SAFECRACKER_DEVICES_DIR})
  target_link_libraries(safecracker_devices INTERFACE safecracker_core)
endif()

add_executable(safecracker_simulator sim/sim_main.cpp)
target_include_directories(safecracker_simulator PRIVATE sim)
target_link_libraries(safecracker_simulator PRIVATE safecracker_core)
target_compile_options(safecracker_simulator PRIVATE ${SAFECRACKER_WARNINGS})

if(SAFECRACKER_CLANG_TIDY)
  find_program(SAFECRACKER_CLANG_TIDY_EXE NAMES clang-tidy REQUIRED)
  set_target_properties(safecracker_core safecracker_simulator PROPERTIES
    CXX_CLANG_TIDY "${SAFECRACKER_CLANG_TIDY_EXE};--warnings-as-errors=*")
  if(SAFECRACKER_DEVICE_SOURCES)
    set_target_properties(safecracker_devices PROPERTIES
      CXX_CLANG_TIDY "${SAFECRACKER_CLANG_TIDY_EXE};--warnings-as-errors=*")
  endif()
endif()

enable_testing()
file(GLOB SAFECRACKER_TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp tests/devices/*.cpp)
add_executable(safecracker_tests ${SAFECRACKER_TEST_SOURCES})
target_include_directories(safecracker_tests PRIVATE sim tests)
target_link_libraries(safecracker_tests PRIVATE safecracker_core safecracker_devices GTest::gtest GTest::gtest_main)
target_compile_options(safecracker_tests PRIVATE ${SAFECRACKER_WARNINGS})
include(GoogleTest)
gtest_discover_tests(safecracker_tests)

# The simulator test speaks the real protocol to the simulator over TCP.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME sil_protocol
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/sil_test.py
            $<TARGET_FILE:safecracker_simulator>)
  # The tool that signs update images. Exit code 77: the Python package it
  # needs is not installed here.
  add_test(NAME update_key
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/update_key_test.py)
  set_tests_properties(update_key PROPERTIES SKIP_RETURN_CODE 77)
  # The program that installs a build on the robot, without a robot.
  add_test(NAME update_robot
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/update_robot_test.py)
endif()
