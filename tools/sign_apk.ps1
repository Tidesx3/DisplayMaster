# Signs the Android app for release with the DisplayMaster keys (docs/android-signing.md):
#   - APK Signature Scheme v2 with the ORIGINAL key (0.1.0 - 0.6.2 were signed with it), so
#     Android 7 - 8.1 keep updating the installed app;
#   - v3 with the RELEASE key plus a proof of rotation signed by the original key: Android 9+
#     accept the new key as the same app, so installed apps update without uninstalling.
# Then checks the signers against the fingerprints below: a release can't go out with another key.
#
# Usage: powershell -ExecutionPolicy Bypass -File tools\sign_apk.ps1 -Apk <in.apk> -Out <signed.apk> [-Signing <dir>]
#   -Signing  folder with signing.properties and the keys (default %USERPROFILE%\DisplayMaster-signing)
param(
    [Parameter(Mandatory)] [string] $Apk,
    [Parameter(Mandatory)] [string] $Out,
    [string] $Signing = (Join-Path $env:USERPROFILE 'DisplayMaster-signing')
)
$ErrorActionPreference = 'Stop'

# Certificate fingerprints (SHA-256). Public: every APK carries its certificates.
$OriginalCert = '829f7701fc776996eebe7ab6e37873597e61f20d5fb616c728a8d5b9a58b3227'  # CN=Android Debug (0.1.0 - 0.6.2)
$ReleaseCert = 'e24bf545359c982e98dc90e08cf6562e373426ddb9157cda8377e3446dc47a39'   # CN=DisplayMaster

$propsFile = Join-Path $Signing 'signing.properties'
if (-not (Test-Path $propsFile)) {
    throw "No signing keys in $Signing (signing.properties) - see docs\android-signing.md"
}
$props = @{}
foreach ($line in Get-Content $propsFile) {
    if ($line -match '^\s*([\w.]+)\s*=\s*(.*?)\s*$') { $props[$Matches[1]] = $Matches[2] }
}
function Prop($name) {
    if (-not $props[$name]) { throw "$propsFile has no $name" }
    return $props[$name]
}
function SigningFile($name) {
    $path = Join-Path $Signing (Prop $name)
    if (-not (Test-Path $path)) { throw "missing $path" }
    return $path
}

function Find-Apksigner {
    $sdks = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT)
    $local = Join-Path $PSScriptRoot '..\android\local.properties'
    if (Test-Path $local) {
        $dir = Select-String -Path $local -Pattern '^sdk\.dir=(.*)$' | Select-Object -First 1
        if ($dir) { $sdks += ($dir.Matches[0].Groups[1].Value -replace '\\(.)', '$1') }  # unescape C\:\\...
    }
    $sdks += "$env:LOCALAPPDATA\Android\Sdk"
    foreach ($sdk in $sdks | Where-Object { $_ -and (Test-Path "$_\build-tools") }) {
        $newest = Get-ChildItem "$sdk\build-tools" -Directory |
            Where-Object { (Test-Path "$($_.FullName)\apksigner.bat") -and ($_.Name -as [version]) } |
            Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
        if ($newest) { return "$($newest.FullName)\apksigner.bat" }
    }
    throw 'apksigner not found - install Android SDK build-tools (Android Studio > SDK Manager)'
}

$apksigner = Find-Apksigner
$env:DM_SIGN_ORIGINAL_PASS = Prop 'legacy.password'
$env:DM_SIGN_RELEASE_PASS = Prop 'release.password'
try {
    # --rotation-min-sdk-version 28: the release key applies from Android 9 (the default, 33,
    # would leave Android 9 - 12 on the original key).
    & $apksigner sign `
        --ks (SigningFile 'legacy.keystore') --ks-key-alias (Prop 'legacy.alias') --ks-pass env:DM_SIGN_ORIGINAL_PASS `
        --next-signer `
        --ks (SigningFile 'release.keystore') --ks-key-alias (Prop 'release.alias') --ks-pass env:DM_SIGN_RELEASE_PASS `
        --lineage (SigningFile 'lineage') --rotation-min-sdk-version 28 --v4-signing-enabled false `
        --out $Out $Apk
    if ($LASTEXITCODE) { throw 'apksigner sign failed' }
} finally {
    Remove-Item env:DM_SIGN_ORIGINAL_PASS, env:DM_SIGN_RELEASE_PASS -ErrorAction SilentlyContinue
}

# What each Android version checks (apksigner prints only the signer that applies), and the proof.
function Check($what, [string[]] $arguments, $expect) {
    $report = (& $apksigner @arguments 2>&1) -join "`n"
    if ($LASTEXITCODE -or -not $report.Contains($expect)) {
        throw "signed APK is wrong for $what - expected '$expect':`n$report"
    }
}
Check 'Android 7 - 8.1' @('verify', '--print-certs', '--max-sdk-version', '27', $Out) "V2 Signer: certificate SHA-256 digest: $OriginalCert"
Check 'Android 9+' @('verify', '--print-certs', '--min-sdk-version', '28', $Out) "V3.0 Signer: certificate SHA-256 digest: $ReleaseCert"
Check 'the proof of rotation' @('lineage', '--in', $Out, '--print-certs') "Signer #1 in lineage certificate SHA-256 digest: $OriginalCert"
Write-Host 'Signed: original key (Android 7 - 8.1) and release key with proof of rotation (Android 9+)'
