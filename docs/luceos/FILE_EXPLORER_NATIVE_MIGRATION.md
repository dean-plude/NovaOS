# Native File Explorer migration

Status: in progress. This document tracks the migration from the current
process-owned Win32 window to the native controls and services available in
LuceOS. The visual and behavior baseline is intentionally pending: the
development host's browser service could not open `http://localhost:8000/`.
No visual details are inferred from the unavailable prototype.

## Repository baseline

- Branch: `master` (tracking `origin/main`)
- HEAD: `5cd696be0a6aec3026b35d7d09ef8d05ccec1e1e`
- Initial worktree: clean
- `fileexplorer.exe` is a C Win32 program, but its window paints the complete
  toolbar, sidebar, rows, preview pane, and status area itself.
- The app includes `kernel/apps/native_window_paint.h`,
  `kernel/apps/explorer_layout.h`, `kernel/apps/explorer_chrome.inc`, and
  glyph implementation fragments under `kernel/apps/`. Its manifest also
  names kernel painter/glyph headers.
- Filesystem enumeration, icon lookup and preview loading are already in
  `userland/programs/fileexplorer/` and `userland/programs/explorer/`.
- COMCTL32 already contains implementations for Toolbar, ListView, TreeView,
  Header, Tooltip, ImageList and Rebar. Their completeness against the
  prototype has not been evaluated.
- USER32, Shell32, OLE32, UXTheme, Property System, GDI32 and D2D1 sources are
  present. Presence does not establish API or behavior completeness.
- Available architecture notes include `WM_RING3_MIGRATION.md`,
  `M8_COMPLETION_LEDGER.md`, `M8_MSSTYLES_THEME_ENGINE.md` and
  `M9_M10_THEME_MANAGER.md`. These describe window manager/theme work; they
  do not provide the requested Explorer prototype baseline.

## Oracle inventory

| ID | Reference | Status | Evidence / next action |
| --- | --- | --- | --- |
| ORACLE-01 | `http://localhost:8000/` initial window | BLOCKED | Host browser access unavailable on 2026-12-02. Retry when the host browser is available. |
| ORACLE-02 | Interactions, menus, resize, views, search, preview, themes | TODO | Inventory only after opening the prototype; do not infer. |
| ORACLE-03 | Screenshot/revision baseline | TODO | Capture screenshots and identify source revision after access. |

## Initial component audit

| Area | Observed state | Gap / ownership |
| --- | --- | --- |
| Explorer application | C, PE Win32 manifest; process-owned directory/history; custom full-window paint and hit testing | Replace application painter with standard controls after oracle mapping; app owns composition and navigation. |
| Directory model | Real `FindFirstFileW` enumeration, drive enumeration, directory-first sorting | Preserve working code; test filesystem edge cases before expanding. |
| Icons and previews | Existing Shell icon set and preview helpers | Audit provider behavior and resource lifetime against observed requirements. |
| Toolbar | COMCTL32 Toolbar implementation exists | Audit native messages, state, dropdown, overflow, keyboard and accessibility behavior. |
| ListView / TreeView / TabControl | All three controls are implemented (`listview.c`, `treeview.c`, and TabProc in `simple.c`) | ListView source includes owner-data, view, column, sort and edit-label paths; TreeView includes callback child enumeration and expansion notifications. TabControl stores image-list indices but current paint path draws text only, and its tab storage is capped at 64. Verify behavior against oracle and Windows contracts before selecting extensions. |
| Shell namespace / file operations | Shell32 folder, browse, shell item and icon sources exist; app currently uses filesystem APIs and clipboard directly | Audit API coverage; connect observed flows through appropriate system services. |
| Theme and DPI | App handles theme/system color and DPI messages; uses custom colors and GDI rendering | Migrate visual rendering to shared controls and theme APIs; verify DPI behavior. |

## Implemented checkpoint

`NAV-01`: added a bounded forward-history stack alongside the existing back
history. Normal navigation clears forward history, while Back and Forward move
the current location between stacks only after a successful navigation. The
standard `Alt+Left` and `Alt+Right` keyboard shortcuts trigger those actions.
Runtime interaction coverage and the prototype's visible navigation controls
remain unverified.

Verification performed: `python3 tools/build_userland.py --check` accepted all
140 DLL and 222 program manifests and found no ABI generation drift;
`git diff --check` reported no whitespace errors. An initial build-script call
used its help path and did not rebuild the image. The corrected
`scripts/build-macos.sh --jobs 8` invocation then completed the integrated
userland, kernel, bootloader and disk image build. Ccache reported 118/120
cacheable hits (98.33%). This verifies compilation, not guest runtime
navigation. The host browser/oracle remains unavailable.

## Shared-control source audit

The initial `rg --files` pass missed TabControl because it is implemented in
`comctl32/simple.c`, not a separately named tab source. The targeted source
review found native ListView and TreeView handlers for several of the expected
Windows message families. This is an inventory of code paths, not a claim that
the contracts pass. TabControl currently retains image indices but the paint
routine shown in `simple.c` renders labels without those images; storage is a
fixed 64 entries. Whether either limitation affects Explorer is pending the
oracle inventory.

## Work sequence

1. Freeze the external prototype baseline and interaction inventory.
2. Map each observed element to canonical Win32 controls/services and record
   gaps in the completion ledger.
3. Implement and independently verify reusable system components.
4. Migrate the Explorer composition incrementally to those components.
5. Run native build/runtime checks and compare screenshots and functional
   flows against the frozen baseline.

The oracle access block affects visual and behavior-specific work. Independent
repository audit and bounded native/API work can continue meanwhile.
