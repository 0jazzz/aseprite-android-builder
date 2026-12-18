<#
.SYNOPSIS
  Cross-compiles Aseprite into libaseprite.so for Android arm64-v8a.

.DESCRIPTION
  * Stages a temporary git worktree of the user's Aseprite checkout in
    build\staging\aseprite (the original checkout is NEVER modified).
  * Copies the original MIT-licensed laf-android backend overlay into
    the staging copy (laf/os/android, laf/os/skia/skia_window_android.*,
    laf/dlgs/file_dialog_android.cpp).
  * Applies the minimal patches in patches\ (laf submodule, laf/clip
    submodule and Aseprite root).
  * Builds the host `gen` code-generator tool (needed by the CMake
    build even when cross-compiling) and passes it via -DGEN_EXE.
  * Configures CMake with the Android NDK toolchain and builds
    libaseprite.so, then verifies its dynamic dependencies and the
    exported ANativeActivity_onCreate symbol with llvm-readelf.

  Requires deps\skia-android-arm64 to exist (run build_skia_android.ps1
  first, or use build_all.ps1).
#>
[CmdletBinding()]
param(
  [string]$AsepriteDir = "",
  [string]$NdkDir = "",
  [int]$Api = 28,
  [switch]$Clean,
  [switch]$SkipSkia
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

function Apply-PatchIdempotent {
  param([string]$RepoDir, [string]$PatchFile, [string]$Step)
  Write-Host "==> Applying $PatchFile in $RepoDir ($Step)"
  & git -C $RepoDir apply --check $PatchFile 2>$null
  if ($LASTEXITCODE -eq 0) {
    & git -C $RepoDir apply --whitespace=nowarn $PatchFile
    if ($LASTEXITCODE -ne 0) { throw "Failed to apply $PatchFile in $RepoDir" }
    return
  }
  & git -C $RepoDir apply --reverse --check $PatchFile 2>$null
  if ($LASTEXITCODE -eq 0) {
    Write-Host "    (already applied, skipping)"
    return
  }
  throw "Patch $PatchFile does not apply cleanly in $RepoDir. Your Aseprite/laf version may have drifted - see patches\ and README.md."
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$NdkDir = Find-NdkDir $NdkDir
Write-Host "NDK: $NdkDir"

if (-not $AsepriteDir) {
  $AsepriteDir = Join-Path (Split-Path $repoRoot -Parent) "aseprite"
}
$AsepriteDir = (Resolve-Path $AsepriteDir).Path
if (-not (Test-Path (Join-Path $AsepriteDir "laf\CMakeLists.txt"))) {
  throw "No Aseprite checkout found at $AsepriteDir (expected laf\CMakeLists.txt). Pass -AsepriteDir <path to your aseprite clone>."
}
Write-Host "Aseprite checkout: $AsepriteDir"

$dirtyTracked = & git -C $AsepriteDir status --porcelain --untracked-files=no
if ($dirtyTracked) {
  Write-Warning "Your Aseprite checkout has tracked modifications. The build stages a worktree of HEAD, so those changes will NOT be included. Commit or stash them first if you need them."
}

if (-not $SkipSkia) {
  $skiaPublish = Join-Path $repoRoot "deps\skia-android-arm64\out\Release-arm64\libskia.a"
  if (-not (Test-Path $skiaPublish)) {
    Write-Host "Android Skia libraries not found, building them first..."
    & (Join-Path $PSScriptRoot "build_skia_android.ps1") -NdkDir $NdkDir -Api $Api
  }
}

$skiaSrc = Join-Path $repoRoot "deps\skia-src"
$skiaLibDir = Join-Path $repoRoot "deps\skia-android-arm64\out\Release-arm64"
if (-not (Test-Path (Join-Path $skiaLibDir "libskia.a"))) {
  throw "Android Skia libraries missing in $skiaLibDir - run scripts\build_skia_android.ps1 first."
}

# ---------------------------------------------------------------- staging
$stagingRoot = Join-Path $repoRoot "build\staging"
$staging = Join-Path $stagingRoot "aseprite"
New-Item -ItemType Directory -Force $stagingRoot | Out-Null

if ($Clean -and (Test-Path $staging)) {
  Write-Host "==> Removing old staging worktree"
  & git -C $AsepriteDir worktree remove --force $staging 2>$null
  if (Test-Path $staging) { Remove-Item $staging -Recurse -Force }
  & git -C $AsepriteDir worktree prune 2>$null
}

$isWorktree = $false
if (Test-Path (Join-Path $staging ".git")) {
  $gitDir = & git -C $staging rev-parse --git-dir 2>$null
  $isWorktree = ($LASTEXITCODE -eq 0) -and ($gitDir -match "worktrees")
}
if (-not $isWorktree) {
  if (Test-Path $staging) {
    Write-Host "==> Removing stale staging directory (not a worktree of $AsepriteDir)"
    & git -C $AsepriteDir worktree remove --force $staging 2>$null
    Remove-Item $staging -Recurse -Force
    & git -C $AsepriteDir worktree prune 2>$null
  }
  Invoke-Checked git @("-c", "core.longpaths=true", "-C", $AsepriteDir, "worktree", "add", "--force", $staging, "HEAD") "Creating staging worktree"
}

Invoke-Checked git @("-c", "core.longpaths=true", "-C", $staging, "submodule", "update", "--init", "--recursive") "Initialising staging submodules"

# Reset any previous overlay/patch state in the staging copy.
Write-Host "==> Resetting staging copy"
& git -C $staging checkout -- .
& git -C (Join-Path $staging "laf") checkout -- .
& git -C (Join-Path $staging "laf\clip") checkout -- .
foreach ($leftover in @(
    (Join-Path $staging "laf\os\android"),
    (Join-Path $staging "laf\os\skia\skia_window_android.h"),
    (Join-Path $staging "laf\os\skia\skia_window_android.cpp"),
    (Join-Path $staging "laf\dlgs\file_dialog_android.cpp"))) {
  if (Test-Path $leftover) { Remove-Item $leftover -Recurse -Force }
}

# ------------------------------------------------------------------ overlay
Write-Host "==> Copying laf-android overlay into staging copy"
$lafStaging = Join-Path $staging "laf"
New-Item -ItemType Directory -Force (Join-Path $lafStaging "os\android") | Out-Null
Copy-Item (Join-Path $repoRoot "laf-android\os\android\*") (Join-Path $lafStaging "os\android\") -Force
Copy-Item (Join-Path $repoRoot "laf-android\os\skia\*") (Join-Path $lafStaging "os\skia\") -Force
Copy-Item (Join-Path $repoRoot "laf-android\dlgs\file_dialog_android.cpp") (Join-Path $lafStaging "dlgs\") -Force
Copy-Item (Join-Path $repoRoot "laf-android\clip\clip_android.cpp") (Join-Path $lafStaging "clip\") -Force

# ------------------------------------------------------------------- patches
$patchesDir = Join-Path $repoRoot "patches"
Apply-PatchIdempotent (Join-Path $staging "laf\clip") (Join-Path $patchesDir "0001b-clip-android-none.patch") "clip -> clip_android on Android"
Apply-PatchIdempotent $lafStaging (Join-Path $patchesDir "0001-laf-android-backend.patch") "laf Android backend integration"
Invoke-Checked python @((Join-Path $PSScriptRoot "patch_aseprite_android.py"), $staging) "Adapting staged Aseprite for Android shared library"

# ------------------------------------------------------------- host gen tool
$genBuildDir = Join-Path $repoRoot "build\gen-host"
$genExe = $null
$vsGenerators = & cmake --help 2>$null | Out-String
if ($env:ASEPRITE_ANDROID_GEN_GENERATOR) {
  $genGenerator = $env:ASEPRITE_ANDROID_GEN_GENERATOR
}
elseif ($vsGenerators -match "Visual Studio 17 2022") {
  $genGenerator = "Visual Studio 17 2022"
}
else {
  $genGenerator = "Ninja"
}

$configArgs = @("-S", $staging, "-B", $genBuildDir, "-G", $genGenerator,
  "-DLAF_BACKEND=none", "-DENABLE_TESTS=OFF", "-DLAF_WITH_EXAMPLES=OFF",
  "-DLAF_WITH_TESTS=OFF", "-DENABLE_ASEPRITE_EXE=OFF", "-DENABLE_SCRIPTING=OFF",
  "-DENABLE_WEBSOCKET=OFF", "-DENABLE_NEWS=OFF", "-DENABLE_UPDATER=OFF",
  "-DENABLE_CCACHE=OFF", "-DCMAKE_BUILD_TYPE=Release")
if ($genGenerator -like "Visual Studio*") {
  $configArgs += @("-A", "x64")
}
Invoke-Checked cmake $configArgs "Configuring host gen tool ($genGenerator)"
Invoke-Checked cmake @("--build", $genBuildDir, "--target", "gen", "--config", "Release") "Building host gen tool"

$genCandidates = Get-ChildItem $genBuildDir -Recurse -Filter "gen.exe" -ErrorAction SilentlyContinue |
  Where-Object { $_.FullName -notmatch "\\CMakeFiles\\" }
if ($genCandidates) {
  $genExe = $genCandidates[0].FullName
}
if (-not $genExe) {
  throw "Host gen.exe not found under $genBuildDir after building the gen target."
}
Write-Host "Host gen tool: $genExe"

# ------------------------------------------------------- Android cross build
$androidBuildDir = Join-Path $repoRoot "build\aseprite-android"
if ($Clean -and (Test-Path $androidBuildDir)) {
  Remove-Item $androidBuildDir -Recurse -Force
}

$toolchain = Join-Path $NdkDir "build\cmake\android.toolchain.cmake"
$genExeCMake = $genExe -replace "\\", "/"
$skiaSrcCMake = $skiaSrc -replace "\\", "/"
$skiaLibCMake = $skiaLibDir -replace "\\", "/"

# Keep MinGW's gcc off PATH so nothing accidentally shadows the NDK clang.
$oldPath = $env:PATH
$env:PATH = ($env:PATH -split ";" | Where-Object { $_ -notmatch "mingw" }) -join ";"
Remove-Item Env:CC -ErrorAction SilentlyContinue
Remove-Item Env:CXX -ErrorAction SilentlyContinue

try {
  $configArgs = @(
    "-S", $staging,
    "-B", $androidBuildDir,
    "-G", "Ninja",
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
    "-DANDROID_ABI=arm64-v8a",
    "-DANDROID_PLATFORM=android-$Api",
    "-DANDROID_STL=c++_shared",
    "-DCMAKE_BUILD_TYPE=Release",
    "-DLAF_BACKEND=skia",
    "-DSKIA_DIR=$skiaSrcCMake",
    "-DSKIA_LIBRARY_DIR=$skiaLibCMake",
    "-DSKIA_LIBRARY=$skiaLibCMake/libskia.a",
    "-DSKUNICODE_LIBRARY=$skiaLibCMake/libskunicode.a",
    "-DSKSHAPER_LIBRARY=$skiaLibCMake/libskshaper.a",
    "-DFREETYPE_LIBRARY=$skiaLibCMake/libfreetype2.a",
    "-DHARFBUZZ_LIBRARY=$skiaLibCMake/libharfbuzz.a",
    "-DLIBJPEG_TURBO_LIBRARY=$skiaLibCMake/libjpeg.a",
    "-DWEBP_LIBRARIES=$skiaLibCMake/libwebp.a",
    "-DGEN_EXE=$genExeCMake",
    "-DENABLE_UPDATER=OFF",
    "-DENABLE_NEWS=OFF",
    "-DENABLE_TESTS=OFF",
    "-DLAF_WITH_EXAMPLES=OFF",
    "-DLAF_WITH_TESTS=OFF",
    "-DENABLE_SCRIPTING=ON",
    "-DENABLE_WEBSOCKET=OFF",
    "-DENABLE_CCACHE=OFF",
    "-DUSE_SHARED_LIBPNG=OFF",
    "-DUSE_SHARED_ZLIB=OFF",
    "-DUSE_SHARED_CURL=OFF",
    # NOTE: CLIP_ENABLE_IMAGE=ON with the clip_none backend (image ops are
    # stubbed) because Aseprite's ui drag_event.h calls
    # DragDataProvider::getImage() unguarded; OFF breaks compilation.
    "-DCLIP_ENABLE_IMAGE=ON",
    "-DENABLE_ZLIB=OFF",
    "-DENABLE_LZ4=OFF",
    "-DENABLE_LZMA=OFF",
    "-DENABLE_ZSTD=OFF",
    "-DENABLE_OPENSSL=OFF",
    "-DENABLE_LIBXML2=OFF"
  )
  Invoke-Checked cmake $configArgs "Configuring Aseprite for Android arm64-v8a"
  Invoke-Checked cmake @("--build", $androidBuildDir, "--target", "aseprite") "Building libaseprite.so"
}
finally {
  $env:PATH = $oldPath
}

$libPath = Join-Path $androidBuildDir "lib\libaseprite.so"
if (-not (Test-Path $libPath)) {
  $libPath = (Get-ChildItem $androidBuildDir -Recurse -Filter "libaseprite.so" | Select-Object -First 1).FullName
}
if (-not $libPath -or -not (Test-Path $libPath)) {
  throw "libaseprite.so not found under $androidBuildDir"
}

$outLib = Join-Path $repoRoot "out\libaseprite.so"
New-Item -ItemType Directory -Force (Join-Path $repoRoot "out") | Out-Null
Copy-Item $libPath $outLib -Force
Write-Host "libaseprite.so: $outLib ($([math]::Round((Get-Item $outLib).Length / 1MB, 2)) MB)"

# ------------------------------------------------------------------ verify
$llvmBin = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\bin"
$readelf = Join-Path $llvmBin "llvm-readelf.exe"
if (Test-Path $readelf) {
  Write-Host "==> Dynamic dependencies (llvm-readelf -d):"
  $dyn = & $readelf -d $outLib 2>&1 | Out-String
  Write-Host $dyn
  if ($dyn -match "libX11|libxcb|libfontconfig|libGL\.|libEGL|libGLES|libpthread|libstdc\+\+") {
    throw "libaseprite.so has unexpected desktop/dynamic dependencies (see above). Only standard Android system libraries are allowed."
  }
  $dynSyms = & $readelf --dyn-syms $outLib 2>&1 | Out-String
  if ($dynSyms -notmatch "ANativeActivity_onCreate") {
    throw "libaseprite.so does not export ANativeActivity_onCreate"
  }
  Write-Host "Verified: no desktop dependencies, ANativeActivity_onCreate exported."
}
else {
  Write-Warning "llvm-readelf not found at $readelf - skipping .so verification."
}
