# Native port worker scheduling

The orchestrator maintains `WORK_QUEUE.json` as the assignment and reservation
registry. Each task records its baseline, implementation scope, symbols, exclusive
writable resources, priority, complexity, dependencies, assignee, validation, and
status. Workers are reusable execution slots, not permanent subsystem owners.

As of 2026-12-05 the user raised the configuration to sixteen concurrent agents
(workers and reviewers) under one orchestrator. Each agent still runs in its own
worktree with an exclusive reservation; capacity never justifies overlapping
reservations. Shared integration files (`world_session.*`, `CMakeLists.txt`,
`HOST_INVENTORY.md`, `WORK_QUEUE.json`) stay orchestrator-owned while many workers
run: a worker that needs a hunk there submits it as a separate `shared.patch`
next to its main patch, and the orchestrator applies it at integration. Each
worker deletes its worktree `port/build/x64` when done to bound disk use.

Workers use separate Git worktrees from the latest verified integration baseline.
Only the orchestrator commits, integrates, pushes, or creates pull requests. The
original matching decompilation and retail assets are read-only references for
these native-port assignments. Never commit retail binaries, assets, or tools.

Reserve writable resources before assigning work. Shared headers, structures,
interfaces, and build configuration have exclusive ownership. Workers must request
additional reservations before extending their scope. The orchestrator must not
edit a reserved resource while its worker owns it.

Use the task states AVAILABLE, RESERVED, IN_PROGRESS, BLOCKED, AWAITING_REVIEW,
NEEDS_REVISION, VERIFIED, and MERGED. A worker reports blockers immediately and
submits its task identifier, modified functions and files, original-game evidence,
decisions, build and test results, limitations, and a complete reviewable patch.
Unsupported behavior remains documented rather than replaced by fabricated logic
or silent no-ops.

Review submissions as they arrive, without waiting for a batch. Check intervening
integration changes, original behavior, x86-64 and Vulkan compatibility, duplicate
implementations, and regressions. Return failed verification as NEEDS_REVISION.
Mark VERIFIED only after independent checks pass. Mark MERGED and release its
reservations only after integration and relevant regression checks. Then assign
the highest-priority independent available task from the new verified baseline.

Keep completed records and dependency evidence so another session can resume
without repeating work. A successful build or an individual milestone does not
complete the native-port goal. Validation uses automated checks and short startup
smoke tests, never manual mission progression.

The test `private_desktop` runs as a single copy only, and no more than 4 game or
window processes run at once, over all agents together. 18 parallel copies stalled
the text services of the whole Windows session for four minutes.
