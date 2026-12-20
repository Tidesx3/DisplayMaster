<p align="center">
  <a href="https://github.com/Tidesx3/DisplayMaster/releases/latest"><img src="docs/images/hero.png" alt="DisplayMaster: your Android tablet or phone as a second screen for Windows"></a>
</p>

<p align="center">
  <a href="https://github.com/Tidesx3/DisplayMaster/releases/latest"><img src="https://img.shields.io/github/v/release/Tidesx3/DisplayMaster?style=for-the-badge&label=Download%20for%20Windows&color=3B6BFF" alt="Download for Windows"></a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?style=flat-square" alt="Windows 10 and 11">
  <img src="https://img.shields.io/badge/Android-7%2B-3DDC84?style=flat-square" alt="Android 7 or newer">
  <a href="https://github.com/Tidesx3/DisplayMaster/releases"><img src="https://img.shields.io/github/downloads/Tidesx3/DisplayMaster/total?style=flat-square&color=00BFA5" alt="Downloads"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Tidesx3/DisplayMaster?style=flat-square&color=8FA8FF" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#features">Features</a> •
  <a href="#get-started">Get started</a> •
  <a href="docs/guide.md">User guide</a> •
  <a href="#questions">Questions</a> •
  <a href="#contributing">Contributing</a>
</p>

**DisplayMaster turns your Android tablet or phone into a second screen for your Windows PC.**
Extend your desktop or mirror it, over USB or Wi-Fi, and draw on it with pen pressure and tilt.
It's free and open source, with no account and no ads.

> [!NOTE]
> **Disclaimer:** This project is primarily built with the help of AI.

## Features

<table>
  <tr>
    <td width="50%" valign="top">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/images/pen-dark.png">
        <img src="docs/images/pen-light.png" alt="Pen settings with an adjustable pressure curve">
      </picture>
      <h3>✍️ Draw with your pen</h3>
      Pressure, tilt, hover, side button and eraser work in Photoshop, Krita, Clip Studio Paint, OneNote and other Windows Ink apps. Rest your palm on the screen, and set the pressure the way you like it.
    </td>
    <td width="50%" valign="top">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/images/connection-dark.png">
        <img src="docs/images/connection-light.png" alt="Connection page with USB, Wi-Fi and a QR code for the Android app">
      </picture>
      <h3>🔌 Plug in, or go wireless</h3>
      Over USB, the PC installs the Android app and connects by itself. Over Wi-Fi, your device finds the PC, and a QR code gets you the app.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/quick-panel.png" alt="A tablet as second screen with the shortcut bar on the left and the quick panel on the right">
      <h3>🎛️ Everything one swipe away</h3>
      Swipe in from the right to switch between extend and mirror, pull over a window or open the keyboard. The shortcut bar on the left has undo, Ctrl, brush size and zoom.
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/android-app.png" alt="The Android app's start page on a tablet">
      <h3>📱 For tablets and phones</h3>
      Use your finger as touch, mouse or trackpad. Rotating or unfolding the device resizes the screen automatically.
    </td>
  </tr>
</table>

**And more:**

- 🚀 **Fast:** your graphics card (NVIDIA, AMD or Intel) encodes the video, at up to 120 Hz.
- 🖥️ **A real second monitor:** put it left, right, above or below your main screen.
- 🪟 **Move windows easily:** tap once on the device, or press <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>Win</kbd> + <kbd>→</kbd> on the PC.
- 🔒 **Private:** Wi-Fi is encrypted, off by default, and every new device needs your OK.
- 👥 **Several devices at once**, if one extra screen isn't enough.
- 🌍 **12 languages:** English, German, Spanish, Portuguese (Brazil), French, Italian, Polish, Russian, Turkish, Japanese, Korean and Simplified Chinese.

## Get started

**1. Install it on your PC.** [Download the latest version](https://github.com/Tidesx3/DisplayMaster/releases/latest) and run `DisplayMaster-Setup-<version>.exe`. It includes the Android app.

**2. Connect your device.** The first time you open DisplayMaster, a short guide takes you through it:

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/guide-dark.png">
    <img src="docs/images/guide-light.png" width="720" alt="The guide in DisplayMaster: three steps to connect a device with a USB cable">
  </picture>
</p>

In short:

| 🔌 USB (easiest) | 📶 Wi-Fi |
|---|---|
| Turn on **USB debugging** on your device ([how?](docs/guide.md#option-1-usb-easiest)) | In DisplayMaster on the PC, open **Connection** and turn on **Wi-Fi** |
| Plug it into the PC | Scan the **QR code** there to get the Android app |
| Tap **Allow** on the device | Open the app, tap your PC and compare the **6-digit code** |

**3. That's it.** Your device is now a second screen. The [user guide](docs/guide.md) shows what else it can do.

### What you need

- **PC:** Windows 11, or Windows 10 (version 1809 or newer), 64-bit
- **Device:** a phone or tablet with Android 7 or newer
- **Connection:** a USB cable that transfers data, or the same Wi-Fi network
- **Graphics card:** any. NVIDIA (driver 471.41 or newer), AMD and Intel are fastest. Without one of these, the processor does the work, at up to about 1920 × 1200 and 60 Hz.

Intel graphics support is new. [Tell us how it works for you!](https://github.com/Tidesx3/DisplayMaster/issues/new/choose)

## Questions

<details>
<summary><b>Windows warns me about the installer. Is it safe?</b></summary>
<br>

The installer isn't signed with a paid certificate, so Windows may say "Windows protected your PC". Click **More info**, then **Run anyway**. Only download it from the [Releases page](https://github.com/Tidesx3/DisplayMaster/releases).

If it says **Smart App Control** blocked it, there's no "Run anyway": Windows 11 has no exceptions for single apps. DisplayMaster then only runs with Smart App Control turned off (Windows Security > App & browser control > Smart App Control settings). That turns it off for all apps, so read [what it does](https://support.microsoft.com/windows/smart-app-control-faq-285ea03d-fa88-4d56-882e-6698afdb7003) first and decide whether that's OK for you.

During setup, Windows may also ask whether you trust **SignPath Foundation**. That's the publisher of the virtual display driver, which is needed to extend your desktop.
</details>

<details>
<summary><b>Do I have to turn on USB debugging?</b></summary>
<br>

Only for USB. Over Wi-Fi it works without. USB without debugging is planned.
</details>

<details>
<summary><b>Can others on my network see my screen?</b></summary>
<br>

No. Everything sent over Wi-Fi is encrypted, and a new device can only connect after you compare a 6-digit code and allow it on the PC. Wi-Fi is off until you turn it on.
</details>

<details>
<summary><b>Does it work with an iPad or a Mac?</b></summary>
<br>

No, only with Android devices and Windows PCs.
</details>

<details>
<summary><b>My device doesn't show up, or something else is wrong</b></summary>
<br>

The guide has a [troubleshooting section](docs/guide.md#troubleshooting). If that doesn't help, [open an issue](https://github.com/Tidesx3/DisplayMaster/issues/new/choose) and attach your logs. **Settings → Report a problem** in the PC app does both for you.
</details>

## Coming soon

- Connecting over USB **without** USB debugging
- Wintab driver support and pen button remapping

## Contributing

Everyone can help, not only programmers:

- 🐛 **Found a bug or have an idea?** [Open an issue](https://github.com/Tidesx3/DisplayMaster/issues/new/choose).
- 🌍 **Speak another language?** Translate the [PC app](windows/ui/DisplayMaster.App/Strings/en-US/Resources.resw), the [Android app](android/app/src/main/res/values/strings.xml) and the [installer](windows/installer/lang/en.isl).
- 🛠️ **Want to build it yourself?** See [Developing DisplayMaster](docs/development.md).

Thanks to [everyone who has contributed](https://github.com/Tidesx3/DisplayMaster/graphs/contributors)! If you like DisplayMaster, a ⭐ helps others find it.

## License

[MIT](LICENSE). Third-party code keeps its own licenses (see [`third_party/`](third_party/)).
