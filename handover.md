# Handover: Godot 4.8 WebGPU fork — Plan A skinning work (rewritten 2026-12-16)

This file replaces the previous W0–W7 handover (git history preserves it:
`ba88cae600` and earlier). It is the current-state document for continuing the
skeletal-animation performance work. Read `W:\Work\Godot\AGENTS.md` (browser
testing protocol) and `projectplan.md` alongside it.

## TL;DR — current state

- Branch `integration/webgpu`, HEAD **`5db25d8c4d`** (docs) on top of
  **`c99b9ebca8`** (engine). **Nothing pushed** to origin. Working tree clean.
- The WebGPU/Mobile backend works (Hogdot port on Godot 4.8; see
  `docs/webgpu-port.md` for the full ledger, W0–W7 history in git log).
- **Plan A (skeletal animation optimization) is implemented and committed
  across three repos** (details below). Headline verified results at
  1,000 avatars, Walk, shadows off, 1280×720, uncapped, period=1:
  - This fork's GDScript bench: **17.75 FPS median** (was 16.79 clean baseline).
  - 2dogMT C# bench (same RD/driver code + app changes): **merging rigs on
    WebGPU went 12.3 FPS / ~80 ms → 29.1 FPS / 34.3 ms** (draws 10,252 → 3,002).
- Next steps are listed under "Pending / next" — the biggest remaining item
  is the bulk bone-write API (deliberately pocketed, design notes included).

## Repository map for this workstream

| Repo | Path | HEAD | Role |
|---|---|---|---|
| godot-mt-webgpu | `W:\Work\Godot\godot-mt-webgpu` | `5db25d8c4d` | This fork; RD/WebGPU driver engine changes |
| 2dogMT (+ `godot/` submodule) | `W:\Work\Godot\2dogMT` | super `f4654f6f`, godot `c410099456` | Threaded mono web host + engine port of the same changes (ledger entry #5 in `Godot Game Engine changes.md`) |
| AlphiSoft (SurvivorDemo + Common.GodotUI) | `W:\Work\Visual Studio\AlphiSoft` | `75c48f25` | Simulation library, PerformanceAnimator, benchmark views, plans |

Nothing is pushed anywhere. The 2dogMT and SurvivorDemo repos have
no-commit-until-owner-verified rules — these commits were made at the
owner's explicit instruction on 2026-12-16.

## The plan documents

- Master plan: `W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\SkeletalAnimationOptimizationPlanA.MD`
  (merged with Plan B: S6 host/runtime track as Phase 2b, E0–E10 matrix +
  metric schema appendix, 720p-primary/4K-fill policy, milestone exits).
- Superseded inputs: `SkeletalAnimationOptimizationPlan.me` (original A/B/C
  spec), `SkeletalAnimationOptimizationPlanB.MD` (companion plan).
- Numbers: this repo's `benchmarks.md` (Plan A Phase 0/1 section) and
  SurvivorDemo's `benchmarks.md` (C# bench arms). Ledgers:
  `docs/webgpu-port.md` (this fork), `Godot Game Engine changes.md` #5
  (2dogMT, incl. shadow-readback amendment).

## How skinning works (the short version)

RD (Vulkan/WebGPU) skins in a **compute pre-pass**, not the vertex shader:
`MeshStorage::update_mesh_instances()` dispatches `skeleton.glsl` **once per
mesh-instance surface** (8,250/frame at 1,000 unmerged avatars), writing
pre-skinned vertex buffers that ForwardMobile then draws. Bone matrices
reach the GPU via the shared skeleton atlas on WebGPU (one
`wgpuQueueWriteBuffer`, ~1.06 MB/frame) or per-skeleton buffers on Vulkan.
Full chain and code sites: Plan A §3 and benchmarks.md.

## What was done in Plan A Phase 0/1 (this fork, `c99b9ebca8`)

Instrumentation first, then optimizations each gated on identical draw
census + screenshot:

1. **Scopes/counters:** `SUB_RENDERING_SKINNING`/`_SKELETON_UPLOAD` in RD
   storage, `SUB_RENDERING_DIRTY_INSTANCES`/`_INDEXER_OPTIMIZE`/
   `_INSTANCE_AABB`/`_UPDATE_INSTANCE` sub-scopes, `COUNTER_SKINNING_DISPATCHES`
   (appended IDs only), driver `[PERF]` gains `Disp/f`, `Sub/f`, `CPipe/f`, `CBG/f`.
2. **Compute-pass redundancy cache** in the WebGPU driver (pipeline + bind
   groups; push-constant group never cached). FPS-neutral alone, kept.
3. **Precomputed skeleton-space bone AABBs** per surface (+ cached inverse):
   `mesh_get_aabb()` no longer re-transforms/re-inverts per call.
   `rendering_dirty_instances` scope 10.64 → 8.79 ms (snapshot).
4. **Skeleton3D adjacent-binding write dedupe:** bindings sharing
   (skeleton RID, Skin) write identical transforms; one-entry cache removes
   ~7/8 of redundant writes on the stock path. Screenshot-verified.
5. **AABB quantize via exact `frexp`** instead of `log/pow/ceil` per dirty
   instance.
6. **Synchronous creation-shadow readback:** `buffer_create_with_data`
   keeps a CPU shadow (`shadow_current`); `buffer_get_data_direct` serves
   from it while current. Invalidated (and freed) on direct writes, copy
   destinations, and any buffer bound in a compute uniform set
   (`bound_buffers` recorded at uniform-set creation). This is what makes
   `Mesh.SurfaceGetArrays()` work at load time on WebGPU (was empty —
   frame-deferred async readback); on 2dogMT it is exposed as the
   `buffer_try_get_data_shadow` driver virtual consulted by
   `RenderingDevice::_buffer_get_data_cached`.

Measured (this fork's bench, 3-run medians): 16.79 → **17.75 FPS**,
draws identical (10,252), screenshot verified. Final artifact zip in
`artifacts/webgpu/release/` is built from this code (non-threaded release).

### Measured attribution (animated − static, 1,000 avatars)

- Dispatch path total ≈ 9–11 ms (ablation: skipping dispatches → 19.93 FPS).
- AnimationMixer ≈ 6.5 ms; Skeleton3D deferred ≈ 6 ms (dedupe saves ~2 ms).
- Scene update ≈ 12 ms animated vs ~0 static: dirty instances split into
  AABB recompute 6.6 ms + `_update_instance` 10.0 ms + upload 2.1 ms +
  residual (single snapshots vary ±30% under load — wall medians rule).
- AABB queueing ablation ≈ 3 ms wall. Indexer optimize ≈ 0 (falsified).

### Negative results (do not re-litigate without new evidence)

- Push-constant ring 512 KB → 4 MB: RingOF 4→0, Sub/f 9→5, **FPS unchanged**.
  Ring kept at 512 KB. (2dogMT already had the paged ring; also no gain there.)
- Encoder isolation disabled: Sub/f 9→6, **FPS unchanged**, no validation
  errors. Isolation kept as safety; the unimported Hogdot `052f063100`
  submit-once commit is not justified by this scene (its 65-submit scene
  was SubViewport-heavy; count submits before importing anything else).

## What was done app-side (AlphiSoft `75c48f25`, 2dogMT `f4654f6f`)

- **Rig merge works on WebGPU** (the big win): gate corrected from
  `OS.HasFeature("web")` to the actual blockers (GLES3 bone-AABB rejection;
  WebGPU readback — now fixed above). Two further web traps found and fixed:
  `GetTypedArray` bounds-guards short imported arrays, and PackedScene
  prototypes hide-but-keep originals because `Duplicate()` resurrects
  removed scene-owned children (GltfDocument path still removes+frees).
  Demo path merges on WebGPU now; benchmark merge arm stays opt-in.
  **29.13/29.15 FPS, 34.3 ms, draws 10,252 → 3,002, screenshot-verified.**
- **Flat-float `WriteBindTransforms`** (scalar math mirroring
  `Basis::set_quaternion`/Transform3D composition): web worker eval
  1.87 → 0.46 ms/group (122 → 29 CPU-ms/frame). All 9 PA tests pass.
- **Apply split diagnostics:** bone writes ~5.3 ms, attachment placement
  ~5.3 → 4.1 ms after the local-transform shortcut (props parented to the
  skeleton take local == bone-global). GC in bench path: 0.0 MB / 0 collections.
- **Web host:** `?merge=1` wired (`demos/mtdemo/mtdemo.web/Program.cs`),
  SurvivorLib restamped (net10/net11), AppBundle in standard seam state.
- **AOT spike: negative.** `build-corelib-seam.ps1 -Aot` publishes but the
  bundle crashes at Mono loader startup (`loader.c:1826 '<disabled>' not
  met`). AOT needs twodog.engine host work, not a publish flag.

## Build / test cheat sheet

Templates (this fork): `.\tools\webgpu\build-web-template.ps1 -Renderer
webgpu -Target release -Jobs 16` (non-threaded; do **not** pipe stderr —
PowerShell aborts the script on native warnings when redirected).
Current `artifacts/` zips are current for non-threaded release WebGPU only;
debug/threaded/native artifacts predate Plan A — rebuild before using.

GDScript bench: assemble with `W:\Work\Godot\.tmp\assemble-bench-bundle.ps1`
(template zip + `animation-bench-webgpu.pck`), then from
`W:\Work\Godot\animation-bench-webgpu`:
`node capture.mjs bundle-<dir> screenshots\x.png "clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20"`.
One Edge instance at a time (see `W:\Work\Godot\AGENTS.md`); close other
browsers/GPU apps for promotion-grade numbers (Brave load visibly inflated
worker timings during this session).

2dogMT web bench: rebuild engine `uv run build-godot.py --platform web
--arch wasm32 --target template_release --web-threads --webgpu` (from
`W:\Work\Godot\2dogMT`, emsdk sourced), overlay `libgodot/` into
`.packages\2dog.browser-wasm.threads.release.net10\4.8.0.227\godot-web-threads\`,
restamp with `build-survivor-lib.ps1 -Band 10`, publish **from `demos/`**
(`dotnet publish mtdemo/mtdemo.web -p:Official=true -p:WasmEnableThreads=true
-p:MtdemoBand=10 -p:EmscriptenSdkToolsPath=...`), or run the full
`build-corelib-seam.ps1` from the repo root for the seam-stamped bundle.
Then the same `capture.mjs` against `AppBundle` with
`svbench=1&backend=pa-raw-render&merge=1`. RuntimeProfiler is **off** unless
`&profile=1` is added (Program.cs gates `SetEnabled` on it since the
`_update_instance` split: enabled per-instance zones cost ~0.3 µs/op on web —
attribution runs pass it, FPS runs don't).

Native tests: build `AlphiSoft.Simulation.SurvivorDemo.UnitTests` Debug,
then `run_tests.bat --test PerformanceAnimator_Tests` from that folder
(output under `W:\temp\test_output\...`; check `errors.log` first).

## Pending / next (in rough value order)

1. **Bulk bone-write API** (pocketed by owner instruction, design ready):
   `RenderingServer.skeleton_bone_set_transforms(RID, Transform3D[])` in
   both forks turns PA apply's 22,000 interop calls (~5.3 ms web) into
   1,000. Blocker is GodotSharp glue regeneration in both forks (native
   SurvivorDemo builds against stock 4.8-rc3 bindings). Do not half-land it.
2. **Instanced custom skinning spike** (Plan A Phase 3): MultiMesh +
   bone-matrix texture fed from PA `BindBuffers`; must pass shadow-pass,
   prop, Tint and palette-upload checks before scaling. Merge already
   captured most of the structural win (dispatches 8,250 → 1,000).
3. **`_update_instance` internals — split measured (2026-12-16), closed.**
   New appended sub-scopes `rendering_update_instance_bvh` /
   `_pair` (both forks; 2dogMT also gained the `_INSTANCE_AABB` /
   `_UPDATE_INSTANCE` scopes its Phase 0/1 port had claimed but not landed —
   ledger #5 Amendment 2). At 1K unmerged: inclusive 18.7 ms = BVH ≤4.5 ms +
   pair ≤2.4 ms + residual ≥9 ms. No cheap BVH/pair win; the lever was
   instance count (merge), already taken. Caveat: enabled per-instance zones
   cost ~0.3 µs/op on web — `profile=1` runs are attribution-only (11.9 vs
   16.9 FPS same binary). Numbers in this repo's `benchmarks.md`.
4. **Shadow-readback hardening:** the sync-shadow fast path is conservative
   (invalidated on any compute bind), but render-pass writable storage
   binds are not instrumented — audit if new sync-readback callers appear.
   Memory: shadows duplicate creation data until first invalidation.
5. **Artifact rebuild:** debug/threaded/native templates in `artifacts/`
   predate Plan A; rebuild all variants from `5db25d8c4d` before packaging.
6. **E7/E8 verification done (2026-12-16).** Merged+shadows median 26.23 FPS
   / 38.13 ms (3 runs) vs 11.69 unmerged+shadows — promotion gate passes;
   screenshot-verified correct shadows from merged rigs (+3,001 draws, same
   1,000 dispatches; shadows cost ~+2 ms on the merged arm). E7 curve
   100→2,000 (merged, shadows off) is smooth/linear, no cliff: 127.6 FPS @100
   → 27.6 @1,000 → 14.8 @2,000. Numbers in SurvivorDemo `benchmarks.md`
   (Plan A E8+E7 section). Still owed: **E10 LOD runs** (quality-gated axis;
   2K targets need the pose-delta gate first — apply bone writes alone are
   10.5 ms @2K, so the pocketed bulk API is now worth ~2x its 1K prize).
7. AOT remains a twodog.engine host project (loader path), not a flag.

## Pitfalls learned (do not rediscover)

- Single-frame profiler snapshots vary ±30% under machine load; wall-clock
  medians (3 runs, `counter_ok=true`) are the promotion numbers.
- `build-web-template.ps1` aborts if stderr is piped/redirected
  (PowerShell promotes native warnings to errors) — run unredirected.
- `capture.mjs` must be run from `animation-bench-webgpu/` (relative paths),
  and the template zip is `godot.web.template_release...zip` (dots matter).
- `dotnet publish` for mtdemo.web must run from `demos/` (SDK band trap,
  NETSDK1147) — see `build-corelib-seam.ps1` comments; never `dotnet build`
  the demo from its own folder.
- SurvivorLib restamp is mandatory after any SurvivorDemo library change
  referenced by the web host (`build-survivor-lib.ps1 -Band 10`); band 12
  intentionally skipped (no SDK).
- Encoding: 2dogMT/SurvivorDemo managed files are CRLF — preserve when
  editing (0 bare LF rule); Godot C++ in both forks is LF.
- C: scratch is forbidden in the AlphiSoft/2dogMT repos: use `W:\temp` /
  `W:\Work\Godot\.tmp` (the emsdk cache junction on C: is the sanctioned
  exception handled by the build scripts).
