param(
    [string]$OutDir = "W:\Work\Godot\.tmp\sat-msdf"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$msdf = Join-Path $root "thirdparty\msdfgen"
$sources = @(
    "core\Contour.cpp", "core\DistanceMapping.cpp", "core\EdgeHolder.cpp",
    "core\MSDFErrorCorrection.cpp", "core\Projection.cpp", "core\Scanline.cpp",
    "core\Shape.cpp", "core\contour-combiners.cpp", "core\convergent-curve-ordering.cpp",
    "core\edge-coloring.cpp", "core\edge-segments.cpp", "core\edge-selectors.cpp",
    "core\equation-solver.cpp", "core\msdf-error-correction.cpp", "core\msdfgen.cpp",
    "core\rasterization.cpp", "core\render-sdf.cpp", "core\sdf-error-estimation.cpp",
    "core\shape-description.cpp"
) | ForEach-Object { Join-Path $msdf $_ }
$sources += Join-Path $PSScriptRoot "sat_msdf.cpp"

$vcvars = @(
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) {
    throw "Visual Studio 2022 VC build environment (vcvars64.bat) not found"
}
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "obj") | Out-Null
$rsp = Join-Path $OutDir "sources.rsp"
($sources -join "`n") | Set-Content -Encoding ASCII $rsp
$cmd = "call `"$vcvars`" >nul && cl /nologo /std:c++17 /O2 /EHsc /DMSDFGEN_PUBLIC= /I`"$msdf`" /Fo:`"$OutDir\obj\\`" /Fe:`"$OutDir\sat_msdf.exe`" @`"$rsp`""
cmd /c $cmd
if ($LASTEXITCODE -ne 0) {
    throw "sat_msdf build failed"
}
Write-Host "Built $(Join-Path $OutDir 'sat_msdf.exe')"
