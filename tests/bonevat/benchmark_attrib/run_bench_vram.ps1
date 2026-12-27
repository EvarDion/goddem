param(
    [string]$Exe = "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe",
    [string]$Project = "W:\Work\Godot\animation-bench-webgpu",
    [string]$Scene = "res://bonevat/bonevat_bench_10k.tscn",
    [string]$Arm = "vat",
    [int]$SampleSeconds = 5,
    [int]$Count = 10000,
    [int]$VatBuckets = 64,
    [int]$Anim = 1,
    [string]$Clip = "Walk",
    [int]$Models = 4,
    [int]$VatPlainMm = 0,
    [string]$Shot = "",
    [string]$OutLog = "W:\Work\Godot\.tmp\bench_run.log",
    [string]$ErrLog = "W:\Work\Godot\.tmp\bench_run.err.log",
    [string]$VramJson = "W:\Work\Godot\.tmp\bench_vram.json"
)

$ErrorActionPreference = "Stop"
$arguments = @(
    "--path", $Project, $Scene,
    "--rendering-method", "forward_plus",
    "--rendering-driver", "vulkan",
    "--resolution", "1280x720",
    "--disable-vsync",
    "--",
    "--count=$Count",
    "--clip=$Clip",
    "--anim=$Anim",
    "--models=$Models",
    "--shadows=1",
    "--sat=1",
    "--sat_rep=sdf",
    "--sat_dir=res://sat/single96",
    "--sat_shadow_map=0,0,0,0",
    "--gdr=enabled",
    "--gdr_anim_lod_profile=balanced",
    "--gdr_anim_scheduler=phase_buckets",
    "--gdr_anim_lod_buckets=4",
    "--gdr_anim_lod_lod0=bucket",
    "--profile=1",
    "--profile_nodes=64",
    "--sample_seconds=$SampleSeconds",
    "--hud=0",
    "--quit=1",
    "--arm=$Arm",
    "--vat_buckets=$VatBuckets"
)
if ($VatPlainMm -ne 0) {
    $arguments += "--vat_plain_mm=$VatPlainMm"
}
if ($Shot -ne "") {
    $arguments += "--shot=$Shot"
}

function Read-GpuStats {
    $out = & nvidia-smi --query-gpu=memory.used,memory.total,utilization.gpu --format=csv,noheader,nounits 2>$null
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($out)) {
        return @{ mem = 0; total = 0; util = 0 }
    }
    $parts = ($out | Select-Object -First 1).Split(",") | ForEach-Object { $_.Trim() }
    return @{
        mem = [int]$parts[0]
        total = [int]$parts[1]
        util = [int]$parts[2]
    }
}

Remove-Item $OutLog -ErrorAction SilentlyContinue
Remove-Item $ErrLog -ErrorAction SilentlyContinue
Remove-Item $VramJson -ErrorAction SilentlyContinue
$startStats = Read-GpuStats
$proc = Start-Process -FilePath $Exe -ArgumentList $arguments -PassThru -NoNewWindow `
    -RedirectStandardOutput $OutLog -RedirectStandardError $ErrLog
$memSamples = New-Object System.Collections.Generic.List[int]
$utilSamples = New-Object System.Collections.Generic.List[int]
$peakMem = $startStats.mem
$peakUtil = 0
$memSamples.Add($startStats.mem)
$utilSamples.Add($startStats.util)
while (-not $proc.HasExited) {
    $s = Read-GpuStats
    if ($s.mem -gt $peakMem) { $peakMem = $s.mem }
    if ($s.util -gt $peakUtil) { $peakUtil = $s.util }
    $memSamples.Add($s.mem)
    $utilSamples.Add($s.util)
    Start-Sleep -Milliseconds 100
}
$proc.WaitForExit()
$exitCode = 0
try {
    if ($null -ne $proc.ExitCode) { $exitCode = [int]$proc.ExitCode }
} catch { $exitCode = 0 }
$endStats = Read-GpuStats
$meanUtil = 0.0
if ($utilSamples.Count -gt 0) {
    $sum = 0
    foreach ($value in $utilSamples) { $sum += $value }
    $meanUtil = [double]$sum / [double]$utilSamples.Count
}
$result = [ordered]@{
    arm = $Arm
    scene = $Scene
    exit_code = $exitCode
    sample_seconds = $SampleSeconds
    count = $Count
    vram_total_mib = $startStats.total
    vram_start_mib = $startStats.mem
    vram_peak_mib = $peakMem
    vram_end_mib = $endStats.mem
    vram_delta_mib = $peakMem - $startStats.mem
    gpu_util_peak_pct = $peakUtil
    gpu_util_mean_pct = [math]::Round($meanUtil, 2)
    gpu_poll_samples = $memSamples.Count
    stdout = $OutLog
    stderr = $ErrLog
}
$result | ConvertTo-Json | Set-Content -Path $VramJson -Encoding UTF8
Write-Output ("BENCH_VRAM arm={0} exit={1} start_mib={2} peak_mib={3} delta_mib={4} util_peak={5} util_mean={6} samples={7}" -f $Arm, $exitCode, $startStats.mem, $peakMem, ($peakMem - $startStats.mem), $peakUtil, $result.gpu_util_mean_pct, $memSamples.Count)
exit $exitCode
