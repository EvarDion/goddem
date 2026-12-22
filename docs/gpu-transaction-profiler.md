# GPU Transaction Profiler

Frame-level visibility into what the engine submits to the GPU: draws,
compute dispatches, buffer/texture uploads, copies and readbacks, resource
allocations, pipeline/uniform/vertex/index bindings, state changes,
barriers, submissions, sync waits, and sampled driver-side recording costs.

Implemented in this fork (`godot-mt-webgpu`) first, then ported to the 2dogMT
product fork under `Godot Game Engine changes.md` **ledger #6** (Amendment 1 =
C# bridge): `godot/` commit `8bf78cbfb0`, superproject `0e72a566` (owner-verified
demo). See the Phase 0 audit notes below for why the hook map looks the way it
does.

## Build gating (owner decision, 2026-12-16)

New SCons option `gpu_profiler=auto|yes|no` (default `auto`):

- `auto`: compiled in for editor and `template_debug` targets only
  (`env.debug_features`); compiled **out** of `template_release`.
- `yes`: compiled in for any target, including `template_release`
  (labelled diagnostic build; never a promotion config).
- `no`: compiled out everywhere.

When compiled out, `GPU_TRANSACTION_PROFILER_ENABLED` is undefined,
`main/gpu_transaction_profiler.h` is empty, every `GPU_TXN_*` macro expands
to nothing, and `gpu_transaction_profiler.cpp` compiles to an empty object
(verified: 615-byte `.obj`, no `GPUTxnProfiler` symbols at
`target=template_release gpu_profiler=no`). There is no runtime-off
fallback path in the binary — the code does not exist.

Audit finding (pre-existing): `runtime_profiler` (the older
`RuntimeProfiler` singleton) defaults to `yes` in SConstruct for **all**
targets, so release templates currently ship it (runtime-gated). Aligning
it to the same auto treatment is a follow-up in the template build scripts
(`runtime_profiler=no` for default release builds); not done here to avoid
silently changing canonical web builds in the same change.

## Architecture

### Tiered capture (bounded memory, no leaks)

- **Aggregates** (always complete when enabled): per-category counts and
  requested bytes, per-pass rollups (draws/dispatches/uploads/upload
  bytes/binds), vertex/index/instance/workgroup sums, top-16 buffer-upload
  offenders by RID, skeleton-upload calls/bytes/skeletons, overflow
  counters per category, and sampled driver-timing buckets.
- **Detail ring**: fixed 8,192 events × 48 B per frame slot, preallocated
  at construction, reused every frame. Two slots only (current + last
  completed) — nothing accumulates across frames. Overflow increments
  per-category dropped counters and never blocks or allocates.
- **Frozen frame**: `capture_next_frame()` records the next frame fully,
  then pauses detail (aggregates keep running) until `clear_frozen()`, so
  a captured frame is not overwritten before it is read.

At 1,000 unmerged avatars the detail ring will overflow most frames
(~10k draws + ~8k dispatches + ~9k uploads before binds). That is
expected: aggregates + top-K are the primary product; detail is for
frozen frames and small scenes. `complete=false` + `overflow_total`
in every summary says so explicitly.

### What is deliberately not measured

- **No per-event timestamps.** Events carry an implicit sequence number
  (ring index). Per-event clocks cost ~0.3 µs/op on web (JS-boundary
  clock) and would dominate the frame being measured. Coarse timings
  exist only as sampled driver buckets (below).
- **No GPU execution timestamps (v1).** The WebGPU driver has timestamp
  query scaffolding (`_timestamp_readback_callback`), but results are not
  wired into this profiler. `limitations` in every summary states this.
  CPU recording/submission time is never presented as GPU time.
- **Requested bytes ≠ bus traffic.** Byte counts are what the RD API was
  asked to transfer. No PCIe/driver-staging claims.
- **No material/mesh attribution.** RD/graph layers see backend IDs, not
  materials. Events carry backend/RID ids; join offline via
  `get_resource_details(rid)` (registry: type/size/alloc frame).
- **Bind redundancy (v1)**: graph-layer bind instructions are counted as
  issued. Distinguishing redundant re-binds from genuine transitions
  needs per-command-buffer last-bound tracking; not implemented yet.
- **Local RenderingDevice instances** rotate the same global frame slots
  (they are not produced by our workloads; main-instance frames are the
  measured surface).

### Frame lifecycle

`RenderingDevice::_begin_frame` rotates slots (previous current becomes
the readable last-completed frame); `_end_frame` publishes
(`complete=true`, generation bump). GLES3 uses
`RasterizerGLES3::begin_frame/end_frame` the same way. Snapshots are
read generation-checked; the summary carries `frame_id` for joining with
RuntimeProfiler blobs and PA apply diagnostics.

### Pass attribution

Thread-local pass stack (`GpuTxnPassScope`), set at storage level.
Wired: `SKINNING` around `MeshStorage::update_mesh_instances` (RD).
Passes: unknown, scene_update, skinning, shadow, main, compute, upload,
present. Only counts/bytes per pass — no per-pass GPU time in v1.

### Driver record-vs-translate split (WebGPU)

Sampled timing in the WebGPU driver: `command_compute_dispatch`,
`command_render_draw`, `command_render_draw_indexed` time the whole
driver call (flush push constants + wgpu encoder call) on 1-in-64 calls,
scaled ×64 into `driver_timings.dispatch/draw` (`*_est_us`,
`*_est_calls`, `samples`). `wgpuQueueSubmit` is timed every call into
`submit`. `GRAPH_EXECUTE` times `execute_chained_cmds` at the RD layer.
This splits CPU-side recording cost from actual submissions — the
harness's previous ~9–11 ms dispatch figure was an ablation estimate.

## Hook map (Phase 0 audit outcome)

| Backend | Funnel | Hooks |
|---|---|---|
| Vulkan / WebGPU / Metal / D3D12 / Mobile renderer | `RenderingDevice` + `rendering_device_graph.cpp` (all draws/dispatches/binds/copies/barriers execute here) | uploads at `buffer_update`/`buffer_update_direct`/`texture_update` (+`_texture_initialize`); allocs at buffer/texture creators; frees at `_free_internal`; submits in `execute_chained_cmds`; graph in `_run_draw_list_command`/`_run_compute_list_command`/command-group execution |
| WebGPU driver internals | `drivers/webgpu/rendering_device_driver_webgpu.cpp` | sampled dispatch/draw/submit timings only |
| GLES3 / Compatibility / WebGL | `drivers/gles3/...` (bypasses RenderingDevice; webgl template builds with `rendering_device=no`) | frame begin/end in `rasterizer_gles3.cpp`; main mesh draws in `rasterizer_scene_gles3.cpp`; skeleton texture uploads in `storage/mesh_storage.cpp`; texture uploads in `storage/texture_storage.cpp` (`_texture_set_data`). Partial by design in v1: no bind/state detail. |

Double-counting avoided by construction: staging-flush copies in the
graph (`TYPE_BUFFER_UPDATE` / `TYPE_TEXTURE_UPDATE` commands) are the
execution of requests already counted at the RD entry points, so they
are not re-recorded. Texture create-with-data is counted once via
`_texture_initialize`.

## C# API

`GpuTransactionCapture` (SurvivorDemo library) mirrors `FrameProfileCapture`:
by-name calls, `IsAvailable` false + explanatory `UnavailableMessage` string
when the engine was built without the profiler (the Release behaviour).
Methods: `SetEnabled`, `IsEnabled`, `CaptureNextFrame`, `ClearFrozen`,
`TrySummary`, `TryEvents`, `GetSnapshotJson`, `TryResourceDetails`.

**GodotSharp bridge (found in the 2dogMT port, 2026-12-16 evening).**
`Engine.GetSingleton("GpuTransactionProfiler")` returns null from C# even
when `HasSingleton` is true: GodotSharp can only wrap native classes present
in its generated glue (`Constructors.Invoke` throws "Wrapper class not found
for type", caught -> null), and glue regeneration is pocketed. The
`RuntimeProfiler` class IS in the glue in both forks, so the C# API calls
`gpu_txn_*` forwarding methods on the `RuntimeProfiler` singleton
(`gpu_txn_available`, `gpu_txn_set_enabled`, `gpu_txn_is_enabled`,
`gpu_txn_capture_next_frame`, `gpu_txn_clear_frozen`,
`gpu_txn_get_frame_summary`, `gpu_txn_get_events`,
`gpu_txn_get_resource_details`, `gpu_txn_get_snapshot_json`). Those bridge
methods are declared and bound **only** under
`GPU_TRANSACTION_PROFILER_ENABLED`: a default release build has none of
them, so the C# `IsAvailable` check (`HasMethod("gpu_txn_available")` +
call) returns false with no stub code present. Engine-side GDScript can
still use the dedicated `GpuTransactionProfiler` singleton directly.

Engine-side bound methods on `GpuTransactionProfiler`: `set_enabled`,
`is_enabled`, `set_detail_enabled`, `capture_next_frame`, `clear_frozen`,
`set_event_limit`, `set_backend_name`, `set_config_label`,
`get_frame_summary`, `get_events(category, max_count)`,
`get_resource_details(resource_id)`, `get_frame_snapshot_json`.

Snapshot JSON/Dictionary distinguishes measured zero from unavailable:
unsupported items are `null` equivalents via the `limitations` array and
explicit counters; `complete`/`overflow_total` gate detail trust.

## Validation status

Done (2026-12-16 evening):

- Native editor: all 9 changed TUs compile (`scons platform=windows
  target=editor accesskit=no d3d12=no`, per-object targets); full editor
  rebuild + link clean (8m29s, `-j12`).
- Web: `gpu_transaction_profiler.cpp`,
  `rendering_device_driver_webgpu.cpp`, `rendering_device_graph.cpp`,
  `rendering_device.cpp` compile for `template_debug` wasm32 (pre-existing
  warnings only).
- Compile-out: `template_release gpu_profiler=no` objects for the key TUs
  compile; profiler object is 615 B with no profiler symbols.
- C# `GpuTransactionCapture` compiles in the SurvivorDemo library (0 errors).
- Runtime smoke (editor binary, Forward+/Vulkan, static 24-box scene):
  singleton present, `backend=Vulkan`, `config=editor-debug`,
  `dispatch=0` (known-answer for an unskinned scene), draws 50, submits 2,
  buffer_update 8 / 18,352 B, graph_execute bucket measured (~110 µs).
  Frozen-frame capture verified end-to-end (events + JSON readable after
  the normal slot rotation; a dedicated frozen slot holds the frame until
  `clear_frozen()`).
- Overhead A/B (same binary/scene, 2,000 boxes, vsync off, 10 s each):
  profiler on 1,976 FPS / off 1,977 / detail-off 2,002 — within noise at
  this scene's event rate. Avatar-rate overhead (30k+ events/frame, web)
  is NOT measured by this; `record()` makes no clock calls, and
  detail-off (aggregates-only) mode exists for attribution runs that must
  stay close to clean timing. Profiled numbers remain attribution-only.

Avatar-rate validation on the 2dogMT web fork (ledger #6, 2026-12-16
evening; threaded template_release, WebGPU, Mobile renderer, 1,000
unmerged avatars, 1280x720, vsync disabled):

- Canonical default bundle (`gpu_profiler=auto` -> release compiled out):
  `godot.wasm` has no `GpuTransactionProfiler` / `get_frame_summary` /
  `gpu_txn_available` symbols; bench report logs `GPU_TXN_BENCH unavailable
  (engine built without GpuTransactionProfiler)` (C# API stays callable,
  explanatory message); `ANIM_BENCH_RESULT` 12.65 FPS, draws=10252,
  primitives=3530058, counter_ok=true, sample verified.
- Instrumented bundle (`gpu_profiler=yes`): `GPU_TXN_BENCH frame=86
  backend=WebGPU config=template-release-instrumented complete=false
  event_count=8192 overflow=33453 draw=1 draw_indexed=8512 dispatch=8250
  bind_pipeline=10 bind_uniform_sets=8274 buffer_update=5
  buffer_update_bytes=12464 buffer_update_direct_bytes=1056000
  submit=2 sync_wait=1 skeleton_upload_calls=1 skeleton_upload_bytes=1056000
  indices=8430213 driver_dispatch_est_us=5056 driver_dispatch_est_calls=8256
  driver_draw_est_us=4096 driver_draw_est_calls=8512 driver_submit_est_us=24
  driver_graph_est_us=555`. Known-answer: dispatch = 8,250 matches the
  skinned surface count; RD-level draws = 8,512 indexed + 1 non-indexed
  (the higher-level RenderingServer census of 10,252 is unchanged from
  pre-port, as are primitives and screenshot). Skeleton upload is the
  atlas path: one 1,056,000-byte direct upload. The detail ring overflows
  as predicted at this rate (aggregates still complete).
- Overhead at the avatar rate: instrumented 12.37 FPS vs default 12.65 FPS
  single runs (within run noise; attribution-only comparison, never a
  promotion result; detail-off mode exists for closer-to-clean runs).

Pending:

- WebGL runtime capture (GLES3 hooks compiled, not yet run); Android/Mobile
  device capability report when hardware is in the loop.
- Memory-flat RSS check over a long run (fixed-size by construction:
  2 slots + 1 frozen slot + fixed registry; no post-construction
  allocation on the record path).
- mt fork's own GDScript bench run with the profiler (same code, GDScript
  side validated on native smoke).

Landed and verified (2026-12-16 late evening):

- 2dogMT port committed: `godot/` `8bf78cbfb0` (profiler port + `RuntimeProfiler`
  `gpu_txn_*` bridge), superproject `0e72a566` (ledger #6 + host changes +
  SurvivorLib restamp). Owner-verified in-browser demo: "demo performance is
  solid now".
- Host periodic logging: `mtdemo.web` `?gpuprof=N` logs a `GPU_TXN ...` summary
  every N seconds (1 = 3 s, 0/absent off); benchmark view logs `GPU_TXN_BENCH`.
- Demo fixes landed with it (AlphiSoft `e01de111`):
  - **full-rate animation default restored** (web 1/16 throttle and native
    distance-tier default removed; `?svtiers=1` opt-in tiers, `?svsample=N`
    fixed period). Full-rate browser sample (221 rigs): `dispatch=1471`,
    `draw_indexed=3375`, `skeleton_bytes=271824`, `lod 1/1=221 ... applyMs=4.32`.
  - **WebGPU label atlas capture** now retries the frame-deferred `GetImage()`
    readback once per frame (`LabelTextureFactory.CapturePending`), removing the
    per-avatar Label3D fallback (labels-on ~94 FPS vs labels-off ~96 FPS at
    ~50 rigs; `Label atlas captured (2048x2048): 13 icon glyphs, 1024 names.`).
  - **SubViewport 1:1 with panel**: viewport added to the container before the
    container enters the tree; resize/build logging
    (`survivor viewport 550x505 (panel 550x505, window 1250x875)`).
- Follow-up open: crispness/fuzzy-image report on Edge; no adaptive-resolution
  code in the web demo (native App adaptive toggle defaults off) - candidates
  are SubViewport blit filter, no MSAA, mesh LOD (`?svlod=1`), label atlas
  linear filter. Edge WebGPU detection issue was Edge hardware acceleration
  disabled in the profile (software WARP), not the engine.

## Follow-up (2026-12-16 evening, mt fork): pass attribution + bind/push buckets

- **Pass attribution fixed:** the `GpuTxnPassScope` active while the renderer records a
  compute list is now captured into `ComputeInstructionList::pass`, stored in
  `RecordedComputeListCommand::pass`, and restored with a `GpuTxnPassScope` around
  `_run_compute_list_command` during graph execution (where RD-level `GPU_TXN_RECORD`
  hooks actually fire). `MeshStorage::_update_dirty_skeletons` sets the `UPLOAD` pass.
  Validated on the non-C# 1000-avatar bench:
  `skinning` = 8,250 dispatches / 16,501 bind-category ops, `upload` = 1 event /
  1,056,000 B, `unknown` = 8,513 draws / 8,371 binds (draw path).
- **New appended driver timing buckets (sampled 1-in-64 x64):**
  `bind_compute_uniform_sets`, `bind_render_uniform_sets`, `flush_push_constants`.
  `_gpu_txn_should_sample` counters array sized from `GpuTxnDriverBucket::COUNT`.
  Baseline finding on the 1000-avatar bench: `bind_compute_uniform_sets` was
  ~13.1 ms/frame (larger than dispatch ~4.8 ms or draw ~3.2 ms), `flush_push_constants`
  ~3.8 ms/frame. After the bind-path and params-buffer changes those dropped to
  ~4.2 ms and 0 ms respectively; see `Plans/GodotEngineOptimizationPlan.Md` progress log.
- Reminder: these are sampled single-frame CPU recording estimates (attribution only),
  not GPU execution timestamps. Compile-out semantics are unchanged: with
  `GPU_TRANSACTION_PROFILER_ENABLED` absent these hooks/buckets do not exist.


## Second-pass driver/RD notes (2026-12-17, mt fork)

- Added `API_TRAIT_UNIFORM_SET_PREPARE_IS_NOOP` (base false, WebGPU true) and a
  cached `uniform_set_prepare_required` flag in RenderingDevice. On WebGPU this
  skips recording per-set `add_*_list_uniform_set_prepare_for_use` graph
  instructions, since `command_uniform_set_prepare_for_use` is a no-op. In the
  1,000-avatar profile this removes ~24.7k compute and ~42k draw redundant graph
  instructions per frame.
- Added a single-set/no-dynamic/no-PC fast path and cached compatible bind group in
  the WebGPU driver, plus guarded push-constant flush calls in compute dispatch and
  render draw_indexed.
- Negative result: creating skeleton uniform sets with the 2D/3D shader variant
  instead of `version_shader[0]` regressed clean-release wall throughput
  (~19.0 -> ~18.4 FPS) and was reverted despite neutral-looking profiled debug data.

## Parallel-execution M1 profiling note (2026-12-17, mt fork)

With the threaded template and M1 enabled, `rendering_instance_aabb`
collapses from 10,250 per-call zones (original serial `_update_instance_aabb`
path) to a single batch zone call around `mesh_get_aabb_batch`; WorkerThreadPool
worker time appears as per-thread `worker_tasks` rows (slots 1-4, ~2.2-2.8 ms
aggregate across 4 workers in the 1000-avatar debug profile). Main-thread staging
shows up under `rendering_dirty_instances` exclusive while the existing
`rendering_update_instance`/BVH/pair zones stay unchanged. The threaded browser
logs one Emscripten startup message `Blocking on the main thread is very
dangerous ...` (main-thread group wait busy-wait fallback); runs remain valid
(`counter_ok=true`, no exceptions). See `Plans/ParallelExecutionOptimizationPlan.MD`.

### M1 staging profile follow-up (2026-12-17, after staging optimization)

After removing the per-frame precompute/surface `HashMap`s, persistent scratch and
direct result writes, the threaded 1000-avatar debug profile (3 runs,
`profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`)
shows the staging penalty gone:

- nothreads: `rendering_instance_aabb` 5.130-5.950 ms (10,250 calls);
  `rendering_dirty_instances` incl 23.525-26.225 ms / excl 5.045-5.295 ms;
  `rendering_update_instance` excl 8.595-9.545 ms.
- threaded: `rendering_instance_aabb` 0.790-0.930 ms (1 batch, excl 0.176-0.178
  ms); `rendering_dirty_instances` incl 20.370-21.566 ms / excl 4.868-4.917 ms
  (old M1 threaded excl was 6.3-7.3 ms); `rendering_update_instance` excl
  9.796-10.579 ms (still ~1.2 ms above serial; unchanged code path);
  `worker_tasks` 2.257-2.612 ms aggregate across slots 1-4, `worker_wait`
  0.740-0.894 ms over 2 waits. `rendering_skinning` 5.345-6.525 ms and
  `animation_mixer` 5.665-7.040 ms remain the next hot targets (M2/M3).
- Transactions unchanged: `draw_indexed=8512`, `dispatch=8250`,
  `workgroups=237500`, `skeleton_upload_calls=1`, `skeleton_upload_bytes=1,056,000`,
  `complete=true`, `overflow_total=0`.

### Skinning subzone diagnostic and process-group profiler caveat (2026-12-17)

Temporary `rendering_skinning_prep` / `rendering_skinning_record` subzones
(reverted after measurement) showed that inside the threaded debug
`rendering_skinning` 5.340 ms zone at 1,000 avatars, only 0.719 ms is the
descriptor prep loop and 4.615 ms is RD compute-list recording (`compute_list_bind_uniform_set`
+ `compute_list_dispatch_threads` per task for 8,250 dispatches). GPU transaction
driver-timing estimates attribute ~5.9 ms to compute uniform-set binds and ~5.6 ms
to dispatches (debug profile, overlapping the rasterizer/present phase), pointing
command-count reduction at M4 batched skinning as the main lever.

Profiler caveat for `Node.process_thread_group = SUB_THREAD`: RuntimeProfiler
node zones (`AnimationPlayer`, `Skeleton3D`, etc.) are not recorded when nodes
run on WorkerThreadPool threads, so profiled frames (`profile=1`) artificially
favor the threaded-group arm (debug profiled `scene_tree_process` 16.405 ->
7.954 ms; release profiled frame 68.25 -> 56.59 ms). Unprofiled clean-release
measurement showed no gain (tg0 median 19.165 FPS vs tg1 19.13 FPS, paired
median -0.075 FPS / +0.195 ms over 8 interleaved pairs); always validate
parallel Node changes with unprofiled release wall-clock comparisons.

### M4 batched compute skinning transaction signature (2026-12-17)

With M4 batched compute skinning on the WebGPU skeleton-atlas path, the per-frame
GPU transaction profile at 1,000 avatars changes signature (threaded debug):
- `dispatch` **8,250 -> 33** (`workgroups` 237,500 -> **233,711**), the intended
  effect of one dispatch per mesh surface batch.
- `draw_indexed` unchanged **8,512** (draws are not batched yet).
- `buffer_update` 5 -> **38** (task-table + batched push-constant uploads; small),
  `buffer_update_direct=1` / **1,056,000 B** (skeleton atlas upload unchanged).
- `bind_uniform_sets` **57** (bindings collapse with dispatches).
- `complete=true`, `overflow_total=0`; `rendering_skinning` zone **5.34 -> 0.56 ms**
  and `rendering_rasterizer_end` ~11.4 -> ~4.3-5.0 ms (driver no longer translates
  8,250 compute binds/dispatches).

### Opt1 shared batch vertex arrays transaction signature (2026-12-17)

With M4 shared batch vertex arrays + base-vertex draws + instance-buffer range flush
(threaded debug, 1,000 avatars animated, `gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`):
- `draw=1`, `draw_indexed=8,512`, `dispatch=33`, `skeleton_upload_calls=1`
  (1,056,000 B) unchanged; `buffer_update=38`, `buffer_update_direct=1`, `submit=2`,
  `sync_wait=1`; `complete=true`, `overflow_total=0`.
- `bind_vertex_buffers` **8,260 -> 43** (shared per-surface VAO + base vertex),
  `bind_uniform_sets` 8,274 -> 57, `bind_index_buffer` 8,260 -> 55,
  `bind_pipeline=10`, `push_constants=400 B`.
- Profiled debug (opt1) subsystems (ms inclusive/exclusive, invocations):
  `rendering_viewport_draw` 4.879/1.281 (1), `rendering_fill_render_list`
  0.426/0.426 (1), `rendering_fill_instance_data` 1.084/1.084 (2),
  `rendering_render_list` 1.379/1.379 (2), `rendering_draw_list_end` 0.024/0.024 (4),
  `rendering_rasterizer_end` 1.245/1.189 (1), `rendering_graph_execute` 0.046/0.005 (1);
  unchanged hot modules: `rendering_update_instance` 11.977/9.705 (10,250),
  `rendering_dirty_instances` 19.624/4.962 (1), `rendering_instance_aabb` 0.760/0.160 (1),
  `rendering_skinning` 0.560/0.560 (1), `rendering_skeleton_upload` 1.925/1.925 (2),
  `scene_tree_process` 16.13/8.77 (1), `animation_mixer` 5.597/5.597 (1,000),
  `worker_tasks` 0.415, `worker_wait` 0.725; `frame_time_us=42,030`.
- Clean release 8 interleaved pairs vs `bundle-m4-release-threaded`: old median
  30.53 FPS / 32.76 ms -> **36.495 FPS / 27.41 ms** (+19.54% median FPS, paired median
  +5.295 FPS / -4.805 ms, 8/8 positive); static 71.97 -> 122.72 FPS with outside-HUD
  pixel diff 0. Logs `.tmp/opt1-*`, `.tmp/opt2-*`.
