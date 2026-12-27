# WebGPU convenience wrapper around build-web-template.ps1.
#
# Examples:
#   .\tools\webgpu\build-webgpu.ps1
#   .\tools\webgpu\build-webgpu.ps1 -Target release
#   .\tools\webgpu\build-webgpu.ps1 -Threaded
param(
    [ValidateSet('debug', 'release')]
    [string]$Target = 'debug',
    [switch]$Threaded,
    [int]$Jobs = 0,
    [switch]$SkipEmsdkEnv
)

# Forwards all arguments to build-web-template.ps1 with -Renderer webgpu and
# propagates its exit code. Output goes to artifacts\webgpu\<target>\.
$ErrorActionPreference = 'Stop'
$forward = @{
    Renderer = 'webgpu'
    Target = $Target
    Threaded = [bool]$Threaded
    Jobs = $Jobs
    SkipEmsdkEnv = [bool]$SkipEmsdkEnv
}
& (Join-Path $PSScriptRoot 'build-web-template.ps1') @forward
if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
