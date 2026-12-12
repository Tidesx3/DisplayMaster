; DisplayMaster's own installer texts: English.
; Inno Setup's standard texts (buttons, pages, uninstall) come from the compiler's Default.isl or
; Languages\<Language>.isl; see [Languages] in ..\DisplayMaster.iss. [Messages] replaces some of them.
;
; Adding a language:
;   1. Copy this file to lang\<code>.isl (for example fr.isl) and translate the text after
;      each "=". Keep the names before "=", [name/ver], %n (new line) and the "..." endings.
;      Save as UTF-8.
;   2. Add a line to [Languages] in DisplayMaster.iss that pairs Inno Setup's translation
;      (compiler:Languages\<Language>.isl) with this file.

[Messages]
WelcomeLabel1=Your tablet as a second screen
WelcomeLabel2=DisplayMaster turns an Android tablet or phone into a second screen for this PC.%n%n•  Extend or mirror the desktop%n•  Connect over USB or Wi-Fi%n•  Use pen and touch%n%nThis will install [name/ver].
WizardSelectTasks=Options
SelectTasksDesc=What should be set up?
SelectTasksLabel2=Recommended: leave both turned on.
FinishedHeadingLabel=DisplayMaster is installed
FinishedLabel=To connect a device for the first time:%n%n•  USB: turn on USB debugging on the device and plug it in. The app is installed on it automatically.%n%n•  Wi-Fi: turn on Wi-Fi connections on the Connection page in DisplayMaster, then scan the QR code there with the device.
ClickFinish=

[CustomMessages]
ComponentsGroup=Components:
TaskVdd=Install the virtual display driver (needed to extend the desktop)
TaskFirewall=Allow devices on private Wi-Fi networks to connect
ShortcutComment=Use your Android tablet or phone as a second screen
StatusInstallVdd=Installing the virtual display driver (Windows may ask you to confirm)...
StatusRegisterEngine=Registering the DisplayMaster engine...
RemoveVddQuestion=Also remove the virtual display driver?
RemoveVddHint=Keep it if other apps (for example game streaming) use virtual displays.
