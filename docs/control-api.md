# Engine control API

`DisplayMasterHost.exe` exposes a local control channel for the DisplayMaster app:

* Named pipe `\\.\pipe\DisplayMaster.Control`, **message mode**, one JSON request → one JSON response.
* ACL: SYSTEM and Administrators full access, interactive users read/write — the engine may run
  elevated while the app doesn't.
* Implementation: `windows/host/src/ipc/control_server.cpp`, handlers in `windows/host/src/session/host.cpp`.

## Requests

| Request | Response |
|---|---|
| `{"cmd":"status"}` | Full status (below) |
| `{"cmd":"disconnect","id":N}` | `{"ok":true}` — ends session N, the device is told why |
| `{"cmd":"set_wifi","enabled":true}` | `{"ok":true}` — rebinds the listener (0.0.0.0 vs 127.0.0.1), toggles mDNS, persists the choice |
| `{"cmd":"approve","id":N,"allow":true,"remember":true}` | `{"ok":true}` or `{"ok":false,"error":"no such request"}` |
| `{"cmd":"forget_device","device_id":"…"}` | `{"ok":true}` |
| `{"cmd":"set_window_hotkey","enabled":true}` | `{"ok":true}` or `{"ok":false,"error":"shortcut in use by another app"}` — Ctrl+Alt+Win+→ sends the active window to the extending devices in turn, then back; persisted |
| `{"cmd":"set_adb_auto_install","enabled":true}` | `{"ok":true}` — whether the bundled Android app is installed/updated when a USB device is plugged in; persisted |
| `{"cmd":"shutdown"}` | `{"ok":true}`, then the engine exits |

Unknown commands return `{"ok":false,"error":"unknown command"}`.

## Status

```json
{
  "ok": true, "version": "0.1.0",
  "host": {
    "name": "MICHI-PC", "port": 47800, "wifi": false, "elevated": true,
    "vdd": true, "adb": true,
    "window_hotkey": true, "window_hotkey_active": true,
    "adb_auto_install": true,
    "addresses": ["192.168.0.101"],
    "adb_ready": ["R52R30ABCDE"], "adb_unauthorized": []
  },
  "pending": [ {"id": 3, "name": "Galaxy Z Fold7", "model": "samsung SM-F966B", "address": "192.168.0.23:50122", "code": "482 913"} ],
  "trusted": [ {"device_id": "3f9c…e1a0 (the device's public key, hex)", "name": "Galaxy Z Fold7"} ],
  "sessions": [ {
    "id": 1, "name": "Galaxy Tab S7+", "model": "samsung SM-T970", "transport": "usb",
    "streaming": true, "mode": "extend", "codec": "HEVC",
    "width": 2800, "height": 1752, "fps": 120, "bitrate_kbps": 70000,
    "encoder": "AMF", "gpu": "AMD Radeon 780M Graphics", "monitor": "\\\\.\\DISPLAY3", "pen": true,
    "sent_fps": 119.6, "mbps": 41.2, "encode_ms": 3.1, "decode_ms": 4.4, "dropped": 0,
    "rect": {"x": 2880, "y": 0, "w": 2800, "h": 1752},
    "app_version": "0.7.3", "app_outdated": false
  } ]
}
```

Sessions appear only after the handshake (and, for new Wi-Fi devices, approval) completed.
`encoder` is `NVENC`, `NVENC (compatibility)`, `AMF`, `Media Foundation (<Windows' name for the
GPU's encoder>)` or `Software (CPU)` (no GPU encoder; the app words that one itself).
Live numbers (`sent_fps`, `mbps`, `encode_ms`, `decode_ms`) update once per second.

When a device couldn't get video because no encoder works on this PC's GPU, the status also has
(until a device streams again; a new error gets a new `id`):

```json
"video_error": {"id": 1, "device": "Galaxy S23 FE", "gpu": "NVIDIA GeForce GT 730",
                "code": "driver_too_old", "detail": "NVIDIA driver supports NVENC API 9.0, 11.1 or newer is needed (NVIDIA driver 471.41 or newer)"}
```

`code` is `driver_too_old` (NVIDIA driver older than NVENC API 11.1) or `no_encoder`; `detail` is
English and technical. Since the CPU encoder can take over, this only happens when Windows can't
encode either (Windows N without the Media Feature Pack).

When the app couldn't be installed or updated on a USB device (until it worked on that device; a new
error gets a new `id`):

```json
"app_install_error": {"id": 1, "device": "Galaxy Tab S7+", "code": "blocked",
                      "detail": "Failure [INSTALL_FAILED_USER_RESTRICTED: Install canceled by user]"}
```

`code` is `blocked`, `no_answer` (nobody answered the question on the device), `other_key` (a copy of
the app that was signed with another key), `storage`, `old_android` or `failed`; `detail` is English
and technical, without serial numbers or paths.
