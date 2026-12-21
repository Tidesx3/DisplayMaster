# End-to-end engine test without any Android device: starts DisplayMasterHost on a spare
# port and connects simulated devices (tools/testclient) in several configurations.
# A second engine in --test-mode (own data folder and control pipe) checks encrypted
# Wi-Fi connections: pairing codes, remembered devices and old apps being turned away.
# Usage: powershell -ExecutionPolicy Bypass -File tools\integration_test.ps1 [-Config Debug|Release]
param([string] $Config = 'Debug', [int] $Port = 47899, [int] $SecurePort = 47898)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')
$hostExe = "$root\build\windows-x64\windows\host\$Config\DisplayMasterHost.exe"
$client = "$root\build\windows-x64\$Config\dm_testclient.exe"
$fakeAdb = "$root\build\windows-x64\$Config\dm_fakeadb.exe"
foreach ($f in $hostExe, $client, $fakeAdb) { if (-not (Test-Path $f)) { throw "Build first: $f missing" } }

$failed = 0
function Check($name, [scriptblock] $test) {
    Write-Host "`n--- $name" -ForegroundColor Cyan
    try {
        & $test
        Write-Host 'ok' -ForegroundColor Green
    } catch {
        $script:failed++
        Write-Host "FAILED: $_" -ForegroundColor Red
    }
}
function Run-Client([string] $clientArgs) {
    $out = & $client @($clientArgs -split ' ') 2>&1 | Out-String
    Write-Host $out.TrimEnd()
    return @{ Output = $out; Code = $LASTEXITCODE }
}

# Waits until the engine is gone: the next one listens on the same port.
function Stop-Engine($process) {
    Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
    if (-not $process.WaitForExit(15000)) {
        $script:failed++
        Write-Host "FAILED: engine $($process.Id) still running 15 s after it was stopped" -ForegroundColor Red
    }
}

# The engine hands out the Android app from this file. A stand-in is enough for these tests.
$apk = Join-Path (Split-Path $hostExe) 'android\DisplayMaster.apk'
$madeApk = -not (Test-Path $apk)
if ($madeApk) {
    New-Item -ItemType Directory -Force (Split-Path $apk) | Out-Null
    [IO.File]::WriteAllBytes($apk, [byte[]]::new(300000))
}

# ---------------------------------------------------------------- USB-style (plain) connections
$log = Join-Path $env:TEMP 'dm-integration-host.log'
Remove-Item $log -ErrorAction SilentlyContinue
$engine = Start-Process $hostExe -ArgumentList "--port $Port --no-adb --no-input --test-frames --log `"$log`"" -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
try {
    $cases = @(
        @{ Name = 'single device, HEVC';               Args = '--clients 1 --seconds 4 --size 2800x1752 --codec hevc' },
        @{ Name = 'single device, H.264, phone size';   Args = '--clients 1 --seconds 4 --size 1080x2400 --codec h264' },
        @{ Name = 'three devices mirroring at once';    Args = '--clients 3 --seconds 5 --size 1600x1000' },
        @{ Name = 'USB device choosing encryption';     Args = '--clients 1 --seconds 3 --size 1280x800 --secure' }
    )
    foreach ($c in $cases) {
        Check $c.Name {
            $r = Run-Client "--port $Port $($c.Args)"
            if ($r.Code) { throw 'client failed' }
        }
    }
    Check 'window list; pulling a window needs extend mode' {
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1280x800 --windows"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'windows: (\d+) listed') { throw 'no window list' }
        if ($r.Output -notmatch 'pull last window: not extended') { throw 'a mirroring device must not move windows' }
    }
    Check 'same device connects again: the older session ends, the new one streams' {
        $outFile = Join-Path $env:TEMP 'dm-integration-first.txt'
        $first = Start-Process $client -ArgumentList "--port $Port --clients 1 --seconds 8 --size 1280x800 --device-id same-phone" `
            -PassThru -WindowStyle Hidden -RedirectStandardOutput $outFile
        Start-Sleep -Seconds 3
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1280x800 --device-id same-phone"
        $first.WaitForExit(15000) | Out-Null
        $firstOut = Get-Content $outFile -Raw
        Write-Host "first: $($firstOut.TrimEnd())"
        if ($r.Code) { throw 'the new connection failed' }
        if ($firstOut -notmatch 'Connected again from this device') { throw 'the older session was not ended' }
    }
    Check "a decoder that plays less than the device's screen gets a smaller picture" {
        # Galaxy Tab A7: 2000x1200 screen, its decoders stop at 1920x1088.
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 2000x1200 --codec h264 --decode-limit 1920x1088"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'PASS\s+H\.264 1812x1088') { throw 'not sent at 1812x1088' }
        if ($r.Output -notmatch 'smaller for the decoder: 1812x1088 instead of 2000x1200') { throw 'the device was not told the full size' }
        if (-not (Select-String -Path $log -Pattern 'H\.264 decoder plays at most 1920x1088 .*: sending 1812x1088 instead of 2000x1200' -Quiet)) {
            throw 'not in the log'
        }
        # Held upright, with a decoder that allows either orientation.
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1200x2000 --codec hevc --decode-limit 1920x1088,1088x1920"
        if ($r.Code) { throw 'client failed (upright)' }
        if ($r.Output -notmatch 'PASS\s+HEVC 1088x1812') { throw 'upright: not sent at 1088x1812' }
        # A picture that fits stays as it is.
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1600x1000 --codec h264 --decode-limit 1920x1088"
        if ($r.Code) { throw 'client failed (fits)' }
        if ($r.Output -notmatch 'PASS\s+H\.264 1600x1000' -or $r.Output -match 'smaller for the decoder') { throw 'a fitting picture was changed' }
    }
    Check 'the log says why each session ended' {
        Start-Sleep -Seconds 1
        $ended = @(Select-String -Path $log -Pattern 'Session \d+ \(.*\) ended' | ForEach-Object Line)
        $ended | ForEach-Object { Write-Host $_ }
        if (@($ended -match 'ended after .*: test finished$').Count -lt 4) { throw "the device's reason is missing" }
        if (@($ended -match 'ended after .*: Connected again from this device$').Count -ne 1) { throw "the PC's reason is missing" }
        if ($ended -match 'ended[^:]*:?\s*$') { throw 'a session ended without a reason' }
    }
} finally {
    Stop-Engine $engine
}

# ---------------------------------------------------------------- encoders
# The NVENC build for older drivers, forced on this (current) driver: same picture, same checks.
if (Test-Path "$env:WINDIR\System32\nvEncodeAPI64.dll") {
    $clog = Join-Path $env:TEMP 'dm-integration-compat.log'
    Remove-Item $clog -ErrorAction SilentlyContinue
    $engine = Start-Process $hostExe -ArgumentList "--port $Port --no-adb --no-input --test-frames --encoder nvenc-compat --log `"$clog`"" -PassThru -WindowStyle Hidden
    Start-Sleep -Seconds 2
    try {
        foreach ($codec in 'hevc', 'h264') {
            Check "NVENC compatibility build, $codec" {
                $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1600x1000 --codec $codec"
                if ($r.Code) { throw 'client failed' }
                if (-not (Select-String -Path $clog -Pattern 'via NVENC \(compatibility\)' -Quiet)) { throw 'not encoded by the compatibility build' }
            }
        }
    } finally {
        Stop-Engine $engine
    }
} else {
    Write-Host "`n--- NVENC compatibility build: skipped (no NVIDIA driver)" -ForegroundColor Yellow
}

# Windows' encoders, forced (Auto uses them only where NVENC/AMF can't run, e.g. Intel GPUs):
# the GPU's encoder through Media Foundation, and the CPU, which also gets a smaller picture.
$mlog = Join-Path $env:TEMP 'dm-integration-mf.log'
Remove-Item $mlog -ErrorAction SilentlyContinue
$engine = Start-Process $hostExe -ArgumentList "--port $Port --no-adb --no-input --test-frames --encoder mf --log `"$mlog`"" -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
try {
    foreach ($codec in 'hevc', 'h264') {
        Check "GPU encoder through Windows (Media Foundation), $codec" {
            $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1600x1000 --codec $codec"
            if (Select-String -Path $mlog -Pattern 'no Windows hardware' -Quiet) { Write-Host 'skipped: no Media Foundation encoder for this GPU'; return }
            if ($r.Code) { throw 'client failed' }
            if (-not (Select-String -Path $mlog -Pattern 'via Media Foundation' -Quiet)) { throw 'not encoded through Media Foundation' }
        }
    }
} finally {
    Stop-Engine $engine
}

$clog = Join-Path $env:TEMP 'dm-integration-cpu.log'
Remove-Item $clog -ErrorAction SilentlyContinue
$engine = Start-Process $hostExe -ArgumentList "--port $Port --no-adb --no-input --test-frames --encoder software --log `"$clog`"" -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
try {
    Check 'CPU encoder: H.264 even when HEVC is preferred' {
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 1280x800 --codec hevc"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'PASS\s+H\.264 1280x800') { throw 'expected H.264 at the full size' }
    }
    Check 'CPU encoder: a big screen is sent smaller, same shape' {
        $r = Run-Client "--port $Port --clients 1 --seconds 3 --size 2800x1752 --codec h264"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'PASS\s+H\.264 1918x1200') { throw 'expected 1918x1200 (2800x1752 scaled to the CPU limit)' }
    }
} finally {
    Stop-Engine $engine
}

# No encoder at all: the device is told why at once instead of after ~10 s of retries.
$nlog = Join-Path $env:TEMP 'dm-integration-noenc.log'
Remove-Item $nlog -ErrorAction SilentlyContinue
$engine = Start-Process $hostExe -ArgumentList "--port $Port --no-adb --no-input --test-frames --encoder none --log `"$nlog`"" -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
try {
    Check 'no encoder: the session ends at once and says why' {
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $r = Run-Client "--port $Port --clients 1 --seconds 10 --size 1280x800"
        $secs = $watch.Elapsed.TotalSeconds
        if (-not $r.Code) { throw 'video started without an encoder' }
        if ($r.Output -notmatch 'Could not start video: no video encoder on this PC') { throw 'no clear reason' }
        if ($secs -gt 6) { throw "took $([int]$secs) s" }
        Write-Host "ended after $([math]::Round($secs, 1)) s"
    }
} finally {
    Stop-Engine $engine
}

# ---------------------------------------------------------------- the app over USB (a stand-in for adb)
$fake = Join-Path $env:TEMP 'dm-integration-adb'
Remove-Item $fake -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory $fake | Out-Null
$tools = Join-Path (Split-Path $hostExe) 'platform-tools'
if (Test-Path $tools) { throw "$tools exists - remove it, the test needs its own adb there" }
New-Item -ItemType Directory $tools | Out-Null
Copy-Item $fakeAdb (Join-Path $tools 'adb.exe')
$version = (Select-String -Path "$root\build\windows-x64\CMakeCache.txt" -Pattern '^DM_VERSION:\w+=(.+)$').Matches[0].Groups[1].Value
function Set-Phone($name, [string[]] $text) { [IO.File]::WriteAllLines("$fake\$name", [string[]] $text) }
function Get-Calls($what) { @(Get-Content "$fake\calls.log" -ErrorAction SilentlyContinue | Where-Object { $_ -match $what }).Count }
function Wait-For($what, [int] $seconds, [scriptblock] $done) {
    $until = (Get-Date).AddSeconds($seconds)
    while (-not (& $done)) { if ((Get-Date) -gt $until) { throw "waited $seconds s for: $what" }; Start-Sleep -Milliseconds 200 }
}
function Send-Engine([string] $request) {
    $pipe = [IO.Pipes.NamedPipeClientStream]::new('.', 'DisplayMaster.Control.Test', [IO.Pipes.PipeDirection]::InOut)
    try {
        $pipe.Connect(3000)
        $pipe.ReadMode = [IO.Pipes.PipeTransmissionMode]::Message
        $bytes = [Text.Encoding]::UTF8.GetBytes($request)
        $pipe.Write($bytes, 0, $bytes.Length)
        $buffer = [byte[]]::new(65536)
        return [Text.Encoding]::UTF8.GetString($buffer, 0, $pipe.Read($buffer, 0, $buffer.Length)) | ConvertFrom-Json
    } finally { $pipe.Dispose() }
}
$ulog = Join-Path $env:TEMP 'dm-integration-usb.log'
Remove-Item $ulog -ErrorAction SilentlyContinue
$env:DM_FAKEADB = $fake
Set-Phone 'boot.txt' ''  # still starting
Set-Phone 'version.txt' '0.0.1'
Set-Phone 'becomes.txt' $version
Set-Phone 'install.txt' "cmd: Can't find service: package"
$engine = Start-Process $hostExe -ArgumentList "--port $SecurePort --no-input --test-mode --log `"$ulog`"" -PassThru -WindowStyle Hidden
try {
    Check 'USB: waits until the device has started, then updates the app, also at the second try' {
        Wait-For 'the engine to look at the device' 10 { (Get-Calls 'boot_completed') -ge 2 }
        if (Get-Calls ' install ') { throw 'installed while the device was starting' }
        Set-Phone 'boot.txt' '1'
        Wait-For 'the app to be updated and started' 20 { (Get-Calls ' install ') -eq 2 -and (Get-Calls 'am start') -eq 1 }
        Wait-For 'the device to be ready' 5 { (Send-Engine '{"cmd":"status"}').host.adb_ready -contains 'FAKE0001' }
        if ((Send-Engine '{"cmd":"status"}').app_install_error) { throw 'an error although it worked' }
    }
    Check 'USB: an install the device blocks is reported, and not tried over and over' {
        Send-Engine '{"cmd":"set_adb_auto_install","enabled":false}' | Out-Null
        Set-Phone 'version.txt' '0.0.1'
        Set-Phone 'install.txt' 'Failure [INSTALL_FAILED_USER_RESTRICTED: Install canceled by user]'
        $before = Get-Calls ' install '
        Start-Sleep -Seconds 3
        if ((Get-Calls ' install ') -ne $before) { throw 'installed although switched off' }
        Send-Engine '{"cmd":"set_adb_auto_install","enabled":true}' | Out-Null  # also for a device that's already plugged in
        Wait-For 'the error' 10 { (Send-Engine '{"cmd":"status"}').app_install_error }
        $e = (Send-Engine '{"cmd":"status"}').app_install_error
        Write-Host "$($e.device): $($e.code), $($e.detail)"
        if ($e.code -ne 'blocked' -or $e.device -ne 'Test phone') { throw 'wrong code or device' }
        if ($e.detail -match 'FAKE0001|[A-Z]:\\') { throw 'the detail names the device or a folder' }
        Start-Sleep -Seconds 7
        if ((Get-Calls ' install ') -ne $before + 1) { throw 'tried again' }
    }
    Check 'USB: the error goes away once the app is installed' {
        Send-Engine '{"cmd":"set_adb_auto_install","enabled":false}' | Out-Null
        Start-Sleep -Seconds 3
        $starts = Get-Calls 'am start'
        Send-Engine '{"cmd":"set_adb_auto_install","enabled":true}' | Out-Null
        Wait-For 'the app to be updated and started' 10 { (Get-Calls 'am start') -gt $starts }
        if ((Send-Engine '{"cmd":"status"}').app_install_error) { throw 'the error is still there' }
    }
    # Like Android, the engine goes by the build number, not the name: before 0.7.1 they were like 700.
    if ($version -notmatch '^(\d+)\.(\d+)\.(\d+)(?:-test(\d+))?$') { throw "unexpected version $version" }
    $build = [int] $Matches[1] * 1000000 + [int] $Matches[2] * 10000 + [int] $Matches[3] * 100
    if ($Matches[4]) { $build += [int] $Matches[4] - 100 }
    foreach ($phone in @{ Name = '99.0.5'; Build = 705; Replaced = $true }, @{ Name = $version; Build = 701; Replaced = $true },
                       @{ Name = $version; Build = $build; Replaced = $false }, @{ Name = '99.0.5'; Build = 99000500; Replaced = $false }) {
        Check "USB: app $($phone.Name) with build number $($phone.Build) $(if ($phone.Replaced) { 'is replaced' } else { 'stays' })" {
            Send-Engine '{"cmd":"set_adb_auto_install","enabled":false}' | Out-Null
            Start-Sleep -Seconds 3
            Set-Phone 'version.txt' $phone.Name
            Set-Phone 'build.txt' $phone.Build
            $looks = Get-Calls 'dumpsys package'; $installs = Get-Calls ' install '
            Send-Engine '{"cmd":"set_adb_auto_install","enabled":true}' | Out-Null
            Wait-For 'the engine to look at the app' 10 { (Get-Calls 'dumpsys package') -gt $looks }
            if ($phone.Replaced) { Wait-For 'the app to be replaced' 10 { (Get-Calls ' install ') -eq $installs + 1 } }
            else { Start-Sleep -Seconds 3; if ((Get-Calls ' install ') -ne $installs) { throw 'installed over a newer app' } }
        }
    }
} finally {
    Stop-Engine $engine
    Remove-Item Env:DM_FAKEADB
    Remove-Item $tools, $fake -Recurse -Force
}

# ---------------------------------------------------------------- encrypted Wi-Fi (test mode)
$data = Join-Path $env:TEMP 'DisplayMaster-test'
Remove-Item $data -Recurse -Force -ErrorAction SilentlyContinue
$slog = Join-Path $env:TEMP 'dm-integration-secure.log'
Remove-Item $slog -ErrorAction SilentlyContinue
$engine = Start-Process $hostExe -ArgumentList "--port $SecurePort --no-adb --no-input --test-mode --log `"$slog`"" -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
$key = '7f' * 32  # fixed device key: the second connection must be recognized
try {
    Check 'Wi-Fi: new device pairs, both sides show the same code' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 3 --secure --key $key"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'pairing code (\d{3} \d{3})') { throw 'client did not report a pairing code' }
        $code = $Matches[1]
        if ($r.Output -match 'already paired') { throw 'new device was not asked to pair' }
        $engineCodes = Select-String -Path $slog -Pattern 'approved pairing code (\d{3} \d{3})' | ForEach-Object { $_.Matches[0].Groups[1].Value }
        if ($engineCodes -notcontains $code) { throw "engine code(s) '$engineCodes' != device code '$code'" }
        Write-Host "codes match: $code"
    }
    Check 'Wi-Fi: paired device reconnects without approval' {
        $before = @(Select-String -Path $slog -Pattern 'approved pairing code').Count
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 3 --secure --key $key"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'already paired') { throw 'paired device was asked again' }
        $after = @(Select-String -Path $slog -Pattern 'approved pairing code').Count
        if ($after -ne $before) { throw 'engine approved again' }
    }
    Check 'Wi-Fi: video over UDP' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 3 --secure --key $key --udp"
        if ($r.Code) { throw 'client failed' }
    }
    Check 'Wi-Fi: UDP with 10 % packet loss (parity repairs, keyframes recover)' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 5 --secure --key $key --udp --loss 10"
        if ($r.Code) { throw 'client failed' }
    }
    Check 'Wi-Fi: lost frames repaired by recovery frames, not keyframes (HEVC)' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 8 --secure --key $key --udp --loss 15 --codec hevc"
        if ($r.Code) { throw 'client failed' }
        if ($r.Output -notmatch 'repaired by (\d+) recovery frames') { throw 'no repair summary' }
        if ([int]$Matches[1] -eq 0) { throw 'no recovery frames (NVENC only; an AMD PC falls back to keyframes)' }
    }
    Check 'Wi-Fi: UDP blocked -> falls back to TCP' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 5 --secure --key $key --udp --udp-blocked"
        if ($r.Code) { throw 'client failed' }
    }
    Check 'Wi-Fi: an outdated app hears about the PC''s version and can download it' {
        $old = Run-Client "--port $SecurePort --clients 1 --seconds 1 --secure --key $key --app-version 0.0.1"
        $new = Run-Client "--port $SecurePort --clients 1 --seconds 1 --secure --key $key --app-version 0.0.1 --offers-updates"
        if ($old.Code -or $new.Code) { throw 'client failed' }
        if ($new.Output -notmatch 'the PC has app version \d+\.\d+') { throw 'the PC did not name its app version' }
        if (-not (Select-String -Path $slog -Pattern 'older than this PC.*update it with the QR code' -Quiet)) { throw 'no hint for an app that does not offer updates' }
        if (-not (Select-String -Path $slog -Pattern 'older than this PC.*it offers the update' -Quiet)) { throw 'the log does not say that the app offers the update' }
        # The link names the version (some browsers name the file after it); the QR code shows it.
        $link = (Send-Engine '{"cmd":"status"}').host.apk_path
        if ($link -notmatch '^/DisplayMaster-\d+\.\d+[^/]*\.apk$') { throw "no version in the link: '$link'" }
        $web = [Net.WebClient]::new()
        $got = $web.DownloadData("http://127.0.0.1:$SecurePort$link").Length
        if ($got -ne (Get-Item $apk).Length) { throw "downloaded $got bytes" }
        $name = $web.ResponseHeaders['Content-Disposition']
        if ($name -notmatch [regex]::Escape("filename=`"$($link.Substring(1))`"")) { throw "file name '$name' is not the link's" }
        Write-Host "downloaded $got bytes from $link, $name"
    }
    Check 'Wi-Fi: older app links are sent on to the current one' {
        # Apps and QR codes up to 0.7.1 use /DisplayMaster.apk; an app may hold an earlier version's link.
        $link = (Send-Engine '{"cmd":"status"}').host.apk_path
        foreach ($old in '/DisplayMaster.apk', '/DisplayMaster-0.0.1.apk') {
            foreach ($method in 'HEAD', 'GET') {  # HEAD: the update check of apps up to 0.7.1
                $req = [Net.HttpWebRequest]::Create("http://127.0.0.1:$SecurePort$old")
                $req.Method = $method
                $req.AllowAutoRedirect = $false
                $res = $req.GetResponse()
                try {
                    if ([int]$res.StatusCode -ne 302 -or $res.Headers['Location'] -ne $link) {
                        throw "$method $old -> $([int]$res.StatusCode) $($res.Headers['Location'])"
                    }
                } finally { $res.Close() }
            }
        }
        $web = [Net.WebClient]::new()
        $got = $web.DownloadData("http://127.0.0.1:$SecurePort/DisplayMaster.apk").Length  # follows the link
        if ($got -ne (Get-Item $apk).Length) { throw "downloaded $got bytes through the old link" }
        try {
            $null = $web.DownloadData("http://127.0.0.1:$SecurePort/favicon.ico")
            throw 'an unknown link was answered'
        } catch [Net.WebException] {
            if ([int]$_.Exception.Response.StatusCode -ne 404) { throw }
        }
        Write-Host "old links -> $link"
    }
    Check 'Wi-Fi: app without encryption is told to update' {
        $r = Run-Client "--port $SecurePort --clients 1 --seconds 2"
        if (-not $r.Code) { throw 'plain connection was accepted' }
        if ($r.Output -notmatch 'Update the DisplayMaster app') { throw 'no update hint' }
    }
} finally {
    Stop-Engine $engine
    Remove-Item $data -Recurse -Force -ErrorAction SilentlyContinue
    if ($madeApk) { Remove-Item $apk }
}

if ($failed) { Write-Host "`n$failed case(s) failed - engine logs: $log, $slog" -ForegroundColor Red; exit 1 }
Write-Host "`nAll integration cases passed." -ForegroundColor Green
exit 0  # not the last client's exit code (several cases expect a refusal)
