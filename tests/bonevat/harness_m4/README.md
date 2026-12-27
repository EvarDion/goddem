# Bone VAT Milestone 4 compressed-asset harness snapshot

Committed snapshot of the live quantised-asset validation harness in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` plus the compressed sample
assets and recorded results. Live source files are byte-identical to this
snapshot:

- `bonevat_quantized_compute.glsl` - GPU decode of `bvat_quantized_v1`
  bitstream (smallest-three quaternion delta, per-track range-quantised
  translation/scale, constant-track metadata, LSB-first frame bits) into the
  RGBA32F palette.
- `bonevat_quantized_validate.gd` + `.tscn` - loads `.bvatq` payload and compact
  `.bvatq.json` metadata, uploads payload/clip/track/skeleton buffers, dispatches
  one compute workgroup, renders with the existing `bonevat_vertex_skin.gdshader`,
  compares isolated captures and palette readback against stock AnimationPlayer.
- `assets/human-priest_all_q10.bvatq` - 11,125-byte compressed bitstream payload
  for Idle/Walk/Run at 30 Hz (10-bit translation, 8-bit scale, constant tracks).
- `assets/human-priest_all_q10.bvatq.json` - 10,467-byte compact metadata
  (total 21,592 bytes vs 51,423-byte RGBA16F baseline total; 4.52x payload
  compression, 2.38x total-animation compression).
- `assets/human-priest_all_q10.skeleton.json` - shared skeleton reference asset.
- `assets/human-priest_all_q10.bvatq.validation.json` - C# quantisation quality
  report (vs baseline and direct source).
- `assets/human-priest_Walk_quant_sweep.json` - translation-bit sweep 6/8/10/12/16.
- `result_{Idle,Walk,Run}_q10.json` - Vulkan GPU-vs-stock validation reports.

## Running

First regenerate the compressed asset (full source uses the 2dogMT baker):

```powershell
$env:BONEVAT_QUANT_OUT = "W:\Work\Godot\animation-bench-webgpu\bonevat"
dotnet test "W:\Work\Godot\2dogMT\twodog.bonevat.tests\twodog.bonevat.tests.csproj" `
  --filter "FullyQualifiedName~WriteQuantizedRealBake" -v minimal --nologo
```

Then run the GPU compressed validation (native Vulkan, gpu-lock exclusive):

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 180 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" res://bonevat/bonevat_quantized_validate.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 960x540 --disable-vsync -- `
  --clip=Walk --samples=6 --shot_dir=W:\temp\bonevat_m4_walk
```

Options: `--clip=Idle|Walk|Run`, `--samples=N`, `--shot_dir=PATH`,
`--prefix=human-priest_all_q10`, `--asset_dir=DIR`, `--model=PATH`,
`--no_readback=1`. The harness depends on the M2 skin shader
`bonevat_vertex_skin.gdshader` in the same live `bonevat/` directory.

## Measured quality (Vulkan Forward+, RTX 3060, 960x540, 6 samples/clip)

| Clip | Max palette pos error | Max palette basis error | Min silhouette IoU | Max mask diff px |
|---|---:|---:|---:|---:|
| Idle | 0.008519 m | 0.006476 | 0.995923 | 148 |
| Walk | 0.005903 m | 0.005008 | 0.995577 | 151 |
| Run | 0.005925 m | 0.004615 | 0.994415 | 177 |

C# CPU validation (`quantized_vs_baseline`, 54 samples, 1,045,710 vertex
comparisons): max vertex error 0.003393 m, mean 0.000699 m, max bone position
0.003158 m, max rotation 0.002394 rad, max normal 0.006748 rad, max scale
error 0. Against direct glTF source: max vertex 0.015568 m (RGBA16F baseline
0.014339 m), max rotation 0.068746 rad (baseline 0.067466 rad). The compressed
GPU path renders visually equivalent within these documented tolerances; the
RGBA16F baseline remains available as the correctness reference.
