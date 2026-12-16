# CLAUDE.md

FPFC mode plugin for Beat Saber on PS4 (GoldHEN plugin). The plan and current status are in `PLAN.md`.

## Rules

- **Commit when a step is complete.** When a step in `PLAN.md` is done, update its status in `PLAN.md`, then commit all changes for that step in one commit whose message names the step (e.g. `Step 2: Docker build image`). Don't push unless asked.
- Python is not installed on this machine. Write helper scripts in Node (or PowerShell).
- In Git Bash, prefix `docker` commands with `MSYS_NO_PATHCONV=1`, or bind-mount paths get mangled.
- The IL2CPP bridge and the detour live in the separate `../Shared` repo (shared with CustomMaps; see its README.md). Changes there are committed in that repo, keep it free of FPFC-specific code, and run its host test (`tests/host/run.sh`) after changing `hook.c`.
- Use only the `CUSA12878-patch0` files from `../GameDump/` for analysis. The `app0` files are the v1.00 base game.
