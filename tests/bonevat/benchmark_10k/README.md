# Bone VAT 10K benchmark prototype (experimental, post-M6 indication)

Experimental 10,000-avatar benchmark mode integrated with the existing
animation benchmark (`W:\Work\Godot\animation-bench-webgpu\main.gd`, left
unchanged) and the official SAT single96 shadow pipeline. This is a working
prototype indication requested after Milestone 6, not a complete production
optimisation pass.

## Delivered prototype

- `bonevat_bench_10k.gd` + `.tscn`: subclass of `res://main.gd` that reuses the
  existing 10,000-avatar grid, camera, world environment, SAT shadow atlas
  pipeline (same single96 SDF atlases and shader config), RuntimeProfiler,
  memory/VRAM counters, HUD and `ANIM_BENCH_*` reporting. It replaces the
  per-avatar `Skeleton3D` + `AnimationPlayer` + skinned `MeshInstance3D` scene
  trees with:
  - one shared Bone VAT animation asset (`human-priest_all` RGBA16F, 4
    compatible model skeleton reference poses),
  - shared palette rows for `models * vat_buckets` = `4 * 64 = 256` rows
    (66 texels wide RGBA32F = 270,336 B palette) reconstructed by one batched
    `bonevat_crowd_compute.glsl` dispatch per frame (256 workgroups, ~3-9 us
    CPU recording time),
  - 33 `MultiMeshInstance3D` nodes (one per source skinned mesh part across
    the four models; 2,500 instances each at 10K) skinned by
    `bonevat_multimesh_skin.gdshader` using per-instance custom data holding
    the initial phase offset and a shared timeline phase uniform,
  - shared timeline clock driving both the VAT vertex shader phase and SAT
    shadow `sat_phase_offset`; nearest-bucket phase quantisation uses the M5
    rule (`bucket = round(phase * buckets) % buckets`; default 64 buckets),
  - flat unshaded per-model tint colors and non-skinned attachment props are
    hidden (as in M2-M6 harnesses).
- `bonevat_crowd_compute.glsl`: unchanged Milestone 3 shared-palette compute
  shader copy (dependency for self-contained snapshot).
- `run_bench_vram.ps1`: benchmark runner with 100 ms `nvidia-smi` polling for
  actual GPU VRAM/utilization alongside engine-reported memory.
- `results_summary.json`: per-run and median comparison results for the three
  alternating 10K pairs; raw logs and PNG captures remain in `W:\Work\Godot\.tmp\bonevat-10k-bench\`
  and `W:\temp\bonevat_10k_*.png`.

## Benchmark method

- Hardware/software: NVIDIA GeForce RTX 3060 12 GB, Vulkan Forward+, 1280x720,
  uncapped (`--disable-vsync`), native pinned release
  `4.8.stable.mono.2dog.b52.9965507f5` (`2026-12-27.1`).
- Workload (identical for both arms except VAT vs original scene script):
  `count=10000`, `clip=Walk`, `anim=1`, `models=4`, `shadows=1`,
  `sat=1`, `sat_rep=sdf`, `sat_dir=res://sat/single96`,
  `sat_shadow_map=0,0,0,0` (all 10,000 shadows from the SAT single96 atlas),
  `gdr=enabled`, `gdr_anim_lod_profile=balanced`,
  `gdr_anim_scheduler=phase_buckets`, `gdr_anim_lod_buckets=4`,
  `gdr_anim_lod_lod0=bucket`, `profile=1`, `profile_nodes=64`,
  `sample_seconds=5`, `hud=0`, `quit=1`.
- Arms:
  - **original_opt**: existing `main.tscn` stock scene tree +
    `AnimationPlayer`/`Skeleton3D`/skinned meshes running on the optimized
    GDR-enabled engine build ("built-in optimized animation mode").
  - **vat_b64**: `bonevat_bench_10k.tscn` VAT MultiMesh prototype, 64 buckets.
- 3 alternating pairs (`orig_p1`, `vat_p1`, `orig_p2`, `vat_p2`, `orig_p3`,
  `vat_p3`), all exit code 0, `counter_ok=true`. The VAT arm logged no errors or
  warnings; the original optimized arm logged one existing engine shutdown
  error at process exit (`Found open draw list at the end of the frame ... at
  RenderingDevice::_end_frame`), after the report was written, in all three
  runs. Metrics were unaffected. Note: baseline printed skeleton/skinned-mesh
  counters include the known SAT `_collect_nodes` double-count
  (20,000/165,000/205,000); actual scene is 10,000 avatars with the four source
  models. VAT reports 0 scene-tree skeletons and 33 MultiMesh nodes.

## Results (median of 3 alternating 10K pairs, 5 s sample each)

| Metric | original_opt (built-in optimized) | vat_b64 (Bone VAT prototype) | Difference |
|---|---:|---:|---:|
| Average FPS (verified wall-clock) | **33.75 FPS** (values 33.85/33.08/33.75) | **92.20 FPS** (92.20/92.21/92.04) | **+58.45 FPS / 2.73x / +173.2%** |
| Average wall frame time | 29.63 ms | 10.85 ms | -18.78 ms / -63.4% |
| Median wall frame time | 25.70 ms | 10.77 ms | -14.93 ms / -58.1% |
| p95 / p99 wall frame time | 35.06 / 144.50 ms | 11.38 / 11.75 ms | -23.68 / -132.75 ms |
| RuntimeProfiler frame time | **26.135 ms** (28.81/26.14/25.71) | **10.726 ms** (10.73/10.71/10.75) | **-15.41 ms / -59.0%** |
| RuntimeProfiler engine CPU / process | 26.106 ms | 10.716 ms | -15.39 ms |
| RuntimeProfiler render GPU | 16.792 ms | 10.698 ms | -6.09 ms |
| RuntimeProfiler scene_tree_process | 16.099 ms (AnimationMixer 7.57 ms) | 0.048 ms (no mixer) | -16.05 ms |
| RuntimeProfiler render CPU submit | 9.106 ms | 0.183 ms | -8.92 ms |
| Engine VRAM peak | **4,103.57 MB** | **104.33 MB** | **-3,999.24 MB / -97.5% / 39.3x lower** |
| Engine buffer peak | 3,758.3 MB | 23.5 MB | -3,734.8 MB |
| Actual GPU VRAM peak (`nvidia-smi`) | **5,694 MiB** | **2,019 MiB** | **-3,675 MiB / -64.5%** |
| Actual GPU VRAM delta from idle | **4,107 MiB** | **432 MiB** | **-3,675 MiB / -89.5% / 9.51x lower** |
| Engine system RAM delta (peak-start) | 2,157.6 MB | 200.2 MB | -1,957.5 MB / -90.7% |
| Draws | 100,009 | 40 | -99.96% |
| Primitives | 22,027,671 | 334,452 | -98.5% |
| Mean GPU utilization (`nvidia-smi`) | 20.0% | 77.2% | +57.2 points |
| Peak GPU utilization | 73-100% | 100% | same peak |

Per-run values are in `results_summary.json`. The baseline is CPU-bound
(RuntimeProfiler CPU frame 26.1 ms vs render GPU 16.8 ms; mean GPU util ~20%),
while the VAT prototype is GPU-bound (CPU frame 10.7 ms, render GPU 10.7 ms,
opaque/depth passes ~5.7/4.9 ms; mean GPU util ~77%). GPU work is dominated by
rendering the 10K instances + shadow quads, not VAT palette reconstruction
(compute dispatch CPU record ~3-9 us; palette 270 KB).

## Key caveats / interpretation

- This compares the complete working prototypes, not VAT animation in
  isolation. The VAT arm reduces animation CPU cost (no per-avatar
  `AnimationPlayer`/`Skeleton3D` evaluation, no skinning upload) AND collapses
  82,500+ individual skinned mesh draws into 33 MultiMesh draws (~100,009 ->
  40 draws). That render batching/MultiMesh instancing is a major contributor
  to the CPU/frame-time/VRAM gain; the spec's shared skinned geometry stage
  (M7) and full engine integration are not separately isolated here.
- VAT arm uses 64 phase buckets (M5 quantisation) and a persistent shared
  palette; baseline advances exact phases via `AnimationPlayer`. VAT hides
  non-skinned attachment props and uses flat unshaded materials (no PBR
  textures/lighting), while baseline keeps full GLB materials/props; the
  prototype therefore shows an upper-bound indication for the VAT architecture,
  not an apples-to-apples final rendering-quality comparison.
- VAT arm currently supports static camera/sun/move=0 benchmark path and
  Walk/Idle/Run clips from the baked human-priest asset; moving-root/spin,
  terrain and runtime clip-switch tests are not implemented for the benchmark
  subclass. Shadows are rendered via the same official SAT single96 SDF atlas
  path and pure-atlas map `0,0,0,0` in both arms so animation differences are
  isolated from native-vs-atlas shadow selection.
- WebGPU unavailable in current pin; all measurements are Vulkan Forward+ on
  RTX 3060. No engine C++ or production defaults were changed.
- Engine `TOTAL_PRIMITIVES_IN_FRAME` for MultiMesh instancing is not directly
  comparable to per-instance mesh primitive counts; draw-call reduction
  (100,009 -> 40) is a directly reported draw count. Follow-up attribution and
  crossover results are in `tests/bonevat/benchmark_attrib/`.

## Reproduce

Run through the GPU coordinator (always exclusive for benchmarks):

```powershell
# Original optimized built-in arm
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 360 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_bench_vram.ps1" `
  -Scene "res://main.tscn" -Arm "original_opt" -Count 10000 -SampleSeconds 5 `
  -OutLog "W:\Work\Godot\.tmp\bench_orig.log" -ErrLog "W:\Work\Godot\.tmp\bench_orig.err.log" `
  -VramJson "W:\Work\Godot\.tmp\bench_orig.vram.json"

# VAT MultiMesh arm
# same command with -Scene "res://bonevat/bonevat_bench_10k.tscn" -Arm "vat_b64" -VatBuckets 64
```

Equivalent direct Godot args are listed at the top of `bonevat_bench_10k.gd`.
