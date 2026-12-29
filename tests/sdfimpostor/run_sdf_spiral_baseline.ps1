param([string]$Counts = "10000,50000", [string]$Arms = "full,impostor", [int]$Run = 1, [double]$Distance = 8.0)
$ErrorActionPreference = "Continue"
$exe = "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe"
$proj = "W:\Work\Godot\animation-bench-webgpu"
$outDir = "W:\Work\Godot\.tmp\sdf_spiral_baseline"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Get-ChildItem $outDir -Filter "*1000050000*" -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($countText in ($Counts -split ",")) {
    $c = [int]$countText.Trim()
    if ($c -lt 1 -or $c -gt 200000) { Write-Output "INVALID_COUNT $c"; exit 2 }
    foreach ($arm in ($Arms -split ",")) {
        $arm = $arm.Trim()
        if ($arm -ne "full" -and $arm -ne "impostor") { Write-Output "INVALID_ARM $arm"; exit 2 }
        $dtag = if ([Math]::Abs($Distance - 8.0) -lt 0.001) { "" } else { "_d" + [int]$Distance }; $tag = "sdf_spiral_${arm}${dtag}_${c}_r${Run}"
        $log = Join-Path $outDir "$tag.log"
        $err = Join-Path $outDir "$tag.err.log"
        $imp = if ($arm -eq "impostor") { "1" } else { "0" }
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        & $exe --path $proj res://main.tscn --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync -- --gdr=enabled --gdr_anim_lod_profile=balanced --gdr_anim_scheduler=phase_buckets --gdr_anim_lod_buckets=4 --gdr_anim_lod_lod0=bucket --count=$c --models=4 --clip=Walk --anim=1 --terrain=1 --shadows=1 --sat=1 --sat_rep=sdf --sat_dir=res://sat/single96 --sat_shadow_map=0,0,0,0 --animator=mma --impostor=$imp --impostor_distance=$Distance --impostor_hysteresis=0.15 --impostor_transition=0 --flyby=1 --sample_seconds=50 --flyby_timeline=0 --profile=0 --gpu_txn=0 --hud=0 --arm=$tag --quit=1 1> $log 2> $err
        $code = $LASTEXITCODE
        $sw.Stop()
        $line = Get-Content $log -ErrorAction SilentlyContinue | Where-Object { $_ -match "^ANIM_BENCH_RESULT " } | Select-Object -Last 1
        if ($line) {
            $v=@{}; [regex]::Matches($line,'(?:^| )(\w+)=([^\s]+)') | ForEach-Object { $v[$_.Groups[1].Value]=$_.Groups[2].Value }
            Write-Output ("RESULT tag={0} exit={1} wall_s={2:N1} fps={3} med={4} p95={5} p99={6} frames={7} draws={8} prims={9} vram_peak={10} vram_delta={11} static_peak={12} static_delta={13} sys_delta={14} warmup_s={15}" -f $tag,$code,$sw.Elapsed.TotalSeconds,$v['avg_fps'],$v['median_frame_ms'],$v['p95_frame_ms'],$v['p99_frame_ms'],$v['frames'],$v['draws'],$v['primitives'],$v['vram_peak_mb'],$v['vram_delta_mb'],$v['static_peak_mb'],$v['static_delta_mb'],$v['sys_ram_delta_mb'],$v['warmup_s'])
        } else { Write-Output "NO_RESULT tag=$tag exit=$code" }
        $impLine = Get-Content $log -ErrorAction SilentlyContinue | Where-Object { $_ -match "^ANIM_BENCH_IMPOSTOR_RESULT " } | Select-Object -Last 1
        if ($impLine) { Write-Output $impLine }
    }
}
Write-Output "BATCH_DONE"

