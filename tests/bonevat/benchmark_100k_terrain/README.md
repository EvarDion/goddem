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
