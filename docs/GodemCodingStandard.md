# GODDEM C++ CODING STANDARD
## Godot 4.8 Fork — Engineering & Development Guidelines

**Status:** Proposed Standard  
**Applies to:** All C++ code developed or modified within the Goddem engine.  
**Objective:** Maintain highly readable, maintainable, thread-safe and performance-efficient code.

---

# 1. Core Philosophy

Goddem prioritises:

1. Readability over cleverness.
2. Simplicity over unnecessary abstraction.
3. Explicit behaviour over implicit assumptions.
4. Maintainability over short-term convenience.
5. Measurable performance over assumed performance.
6. Thread safety over concurrency shortcuts.

All code must be understandable by another experienced developer without requiring extensive investigation into its implementation.

Code must also remain accessible to AI coding agents. Clear structure, predictable patterns and limited complexity are essential.

# 2. Control Flow — Never Nesting

**MANDATORY: Avoid unnecessary nesting.**

Prefer linear control flow using guard clauses and early returns.

- Avoid nested `if` statements.
- Handle invalid conditions and error cases first.
- Use early returns to eliminate unnecessary branches.
- Keep the primary execution path at the lowest indentation level.
- Extract complex conditional logic into descriptive helper functions.
- Avoid deeply nested loops and conditional structures.

Example — Avoid:

```cpp
if (is_valid) {
    if (is_enabled) {
        if (has_resources) {
            process();
        }
    }
}
```

Preferred:

```cpp
if (!is_valid) {
    return;
}

if (!is_enabled) {
    return;
}

if (!has_resources) {
    return;
}

process();
```

Nesting is acceptable where it genuinely improves clarity, such as multidimensional iteration or tightly coupled operations. Do not introduce unnecessary complexity simply to eliminate indentation.

# 3. Function Length and Decomposition

**MANDATORY: No excessively long functions.**

- No function should exceed two pages of source code.
- Aim for functions that fit comfortably within one screen.
- Functions exceeding reasonable complexity must be refactored.
- Extract logically independent operations into smaller, descriptively named helper functions.
- Each function should have one clearly identifiable responsibility.
- Avoid functions that perform unrelated operations.

Prefer small helper functions that make the calling code read like a description of the overall operation.

Example:

```cpp
void process_frame() {
    if (!is_frame_valid()) {
        return;
    }

    update_visibility();
    process_animations();
    update_render_data();
    submit_render_commands();
}
```

Rather than implementing all four operations inside one enormous function.

**Important C++ distinction:**

Use small helper functions for readability and decomposition. Do not indiscriminately apply the C++ `inline` keyword.

The compiler should decide whether machine-code inlining is beneficial. Header-defined functions and template functions should follow normal C++ inline/ODR requirements.

# 4. Single Responsibility

Every function, class and module should have a clearly defined responsibility.

- Avoid functions that perform multiple unrelated operations.
- Avoid classes that accumulate unrelated functionality.
- Avoid monolithic manager classes.
- Separate data preparation, processing and submission where practical.
- Prefer composition over unnecessarily complicated inheritance.
- Keep interfaces focused and predictable.

A developer should be able to understand what a function does from its name and signature.

# 5. Naming Conventions

Names must communicate intent.

- Use descriptive names rather than cryptic abbreviations.
- Avoid single-character variable names except for conventional loop indices.
- Use consistent terminology throughout the engine.
- Use names that describe purpose rather than implementation details.
- Boolean variables should communicate a true/false condition.
- Functions should generally use action-oriented names.

Avoid ambiguous names such as:

```cpp
int x;
void do_work();
bool flag;
```

Prefer:

```cpp
int worker_count;
void update_render_visibility();
bool is_render_enabled;
```

Respect existing Godot naming conventions where compatibility with upstream code is important.

# 6. Memory Management and Ownership

**MANDATORY: Ownership and lifetime must be explicit.**

- Prefer RAII for resource management.
- Avoid unnecessary manual allocation and deletion.
- Prefer established Godot memory-management conventions.
- Avoid raw pointers as ownership mechanisms.
- Use smart pointers or existing Godot ownership mechanisms where appropriate.
- Clearly distinguish owning pointers from non-owning references.
- Avoid dangling pointers and references.
- Avoid accessing objects after their lifetime has ended.
- Ensure asynchronous operations cannot outlive resources they depend upon.

Memory management must remain deterministic and understandable.

Do not introduce a new ownership abstraction when an existing Godot mechanism already solves the problem.

# 7. Const Correctness

Use `const` wherever mutation is unnecessary.

- Mark immutable parameters as `const`.
- Use const references for large read-only objects.
- Mark member functions `const` when they do not modify object state.
- Prefer immutable data when passing information between threads.
- Avoid unnecessary copies of large structures.

Const correctness should communicate intent and prevent accidental modification.

# 8. Thread Safety and Concurrency

**MANDATORY: All shared mutable state must have an explicit synchronization strategy.**

Goddem is designed to improve engine performance through multithreading. Thread safety is therefore a fundamental architectural requirement.

Rules:

1. No unsynchronized access to shared mutable data.
2. Every shared resource must have clearly defined ownership and synchronization.
3. Avoid unnecessary locking.
4. Keep critical sections as short as possible.
5. Never hold locks while performing unrelated or expensive operations.
6. Avoid blocking waits on the main or rendering thread unless explicitly justified.
7. Avoid lock-order inversions and potential deadlocks.
8. Do not assume thread affinity without explicitly establishing it.
9. Background tasks must have defined lifetime and cancellation behaviour.
10. Ensure resources remain valid for the entire duration of asynchronous operations.

Prefer immutable data passed between worker threads.

Where possible, use:

- Thread-local data.
- Job systems.
- Message passing.
- Double buffering.
- Read-only shared data.
- Lock-free structures where they are demonstrably appropriate.

Do not introduce lock-free algorithms merely for theoretical performance gains. Correctness and maintainability take precedence.

# 9. Locking and Synchronization

Locking must be explicit and predictable.

- Document the purpose of non-obvious locks.
- Keep lock acquisition and release scopes minimal.
- Avoid nested locks wherever practical.
- Establish consistent lock ordering when multiple locks are unavoidable.
- Never call unknown or potentially blocking code while holding a lock.
- Avoid performing allocations, I/O or expensive processing inside critical sections.
- Prefer scoped lock management and RAII.
- Avoid unnecessary synchronization between independent subsystems.

Every synchronization mechanism must have a clearly understood purpose.

# 10. Performance and Hot Paths

**MANDATORY: Performance-critical code must avoid unnecessary overhead.**

Pay particular attention to:

- Rendering loops.
- Physics processing.
- Animation updates.
- Scene traversal.
- Resource management.
- Per-frame operations.
- Worker-thread execution.
- Memory allocation and data movement.

Avoid:

- Unnecessary heap allocations.
- Excessive copying.
- Repeated expensive calculations.
- Unnecessary virtual dispatch in hot paths.
- Repeated container resizing.
- Excessive locking.
- Unnecessary object creation and destruction.
- Cache-unfriendly memory access.

Prefer contiguous memory layouts and predictable data access patterns where appropriate.

Do not sacrifice readability for speculative performance improvements.

Optimisations must be justified by measurement.

# 11. Data Structures and Memory Locality

Prefer data structures that support efficient processing.

- Prefer contiguous storage where appropriate.
- Minimise unnecessary pointer chasing.
- Avoid excessive fragmentation.
- Consider cache-line utilisation.
- Avoid unnecessary indirection.
- Reuse allocations where appropriate.
- Consider data-oriented design for large-scale processing.

When processing large numbers of objects, consider whether the data layout is appropriate for SIMD and parallel execution.

Do not introduce complicated data structures without a measurable benefit.

# 12. SIMD and Platform Optimisation

Goddem should support optimisation across different hardware architectures.

- Use portable implementations as the baseline.
- Isolate platform-specific optimisations.
- Use SIMD where it provides measurable benefits.
- Provide appropriate fallbacks.
- Avoid making architecture-specific assumptions in shared code.
- Keep SIMD implementations maintainable and testable.
- Ensure alignment and memory-access requirements are respected.

Optimisations must not compromise correctness on other supported platforms.

# 13. Error Handling

Errors must be handled explicitly.

- Never silently ignore failures.
- Validate inputs at appropriate boundaries.
- Use existing Godot error-handling conventions.
- Avoid unnecessary defensive checks inside trusted, performance-critical inner loops.
- Provide meaningful error messages.
- Avoid continuing execution in an invalid state.
- Ensure failure paths release resources correctly.

Do not use assertions as a replacement for runtime error handling where invalid input can occur during normal operation.

# 14. Comments and Documentation

Comments should explain why something is done, not simply repeat what the code already says.

- Document non-obvious algorithms.
- Explain unusual architectural decisions.
- Document threading assumptions.
- Document ownership and lifetime requirements where they are not obvious.
- Explain performance-related trade-offs.
- Remove outdated or misleading comments.
- Avoid excessive comments that duplicate straightforward code.

Public interfaces and complicated subsystems should have appropriate documentation.

# 15. Header Files and Dependencies

Keep dependencies minimal.

- Avoid unnecessary header inclusions.
- Prefer forward declarations where appropriate.
- Avoid circular dependencies.
- Keep public interfaces as small as practical.
- Avoid introducing dependencies for functionality that can be implemented simply.
- Keep implementation details out of public headers where possible.
- Respect existing Godot module boundaries.

Avoid unnecessary coupling between subsystems.

# 16. Abstraction and Architecture

**Avoid premature abstraction.**

- Do not introduce unnecessary frameworks.
- Avoid excessive inheritance hierarchies.
- Avoid unnecessary template complexity.
- Do not create abstractions for hypothetical future requirements.
- Prefer straightforward implementations.
- Reuse existing engine infrastructure where appropriate.
- Avoid duplicating functionality that already exists.

Abstractions should solve an identifiable problem and make the code easier to maintain.

Do not create helper functions that merely relocate code without improving readability, structure or reuse.

# 17. Testing and Verification

All meaningful changes must be verified.

- Test new functionality.
- Test failure conditions.
- Test boundary conditions.
- Test concurrent execution where applicable.
- Include regression tests for fixed bugs where practical.
- Verify that existing functionality remains intact.
- Test supported build configurations.
- Avoid relying exclusively on successful compilation.

Threading changes must receive particular scrutiny for race conditions, deadlocks and lifetime errors.

# 18. Performance Benchmarking

**MANDATORY: Do not assume an optimisation is beneficial. Measure it.**

For meaningful performance changes:

1. Establish a baseline.
2. Measure the modified implementation.
3. Compare equivalent workloads.
4. Record relevant hardware and configuration.
5. Check for regressions elsewhere.
6. Retain the optimisation only when its benefits justify its complexity.

Where appropriate, measure:

- Frame time.
- CPU utilisation.
- GPU utilisation.
- Allocation counts.
- Lock contention.
- Worker utilisation.
- Memory consumption.
- Cache behaviour.
- Throughput and latency.

Avoid optimisations that improve a synthetic benchmark but degrade actual engine workloads.

# 19. AI Coding Agent Requirements

All AI coding agents contributing to Goddem must follow this standard.

Agents must:

1. Read the relevant existing implementation before modifying it.
2. Follow established Godot conventions unless there is a documented reason not to.
3. Avoid unnecessary rewrites.
4. Keep changes focused.
5. Prefer small, reviewable modifications.
6. Avoid introducing unnecessary abstractions.
7. Respect existing ownership and threading models.
8. Verify that modified code compiles.
9. Run relevant tests.
10. Report known limitations and unverified assumptions.

Agents must not silently introduce new architectural patterns or dependencies.

When modifying existing code, preserve established behaviour unless the task explicitly requires changing it.

# 20. Compatibility with Upstream Godot

Goddem is a fork of Godot 4.8.

Maintaining compatibility with upstream development is important.

- Respect existing Godot conventions.
- Avoid unnecessary divergence.
- Keep modifications isolated where practical.
- Avoid gratuitous changes to unrelated upstream code.
- Preserve existing APIs unless changes are necessary.
- Document significant architectural deviations.
- Keep patches understandable and reviewable.

Where Goddem-specific rules conflict with existing upstream conventions, prefer the Goddem standard for new code while minimising unnecessary changes to untouched upstream code.

---

# 21. Final Principles

Every contribution should satisfy the following priorities:

1. Correctness.
2. Thread safety.
3. Readability.
4. Maintainability.
5. Simplicity.
6. Performance.
7. Portability.
8. Compatibility.

**The Golden Rules:**

- Never unnecessarily nest.
- Never write excessively long functions.
- Prefer guard clauses and linear execution.
- Give every function one clear responsibility.
- Make ownership explicit.
- Never assume shared data is thread-safe.
- Keep locks short.
- Avoid unnecessary allocations.
- Prefer simple solutions over clever ones.
- Measure performance improvements.
- Preserve upstream compatibility.
- Write code that both developers and AI agents can understand.

**When in doubt, choose the simplest implementation that is correct, safe, readable and measurable.**
