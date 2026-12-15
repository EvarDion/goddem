# W7 RuntimeProfiler data

Raw `ANIM_BENCH_PROFILE` payloads from the 100/1000-avatar WebGPU vs WebGL 2
benchmark on 2026-12-15.

- Engine source: `683ad2fd7f` (RuntimeProfiler imported from `4.8-patches`).
- Templates: non-threaded release WebGPU and WebGL 2, rebuilt from that source.
- Harness: uncapped Edge 159, 1280x720, Walk clip, animated, shadows off.
- `*-profile-run1..3.json`: three instrumented runs per configuration; each
  file is the full `RuntimeProfiler.get_frame_profile_blob()` payload plus a
  `top_nodes` array from `get_top_nodes(64)`.
- `webgl-100-static.json` / `webgl-1000-static.json`: supplementary `anim=0`
  runs used to separate animated skinned rendering from paused players.
- `summary.txt`: generated median tables and phase breakdowns
  (`W:\Work\Godot\.tmp\summarize-rtprof.mjs`).

The blob is a single last-completed-frame snapshot, not an average. Node rows
are capped at 250 (`profile_nodes=250`); subsystem/thread/class/render sections
are complete. WebGPU GPU timestamps are unavailable by design; `render_profile`
contains CPU submission deltas on both renderers. See the W7 section in
`benchmarks.md` for interpretation.
