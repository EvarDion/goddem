# Handover: Godot 4.8 WebGPU fork — Plan A outcomes and what remains (rewritten 2026-12-16 evening)

This replaces the previous handover (git history preserves it). It is the
current-state document for continuing the skeletal-animation performance
workstream. Read `W:\Work\Godot\AGENTS.md` (browser-testing protocol) and
`projectplan.md` alongside it. Plan A is now the **only** plan document; the
two input plans were deleted at the owner's direction on 2026-12-16 (history
in git): `SkeletalAnimationOptimizationPlan.me`,
`SkeletalAnimationOptimizationPlanB.MD`.

## TL;DR — current state

- **Plan A is implemented, verified, documented, and committed across three
  repos. Nothing is pushed to any remote.**
- Headline verified results (1,000 avatars, Walk, PA raw/render):
  - WebGPU merged **29.13 FPS** (2dogMT C# bench, shadows off) — was 12.3 unmerged.
  - WebGPU merged at **3840×2160: 30.02 FPS** — resolution costs nothing (CPU-bound frame).
  - E8 shadows-on gate **passed**: merged+shadows median 26.23 FPS vs 11.69 unmerged.
  - Native desktop (canonical **Debug**, editor-run): merged median
    **80.73 FPS / 12.39 ms** vs 20.56 unmerged same-config control (3.93x, draws
    1,211 vs ~8,458); survivor demo full crowd **36 FPS worst-case clustered /
    ~60 FPS spread** (owner-observed; measured pre-correction with merge default-on - re-measure with merge off). Cross-config Release numbers are inventory only, never compared with Debug.
  - E7 scaling curve 100→2,000 merged: 127.6 → 14.8 FPS, smooth/linear, no cliff.
- Owner ratings recorded in benchmarks: 4K web run **4 gold stars**, full-crowd
  demo **5 gold stars**.
- Remaining work is small and specific (see "Pending / next"): bulk bone-write
  API stays **pocketed**; Phase 3 instanced spike not started (probably not
  needed); E10 LOD runs owed; same-config Debug numbers recorded (Release = inventory only); merge is opt-in diagnostic only - engine-side delivery/render work is the focus.

## Session update (2026-12-16 evening) — read this first

Measurement-integrity correction (owner direction): **same-config comparisons
only.** Debug<->Release deltas are never optimization wins. Canonical native
config = editor-run **Debug**; web canonical = threaded template_release host
(constant across web arms). Canonical native Debug numbers (merged = opt-in
arm): unmerged **20.56 FPS / 48.64 ms** median vs merged **80.73 / 12.39 ms**
(3.93x); Release export 86.89 is cross-config inventory only. Detail:
SurvivorDemo `benchmarks.md` correction + Debug section; Plan A sections 1, 8, 11.

**Rig merge is opt-in only now** (`--merge` / `?merge=1` benchmark arms).
`AvatarModelLoader` defaults `mergeRigMeshes` off: baking skinned pieces into
one mesh blocks per-piece prop/gear removal (death cleanup) and changes avatar
behaviour. The merge A/B stands as H1 proof only; the sanctioned path is
engine-side data delivery/render optimization with avatar data untouched.
Demo full-crowd numbers predate the flip (merge was on) — re-measure with
merge off before quoting.

**Browser resize fixed:** `capture.mjs` gained `BENCH_NO_EMULATION=1`
(interactive: the real Edge window drives the policy-2 Godot canvas; verified
1256x581 -> 3816x2021 -> 776x461 on the live merged bench). Default emulation
runs (pinned 1280x720) remain the promotion methodology. Note:
`animation-bench-webgpu/capture.mjs` lives outside any git repo — the change is
a local file edit, likewise the workspace `AGENTS.md` screenshot rule.

Also committed this evening: `command_clear_buffer` shadow invalidation in both
WebGPU drivers (mt `a5f1fdd052`; 2dogMT `76d299586b` + ledger Amendment 3
`88c32c89`), full artifact rebuild from patched HEAD, in-game screenshot
capture in SurvivorDemo.App (`39ff8409`).

## Repository map (all local-only, nothing pushed)

| Repo | Path | HEAD (code) | Notes |
|---|---|---|---|
| godot-mt-webgpu | `W:\Work\Godot\godot-mt-webgpu` | `5c9e82f5f3` (profiler + bridge + docs) | This fork; RD/WebGPU engine |
| 2dogMT (+ `godot/`) | `W:\Work\Godot\2dogMT` | super `0e72a566`, godot `8bf78cbfb0` | Threaded mono web host + engine port (ledger #6) |
| AlphiSoft | `W:\Work\Visual Studio\AlphiSoft` | `e01de111` | SurvivorDemo, PerformanceAnimator, plans, benchmarks |

Commit stacks (verify with `git log`):
- godot-mt-webgpu: `c99b9ebca8` Plan A engine → `5db25d8c4d` docs →
  `cdcafcd1b3` handover #1 → `62751a6ee4` _update_instance split →
  `caed9c915f` docs → `dec3da9079` handover rewrite →
  `a5f1fdd052` clear_buffer shadow fix → `9ed35fac54` docs → `566f8890ba`
  GPU Transaction Profiler → `5c9e82f5f3` C# bridge + validation record.
- 2dogMT godot: `c410099456` Plan A port → `a6c528a748` missing-scopes fix + split →
  `76d299586b` Amendment 3 clear_buffer shadow fix → `8bf78cbfb0` GPU
  Transaction Profiler port + RuntimeProfiler bridge (ledger #6).
- 2dogMT: `f4654f6f` Plan A Phase 2 → `7d00963b` handover addendum →
  `4b2c8649` ledger Amendment 2 + `?profile=1` gate + submodule pointer →
  `0b03b02e` handover addendum → `88c32c89` ledger Amendment 3 + submodule pointer →
  `0e72a566` ledger #6 + demo host fixes + SurvivorLib restamp.
- AlphiSoft: `75c48f25` Plan A Phase 2 → `ae51b206` handover addendum →
  `8d2a8963` E7/E8 benchmarks → `d2ba1ba6` 4K check → `591901ca` native
  `--merge` switch + native run → `3d96a2c7` 5-gold-stars demo section →
  cleanup series (plan deletions + Plan A §11 implementation record) →
  `39ff8409` App screenshot capture → `dd86da2b` merge opt-in + integrity correction →
  `e01de111` full-rate animation default + WebGPU label-atlas retry + SubViewport 1:1.

**Commit rules:** 2dogMT and AlphiSoft have no-commit-until-owner-verified
rules (`2dogMT/AGENTS.md` hard rule). All commits above were made at the
owner's explicit instruction after verification. Do not commit there without
the owner saying so. godot/ engine changes additionally need a ledger entry
in `2dogMT/Godot Game Engine changes.md` (justification, status, acceptance
test) **before** implementation, and a plan presented for approval
(2dogMT AGENTS.md pre-implementation gate).

## The plan document

- Master (only) plan:
  `W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\SkeletalAnimationOptimizationPlanA.MD`
  — §11 is the implementation record (milestone outcomes M0–M5, follow-up
  findings, ratings, still-open list). Read that first.
- Numbers: this repo's `benchmarks.md` (GDScript arms + split attribution),
  SurvivorDemo `benchmarks.md` (C# arms: E8/E7/4K/native/demo sections).
  Ledgers: `docs/webgpu-port.md` (this fork), `Godot Game Engine changes.md`
  #5 + Amendments (2dogMT).

## How skinning works (short version)

RD (Vulkan/WebGPU) skins in a **compute pre-pass**, not the vertex shader:
`MeshStorage::update_mesh_instances()` dispatches `skeleton.glsl` **once per
mesh-instance surface** into pre-skinned vertex buffers that ForwardMobile/
Forward+ then draws (including the shadow pass, from the same buffers).
Bone matrices reach the GPU via the shared skeleton atlas on WebGPU (one
`wgpuQueueWriteBuffer`, ~1.06 MB/frame at 1K) or per-skeleton buffers on
Vulkan. Rig **merging** (one multi-surface ArrayMesh per avatar) cuts both
draws and dispatches ~8×/3.4× — the single biggest win of the whole program.

## What was achieved

### Phase 0/1 — instrumentation + engine quick wins (both forks)
- Scopes: `SUB_RENDERING_SKINNING`/`_SKELETON_UPLOAD` (RD), dirty-instance
  sub-scopes (`_DIRTY_INSTANCES`, `_INDEXER_OPTIMIZE`, `_INSTANCE_AABB`,
  `_UPDATE_INSTANCE`, and later `_UPDATE_INSTANCE_BVH`/`_PAIR`), counter
  `COUNTER_SKINNING_DISPATCHES`, driver `[PERF]` Disp/Sub/CPipe/CBG.
  **Appended IDs only; never renumber.**
- Compute-pass redundancy cache (WebGPU driver), precomputed skeleton-space
  bone AABBs, Skeleton3D adjacent-binding write dedupe, frexp AABB quantize.
  mt-webgpu median 16.79 → **17.75 FPS**, draws/screenshot identical.
- **Synchronous creation-shadow readback** (the enabler): drivers keep a CPU
  shadow from `buffer_create_with_data`, served synchronously while current,
  invalidated on direct writes, copy destinations, compute binds. Without it
  `Mesh.SurfaceGetArrays()` is empty at load time on WebGPU and rig merging
  is impossible. (mt: `shadow_current` fast path; 2dogMT:
  `buffer_try_get_data_shadow` virtual.)

### Phase 2 — app side (the big win)
- **Rig merge on WebGPU** (gate corrected from `OS.HasFeature("web")` to the
  real blockers; PackedScene prototypes hide-and-keep originals because
  `Duplicate()` resurrects removed scene-owned children; `GetTypedArray`
  bounds-guards short imported arrays). **12.3 → 29.13 FPS**, draws
  10,252 → 3,002, dispatches 8,250 → 1,000. Owner correction 2026-12-16 evening: merge is an opt-in diagnostic arm only, NOT the demo default (baking pieces together blocks per-piece prop/gear removal); loader default flipped off, demo stays unmerged;
  benchmark arm opt-in (`?merge=1` web host; `--merge` native App).
- Flat-float scalar `WriteBindTransforms` (web worker eval 122 → 29 CPU-ms/fr).
- Apply split diagnostics + attachment local-transform shortcut
  (placement 5.3 → 4.1 ms). GC in bench path: 0.0 MB / 0 collections.

### Phase 2b — AOT spike: NEGATIVE
`build-corelib-seam.ps1 -Aot` publishes but crashes at Mono loader startup
(`loader.c:1826 '<disabled>' not met`). AOT is a twodog.engine host project.

### Follow-up attribution (this session)
- **`_update_instance` split measured and closed:** BVH ≤4.5 ms + pair
  ≤2.4 ms + residual ≥9 ms of 18.7 ms inclusive at 1K unmerged. No cheap
  BVH/pair win; instance count (merge) was the lever, already taken.
- **2dogMT port correction:** the Phase 0/1 port's commit message claimed
  `_INSTANCE_AABB`/`_UPDATE_INSTANCE` scopes that were never in the tree.
  Ported properly (`a6c528a748`) + ledger Amendment 2.
- **Zone overhead discovery:** enabled per-instance zones cost ~0.3 µs per
  enter/exit on web (ms clock crosses JS boundary). mt split bundle:
  11.86 FPS profiled vs 16.93 unprofiled (same binary). On the
  always-profiling 2dogMT host that was ~18 ms/frame merged.
  **Mitigation shipped:** 2dogMT `Program.cs` gates
  `FrameProfileCapture.SetEnabled` on `?profile=1` (default off, zero
  overhead — merged back to 29.74 FPS). `profile=1` runs are
  attribution-only, never promotion numbers. Disabled zones = one atomic load.

### Verification matrix highlights (Appendix A)
- **E7** scaling (merged): 127.6 @100 → 27.6 @1K → 14.8 @2K FPS; linear, no cliff.
- **E8** shadows gate: merged+shadows median **26.23 FPS** vs unmerged+shadows
  11.69; shadows render correctly from merged rigs (+3,001 draws, ~+2 ms).
- **E9/4K**: 3840×2160 merged = **30.02 FPS** ≈ 720p → CPU-bound, not fill-bound.
- **Native (canonical Debug, editor-run):** merged-arm median **80.73 FPS** vs
  unmerged **20.56 FPS** same-config interleaved control; draws 1,211 vs ~8,458;
  primitives bit-identical. (Release export 86.89 is cross-config inventory
  only - Debug/Release deltas are never wins; earlier Debug HUD sample 73.72
  single-sample superseded by the logged Debug median.)
- **Demo full crowd** (1K workers + 200 animals, shadows+labels, Debug):
  **36 FPS worst-case clustered** (Dec-14 baseline: 18), ~60 spread.
  Perf dump: thinking ≈ 1 core of 23 (UI% 0); `ApplyFrame` 6.65 ms main-thread.

## Negative results (do not re-litigate without new evidence)

- Push-constant ring 512 KB → 4 MB: RingOF 4→0, **FPS unchanged**. Ring stays 512 KB.
- Encoder isolation disabled: Sub/f 9→6, **FPS unchanged**. Isolation kept;
  Hogdot submit-once (`052f063100`) not justified by this scene.
- AOT in the 2dog host: builds, crashes at Mono loader startup. Host project.
- BVH/pair micro-optimization of `_update_instance`: measured residual-dominated.
- Indexer optimize as a cost: falsified (~0.02 ms).

## Build / test cheat sheet

**This fork's templates:** `.\tools\webgpu\build-web-template.ps1 -Renderer
webgpu -Target release -Jobs 16` (run unredirected — piped stderr aborts the
script). All artifact variants rebuilt from current HEAD on 2026-12-16 evening
(release variants included). **Build policy while engine changes are in flight:
debug templates + editor only** — skip release variants until the change
freeze/packaging milestone, then rebuild releases once. (Owner direction
2026-12-16: day-to-day optimisation work is debug-only; release builds are
packaging artifacts, not iteration inputs. Promotion numbers still require
release templates - never mix template types inside one comparison.) Native
builds need `accesskit=no d3d12=no` to match (deps absent; the d3d12 check
exits 255 otherwise).

**GDScript bench:** assemble via `W:\Work\Godot\.tmp\assemble-bench-bundle.ps1`
(template zip + `animation-bench-webgpu.pck` → `bundle-<name>`), then from
`W:\Work\Godot\animation-bench-webgpu`:
`node capture.mjs bundle-<name> screenshots\x.png "clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20"`.
Env knobs added 2026-12-16: `BENCH_VIEW_WIDTH/HEIGHT` (default 1280×720),
`BENCH_KEEP_OPEN=1` (leaves browser+server running), `BENCH_NO_EMULATION=1` (drops the CDP viewport pin so the Edge window and the policy-2 Godot canvas resize freely - interactive only, never promotion numbers). One Edge at a time;
close other browsers/GPU apps for promotion numbers.

**2dogMT web bench:** from `W:\Work\Godot\2dogMT` (emsdk sourced):
`uv run build-godot.py --platform web --arch wasm32 --target template_release
--web-threads --webgpu` → overlay `godot\bin\web\template_release\libgodot`
into `.packages\2dog.browser-wasm.threads.release.net10\4.8.0.227\godot-web-threads\`
(replace whole folder) → `powershell -File .\build-corelib-seam.ps1`.
Then capture.mjs against `demos\mtdemo\mtdemo.web\AppBundle` with
`svbench=1&backend=pa-raw-render&merge=1` (+`&profile=1` only for attribution
runs; +`&shadows=1`, `&count=N` as needed). SurvivorLib restamp
(`build-survivor-lib.ps1 -Band 10`, from `demos/`) required after library
changes; band 12 intentionally skipped (no SDK).

**Native App:** `dotnet build AlphiSoft.Simulation.SurvivorDemo.App -c Debug`
(editor-run config; Release assemblies also build), launch:
`"W:\Program Files\Godot_v4.8-rc3_mono_win64\Godot_v4.8-rc3_mono_win64.exe"
--path <AppDir> -- --svbench --merge` (add `--quit-after=N` for a logged,
self-terminating run; window is 4/5 of the 4K panel, vsync off in
project.godot). Demo: `-- --autostart --workers=1000 --animals=200`.
In-game screenshots (game window only - never full-desktop):
`--screenshot=<path>` (+`--screenshot-delay=<s>`, default 5) or F12 in the
running demo; built into SurvivorDemo.App 2026-12-16 evening (uncommitted
pending owner verification at time of writing).

**Native PA tests:** build `AlphiSoft.Simulation.SurvivorDemo.UnitTests`, then
`run_tests.bat --test PerformanceAnimator_Tests` from that folder (output
under `W:\temp\test_output\...`; check `errors.log` first). 9/9 green.

## Instrumentation session (2026-12-16 evening, second session update)

**GPU Transaction Profiler landed in mt fork** (owner spec, owner-approved
plan): frame-level GPU transaction counts/bytes (draws, dispatches,
uploads, copies/readbacks, allocs/frees, binds, state, barriers, submits,
sync waits), per-pass rollups, top-16 buffer-upload offenders, skeleton-
upload bytes, sampled WebGPU driver dispatch/draw/submit recording costs.
Tiered capture: complete aggregates + bounded 8,192-event detail ring
(2 frame slots + 1 frozen slot, fixed memory, overflow counted).
Build gate: SCons `gpu_profiler=auto|yes|no` (auto = editor/debug only;
release compiled out entirely unless forced — verified empty object).
Design/audit/hook-map: `docs/gpu-transaction-profiler.md`. C#:
`GpuTransactionCapture` (SurvivorDemo library, by-name singleton).
Validated: TU compiles native+web, compile-out checked, runtime smoke
(dispatch=0 static known-answer, frozen capture E2E), overhead A/B at
2,000 boxes within noise (1,976 vs 1,977 FPS).

2dogMT port (ledger #6, committed: godot `8bf78cbfb0`, superproject
`0e72a566`, owner-verified demo): threaded --webgpu instrumented build
validated in the browser at the canonical arm: `dispatch=8250` (matches
skinned surfaces), `draw_indexed=8512 + 1 draw`, `skinned_meshes=8250`,
`skinned_meshes`-slash census `draws=10252`, `skeleton_upload_bytes=1056000`
(one atlas direct upload), `driver_dispatch_est_us=5056` (~0.61 us/dispatch
est), instrumented 12.37 FPS vs default 12.65 FPS single runs (within noise;
attribution only). Default release bundle clean (no profiler symbols; bench
logs `GPU_TXN_BENCH unavailable (engine built without GpuTransactionProfiler)`).

Demo fixes committed with the verification (AlphiSoft `e01de111` +
superproject `0e72a566`): full-rate animation default restored (removed
web 1/16 throttle + native distance-tier default; `?svtiers=1` opt-in
tiers, `?svsample=N` fixed period; full-rate browser sample at 221 rigs:
`dispatch=1471`, `draw_indexed=3375`, `skeleton_bytes=271824`,
`lod 1/1=221 applied=221 applyMs=4.32`); `LabelTextureFactory` retries
WebGPU's frame-deferred `GetImage()` atlas readback once per frame
(`CapturePending`) instead of falling back to per-avatar Label3D (labels-on
now matches labels-off: ~94 vs ~96 FPS at ~50 rigs); `SubViewport` added
to `SubViewportContainer` before the container enters the tree with
build/resize resolution logs (`survivor viewport 550x505 (panel 550x505,
window 1250x875)`); mtdemo host `?gpuprof=N` periodic `GPU_TXN` logging.
Open follow-up: crispness/fuzzy-image report on Edge (no adaptive
resolution in web demo; native App adaptive toggle defaults off). Edge
WebGPU detection was Edge's own hardware acceleration disabled (software
WARP), not the engine.

C# access note: `Engine.GetSingleton("GpuTransactionProfiler")` returns
null from C# (GodotSharp can only wrap classes in its glue;
`Constructors.Invoke` throws "Wrapper class not found"; glue regen is
pocketed). Fixed by bridge: `RuntimeProfiler` gained `gpu_txn_*` methods
(compiled/bound only with the profiler); `GpuTransactionCapture` calls
those; `IsAvailable` checks `HasMethod("gpu_txn_available")`. Details in
`docs/gpu-transaction-profiler.md`.

## Pending / next (in rough value order)

1. **Bulk bone-write API — POCKETED by owner instruction. Do not implement
   until told.** Design ready: `RenderingServer.skeleton_bone_set_transforms(
   RID, Transform3D[])` in both forks; PA apply bone writes ~5.3 ms web @1K
   (10.5 ms @2K) → 1,000 calls. Blocker: GodotSharp glue regeneration in both
   forks (native SurvivorDemo consumes stock 4.8-rc3 bindings). Don't half-land.
2. **Phase 3 instanced spike** (MultiMesh + bone-matrix texture from PA
   `BindBuffers`): kill criteria in Plan A §Phase 3 (shadow pass, palette
   upload >3 ms @1K, Tint). Note: rig merging is an opt-in diagnostic arm only (not default; blocks per-piece prop/gear removal) - engine-side delivery/render optimizations are the sanctioned path; reassess spike need on that basis.
3. **E10 LOD runs** — pose-delta/perceptual gate first; declared axis only,
   never counted as a renderer win. 2K targets need it (14.8 FPS unmodified).
4. **Native Debug canonical run + artifact rebuild - DONE 2026-12-16 evening
   (correction):** editor-run Debug merged median 80.73 FPS vs unmerged 20.56
   same-config interleaved (details + caveats in SurvivorDemo `benchmarks.md`;
   logs `.tmp/native-dbg-*.log`). The stock-rc3 Release export numbers (86.89)
   are cross-config inventory only - Debug/Release deltas are never wins.
   All artifact variants rebuilt from the
   patched HEAD on 2026-12-16 evening (progress log
   `.tmp/artifacts-rebuild-progress.txt`, ALL DONE). Build flags that
   match the 12/15 artifacts: native `accesskit=no d3d12=no` (deps absent;
   d3d12 check exits 255 otherwise). Cameras: use in-game capture
   (`--screenshot=<path>` / F12 in SurvivorDemo.App), never full-desktop.
5. **Shadow-readback hardening - AUDIT DONE 2026-12-16 evening:** render-bind
   risk closed (driver demotes read_write storage to read for render stages);
   mapped/readback interplay consistent. One gap: `command_clear_buffer` has
   no shadow invalidation in either fork (no engine callers in this tree;
   no ClassDB binding for clear/create-with-data, so unreachable today). One-line fix landed in both forks 2026-12-16 evening (owner-approved,
   ledger Amendment 3 first) and verified: 2dogMT merged capture draws
   3,002 / counter_ok=true / screenshot parity; mt template smoke green.
   Pending owner verification before commit. Detail: `docs/webgpu-port.md`
   audit entry. Shadows duplicate
   creation data in RAM until first invalidation (by design).
6. **Demo watch items** (not blockers): `ApplyFrame` 6.65 ms main-thread
   (bulk API target); `Decide`/`Pathfind` dominate sim CPU but are batched
   off-thread — revisit only if thinking ever saturates.
7. **AOT** remains a twodog.engine host/loader project.

## Pitfalls learned (do not rediscover)

- **Enabled per-instance profiler zones cost ~0.3 µs/op on web.** Default-off
  gating matters (2dogMT host now `?profile=1`; GDScript bench `profile=1`).
  Profiled FPS is attribution-only. Disabled zone = one atomic load.
- `RuntimeProfileZone(x)` is a **macro** expanding to a uniquely-named
  `RuntimeProfileScope` variable — write `RuntimeProfileZone(RuntimeProfiler::SUB_...);`
  bare, never `RuntimeProfileZone name(...)`.
- `bundle-planA-final` is the **instrumentation-only** binary (no per-instance
  zones; its dump stops at `rendering_indexer_optimize`), despite the name.
  Don't use it as a "final code" A/B control.
- GUI-subsystem Godot exe (editor binary) launched from PowerShell: stdout
  redirect captures **nothing** (0-byte log) and the shell returns instantly
  while the game runs detached. For logged runs use `cmd /c "... > log 2>&1"`
  + `--quit-after`, or read the on-screen HUD (screenshot the desktop).
- PowerShell `>`/`*>` on native commands writes **UTF-16** logs — read with
  utf-16 or expect grep misses. (capture.mjs output piped through
  `Select-String` in-shell is fine; file redirects are not.)
- Single-frame profiler snapshots vary ±30% under load; wall medians
  (3 runs, `counter_ok=true`) are promotion numbers, scopes attribute only.
- `build-web-template.ps1` aborts if stderr is piped (PowerShell promotes
  native warnings to errors) — run unredirected.
- `capture.mjs` must run from `animation-bench-webgpu/` (relative paths) and
  the template zip name has dots: `godot.web.template_release.wasm32.nothreads.zip`.
- `dotnet publish` for mtdemo.web runs via `build-corelib-seam.ps1` from the
  repo root (sanctioned pipeline). Never `dotnet build` the demo from its own
  folder. SurvivorLib restamp mandatory after library changes (`-Band 10`).
- Encoding map: godot/ C++ in both forks = **LF**; 2dogMT/AlphiSoft managed
  files + `Godot Game Engine changes.md` + benchmarks.md = **CRLF** (preserve;
  python binary appends used all session); godot-mt-webgpu markdown = LF;
  Plan A `.MD` = LF. Check with a CRLF/bareLF count after editing.
- C: scratch is forbidden in AlphiSoft/2dogMT repos: use `W:\temp` /
  `W:\Work\Godot\.tmp` (emsdk cache junction on C: is the sanctioned exception).
- One browser/GPU app at a time for honest FPS (AGENTS.md); Brave load visibly
  inflated worker timings this program. The desktop panel is 24 Hz — in-tab
  FPS is vsync-capped ~24; use Edge/CDP capture.mjs (32+ FPS numbers there are
  uncapped rAF intervals, `--disable-gpu-vsync`).
- `surface -1` guards: merge failures must abort cleanly, never index -1 into
  ArrayMesh; `AddSurfaceFromArrays` failure path exists for this.
