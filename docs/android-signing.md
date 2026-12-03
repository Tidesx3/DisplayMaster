# Android app signing

Android only installs an update when it's signed with the same key as the installed app. Lose the
key, and no update can reach existing installs: every user would have to uninstall the app (losing
its pairings and settings) and install it again.

## The keys

0.1.0 – 0.6.2 were signed with a development ("debug") key. From 0.6.3 on, releases are signed
with a dedicated release key, and existing installs move to it without noticing:

| Android | Checks | Signed with |
|---|---|---|
| 7 – 8.1 (API 24 – 27) | APK Signature Scheme v2 | the **original** key |
| 9+ (API 28+) | APK Signature Scheme v3 | the **release** key, plus a *proof of rotation* signed by the original key |

The proof tells Android 9+ that the release key replaces the original one, so the update is
accepted and the app keeps its data. Android 7 – 8.1 don't know about rotation and keep checking the
original key. **Both keys are needed for every release** as long as the app supports Android 8.1 or
older (`minSdk` below 28).

| Key | Certificate | SHA-256 |
|---|---|---|
| Original | `CN=Android Debug` | `829f7701fc776996eebe7ab6e37873597e61f20d5fb616c728a8d5b9a58b3227` |
| Release | `CN=DisplayMaster` | `e24bf545359c982e98dc90e08cf6562e373426ddb9157cda8377e3446dc47a39` |

The fingerprints are public (every APK carries its certificates). `tools/sign_apk.ps1` checks every
release against them.

## The signing folder

The keys live outside the repository, by default in `%USERPROFILE%\DisplayMaster-signing`:

| File | What |
|---|---|
| `release.p12` | release key (RSA 4096, valid until 2056) |
| `legacy-debug.keystore` | the original key |
| `lineage.bin` | the proof of rotation |
| `signing.properties` | file names, aliases and passwords for `tools/sign_apk.ps1` |

**Back up the whole folder** in two places that don't depend on this PC (for example an encrypted
USB stick and a password manager that stores files). Never commit it: `.gitignore` excludes key
files as a safety net, and nobody else should get a copy.

## Building a release

`tools/package.ps1` builds the APK with Gradle (signed with your debug key), then
`tools/sign_apk.ps1` re-signs it with both keys and checks the result. On another PC, copy the
signing folder there and pass `-Signing <folder>` if it isn't in the default place.

Without the keys, `package.ps1 -SkipAndroid` builds everything except the Android app. Plain Gradle
builds (`gradlew assembleRelease`) are signed with your own debug key: fine for testing on your
devices, but they can't update an app installed from a release (uninstall it first). The engine logs
that case as "signed with another key".

## Checking an APK

```
apksigner verify --print-certs --max-sdk-version 27 DisplayMaster.apk   # original key
apksigner verify --print-certs --min-sdk-version 28 DisplayMaster.apk   # release key
apksigner lineage --in DisplayMaster.apk --print-certs                   # the proof
```

Tested on an Android 17 emulator: 0.6.2 (original key) updated in place to an APK signed by
`sign_apk.ps1`; the same APK signed with only the release key was refused
(`INSTALL_FAILED_UPDATE_INCOMPATIBLE`).
