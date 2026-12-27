# Bone VAT 100,000-avatar irregular-terrain manual benchmark (experimental, 2026-12-28)

Separate manual stress-test level added after the 10K VAT prototype. It is
**not** part of the 100..10K benchmark sweep and does not change engine
production defaults or the pinned release `2026-12-27.1`.

## Delivered files (live copies)

- `bonevat_bench_100k_terrain.gd` + `.tscn` (live:
  `animation-bench-webgpu/bonevat/`): extends the VAT benchmark with 100K
  defaults, the benchmark's procedural irregular terrain, terrain-conforming
  SAT single96 shadows, a compact manual HUD, camera presets, interactive
  controls and spatial chunk close-up LOD culling.
- `bonevat_bench_10k.gd` + `.tscn` (updated): VAT prototype now places
  avatars/MultiMeshes on terrain when `--terrain=1` instead of rejecting
  terrain; flat-ground default behaviour is unchanged.
- `bonevat_multimesh_skin.gdshader` (updated): optional
  `render_cull_radius` vertex cull (default 0 = off) using `MODEL_MATRIX`
  instance origin and `CAMERA_POSITION_WORLD`.
- `sat_shadow_terrain_distance.gdshader` (updated): optional
  `render_cull_radius` vertex cull for terrain SAT shadow slots (default 0 =
  off); place in `animation-bench-webgpu/sat/`.
- `bonevat_crowd_compute.glsl`: unchanged palette compute dependency.
- `run_100k_terrain.ps1`: launcher preset for the 100K manual scene.
- `results_100k_terrain.json`: structured measurements for the runs below.

## Launch

Run under the exclusive GPU coordinator. The launcher leaves the window open
and enables the HUD; use the close button / Alt+F4 to exit.

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_100k_terrain.ps1"
```

Optional switches: `-Preset close|low|wide`, `-NoCull` (raw full-crowd
rendering everywhere), `-AutoQuit -SampleSeconds N -NoHud -Shot path` for
automated captures, `-LogPath path` to capture stdout/stderr.

Controls (window focus):

- Camera: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom, W/A/S/D move,
  Q/E rotate, R/F elevation, Shift fast, Home reset. The camera is kept above
  the terrain heightfield.
- Sun: Left/Right yaw, Up/Down pitch, L auto-orbit, G reset. (Changing the sun
  at 100K triggers the base SAT 100K scan/rebuild cadence; camera-only
  inspection is much smoother.)
- `C`: toggle close-up render-distance LOD culling (HUD shows active radius and
  visible count; FPS with culling active is a culled-close-up FPS).
- `F1`: toggle SAT LOD debug tint (sliders are suppressed in this compact HUD).

## Workload

- 100,000 avatars, 317x316 grid, 1.8 m spacing (570.6 m grid extent), 4 models
  round-robin (elf-hunter, dwarf-knight, dwarf-berserker, human-priest), Walk
  clip, VAT 64 phase buckets, shared 4x64 palette, 33 VAT MultiMeshes.
- Procedural irregular terrain from `main.gd`: 827.37 m extent, 160 cells
  (5.171 m cells), amplitude 5.0 m, height range -7.84..2.01 m, 51,200
  triangles, flat under-plane edge-leak check. Every avatar root and VAT
  instance is placed at the terrain triangle-interpolated height.
- Terrain-conforming SAT single96 SDF shadows (`sat_rep=sdf`,
  `sat_dir=res://sat/single96`, pure-atlas map `0,0,0,0`), 25,000 fixed slots
  per model, 8x8 terrain grid per shadow slot, shared timeline phase with VAT.
- Engine: pinned native release `2026-12-27.1` (`4.8.stable.mono.2dog.b52.9965507f5`),
  Vulkan Forward+, 1280x720, uncapped, GDR enabled, balanced phase buckets.
  Hardware: NVIDIA GeForce RTX 3060 12 GB.

## Results

Captured 2026-12-28 with `run_100k_terrain`/equivalent args; all runs exited 0
with `counter_ok=true` and no script/engine errors. Full rows in
`results_100k_terrain.json`.

| Run | Avg FPS | Median wall ms | Profiler frame ms | Depth GPU ms | Opaque GPU ms | Transparent/SAT GPU ms | Draws | Engine VRAM MB | Notes |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| Overview **full 100k**, no HUD | **18.25** | **53.34** | 56.124 | 22.660 | 30.334 | 3.045 | 39 | 441.5 | all 100k submitted via 33 merged MultiMeshes; raw FPS |
| Overview **full 100k**, manual HUD (live session) | **18.66** | **53.56** | 53.549 | 22.942 | 27.433 | 3.033 | 56 | 469.2 | 5 s sample; chunk nodes hidden |
| `--cam_preset=close` + chunk LOD | **33.88** | **29.59** | 29.216 | 11.822 | 15.741 | 1.539 | 138 | 441.2 | cull radius 45 m, HUD shows culled close-up FPS |
| `--cam_preset=low` + chunk LOD | **32.55** | **29.96** | 29.679 | 11.886 | 16.140 | 1.550 | 138 | 443.6 | low-angle shadow-quality view |
| Close-up raw, no chunk LOD (pre-chunk reference) | 2.31 | 433.49 | 433.401 | 186.446 | 245.072 | 1.832 | 39 | 340.3 | dense-crowd close-up cost without spatial chunk culling |

Setup timings in the chunk-enabled runs: extra chunk MultiMeshes built in
~2.83 s (64 chunks / 2,112 hidden chunk nodes); full ready in ~10 s; SAT initial
terrain rebuild ~1.1 s. Engine VRAM/static memory at overview rose from
~340 MB/~456 MB (no chunk duplicates) to ~441 MB/~674 MB with chunk copies
built.

## Close-up spacing LOD and why it exists

At 100K with four full-detail avatars (~15k vertices / ~5k triangles each), the
overview is GPU-bound in the depth prepass and opaque pass (~53 ms total at
720p); SAT terrain shadows cost only ~3 ms extra in the transparent pass. A
raw close-up camera sees dense full-size avatars filling the view and costs
**~433 ms/frame (2.3 FPS)** before any culling ? not usable for manually
inspecting shadow quality.

The manual scene therefore builds **8x8 spatial chunks** (64 chunks, each
~40x40 avatars, duplicate chunked MultiMeshes, hidden by default) alongside the
33 merged full-grid MultiMeshes:

- When the camera is far enough from its focus (`>= 0.64 * grid extent` =
  365 m for the 100K grid, including the default home overview), radius = 0,
  chunk nodes are hidden and the merged MultiMeshes draw **all 100,000 avatars**
  (raw full-crowd FPS).
- When closer, only fixed-radius chunks near the camera are visible. The radius
  is `max(45 m, 1.35 * camera-to-focus distance)`. A matching
  `render_cull_radius` in the VAT and SAT-shader vertex paths collapses
  avatars/shadows beyond the exact circle. The HUD reports `visible: N /
  100000` and the active radius.
- Press `C` at any camera position to toggle this LOD off/on. With LOD off, all
  100K avatars render at every zoom and the HUD reports raw FPS (expect ~2 FPS
  in dense close-ups, dropping as you zoom back toward overview).

Known limitations / caveats:

- This is a **benchmark prototype manual inspection aid**, not the engine M9
  batch renderer: chunk LOD is prototype-level, duplicates MultiMesh instance
  data and uses hidden nodes. Do not treat culled close-up FPS as raw 100K
  render throughput.
- `models` is forced to 4 when count > 30,000: the base terrain SAT path stores
  per-model slot state in a `capacity x 2` RGBAF texture, and `models=1..3`
  would exceed the per-axis texture limit at 100K. `--models=1` with count <=
  30,000 still works.
- VAT arm uses flat unshaded per-model tints, hides non-skinned attachment props
  and quantises phases to 64 buckets (same prototype limitations as the 10K
  benchmark). It is not final material/prop parity.
- Sun changes use the base SAT 100K scan/rebuild path (GDScript per-avatar
  classification/slot writes), which can stall at 100K; camera-only inspection
  is smooth. Moving roots/clip switching are not part of this manual scene.
- Screenshots/examples: `W:\temp\bonevat_100k_close_chunks.png` (close-up with
  chunk LOD and SAT terrain shadows), `W:\temp\bonevat_100k_terrain_close_test.png`
  (raw close-up), `W:\temp\bonevat_100k_terrain_full_test.png` (overview),
  `W:\temp\bonevat_100k_hud_test3.png` (HUD layout at 1K smoke).
- Raw logs live in `W:\Work\Godot\.tmp\bonevat-attrib\` (`vat_100k_manual.log`,
  `vat_100k_final_HOME.log`, `vat_100k_iso_L2_100k_close_chunks.log`,
  `vat_100k_final_LOW.log`, `vat_100k_terrain_close_test.log`).
