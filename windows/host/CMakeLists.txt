# DisplayMaster host engine (Windows).
add_library(dm_host_core STATIC
  src/core/log.cpp
  src/core/win.cpp
  src/core/config.cpp
  src/display/display_config.cpp
  src/display/virtual_display.cpp
  src/capture/dda_capture.cpp
  src/capture/video_converter.cpp
  src/capture/cursor_compositor.cpp
  src/capture/shared_capture.cpp
  src/encode/encoder_factory.cpp
  src/encode/nvenc_encoder.cpp
  src/encode/nvenc_encoder_compat.cpp
  src/encode/amf_encoder.cpp
  src/encode/mf_encoder.cpp
  src/transport/connection.cpp
  src/transport/adb.cpp
  src/transport/apk_server.cpp
  src/transport/udp_sender.cpp
  src/transport/mdns.cpp
  src/input/input_injector.cpp
  src/session/video_pipeline.cpp
  src/session/session.cpp
  src/session/host.cpp
  src/session/approval.cpp
  src/session/identity.cpp
  src/ipc/control_server.cpp
  src/setup/vdd_setup.cpp
  src/window/window_mover.cpp
)
target_include_directories(dm_host_core
  PUBLIC src
  PRIVATE ${PROJECT_SOURCE_DIR}/third_party/nvenc ${PROJECT_SOURCE_DIR}/third_party/amf/include)
target_link_libraries(dm_host_core PUBLIC dm_protocol d3d11 dxgi d3dcompiler ws2_32 iphlpapi advapi32 dnsapi shell32 ole32 setupapi newdev user32 crypt32 dwmapi version mfplat mfuuid wmcodecdspuuid delayimp)
# Media Foundation (mf_encoder.cpp) is missing on Windows N editions: load it only when used.
target_link_options(dm_host_core INTERFACE /DELAYLOAD:mfplat.dll)
# Synthetic pointer API needs the Windows 10 1809 headers.
target_compile_definitions(dm_host_core PUBLIC _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000006)
# Release version (tools\package.ps1 -Version passes it in; the app compares it for updates).
set(DM_VERSION "${PROJECT_VERSION}" CACHE STRING "DisplayMaster release version")
target_compile_definitions(dm_host_core PUBLIC DM_VERSION="${DM_VERSION}")

# GUI subsystem: started by the app or its task, the engine runs without a console window.
# main.cpp attaches to the parent console when run from a terminal (diagnostics, -v).
add_executable(DisplayMasterHost WIN32 src/main.cpp src/diagnostics.cpp host.manifest)
target_link_libraries(DisplayMasterHost PRIVATE dm_host_core)
target_link_options(DisplayMasterHost PRIVATE /ENTRY:wmainCRTStartup)

if(DM_BUILD_TESTS)
  add_executable(dm_host_tests tests/virtual_display_test.cpp tests/display_config_test.cpp tests/cursor_test.cpp tests/json_test.cpp tests/approval_test.cpp
    tests/window_mover_test.cpp tests/encoder_test.cpp tests/adb_auto_install_test.cpp tests/adb_install_test.cpp tests/version_test.cpp)
  target_link_libraries(dm_host_tests PRIVATE dm_host_core GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(dm_host_tests)
endif()
# Our manifest carries the UAC settings.
target_link_options(DisplayMasterHost PRIVATE /MANIFESTUAC:NO)
