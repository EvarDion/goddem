param(
    [string]$Exe = "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe",
    [string]$Project = "W:\Work\Godot\animation-bench-webgpu",
    [int]$Count = 100000,
    [int]$VatBuckets = 64,
    [string]$Clip = "Walk",
    [int]$Models = 4,
    [string]$Preset = "",
    [switch]$NoCull,
    [double]$SampleSeconds = 5.0,
    [switch]$AutoQuit,
    [switch]$NoHud,
    [string]$Shot = "",
    [string]$LogPath = "",
    [string]$Arm = "vat_100k_terrain_manual"
)

$ErrorActionPreference = "Stop"
$arguments = @(
    "--path", $Project,
    "res://bonevat/bonevat_bench_100k_terrain.tscn",
    "--rendering-method", "forward_plus",
    "--rendering-driver", "vulkan",
    "--resolution", "1280x720",
    "--disable-vsync",
    "--",
    "--count=$Count",
    "--terrain=1",
    "--clip=$Clip",
    "--anim=1",
    "--models=$Models",
    "--shadows=1",
    "--sat=1",
    "--sat_rep=sdf",
    "--sat_dir=res://sat/single96",
    "--sat_shadow_map=0,0,0,0",
    "--profile=1",
    "--profile_nodes=64",
    "--sample_seconds=$SampleSeconds",
    "--vat_buckets=$VatBuckets",
    "--arm=$Arm"
)
if ($Preset -ne "") {
    $arguments += "--cam_preset=$Preset"
}
if ($NoCull) {
    $arguments += "--render_cull=0"
}
if ($AutoQuit) {
    $arguments += "--quit=1"
}
if ($NoHud) {
    $arguments += "--hud=0"
}
if ($Shot -ne "") {
    $arguments += "--shot=$Shot"
}
if ($LogPath -ne "") {
    & $Exe @arguments *> $LogPath
} else {
    & $Exe @arguments
}
exit $LASTEXITCODE
