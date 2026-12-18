<#
.SYNOPSIS
  Cross-compiles aseprite/skia (branch aseprite-m124) for Android arm64-v8a
  with the CPU raster backend (no Ganesh/OpenGL/Vulkan), matching what the
  laf-android ANativeWindow backend needs.

.DESCRIPTION
  Clones https://github.com/aseprite/skia.git (aseprite-m124) into
  deps\skia-src (gitignored), syncs third-party deps with
  tools/git-sync-deps, fetches gn, generates a GN build for
  target_os="android" target_cpu="arm64" against the installed NDK and
  builds the static libraries libskia.a / libskshaper.a / libskunicode.a
  (plus libpng/libfreetype2/libharfbuzz/libwebp dependencies) into
  deps\skia-android-arm64\out\Release-arm64\.
#>
[CmdletBinding()]
param(
  [string]$NdkDir = "",
  [int]$Api = 28,
  [switch]$Clean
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

function Find-NdkDir {
  param([string]$Preferred)
  if ($Preferred) { return $Preferred }
  $sdk = $env:ANDROID_SDK_ROOT
  if (-not $sdk) { $sdk = $env:ANDROID_HOME }
  if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA "Android\Sdk" }
  $ndkRoot = Join-Path $sdk "ndk"
  $exact = Join-Path $ndkRoot "27.0.12077973"
  if (Test-Path (Join-Path $exact "build\cmake\android.toolchain.cmake")) {
    return $exact
  }
  $candidates = Get-ChildItem $ndkRoot -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName "build\cmake\android.toolchain.cmake") } |
    Sort-Object Name -Descending
  if ($candidates) { return $candidates[0].FullName }
  throw "Android NDK not found under $ndkRoot (install it with sdkmanager or pass -NdkDir)"
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$NdkDir = Find-NdkDir $NdkDir
Write-Host "NDK: $NdkDir"

$skiaSrc = Join-Path $repoRoot "deps\skia-src"
$outDirName = "out\Release-arm64"
$outDir = Join-Path $skiaSrc $outDirName

if (-not (Test-Path (Join-Path $skiaSrc ".git"))) {
  New-Item -ItemType Directory -Force (Join-Path $repoRoot "deps") | Out-Null
  Invoke-Checked git @("clone", "--single-branch", "--branch", "aseprite-m124", "--depth", "1",
    "https://github.com/aseprite/skia.git", $skiaSrc) "Cloning aseprite/skia"
}

$criticalExternals = @("freetype", "harfbuzz", "icu", "libpng", "libwebp", "zlib", "libjpeg-turbo", "expat")
$externalsRoot = Join-Path $skiaSrc "third_party\externals"
$missing = @($criticalExternals | Where-Object {
  $p = Join-Path $externalsRoot $_
  -not (Test-Path $p) -or -not (Get-ChildItem $p -ErrorAction SilentlyContinue)
})
if ($missing.Count -gt 0) {
  Write-Host "Syncing Skia deps (missing: $($missing -join ', '))..."
  # NOTE: on Windows git-sync-deps currently fails at the final emsdk
  # activation step (irrelevant for Android). We therefore only treat
  # missing critical externals as an error below.
  & python (Join-Path $skiaSrc "tools\git-sync-deps")
  $missing = @($criticalExternals | Where-Object {
    $p = Join-Path $externalsRoot $_
    -not (Test-Path $p) -or -not (Get-ChildItem $p -ErrorAction SilentlyContinue)
  })
  if ($missing.Count -gt 0) {
    throw "Skia externals still missing after git-sync-deps: $($missing -join ', ')"
  }
  Write-Host "Skia deps present (emsdk activation failure, if any, is ignored)."
}

$gnExe = Join-Path $skiaSrc "bin\gn.exe"
if (-not (Test-Path $gnExe)) {
  Invoke-Checked python @((Join-Path $skiaSrc "bin\fetch-gn")) "Fetching gn"
}

if ($Clean -and (Test-Path $outDir)) {
  Remove-Item $outDir -Recurse -Force
}

if (-not (Test-Path (Join-Path $outDir "build.ninja"))) {
  $ndkForGn = $NdkDir -replace "\\", "/"
  $gnArgs = @(
    'target_os="android"',
    'target_cpu="arm64"',
    "ndk=`"$ndkForGn`"",
    "ndk_api=$Api",
    "is_debug=false",
    "is_official_build=true",
    "skia_use_system_expat=false",
    "skia_use_system_icu=false",
    "skia_use_system_libjpeg_turbo=false",
    "skia_use_system_libpng=false",
    "skia_use_system_libwebp=false",
    "skia_use_system_zlib=false",
    "skia_use_freetype=true",
    "skia_use_harfbuzz=true",
    "skia_pdf_subset_harfbuzz=true",
    "skia_use_system_freetype2=false",
    "skia_use_system_harfbuzz=false",
    "skia_use_gl=false",
    "skia_enable_ganesh=false",
    "skia_use_vulkan=false"
  ) -join " "
  Push-Location $skiaSrc
  try {
    Invoke-Checked $gnExe @("gen", $outDirName, "--args=$gnArgs") "Generating Android arm64 GN build"
  } finally {
    Pop-Location
  }
}

Invoke-Checked ninja @("-C", $outDir, "skia", "skshaper", "skunicode") "Building Skia static libraries"

# laf's FindSkia.cmake / Aseprite's CMake expect these exact library
# names in SKIA_LIBRARY_DIR. GN may produce slightly different names
# (e.g. libfreetype.a), so normalise with copies when needed.
$expected = @{
  "skia"       = @("libskia.a")
  "skunicode"  = @("libskunicode.a")
  "skshaper"   = @("libskshaper.a")
  "png"        = @("libpng.a")
  "freetype2"  = @("libfreetype2.a", "libfreetype.a")
  "harfbuzz"   = @("libharfbuzz.a")
  "webp"       = @("libwebp.a", "liblibwebp.a")
}
foreach ($lib in $expected.Keys) {
  $targetName = "lib$lib.a"
  $target = Join-Path $outDir $targetName
  if (Test-Path $target) { continue }
  $found = $false
  foreach ($candidate in $expected[$lib]) {
    $src = Join-Path $outDir $candidate
    if (Test-Path $src) {
      Copy-Item $src $target -Force
      Write-Host "Normalised $candidate -> $targetName"
      $found = $true
      break
    }
  }
  if (-not $found) {
    throw "Expected Skia library $targetName not found in $outDir (candidates: $($expected[$lib] -join ', ')). Contents: $((Get-ChildItem $outDir -Filter *.a | Select-Object -ExpandProperty Name) -join ', ')"
  }
}

# Publish to the stable location used by the other scripts / spec layout.
$publishDir = Join-Path $repoRoot "deps\skia-android-arm64\out\Release-arm64"
New-Item -ItemType Directory -Force $publishDir | Out-Null
Get-ChildItem $outDir -Filter *.a | Copy-Item -Destination $publishDir -Force
if (Test-Path (Join-Path $outDir "args.gn")) {
  Copy-Item (Join-Path $outDir "args.gn") $publishDir -Force
}

# Verify the libraries really are aarch64.
$readelf = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe"
if (Test-Path $readelf) {
  $headers = & $readelf --file-headers (Join-Path $publishDir "libskia.a") 2>&1 | Out-String
  if ($headers -notmatch "AArch64") {
    throw "libskia.a does not look like an AArch64 archive:`n$headers"
  }
  Write-Host "Verified libskia.a is AArch64."
}

Write-Host ""
Write-Host "Skia Android arm64 libraries ready in $publishDir`:"
Get-ChildItem $publishDir -Filter *.a | ForEach-Object { Write-Host "  $($_.Name)  ($([math]::Round($_.Length / 1MB, 2)) MB)" }
