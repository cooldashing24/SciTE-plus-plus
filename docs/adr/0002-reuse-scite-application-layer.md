# Reuse Original SciTE Application Layer Where Portable

Rather than rewriting SciTE's properties engine, language configuration, Lua scripting, build commands, and document handling independently in Rust and React, we will investigate and reuse the original SciTE C++ application layer where feasible, adapting its platform-dependent interfaces.

## Considered Options

- **Full rewrite in Rust and React**: Rejected because re-implementing SciTE properties, Lua, commands, and edge-case behaviors introduces high compatibility drift and long-term maintenance cost.

## Consequences

- SciTE's original application layer is not automatically Cocoa-portable simply because Scintilla supports Cocoa; an upstream source and license audit (Milestone 1) must determine which subsystems compile directly, wrap behind adapters, or require adaptation before committing to the integration design.
- Upstream SciTE, Scintilla, and Lexilla versions must be pinned in an Upstream Version Manifest so updates stay deliberate and testable.
