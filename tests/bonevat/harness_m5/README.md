# Bone VAT Milestone 5 phase-quantisation harness snapshot

Committed snapshot of the live GDScript phase-quantisation crowd harness in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` plus the Vulkan results. Live
source files are byte-identical to this snapshot:

- `bonevat_phase.gd` + `bonevat_phase.tscn` - Milestone 5 harness built on the
  Milestone 3 shared-pose crowd path. Characters receive deterministic
  stratified continuous phases; each looping clip's phase is optionally mapped
  to the nearest `bucket / bucket_count` centre before pose grouping and GPU
  dispatch. For every sample it runs an exact-time pass and a quantised pass
  over the same crowd state, then measures unique-pose reduction, pose grouping
  and mesh-binding timings, per-character phase error, bucket population,
  exact-vs-quantised GPU palette matrix error, rendered silhouette IoU/mask
  differences, palette finiteness, and scenario D mixed-model/material sharing
  and distinct reference-pose palettes. `--buckets=0` is the exact-time control.
- `bonevat_crowd_compute.glsl` - unchanged Milestone 3 shared-palette compute
  pass (one workgroup per unique pose, persistent palette image). Copy included
  for a self-contained snapshot.
- `bonevat_crowd_skin.gdshader` - unchanged Milestone 3 shared-palette vertex
  skinning with material texture/tint variation. Copy included for
  completeness.
- `result_<Scenario>_<count>_b<buckets>.json` - recorded Vulkan Forward+
  validation/scaling reports (RTX 3060, 1280x720). `B` = common crowd with
  3 clips and continuous phases; `D` = mixed models/materials with continuous
  phases per skeleton. The 100-character runs use 3 sample phase offsets; the
  500-character scaling runs use 1 sample. `result_B_100_b0.json` is the
  exact-time control.

## Phase-quantisation rules

- Phases are continuous per character: scenario B distributes characters over
  Idle/Walk/Run with deterministic stratified phases (unique exact times per
  clip); scenario D distributes characters over 4 skeleton reference-pose
  setups and 4 material variants with the same per-skeleton phase scheme.
  Scenario C keeps all characters at one shared phase; scenario A uses one clip
  with unique phases.
- For looping clips and `buckets > 0`: `bucket = floor(phase * buckets + 0.5) %
  buckets`, effective phase `bucket / buckets`, effective time
  `fposmod(effective_phase * duration, duration)`. Error is the circular
  distance to the exact phase. Non-looping clips and `buckets == 0` retain
  exact time.
- Grouping key remains `skeleton_index | clip_index | effective_time_tick |
  speed | blend_state | procedural_flag`; mesh/material remain excluded so
  different appearances still share a palette. No per-character dispatch is
  introduced; one compute dispatch covers unique poses (one workgroup per
  pose).

## Running (native Vulkan, gpu-lock exclusive)

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" res://bonevat/bonevat_phase.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync -- `
  --scenario=B --count=500 --buckets=16 --samples=1 --shot_dir=W:\temp\bonevat_m5_b_500_16
```

Options: `--scenario=A|B|C|D`, `--count=N` (default 100), `--buckets=N`
(default 16; `0` = exact time, `1..4096` supported), `--samples=N` (default 3),
`--shot_dir=PATH`, `--asset_dir=DIR`. The harness uses the existing Milestone 1
RGBA16F animation/skeleton assets in `res://bonevat/` and the Milestone 3
compute/skin shaders.

## Measured results (RTX 3060, Vulkan Forward+, 1280x720)

Unique-pose reduction and performance metrics. Times are CPU grouping and
assignment times reported by the harness (one dispatch; workgroups = unique
poses). `B` includes Idle/Walk/Run (fast Run phases produce larger palette
differences); `D` uses Idle across four skeleton reference-pose setups.

| Scenario | Count | Buckets | Exact unique | Quant unique (samples) | Reduction ratio | Group ms exact/quant | Phase err max cycles / sec | Palette max elem | Min mask IoU | Max mask diff px |
|---|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|
| B | 100 | 0 | 100 | 100 (control) | 1.00 | 1.316 / 1.105 | 0.000000 / 0.0000 | 0.000000 | 1.000000 | 0 |
| B | 100 | 16 | 100 | 48, 48, 48 | 2.08 | 1.190 / 1.090 | 0.031117 / 0.0769 | 0.552156 | 0.976111 | 5922 |
| B | 100 | 32 | 100 | 86, 85, 87 | 1.16 | 1.220 / 1.149 | 0.015496 / 0.0387 | 0.245822 | 0.985651 | 3542 |
| B | 100 | 64 | 100 | 96, 96, 94 | 1.05 | 1.165 / 1.196 | 0.007783 / 0.0190 | 0.176049 | 0.992209 | 1917 |
| B | 500 | 16 | 500 | 48 | 10.42 | 5.594 / 5.179 | 0.031176 / 0.0778 | 0.527409 | 0.979949 | 5087 |
| B | 500 | 32 | 500 | 96 | 5.21 | 5.633 / 5.294 | 0.015619 / 0.0390 | 0.291574 | 0.989544 | 2639 |
| B | 500 | 64 | 500 | 192 | 2.60 | 6.144 / 5.805 | 0.007792 / 0.0194 | 0.170634 | 0.994432 | 1402 |
| D | 100 | 16 | 100 | 63, 63, 64 | 1.58 | 1.161 / 1.160 | 0.031196 / 0.0780 | 0.021121 | 0.995058 | 1189 |
| D | 100 | 32 | 100 | 90, 90, 85 | 1.13 | 1.266 / 1.241 | 0.015610 / 0.0390 | 0.010715 | 0.997703 | 552 |
| D | 100 | 64 | 100 | 99, 98, 98 | 1.02 | 1.220 / 1.283 | 0.007783 / 0.0195 | 0.006876 | 0.998934 | 256 |
| D | 500 | 16 | 500 | 64 | 7.81 | 5.611 / 5.288 | 0.031045 / 0.0776 | 0.019903 | 0.996060 | 980 |
| D | 500 | 32 | 500 | 128 | 3.91 | 6.236 / 5.672 | 0.015581 / 0.0390 | 0.010473 | 0.997948 | 510 |
| D | 500 | 64 | 500 | 256 | 1.95 | 6.236 / 6.356 | 0.007802 / 0.0195 | 0.006786 | 0.998881 | 278 |

Additional observations:

- At 500 characters the pose count converges to the theoretical bucket limit:
  scenario B `3 x buckets` (48/96/192), scenario D `4 x buckets`
  (64/128/256), reducing compute workgroups, palette writes and pose upload
  bytes by the same factor (e.g. B/500/16: 500 -> 48 workgroups, 8000 -> 768
  upload bytes; D/500/16: 500 -> 64 workgroups, 8000 -> 1024 bytes).
- At 100 characters the 64-bucket settings have more phase slots than
  characters in a clip/skeleton group, so the reduction is small (B: 100 -> ~94,
  D: 100 -> ~98). Phase quantisation is only a meaningful win when characters
  per clip/skeleton exceed or approach the bucket count.
- Phase error is bounded by half a bucket: ~0.031 cycle at 16, ~0.0156 at 32,
  ~0.0078 at 64. CPU grouping time is roughly unchanged (quantisation adds a
  small amount of per-character work, while fewer unique poses reduce key
  insertion and upload work); assignment time is unchanged. Total GPU render
  frame time is not separately measured here; benchmark workstream covers full
  frame metrics.
- Visual quality degrades monotonically as buckets decrease. Scenario D (Idle)
  is nearly indistinguishable even at 16 buckets (min IoU 0.995, palette max
  element error 0.021). Scenario B (includes fast Walk/Run phases) shows a
  clearer trade-off at 16 buckets (min IoU 0.976, max fast-bone palette
  position difference ~0.40 m); 32 buckets ~0.986 IoU, 64 buckets ~0.992+
  IoU. Use 32/64 buckets where fast clips are visible; reserve 16 buckets for
  distant crowds or lower-motion clips. Exact-time mode (`buckets=0`) remains
  available for close-ups; per-character distance/importance policy is future
  runtime integration work.
- Scenario D mixed validation found cross-material shared phase groups at every
  setting and verified distinct palettes across skeleton reference-pose
  identities (`material_shared_groups` 34/10/1 at 100 characters and
  64/128/207 at 500 for 16/32/64 buckets; `distinct_skeleton_state_groups`
  checked in all reports, zero errors). The exact-time control (`b0`) produced
  identical palettes and images (`max_palette_err=0`, `min_mask_iou=1.0`).
- All 13 runs exited 0 with `assertions_ok=true`, zero non-finite palette
  values, one compute dispatch per frame and workgroups = unique poses; no
  engine/RD/script errors were logged.

## Artifacts

- Temporary run outputs (exact/quant PNG captures, background reference,
  reports): `W:\temp\bonevat_m5_b_100_*`, `bonevat_m5_b_500_*`,
  `bonevat_m5_d_100_*`, `bonevat_m5_d_500_*`.
- Run log: `W:\Work\Godot\.tmp\bonevat-m5-runs.log`.
- Committed snapshot: this directory (`result_*.json` copies above).

No engine C++ or production animation/render defaults were changed. The
compressed `bvat_quantized_v1` asset decode has been validated in the separate
Milestone 4 single-character harness; extending the Milestone 3/5 crowd path to
decode compressed assets directly is follow-up benchmark integration work.
WebGPU execution remains unavailable in the current native pin.
