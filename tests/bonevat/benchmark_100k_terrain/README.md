# Bone VAT 100,000-avatar irregular-terrain manual benchmark (full detail, 2026-12-28)

Separate manual stress test outside the 100..10K sweep. It is an **unoptimised
full-detail baseline**: every one of the 100,000 avatars is submitted at source
mesh detail with vertex-colour PBR materials and animated props, all remain
visible at every zoom, and the measured frame rate is the performance hit
before adding LOD levels or later SAT billboarding. No production defaults or
pinned release `2026-12-27.1` were changed.

## Delivered files (live copies)

- `bonevat_bench_100k_terrain.gd` + `.tscn` (live:
  `animation-bench-webgpu/bonevat/`): extends the VAT benchmark with 100K
  defaults, the benchmark's procedural irregular terrain, terrain-conforming
  SAT single96 shadows, full-detail VAT materials/props and a compact manual
  HUD. **No render-distance culling or mesh decimation.**
- `bonevat_bench_10k.gd` + `.tscn` (updated): plants VAT avatars/MultiMeshes on
  terrain when `--terrain=1` and adds the optional alpha-material hook for
  transparent props; flat 10K default behaviour unchanged.
- `bonevat_multimesh_pbr.gdshader` (new): full-detail VAT MultiMesh skinning
  shader using source vertex colours under Forward+ PBR lighting
  (roughness 0.85, metallic 0.0, specular 0.5, double-sided) matching the
  imported avatar materials.
- `bonevat_multimesh_pbr_alpha.gdshader` (new): same VAT skinning with
  vertex-alpha blending for censer smoke.
- `bonevat_multimesh_skin.gdshader`: original flat prototype shader, restored
  with no render-cull option (10K attribution/crossover benchmark unchanged).
- `sat_shadow_terrain_distance.gdshader`: original terrain SAT distance shader,
  restored with no render-cull option.
- `bonevat_crowd_compute.glsl`: unchanged palette compute dependency.
- `run_100k_terrain.ps1`: launcher preset for the full-detail 100K manual scene.
- `results_100k_terrain.json`: structured measurements.

## Full-detail implementation

- **Skinned avatar parts (33 per 4-model set):** original source meshes with
  their original vertex colours, normals and four-influence bone weights/indices
  are skinned directly from the shared VAT palette in
  `bonevat_multimesh_pbr.gdshader`; no flat per-model tint is applied.
- **Rigid props (8 per set):** bows, tower shield, maul, greataxe, prayer-bead
  strand, censer ring/body and smoke are included. At setup each prop mesh is
  transformed into skeleton rest-model space using its `BoneAttachment3D`
  bone's global rest transform and given weight 1.0 on that bone, so the same
  VAT palette animates it rigidly with the hand. Smoke uses the alpha-blended
  material; all other props use the opaque PBR material.
- **All visible, no cull:** 41 VAT MultiMeshes cover the whole grid; no chunk
  visibility, no distance cull, no decimation. Camera frustum culling still
  applies at the engine level; avatars in view are never hidden by distance.
- **Materials:** source GLB materials are vertex-colour albedo
  (`vertex_color_use_as_albedo=true`, `vertex_color_is_srgb=false`), roughness
  0.85, metallic 0.0, metallic_specular 0.5, double-sided; shader reproduces
  those values and flips NORMAL on back faces.

## Workload

- 100,000 avatars, 317x316 grid, 1.8 m spacing (570.6 m grid extent), 4 models
  round-robin, Walk clip, VAT 64 phase buckets, shared 4x64 palette, 41 VAT
  MultiMeshes (33 skinned + 8 rigid props).
- Procedural terrain from `main.gd`: 827.37 m extent, 160 cells (5.171 m
  cells), amplitude 5.0 m, height range -7.84..2.01 m, 51,200 triangles plus
  flat under-plane edge-leak check.
- Terrain-conforming SAT single96 SDF shadows (`sat_rep=sdf`,
  `sat_dir=res://sat/single96`, pure-atlas map `0,0,0,0`).
- Engine: pinned native `2026-12-27.1` (`4.8.stable.mono.2dog.b52.9965507f5`),
  Vulkan Forward+, 1280x720, uncapped, GDR enabled. Hardware: RTX 3060 12 GB.

## Measured performance hit (unoptimised full detail)

Both runs exited 0 with `counter_ok=true`, no script or shader errors.

| Run | Avg FPS | Median wall ms | Profiler frame ms | Depth GPU ms | Opaque GPU ms | Transparent/SAT GPU ms | Draws | Engine VRAM MB | Static peak MB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Overview 100K full detail | **5.98** | **166.88** | 166.53 | 65.85 | 96.84 | 3.74 | 48 | 322.4 | 507.0 |
| Close preset 100K full detail | **1.69** | **591.52** | 591.82 | 224.06 | 365.13 | 2.54 | 47 | 318.4 | 506.6 |

Reference points:

- Previous 10K flat VAT prototype: 92.2 FPS / 10.77 ms / 40 draws / 104.3 MB.
- Previous 100K flat unshaded overview (with props hidden): 18.25 FPS /
  53.34 ms / 39 draws / 441.5 MB.
- Full detail at 100K costs **~3.05x** the flat 100K overview frame time, and
  **~15.4x** the 10K flat prototype frame time at overview. Close-up full
  detail (all 100K submitted, no culling) is ~591 ms/frame.
- GPU-bound in depth prepass + opaque pass; SAT terrain shadows remain cheap
  in the transparent pass (~2.5-3.7 ms).

## Launch

Run under the exclusive GPU coordinator. Leaves the window open with HUD on.

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_100k_terrain.ps1"
```

Optional switches: `-Preset close|low|wide`, `-AutoQuit -SampleSeconds N
-NoHud -Shot path` for automated captures, `-LogPath path` to capture
stdout/stderr.

Controls: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom, W/A/S/D move,
Q/E/R/F orbit, Shift fast, Home reset; Left/Right yaw, Up/Down pitch, L sun
orbit, G reset; F1 SAT debug tint. The camera is kept above the terrain.
No avatar or shadow disappears when zooming.

## F1 SAT debug-tint bands (zoom fix)

SAT shadows are active by default. F1 only enables the shadow-LOD debug tint
(L0 black <=6 m, L1 red 6-18 m, L2 green 18-45 m, L3 blue >45 m). Because the
100K map `0,0,0,0` sends every tier to the same single96 atlas, the base SAT
incremental tier-rebuild path historically skipped slot_state writes whenever
the atlas entry stayed unchanged, so tier changes made by zooming were not
packed into the terrain shader and every shadow stayed blue.

Fixed in the shared benchmark harness `animation-bench-webgpu/main.gd`
(`_sat_rebuild_tier_changes`): for pure-atlas non-BC4 maps, avatars whose tier
changed now mark their fixed slot for rewrite even when `new_entry ==
old_entry`, so `rowf += tier * 256` updates and the terrain SAT shader picks
the right `tier_tints` colour:

```gdscript
		elif new_entry >= 0 and _sat_rep != "bc4":
			(write_by_entry[new_entry] as Array).append(local_slot)
			dirty[new_entry] = 1
```

Verified with a 5K terrain run (`count=5000`, `sat_lod_tint_enabled=1`) that
starts at the overview camera and zooms to the close preset after 1 s: tiers
changed from `[0, 0, 0, 5000]` to `[0, 153, 1142, 3705]`, rebuild count
increased and the capture shows red (L1), green (L2) and blue (L3) shadow bands
near-to-far (`W:\temp\bonevat_100k_tint_zoom_test2.png`). At the home overview
all avatars are >45 m away, so all shadows are correctly blue there (L3). The
100K HUD now also shows the F1 colour legend.

## Spiral bottleneck profile (RuntimeProfiler + Tracy, 2026-12-28)

Full-detail 100K spiral workload (`--flyby=1 --flyby_timeline=0
--sample_seconds=50`, 8 s settle / 14 s descent / 8 s closeup / 20 s ascent,
same 100K terrain/VAT64/PBR/props/SAT workload). Artifacts:
`results_100k_spiral_profile.json`, `bonevat_bench_100k_profile.gd/.tscn`
(overlay printing `SPIRAL_PROFILE` every second), `capture_tracy_100k_spiral.ps1`,
`tracy_overview.csv/.tracy`, `tracy_closeup.csv/.tracy`; raw logs/traces in
`W:\Work\Godot\.tmp\bonevat-100k-profile\` (`runtime_profile_spiral.log`,
`spiral_frame_trace.jsonl`, `few_visible_redflag_test.log`,
`tracy_overview.*`, `tracy_closeup.*`).

### RuntimeProfiler spiral phases

Overall run: 236 frames over 50.07 s = **4.71 FPS**, median 158.8 ms, p95
594.1 ms, 47 draws, 117.0M primitives, 318.4 MB engine VRAM, 507.4 MB static,
`counter_ok=true`.

| Phase | Frames | Avg FPS | Median frame | p95 frame | Avg GPU passes (depth / opaque / SAT transparent) |
|---|---:|---:|---:|---:|---|
| top_settle (cam y 917.8 m) | 50 | **6.37** | 156.2 ms | 165.4 ms | 61.9 / 91.8 / 3.8 ms = 157.6 ms |
| spiral_down | 78 | 5.61 | 157.0 ms | 269.2 ms | 71.9 / 111.0 / 3.2 ms (avg 186.2 ms) |
| closeup_hold (cam y 5.8 m) | 13 | **1.68** | 594.2 ms | 594.7 ms | 224.2 / 366.9 / 2.5 ms = 593.6 ms |
| spiral_up | 95 | 4.62 | 168.8 ms | 593.6 ms | 103.9 / 164.9 / 3.0 ms (avg 271.9 ms) |
| motion (descent+closeup+ascent) | 186 | 4.41 | 162.6 ms | 594.2 ms | ? |

### Tracy captures

- **Overview/top settle** (6.5 s capture, 39 frames): `OS_Windows::run` mean
  156.25 ms; `RenderingServer::draw` 155.70 ms; `driver->fence_wait` 154.75 ms
  (**99.0% of frame waiting on GPU**); SceneTree process 0.44 ms; VAT clock +
  palette dispatch ~0.04 ms; memory-info polling 0.22 ms. GPU-bound, CPU is
  effectively idle.
- **Closeup hold** (7.5 s capture around t=22.5-30 s, 11 frames): `OS_Windows::run`
  mean 595.31 ms; `driver->fence_wait` **580.83 ms (97.6%)**; SceneTree process
  13.27 ms, of which `_sat_update` / `_sat_maybe_rebuild` 12.71 ms (max 15.65 ms)
  from 100K tier scan/rebuild while the camera moves; VAT palette/clock ~0.06 ms;
  memory polling 0.26 ms. GPU still dominates; CPU SAT scan is a secondary cost.

### Diagnosis: why zoomed-in FPS does not recover (red flag confirmed)

- Draws stay **47** and primitives stay **~117,005,000-117,021,000** in every
  phase and camera view. All 100,000 avatars are submitted through 41
  full-grid MultiMeshes; the renderer has **no per-instance or per-chunk
  visibility culling** for these VAT MultiMeshes. Zooming changes only
  rasterization/overdraw, not the submitted vertex/skinning workload.
- Proof: a fixed camera looking steeply down with only **~13 avatar origins in
  the camera frustum** (`--cam_pos=0,4,0 --cam_focus=0,0.8,3`, screenshot
  `W:\temp\bonevat_100k_few_visible_redflag.png`) still renders at
  **1.69 FPS / 591.54 ms median, 47 draws, 117,021,022 primitives, 318.4 MB
  VRAM** ? identical to the closeup/full-crowd cost. The few-visible test is the
  same GPU depth (224.2 ms) + opaque (365.0 ms) + SAT (2.5 ms) breakdown.
- SAT terrain shadows cost only ~2.5-3.8 ms in the transparent pass and are not
  the bottleneck. The bottleneck is the always-submitted 100K full-detail
  vertex/palette-skinning workload plus dense-crowd overdraw in depth prepass
  and opaque passes.
- Next optimisation targets (later milestone, not implemented now): real
  per-instance/spatial LOD/culling so off-screen/far instances are not submitted
  at full detail, extended LOD levels (owner: no decimation; LOD2 -> LODs 2-3
  and 4) and SAT-style billboarding as final LOD; reduce close-up overdraw and
  keep all in-view avatars visible. Also worth reducing the 100K SAT GDScript
  tier scan/rebuild cost during camera motion (~13 ms/frame CPU closeup), though
  it is far below the GPU wait.

## Quick win implemented: spatial chunk frustum culling (2026-12-28)

**What changed:** `bonevat_bench_100k_terrain.gd` now builds spatially chunked
VAT MultiMeshes instead of 41 full-grid MultiMeshes. Default `chunk_axis=16`
=> 256 chunks, ~20x20 avatars per chunk, **10,496** chunk MultiMeshInstance3D
nodes (41 parts x chunks), each with a conservative per-chunk `custom_aabb`
(+/-3 m horizontal, terrain min-4..max+4 m vertical). **All chunks stay
visible; Godot frustum-culls off-screen chunks.** There is no distance cull,
no per-instance hiding, no decimation and no LOD change; every in-view avatar
is still rendered in full detail. Override with `--chunk_axis=N` (tested
8/10/12/16). The chunked scene runs with GDR disabled (manual runner default;
`--gdr=enabled` currently stalls on 10k MultiMesh nodes ? separate follow-up).

### Measured quick-win results (full-detail 100K, RTX 3060, 720p)

| Case | Before (1 full-grid MultiMesh set) | After (chunk axis 16) | Improvement |
|---|---:|---:|---:|
| Steep-down zoom, ~13 avatar origins in frustum | 1.69 FPS / 591.54 ms, 47 draws, 117.0M prims | **54.64 FPS / 18.20 ms**, 375 draws, 16.7M prims | **32.3x FPS**, 32.5x lower frame, 7.0x fewer submitted prims |
| `close` preset (horizon-facing dense view) | 1.69 FPS / 591.52 ms, 47 draws, 117.0M prims | **14.40 FPS / 69.22 ms**, 2958 draws, 43.5M prims | 8.5x FPS, 8.5x lower frame |
| Overview / top settle (all chunks in frustum) | 6.37 FPS / 156.2 ms, 47 draws | 6.21-6.35 FPS / 156.4-160.2 ms, 10502 draws | unchanged (GPU still skinned/submitted all 100K; draw overhead hidden under GPU wait) |
| 50 s spiral overall | 4.71 FPS (236 frames, median 158.8 ms) | **16.05 FPS** (805 frames, median 40.7 ms, p95 157.9 ms) | 3.4x FPS |
| spiral closeup_hold | 1.68 FPS / 594.2 ms median | **14.84 FPS / 67.4 ms median** | 8.8x FPS |
| spiral_down | 5.61 FPS / 157.0 ms median | **15.65 FPS / 32.2 ms median** | 2.8x FPS |
| spiral_up | 4.62 FPS / 168.8 ms median | **20.60 FPS / 28.3 ms median** | 4.5x FPS |

Axis sweep on the steep-down camera: axis 8 -> 25.19 FPS (64 chunks, 2624
nodes), axis 10 -> 38.26 FPS (100/4100), axis 12 -> 45.99 FPS (144/5904),
axis 16 -> 54.64 FPS (256/10496). Build time was ~3.5-3.6 s for every axis.
Axis 16 costs +~47 MB engine VRAM (318 -> 365 MB) and +~94 MB static peak
(507 -> 601 MB) versus the baseline full-grid scene; overview FPS is unchanged
(6.2-6.35 FPS).

Closeup axis-16 GPU breakdown: depth 26.67 ms + opaque 40.27 ms + SAT 2.07 ms
= 69.1 ms (before: 224.2 + 365.0 + 2.5 = 591.7 ms). Few-visible axis-16:
depth 6.16 + opaque 10.23 + SAT 1.64 = 18.4 ms.

**Answer to animation-LOD question:** the per-LOD animation-frequency halving
pipeline is **not built in the VAT 100K path yet**. Stock GDR has an animation
LOD scheduler for engine skeletons (`Balanced` profile `{0,30,15,8,4,2}` Hz)
but it does not apply to these VAT MultiMeshes, and animation palette update
cost is only ~0.04 ms CPU at 100K ? not the close-up bottleneck. The close-up
cost was always-submitted geometry/skinning (now cut by chunk frustum culling);
real LOD levels with halved animation frequency, later extended LODs and SAT
billboarding remain the next milestone.

HUD scaling for review: the compact HUD now scales with viewport height
(16 px at 720p up to 48 px at 4K), displays the actual render resolution, and
keeps the live FPS/frame line at the top. 100K spiral was launched full-screen
on the 4096x2160 display with shadows/SAT on and live FPS HUD via
`W:\Work\Godot\.tmp\bonevat-100k-profile\run_100k_spiral_4k.ps1`.

Artifacts: `results_100k_chunk_frustum_cull.json`; raw logs/traces in
`W:\Work\Godot\.tmp\bonevat-100k-profile\` (`chunk{8,10,12,16}_few_visible_nogdr.log`,
`chunk{12,16}_overview_nogdr.log`, `chunk16_close_preset_nogdr.log`,
`runtime_profile_spiral_chunk16.log`, `spiral_frame_trace_chunk16.jsonl`);
screenshots `W:\temp\bonevat_100k_chunk8_few_visible_nogdr.png`,
`W:\temp\bonevat_100k_chunk16_close.png`.

## Caveats / next step

- This is intentionally the **before-optimisation** baseline requested after
  the earlier chunk-cull demo was rejected: no disappearing avatars and no
  flat tinting. The next optimisation milestone should extend real LOD levels
  (without decimation where unsuitable) and later add SAT-style billboarding as
  the final LOD; until then expect 6 FPS overview / 1.7 FPS close-up at 100K.
- `models` is forced to 4 above 30,000 avatars because the base terrain SAT
  slot-state texture width would otherwise exceed the device texture axis
  limit; `--models=1` works for counts <= 30,000.
- Sun changes use the base SAT 100K scan/rebuild path (slow per-avatar
  GDScript work); camera movement does not rebuild SAT at 100K.
- Moving roots/clip switching remain out of scope for this manual scene.
- Raw logs: `W:\Work\Godot\.tmp\bonevat-attrib\vat_100k_fulldetail_overview.log`,
  `vat_100k_fulldetail_close.log`, `vat_100k_fulldetail_1k_test.log`;
  screenshots: `W:\temp\bonevat_100k_fulldetail_overview.png`,
  `W:\temp\bonevat_100k_fulldetail_close.png`,
  `W:\temp\bonevat_100k_fulldetail_1k.png`.
