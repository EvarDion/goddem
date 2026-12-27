param(
    [int]$StartRep = 1,
    [int]$Reps = 3,
    [int]$Count = 10000,
    [int]$SampleSeconds = 5,
    [string]$Runner = "W:\Work\Godot\animation-bench-webgpu\bonevat\run_bench_vram.ps1",
    [string]$OutDir = "W:\Work\Godot\.tmp\bonevat-attrib\attrib"
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$arms = @(
    @{ Name = "original_opt"; Scene = "res://main.tscn"; Anim = 1; VatPlain = 0; Buckets = 64 },
    @{ Name = "original_frozen"; Scene = "res://main.tscn"; Anim = 0; VatPlain = 0; Buckets = 64 },
    @{ Name = "builtin_flat"; Scene = "res://bonevat/bonevat_builtin_flat.tscn"; Anim = 1; VatPlain = 0; Buckets = 64 },
    @{ Name = "builtin_flat_frozen"; Scene = "res://bonevat/bonevat_builtin_flat.tscn"; Anim = 0; VatPlain = 0; Buckets = 64 },
    @{ Name = "vat_b64"; Scene = "res://bonevat/bonevat_bench_10k.tscn"; Anim = 1; VatPlain = 0; Buckets = 64 },
    @{ Name = "vat_b64_frozen"; Scene = "res://bonevat/bonevat_bench_10k.tscn"; Anim = 0; VatPlain = 0; Buckets = 64 },
    @{ Name = "vat_plain_mm"; Scene = "res://bonevat/bonevat_bench_10k.tscn"; Anim = 0; VatPlain = 1; Buckets = 64 }
)
for ($rep = $StartRep; $rep -le $Reps; $rep++) {
    $ordered = $arms
    if (($rep % 2) -eq 0) {
        $ordered = @()
        for ($k = $arms.Count - 1; $k -ge 0; $k--) { $ordered += $arms[$k] }
    }
    foreach ($arm in $ordered) {
        $name = "{0}_p{1}" -f $arm.Name, $rep
        Write-Output ("START {0}" -f $name)
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner `
            -Scene $arm.Scene -Arm $arm.Name -Count $Count -SampleSeconds $SampleSeconds `
            -Anim $arm.Anim -VatPlainMm $arm.VatPlain -VatBuckets $arm.Buckets `
            -OutLog (Join-Path $OutDir ($name + ".log")) `
            -ErrLog (Join-Path $OutDir ($name + ".err.log")) `
            -VramJson (Join-Path $OutDir ($name + ".vram.json"))
        Write-Output ("DONE {0} exit={1}" -f $name, $LASTEXITCODE)
    }
}
