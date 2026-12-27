param(
    [string]$Tag = "overview",
    [double]$CaptureStart = 1.0,
    [double]$CaptureSeconds = 7.0,
    [string]$OutDir = "W:\Work\Godot\.tmp\bonevat-100k-profile",
    [string]$Scene = "res://bonevat/bonevat_bench_100k_terrain.tscn",
    [string]$Exe = "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.tracy_prof.mono.console.exe",
    [string]$CaptureExe = "W:\Work\Godot\.tmp\tracy-tools\tracy-capture.exe",
    [string]$ExportExe = "W:\Work\Godot\.tmp\tracy-tools\tracy-csvexport.exe",
    [string]$Extra = ""
)
$ErrorActionPreference = "Stop"
$project = "W:\Work\Godot\animation-bench-webgpu"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$outLog = Join-Path $OutDir "$Tag.out.log"
$errLog = Join-Path $OutDir "$Tag.err.log"
$trace = Join-Path $OutDir "$Tag.tracy"
$csv = Join-Path $OutDir "$Tag.csv"
$capOut = Join-Path $OutDir "$Tag.capture.out.log"
$capErr = Join-Path $OutDir "$Tag.capture.err.log"
Remove-Item $outLog, $errLog, $trace, $csv, $capOut, $capErr -ErrorAction SilentlyContinue
$args = @(
    "--path", $project, $Scene,
    "--rendering-method", "forward_plus",
    "--rendering-driver", "vulkan",
    "--resolution", "1280x720",
    "--disable-vsync", "--max-fps", "0",
    "--",
    "--count=100000", "--terrain=1", "--clip=Walk", "--anim=1", "--models=4",
    "--shadows=1", "--sat=1", "--sat_rep=sdf", "--sat_dir=res://sat/single96",
    "--sat_shadow_map=0,0,0,0", "--gdr=enabled", "--gdr_anim_lod_profile=balanced",
    "--gdr_anim_scheduler=phase_buckets", "--gdr_anim_lod_buckets=4", "--gdr_anim_lod_lod0=bucket",
    "--profile=0", "--hud=0", "--quit=1", "--vat_buckets=64",
    "--flyby=1", "--flyby_timeline=0", "--sample_seconds=50", "--arm=tracy_$Tag"
)
if ($Extra -ne "") { $args += $Extra.Split(" ") }
Write-Host "Launching tracy benchmark: tag=$Tag capture_start=$CaptureStart capture_s=$CaptureSeconds scene=$Scene"
$bench = Start-Process -FilePath $Exe -ArgumentList $args -RedirectStandardOutput $outLog -RedirectStandardError $errLog -PassThru -NoNewWindow
$deadline = (Get-Date).AddSeconds(120)
$sampleStarted = $false
while ((Get-Date) -lt $deadline) {
    if (Test-Path $outLog) {
        $text = Get-Content $outLog -Raw -ErrorAction SilentlyContinue
        if ($text -match "ANIM_BENCH_SAMPLE_START") { $sampleStarted = $true; break }
    }
    if ($bench.HasExited) { break }
    Start-Sleep -Milliseconds 50
}
if (-not $sampleStarted) { if (-not $bench.HasExited) { try { $bench.Kill() } catch {} }; throw "benchmark did not reach SAMPLE_START (see $outLog / $errLog)" }
$sampleStartWall = Get-Date
if ($CaptureStart -gt 0) { Start-Sleep -Milliseconds ([int]($CaptureStart * 1000)) }
Write-Host ("Capturing {0}s at t~{1}s -> {2}" -f $CaptureSeconds, ((Get-Date) - $sampleStartWall).TotalSeconds, $trace)
$cap = Start-Process -FilePath $CaptureExe -ArgumentList @("-o", $trace, "-s", "$CaptureSeconds") -PassThru -NoNewWindow -RedirectStandardOutput $capOut -RedirectStandardError $capErr
if (-not $cap.WaitForExit(60000)) { try { $cap.Kill() } catch {}; Write-Host "capture process killed" }
Write-Host "Capture process exited; waiting for benchmark to finish"
if (-not $bench.WaitForExit(180000)) { try { $bench.Kill() } catch {}; throw "benchmark timeout" }
Start-Sleep -Milliseconds 300
if (-not (Test-Path $trace)) { throw "no trace produced" }
Write-Host ("trace: {0} ({1:N1} MiB)" -f $trace, ((Get-Item $trace).Length / 1MB))
if (Test-Path $ExportExe) { & $ExportExe $trace 2>$null | Set-Content -Path $csv; Write-Host ("csv: {0} ({1} lines)" -f $csv, (Get-Content $csv | Measure-Object -Line).Lines) }
Get-Content $capOut -ErrorAction SilentlyContinue
$line = Get-Content $outLog | Where-Object { $_ -match "ANIM_BENCH_RESULT" } | Select-Object -Last 1
if ($line) { Write-Host "RESULT present" } else { Write-Host "WARNING: no RESULT line" }
$e = Get-Content $errLog -ErrorAction SilentlyContinue | Where-Object { $_ -match "ERROR|FATAL" } | Select-Object -First 8
if ($e) { Write-Host ("ERRORS: " + ($e -join " | ")) }
