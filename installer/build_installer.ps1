<#
  Builds the Kaidan TCG installer:  dist\KaidanTCG-Setup-<version>.exe

  Steps: rebuild the game (Release) -> sign kaidan-client.exe -> compile
  installer\kaidan.iss with Inno Setup -> Inno signs the setup + uninstaller.

  Usage (from the project folder, in PowerShell):
      .\installer\build_installer.ps1                 # version from include\version.hpp
      .\installer\build_installer.ps1 -Version 0.2.0  # override it
      .\installer\build_installer.ps1 -SkipBuild      # package the current bin\ as is

  Needs Inno Setup 6 (https://jrsoftware.org/isinfo.php).

  ── Signing ──────────────────────────────────────────────────────────────────
  Without a certificate the installer still builds, just UNSIGNED (Windows
  SmartScreen will warn people who download it). Set ONE of these before
  running and every build is signed automatically:

    A) A certificate installed in Windows (OV/EV from Sectigo, SSL.com, etc.,
       on its USB token or in the certificate store):
         $env:KAIDAN_SIGN_THUMBPRINT = "<the certificate's SHA1 thumbprint>"

    B) Azure Trusted Signing (Microsoft's signing service):
         $env:KAIDAN_SIGN_DLIB     = "C:\path\to\Azure.CodeSigning.Dlib.dll"
         $env:KAIDAN_SIGN_METADATA = "C:\path\to\metadata.json"

  Optional: $env:KAIDAN_SIGN_TIMESTAMP (defaults to DigiCert's free server,
  or Microsoft's for option B). Nothing secret is stored in this script.
#>
param(
    [string]$Version = "",
    [switch]$SkipBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

# The version comes from include/version.hpp (the one place it is written)
# unless one is passed in.
if (-not $Version) {
    $m = Select-String -Path "include\version.hpp" -Pattern '#define KAIDAN_VER_STR\s+"([^"]+)"'
    if (-not $m) { throw "Could not read KAIDAN_VER_STR from include\version.hpp" }
    $Version = $m.Matches[0].Groups[1].Value
}
Write-Host "== Kaidan TCG $Version" -ForegroundColor Cyan

function Find-Tool([string[]]$candidates) {
    foreach ($c in $candidates) { if ($c -and (Test-Path $c)) { return (Resolve-Path $c).Path } }
    return $null
}

# ── 1. The game itself ───────────────────────────────────────────────────────
if (-not $SkipBuild) {
    if (Get-Process -Name "kaidan-client" -ErrorAction SilentlyContinue) {
        throw "Kaidan is running - close the game first (the build can't replace the exe while it runs)."
    }
    Write-Host "== Building the game (Release)" -ForegroundColor Cyan
    cmake --build build --config Release
    if ($LASTEXITCODE -ne 0) { throw "Game build failed." }
}
if (-not (Test-Path "bin\kaidan-client.exe")) { throw "bin\kaidan-client.exe not found." }

# ── 2. Signing setup ─────────────────────────────────────────────────────────
$signtool = Find-Tool @(
    (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName)
)
# The signtool arguments, as a list (no hand-made quoting).
$signList = $null
if ($env:KAIDAN_SIGN_THUMBPRINT) {
    $ts = if ($env:KAIDAN_SIGN_TIMESTAMP) { $env:KAIDAN_SIGN_TIMESTAMP } else { "http://timestamp.digicert.com" }
    $signList = @("sign", "/sha1", $env:KAIDAN_SIGN_THUMBPRINT, "/fd", "SHA256", "/tr", $ts, "/td", "SHA256")
} elseif ($env:KAIDAN_SIGN_DLIB -and $env:KAIDAN_SIGN_METADATA) {
    $ts = if ($env:KAIDAN_SIGN_TIMESTAMP) { $env:KAIDAN_SIGN_TIMESTAMP } else { "http://timestamp.acs.microsoft.com" }
    $signList = @("sign", "/v", "/fd", "SHA256", "/tr", $ts, "/td", "SHA256",
                  "/dlib", $env:KAIDAN_SIGN_DLIB, "/dmdf", $env:KAIDAN_SIGN_METADATA)
}
if ($signList -and -not $signtool) { throw "Signing is configured but signtool.exe (Windows SDK) was not found." }

if ($signList) {
    Write-Host "== Signing kaidan-client.exe" -ForegroundColor Cyan
    & $signtool @signList "bin\kaidan-client.exe"
    if ($LASTEXITCODE -ne 0) { throw "Signing kaidan-client.exe failed." }
} else {
    Write-Host "== No certificate configured: building an UNSIGNED installer" -ForegroundColor Yellow
}

# ── 3. The installer ─────────────────────────────────────────────────────────
$iscc = Find-Tool @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
if (-not $iscc) { throw "Inno Setup 6 not found. Install it from https://jrsoftware.org/isinfo.php" }

$isccArgs = @("/Q", "/DAppVersion=$Version")
if ($signList) {
    # Inno runs this for the setup and the uninstaller. In Inno's tool line $q
    # is a quote and $f the (already quoted) file to sign.
    $q = '$q'
    $parts = @("$q$signtool$q") + ($signList | ForEach-Object { if ($_ -match '\s') { "$q$_$q" } else { $_ } })
    $isccArgs += "/DUseSignTool"
    $isccArgs += ("/Skaidan=" + ($parts -join " ") + ' $f')
}
$isccArgs += "installer\kaidan.iss"

Write-Host "== Compiling the installer (this takes a few minutes: ~850 MB of content)" -ForegroundColor Cyan
& $iscc @isccArgs
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed." }

$out = Join-Path $root "dist\KaidanTCG-Setup-$Version.exe"
$mb = [math]::Round((Get-Item $out).Length / 1MB, 1)
Write-Host "== Done: $out ($mb MB)" -ForegroundColor Green
if ($signList) {
    & $signtool verify /pa $out | Out-Null
    if ($LASTEXITCODE -eq 0) { Write-Host "   Signature verified." -ForegroundColor Green }
    else { Write-Host "   WARNING: signature did not verify." -ForegroundColor Red }
}
