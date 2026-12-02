# File Explorer native migration ledger

`IMPLEMENTED` means source exists. `TESTED` means a focused check was run.
`PASS` is reserved for acceptance criteria backed by evidence. An unavailable
oracle is recorded as `BLOCKED`, not inferred.

| ID | Area | State | Evidence / remaining work |
| --- | --- | --- | --- |
| BASE-01 | Git baseline | PASS | `master`, HEAD `5cd696be0a6aec3026b35d7d09ef8d05ccec1e1e`, initial worktree clean. |
| ORACLE-01 | Prototype access and screenshot baseline | BLOCKED | `http://localhost:8000/` could not be opened because browser access host is unavailable. Retry from host browser. |
| AUDIT-01 | Existing app and subsystem source audit | IN_PROGRESS | Targeted follow-up found TabControl in `comctl32/simple.c`; ListView/TreeView message paths and TabControl limits are recorded in `FILE_EXPLORER_NATIVE_MIGRATION.md`. API contracts and remaining subsystem review continue. |
| NATIVE-01 | C / PE Win32 / Ring 3 | IMPLEMENTED | Manifest identifies GUI system program; inspect generated artifact and dependencies during build verification. |
| NATIVE-02 | No kernel painter dependencies | FAIL | `fileexplorer.c` and `fileexplorer.json` still depend on `kernel/apps` painter/layout/glyph assets. |
| NAV-01 | Back/forward navigation history | IMPLEMENTED | Commit `1eedb83e`. Added bounded back and forward stacks; normal navigation clears forward history. `Alt+Left` and `Alt+Right` invoke the respective navigation. Manifest validation and integrated incremental build passed; runtime interaction test remains. |
| CONTROLS-01 | Shared native controls replace custom file-list drawing | TODO | Oracle requirements and current ListView contracts need inspection. |
| SHELL-01 | Real namespace navigation and operations | IN_PROGRESS | Real filesystem enumeration and basic file operations exist; virtual namespace and required operation coverage unverified. |
| THEME-01 | Shared UXTheme/MSStyles rendering and DPI | IN_PROGRESS | App listens for theme/DPI changes but currently paints custom UI; parity unverified. |
| VISUAL-01 | Visual parity | BLOCKED | Requires oracle access and native runtime screenshots. |
| FUNCTIONAL-01 | Oracle flow parity | BLOCKED | Requires oracle interaction inventory and native runtime verification. |
