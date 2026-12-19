cmake_minimum_required(VERSION 3.24)
project(DisplayMaster VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(DM_BUILD_TESTS "Build unit tests" ON)
if(DM_BUILD_TESTS)
  enable_testing()
endif()

if(MSVC)
  # Static C++ runtime: the engine runs on PCs without the VC++ redistributable, so the
  # installer needs nothing else.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
  add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endif()

add_subdirectory(protocol)

if(WIN32)
  add_subdirectory(windows/host)
  # Headless protocol client for integration / multi-device tests.
  add_executable(dm_testclient tools/testclient/main.cpp)
  target_link_libraries(dm_testclient PRIVATE dm_protocol ws2_32)
  # Stands in for adb.exe in the integration test.
  add_executable(dm_fakeadb tools/fakeadb/main.cpp)
  target_compile_definitions(dm_fakeadb PRIVATE _CRT_SECURE_NO_WARNINGS)  # getenv
endif()
