# AGENTS.md

## Development

- Follow the existing architecture, `.clang-format` and C++ Core Guidelines.
- Do not modify `cppsdk/` or `vendor/`.
- Preserve existing configuration keys. Use `FeatureInfo::configSection` when moving features between tabs.
- Comment non-obvious behavior, constraints, and workarounds rather than describing the code itself.

## Runtime Constraints

The DLL is manually mapped into the game process.

- Do not use `thread_local` or function-local statics that require initialization guards.
- Delay-load dependencies that may not already be loaded by the game using `DelayLoadDLLs` in `build/common.props`.
- Resolve offsets, vtable indices, and non-reflected layouts at runtime. Prefer existing mechanisms in `sdk/globals.cpp`.
- Use `ReadProcessMemory` for potentially invalid memory reads.
- Render-thread callbacks (`drawMenu`, `drawOverlay`, `statusText`) must only access `Field`s. Perform game-state operations through feature lifecycle callbacks or `features::post()`.

## Feature Architecture

- Keep each feature self-contained. Share implementation only when features use the same underlying game mechanism.
- Maintain game state through state reconciliation or game events rather than periodic timer-based enforcement.
- Use timers only for action pacing or throttling expensive operations.

## Build and Verification

Build using:

```powershell
msbuild .\akebi-silver.sln /m /p:Configuration=Release /p:Platform=x64
```

- Format with `.clang-format`.
- Distinguish build verification from in-game testing. Report only what was actually verified.

## Git

- Merges to `main` publish a Release build of the DLL. Open a pull request, and the `Build` workflow must pass.
- Use Conventional Commit messages: `type(scope): summary`, with the scope optional. Types: `feat`, `fix`, `refactor`, `perf`, `docs`, `build`, `ci`, `chore`. Example: `feat(gui): add hotkey clear`. Pull request titles follow the same format.
- Do not commit build artifacts, logs, or user-specific configuration.
- Do not include AI attribution in commits or pull requests.
