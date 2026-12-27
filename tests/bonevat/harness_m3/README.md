# Bone VAT Milestone 3 harness snapshot

Committed source snapshot of the live GDScript crowd/shared-pose harness in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` (the live project is not a git
repository). The four source files are byte-identical to the live copies:

- `bonevat_crowd_compute.glsl` - batched compute pass: one workgroup per unique
  animation pose, per-pose skeleton reference-pose/inverse-bind setup slot,
  shared RGBA16F animation texture asset, final skin palette written to a
  persistent RGBA32F storage image (`width = max_bones * 3`,
  `height = pose_capacity`). One dispatch covers all unique poses (no dispatch
  per character).
- `bonevat_crowd_skin.gdshader` - spatial vertex-shader skinning from the shared
  palette (`BONE_INDICES`/`BONE_WEIGHTS`, 4 influences) plus material albedo
  texture/tint variation. Different materials/textures share the palette; pose
  ids are bound per mesh instance.
- `bonevat_crowd.gd` + `bonevat_crowd.tscn` - pose grouping/cache, persistent
  pose upload buffer, single batched dispatch, scenario A-D validation,
  palette readback (finite values, material sharing, distinct reference-pose
  palettes), crowd screenshots and JSON reports.
- `result_*.json` - recorded Vulkan results for scenarios A-D at 100 characters
  and scaling runs A/C at 500 characters.

## Running (native Vulkan, gpu-lock exclusive)

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" res://bonevat/bonevat_crowd.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync -- `
  --scenario=D --count=100 --phases=8 --samples=3 --shot_dir=W:\temp\bonevat_m3_d
```

Options: `--scenario=A|B|C|D`, `--count=N`, `--phases=N`, `--samples=N`,
`--shot_dir=PATH`, `--asset_dir=DIR`.

Scenario meanings:
- A: worst case, unique clip/time state per character (100 characters -> 100 unique poses).
- B: common crowd, 3 clips x 8 discrete phase slots (100 characters -> 24 unique poses).
- C: highly shared crowd, all characters same clip/time (100 characters -> 1 unique pose).
- D: mixed models/materials: human-priest (A), dwarf-knight (B), synthetic
  human-priest reference-pose variant (C), elf-hunter (D), 4 material/texture
  variants; each skeleton setup has its own reference pose/palette rows, while
  different material characters of the same skeleton/state share a pose id.

## Measured results (RTX 3060, Vulkan Forward+, 100 characters, 3 samples)

| Scenario | Unique poses | Workgroups | Max share | Min share | Duplicates avoided | Dispatches | Grouping ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| A worst case | 100 | 100 | 1 | 1 | 0 | 1 | ~0.5-0.9 |
| B common crowd | 24 | 24 | 5 | 4 | 76 | 1 | ~0.5-0.8 |
| C highly shared | 1 | 1 | 100 | 100 | 99 | 1 | ~0.5-0.7 |
| D mixed models | 28 | 28 | 4 | 1 | 72 | 1 | ~0.5-0.7 |

All scenario assertions passed; palette readback had 0 non-finite values.
Scenario D used 4 skeleton reference-pose setups x 7 present phase slots = 28
unique poses; material variants within each skeleton/phase group shared a
palette (`max_share=4`). Readback comparison between human-priest and the
synthetic reference-pose variant at the same clip/time showed a max matrix
difference of `0.440` (distinct palettes as required).

Scaling runs (1 sample): 500-character C -> 1 unique pose, max share 500,
duplicates avoided 499, grouping ~5.7 ms; 500-character A -> 500 unique poses,
workgroups 500, grouping ~6.6 ms; both one compute dispatch and all assertions
passed. A 1000-character run exceeded the engine's default shader instance
variable buffer (4096 mesh instances; 1000 characters x ~6 meshes = ~6000) in
this individual-MeshInstance prototype; a MultiMesh/custom instance-data path
or larger project instance-uniform buffer is required for the full 10K
benchmark and is documented as a Milestone 3 follow-up.

Non-skinned BoneAttachment props are hidden in both arms as in Milestone 2.
No engine C++ or production animation/render defaults were modified.
