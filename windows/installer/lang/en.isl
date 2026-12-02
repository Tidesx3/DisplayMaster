; DisplayMaster's own installer texts: English.
; Inno Setup's standard texts (buttons, pages, license, uninstall) come from the compiler's
; Default.isl or Languages\<Language>.isl; see [Languages] in ..\DisplayMaster.iss.
;
; Adding a language:
;   1. Copy this file to lang\<code>.isl (for example zh_CN.isl) and translate the text after
;      each "=". Keep the names before "=" and the "..." endings. Save as UTF-8.
;   2. Add a line to [Languages] in DisplayMaster.iss that pairs Inno Setup's translation
;      (compiler:Languages\<Language>.isl) with this file.

[CustomMessages]
ComponentsGroup=Components:
TaskVdd=Install the virtual display driver (needed to extend the desktop)
TaskFirewall=Allow devices on private Wi-Fi networks to connect
ShortcutComment=Use your Android tablet or phone as a second screen
StatusInstallVdd=Installing the virtual display driver (Windows may ask you to confirm)...
StatusRegisterEngine=Registering the DisplayMaster engine...
RemoveVddQuestion=Also remove the virtual display driver?
RemoveVddHint=Keep it if other apps (for example game streaming) use virtual displays.
