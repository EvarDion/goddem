# Bone VAT attribution controls and crowd-size crossover (experimental, post-M6)

Follow-up work after the post-M6 10K benchmark indication, requested to
separate the contributions of built-in animation cost, material/prop parity and
MultiMesh batching, and to find where the VAT prototype wins or loses across
crowd sizes. All controls are opt-in benchmark fixtures; `main.gd` and engine
C++ / production defaults remain unchanged.

## Delivered controls

- `bonevat_flat_parity.gdshader`: flat unshaded per-model tint shader matching
  the VAT arm's unshaded flat output without palette lookup or Compute.
- `bonevat_builtin_flat.gd` + `.tscn`: stock built-in optimized arm
  (`AnimationPlayer` / `Skeleton3D` / per-avatar skinned `MeshInstance3D` scene
  tree, unchanged spawning/animation) with VAT-parity rendering: skinned meshes
  keep their scene-tree skinning but use the flat unshaded per-model tint, and
  non-skinned attachment props are hidden. This isolates material/prop work and
  batching effects while keeping the built-in animation system.
- `bonevat_bench_10k.gd` (updated, backward-compatible): add opt-in
  `--vat_plain_mm=1` plain MultiMesh rendering-floor control. It reuses the same
  33 MultiMeshes, source meshes and flat tints but uses the flat parity shader,
  skips VAT assets/Compute pipeline/palette dispatch and skips palette vertex
  skinning. Default `--vat_plain_mm=0` preserves the original VAT prototype
  behaviour and reporting; READY/RESULT lines append `dispatch_per_frame=` and
  `plain_mm=`.
- `run_bench_vram.ps1`: added `-Anim`, `-Clip`, `-Models`, `-VatPlainMm`
  switches (defaults preserve the previous fixed 10K workload).
- `run_attribution.ps1`, `run_crossover.ps1`: reproducible orchestration
  scripts for the 3-repetition attribution matrix and 3-repetition size sweep
  (run under the exclusive GPU lock).
- `results_attribution.json`: per-run and median results for 21 10K runs.
- `results_crossover.json`: per-run and median results for 36 runs across
  100/500/1000/2500/5000/10000 avatars.

## Workload

Same fixed workload as the post-M6 10K benchmark: RTX 3060 12 GB, Vulkan
Forward+, 1280x720 uncapped, pinned native release
`4.8.stable.mono.2dog.b52.9965507f5` (`2026-12-27.1`), 4 models, Walk clip,
SAT single96 SDF pure-atlas shadows (`sat_shadow_map=0,0,0,0`),
`gdr=enabled`, balanced phase-buckets=4, `profile=1`, `sample_seconds=5`,
3 alternating repetitions per arm/size. All 57 runs exited 0 with
`counter_ok=true`. Original stock arms log the known engine shutdown error
`Found open draw list at the end of the frame` after reporting in every run;
new control and VAT arms log none. Metrics are unaffected.

## Attribution results (10K, median of 3 repetitions)

| Arm | Avg FPS | Median wall ms | Profiler frame ms | CPU ms | Render GPU ms | Render CPU submit ms | Draws | Engine VRAM MB | Actual GPU peak/delta MiB | Mean GPU util |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `original_opt` | 33.50 | 26.23 | 27.083 | 27.054 | 17.384 | 9.180 | 100,009 | 4,135.6 | 5,172 / 4,108 | 19.7% |
| `original_frozen` (`anim=0`) | 79.50 | 12.01 | 11.994 | 11.991 | 11.937 | 7.983 | 100,009 | 4,028.3 | 5,172 / 4,108 | 30.0% |
| `builtin_flat` | 31.57 | 27.71 | 27.058 | 27.026 | 11.568 | 12.345 | 82,507 | 4,135.0 | 5,172 / 4,108 | 15.8% |
| `builtin_flat_frozen` | 97.16 | 9.84 | 10.107 | 10.091 | 7.290 | 8.264 | 82,507 | 4,027.5 | 5,172 / 4,108 | 23.9% |
| `vat_b64` | 90.48 | 10.87 | 11.124 | 11.114 | 11.080 | 0.201 | 40 | 104.3 | 1,497 / 433 | 77.3% |
| `vat_b64_frozen` (`anim=0`) | 90.47 | 10.82 | 10.730 | 10.698 | 10.708 | 0.248 | 40 | 104.3 | 1,463 / 432 | 76.1% |
| `vat_plain_mm` (static floor) | 111.86 | 8.72 | 9.051 | 9.035 | 9.018 | 0.160 | 40 | 104.0 | 1,463 / 263 | 78.0% |

### What the controls attribute

- **Built-in active animation cost is the dominant original-arm cost.**
  Freezing the stock arm (`anim=1 -> 0`) raises 33.50 -> 79.50 FPS and cuts
  RuntimeProfiler frame 27.083 -> 11.994 ms (~15.1 ms/frame), with
  `animation_mixer` ~7.15 ms, scene-tree process 15.5 -> 2.8 ms, and render GPU
  17.4 -> 11.9 ms. Built-in flat parity shows the same pattern: 27.058 ->
  10.107 ms (~17.0 ms/frame active animation cost) and GPU 11.6 -> 7.3 ms.
- **Material/prop parity is GPU-only at 10K.** Hiding non-skinned props and
  switching to flat unshaded tints (`original_opt` -> `builtin_flat`) reduces
  draws 100,009 -> 82,507, primitives ~22.03M -> ~18.17M and render GPU
  17.384 -> 11.568 ms (~5.8 ms), but CPU/frame time stays ~27 ms because the
  built-in animation/scene-tree cost still dominates. VRAM stays ~4.1 GB
  because the built-in arm still instantiates full GLB resources; this control
  is about rendering work, not asset memory.
- **VAT removes the built-in animation and draw-submission bottleneck.**
  `vat_b64` vs `original_opt`: 33.50 -> 90.48 FPS (+170.1%),
  profiler frame 27.083 -> 11.124 ms, CPU submit 9.180 -> 0.201 ms, draws
  100,009 -> 40, engine VRAM 4,135.6 -> 104.3 MB, actual GPU VRAM delta
  4,108 -> 433 MiB. Against `builtin_flat` the FPS gain is 31.57 -> 90.48
  (+186.6%); render GPU is slightly lower (11.568 -> 11.080 ms) while CPU
  animation/submission cost disappears.
- **Active VAT animation is cheap at 10K.** `vat_b64` vs `vat_b64_frozen`
  changes profiler frame by only ~0.39 ms (11.124 vs 10.730 ms; GPU +0.37 ms;
  ~90.5 FPS both). The palette compute dispatch was ~3-9 us CPU in the
  earlier 10K run.
- **VAT palette/skinning path costs ~1.7 ms GPU over a plain MultiMesh floor.**
  `vat_b64_frozen` vs `vat_plain_mm` (same 33 MultiMeshes/draws/flat tints,
  no palette compute or palette vertex skinning) is 10.708 vs 9.018 ms render
  GPU and 10.730 vs 9.051 ms profiler frame. So at 10K roughly ~9.0 ms is the
  instanced rendering floor and ~1.7 ms is the VAT palette/vertex-skin path
  (plus ~0.4 ms active phase motion). This identifies the GPU-bound VAT cost
  for the next optimisation pass.

## Crossover sweep results (median of 3 repetitions per size)

| Count | Arm | Avg FPS | Median wall ms | Profiler frame ms | Render GPU ms | Draws | Engine VRAM MB | Actual GPU peak/delta MiB | VAT vs original |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | original | 1,119.76 | 0.86 | 0.851 | 0.784 | 1,011 | 131.7 | 1,417 / 357* | - |
| 100 | vat_b64 | 1,242.54 | 0.78 | 0.750 | 0.706 | 42 | 92.2 | 1,493 / 433* | **+11.0%** |
| 500 | original | 530.04 | 1.86 | 1.907 | 1.775 | 5,011 | 291.2 | 1,873 / 779* | - |
| 500 | vat_b64 | 474.44 | 2.05 | 2.052 | 1.987 | 42 | 92.7 | 1,493 / 433* | **-10.5%** |
| 1,000 | original | 338.28 | 2.95 | 2.755 | 2.758 | 10,010 | 492.0 | 1,846 / 582* | - |
| 1,000 | vat_b64 | 319.40 | 3.05 | 3.053 | 2.996 | 41 | 93.2 | 1,493 / 433* | **-5.6%** |
| 2,500 | original | 161.09 | 6.06 | 5.834 | 5.480 | 25,009 | 1,106.7 | 2,423 / 1,126 | - |
| 2,500 | vat_b64 | 230.87 | 4.24 | 4.227 | 4.164 | 40 | 95.2 | 1,493 / 433 | **+43.3%** |
| 5,000 | original | 74.54 | 12.42 | 12.186 | 9.537 | 50,009 | 2,131.6 | 3,379 / 2,319 | - |
| 5,000 | vat_b64 | 138.56 | 7.07 | 7.059 | 6.994 | 40 | 98.2 | 1,493 / 433 | **+85.9%** |
| 10,000 | original | 31.59 | 28.53 | 30.785 | 17.484 | 100,009 | 4,135.6 | 5,168 / 4,104 | - |
| 10,000 | vat_b64 | 90.88 | 10.80 | 10.863 | 10.823 | 40 | 104.3 | 1,493 / 433 | **+187.7%** |

\* Actual GPU VRAM delta at small counts is noisy because the process-start
snapshot and driver allocation reuse vary between runs; use engine VRAM peak
for small-count comparisons.

Findings:

- VAT + MultiMesh is **slower at 500 and 1,000** (-10.5% / -5.6% FPS in this
  dataset) and roughly neutral/slightly faster at 100 (+11.0%, with much lower
  draws and engine VRAM).
- VAT becomes clearly faster by **2,500** (+43.3%) and scales strongly at
  5,000 (+85.9%) and 10,000 (+187.7%).
- Engine VRAM stays ~92-104 MB across all sizes for VAT, while the stock arm
  grows to ~4.14 GB at 10K.
- The 10K values differ slightly from the earlier post-M6 10K run (e.g.
  original ~31.6 vs 33.75 FPS, VAT ~90.9 vs 92.2 FPS), showing normal
  run-to-run variance; compare medians within a single dataset and keep the
  earlier indication as a separate measurement.

## Caveats

- These are opt-in benchmark attribution controls, not final rendering or
  production paths. The flat-parity arms intentionally change appearance and
  hide attachment props; they are not visual-quality comparisons.
- `vat_plain_mm` is a static rendering floor, not an animated alternative.
- Engine `TOTAL_PRIMITIVES_IN_FRAME` for MultiMesh instancing is not directly
  comparable to per-instance mesh primitive counts; draw-call reduction
  (100,009 -> 40) is a directly reported draw count.
- VAT still uses 64 phase buckets, flat unshaded tints, hidden non-skinned
  props, static camera/sun/`move=0` benchmark path and the baked human-priest
  Walk/Idle/Run assets. Full Scenario A-D benchmark validation, M7 shared
  skinned geometry, WebGPU validation (no runtime in current pin) and engine
  C++ integration remain follow-ups.
- No engine C++ or production defaults changed; `main.gd` unchanged.

## Reproduce

Run through the GPU coordinator (exclusive for benchmarks), for example:

```powershell
# Attribution matrix (21 runs)
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_attribution.ps1" -StartRep 1 -Reps 3

# Crossover sweep (36 runs)
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_crossover.ps1" -StartRep 1 -Reps 3
```

The snapshot copies of the orchestration scripts accept `-OutDir` and
`-Runner` overrides; raw logs/VRAM JSON remain in
`W:\Work\Godot\.tmp\bonevat-attrib\attrib\` and
`W:\Work\Godot\.tmp\bonevat-attrib\crossover\`. Note the RUN path above uses
the live `bonevat\run_attribution.ps1` / `run_crossover.ps1`; keep those in
sync with this snapshot.

## Note on earlier `benchmark_10k/` snapshot

`tests/bonevat/benchmark_10k/` remains the historical snapshot of the original
post-M6 10K prototype. The live `animation-bench-webgpu/bonevat/` files were
extended with the backward-compatible attribution controls above and are
mirrored in this `benchmark_attrib/` snapshot.
