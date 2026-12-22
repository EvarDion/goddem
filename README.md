# Goddem

**Goddem** is an experimental fork of [Godot Engine](https://godotengine.org) focused on engine-level performance work for **Web deployment, multithreading, and large crowd/simulation workloads** such as RTS games, city builders, strategy games and other large-scale simulations.

Repository: <https://github.com/EvarDion/goddem>

> **Experimental:** Goddem is a research/optimisation fork, not a production-ready replacement for upstream Godot. APIs, performance characteristics and branch layout may change without notice. It is not affiliated with or endorsed by the Godot Foundation.

## Focus areas

- **Web:** WebGPU and WebGL rendering paths, WASM threads, browser deployment, and the 2Dog `libgodot` web/mono host integration.
- **Multithreading:** worker-pool tuning, parallel scene culling and AABB processing, rendering/fill parallel modules, and Safe-model multithreading improvements.
- **Large crowds and simulations:** high-count animated character and skinned-mesh workloads for RTS, city-builder and strategy/simulation scenes. This includes Forward+ skeleton-atlas/batched skinning, SoA skeleton storage, GPI CPU-SIMD kernels, animation fast paths, and render/scene-cull optimisations.
- **Profiling and benchmarks:** Tracy/RuntimeProfiler instrumentation, paired A/B benchmarking, memory/VRAM accounting and documented optimisation results.

## Current work

The main optimisation workstream lives on the **`feature/gpi`** branch, built on top of the `integration/webgpu` baseline. See the repository branches and the documentation below for the current state.

## Documentation

- [benchmarks.md](benchmarks.md) — benchmark results, profiles, memory/VRAM measurements and rejected experiments.
- [Plans/handover.md](Plans/handover.md) — current state, build/benchmark tooling and next steps.
- [Plans/ForwardPlusOptimizationPlan.MD](Plans/ForwardPlusOptimizationPlan.MD) — Forward+ optimisation plan and progress.
- [Plans/GoddemPlusGpuPipeline.md](Plans/GoddemPlusGpuPipeline.md) — preparation and planning for the GPU-driven pipeline (GDR).
- [docs/gdr.md](docs/gdr.md) — GDR settings, implemented stages and Stage 1 results.
- [Plans/](Plans/) — all optimisation plans and project handovers.
- [docs/webgpu-port.md](docs/webgpu-port.md) — WebGPU port and Godot 4.8 adaptation notes.

## Building

Goddem uses the Godot 4.8 build system. For general compilation instructions, see the official [Godot compilation documentation](https://docs.godotengine.org/en/latest/engine_details/development/compiling). Web/WebGPU template build scripts and project-specific notes are under `tools/webgpu/` and in the documentation above.

## License

Goddem is based on Godot Engine and is distributed under the same [MIT license](LICENSE.txt). Godot Engine is © its respective contributors.
