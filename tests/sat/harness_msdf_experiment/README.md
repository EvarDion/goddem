# SAT SDF official harness snapshot (adopted from MSDF/SDF experiment)

Source: `W:\Work\Godot\animation-bench-webgpu` (not a git repository).
Snapshot is the official SAT SDF harness: single-model-agnostic SDF/vector
representation selection, blur slider, per-tier F1 tint palette, 96 px SDF
default recommendation. The pre-experiment BC4 baseline harness is in
`../harness_baseline/`.

2026-12-27: snapshot updated with the opt-in GDScript terrain validation mode
(`--terrain=1`, `--terrain_height=<m>`, `--terrain_resolution=N`): procedural
heightfield mesh, avatars placed on the terrain surface, a flat coloured plane
under/around the mesh to expose edge leaks, and terrain-conforming SAT shadow
shaders (`sat/sat_shadow_terrain*.gdshader`). Flat-ground defaults are unchanged
(`--terrain=0`).
