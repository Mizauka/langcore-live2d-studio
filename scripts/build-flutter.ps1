param(
  [ValidateSet("Release", "Debug")]
  [string]$Config = "Release",
  [switch]$Run
)

$ErrorActionPreference = "Stop"

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$FlutterDir = Join-Path $RepoRoot "flutter_studio"

Write-Host "[flutter] Building QiTide LangRig Studio (Valance UI + C++20 Direct3D 11, $Config)..." -ForegroundColor Cyan

Push-Location $FlutterDir
try {
  $BuildFlag = if ($Config -eq "Debug") { "--debug" } else { "--release" }
  flutter build windows $BuildFlag
  if ($LASTEXITCODE -ne 0) {
    throw "flutter build windows failed with exit code $LASTEXITCODE"
  }
} finally {
  Pop-Location
}

$RunnerDir = Join-Path $FlutterDir "build\windows\x64\runner\$Config"
$ExePath = Join-Path $RunnerDir "qitide_studio.exe"
if (-not (Test-Path $ExePath)) {
  throw "Expected executable not found: $ExePath"
}

# Ensure models/ is cleanly synced alongside the built Flutter desktop executable
$ModelsSrc = Join-Path $RepoRoot "models"
$ModelsDst = Join-Path $RunnerDir "models"
if (Test-Path $ModelsSrc) {
  if (Test-Path $ModelsDst) { Remove-Item -Recurse -Force $ModelsDst }
  Copy-Item -Recurse -Force $ModelsSrc $ModelsDst
  Write-Host "[flutter] Synced LangRig models/ -> $ModelsDst" -ForegroundColor Green
}

# Compile standalone zero-Node native AOT CLI & MCP executable (`langrig.exe`) alongside Studio
$DomainDir = Join-Path $RepoRoot "packages\langrig_domain"
$CliOut = Join-Path $RunnerDir "langrig.exe"
if (Test-Path (Join-Path $DomainDir "bin\langrig.dart")) {
  Push-Location $DomainDir
  try {
    dart pub get --offline | Out-Null
    dart compile exe bin/langrig.dart -o $CliOut
    if ($LASTEXITCODE -eq 0) {
      Write-Host "[flutter] Built standalone native CLI/MCP -> $CliOut" -ForegroundColor Green
    }
  } finally {
    Pop-Location
  }
}

Write-Host "[flutter] Build succeeded: $ExePath" -ForegroundColor Green

if ($Run) {
  Start-Process -FilePath $ExePath -WorkingDirectory $RunnerDir
}
