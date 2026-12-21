# Developing DisplayMaster

[← Back to the overview](../README.md)

Building, testing and how it all fits together. More: [control API](control-api.md), [Android app signing](android-signing.md).

## How it works

```
 Windows PC                                              Android device
 ┌───────────────────────────────────────────┐          ┌──────────────────────────────┐
 │ DisplayMaster (WinUI 3 tray + settings)    │          │ DisplayMaster app (Compose)  │
 │        │ named pipe (JSON)                 │          │   pen/touch/keys ─┐          │
 │ DisplayMasterHost.exe (C++20 engine)       │  USB     │                   ▼          │
 │  virtual monitor (VDD) → DXGI capture      │ (adb) or │  C++ client ─► MediaCodec    │
 │  → cursor + scale/convert (D3D11) → NVENC/ │◄──Wi-Fi─►│  (low-latency) ─► Surface    │
 │    AMF encode ─► framed protocol ─────────►│          │                              │
 │  ◄─ Synthetic Pointer / SendInput injection│          │                              │
 └───────────────────────────────────────────┘          └──────────────────────────────┘
```

The engine runs elevated and windowless through an on-demand scheduled task
(`\DisplayMaster\Engine`), so pen/touch input reaches admin apps without UAC prompts.
It starts with the app and stops on *Quit*.

## Repository

| Path | What |
|---|---|
| `protocol/` | Shared C++ wire protocol, input math (pen tilt, mapping, letterboxing), keymap. Built for MSVC *and* the Android NDK. |
| `windows/host/` | C++ engine: virtual display control, capture, encoders, transports, input injection, control API. |
| `windows/ui/DisplayMaster.App/` | WinUI 3 app: tray icon, device cards with live stats, connection settings, Wi-Fi device approval. |
| `android/` | Android app: Kotlin/Compose UI + NDK core (decoder, network client). |
| `tools/` | Icon generator, window screenshot helper, packaging. |
| `third_party/` | Vendored MIT headers: NVIDIA `nvEncodeAPI.h` (13.1, and 11.1 in `nvenc/v11` from FFmpeg's nv-codec-headers), AMD AMF. |

## Building

**Windows engine (C++)** requires Visual Studio 2022 with the C++ workload.
```
cmake --preset windows-x64
cmake --build --preset release
```
Output: `build/windows-x64/windows/host/Release/DisplayMasterHost.exe`

**Windows app (C# / WinUI 3)** requires the .NET 10 SDK.
```
cd windows/ui/DisplayMaster.App
dotnet build -c Release -p:Platform=x64
```
In a dev checkout the app finds and starts the engine from the CMake output folder.

**Android app** requires JDK 17+ and the Android SDK (Gradle installs the NDK).
```
cd android
gradlew assembleDebug          # app/build/outputs/apk/debug/app-debug.apk
```
minSdk 24 (Android 7). Native libraries are 16 KB page aligned.

## Testing
```
ctest --preset debug
build\windows-x64\protocol\tests\Debug\dm_protocol_tests.exe    # wire format, pen math, keymap
build\windows-x64\windows\host\Debug\dm_host_tests.exe          # VDD config, cursor rendering (WARP), JSON, approvals
powershell -File tools\integration_test.ps1                     # engine + simulated devices, incl. 3 at once
```
`dm_testclient` connects any number of simulated devices to a running engine and checks
handshake, keyframes, bitstream format and keyframe-on-request.

## Packaging
```
powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Version 0.1.0
# -> dist\DisplayMaster-Setup-0.1.0.exe   (needs Inno Setup 7: winget install JrSoftware.InnoSetup)
powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Version 0.2.0 -Publish
# also creates GitHub release v0.2.0 -> installed apps offer the update
```
`-Version` sets the engine, PC app and Android app versions alike (see below). The Android app is signed with
the project's release keys, which only the maintainer has ([android-signing.md](android-signing.md));
without them, add `-SkipAndroid`.

### Version numbers
| | Version | Android build number |
|---|---|---|
| Release | `0.7.1` | 70100 |
| First test build after it | `0.7.2-test1` | 70101 |
| Second test build | `0.7.2-test2` | 70102 |
| The release they lead up to | `0.7.2` | 70200 |

A build that doesn't go to GitHub is a test build: name it after the next release and count up, up
to `-test99`. Give every installer somebody gets its own number. Releases then have no gaps, logs and
bug reports say which build they come from, and the release counts as newer than all of its test
builds, so PCs and devices with a test build are offered it like everybody else.

`package.ps1` doesn't publish test builds, and the PC app ignores them on GitHub. If the next release
gets a higher number after all (`0.8.0`), that works too; a lower one doesn't.

The order is implemented in four places: `version.h` (engine), `ProductVersion.cs` (PC app),
`AppUpdater.kt` (Android app) and `build.gradle.kts` (Android build number).

Silent install: `DisplayMaster-Setup-<version>.exe /VERYSILENT /TASKS="vdd,firewall"`
Silent uninstall: `unins000.exe /VERYSILENT`

## Engine command line
The engine has no console window; in PowerShell, pipe into `Out-Host`.
```
DisplayMasterHost.exe --list-monitors | Out-Host   # all monitors incl. virtual ones
DisplayMasterHost.exe --probe-encoders             # which GPU encodes which codec, with timings
DisplayMasterHost.exe --selftest 5 --out x.hevc    # capture+encode the main screen, no device needed
DisplayMasterHost.exe -v --no-input                # verbose; log device input instead of injecting it
```
Other flags: `--mode extend|mirror`, `--codec h264|hevc|av1`, `--encoder nvenc|amf|mf|software` (tests: `nvenc-compat`, `none`),
`--bitrate <kbps>`, `--fps <n>`, `--scale <f>`, `--port <n>`, `--wifi`, `--no-adb`, `--no-launch`, `--log <file>`.

## Technical details
- **Video:** NVENC / AMF hardware encoding (H.264, HEVC, AV1 on RTX 40 / RDNA3), cursor
  composited on the GPU, 120 Hz with start-to-start frame pacing, one shared capture per monitor
  for multiple devices. NVENC is built twice: against the current SDK (13.1) and against SDK 11.1
  for drivers that don't support 13.1 yet; the engine picks by the driver's NVENC version.
  Where neither NVENC nor AMF can ever run (Intel graphics, a driver too old for either), Windows
  Media Foundation: the GPU's encoder through Windows, else Microsoft's H.264 encoder on the CPU,
  limited to 1920 × 1200 at 60 Hz (`windows/host/src/encode/mf_encoder.cpp`).
- **Wi-Fi transport:** UDP with adaptive Reed-Solomon loss repair and automatic TCP fallback.
  Lost frames are repaired with recovery frames (NVENC reference invalidation, HEVC/AV1),
  keyframe fallback on AMF / H.264.
- **Encryption:** Noise XX handshake (X25519, ChaCha20-Poly1305, BLAKE2b via
  [Monocypher](https://monocypher.org)), verified against the official test vectors.
  The PC key is stored DPAPI-protected in `%LOCALAPPDATA%\DisplayMaster\identity.key`.
  See `protocol/include/dm/noise.h`.
- **Keyboard:** hardware keys are sent as scancodes, so AZERTY/QWERTZ layouts work correctly.
