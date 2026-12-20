# Unweave

Unweave is a fresh implementation of Val-Viz-Lab. The asset library and
[discovery CLI](development/setup.md#local-discovery) mount a local cook
and enumerate packages and maps in memory.

## Start here

- [Set up, build and test the project](development/setup.md), including local documentation preview.
- [Read the architecture](architecture/overview.md), including library boundaries, data ownership, concurrency and the terminal dashboard.
- [Follow the implementation roadmap](development/roadmap.md) and read the [Milestone 1 and 2 engineering review](development/milestones-1-2.md).
- [Review the recovered Valorant evidence](research/legacy-knowledge-recovery.md) for cooked formats, placement, material and shader semantics, lighting and reference cases.
- [Check CUE4Parse extraction requirements](research/interop.md#extraction-requirements-for-milestone-1), reader limitations and the C++/.NET boundary.
- [Decode a standalone shader](development/setup.md#standalone-shader-decoding) and review the [LLVM investigation and tracing plan](research/dxil-tracing.md).
- [Review outstanding DXIL computations and the Phase 2D.2 plan](research/dxil-coverage.md).
- [Browse reference projects](research/project-references.md) by milestone, including engine source locations and historical revisions.

## Where knowledge belongs

Keep investigations and disputed interpretations in `research/`. Record
relevant versions and sources, and describe consequential uncertainty.
The legacy investigation stays together for review. Its historical confidence
labels do not impose extra implementation or testing requirements.

After review, `reference/` holds verified external format and domain facts.
Use `architecture/` for the design of Unweave itself and `decisions/` for
significant decisions with their context and consequences. Reproducible
setup and verification instructions live in `development/`.
