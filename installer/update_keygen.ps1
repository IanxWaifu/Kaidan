<#
  Creates the update-signing key — ONCE, ever.

  Every update the game downloads must carry a signature made with this key,
  and the game refuses anything else. That is what stops a tampered download
  (or a hijacked download page) from installing itself on players' PCs.

  The PRIVATE key is written to   %USERPROFILE%\.kaidan\update-signing.key
  — outside the project, so it is never committed or uploaded. Back it up
  somewhere safe (a USB stick, a password manager). If it is lost, already
  installed copies of the game can never be updated again; they would need
  the full installer once, from a build with a new key.

  The PUBLIC key is printed as a C++ line to paste into src/updater.cpp
  (kUpdatePublicKey). Run with -Force to replace an existing key (don't,
  unless you mean it).
#>
param([switch]$Force)
$ErrorActionPreference = "Stop"
$dir = Join-Path $env:USERPROFILE ".kaidan"
$keyPath = Join-Path $dir "update-signing.key"
if ((Test-Path $keyPath) -and -not $Force) {
    throw "A signing key already exists at $keyPath. Keep using it (use -Force only to replace it on purpose)."
}
New-Item -ItemType Directory -Force $dir | Out-Null

$params = New-Object System.Security.Cryptography.CngKeyCreationParameters
$params.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
$key = [System.Security.Cryptography.CngKey]::Create(
    [System.Security.Cryptography.CngAlgorithm]::ECDsaP256, $null, $params)
$priv = $key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
$pub  = $key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
[IO.File]::WriteAllBytes($keyPath, $priv)

$hex = ($pub | ForEach-Object { "0x{0:X2}" -f $_ }) -join ","
Write-Host "Private key saved to $keyPath  (BACK IT UP)" -ForegroundColor Green
Write-Host "Public key for src/updater.cpp:" -ForegroundColor Cyan
Write-Host "static const unsigned char kUpdatePublicKey[] = { $hex };"
