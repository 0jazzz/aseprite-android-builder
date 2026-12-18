<#
.SYNOPSIS
  Packages libaseprite.so + Aseprite data assets + the Java
  NativeActivity wrapper into a signed out\aseprite-android-debug.apk.

.DESCRIPTION
  Uses only the Android SDK tools (javac + d8 from build-tools,
  aapt2, zipalign, apksigner) - no Gradle download needed. A local
  debug keystore is generated under build\ if one does not exist.

  Verify with: aapt2 dump badging + apksigner verify (done here).
  With -Install, also runs `adb install -r` and launches the app.
#>
[CmdletBinding()]
param(
  [string]$AsepriteDir = "",
  [string]$LibAseprite = "",
  [string]$SdkDir = "",
  [string]$NdkDir = "",
  [string]$ApkOut = "",
  [switch]$Install,
  [switch]$CaptureScreenshot
)

$ErrorActionPreference = "Stop"

function Invoke-Checked {
  param([string]$FilePath, [string[]]$Arguments, [string]$Step)
  Write-Host "==> $Step`: $FilePath $($Arguments -join ' ')"
  & $FilePath @Arguments
  if ($LASTEXITCODE -ne 0) {
    throw "Step failed ($Step) with exit code $LASTEXITCODE"
  }
}

function Resolve-SdkDir {
  param([string]$Preferred)
  if ($Preferred) { return $Preferred }
  if ($env:ANDROID_SDK_ROOT) { return $env:ANDROID_SDK_ROOT }
  if ($env:ANDROID_HOME) { return $env:ANDROID_HOME }
  return Join-Path $env:LOCALAPPDATA "Android\Sdk"
}

function Resolve-NdkDir {
  param([string]$Preferred, [string]$Sdk)
  if ($Preferred) { return $Preferred }
  $ndkRoot = Join-Path $Sdk "ndk"
  $exact = Join-Path $ndkRoot "27.0.12077973"
  if (Test-Path $exact) { return $exact }
  $candidates = Get-ChildItem $ndkRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending
  if ($candidates) { return $candidates[0].FullName }
  throw "Android NDK not found under $ndkRoot"
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$SdkDir = Resolve-SdkDir $SdkDir
$NdkDir = Resolve-NdkDir $NdkDir $SdkDir
if (-not $ApkOut) {
  $ApkOut = Join-Path $repoRoot "out\aseprite-android-debug.apk"
}
if (-not $LibAseprite) {
  $LibAseprite = Join-Path $repoRoot "out\libaseprite.so"
}
if (-not $AsepriteDir) {
  $AsepriteDir = Join-Path (Split-Path $repoRoot -Parent) "aseprite"
}
$AsepriteDir = (Resolve-Path $AsepriteDir).Path
if (-not (Test-Path $LibAseprite)) {
  throw "libaseprite.so not found at $LibAseprite - run scripts\build_aseprite_android.ps1 first (or pass -LibAseprite)."
}
if (-not (Test-Path (Join-Path $AsepriteDir "data"))) {
  throw "Aseprite data directory not found under $AsepriteDir\data - pass -AsepriteDir <your aseprite clone>."
}
$asepriteEula = Join-Path $AsepriteDir "EULA.txt"
if (-not (Test-Path $asepriteEula)) {
  throw "Aseprite EULA.txt not found under $AsepriteDir. Refusing to package an unverified source tree; pass -AsepriteDir <your official aseprite clone>."
}

$buildToolsRoot = Join-Path $SdkDir "build-tools"
$buildTools = Get-ChildItem $buildToolsRoot -Directory -ErrorAction SilentlyContinue |
  Sort-Object Name -Descending | Select-Object -First 1
if (-not $buildTools) { throw "No build-tools found under $buildToolsRoot" }
# Prefer 36.0.0 when present (per spec), otherwise the newest.
$bt36 = Join-Path $buildToolsRoot "36.0.0"
if (Test-Path (Join-Path $bt36 "aapt2.exe")) { $buildTools = Get-Item $bt36 }
Write-Host "Build tools: $($buildTools.FullName)"
Write-Host "NDK: $NdkDir"

$aapt2 = Join-Path $buildTools.FullName "aapt2.exe"
$zipalign = Join-Path $buildTools.FullName "zipalign.exe"
$apksigner = Join-Path $buildTools.FullName "apksigner.bat"
$d8 = Join-Path $buildTools.FullName "d8.bat"

$platforms = Join-Path $SdkDir "platforms"
$androidJar = Get-ChildItem $platforms -Directory |
  Sort-Object Name -Descending |
  ForEach-Object { Join-Path $_.FullName "android.jar" } |
  Where-Object { Test-Path $_ } |
  Select-Object -First 1
if (-not $androidJar) { throw "android.jar not found under $platforms" }
Write-Host "android.jar: $androidJar"

$apkBuild = Join-Path $repoRoot "build\apk"
$resDir = Join-Path $apkBuild "res"
$assetsDir = Join-Path $apkBuild "assets"
$classesDir = Join-Path $apkBuild "classes"
if (Test-Path $apkBuild) { Remove-Item $apkBuild -Recurse -Force }
New-Item -ItemType Directory -Force $resDir, $assetsDir, $classesDir | Out-Null

# ------------------------------------------------------------------- res
Copy-Item (Join-Path $repoRoot "android-app\res\*") $resDir -Recurse -Force
Invoke-Checked python @((Join-Path $PSScriptRoot "make_icon.py"), $resDir) "Generating launcher icons"

# ---------------------------------------------------------------- assets
Write-Host "==> Copying Aseprite data assets (this stays out of git)"
Copy-Item (Join-Path $AsepriteDir "data") (Join-Path $assetsDir "data") -Recurse -Force

# Keep the applicable primary notices with the private build. These notices do
# not relicense Aseprite or make the resulting APK redistributable.
$licensesDir = Join-Path $apkBuild "assets\licenses"
New-Item -ItemType Directory -Force $licensesDir | Out-Null
$noticeFiles = [ordered]@{
  "Android-Builder-MIT.txt" = (Join-Path $repoRoot "LICENSE")
  "Aseprite-EULA.txt" = $asepriteEula
  "laf-MIT.txt" = (Join-Path $AsepriteDir "laf\LICENSE.txt")
  "clip-LICENSE.txt" = (Join-Path $AsepriteDir "laf\clip\LICENSE.txt")
  "Skia-LICENSE.txt" = (Join-Path $repoRoot "deps\skia-src\LICENSE")
}
foreach ($entry in $noticeFiles.GetEnumerator()) {
  if (Test-Path $entry.Value) {
    Copy-Item $entry.Value (Join-Path $licensesDir $entry.Key) -Force
  }
  else {
    Write-Warning "License notice not found: $($entry.Value)"
  }
}

# Record provenance without embedding user names or local absolute paths.
$asepriteCommit = (& git -C $AsepriteDir rev-parse HEAD 2>$null | Out-String).Trim()
$asepriteDirty = [bool](& git -C $AsepriteDir status --porcelain --untracked-files=no 2>$null)
$skiaDir = Join-Path $repoRoot "deps\skia-src"
$skiaCommit = ""
if (Test-Path (Join-Path $skiaDir ".git")) {
  $skiaCommit = (& git -C $skiaDir rev-parse HEAD 2>$null | Out-String).Trim()
}
$ndkRevision = "unknown"
$ndkProperties = Join-Path $NdkDir "source.properties"
if (Test-Path $ndkProperties) {
  $revisionLine = Select-String -Path $ndkProperties -Pattern '^Pkg\.Revision\s*=\s*(.+)$' | Select-Object -First 1
  if ($revisionLine) { $ndkRevision = $revisionLine.Matches[0].Groups[1].Value.Trim() }
}
$buildInfo = @(
  "Aseprite Android personal build - DO NOT REDISTRIBUTE THIS APK"
  "built_utc=$([DateTime]::UtcNow.ToString('o'))"
  "aseprite_commit=$asepriteCommit"
  "aseprite_tracked_source_modified=$asepriteDirty"
  "skia_commit=$skiaCommit"
  "ndk_revision=$ndkRevision"
  "android_min_api=28"
  "android_target_api=35"
  "abi=arm64-v8a"
  "license=Aseprite EULA applies to Aseprite code/assets; builder MIT license does not cover them"
)
[IO.File]::WriteAllLines((Join-Path $assetsDir "android-build-info.txt"), $buildInfo, [Text.UTF8Encoding]::new($false))

$icuCandidates = @(
  (Join-Path $repoRoot "deps\skia-src\third_party\externals\icu\flutter\icudtl.dat"),
  (Join-Path $repoRoot "out\icudtl.dat"),
  (Join-Path $repoRoot "build\aseprite-android\bin\icudtl.dat")
)
$icuDat = $icuCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($icuDat) {
  Copy-Item $icuDat (Join-Path $assetsDir "icudtl.dat") -Force
  Write-Host "    icudtl.dat: $icuDat"
}
else {
  Write-Warning "icudtl.dat not found - Skia ICU text features will be limited (see README.md)."
}

# ------------------------------------------------------------------- java
$javaFiles = @(Get-ChildItem (Join-Path $repoRoot "android-app\java") -Recurse -Filter "*.java" | Select-Object -ExpandProperty FullName)
if (-not $javaFiles) { throw "No .java files found under android-app\java" }
# Java 8 bytecode is universally accepted by d8, including when a much newer
# JDK is installed. --release also prevents accidental use of newer JDK APIs.
Invoke-Checked javac (@("--release", "8", "-Xlint:-options", "-cp", $androidJar, "-d", $classesDir) + $javaFiles) "Compiling Java sources"
# d8 accepts .class files directly (a directory argument is rejected). Supply
# android.jar as a library too, so it can desugar NativeActivity subclasses.
$classFiles = Get-ChildItem $classesDir -Recurse -Filter "*.class" | Select-Object -ExpandProperty FullName
if (-not $classFiles) { throw "No .class files produced by javac under $classesDir" }
Invoke-Checked $d8 (@("--lib", $androidJar, "--output", $apkBuild) + $classFiles) "Dexing classes with d8"
$dexFile = Join-Path $apkBuild "classes.dex"
if (-not (Test-Path $dexFile)) { throw "classes.dex not produced by d8" }

# ------------------------------------------------------------------ aapt2
$resZip = Join-Path $apkBuild "res.zip"
Invoke-Checked $aapt2 @("compile", "--dir", $resDir, "-o", $resZip) "Compiling resources with aapt2"

$baseApk = Join-Path $apkBuild "base.apk"
$manifest = Join-Path $repoRoot "android-app\AndroidManifest.xml"
Invoke-Checked $aapt2 @("link", "-o", $baseApk, "-I", $androidJar,
  "--manifest", $manifest,
  "--min-sdk-version", "28",
  "--target-sdk-version", "35",
  "--version-code", "1",
  "--version-name", "1.0",
  "-A", $assetsDir,
  $resZip) "Linking APK with aapt2"

# ------------------------------------------------- dex + native libraries
$libStdCpp = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\sysroot\usr\lib\aarch64-linux-android\libc++_shared.so"
if (-not (Test-Path $libStdCpp)) {
  throw "libc++_shared.so not found at $libStdCpp"
}
# Package a stripped copy (the Release build carries -g debug info;
# out\libaseprite.so next to the APK keeps the full unstripped file).
$libToPackage = Join-Path $apkBuild "libaseprite.so"
Copy-Item $LibAseprite $libToPackage -Force
$llvmStrip = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe"
if (Test-Path $llvmStrip) {
  Write-Host "==> Stripping packaged libaseprite.so copy"
  & $llvmStrip --strip-unneeded $libToPackage
  if ($LASTEXITCODE -ne 0) { throw "llvm-strip failed" }
}

$unsignedApk = Join-Path $apkBuild "unsigned.apk"
Invoke-Checked python @((Join-Path $PSScriptRoot "zip_apk.py"), $baseApk, $unsignedApk,
  $dexFile, $libToPackage, $libStdCpp) "Adding dex and native libraries to APK"

# ------------------------------------------------------- zipalign + signing
$alignedApk = Join-Path $apkBuild "aligned.apk"
Invoke-Checked $zipalign @("-p", "-f", "4", $unsignedApk, $alignedApk) "Aligning APK"

$keystore = Join-Path $repoRoot "build\debug.keystore"
if (-not (Test-Path $keystore)) {
  Write-Host "==> Generating local debug keystore at $keystore"
  $keytool = $null
  if ($env:JAVA_HOME -and (Test-Path (Join-Path $env:JAVA_HOME "bin\keytool.exe"))) {
    $keytool = Join-Path $env:JAVA_HOME "bin\keytool.exe"
  }
  elseif (Get-Command keytool -ErrorAction SilentlyContinue) {
    $keytool = (Get-Command keytool).Source
  }
  else {
    foreach ($jdkRoot in @("C:\Program Files\Java", "C:\Program Files\Eclipse Adoptium", "C:\Program Files\Microsoft")) {
      $found = Get-ChildItem $jdkRoot -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { Join-Path $_.FullName "bin\keytool.exe" } |
        Where-Object { Test-Path $_ } |
        Select-Object -First 1
      if ($found) { $keytool = $found; break }
    }
  }
  if (-not $keytool) {
    throw "keytool not found (set JAVA_HOME to your JDK or add its bin directory to PATH)."
  }
  Invoke-Checked $keytool @("-genkeypair", "-v", "-keystore", $keystore,
    "-storepass", "android", "-keypass", "android", "-alias", "androiddebugkey",
    "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
    "-dname", "CN=Android Debug,O=Android,C=US") "Generating debug keystore"
}

New-Item -ItemType Directory -Force (Split-Path $ApkOut -Parent) | Out-Null
if (Test-Path $ApkOut) { Remove-Item $ApkOut -Force }
Invoke-Checked $apksigner @("sign", "--ks", $keystore,
  "--ks-pass", "pass:android", "--key-pass", "pass:android",
  "--out", $ApkOut, $alignedApk) "Signing APK"

# ------------------------------------------------------------------ verify
Write-Host "==> Verifying signature (apksigner verify)"
& $apksigner verify $ApkOut
if ($LASTEXITCODE -ne 0) { throw "apksigner verify failed" }

Write-Host "==> Verifying badging (aapt2 dump badging)"
$badging = & $aapt2 dump badging $ApkOut 2>&1 | Out-String
Write-Host $badging
if ($badging -notmatch "package: name='org\.aseprite\.android'") {
  throw "aapt2 badging does not show package org.aseprite.android"
}
if ($badging -notmatch "AsepriteActivity") {
  throw "aapt2 badging does not show AsepriteActivity"
}

$apkSizeMb = [math]::Round((Get-Item $ApkOut).Length / 1MB, 2)
Write-Host ""
Write-Host "Signed APK ready: $ApkOut ($apkSizeMb MB)"

if ($Install) {
  $adb = Join-Path $SdkDir "platform-tools\adb.exe"
  Invoke-Checked $adb @("install", "-r", $ApkOut) "Installing APK with adb"
  Invoke-Checked $adb @("shell", "am", "start", "-W", "-n", "org.aseprite.android/org.aseprite.android.AsepriteActivity") "Launching AsepriteActivity"
  Start-Sleep -Seconds 6
  $pidText = (& $adb shell pidof org.aseprite.android 2>$null | Out-String).Trim()
  if ($pidText) {
    Write-Host "App process running, PID(s): $pidText"
  }
  else {
    Write-Warning "App process not running after launch - check 'adb logcat'."
  }
  if ($CaptureScreenshot) {
    $shot = Join-Path $repoRoot "build\device-screenshot.png"
    Write-Host "==> Capturing device screenshot to $shot"
    & $adb shell screencap -p /sdcard/aseprite-shot.png
    & $adb pull /sdcard/aseprite-shot.png $shot
    & $adb shell rm /sdcard/aseprite-shot.png
    Write-Host "Screenshot: $shot"
  }
}
else {
  Write-Host "Install with: adb install -r `"$ApkOut`""
}
