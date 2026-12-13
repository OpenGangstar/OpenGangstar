# Agent rules

## Worktree cleanup

Agent worktrees under `.claude/worktrees/` take a lot of disk space (each holds a full checkout and often a build tree).

- Delete a worktree as soon as it is no longer needed: once its agent has finished and its deliverables (patches, notes, logs) have been copied to `port/build/reviews/<ticket>/` in the main checkout.
- Keep a worktree only while its agent is still running, or while something not yet copied out of it is still needed.
- Remove it with `git worktree remove --force <path>`, delete its `worktree-agent-*` branch, and run `git worktree prune`.
- The orchestrator checks `.claude/worktrees/` after each landing and removes any worktree that is no longer needed.
- Agents must not leave anything they need for review only inside their worktree. Copy it to `port/build/reviews/<ticket>/` before reporting.
