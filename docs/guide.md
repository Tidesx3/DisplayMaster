# Using DisplayMaster

[← Back to the overview](../README.md)

- [Installing](#installing)
- [Connecting your device](#connecting-your-device)
- [On the device](#on-the-device)
- [On the PC](#on-the-pc)
- [Updates](#updates)
- [Tips for specific devices](#tips-for-specific-devices)
- [Troubleshooting](#troubleshooting)
- [Uninstalling](#uninstalling)

## Installing

Download `DisplayMaster-Setup-<version>.exe` from the [Releases page](https://github.com/Tidesx3/DisplayMaster/releases)
and run it. It contains the PC app, the Android app and the virtual display driver.

During setup you can choose:
- **Virtual display driver**: keep this on if you want to use the device as an extra monitor.
  Windows may ask once whether to trust its publisher (**SignPath Foundation**). Click **Install**.
- **Allow private Wi-Fi networks**: keep this on if you want to connect without a cable.

## Connecting your device

The first time you open DisplayMaster, a short guide takes you through these steps. You can open it
again at any time with **Getting started** in the menu on the left.

### Option 1: USB (easiest)

1. On your Android device, turn on **USB debugging**:
   - Open *Settings → About phone* and tap **Build number** 7 times to unlock *Developer options*
     (on Samsung: *Settings → About phone → Software information*).
   - Go to *Settings → Developer options* and turn on **USB debugging**.
   - Grayed out on a Samsung device? Turn off **Auto Blocker** first, in *Settings → Security and privacy*.
2. Open **DisplayMaster** on your PC (Start menu or tray icon).
3. Plug in your device. If it asks *"Allow USB debugging?"*, tap **Allow**.

That's it. The PC installs and opens the app on your device, and it connects by itself.

If you prefer to install or update the Android app yourself, turn off **Install the app on USB
devices** in Settings. USB and Wi-Fi connections work the same either way.

### Option 2: Wi-Fi

1. On the PC, open DisplayMaster, go to the **Connection** page and turn on **Wi-Fi connections**.
2. Don't have the app on your device yet? Scan the **QR code** on the Connection page with your
   phone's camera. It downloads the Android app directly from your PC (no internet needed).
3. Open the app on your device. Your PC appears under **On this network**.
   If it doesn't, type in the address shown on the PC.
4. **First connection only:** the PC and the device both show a **6-digit code**.
   Check that they match, click **Allow** on the PC and tap **Codes match** on the device.

From then on, the device connects without asking. You can un-pair a device anytime with
**Forget** on the Connection page.

## On the device

### The quick panel
**Swipe in from the right edge** (or press **Back**) to open the quick panel. From there you can:

- switch between **Extend** and **Mirror**
- change how your finger works: **Touch**, **Mouse** or **Trackpad**
- open the keyboard
- show the performance overlay
- disconnect

### Touch gestures (Touch mode)
| Gesture | Action |
|---|---|
| 2 fingers drag | Scroll |
| 2 fingers pinch | Zoom |
| 3 fingers swipe | Task View, show desktop, switch app |

Palm rejection is built in, so you can rest your hand while drawing.

### Drawing with a pen
- Pressure, tilt, hover, side button and eraser work in Windows Ink apps.
- Adjust the **pressure curve** (dead zone, full-pressure point, feel) in the settings, with a live preview.
- The **shortcut bar** gives you quick buttons for drawing apps: undo/redo, hold or lock
  Ctrl/Shift/Alt/Space, brush size, zoom and Esc.

## On the PC

### Moving windows to your device
- **One tap** on the device pulls over the window you last used on the PC.
- A **window picker** lists all windows, and lets you send them back.
- On the PC, press **Ctrl + Alt + Win + →** to send the active window to your device(s).

### Where the screen sits
In the device's settings on the PC you can choose whether the device is **left, right, above or
below** your main monitor, just like with a normal second monitor.

### Settings on the PC
Bitrate, frame-rate limit, resolution, video format, **Install the app on USB devices** (on by
default — turn off to manage the Android app yourself), and **Start when I sign in** (off by default).

### Tray icon
Closing or minimizing the window keeps DisplayMaster running in the tray.
To stop it completely, right-click the tray icon and choose **Quit**.

## Updates

DisplayMaster checks for new versions twice a day. When one is available, click **Update now**.
It downloads, checks and installs the update for you (one admin prompt).

The Android app comes from your PC, always in the matching version:

- **Over USB**, the PC updates it when you plug the device in.
- **Over Wi-Fi**, the app hears about the new version when you connect. When you disconnect, its home
  screen shows **Update**: your browser downloads the app from your PC, then you open the file and
  confirm. Chrome says about every app file that it might be harmful. If *Google Play Protect* asks
  about the app, let it scan it.

Apps older than 0.7.3 can't do this yet. Scan the **QR code** on the Connection page once, or plug
the device in.

## Tips for specific devices

- **Galaxy Tab S7+:** full resolution (2800×1752) at 120 Hz with S Pen pressure, tilt, hover and button.
- **Galaxy Z Fold 7:** has no pen support, so use **Trackpad** or **Mouse** mode. Folding,
  unfolding and rotating resize the screen automatically.
- **Laptops with two graphics chips (e.g. Zephyrus G14):** DisplayMaster uses the graphics chip
  that's already driving your screen, so it won't wake the power-hungry dedicated GPU unnecessarily.

## Troubleshooting

**The Android app doesn't update over Wi-Fi**
- On Samsung devices, **Auto Blocker** stops installs like this. You find it in *Settings → Security
  and privacy*. It's on by default on newer ones.
- Work and school devices may not allow it at all. Plug the device in instead, or ask its administrator.

**My device isn't detected over USB**
- Make sure **USB debugging** is on and you tapped **Allow** on the device.
- Try a different cable. Some cables only charge and can't transfer data.

**The app doesn't install over USB**
- The PC app's Devices page says why, with the steps that fit, for example when the device blocked
  it or has no free space.

**My PC doesn't show up over Wi-Fi**
- Both devices must be on the **same network**.
- In Windows, the network must be set to **Private** (not Public). DisplayMaster only allows
  Wi-Fi connections on private networks for your safety.
- Try typing the address shown on the PC's Connection page.

**An error message shows up**
Open **What you can try** right below it: the steps there fit that error.

**Something else is wrong**
In the PC app, go to **Settings → Report a problem**. This saves `DisplayMaster-logs-<date>.txt` to your
desktop and opens a filled-in report on GitHub. Drag the file into it and submit it.
The Android app has the same under **What you can try → Report on GitHub**, but the log is on the PC.
The file contains device names and IP addresses, but **no keys and nothing from your screen**.
If the app won't open at all, run `DisplayMaster.exe --export-logs` instead.

## Uninstalling

Go to **Windows Settings → Apps** and uninstall DisplayMaster. This removes everything it set up.
The virtual display driver is only removed if DisplayMaster installed it (you'll be asked).
