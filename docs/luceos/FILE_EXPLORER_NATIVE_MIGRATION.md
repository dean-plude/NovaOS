# Native File Explorer migration

Status: native-control migration implemented; build/runtime and oracle parity
verification remain open. On 2026-12-02 host Safari loaded
`http://localhost:8000/`; source for the browser prototype was also audited.
The prototype is a simulated desktop and IndexedDB/localStorage VFS, so its
labels do not establish real filesystem, Shell namespace, cloud, or recovery
behavior. Flow and visual parity remain open.

## Repository baseline

- Branch: `master` (tracking `origin/main`)
- HEAD: `5cd696be0a6aec3026b35d7d09ef8d05ccec1e1e`
- Initial worktree: clean
- `fileexplorer.exe` is a C Win32 program composed from native Toolbar, Edit,
  TreeView, ListView, TabControl, StatusBar, Button, and Static controls.
- The initial `Home` tab is a virtual application location backed by real
  Shell Recent shortcuts. `This PC` remains a separate filesystem location.
- The standalone app source and manifest have no `kernel/apps` or
  `nova_wm_*` dependencies. File images use Shell icons; image previews are
  decoded and assigned to native Static controls.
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
| ORACLE-01 | `http://localhost:8000/` initial window | TESTED | Host Safari loaded the desktop, which has an Explorer icon. Opening it shows Home, OneDrive, Quick Access, Desktop/Downloads/Documents/Pictures, This PC/Local Disk (C:)/Network, five Recent rows, an item count, two Home tabs and a New tab button, search, and the New/Cut/Copy/Paste/Rename/Delete/Sort/View/Details/More command bar. The five Recent entries are fixture data shown by the oracle, not real filesystem evidence or data to ship in LuceOS. |
| ORACLE-02 | Source-level prototype flow inventory | TESTED | `app.js` implements a browser VFS persisted in IndexedDB/localStorage, seeded demonstration data, Home/Recent and Quick Access, This PC, empty OneDrive, virtual Recycle Bin listing, CRUD, import, text editing, image-tab opening, simulated opening for other files, tabs/history, search, sorting, view modes, drag/drop folder moves, context menus and keyboard shortcuts. The VFS is not real host storage. `restore()` exists but has no UI call site; the delete prompt promises restoration, while the More options context command reports that the classic menu is unavailable. These prototype limitations are recorded as oracle limits, not native requirements. |
| ORACLE-03 | Visuals, complete interactions, screenshot/revision baseline | IN_PROGRESS | `styles.css` describes a browser-drawn simulated desktop/taskbar and centered/resizable Explorer window with custom SVG icons, tabs, breadcrumb address, search, commandbar, sidebar, content views, statusbar, dialogs and metadata-only Details pane. Source inspection does not verify actual interaction states, themes, DPI, or visual match to native LuceOS. No durable screenshot or prototype revision has been recorded. |
| ORACLE-03 | Screenshot/revision baseline | IN_PROGRESS | The UI was inspected in host Safari on 2026-12-02. A screenshot was viewed during inspection but has not been saved as a durable artifact; the prototype revision has not been recorded. |

## Initial component audit

| Area | Observed state | Gap / ownership |
| --- | --- | --- |
| Explorer application | C, PE Win32 manifest; process-owned directory and per-tab history | ToolbarWindow32, EDIT address entry, SysTreeView32 navigation, SysListView32 rows, native TabControl and StatusBar, STATIC preview image/icon/type/size controls, and native Open/Copy path buttons. Build/runtime and oracle parity checks remain. |
| Directory model | Real `FindFirstFileW` enumeration, drive enumeration, directory-first sorting | Preserve working code; test filesystem edge cases before expanding. |
| Icons and previews | Existing Shell icon set and preview helpers | Audit provider behavior and resource lifetime against observed requirements. |
| Toolbar | COMCTL32 Toolbar implementation exists | Audit native messages, state, dropdown, overflow, keyboard and accessibility behavior. |
| ListView / TreeView / TabControl | All three controls are implemented (`listview.c`, `treeview.c`, and TabProc in `simple.c`) | ListView source includes owner-data, view, column, sort and edit-label paths; TreeView includes callback child enumeration and expansion notifications. TabControl image-list rendering, dynamic item storage, and independent selection/focus state are implemented; verify behavior against oracle and Windows contracts. |
| Shell namespace / file operations | Shell32 folder, browse, shell item and icon sources exist; app currently uses filesystem APIs and clipboard directly | Audit API coverage; connect observed flows through appropriate system services. |
| Theme and DPI | App handles theme/system color and DPI messages; system child controls provide chrome, rows, status, and preview presentation | Native live theme/DPI behavior and visual parity with the browser prototype remain unverified. |

## Implemented checkpoint

`NAV-01`: added a bounded forward-history stack alongside the existing back
history. Normal navigation clears forward history, while Back and Forward move
the current location between stacks only after a successful navigation. The
standard `Alt+Left` and `Alt+Right` keyboard shortcuts trigger those actions.
Host Safari can access the prototype. Its Home view exposes Back, Forward, Up
and Refresh controls; detailed navigation-state behavior still needs to be
inventoried and compared with the native application.

The first QEMU smoke pass exposed that modified arrows arrive through
`WM_SYSKEYDOWN`; that dispatch is now handled. A subsequent boot after the
integrated build clicked Documents → Downloads and verified the expected paths
after `Alt+Left` and `Alt+Right` in screenshots under
`build/explorer-nav-smoke/`. The latest cut/paste and Toolbar source edits
followed that build and still need a consolidated run.

Verification performed: `python3 tools/build_userland.py --check` accepted all
140 DLL and 222 program manifests and found no ABI generation drift;
`git diff --check` reported no whitespace errors. The integrated
`scripts/build-macos.sh --jobs 8` build completed for userland, kernel,
bootloader and disk image before the latest clipboard and Toolbar edits. Ccache
reported 128/171 cacheable hits (74.85%). A guest route test passed for Alt
navigation; a later `dlltest.exe` launch attempt exited with command-not-found
because that self-test program is not embedded in the system image. The local
test disk now contains the built test executable and its DLL. The prototype is
accessible in host Safari; its complete interaction baseline is still open.

## Shared-control source audit

## Current implementation block

- Explorer: reports the directory model's Win32 failure code, delegates paste
  to SHFileOperation, and places the preferred copy/move effect beside
  CF_HDROP data for Ctrl+C / Ctrl+X / Ctrl+V. All window chrome, navigation,
  status, rows, and preview presentation use native system child controls;
  tabs retain independent back/forward history after successful navigation.
  Home lists real Recent shortcuts and four native Quick Access buttons with
  system Shell icons. Sort/View menus control the directory sort, native
  ListView modes, hidden-item filter, and Details pane. Search runs the
  cancellable recursive helper on a worker thread. The Details pane reads
  Shell properties. Directory loads and F5 use the shared sorting helper;
  Import uses the native common file dialog and Shell32 copy operation. The
  More provides Select all, Open Terminal and Options with persistent Display
  name defaulting to “Utente”. The native TreeView includes Home, and right
  click on filesystem rows invokes the Shell IContextMenu provider. OneDrive
  remains unsupported because the OS has no real OneDrive service or Shell
  namespace provider; no synthetic location is presented.
- Directory model: failed refreshes preserve the current listing and record a
  specific error; path construction is overflow-safe.
- Shell32: exposes SHFileOperation A/W contracts in `shellapi.h`; recursive
  file copy and deletion distinguish an empty directory from enumeration
  failure, propagate child failures, prevent copying a directory into itself
  or a descendant, and reject directory reparse copies without traversing the
  target. ANSI single destinations are NUL-terminated strings; multi-target
  operations require source/destination lists with matching lengths.
  `FOF_ALLOWUNDO` delete now moves items into the current user's
  `%LOCALAPPDATA%\LuceOS\Recycle.Bin` store. Each `R<id>` entry contains the
  moved payload and a version 1 `record.bin` header followed by UTF-16 volume
  root and original path strings, original attributes, and byte size. The
  layout is a LuceOS Ring 3 format, not Windows `$Recycle.Bin`; SHQuery and
  SHEmpty filter this per-user store by the source drive, or cover all drives
  for a null/empty root. The internal `Shell32RecycleRestore` provider restores
  a record to its original path or an explicit destination folder, choosing a
  collision-safe sibling name; the typed Shell namespace and user-facing
  Recycle Bin restore UI are still being integrated. `dlltest.exe` has isolated
  checks for undoable deletion, provider payload/restore, per-drive queries and
  emptying without touching the user's existing store.
- Shell namespace: IEnumIDList clone/skip/next semantics and error propagation
  are corrected; the independent `dlltest.exe` test artifact covers them and
  recursive Shell file operations.
- COMCTL32: TabControl image-list entries render with captions, dynamic storage
  supports more than 64 items, and selection/focus indices remain independent;
  ComboBoxEx notifications follow the selected ANSI or Unicode format. Toolbar
  `TB_SETBUTTONWIDTH` validates and applies width limits; owner-data ListView
  count updates honor `LVSICF_NOINVALIDATEALL`; TreeView returns its prior
  extended style; Header and ComboBoxEx controls preserve and report their
  Unicode setting; ImageList resizing preserves the old list on allocation
  failure and is declared in the public common-control header; Property Sheet
  page addition reports failures and rolls back partial insertions.
- Shell and USER32: invalid `SHGetImageList` selectors are rejected; the
  folder picker validates edited paths when `BIF_RETURNONLYFSDIRS` is set;
  `SetClipboardData` now requires an open clipboard session; malformed
  cross-process drop packets are rejected before OLE or `WM_DROPFILES` sees
  them; per-monitor point conversion follows the target window’s DPI context.
  Extended `MapVirtualKeyEx` round-trips E0/E1 key prefixes.
  ScrollInfo messages validate `SCROLLINFO.cbSize`; `UpdateWindow` paints only
  its target, and `MsgWaitForMultipleObjectsEx` honors the requested queue mask.
  `IEnumShellItems::Next` validates its result and fetched-count pointers;
  `IShellLink::GetPath` validates and clears its output buffer. `SetParent`
  preserves `WS_CHILD`/`WS_POPUP`; `GetParent` reports the desktop parent for
  child-style windows, and Explorer forwards system color changes to its
  native child list. `GetMonitorInfo` validates structure sizes, and recursive
  Shell deletion removes directory reparse points as leaves.
- Dialog and OLE: `IFileDialog::SetFileTypes` validates and safely copies
  filter descriptions; `RegisterDragDrop` propagates window-property failures
  and releases the target reference on registration failure; the OLE
  `IEnumFORMATETC` enumerator validates pointers, avoids skip overflow and
  checks clone outputs.
- Direct2D: `ID2D1Bitmap::CopyFromMemory` validates destination bounds and
  source row pitch before copying pixels; render targets expose the GDI
  interop interface through QueryInterface and report support through GetDC;
  surface wrapping checks explicit pixel-format compatibility; path geometry
  checks polygon-array allocation failures and rejects fully clipped paths
  before integer-bound conversion.
- GDI and WinRT: `GetCharWidth32W` validates the output/range contract and
  handles the maximum character-code boundary; `PolyBezier` and
  `PolyBezierTo` validate point-array layout; DIB palette changes synchronize
  pending GDI pixels before recoloring, and print page failures propagate;
  DOS timestamp helpers use local time and validate required pointers;
  `GetLocaleInfoA` validates its output buffer and size;
  `IInspectable::GetIids` validates and initializes output pointers.
- OLE/COM: `IBindCtx::EnumObjectParam` yields a snapshot enumerator; custom
  marshaler size-query failures now propagate through `CoMarshalInterface`.
- UXTheme resource parsing now checks named entries with the PE format’s
  case-sensitive UTF-16 ordering.
- Property System: memory store count reads are synchronized; setting a value
  prepares its deep copy before mutating the store and guards capacity growth
  against integer overflow. `dlltest.exe` now includes independent checks for
  these contracts as well as Shell folder enumeration, recursive file
  operations, Toolbar width constraints, TreeView styles, owner-data ListView
  repaint flags, Header Unicode settings, ImageList resize behavior,
  clipboard lifecycle, Shell item enumeration and icon-list selectors, and
  invalid File Dialog filter fields.
- Build dependencies: the CMake userland target now tracks vendored XAML, WIL
  and MS STL inputs (including extensionless MS STL headers) so changes to
  those sources invalidate the generated userland file list. The outer CMake
  reconfigure/build still needs to verify this dependency change.

The latest `scripts/build-macos.sh --jobs 8` image predates the current source
block. A complete `build_userland.py --wm-surfaces-only` pass is in progress;
then the kernel image and one consolidated QEMU run must be refreshed. The
regular system image omits `dlltest.exe` because its manifest marks it
self-test-only; the test binary, `xpwin.exe`, DLL and disposable filesystem
fixtures will be refreshed in `build/explorer-nav-smoke/data.img` before that
run.

The initial `rg --files` pass missed TabControl because it is implemented in
`comctl32/simple.c`, not a separately named tab source. The targeted source
review found native ListView and TreeView handlers for several of the expected
Windows message families. This is an inventory of code paths, not a claim that
the contracts pass. TabControl paints stored image-list indices with their
labels and now grows its item storage dynamically. Whether Explorer requires
tabs, and their exact appearance and behavior, remains pending interaction
and visual comparison. The source inventory confirms that the browser's
apparent Recycle Bin restore promise has no restore UI call site, general file
opening is simulated, OneDrive is an empty sign-in message, and the context
menu's classic-options action is unavailable; these demos do not define native
capabilities.

## Work sequence

1. Record the prototype's source-level feature and visual baseline, then
   capture durable screenshots and exercise its interactions.
2. Map each observed element to canonical Win32 controls/services and record
   gaps in the completion ledger.
3. Implement and independently verify reusable system components.
4. Migrate the Explorer composition incrementally to those components.
5. Run native build/runtime checks and compare screenshots and functional
   flows against the frozen baseline.

The prototype is available and its source-level baseline is recorded. Runtime
behavior, durable screenshot comparison, theme/DPI behavior, and end-to-end
native parity remain open; source inspection alone does not establish them.
