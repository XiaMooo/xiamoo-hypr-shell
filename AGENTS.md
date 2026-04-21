# xm-hypr-shell Agent Rules

## Project intent
- This is a personal toy project focused on fast iteration and visual experimentation.
- Primary stack is modern C++20.
- The first implementation target is architecture correctness, then polish.

## Hard constraints
- Do not switch to Rust as a fallback implementation language.
- Do not introduce Qt for core runtime.
- Keep the runtime single-process for v1 unless a change is explicitly requested.

## Runtime architecture (v1)
- `pet-core`: state machine, occlusion decisions, path escape, animation intent.
- `hypr-bridge`: consumes Hyprland socket2 triggers and validates world state via `hyprctl -j` snapshots.
- `shell-pet`: orchestrates background mode and overlay mode lifecycle.
- `render`: Vulkan-oriented interface with a stub fallback for environments without Vulkan.

## Optional integration
- QuickShell is an optional addon for sub-interactions after pet click.
- Core logic must not depend on QuickShell being installed.
- QuickShell integration must be feature-gated and fail-open.

## Delivery style
- Prefer small, runnable increments.
- Each increment must include at least one executable verification (unit test or simulation run).
