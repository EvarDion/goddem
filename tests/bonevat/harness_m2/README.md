# Bone VAT Milestone 2 harness snapshot

Committed source snapshot of the live GDScript validation harness in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` (the live harness project is
not a git repository). The live files and this snapshot are kept byte-identical
for the four source files:

- `bonevat_palette_compute.glsl` - RenderingDevice compute pass: samples the
  Milestone 1 RGBA16F animation texture, reconstructs reference-relative local
  transforms, performs FK and inverse-bind compose, writes a 3-row affine skin
  palette per bone into an RGBA32F storage image (one workgroup per unique pose,
  64 invocations covering up to 64 bones).
- `bonevat_vertex_skin.gdshader` - spatial vertex shader using
  `BONE_INDICES`/`BONE_WEIGHTS` and `texelFetch` from the compute palette
  (`width = bone_count * 3`, `height = pose_count`). The Bone VAT instance clears
  Skin/Skeleton binding so the engine does not pre-skin the mesh.
- `bonevat_validate.gd` + `bonevat_validate.tscn` - A/B harness against stock
  AnimationPlayer: identical skinned meshes, camera, clip, sample times and flat
  unshaded material; captures isolated PNGs, compares silhouette masks and
  pixels, reads back the GPU palette texture and compares each bone's skin matrix
  with stock `Skeleton3D.get_bone_global_pose() * Skin.get_bind_pose()`.

## Running (native Vulkan, gpu-lock exclusive)

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 180 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" res://bonevat/bonevat_validate.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 960x540 --disable-vsync -- `
  --clip=Walk --samples=6 --shot_dir=W:\temp\bonevat_m2_walk
```

Expected baked inputs in `W:\Work\Godot\animation-bench-webgpu\bonevat\`
(produced by `2dogMT/twodog.bonevat.tests` env-gated bake test):

- `human-priest_all.bvat.json` / `human-priest_all.bvat.dds`
- `human-priest_all.skeleton.json`

Clip runs: `--clip=Idle`, `--clip=Walk`, `--clip=Run`; options also include
`--asset_dir`, `--model`, `--no_readback=1`.

## Milestone 2 measured results (RTX 3060, Vulkan Forward+ 960x540)

| Clip | Max palette pos error | Max palette basis error | Min silhouette IoU | Max mask diff px | Samples |
|---|---:|---:|---:|---:|---:|
| Idle | 0.002988 m | 0.002203 | 0.997712 | 83 | 6 |
| Walk | 0.000366 m | 0.000365 | 0.999765 | 8 | 6 |
| Run | 0.000903 m | 0.002102 | 0.998961 | 33 | 6 |

Palette errors are GPU RGBA32F palette readback vs stock
`Skeleton3D.get_bone_global_pose() * Skin.get_bind_pose()`; they include 30 Hz
sampling + RGBA16F quantization + GPU NLERP vs stock interpolation. Silhouette
masks compare the isolated A/B captures at identical camera/time/clip/material;
max differing pixels are edge antialiasing differences (~34k character pixels
in Walk). Reports and PNGs are in `W:\temp\bonevat_m2_{idle,walk,run}\` and
side-by-side captures are `side_by_side_<Clip>.png`.

Non-skinned BoneAttachment props are hidden in both arms for this skinned-mesh
equivalence milestone. No engine C++ or production animation/render defaults
were modified.
