param(
  [ValidateSet("Release", "Debug")]
  [string]$Config = "Release",
  [string]$CubismCoreDir = "",
  [switch]$Clean,
  [switch]$Run,
  [switch]$SmokeTest
)

$ErrorActionPreference = "Stop"

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$NativeDir = Join-Path $RepoRoot "native"
$BuildDir = Join-Path $NativeDir "build"

$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $VsWhere)) {
  throw "vswhere.exe not found. Install Visual Studio 2022/2026 C++ Build Tools."
}

$VsPath = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $VsPath) {
  throw "Visual Studio C++ x64 Build Tools not found."
}

$VcVars64 = Join-Path $VsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $VcVars64)) {
  throw "vcvars64.bat not found at: $VcVars64"
}

if ($Clean -and (Test-Path $BuildDir)) {
  Remove-Item -Recurse -Force $BuildDir
}

$CoreArg = ""
if ($CubismCoreDir) {
  $ResolvedCore = (Resolve-Path $CubismCoreDir).Path.Replace('\', '/')
  $CoreArg = "-DCUBISM_CORE_DIR=`"$ResolvedCore`""
}

Write-Host "[native] Visual Studio Toolchain: $VsPath" -ForegroundColor Cyan
Write-Host "[native] Configuring & Compiling QiTideNativeStudio ($Config)..." -ForegroundColor Cyan

$CmdLine = "call `"$VcVars64`" >nul && cmake -S `"$NativeDir`" -B `"$BuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=$Config $CoreArg && cmake --build `"$BuildDir`" --config $Config"
cmd.exe /d /s /c "$CmdLine"
if ($LASTEXITCODE -ne 0) {
  throw "CMake / Ninja C++ build failed with exit code $LASTEXITCODE"
}

$BinDir = Join-Path $BuildDir "bin"
$ExePath = Join-Path $BinDir "QiTideNativeStudio.exe"
if (-not (Test-Path $ExePath)) {
  throw "Expected binary not found: $ExePath"
}

# Sync built React UI bundle (`dist/`) into `native/build/bin/ui/` if available
$DistDir = Join-Path $RepoRoot "dist"
if (Test-Path (Join-Path $DistDir "index.html")) {
  $TargetUiDir = Join-Path $BinDir "ui"
  if (Test-Path $TargetUiDir) {
    Remove-Item -Recurse -Force $TargetUiDir
  }
  Copy-Item -Recurse -Force $DistDir $TargetUiDir
  Write-Host "[native] Synced React UI dist/ -> $TargetUiDir" -ForegroundColor Green
}

# Sync models/ into native/build/bin/models/ if present
$RepoModelsDir = Join-Path $RepoRoot "models"
if (Test-Path $RepoModelsDir) {
  $TargetModelsDir = Join-Path $BinDir "models"
  New-Item -ItemType Directory -Force -Path $TargetModelsDir | Out-Null
  Copy-Item -Recurse -Force (Join-Path $RepoModelsDir "*") $TargetModelsDir
  Write-Host "[native] Synced Cubism models/ -> $TargetModelsDir" -ForegroundColor Green
}

Write-Host "[native] Build succeeded: $ExePath" -ForegroundColor Green

if ($SmokeTest) {
  Write-Host "[native] Running D3D11 + CubismFramework smoke test..." -ForegroundColor Cyan
  $ReportPath = Join-Path $BinDir "smoke-report.json"
  if (Test-Path $ReportPath) { Remove-Item -Force $ReportPath }
  $Proc = Start-Process -FilePath $ExePath -ArgumentList "--smoke-test" -Wait -PassThru
  if ($Proc.ExitCode -ne 0) {
    throw ("Smoke test exited with code {0} (0x{0:X8})" -f $Proc.ExitCode)
  }
  if (Test-Path $ReportPath) {
    Get-Content $ReportPath -Raw | Write-Host
    Remove-Item -Force $ReportPath
  }
  Write-Host "[native] Smoke test passed (exit 0)!" -ForegroundColor Green
} elseif ($Run) {
  Start-Process -FilePath $ExePath
}
