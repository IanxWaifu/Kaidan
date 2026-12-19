<#
  Makes a complete Kaidan TCG release, ready to upload:

      dist\release-<version>\
          manifest.txt              signed list of every file + update history
          update-<version>.kpk      only what changed since the last release
          KaidanTCG-Setup-<version>.exe   the full installer, for new players

  Usage (from the project folder, in PowerShell):
      1. Raise the version in include\version.hpp
      2. .\installer\make_release.ps1 -Notes "What's new, in one line"

  Then on GitHub, in the PUBLIC releases repository (IanxWaifu/kaidan-releases):
      Releases -> Draft a new release -> tag  v<version>  -> attach all three
      files above -> Publish. Every installed game sees it on its next start.

  Needs: Python 3, Inno Setup 6, and the signing key from update_keygen.ps1
  (%USERPROFILE%\.kaidan\update-signing.key). Keep dist\releases\ — each
  release's manifest is kept there and the NEXT update is worked out from it.
#>
param(
    [string]$Notes = "",
    [switch]$SkipBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$m = Select-String -Path "include\version.hpp" -Pattern '#define KAIDAN_VER_STR\s+"([^"]+)"'
$Version = $m.Matches[0].Groups[1].Value
Write-Host "== Releasing Kaidan TCG $Version" -ForegroundColor Cyan

$keyPath = Join-Path $env:USERPROFILE ".kaidan\update-signing.key"
if (-not (Test-Path $keyPath)) { throw "No signing key at $keyPath - run installer\update_keygen.ps1 once first." }
if (Test-Path "dist\releases\$Version") { throw "Version $Version was already released. Raise it in include\version.hpp first." }

# 1. The game.
if (-not $SkipBuild) {
    if (Get-Process -Name "kaidan-client" -ErrorAction SilentlyContinue) { throw "Close the game first." }
    cmake --build build --config Release
    if ($LASTEXITCODE -ne 0) { throw "Game build failed." }
}
$exeVer = (Get-Item "bin\kaidan-client.exe").VersionInfo.ProductVersion
if ($exeVer -ne $Version) { throw "bin\kaidan-client.exe says $exeVer, version.hpp says $Version - rebuild." }

# 2. The file list and the update pack.
# "--notes=..." as ONE argument: Windows PowerShell drops an empty argument
# to a native program, so "--notes" "" reached Python as a bare --notes.
python installer\make_update.py --version $Version "--notes=$Notes"
if ($LASTEXITCODE -ne 0) { throw "make_update.py failed." }
$out = "dist\release-$Version"

# 3. Sign the file list. The game only believes a list signed with this key.
$body = [IO.File]::ReadAllBytes((Resolve-Path "$out\manifest.unsigned.txt"))
$key = [System.Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($keyPath),
           [System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
$ecdsa = New-Object System.Security.Cryptography.ECDsaCng($key)
$ecdsa.HashAlgorithm = [System.Security.Cryptography.CngAlgorithm]::Sha256
$sig = $ecdsa.SignData($body)
$signed = $body + [Text.Encoding]::ASCII.GetBytes("sig " + [Convert]::ToBase64String($sig) + "`n")
[IO.File]::WriteAllBytes((Join-Path (Resolve-Path $out) "manifest.txt"), $signed)
Remove-Item "$out\manifest.unsigned.txt"
Write-Host "== Signed manifest.txt" -ForegroundColor Green

# 4. The full installer.
& "$PSScriptRoot\build_installer.ps1" -SkipBuild
Copy-Item "dist\KaidanTCG-Setup-$Version.exe" $out

# 5. Keep this release's manifest for the next one.
New-Item -ItemType Directory -Force "dist\releases\$Version" | Out-Null
Copy-Item "$out\manifest.txt" "dist\releases\$Version\manifest.txt"

Write-Host ""
Write-Host "== Release $Version is ready in $out" -ForegroundColor Green
Get-ChildItem $out | ForEach-Object { Write-Host ("   {0,-36} {1,8:N1} MB" -f $_.Name, ($_.Length / 1MB)) }
Write-Host "Upload these to a new release tagged v$Version on github.com/IanxWaifu/kaidan-releases."
