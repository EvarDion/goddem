<#
.SYNOPSIS
    Builds the native sat_msdf.exe SAT field generator tool.

.DESCRIPTION
    Compiles tools/sat-msdf/sat_msdf.cpp together with the required subset of
    Godot's bundled thirdparty/msdfgen sources using the Visual Studio 2022
    x64 C++ compiler. The resulting executable reads a binary SATV cell-contour
    job and writes per-cell SDF, MSDF and MTSDF field buffers.

.PARAMETER OutDir
    Directory where build intermediates and the final executable are written.
    Defaults to "W:\Work\Godot\.tmp\sat-msdf".

.EXAMPLE
    .\build.ps1

.EXAMPLE
    .\build.ps1 -OutDir "C:\temp\sat-msdf"

.NOTES
    Requires a Visual Studio 2022 installation providing vcvars64.bat
    (Build Tools, Community, Professional or Enterprise).

    Build outputs:
      <OutDir>\sat_msdf.exe  - compiled SAT field generator executable
      <OutDir>\sources.rsp   - compiler response file listing all source files
      <OutDir>\obj\          - intermediate object files
#>
param(
    [string]$OutDir = "W:\Work\Godot\.tmp\sat-msdf"
)

# Stop on the first cmdlet error so build failures are never silently ignored.
$ErrorActionPreference = "Stop"

# Resolve the repository root (goddem) from this script's location.
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$msdf = Join-Path $root "thirdparty\msdfgen"

# Core msdfgen translation units required by sat_msdf.cpp.
$sources = @(
    "core\Contour.cpp", "core\DistanceMapping.cpp", "core\EdgeHolder.cpp",
    "core\MSDFErrorCorrection.cpp", "core\Projection.cpp", "core\Scanline.cpp",
    "core\Shape.cpp", "core\contour-combiners.cpp", "core\convergent-curve-ordering.cpp",
    "core\edge-coloring.cpp", "core\edge-segments.cpp", "core\edge-selectors.cpp",
    "core\equation-solver.cpp", "core\msdf-error-correction.cpp", "core\msdfgen.cpp",
    "core\rasterization.cpp", "core\render-sdf.cpp", "core\sdf-error-estimation.cpp",
    "core\shape-description.cpp"
) | ForEach-Object { Join-Path $msdf $_ }

# The tool's own entry point and generation logic.
$sources += Join-Path $PSScriptRoot "sat_msdf.cpp"

# Locate the first available Visual Studio 2022 x64 developer environment.
$vcvars = @(
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) {
    throw "Visual Studio 2022 VC build environment (vcvars64.bat) not found"
}

# Create the output directory and its object-file subdirectory.
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "obj") | Out-Null

# Write a compiler response file containing one source path per line.
$rsp = Join-Path $OutDir "sources.rsp"
($sources -join "`n") | Set-Content -Encoding ASCII $rsp

# Load vcvars64.bat, then compile with C++17, O2 optimisation and msdfgen's
# static public macro so all sources link into sat_msdf.exe.
$cmd = "call `"$vcvars`" >nul && cl /nologo /std:c++17 /O2 /EHsc /DMSDFGEN_PUBLIC= /I`"$msdf`" /Fo:`"$OutDir\obj\\`" /Fe:`"$OutDir\sat_msdf.exe`" @`"$rsp`""
cmd /c $cmd

# Fail the script if the compiler returned a non-zero exit code.
if ($LASTEXITCODE -ne 0) {
    throw "sat_msdf build failed"
}

# Report the final executable location.
Write-Host "Built $(Join-Path $OutDir 'sat_msdf.exe')"
