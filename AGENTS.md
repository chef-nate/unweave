# Unweave

Unweave is a C++23 project for extracting, analysing and packaging
cooked Unreal Engine assets, initially targeting Valorant.

## Documentation

Consult the relevant documentation before making substantial changes.

- `docs/index.md` — documentation index
- `docs/architecture/overview.md` — architecture and library boundaries
- `docs/development/roadmap.md` — milestones and completion criteria
- `docs/development/setup.md` — build, test and development commands
- `docs/research/` — technical investigations and reference implementations

Read selectively. Avoid loading unrelated documentation into context.

## Engineering principles

- Prefer simple, direct implementations with clear ownership.
- Reuse existing libraries and functionality where appropriate.
- Avoid speculative abstractions, unnecessary dependencies and premature
  generalisation.
- Maintain a single production implementation for each responsibility.
- Remove superseded code, temporary workarounds and redundant tooling.
- Keep library APIs independently usable and CLI entry points thin.
- Pass data directly in memory between pipeline stages.
- Avoid intermediate files unless explicitly required.
- Prioritise correctness, maintainability and performance.

## Technology and portability

- Use C++23 for native functionality and .NET 10 for CUE4Parse access.
- Use Python through uv for appropriate development and research tasks.
- Design for Linux, Windows and macOS compatibility.
- Build and test on Linux only during initial development.
- Consider cross-platform support when selecting dependencies.
- Do not introduce cross-platform CI or additional build infrastructure
  unless requested.

## Research and implementation

- Consult upstream source code before implementing bespoke functionality.
- Use the relevant Unreal Engine source as a reference for engine behaviour.
- Accept applicable upstream source code as sufficient evidence of behaviour.
- Investigate uncertainties where they materially affect implementation
  or correctness. Avoid redundant verification.
- Treat Val-Viz-Lab as a knowledge reference, not an architectural template.
- Keep experimental work isolated from production dependencies.
- Avoid repeating completed investigations without justification.

## Development workflow

- Follow the agreed implementation roadmap and current task scope.
- Implement, consolidate, test, optimise and review each milestone.
- Use existing build, formatting and testing infrastructure.
- Add focused tests for meaningful behaviour and regression risks.
- Measure performance before introducing optimisation complexity.
- Update relevant documentation when behaviour or decisions change.
- Stop for review at milestone boundaries.

## Repository hygiene

- Keep local assets, generated outputs, secrets and caches out of Git.
- Avoid unrelated changes and unnecessary file creation.
- Preserve existing user changes.

## Git practices

- Keep commits focused on a single logical change, including relevant
  tests and documentation.
- Use concise, descriptive commit messages in the imperative mood.
- Inspect the working tree and staged diff before committing.
- Stage changes selectively. Never include unrelated or concurrent work.
- Respect existing branches, worktrees and uncommitted changes.
- Work within the assigned branch and worktree. Avoid creating additional
  branches or worktrees unless explicitly requested.
- Do not rewrite history, discard changes, remove worktrees or force-push
  without explicit permission.
- Leave each commit in a coherent, buildable state wherever practical.

## Build hygiene

- Use the existing CMake presets and their designated build directories.
- Prefer incremental builds during normal development.
- Reuse existing build directories rather than creating additional
  directories for individual tasks or experiments.
- Perform a clean rebuild when changing toolchains, dependencies,
  build configuration or when stale artifacts are suspected.
- Before milestone sign-off, verify the primary Release preset from
  a clean build.
- Remove temporary build directories and obsolete generated artifacts
  created during the task.
- Do not delete unrelated build directories, dependency caches,
  local assets or user-generated data.
