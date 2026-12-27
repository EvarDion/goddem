# Activates an Emscripten 6.0.x SDK that provides the emdawnwebgpu port.
#
# Two modes:
#  1. If emcc is already on PATH (for example after sourcing a standalone emsdk),
#     this script only verifies the version.
#  2. Otherwise it activates the Emscripten packs shipped with the .NET 11
#     wasm-tools workload.
#
# Dot-source this file so environment changes stay in the caller's session:
#   . .\tools\webgpu\emsdk-env.ps1
param(
    [string]$DotnetPackRoot = "$env:ProgramFiles\dotnet\packs",
    [string]$Band = '6.0.2',
    [string]$CachePath = ''
)

$ErrorActionPreference = 'Stop'

# Returns the version string reported by the emcc on PATH, or $null if emcc is absent.
function Get-EmscriptenVersion {
    $cmd = Get-Command emcc -ErrorAction SilentlyContinue
    if (-not $cmd) {
        return $null
    }
    $line = (cmd /c "emcc --version 2>&1" | Select-Object -First 1)
    if ($line -match '(\d+\.\d+\.\d+)') {
        return $Matches[1]
    }
    return $null
}

$current = Get-EmscriptenVersion
if ($current -and $current -match '^6\.0\.') {
    Write-Host "Emscripten $current already active." -ForegroundColor Green
    return
}

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workspaceRoot = Split-Path -Parent $repoRoot
$scratchRoot = Join-Path $workspaceRoot '.tmp'
New-Item -ItemType Directory -Force -Path $scratchRoot | Out-Null

# Locates the tools directory of the newest matching .NET Emscripten runtime pack
# component (suffix: Sdk, Node, Python or Cache). Throws if the pack is not installed.
function Get-PackTools([string]$suffix) {
    $dir = Get-ChildItem $DotnetPackRoot -Directory -Filter "Microsoft.NET.Runtime.Emscripten.$Band.$suffix.win-x64" -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if (-not $dir) {
        throw "Emscripten pack not found under $DotnetPackRoot for band $Band ($suffix). Install the .NET 11 wasm-tools workload or put a standalone emsdk 6.0.x on PATH."
    }
    $versionDir = Get-ChildItem $dir.FullName -Directory | Sort-Object Name -Descending | Select-Object -First 1
    return (Join-Path $versionDir.FullName 'tools')
}

$sdk = Get-PackTools 'Sdk'
$node = Get-PackTools 'Node'
$python = Get-PackTools 'Python'

if (-not $CachePath) {
    $CachePath = Join-Path $scratchRoot "emscripten-cache-$Band"
}
New-Item -ItemType Directory -Force -Path $CachePath | Out-Null

$cacheStamp = Join-Path $CachePath 'sysroot_install.stamp'
if (-not (Test-Path $cacheStamp)) {
    $packCache = Join-Path (Get-PackTools 'Cache') 'emscripten\cache'
    Write-Host "Staging frozen sysroot from $packCache ..." -ForegroundColor Yellow
    Copy-Item (Join-Path $packCache '*') -Destination $CachePath -Recurse -Force
}

$env:DOTNET_EMSCRIPTEN_LLVM_ROOT = Join-Path $sdk 'bin'
$env:DOTNET_EMSCRIPTEN_NODE_JS = Join-Path $node 'bin\node.exe'
$env:DOTNET_EMSCRIPTEN_BINARYEN_ROOT = $sdk
$env:EMSDK_PYTHON = Join-Path $python 'python.exe'

$configPath = Join-Path $scratchRoot "emscripten-config-$Band.py"
@"
import os

LLVM_ROOT = os.path.expanduser(os.getenv("DOTNET_EMSCRIPTEN_LLVM_ROOT", ""))
NODE_JS = os.path.expanduser(os.getenv("DOTNET_EMSCRIPTEN_NODE_JS", ""))
BINARYEN_ROOT = os.path.expanduser(os.getenv("DOTNET_EMSCRIPTEN_BINARYEN_ROOT", ""))

# The .NET workload pack hard-codes FROZEN_CACHE=True. The WebGPU port has to
# unpack/build its emdawnwebgpu library in the writable cache.
FROZEN_CACHE = False

COMPILER_ENGINE = NODE_JS
JS_ENGINES = [NODE_JS]
"@ | Set-Content -Path $configPath -Encoding ASCII

# Emscripten calls os.path.relpath(sdk_root, cache_build_dir) while building
# ports. On Windows that raises ValueError when the SDK is on C: and the cache
# is on another drive. Use a directory junction on the SDK's drive so both
# paths share a drive while the cache data can live anywhere.
$sdkDrive = [System.IO.Path]::GetPathRoot($sdk).TrimEnd('\')
$cacheDrive = [System.IO.Path]::GetPathRoot((Resolve-Path $CachePath).Path).TrimEnd('\')
if ($sdkDrive -ne $cacheDrive) {
    $linkDir = Join-Path ([System.IO.Path]::GetTempPath()) "godot-mt-webgpu-emcache-$Band"
    $resolvedCache = (Resolve-Path $CachePath).Path
    if (Test-Path $linkDir) {
        $item = Get-Item $linkDir -Force
        if (-not ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "$linkDir exists and is not a junction. Remove it or pass -CachePath on drive $sdkDrive."
        }
    } else {
        New-Item -ItemType Junction -Path $linkDir -Target $resolvedCache | Out-Null
    }
    $CachePath = $linkDir
}

$env:EM_CACHE = $CachePath
$env:EM_CONFIG = $configPath

$prepend = @(
    (Join-Path $sdk 'emscripten'),
    (Join-Path $sdk 'bin'),
    (Split-Path $env:EMSDK_PYTHON),
    (Split-Path $env:DOTNET_EMSCRIPTEN_NODE_JS)
) | Where-Object { $_ }
$env:PATH = (($prepend + (($env:PATH -split ';') | Where-Object { $_ })) -join ';')

$version = Get-EmscriptenVersion
if (-not $version -or $version -notmatch '^6\.0\.') {
    throw "Expected Emscripten 6.0.x, got '$version'."
}
Write-Host "Emscripten $version activated (emdawnwebgpu port)." -ForegroundColor Green
Write-Host "EM_CACHE = $env:EM_CACHE" -ForegroundColor Green
