<#
.SYNOPSIS
  Single entry point: builds Android Skia (if needed), cross-compiles
  Aseprite into libaseprite.so and packages a signed
  out\aseprite-android-debug.apk.

.EXAMPLE
  .\scripts\build_all.ps1 -AsepriteDir "C:\Users\Ojast\source\repos\aseprite"

.EXAMPLE
  .\scripts\build_all.ps1 -AsepriteDir "C:\path\to\aseprite" -InstallToDevice
#>
[CmdletBinding()]
param(
  [string]$AsepriteDir = "",
  [string]$NdkDir = "",
  [int]$Api = 28,
  [switch]$Clean,
  [switch]$SkipSkia,
  [switch]$InstallToDevice,
  [switch]$CaptureScreenshot
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path $PSScriptRoot -Parent

if (-not $SkipSkia) {
  $skiaArgs = @{}
  if ($NdkDir) { $skiaArgs["NdkDir"] = $NdkDir }
  $skiaArgs["Api"] = $Api
  if ($Clean) { $skiaArgs["Clean"] = $true }
  & (Join-Path $PSScriptRoot "build_skia_android.ps1") @skiaArgs
}

$asepriteArgs = @{}
if ($AsepriteDir) { $asepriteArgs["AsepriteDir"] = $AsepriteDir }
if ($NdkDir) { $asepriteArgs["NdkDir"] = $NdkDir }
$asepriteArgs["Api"] = $Api
if ($Clean) { $asepriteArgs["Clean"] = $true }
$asepriteArgs["SkipSkia"] = $true
& (Join-Path $PSScriptRoot "build_aseprite_android.ps1") @asepriteArgs

$packageArgs = @{}
if ($AsepriteDir) { $packageArgs["AsepriteDir"] = $AsepriteDir }
if ($NdkDir) { $packageArgs["NdkDir"] = $NdkDir }
if ($InstallToDevice) { $packageArgs["Install"] = $true }
if ($CaptureScreenshot) { $packageArgs["CaptureScreenshot"] = $true }
& (Join-Path $PSScriptRoot "package_apk.ps1") @packageArgs

$apk = Join-Path $repoRoot "out\aseprite-android-debug.apk"
Write-Host ""
Write-Host "================================================================"
Write-Host "Done. APK: $apk"
Write-Host "Install/run with:  adb install -r `"$apk`""
Write-Host "Then launch:       org.aseprite.android/.AsepriteActivity"
Write-Host "================================================================"
