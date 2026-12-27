param(
    [int]$StartRep = 1,
    [int]$Reps = 3,
    [int]$SampleSeconds = 5,
    [string]$Runner = "W:\Work\Godot\animation-bench-webgpu\bonevat\run_bench_vram.ps1",
    [string]$OutDir = "W:\Work\Godot\.tmp\bonevat-attrib\crossover"
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$counts = @(100, 500, 1000, 2500, 5000, 10000)
$arms = @(
    @{ Name = "original_opt"; Scene = "res://main.tscn"; Anim = 1; VatPlain = 0; Buckets = 64 },
    @{ Name = "vat_b64"; Scene = "res://bonevat/bonevat_bench_10k.tscn"; Anim = 1; VatPlain = 0; Buckets = 64 }
)
for ($rep = $StartRep; $rep -le $Reps; $rep++) {
    $sizeOrder = $counts
    if (($rep % 2) -eq 0) {
        $sizeOrder = @()
        for ($k = $counts.Count - 1; $k -ge 0; $k--) { $sizeOrder += $counts[$k] }
    }
    foreach ($count in $sizeOrder) {
        $armOrder = $arms
        if (($rep % 2) -eq 0) {
            $armOrder = @()
            for ($k = $arms.Count - 1; $k -ge 0; $k--) { $armOrder += $arms[$k] }
        }
        foreach ($arm in $armOrder) {
            $name = "{0}_{1}_p{2}" -f $arm.Name, $count, $rep
            Write-Output ("START {0}" -f $name)
            & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner `
                -Scene $arm.Scene -Arm $arm.Name -Count $count -SampleSeconds $SampleSeconds `
                -Anim $arm.Anim -VatPlainMm $arm.VatPlain -VatBuckets $arm.Buckets `
                -OutLog (Join-Path $OutDir ($name + ".log")) `
                -ErrLog (Join-Path $OutDir ($name + ".err.log")) `
                -VramJson (Join-Path $OutDir ($name + ".vram.json"))
            Write-Output ("DONE {0} exit={1}" -f $name, $LASTEXITCODE)
        }
    }
}
