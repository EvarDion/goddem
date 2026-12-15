# Builds a Godot web template for either browser renderer.
#
# The same project and engine tree can be built as either:
#   -Renderer webgpu  ->  webgpu=yes opengl3=no   (Mobile renderer over WebGPU)
#   -Renderer webgl   ->  webgpu=no  opengl3=yes  (Compatibility renderer over WebGL2)
#
# Archives are copied into artifacts\<renderer>\<target>\ so building one
# renderer never overwrites the other renderer's template.
#
# Examples:
#   .\tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target debug
#   .\tools\webgpu\build-web-template.ps1 -Renderer webgl  -Target release
#   .\tools\webgpu\build-webgpu.ps1 -Target debug
param(
    [ValidateSet('webgpu', 'webgl')]
    [string]$Renderer = 'webgpu',
    [ValidateSet('debug', 'release')]
    [string]$Target = 'debug',
    [switch]$Threaded,
    [int]$Jobs = 0,
    [switch]$SkipEmsdkEnv
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

if (-not $SkipEmsdkEnv) {
    . (Join-Path $PSScriptRoot 'emsdk-env.ps1')
}

if ($Jobs -le 0) {
    $Jobs = [Math]::Max(1, [Environment]::ProcessorCount - 4)
}

$threadsValue = if ($Threaded) { 'yes' } else { 'no' }
$webgpuValue = if ($Renderer -eq 'webgpu') { 'yes' } else { 'no' }
$opengl3Value = if ($Renderer -eq 'webgl') { 'yes' } else { 'no' }
$sconsArgs = @(
    'platform=web',
    "target=template_$Target",
    "threads=$threadsValue",
    'arch=wasm32',
    "webgpu=$webgpuValue",
    "opengl3=$opengl3Value",
    'use_closure_compiler=no',
    "-j$Jobs"
)
if ($Renderer -eq 'webgl') {
    # Compatibility/WebGL2 does not link RenderingDevice on web; keep it off.
    $sconsArgs += 'rendering_device=no'
}

Push-Location $repoRoot
try {
    Write-Host "Building $Renderer $Target template" -ForegroundColor Cyan
    Write-Host "scons $($sconsArgs -join ' ')" -ForegroundColor DarkGray
    & scons @sconsArgs
    if ($LASTEXITCODE -ne 0) {
        throw "$Renderer template build failed with exit code $LASTEXITCODE."
    }
} finally {
    Pop-Location
}

# SCons may leave an up-to-date archive untouched, so do not require its
# timestamp to be newer than this invocation. Both renderers use the same
# archive name in bin\; the newest matching archive is the one just built.
$zip = Get-ChildItem (Join-Path $repoRoot 'bin') -Filter "godot.web.template_$Target*.zip" |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $zip) {
    throw "Build succeeded but no template zip was found in $repoRoot\bin."
}

$artifactDir = Join-Path $repoRoot "artifacts\$Renderer\$Target"
New-Item -ItemType Directory -Force -Path $artifactDir | Out-Null
Copy-Item $zip.FullName (Join-Path $artifactDir $zip.Name) -Force
Write-Host "Template: $($zip.FullName)" -ForegroundColor Green
Write-Host "Artifact: $(Join-Path $artifactDir $zip.Name) ($([math]::Round($zip.Length / 1MB, 2)) MB)" -ForegroundColor Green
